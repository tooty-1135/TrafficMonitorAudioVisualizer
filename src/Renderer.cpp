#include "Renderer.h"

#include "TemplateEngine.h"

#include <cmath>
#include <initializer_list>
#include <optional>
#include <vector>

namespace av
{
namespace
{
int JoinWidths(const std::vector<int>& parts, int spacing)
{
    int total = 0;
    int count = 0;
    for (int p : parts)
    {
        if (p <= 0)
            continue;
        total += p;
        ++count;
    }
    return count > 1 ? total + spacing * (count - 1) : total;
}

int CoverSidePx(int heightPx, int dpi)
{
    return (std::max)(0, heightPx - 2 * ScalePx(kCoverSafeMargin96, dpi));
}

int StatusIconWidthPx(int heightPx)
{
    return (std::max)(1, static_cast<int>(heightPx * kStatusIconHeightRatio + 0.5));
}

Gdiplus::Color ToColor(COLORREF c, BYTE alpha = 255)
{
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

void AddRoundRect(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, float radius)
{
    radius = (std::min)({ radius, r.Width / 2.0f, r.Height / 2.0f });
    if (radius <= 0.25f)
    {
        path.AddRectangle(r);
        return;
    }
    const float d = radius * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRoundRect(Gdiplus::Graphics& g, const Gdiplus::Brush& brush, const Gdiplus::RectF& r, float radius)
{
    Gdiplus::GraphicsPath path;
    AddRoundRect(path, r, radius);
    g.FillPath(&brush, &path);
}

std::unique_ptr<Gdiplus::Brush> MakeBarBrush(const Config& cfg, const ItemDrawInfo& info, float top, float bottom)
{
    switch (cfg.colorMode)
    {
    case SpectrumColorMode::Solid: return std::make_unique<Gdiplus::SolidBrush>(ToColor(cfg.solidColor));
    case SpectrumColorMode::FollowText: return std::make_unique<Gdiplus::SolidBrush>(ToColor(info.textColor));
    case SpectrumColorMode::Gradient:
    default:
        // 漸層跨整個頻譜高度：矮的長條只顯示底部色
        return std::make_unique<Gdiplus::LinearGradientBrush>(Gdiplus::PointF(0.0f, bottom + 1.0f),
                                                              Gdiplus::PointF(0.0f, top - 1.0f),
                                                              ToColor(cfg.gradientBottom), ToColor(cfg.gradientTop));
    }
}

COLORREF PeakColor(const Config& cfg, const ItemDrawInfo& info)
{
    if (cfg.peakColorMode == PeakColorMode::Custom)
        return cfg.peakColor;
    switch (cfg.colorMode)
    {
    case SpectrumColorMode::Solid: return cfg.solidColor;
    case SpectrumColorMode::FollowText: return info.textColor;
    case SpectrumColorMode::Gradient:
    default: return cfg.gradientTop;
    }
}

COLORREF StatusIconColor(const Config& cfg, const ItemDrawInfo& info)
{
    if (cfg.statusIconColor == StatusIconColorSource::Text)
        return info.textColor;
    // 跟隨頻譜主色：單色、漸層的底部色（長條大部分是這個顏色）、或文字顏色
    switch (cfg.colorMode)
    {
    case SpectrumColorMode::Solid: return cfg.solidColor;
    case SpectrumColorMode::Gradient: return cfg.gradientBottom;
    case SpectrumColorMode::FollowText:
    default: return info.textColor;
    }
}

// hDC 目前選入的字型（C.2）；取不到時使用 Segoe UI
class ItemFont
{
public:
    explicit ItemFont(const ItemDrawInfo& info)
    {
        if (info.font != nullptr)
        {
            m_hdcFont.emplace(info.hdc, info.font);
            if (m_hdcFont->GetLastStatus() == Gdiplus::Ok)
            {
                m_font = &*m_hdcFont;
                return;
            }
        }
        m_fallback.emplace(L"Segoe UI", 12.0f * info.dpi / 96.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        m_font = &*m_fallback;
    }
    ItemFont(const ItemFont&) = delete;
    ItemFont& operator=(const ItemFont&) = delete;
    const Gdiplus::Font* Get() const { return m_font; }

private:
    std::optional<Gdiplus::Font> m_hdcFont;
    std::optional<Gdiplus::Font> m_fallback;
    const Gdiplus::Font* m_font{};
};

// 單行文字：垂直置中、不換行、超出時以省略號結尾（跑馬燈在步驟 5）
void DrawTextLine(Gdiplus::Graphics& g, const std::wstring& text, const Gdiplus::RectF& rect, const Gdiplus::Font* font,
                  COLORREF color)
{
    if (font == nullptr || text.empty() || rect.Width < 1.0f)
        return;
    Gdiplus::SolidBrush brush(ToColor(color));
    Gdiplus::StringFormat sf;
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    g.DrawString(text.c_str(), static_cast<INT>(text.size()), font, rect, &sf, &brush);
}

enum class RowSlot
{
    Cover,
    Icon,
    Text,
    Spectrum,
};

struct RowElement
{
    RowSlot slot{};
    const std::wstring* text{};
    int width{};
};

} // namespace

int SpectrumWidthPx(const Config& cfg, int dpi)
{
    const int bw = (std::max)(1, ScalePx(cfg.barWidth, dpi));
    const int gap = ScalePx(cfg.barGap, dpi);
    const int full = cfg.bands * (bw + gap) - gap;
    return (std::min)(full, ScalePx(cfg.spectrumMaxWidth, dpi));
}

bool SpectrumCollapsed(const Config& cfg, bool idle)
{
    return idle && cfg.idleBehavior == IdleBehavior::Collapse;
}

bool ItemHidden(const Config& cfg, bool idle)
{
    return idle && cfg.idleBehavior == IdleBehavior::Hide;
}

int ComputeItemWidthPx(ItemKind kind, const Config& cfg, int itemHeightPx, int dpi, bool idle)
{
    if (ItemHidden(cfg, idle))
        return 0;
    const ItemLayoutConfig& layout = cfg.Layout(kind);
    const int h = (std::max)(itemHeightPx, 1);
    const int pad = ScalePx(layout.padding, dpi);
    const int spacing = ScalePx(layout.spacing, dpi);
    const int text = cfg.textEnabled ? ScalePx(cfg.textMaxWidth, dpi) : 0;
    const int icon = cfg.statusIconEnabled ? StatusIconWidthPx(h) : 0;
    const int spectrum = (cfg.spectrumEnabled && !SpectrumCollapsed(cfg, idle)) ? SpectrumWidthPx(cfg, dpi) : 0;

    std::vector<int> parts;
    switch (kind)
    {
    case ItemKind::MediaPanel:
        for (const auto& slot : cfg.panelElements)
        {
            if (!slot.enabled)
                continue;
            switch (slot.element)
            {
            case PanelElement::Cover: parts.push_back(cfg.coverEnabled ? CoverSidePx(h, dpi) : 0); break;
            case PanelElement::StatusIcon: parts.push_back(icon); break;
            case PanelElement::Text: parts.push_back(text); break;
            case PanelElement::Spectrum: parts.push_back(spectrum); break;
            }
        }
        break;
    case ItemKind::MediaInfo: parts = { icon, text }; break;
    case ItemKind::MediaCover: parts = { CoverSidePx(h, dpi) }; break; // 這個項目本身就是封面，不看封面開關
    case ItemKind::AudioSpectrum: parts = { spectrum }; break;
    case ItemKind::MediaPanelTop:
    case ItemKind::MediaPanelBottom:
    {
        // 兩片寬度相同：封面（兩行高）+ 兩行內容中較寬的一行（4.4、4.6）
        const int canvas_h = 2 * h + 1;
        const int cover = (cfg.doubleCover != DoubleCoverPosition::None && cfg.coverEnabled) ? CoverSidePx(canvas_h, dpi)
                                                                                            : 0;
        auto line_width = [&](DoubleLineContent c)
        {
            switch (c)
            {
            case DoubleLineContent::IconAndLine1: return JoinWidths({ icon, text }, spacing);
            case DoubleLineContent::Line2: return text;
            case DoubleLineContent::Spectrum: return spectrum;
            case DoubleLineContent::None:
            default: return 0;
            }
        };
        parts = { cover, (std::max)(line_width(cfg.doubleLine1), line_width(cfg.doubleLine2)) };
        break;
    }
    }

    const int content = JoinWidths(parts, spacing);
    return content > 0 ? content + 2 * pad : 0;
}

void RenderSpectrum(Gdiplus::Graphics& g, const Gdiplus::RectF& area, const SpectrumView& spectrum, const Config& cfg,
                    const ItemDrawInfo& info)
{
    const int dpi = info.dpi;
    const int bw = (std::max)(1, ScalePx(cfg.barWidth, dpi));
    const int gap = ScalePx(cfg.barGap, dpi);
    const float top = area.Y;
    const float bottom = area.Y + area.Height;
    const float span = bottom - top;
    const int capacity = static_cast<int>((area.Width + gap) / (bw + gap));
    if (span < 2.0f || capacity <= 0)
        return;

    if (spectrum.idle && cfg.idleBehavior == IdleBehavior::Baseline)
    {
        // 基準底線：1–2 px，寬度與長條區相同
        const int bands = spectrum.bands > 0 ? spectrum.bands : cfg.bands;
        const int count = (std::min)(bands, capacity);
        const float line_h = static_cast<float>(std::clamp(ScalePx(1.5, dpi), 1, 2));
        const float line_w = static_cast<float>(count * (bw + gap) - gap);
        auto brush = MakeBarBrush(cfg, info, top, bottom);
        g.FillRectangle(brush.get(), Gdiplus::RectF(area.X, bottom - line_h, line_w, line_h));
        return;
    }
    if (spectrum.idle || spectrum.bands <= 0)
        return; // 收合／隱藏：呼叫端已經不保留頻譜區塊；還沒有任何分析結果時也不畫

    const int count = (std::min)(spectrum.bands, capacity);
    auto brush = MakeBarBrush(cfg, info, top, bottom);
    std::optional<Gdiplus::SolidBrush> peak_brush;
    if (cfg.peakEnabled)
        peak_brush.emplace(ToColor(PeakColor(cfg, info)));
    const float radius = static_cast<float>(ScalePx(cfg.barRadius, dpi));
    const float peak_h = static_cast<float>((std::max)(1, ScalePx(1, dpi)));

    for (int i = 0; i < count; ++i)
    {
        // 可容納的長條比頻段少時，把相鄰頻段合併（取最大值）
        const int first = i * spectrum.bands / count;
        const int last = (std::max)(first, (i + 1) * spectrum.bands / count - 1);
        float level = 0.0f;
        float peak = 0.0f;
        for (int b = first; b <= last; ++b)
        {
            level = (std::max)(level, spectrum.levels[b]);
            peak = (std::max)(peak, spectrum.peaks[b]);
        }

        const float x = area.X + static_cast<float>(i * (bw + gap));
        const float bh = std::clamp(level, 0.0f, 1.0f) * span;
        if (bh >= 0.5f)
            FillRoundRect(g, *brush, Gdiplus::RectF(x, bottom - bh, static_cast<float>(bw), bh), radius);
        if (peak_brush && peak > 0.0f)
        {
            // 峰值點畫在長條上方；與長條重疊時貼在長條頂端
            const float py = (std::max)(top, bottom - std::clamp(peak, 0.0f, 1.0f) * span - peak_h);
            g.FillRectangle(&*peak_brush, Gdiplus::RectF(x, py, static_cast<float>(bw), peak_h));
        }
    }
}

MediaView MakeMediaView(const MediaSnapshot& snapshot, const Config& cfg, std::wstring appName, std::wstring statusText)
{
    MediaView v;
    v.hasSession = snapshot.hasSession;
    v.status = snapshot.status;
    v.cover = snapshot.cover;
    const MediaFieldValues values = MakeMediaFieldValues(snapshot, std::move(appName), std::move(statusText));
    v.single = ExpandMediaTemplate(cfg.templateSingle, values);
    v.line1 = ExpandMediaTemplate(cfg.templateLine1, values);
    v.line2 = ExpandMediaTemplate(cfg.templateLine2, values);
    // 結果為空時顯示「無媒體時的提示文字」（A.4）；雙行時只有兩行都空才換，第二行空時第一行置中（4.3）
    if (v.single.empty())
        v.single = cfg.noMediaText;
    if (v.line1.empty() && v.line2.empty())
        v.line1 = cfg.noMediaText;
    return v;
}

Gdiplus::Bitmap* CoverCache::Get(const std::shared_ptr<const CoverImage>& source, int side, int radius)
{
    constexpr size_t kMaxEntries = 6; // 封面 × 少數幾種尺寸（工作列、主視窗、切片、MediaCover）
    if (!source || side <= 0 || source->width <= 0 || source->height <= 0 ||
        source->pixels.size() < static_cast<size_t>(source->width) * source->height * 4)
        return nullptr;
    ++m_tick;
    for (auto& e : m_entries)
    {
        if (e.source == source && e.side == side && e.radius == radius)
        {
            e.lastUse = m_tick;
            return e.bitmap.get();
        }
    }

    auto bitmap = std::make_unique<Gdiplus::Bitmap>(side, side, PixelFormat32bppPARGB);
    if (bitmap->GetLastStatus() != Gdiplus::Ok)
        return nullptr;
    {
        Gdiplus::Bitmap src(source->width, source->height, source->width * 4, PixelFormat32bppPARGB,
                            const_cast<BYTE*>(source->pixels.data()));
        // 非正方形的封面（例如影片縮圖）置中裁成正方形
        const int crop = (std::min)(source->width, source->height);
        const int sx = (source->width - crop) / 2;
        const int sy = (source->height - crop) / 2;
        Gdiplus::Bitmap scaled(side, side, PixelFormat32bppPARGB);
        {
            Gdiplus::Graphics sg(&scaled);
            sg.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
            sg.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            sg.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
            Gdiplus::ImageAttributes attr;
            attr.SetWrapMode(Gdiplus::WrapModeTileFlipXY); // 邊緣不混入外圍的透明像素
            sg.DrawImage(&src, Gdiplus::Rect(0, 0, side, side), sx, sy, crop, crop, Gdiplus::UnitPixel, &attr);
        }
        // 以材質筆刷填滿圓角矩形：圓角邊緣也有抗鋸齒（裁切區域沒有）
        Gdiplus::Graphics g(bitmap.get());
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::TextureBrush brush(&scaled);
        FillRoundRect(g, brush, Gdiplus::RectF(0.0f, 0.0f, static_cast<float>(side), static_cast<float>(side)),
                      static_cast<float>(radius));
    }

    if (m_entries.size() >= kMaxEntries)
    {
        auto oldest = std::min_element(m_entries.begin(), m_entries.end(),
                                       [](const Entry& a, const Entry& b) { return a.lastUse < b.lastUse; });
        m_entries.erase(oldest);
    }
    m_entries.push_back(Entry{ source, side, radius, std::move(bitmap), m_tick });
    return m_entries.back().bitmap.get();
}

void RenderStatusIcon(Gdiplus::Graphics& g, const Gdiplus::RectF& box, PlaybackState state, COLORREF color)
{
    const float s = (std::min)(box.Width, box.Height);
    if (s < 2.0f)
        return;
    const float x = box.X + (box.Width - s) / 2.0f;
    const float y = box.Y + (box.Height - s) / 2.0f;
    Gdiplus::SolidBrush brush(ToColor(color));
    switch (state)
    {
    case PlaybackState::Playing:
    {
        const Gdiplus::PointF tri[3]{ { x + 0.22f * s, y + 0.14f * s },
                                      { x + 0.22f * s, y + 0.86f * s },
                                      { x + 0.86f * s, y + 0.50f * s } };
        g.FillPolygon(&brush, tri, 3);
        break;
    }
    case PlaybackState::Paused:
    {
        const float bw = 0.24f * s;
        g.FillRectangle(&brush, Gdiplus::RectF(x + 0.18f * s, y + 0.16f * s, bw, 0.68f * s));
        g.FillRectangle(&brush, Gdiplus::RectF(x + 0.58f * s, y + 0.16f * s, bw, 0.68f * s));
        break;
    }
    case PlaybackState::Stopped:
    default: g.FillRectangle(&brush, Gdiplus::RectF(x + 0.2f * s, y + 0.2f * s, 0.6f * s, 0.6f * s)); break;
    }
}

void RenderCover(Gdiplus::Graphics& g, int x, int y, int side, const MediaView& media, const Config& cfg,
                 const ItemDrawInfo& info, CoverCache& covers)
{
    if (side <= 0)
        return;
    const int radius = ScalePx(cfg.coverRadius, info.dpi);
    if (Gdiplus::Bitmap* bmp = covers.Get(media.cover, side, radius))
    {
        // 已經是目標尺寸：1:1 複製，不重新取樣
        const auto interpolation = g.GetInterpolationMode();
        const auto offset = g.GetPixelOffsetMode();
        g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.DrawImage(bmp, Gdiplus::Rect(x, y, side, side), 0, 0, side, side, Gdiplus::UnitPixel);
        g.SetInterpolationMode(interpolation);
        g.SetPixelOffsetMode(offset);
        return;
    }

    // 沒有封面：以文字顏色畫內建的音符圖示（A.6）
    const float s = static_cast<float>(side);
    const float fx = static_cast<float>(x);
    const float fy = static_cast<float>(y);
    Gdiplus::SolidBrush background(ToColor(info.textColor, 40));
    FillRoundRect(g, background, Gdiplus::RectF(fx, fy, s, s), static_cast<float>(radius));
    Gdiplus::SolidBrush note(ToColor(info.textColor, 210));
    g.FillEllipse(&note, Gdiplus::RectF(fx + 0.24f * s, fy + 0.60f * s, 0.30f * s, 0.22f * s));
    g.FillRectangle(&note, Gdiplus::RectF(fx + 0.47f * s, fy + 0.18f * s, (std::max)(1.0f, 0.07f * s), 0.54f * s));
    const Gdiplus::PointF flag[4]{ { fx + 0.50f * s, fy + 0.18f * s },
                                   { fx + 0.76f * s, fy + 0.30f * s },
                                   { fx + 0.76f * s, fy + 0.42f * s },
                                   { fx + 0.50f * s, fy + 0.31f * s } };
    g.FillPolygon(&note, flag, 4);
}

void RenderItem(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const Config& cfg,
                const SpectrumView& spectrum, const MediaView& media, CoverCache& covers)
{
    const int w = info.rect.right - info.rect.left;
    const int h = info.rect.bottom - info.rect.top;
    if (w <= 2 || h <= 2)
        return;
    const int dpi = info.dpi;
    const ItemLayoutConfig& layout = cfg.Layout(kind);
    const int margin = ScalePx(kCoverSafeMargin96, dpi);
    const int spacing = ScalePx(layout.spacing, dpi);
    const bool show_spectrum = cfg.spectrumEnabled && !SpectrumCollapsed(cfg, spectrum.idle);

    // 依項目決定要排的元素（單行；切片以未配對方式顯示，4.6.5）
    std::vector<RowElement> row;
    auto add_line_content = [&](DoubleLineContent c)
    {
        switch (c)
        {
        case DoubleLineContent::IconAndLine1:
            if (cfg.statusIconEnabled)
                row.push_back({ RowSlot::Icon });
            if (cfg.textEnabled)
                row.push_back({ RowSlot::Text, &media.line1 });
            break;
        case DoubleLineContent::Line2:
            if (cfg.textEnabled)
                row.push_back({ RowSlot::Text, &media.line2 });
            break;
        case DoubleLineContent::Spectrum:
            if (show_spectrum)
                row.push_back({ RowSlot::Spectrum });
            break;
        case DoubleLineContent::None:
        default: break;
        }
    };
    switch (kind)
    {
    case ItemKind::MediaPanel:
        for (const auto& slot : cfg.panelElements)
        {
            if (!slot.enabled)
                continue;
            switch (slot.element)
            {
            case PanelElement::Cover:
                if (cfg.coverEnabled)
                    row.push_back({ RowSlot::Cover });
                break;
            case PanelElement::StatusIcon:
                if (cfg.statusIconEnabled)
                    row.push_back({ RowSlot::Icon });
                break;
            case PanelElement::Text:
                if (cfg.textEnabled)
                    row.push_back({ RowSlot::Text, &media.single });
                break;
            case PanelElement::Spectrum:
                if (show_spectrum)
                    row.push_back({ RowSlot::Spectrum });
                break;
            }
        }
        break;
    case ItemKind::MediaInfo:
        if (cfg.statusIconEnabled)
            row.push_back({ RowSlot::Icon });
        if (cfg.textEnabled)
            row.push_back({ RowSlot::Text, &media.single });
        break;
    case ItemKind::MediaCover: row.push_back({ RowSlot::Cover }); break;
    case ItemKind::AudioSpectrum:
        if (show_spectrum)
            row.push_back({ RowSlot::Spectrum });
        break;
    case ItemKind::MediaPanelTop:
    {
        const bool cover = cfg.coverEnabled && cfg.doubleCover != DoubleCoverPosition::None;
        if (cover && cfg.doubleCover == DoubleCoverPosition::Left)
            row.push_back({ RowSlot::Cover });
        add_line_content(cfg.doubleLine1);
        if (cover && cfg.doubleCover == DoubleCoverPosition::Right)
            row.push_back({ RowSlot::Cover });
        break;
    }
    case ItemKind::MediaPanelBottom: add_line_content(cfg.doubleLine2); break;
    }
    if (row.empty())
        return;

    // 寬度：封面、圖示、頻譜固定，文字分配剩下的空間。
    // 不足時依 4.4 的順序：先壓縮文字，再縮減頻譜，最後隱藏封面。
    const int pad = ScalePx(layout.padding, dpi);
    const int avail = w - 2 * pad;
    for (auto& e : row)
    {
        switch (e.slot)
        {
        case RowSlot::Cover: e.width = CoverSidePx(h, dpi); break;
        case RowSlot::Icon: e.width = StatusIconWidthPx(h); break;
        case RowSlot::Spectrum: e.width = SpectrumWidthPx(cfg, dpi); break;
        case RowSlot::Text: e.width = 0; break;
        }
    }
    auto fixed_total = [&]
    {
        int total = 0;
        int count = 0;
        for (const auto& e : row)
        {
            if (e.slot == RowSlot::Text || e.width <= 0)
                continue;
            total += e.width;
            ++count;
        }
        return total + (count > 1 ? spacing * (count - 1) : 0);
    };
    for (auto& e : row)
    {
        const int overflow = fixed_total() - avail;
        if (overflow > 0 && e.slot == RowSlot::Spectrum)
            e.width -= (std::min)(overflow, e.width);
    }
    for (auto& e : row)
    {
        if (fixed_total() > avail && e.slot == RowSlot::Cover)
            e.width = 0;
    }
    int fixed_count = 0;
    for (const auto& e : row)
        fixed_count += (e.slot != RowSlot::Text && e.width > 0) ? 1 : 0;
    for (auto& e : row)
    {
        if (e.slot != RowSlot::Text)
            continue;
        const int gap = fixed_count > 0 ? spacing : 0;
        e.width = (std::max)(0, avail - fixed_total() - gap);
        break; // 每列最多一段文字
    }

    std::optional<ItemFont> font;
    const COLORREF icon_color = StatusIconColor(cfg, info);
    int x = pad;
    bool first = true;
    for (const auto& e : row)
    {
        if (e.width <= 0)
            continue;
        if (!first)
            x += spacing;
        first = false;
        switch (e.slot)
        {
        case RowSlot::Cover: RenderCover(g, x, margin, e.width, media, cfg, info, covers); break;
        case RowSlot::Icon:
            if (media.hasSession)
            {
                const float s = static_cast<float>(e.width);
                RenderStatusIcon(g, Gdiplus::RectF(static_cast<float>(x), (h - s) / 2.0f, s, s), media.status,
                                 icon_color);
            }
            break;
        case RowSlot::Spectrum:
            RenderSpectrum(g,
                           Gdiplus::RectF(static_cast<float>(x), static_cast<float>(margin), static_cast<float>(e.width),
                                          static_cast<float>(h - 2 * margin)),
                           spectrum, cfg, info);
            break;
        case RowSlot::Text:
            if (e.text != nullptr && !e.text->empty())
            {
                if (!font)
                    font.emplace(info);
                DrawTextLine(g, *e.text,
                             Gdiplus::RectF(static_cast<float>(x), 0.0f, static_cast<float>(e.width),
                                            static_cast<float>(h)),
                             font->Get(), info.textColor);
            }
            break;
        }
        x += e.width;
    }
}

} // namespace av
