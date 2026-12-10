#include "TestFramework.h"

#include "Renderer.h"

#include <cstdint>
#include <vector>

using namespace av;

TEST_CASE("Renderer: spectrum width")
{
    Config c;
    CHECK(SpectrumWidthPx(c, 96) == 95);  // 24 × (3 + 1) − 1
    CHECK(SpectrumWidthPx(c, 120) == 119); // 長條 4 px、間距 1 px
    c.bands = 64;
    CHECK(SpectrumWidthPx(c, 96) == 120); // 總寬度上限
}

TEST_CASE("Renderer: reported item widths (96 DPI, height 20)")
{
    const Config c;
    // 內距 2 × 2、間距 4；封面 = 20 − 2 × 2 = 16；圖示 = 10；文字 = 160；頻譜 = 95
    CHECK(ComputeItemWidthPx(ItemKind::AudioSpectrum, c, 20, 96) == 95 + 4);
    CHECK(ComputeItemWidthPx(ItemKind::MediaInfo, c, 20, 96) == 10 + 4 + 160 + 4);
    CHECK(ComputeItemWidthPx(ItemKind::MediaCover, c, 20, 96) == 16 + 4);
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanel, c, 20, 96) == 16 + 10 + 160 + 95 + 3 * 4 + 4);
    // 切片：畫布高 41 → 封面 37；第一行 圖示 + 文字 = 174、第二行 頻譜 = 95
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanelTop, c, 20, 96) == 37 + 4 + 174 + 4);
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanelBottom, c, 20, 96) ==
          ComputeItemWidthPx(ItemKind::MediaPanelTop, c, 20, 96));
}

TEST_CASE("Renderer: widths follow settings, not content")
{
    Config c;
    c.spectrumEnabled = false;
    CHECK(ComputeItemWidthPx(ItemKind::AudioSpectrum, c, 20, 96) == 0);
    c.textEnabled = false;
    c.statusIconEnabled = false;
    CHECK(ComputeItemWidthPx(ItemKind::MediaInfo, c, 20, 96) == 0);

    Config p;
    p.panelElements[0].enabled = false; // 封面
    p.panelElements[3].enabled = false; // 頻譜
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanel, p, 20, 96) == 10 + 4 + 160 + 4);

    Config s;
    s.doubleElements = { { { DoubleElement::Spectrum, DoublePlacement::Row1 },
                           { DoubleElement::Cover, DoublePlacement::Hidden },
                           { DoubleElement::StatusIcon, DoublePlacement::Hidden },
                           { DoubleElement::Line1, DoublePlacement::Hidden },
                           { DoubleElement::Line2, DoublePlacement::Hidden } } };
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanelTop, s, 20, 96) == 95 + 4);

    // DPI 縮放
    const Config d;
    CHECK(ComputeItemWidthPx(ItemKind::AudioSpectrum, d, 25, 120) == 119 + 2 * 3);
}

TEST_CASE("Renderer: every item kind draws something")
{
    MediaView media;
    media.hasSession = true;
    media.status = PlaybackState::Playing;
    media.single = media.line1 = media.line2 = L"Song - Singer";
    CoverCache covers;
    SpectrumView spectrum;
    spectrum.bands = 24;
    for (int b = 0; b < 24; ++b)
        spectrum.levels[b] = 0.5f;
    for (int k = 0; k < kItemCount; ++k)
    {
        DibSurface target;
        CHECK(target.Ensure(300, 24));
        auto* px = static_cast<uint32_t*>(target.Bits());
        for (int i = 0; i < 300 * 24; ++i)
            px[i] = 0xFF202020;
        GdiFlush();

        ItemDrawInfo info;
        info.target = DrawTarget::Taskbar;
        info.hdc = target.Dc();
        info.rect = RECT{ 0, 0, 300, 24 };
        info.textColor = RGB(255, 255, 255);
        info.font = nullptr; // 走後備字型
        info.dpi = 96;

        DibSurface scratch;
        {
            PargbCanvas canvas(scratch, target.Dc(), 0, 0, 300, 24);
            CHECK(canvas.Ok());
            const Config cfg;
            RenderItem(canvas.Graphics(), static_cast<ItemKind>(k), info,
                       RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
        }
        GdiFlush();
        int changed = 0;
        for (int i = 0; i < 300 * 24; ++i)
            if (px[i] != 0xFF202020)
                ++changed;
        CHECK(changed > 50);
    }
}

TEST_CASE("Renderer: idle collapse and hide change reported widths")
{
    Config c;
    const int panel = ComputeItemWidthPx(ItemKind::MediaPanel, c, 20, 96);
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanel, c, 20, 96, true) == panel); // 基準底線：不變

    c.idleBehavior = IdleBehavior::Collapse;
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanel, c, 20, 96, false) == panel);
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanel, c, 20, 96, true) == panel - 95 - 4);
    CHECK(ComputeItemWidthPx(ItemKind::AudioSpectrum, c, 20, 96, true) == 0);
    CHECK(ComputeItemWidthPx(ItemKind::MediaInfo, c, 20, 96, true) == 10 + 4 + 160 + 4);

    c.idleBehavior = IdleBehavior::Hide;
    for (int k = 0; k < kItemCount; ++k)
    {
        CHECK(ComputeItemWidthPx(static_cast<ItemKind>(k), c, 20, 96, true) == 0);
        CHECK(ComputeItemWidthPx(static_cast<ItemKind>(k), c, 20, 96, false) > 0);
    }
}

namespace
{
// 在純黑不透明背景上畫頻譜，回傳像素（BGRA）
std::vector<uint32_t> DrawSpectrumOnBlack(const SpectrumView& view, const Config& cfg, int w, int h)
{
    DibSurface target;
    target.Ensure(w, h);
    auto* px = static_cast<uint32_t*>(target.Bits());
    for (int i = 0; i < w * h; ++i)
        px[i] = 0xFF000000;
    GdiFlush();

    ItemDrawInfo info;
    info.target = DrawTarget::Taskbar;
    info.hdc = target.Dc();
    info.rect = RECT{ 0, 0, w, h };
    info.textColor = RGB(255, 255, 255);
    info.dpi = 96;
    DibSurface scratch;
    {
        PargbCanvas canvas(scratch, target.Dc(), 0, 0, w, h);
        canvas.Graphics().SetSmoothingMode(Gdiplus::SmoothingModeNone);
        RenderSpectrum(canvas.Graphics(), Gdiplus::RectF(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)),
                       view, cfg, info);
    }
    GdiFlush();
    return std::vector<uint32_t>(px, px + w * h);
}
} // namespace

TEST_CASE("Renderer: spectrum bars follow levels; peaks and baseline")
{
    Config cfg;
    cfg.colorMode = SpectrumColorMode::Solid;
    cfg.solidColor = RGB(255, 0, 0);
    cfg.barRadius = 0;
    cfg.peakEnabled = false;
    const int w = 40;
    const int h = 20;

    SpectrumView view;
    view.bands = 10;
    view.levels[0] = 0.5f; // 長條 0：x 0–2，下半部
    view.levels[1] = 1.0f; // 長條 1：x 4–6，全高
    auto px = DrawSpectrumOnBlack(view, cfg, w, h);
    auto at = [&](int x, int y) { return px[static_cast<size_t>(y) * w + x]; };
    CHECK(at(1, 15) == 0xFFFF0000);
    CHECK(at(1, 5) == 0xFF000000);
    CHECK(at(3, 15) == 0xFF000000); // 長條間距
    CHECK(at(5, 1) == 0xFFFF0000);
    CHECK(at(9, 19) == 0xFF000000); // 長條 2：level 0 不畫

    // 峰值點：自訂顏色，畫在峰值高度
    cfg.peakEnabled = true;
    cfg.peakColorMode = PeakColorMode::Custom;
    cfg.peakColor = RGB(0, 255, 0);
    view.peaks[2] = 0.5f;
    px = DrawSpectrumOnBlack(view, cfg, w, h);
    CHECK(at(9, 9) == 0xFF00FF00);
    CHECK(at(9, 15) == 0xFF000000);

    // 長條數比可容納的多：相鄰頻段合併（取最大值）
    SpectrumView many;
    many.bands = 20;
    many.levels[3] = 1.0f; // 4 px 寬只容納 1 條 → 合併後全高
    px = DrawSpectrumOnBlack(many, cfg, 4, h);
    CHECK(px[static_cast<size_t>(1) * 4 + 1] == 0xFFFF0000);

    // 閒置 + 基準底線：只有最底部 1–2 px
    SpectrumView idle;
    idle.bands = 10;
    idle.idle = true;
    idle.levels[0] = 1.0f;
    px = DrawSpectrumOnBlack(idle, cfg, w, h);
    CHECK(at(1, 19) == 0xFFFF0000);
    CHECK(at(1, 10) == 0xFF000000);
    cfg.idleBehavior = IdleBehavior::Collapse;
    px = DrawSpectrumOnBlack(idle, cfg, w, h);
    CHECK(at(1, 19) == 0xFF000000);
}
