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

// hDC 目前選入的字型（C.2）；取不到時使用 Segoe UI。雙行版面可依行高等比例縮小（下限 7pt）。
class ItemFont
{
public:
    explicit ItemFont(const ItemDrawInfo& info) : m_dpi(info.dpi > 0 ? info.dpi : 96)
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
        m_fallback.emplace(L"Segoe UI", 12.0f * m_dpi / 96.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        m_font = &*m_fallback;
    }
    ItemFont(const ItemFont&) = delete;
    ItemFont& operator=(const ItemFont&) = delete;

    const Gdiplus::Font* Get() const { return m_font; }
    float LineHeight(const Gdiplus::Graphics& g) const { return m_font->GetHeight(&g); }

    // 讓行高不超過 rowHeight（等比例縮小，字號下限 7pt）；不需要縮小時回傳原字型
    const Gdiplus::Font* FitTo(const Gdiplus::Graphics& g, float rowHeight)
    {
        const float line = LineHeight(g);
        if (line <= 0.0f || line <= rowHeight)
            return m_font;
        const float em_px = m_font->GetSize() * PixelsPerUnit(m_font->GetUnit());
        const float min_px = kMinDoubleLineFontPt * static_cast<float>(m_dpi) / 72.0f;
        float scale = rowHeight / line;
        if (em_px > 0.0f && em_px * scale < min_px)
            scale = min_px / em_px;
        if (scale >= 1.0f)
            return m_font;
        Gdiplus::FontFamily family;
        if (m_font->GetFamily(&family) != Gdiplus::Ok)
            return m_font;
        m_scaled.emplace(&family, m_font->GetSize() * scale, m_font->GetStyle(), m_font->GetUnit());
        if (m_scaled->GetLastStatus() != Gdiplus::Ok)
        {
            m_scaled.reset();
            return m_font;
        }
        return &*m_scaled;
    }

private:
    float PixelsPerUnit(Gdiplus::Unit unit) const
    {
        const float dpi = static_cast<float>(m_dpi);
        switch (unit)
        {
        case Gdiplus::UnitPoint: return dpi / 72.0f;
        case Gdiplus::UnitInch: return dpi;
        case Gdiplus::UnitDocument: return dpi / 300.0f;
        case Gdiplus::UnitMillimeter: return dpi / 25.4f;
        default: return 1.0f; // UnitPixel、UnitWorld
        }
    }

    int m_dpi;
    std::optional<Gdiplus::Font> m_hdcFont;
    std::optional<Gdiplus::Font> m_fallback;
    std::optional<Gdiplus::Font> m_scaled;
    const Gdiplus::Font* m_font{};
};

// 文字一律用同一種格式量測與繪製：緊貼字形（不加 GDI+ 預設的左右留白）、不換行、垂直置中
void SetupTextFormat(Gdiplus::StringFormat& sf)
{
    sf.SetFormatFlags(sf.GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap |
                      Gdiplus::StringFormatFlagsMeasureTrailingSpaces | Gdiplus::StringFormatFlagsNoClip);
    sf.SetAlignment(Gdiplus::StringAlignmentNear);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetTrimming(Gdiplus::StringTrimmingNone);
}

float MeasureTextWidth(const Gdiplus::Graphics& g, const std::wstring& text, const Gdiplus::Font* font)
{
    Gdiplus::StringFormat sf(Gdiplus::StringFormat::GenericTypographic());
    SetupTextFormat(sf);
    Gdiplus::RectF bounds;
    g.MeasureString(text.c_str(), static_cast<INT>(text.size()), font, Gdiplus::PointF(0.0f, 0.0f), &sf, &bounds);
    return bounds.Width;
}

// 在 rect 內畫一行文字；x 是文字起點（可以在 rect 左邊之外，跑馬燈用），超出 rect 的部分由呼叫端裁切
void DrawTextAt(Gdiplus::Graphics& g, const std::wstring& text, float x, const Gdiplus::RectF& rect,
                const Gdiplus::Font* font, const Gdiplus::Brush& brush)
{
    Gdiplus::StringFormat sf(Gdiplus::StringFormat::GenericTypographic());
    SetupTextFormat(sf);
    // 版面矩形取很寬，避免 GDI+ 因為矩形不夠寬而截斷
    const Gdiplus::RectF layout(x, rect.Y, 100000.0f, rect.Height);
    g.DrawString(text.c_str(), static_cast<INT>(text.size()), font, layout, &sf, &brush);
}

// 放不下又不捲動（皮膚預覽）：以省略號結尾
void DrawTextEllipsis(Gdiplus::Graphics& g, const std::wstring& text, const Gdiplus::RectF& rect,
                      const Gdiplus::Font* font, const Gdiplus::Brush& brush)
{
    Gdiplus::StringFormat sf(Gdiplus::StringFormat::GenericTypographic());
    SetupTextFormat(sf);
    sf.SetFormatFlags(sf.GetFormatFlags() & ~Gdiplus::StringFormatFlagsNoClip);
    sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    g.DrawString(text.c_str(), static_cast<INT>(text.size()), font, rect, &sf, &brush);
}

// 兩端淡出：把 PARGB 圖層左右 fade px 內的像素（四個通道都是預乘值）依距離等比例縮小
void ApplyEdgeFade(Gdiplus::Bitmap& layer, int fade, bool left, bool right)
{
    const int w = static_cast<int>(layer.GetWidth());
    const int h = static_cast<int>(layer.GetHeight());
    fade = (std::min)(fade, w / 2);
    if (fade <= 0 || (!left && !right))
        return;
    Gdiplus::Rect all(0, 0, w, h);
    Gdiplus::BitmapData data{};
    if (layer.LockBits(&all, Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeWrite, PixelFormat32bppPARGB, &data) !=
        Gdiplus::Ok)
        return;
    for (int y = 0; y < h; ++y)
    {
        auto* row = reinterpret_cast<BYTE*>(data.Scan0) + static_cast<ptrdiff_t>(y) * data.Stride;
        for (int i = 0; i < fade; ++i)
        {
            const float f = (static_cast<float>(i) + 0.5f) / static_cast<float>(fade);
            auto scale = [&](int x)
            {
                BYTE* px = row + x * 4;
                for (int c = 0; c < 4; ++c)
                    px[c] = static_cast<BYTE>(px[c] * f + 0.5f);
            };
            if (left)
                scale(i);
            if (right)
                scale(w - 1 - i);
        }
    }
    layer.UnlockBits(&data);
}

enum class Slot
{
    Cover,
    Icon,
    Text,
    Spectrum,
};

struct Element
{
    Slot slot{};
    const std::wstring* text{};
    int width{};
};
using Row = std::vector<Element>;

// 這一列有沒有東西可畫（空字串的文字不算）
bool RowHasContent(const Row& row)
{
    for (const auto& e : row)
        if (e.slot != Slot::Text || (e.text != nullptr && !e.text->empty()))
            return true;
    return false;
}

// 一次 RenderItem 的繪製狀態：座標都在「畫布」上（未配對的項目畫布就是項目本身）
class ItemPainter
{
public:
    ItemPainter(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const RenderInputs& in)
        : m_g(g), m_info(info), m_in(in), m_cfg(in.cfg), m_dpi(info.dpi), m_font(info), m_owner(kind)
    {
        m_margin = ScalePx(kCoverSafeMargin96, m_dpi);
        UseLayout(IsSlice(kind) ? ItemKind::MediaPanelTop : kind); // 兩片切片共用上片的版面設定（與寬度計算一致）
        m_showSpectrum = m_cfg.spectrumEnabled && !SpectrumCollapsed(m_cfg, in.spectrum.idle);
        m_textFont = m_font.Get();
        m_marquee = MakeMarqueeParams(m_cfg, m_dpi);
        m_visible = RECT{ 0, 0, info.rect.right - info.rect.left, info.rect.bottom - info.rect.top };
    }

    void UseLayout(ItemKind kind)
    {
        const ItemLayoutConfig& layout = m_cfg.Layout(kind);
        m_pad = ScalePx(layout.padding, m_dpi);
        m_spacing = ScalePx(layout.spacing, m_dpi);
    }
    // 跑馬燈狀態的擁有者（已配對的切片共用上片的狀態）
    void SetMarqueeOwner(ItemKind owner) { m_owner = owner; }
    // 這一片在畫布上實際可見的範圍：範圍外的元素不畫
    void SetVisible(const RECT& visible) { m_visible = visible; }

    float LineHeight() const { return m_font.LineHeight(m_g); }
    RenderResult& Result() { return m_result; }

    // ---- 各種內容 ----
    Row PanelSingleRow() const
    {
        Row row;
        for (const auto& slot : m_cfg.panelElements)
        {
            if (!slot.enabled)
                continue;
            switch (slot.element)
            {
            case PanelElement::Cover:
                if (m_cfg.coverEnabled)
                    row.push_back({ Slot::Cover });
                break;
            case PanelElement::StatusIcon:
                if (m_cfg.statusIconEnabled)
                    row.push_back({ Slot::Icon });
                break;
            case PanelElement::Text:
                if (m_cfg.textEnabled)
                    row.push_back({ Slot::Text, &m_in.media.single });
                break;
            case PanelElement::Spectrum:
                if (m_showSpectrum)
                    row.push_back({ Slot::Spectrum });
                break;
            }
        }
        return row;
    }

    Row IconAndText(const std::wstring& text) const
    {
        Row row;
        if (m_cfg.statusIconEnabled)
            row.push_back({ Slot::Icon });
        if (m_cfg.textEnabled)
            row.push_back({ Slot::Text, &text });
        return row;
    }

    Row TextOnly(const std::wstring& text) const
    {
        Row row;
        if (m_cfg.textEnabled)
            row.push_back({ Slot::Text, &text });
        return row;
    }

    Row SpectrumOnly() const
    {
        Row row;
        if (m_showSpectrum)
            row.push_back({ Slot::Spectrum });
        return row;
    }

    // 「雙行版面」某一行的內容（4.4）
    Row LineRow(DoubleLineContent c) const
    {
        switch (c)
        {
        case DoubleLineContent::IconAndLine1: return IconAndText(m_in.media.line1);
        case DoubleLineContent::Line2: return TextOnly(m_in.media.line2);
        case DoubleLineContent::Spectrum: return SpectrumOnly();
        case DoubleLineContent::None:
        default: return {};
        }
    }

    // ---- 版面 ----
    // 單行：整個畫布一列
    void DrawSingle(Row row, int canvasW, int canvasH)
    {
        LayoutRow(row, canvasW - 2 * m_pad, canvasH);
        DrawRow(row, m_pad, 0, canvasH, 0);
    }

    // 雙行：封面跨兩行（或不顯示），兩列各自排列；只有一列有內容時，它在整個畫布高度內垂直置中（4.3）
    void DrawDouble(Row row1, Row row2, DoubleCoverPosition coverPos, int canvasW, int canvasH, int row1Top, int row1H,
                    int row2Top, int row2H)
    {
        const int row_size = (std::max)(1, (std::min)(row1H, row2H)); // 一般列高：圖示大小與字型縮放以此為準
        m_textFont = m_font.FitTo(m_g, static_cast<float>(row_size));

        const int content_w = canvasW - 2 * m_pad;
        int side = (coverPos != DoubleCoverPosition::None && m_cfg.coverEnabled) ? CoverSidePx(canvasH, m_dpi) : 0;
        if (side > 0)
        {
            // 版面不足時最後才隱藏封面（4.4）：文字與頻譜都可以縮到 0，只有圖示不能縮
            const int rows_avail = content_w - side - m_spacing;
            const int need = (std::max)(MinRowWidth(row1, row_size), MinRowWidth(row2, row_size));
            if (rows_avail < need || rows_avail <= 0)
                side = 0;
        }
        int rows_x = m_pad;
        int rows_w = content_w;
        if (side > 0)
        {
            rows_w -= side + m_spacing;
            int cover_x = m_pad;
            if (coverPos == DoubleCoverPosition::Left)
                rows_x += side + m_spacing;
            else
                cover_x = m_pad + rows_w + m_spacing;
            const int cover_y = (canvasH - side) / 2;
            if (Intersects(cover_x, cover_y, side, side))
                RenderCover(m_g, cover_x, cover_y, side, m_in.media, m_cfg, m_info, m_in.covers);
        }

        const bool has1 = RowHasContent(row1);
        const bool has2 = RowHasContent(row2);
        if (has1 && !has2)
        {
            row1Top = 0;
            row1H = canvasH;
        }
        else if (has2 && !has1)
        {
            row2Top = 0;
            row2H = canvasH;
        }
        if (has1)
        {
            LayoutRow(row1, rows_w, row_size);
            DrawRow(row1, rows_x, row1Top, row1H, 0);
        }
        if (has2)
        {
            LayoutRow(row2, rows_w, row_size);
            DrawRow(row2, rows_x, row2Top, row2H, 1);
        }
    }

private:
    int FixedWidth(Slot slot, int sizeH) const
    {
        switch (slot)
        {
        case Slot::Cover: return CoverSidePx(sizeH, m_dpi);
        case Slot::Icon: return StatusIconWidthPx(sizeH);
        case Slot::Spectrum: return SpectrumWidthPx(m_cfg, m_dpi);
        case Slot::Text:
        default: return 0;
        }
    }

    // 只計算不能縮的元素（圖示）
    int MinRowWidth(const Row& row, int sizeH) const
    {
        int total = 0;
        for (const auto& e : row)
            if (e.slot == Slot::Icon)
                total += FixedWidth(e.slot, sizeH);
        return total;
    }

    // 分配寬度：封面、圖示、頻譜固定，文字分配剩下的空間。
    // 不足時依 4.4 的順序：先壓縮文字（跑馬燈），再縮減頻譜，最後隱藏封面。
    void LayoutRow(Row& row, int avail, int sizeH) const
    {
        for (auto& e : row)
            e.width = FixedWidth(e.slot, sizeH);
        auto fixed_total = [&]
        {
            int total = 0;
            int count = 0;
            for (const auto& e : row)
            {
                if (e.slot == Slot::Text || e.width <= 0)
                    continue;
                total += e.width;
                ++count;
            }
            return total + (count > 1 ? m_spacing * (count - 1) : 0);
        };
        for (auto& e : row)
        {
            const int overflow = fixed_total() - avail;
            if (overflow > 0 && e.slot == Slot::Spectrum)
                e.width -= (std::min)(overflow, e.width);
        }
        for (auto& e : row)
        {
            if (fixed_total() > avail && e.slot == Slot::Cover)
                e.width = 0;
        }
        int fixed_count = 0;
        for (const auto& e : row)
            fixed_count += (e.slot != Slot::Text && e.width > 0) ? 1 : 0;
        for (auto& e : row)
        {
            if (e.slot != Slot::Text)
                continue;
            const int gap = fixed_count > 0 ? m_spacing : 0;
            e.width = (std::max)(0, avail - fixed_total() - gap);
            break; // 每列最多一段文字
        }
    }

    void DrawRow(const Row& row, int x0, int top, int h, int marqueeRow)
    {
        const COLORREF icon_color = StatusIconColor(m_cfg, m_info);
        int x = x0;
        bool first = true;
        for (const auto& e : row)
        {
            if (e.width <= 0)
                continue;
            if (!first)
                x += m_spacing;
            first = false;
            if (Intersects(x, top, e.width, h))
            {
                switch (e.slot)
                {
                case Slot::Cover:
                    RenderCover(m_g, x, top + (h - e.width) / 2, e.width, m_in.media, m_cfg, m_info, m_in.covers);
                    break;
                case Slot::Icon:
                    if (m_in.media.hasSession)
                    {
                        const float s = static_cast<float>(e.width);
                        RenderStatusIcon(m_g, Gdiplus::RectF(static_cast<float>(x), top + (h - s) / 2.0f, s, s),
                                         m_in.media.status, icon_color);
                    }
                    break;
                case Slot::Spectrum:
                    RenderSpectrum(m_g,
                                   Gdiplus::RectF(static_cast<float>(x), static_cast<float>(top + m_margin),
                                                  static_cast<float>(e.width), static_cast<float>(h - 2 * m_margin)),
                                   m_in.spectrum, m_cfg, m_info);
                    break;
                case Slot::Text:
                    if (e.text != nullptr && !e.text->empty())
                        DrawTextRun(*e.text, x, top, e.width, h, marqueeRow);
                    break;
                }
            }
            x += e.width;
        }
    }

    // 一段文字：放得下就靠左畫；放不下就跑馬燈（A.5），沒有跑馬燈狀態時以省略號結尾
    void DrawTextRun(const std::wstring& text, int x, int top, int w, int h, int marqueeRow)
    {
        if (w < 1 || h < 1)
            return;
        const Gdiplus::Font* font = m_textFont;
        const Gdiplus::RectF rect(static_cast<float>(x), static_cast<float>(top), static_cast<float>(w),
                                  static_cast<float>(h));
        Gdiplus::SolidBrush brush(ToColor(m_info.textColor));

        MarqueeState* st = m_in.marquees != nullptr ? &m_in.marquees->At(m_info.target, m_owner, marqueeRow) : nullptr;
        float text_w = 0.0f;
        if (st != nullptr)
        {
            st->Update(text, m_info.frameTimeMs, m_info.frame);
            if (!st->measured || st->fontSize != font->GetSize())
            {
                st->textWidth = MeasureTextWidth(m_g, text, font);
                st->fontSize = font->GetSize();
                st->measured = true;
            }
            text_w = st->textWidth;
        }
        else
        {
            text_w = MeasureTextWidth(m_g, text, font);
        }

        if (text_w <= rect.Width + 0.5f)
        {
            if (st != nullptr)
                st->overflow = false;
            DrawTextAt(m_g, text, rect.X, rect, font, brush);
            return;
        }
        if (st == nullptr)
        {
            DrawTextEllipsis(m_g, text, rect, font, brush);
            return;
        }

        if (!st->overflow)
        {
            st->overflow = true; // 由放得下變成放不下：從起點開始
            st->startMs = m_info.frameTimeMs;
        }
        m_result.scrolling = true;
        const double offset_d = MarqueeOffset(m_info.frameTimeMs - st->startMs, text_w, rect.Width, m_marquee);
        const float offset = static_cast<float>(std::floor(offset_d)); // 整數像素：避免字形在格線間抖動
        const float second = text_w + static_cast<float>(m_marquee.gapPx);

        if (!m_cfg.marqueeFadeEdges)
        {
            const Gdiplus::GraphicsState state = m_g.Save();
            m_g.IntersectClip(rect);
            DrawTextAt(m_g, text, rect.X - offset, rect, font, brush);
            DrawTextAt(m_g, text, rect.X - offset + second, rect, font, brush);
            m_g.Restore(state);
            return;
        }

        // 淡出遮罩：先畫到透明圖層、縮小兩端的預乘像素，再疊到畫布上
        Gdiplus::Bitmap layer(w, h, PixelFormat32bppPARGB);
        if (layer.GetLastStatus() != Gdiplus::Ok)
            return;
        {
            Gdiplus::Graphics lg(&layer);
            lg.Clear(Gdiplus::Color(0, 0, 0, 0));
            lg.SetTextRenderingHint(m_g.GetTextRenderingHint());
            lg.SetPixelOffsetMode(m_g.GetPixelOffsetMode());
            const Gdiplus::RectF local(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
            DrawTextAt(lg, text, -offset, local, font, brush);
            DrawTextAt(lg, text, -offset + second, local, font, brush);
        }
        // 停在起點時左邊是文字開頭，不淡出
        ApplyEdgeFade(layer, ScalePx(kMarqueeFade96, m_dpi), offset > 0.0f, true);
        const auto interpolation = m_g.GetInterpolationMode();
        m_g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        m_g.DrawImage(&layer, Gdiplus::Rect(x, top, w, h), 0, 0, w, h, Gdiplus::UnitPixel);
        m_g.SetInterpolationMode(interpolation);
    }

    bool Intersects(int x, int y, int w, int h) const
    {
        const RECT r{ x, y, x + w, y + h };
        RECT out{};
        return IntersectRect(&out, &r, &m_visible) != FALSE;
    }

    Gdiplus::Graphics& m_g;
    const ItemDrawInfo& m_info;
    const RenderInputs& m_in;
    const Config& m_cfg;
    int m_dpi;
    ItemFont m_font;
    const Gdiplus::Font* m_textFont{};
    ItemKind m_owner;
    RECT m_visible{};
    int m_margin{};
    int m_pad{};
    int m_spacing{};
    bool m_showSpectrum{};
    MarqueeParams m_marquee{};
    RenderResult m_result{};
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

int ComputeItemWidthPx(ItemKind kind, const Config& cfg, int itemHeightPx, int dpi, bool idle, bool doubleLine)
{
    if (ItemHidden(cfg, idle))
        return 0;
    // 兩片切片的寬度必須相同：都使用上片的版面設定（配對後也是以上片的設定繪製）
    const ItemLayoutConfig& layout = cfg.Layout(IsSlice(kind) ? ItemKind::MediaPanelTop : kind);
    const int h = (std::max)(itemHeightPx, 1);
    const int pad = ScalePx(layout.padding, dpi);
    const int spacing = ScalePx(layout.spacing, dpi);
    const int text = cfg.textEnabled ? ScalePx(cfg.textMaxWidth, dpi) : 0;
    const int spectrum = (cfg.spectrumEnabled && !SpectrumCollapsed(cfg, idle)) ? SpectrumWidthPx(cfg, dpi) : 0;
    auto icon_for = [&](int rowH) { return cfg.statusIconEnabled ? StatusIconWidthPx(rowH) : 0; };
    const int icon = icon_for(h);

    // 雙行版面：封面（跨兩行）+ 兩行內容中較寬的一行（4.4）
    auto double_parts = [&](int canvasH, int rowH) -> std::vector<int>
    {
        const int cover =
            (cfg.doubleCover != DoubleCoverPosition::None && cfg.coverEnabled) ? CoverSidePx(canvasH, dpi) : 0;
        const int row_icon = icon_for(rowH);
        auto line_width = [&](DoubleLineContent c)
        {
            switch (c)
            {
            case DoubleLineContent::IconAndLine1: return JoinWidths({ row_icon, text }, spacing);
            case DoubleLineContent::Line2: return text;
            case DoubleLineContent::Spectrum: return spectrum;
            case DoubleLineContent::None:
            default: return 0;
            }
        };
        return { cover, (std::max)(line_width(cfg.doubleLine1), line_width(cfg.doubleLine2)) };
    };

    std::vector<int> parts;
    switch (kind)
    {
    case ItemKind::MediaPanel:
        if (doubleLine)
        {
            parts = double_parts(h, h / 2);
            break;
        }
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
    case ItemKind::MediaInfo: parts = { doubleLine ? icon_for(h / 2) : icon, text }; break;
    case ItemKind::MediaCover: parts = { CoverSidePx(h, dpi) }; break; // 這個項目本身就是封面，不看封面開關
    case ItemKind::AudioSpectrum: parts = { spectrum }; break;
    case ItemKind::MediaPanelTop:
    case ItemKind::MediaPanelBottom:
        // 畫布高度以「兩片 + 1 px 間隙」估計（工作列實測間隙 1 px）
        parts = double_parts(2 * h + 1, h);
        break;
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

bool UseDoubleLine(LayoutMode mode, int heightPx, float lineHeightPx, int dpi)
{
    switch (mode)
    {
    case LayoutMode::Single: return false;
    case LayoutMode::Double: return true;
    case LayoutMode::Auto:
    default: return lineHeightPx > 0.0f && heightPx >= 2.0f * lineHeightPx + 2 * ScalePx(kCoverSafeMargin96, dpi);
    }
}

RenderResult RenderItem(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const RenderInputs& in)
{
    const int w = info.rect.right - info.rect.left;
    const int h = info.rect.bottom - info.rect.top;
    if (w <= 2 || h <= 2)
        return {};
    const Config& cfg = in.cfg;
    ItemPainter p(g, kind, info, in);
    const int half = h / 2;

    switch (kind)
    {
    case ItemKind::MediaPanel:
        if (UseDoubleLine(cfg.Layout(kind).mode, h, p.LineHeight(), info.dpi))
        {
            p.Result().doubleLine = true;
            p.DrawDouble(p.LineRow(cfg.doubleLine1), p.LineRow(cfg.doubleLine2), cfg.doubleCover, w, h, 0, half, half,
                         h - half);
        }
        else
        {
            p.DrawSingle(p.PanelSingleRow(), w, h);
        }
        break;
    case ItemKind::MediaInfo:
        if (UseDoubleLine(cfg.Layout(kind).mode, h, p.LineHeight(), info.dpi))
        {
            // 第一行：狀態圖示 + 雙行第一行模板；第二行：雙行第二行模板（4.3）
            p.Result().doubleLine = true;
            p.DrawDouble(p.IconAndText(in.media.line1), p.TextOnly(in.media.line2), DoubleCoverPosition::None, w, h, 0,
                         half, half, h - half);
        }
        else
        {
            p.DrawSingle(p.IconAndText(in.media.single), w, h);
        }
        break;
    case ItemKind::MediaCover: p.DrawSingle(Row{ { Slot::Cover } }, w, h); break; // 這個項目本身就是封面，不看封面開關
    case ItemKind::AudioSpectrum: p.DrawSingle(p.SpectrumOnly(), w, h); break;
    case ItemKind::MediaPanelTop:
    case ItemKind::MediaPanelBottom:
        if (in.slice != nullptr)
        {
            // 已配對：兩片都以上片的版面設定與跑馬燈狀態，畫同一張虛擬畫布中屬於自己的那一段（4.6.4）
            const SliceCanvas& c = *in.slice;
            p.SetMarqueeOwner(ItemKind::MediaPanelTop);
            p.SetVisible(RECT{ c.offsetX, c.offsetY, c.offsetX + w, c.offsetY + h });
            const Gdiplus::GraphicsState state = g.Save();
            g.TranslateTransform(static_cast<float>(-c.offsetX), static_cast<float>(-c.offsetY));
            p.DrawDouble(p.LineRow(cfg.doubleLine1), p.LineRow(cfg.doubleLine2), cfg.doubleCover, c.width, c.height,
                         c.row1Top, c.row1Height, c.row2Top, c.row2Height);
            g.Restore(state);
        }
        else if (kind == ItemKind::MediaPanelTop)
        {
            // 未配對的上片：單行顯示第一行的內容，含小封面（4.6.5）
            Row row;
            const bool cover = cfg.coverEnabled && cfg.doubleCover != DoubleCoverPosition::None;
            if (cover && cfg.doubleCover == DoubleCoverPosition::Left)
                row.push_back({ Slot::Cover });
            for (const auto& e : p.LineRow(cfg.doubleLine1))
                row.push_back(e);
            if (cover && cfg.doubleCover == DoubleCoverPosition::Right)
                row.push_back({ Slot::Cover });
            p.DrawSingle(std::move(row), w, h);
        }
        else
        {
            p.DrawSingle(p.LineRow(cfg.doubleLine2), w, h); // 未配對的下片：單行顯示第二行的內容
        }
        break;
    }
    return p.Result();
}

} // namespace av
