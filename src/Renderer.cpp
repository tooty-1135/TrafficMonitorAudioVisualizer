#include "Renderer.h"

#include <cmath>
#include <initializer_list>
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

// 靜態的頻譜長條（佔位）：顏色依設定的色彩模式，驗證設定檔與漸層方向
void DrawPlaceholderBars(Gdiplus::Graphics& g, const Config& cfg, const ItemDrawInfo& info, float x0, float width,
                         float top, float bottom)
{
    const int dpi = info.dpi;
    const int bw = (std::max)(1, ScalePx(cfg.barWidth, dpi));
    const int gap = ScalePx(cfg.barGap, dpi);
    const int count = (std::min)(cfg.bands, static_cast<int>((width + gap) / (bw + gap)));
    if (count <= 0 || bottom - top < 2.0f)
        return;

    std::unique_ptr<Gdiplus::Brush> brush;
    switch (cfg.colorMode)
    {
    case SpectrumColorMode::Solid: brush = std::make_unique<Gdiplus::SolidBrush>(ToColor(cfg.solidColor)); break;
    case SpectrumColorMode::FollowText: brush = std::make_unique<Gdiplus::SolidBrush>(ToColor(info.textColor)); break;
    case SpectrumColorMode::Gradient:
    default:
        brush = std::make_unique<Gdiplus::LinearGradientBrush>(Gdiplus::PointF(0.0f, bottom + 1.0f),
                                                               Gdiplus::PointF(0.0f, top - 1.0f),
                                                               ToColor(cfg.gradientBottom), ToColor(cfg.gradientTop));
        break;
    }

    const float span = bottom - top;
    const float radius = static_cast<float>(ScalePx(cfg.barRadius, dpi));
    for (int i = 0; i < count; ++i)
    {
        float level = 0.25f + 0.65f * (0.5f + 0.5f * std::sin(i * 0.9f + 0.6f));
        float bh = (std::max)(1.0f, span * level);
        Gdiplus::RectF r(x0 + static_cast<float>(i * (bw + gap)), bottom - bh, static_cast<float>(bw), bh);
        FillRoundRect(g, *brush, r, radius);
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

int ComputeItemWidthPx(ItemKind kind, const Config& cfg, int itemHeightPx, int dpi)
{
    const ItemLayoutConfig& layout = cfg.Layout(kind);
    const int h = (std::max)(itemHeightPx, 1);
    const int pad = ScalePx(layout.padding, dpi);
    const int spacing = ScalePx(layout.spacing, dpi);
    const int text = cfg.textEnabled ? ScalePx(cfg.textMaxWidth, dpi) : 0;
    const int icon = cfg.statusIconEnabled ? StatusIconWidthPx(h) : 0;
    const int spectrum = cfg.spectrumEnabled ? SpectrumWidthPx(cfg, dpi) : 0;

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

void RenderPlaceholder(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const Config& cfg,
                       const std::wstring& label)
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

    const bool wants_spectrum =
        cfg.spectrumEnabled && (kind == ItemKind::AudioSpectrum || kind == ItemKind::MediaPanel || IsSlice(kind));
    if (wants_spectrum && right > left)
    {
        float spec_w = (std::min)(static_cast<float>(SpectrumWidthPx(cfg, dpi)), right - left);
        float x0 = (kind == ItemKind::AudioSpectrum) ? left : right - spec_w;
        DrawPlaceholderBars(g, cfg, info, x0, spec_w, margin, static_cast<float>(h) - margin);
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
