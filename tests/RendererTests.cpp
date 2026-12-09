#include "TestFramework.h"

#include "Renderer.h"

#include <cstdint>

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
    s.doubleCover = DoubleCoverPosition::None;
    s.doubleLine1 = DoubleLineContent::Spectrum;
    s.doubleLine2 = DoubleLineContent::None;
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanelTop, s, 20, 96) == 95 + 4);

    // DPI 縮放
    const Config d;
    CHECK(ComputeItemWidthPx(ItemKind::AudioSpectrum, d, 25, 120) == 119 + 2 * 3);
}

TEST_CASE("Renderer: placeholder draws every item kind")
{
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
            RenderPlaceholder(canvas.Graphics(), static_cast<ItemKind>(k), info, Config{}, L"Placeholder");
        }
        GdiFlush();
        int changed = 0;
        for (int i = 0; i < 300 * 24; ++i)
            if (px[i] != 0xFF202020)
                ++changed;
        CHECK(changed > 50);
    }
}
