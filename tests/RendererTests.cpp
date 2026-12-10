#include "TestFramework.h"

#include "Renderer.h"

#include <cstdint>
#include <cstdlib>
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

namespace
{
std::vector<uint32_t> DrawSpectrumAt(const SpectrumView& view, const Config& cfg, int w, int h,
                                     SpectrogramHistory* history, double timeMs)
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
    info.frameTimeMs = timeMs;
    DibSurface scratch;
    {
        PargbCanvas canvas(scratch, target.Dc(), 0, 0, w, h);
        canvas.Graphics().SetSmoothingMode(Gdiplus::SmoothingModeNone);
        RenderSpectrum(canvas.Graphics(), Gdiplus::RectF(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)),
                       view, cfg, info, history);
    }
    GdiFlush();
    return std::vector<uint32_t>(px, px + w * h);
}

Config SolidBars()
{
    Config cfg;
    cfg.colorMode = SpectrumColorMode::Solid;
    cfg.solidColor = RGB(255, 0, 0);
    cfg.barRadius = 0;
    cfg.peakEnabled = false;
    return cfg;
}

int CountNonBlack(const std::vector<uint32_t>& px)
{
    int n = 0;
    for (uint32_t p : px)
        if (p != 0xFF000000)
            ++n;
    return n;
}
} // namespace

TEST_CASE("Renderer: non-bar styles use the max width")
{
    Config c;
    c.style = SpectrumStyle::Line;
    CHECK(SpectrumWidthPx(c, 96) == 120);
    CHECK(SpectrumWidthPx(c, 96, 80) == 80);
    CHECK(SpectrumWidthPx(c, 120) == 150);
    c.style = SpectrumStyle::Waveform;
    CHECK(ComputeItemWidthPx(ItemKind::AudioSpectrum, c, 20, 96) == 120 + 4);
    c.style = SpectrumStyle::Bars;
    CHECK(SpectrumWidthPx(c, 96) == 95);
}

TEST_CASE("Renderer: bar mirrors, LED segments and minimum height")
{
    const int w = 40;
    const int h = 20;
    SpectrumView view;
    view.bands = 10;
    view.levels[0] = 0.5f;

    // 上下對稱：由中線往上下各長一半
    Config cfg = SolidBars();
    cfg.barMirror = BarMirror::Vertical;
    auto px = DrawSpectrumOnBlack(view, cfg, w, h);
    auto at = [&](int x, int y) { return px[static_cast<size_t>(y) * w + x]; };
    CHECK(at(1, 7) == 0xFFFF0000);
    CHECK(at(1, 12) == 0xFFFF0000);
    CHECK(at(1, 2) == 0xFF000000);
    CHECK(at(1, 17) == 0xFF000000);

    // 左右對稱：低頻在中間（每邊 19 px → 5 條，10 個頻段兩兩合併）
    cfg.barMirror = BarMirror::Horizontal;
    view.levels[0] = 1.0f;
    px = DrawSpectrumOnBlack(view, cfg, w, h);
    CHECK(at(22, 10) == 0xFFFF0000); // 右半第一條：x 21–23
    CHECK(at(17, 10) == 0xFFFF0000); // 左半鏡像：x 16–18
    CHECK(at(1, 10) == 0xFF000000);
    CHECK(at(38, 10) == 0xFF000000);

    // LED：格高 2、格距 1 → 由底部起 2 亮 1 暗
    cfg.barMirror = BarMirror::None;
    cfg.ledEnabled = true;
    cfg.ledHeight = 2;
    cfg.ledGap = 1;
    px = DrawSpectrumOnBlack(view, cfg, w, h);
    CHECK(at(1, 19) == 0xFFFF0000);
    CHECK(at(1, 18) == 0xFFFF0000);
    CHECK(at(1, 17) == 0xFF000000);
    CHECK(at(1, 16) == 0xFFFF0000);

    // 最小高度：音量 0 的長條也畫 2 px
    cfg.ledEnabled = false;
    cfg.minBarHeight = 2;
    SpectrumView silent;
    silent.bands = 10;
    px = DrawSpectrumOnBlack(silent, cfg, w, h);
    CHECK(at(5, 19) == 0xFFFF0000);
    CHECK(at(5, 18) == 0xFFFF0000);
    CHECK(at(5, 17) == 0xFF000000);
}

TEST_CASE("Renderer: split channels draw left on top and right below, from the center")
{
    const int w = 40;
    const int h = 20;
    Config cfg = SolidBars();
    cfg.channels = ChannelLayout::TopBottom;
    SpectrumView view;
    view.bands = 10;
    view.channels = 2;
    view.levels[0] = 1.0f; // 左聲道：上半全高
    auto px = DrawSpectrumOnBlack(view, cfg, w, h);
    auto at = [&](int x, int y) { return px[static_cast<size_t>(y) * w + x]; };
    CHECK(at(1, 1) == 0xFFFF0000);
    CHECK(at(1, 9) == 0xFFFF0000);
    CHECK(at(1, 12) == 0xFF000000);
    view.rightLevels[0] = 0.5f; // 右聲道：下半從中線往下長一半
    px = DrawSpectrumOnBlack(view, cfg, w, h);
    CHECK(at(1, 11) == 0xFFFF0000);
    CHECK(at(1, 18) == 0xFF000000);

    // 左右各半：右聲道在右半
    cfg.channels = ChannelLayout::LeftRight;
    view.levels[0] = 0.0f;
    view.rightLevels[0] = 1.0f;
    px = DrawSpectrumOnBlack(view, cfg, w, h);
    CHECK(at(1, 10) == 0xFF000000);
    CHECK(at(21, 10) == 0xFFFF0000); // 右半從 x = 40 − 19 開始
}

TEST_CASE("Renderer: line style draws a line, fill and peak line")
{
    const int w = 40;
    const int h = 20;
    Config cfg = SolidBars();
    cfg.style = SpectrumStyle::Line;
    cfg.lineFill = LineFill::None;
    SpectrumView view;
    view.bands = 10;
    for (int b = 0; b < 10; ++b)
        view.levels[b] = 0.5f;
    auto px = DrawSpectrumOnBlack(view, cfg, w, h);
    auto at = [&](int x, int y) { return px[static_cast<size_t>(y) * w + x]; };
    // 一半高度的水平線：線寬 1.5 px，中心約在 y = 20 − 0.75 − 0.5 × 18.5 = 10
    CHECK(at(20, 9) != 0xFF000000 || at(20, 10) != 0xFF000000);
    CHECK(at(20, 16) == 0xFF000000);
    const int line_only = CountNonBlack(px);
    cfg.lineFill = LineFill::Solid;
    px = DrawSpectrumOnBlack(view, cfg, w, h);
    CHECK(at(20, 16) != 0xFF000000);
    CHECK((at(20, 16) & 0x00FF0000) < 0x00FF0000); // 半透明
    CHECK(CountNonBlack(px) > line_only);
    // 峰值線
    cfg.lineFill = LineFill::None;
    cfg.peakEnabled = true;
    for (int b = 0; b < 10; ++b)
        view.peaks[b] = 0.9f;
    px = DrawSpectrumOnBlack(view, cfg, w, h);
    CHECK(at(20, 2) != 0xFF000000);
}

TEST_CASE("Renderer: waveform draws around the center line")
{
    const int w = 40;
    const int h = 20;
    Config cfg = SolidBars();
    cfg.style = SpectrumStyle::Waveform;
    SpectrumView view;
    view.wave.points = 4;
    view.wave.channels = 1;
    auto px = DrawSpectrumOnBlack(view, cfg, w, h); // 全 0：中線
    auto at = [&](int x, int y) { return px[static_cast<size_t>(y) * w + x]; };
    CHECK(at(20, 10) != 0xFF000000 || at(20, 9) != 0xFF000000);
    CHECK(at(20, 2) == 0xFF000000);
    view.wave.samples[0] = { 1.0f, 1.0f, 1.0f, 1.0f };
    px = DrawSpectrumOnBlack(view, cfg, w, h);
    CHECK(at(20, 0) != 0xFF000000);
    CHECK(at(20, 10) == 0xFF000000);
    cfg.waveFill = true;
    cfg.waveFillAlpha = 100;
    px = DrawSpectrumOnBlack(view, cfg, w, h);
    CHECK(at(20, 6) != 0xFF000000);
}

TEST_CASE("Renderer: spectrogram scrolls by elapsed time, independent of frame rate")
{
    const int w = 50;
    const int h = 10;
    Config cfg;
    cfg.style = SpectrumStyle::Spectrogram;
    cfg.spectrogramSeconds = 1.0;
    cfg.spectrogramColors = SpectrogramColors::Gray;
    // 0–500 ms 有聲音（最低頻段），之後靜音；分別以 15 FPS 與 60 FPS 繪製
    auto run = [&](double fps)
    {
        SpectrogramHistory history;
        std::vector<uint32_t> px;
        for (double t = 0.0; t <= 1000.0; t += 1000.0 / fps)
        {
            SpectrumView view;
            view.bands = 8;
            if (t < 500.0)
                view.levels[0] = 1.0f;
            px = DrawSpectrumAt(view, cfg, w, h, &history, t);
        }
        SpectrumView last;
        last.bands = 8;
        return DrawSpectrumAt(last, cfg, w, h, &history, 1000.0);
    };
    const auto slow = run(15.0);
    const auto fast = run(60.0);
    auto lit = [&](const std::vector<uint32_t>& px, int x, int y) { return px[static_cast<size_t>(y) * w + x] != 0xFF000000; };
    // 最低頻在最下面；左半（500 ms 前）亮、右半暗；15 / 60 FPS 的邊界相差不超過 2 px
    auto edge = [&](const std::vector<uint32_t>& px)
    {
        int x = 0;
        while (x < w && lit(px, x, h - 1))
            ++x;
        return x;
    };
    CHECK(lit(slow, 2, h - 1));
    CHECK(!lit(slow, 2, 0));
    CHECK(!lit(slow, w - 2, h - 1));
    CHECK(std::abs(edge(slow) - 25) <= 3);
    CHECK(std::abs(edge(slow) - edge(fast)) <= 2);

    // 不透明背景：整塊都有顏色（灰階的 0 是黑色 → 熱度圖也是），改用頻譜色彩時低音量是黑色、不透明
    cfg.spectrogramBackground = SpectrogramBackground::Opaque;
    cfg.spectrogramColors = SpectrogramColors::Spectrum;
    SpectrogramHistory history;
    SpectrumView view;
    view.bands = 8;
    view.levels[0] = 1.0f;
    const auto px = DrawSpectrumAt(view, cfg, w, h, &history, 0.0);
    CHECK(lit(px, w - 1, h - 1));

    // 沒有歷史（皮膚預覽）：不畫
    CHECK(CountNonBlack(DrawSpectrumAt(view, cfg, w, h, nullptr, 0.0)) == 0);
}
