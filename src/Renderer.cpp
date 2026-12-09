#include "Renderer.h"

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

void RenderPlaceholder(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const Config& cfg,
                       const std::wstring& label, const SpectrumView& spectrum)
{
    const int w = info.rect.right - info.rect.left;
    const int h = info.rect.bottom - info.rect.top;
    if (w <= 2 || h <= 2)
        return;
    const int dpi = info.dpi;
    const ItemLayoutConfig& layout = cfg.Layout(kind);
    const float margin = static_cast<float>(ScalePx(kCoverSafeMargin96, dpi));

    // 外框：顯示實際繪圖矩形
    Gdiplus::Pen outline(ToColor(info.textColor, 90), 1.0f);
    g.DrawRectangle(&outline, 0.5f, 0.5f, static_cast<float>(w) - 1.0f, static_cast<float>(h) - 1.0f);

    float left = static_cast<float>(ScalePx(layout.padding, dpi));
    float right = static_cast<float>(w - ScalePx(layout.padding, dpi));
    const float spacing = static_cast<float>(ScalePx(layout.spacing, dpi));

    if (kind == ItemKind::MediaCover || (kind == ItemKind::MediaPanel && cfg.coverEnabled))
    {
        float side = static_cast<float>(CoverSidePx(h, dpi));
        if (side > 0.0f && left + side <= right)
        {
            Gdiplus::SolidBrush cover_brush(ToColor(info.textColor, 70));
            FillRoundRect(g, cover_brush, Gdiplus::RectF(left, margin, side, side),
                          static_cast<float>(ScalePx(cfg.coverRadius, dpi)));
            left += side + spacing;
        }
        if (kind == ItemKind::MediaCover)
            return;
    }

    const bool wants_spectrum = cfg.spectrumEnabled && !SpectrumCollapsed(cfg, spectrum.idle) &&
                                (kind == ItemKind::AudioSpectrum || kind == ItemKind::MediaPanel || IsSlice(kind));
    if (wants_spectrum && right > left)
    {
        float spec_w = (std::min)(static_cast<float>(SpectrumWidthPx(cfg, dpi)), right - left);
        float x0 = (kind == ItemKind::AudioSpectrum) ? left : right - spec_w;
        RenderSpectrum(g, Gdiplus::RectF(x0, margin, spec_w, static_cast<float>(h) - 2.0f * margin), spectrum, cfg,
                       info);
        right = x0 - spacing;
    }

    if (kind == ItemKind::AudioSpectrum || right - left < 4.0f || label.empty())
        return;

    Gdiplus::Font hdc_font(info.hdc, info.font);
    std::unique_ptr<Gdiplus::Font> fallback;
    const Gdiplus::Font* font = &hdc_font;
    if (info.font == nullptr || hdc_font.GetLastStatus() != Gdiplus::Ok)
    {
        fallback = std::make_unique<Gdiplus::Font>(L"Segoe UI", 12.0f * dpi / 96.0f, Gdiplus::FontStyleRegular,
                                                   Gdiplus::UnitPixel);
        font = fallback.get();
    }
    Gdiplus::SolidBrush text_brush(ToColor(info.textColor));
    Gdiplus::StringFormat sf;
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    Gdiplus::RectF tr(left, 0.0f, right - left, static_cast<float>(h));
    g.DrawString(label.c_str(), static_cast<INT>(label.size()), font, tr, &sf, &text_brush);
}

} // namespace av
