// 跑馬燈（A.5）、雙行版面（4.2–4.4）與切片拼接（4.6）
#include "TestFramework.h"

#include "Marquee.h"
#include "Renderer.h"
#include "SliceLayout.h"

#include <cmath>
#include <cstdint>
#include <vector>

using namespace av;

namespace
{
constexpr uint32_t kBackground = 0xFF202020;

struct Painted
{
    int w{};
    int h{};
    std::vector<uint32_t> px;
    RenderResult result;

    uint32_t At(int x, int y) const { return px[static_cast<size_t>(y) * w + x]; }
    int Changed() const
    {
        int n = 0;
        for (uint32_t p : px)
            n += p != kBackground ? 1 : 0;
        return n;
    }
    // 有變動的像素的平均 y（沒有變動時為 −1）
    double MeanChangedY() const
    {
        double sum = 0.0;
        int n = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (At(x, y) != kBackground)
                {
                    sum += y;
                    ++n;
                }
        return n > 0 ? sum / n : -1.0;
    }
};

// 在不透明的深灰背景上畫一個項目（rect 只用來決定寬高；切片的位置由 RenderInputs::slice 決定）
Painted Paint(ItemKind kind, int w, int h, const RenderInputs& in, double frameMs = 0.0, long long frame = 0,
              HFONT font = nullptr)
{
    Painted out;
    out.w = w;
    out.h = h;
    DibSurface target;
    target.Ensure(w, h);
    auto* px = static_cast<uint32_t*>(target.Bits());
    for (int i = 0; i < w * h; ++i)
        px[i] = kBackground;
    GdiFlush();

    ItemDrawInfo info;
    info.target = DrawTarget::Taskbar;
    info.hdc = target.Dc();
    info.rect = RECT{ 0, 0, w, h };
    info.frame = frame;
    info.frameTimeMs = frameMs;
    info.textColor = RGB(255, 255, 255);
    info.font = font; // nullptr：後備字型 Segoe UI 12 px
    info.dpi = 96;
    DibSurface scratch;
    {
        PargbCanvas canvas(scratch, target.Dc(), 0, 0, w, h);
        out.result = RenderItem(canvas.Graphics(), kind, info, in);
    }
    GdiFlush();
    out.px.assign(px, px + w * h);
    return out;
}

MediaView SampleMedia()
{
    MediaView m;
    m.hasSession = true;
    m.status = PlaybackState::Playing;
    m.single = L"Song - Singer";
    m.line1 = L"Song";
    m.line2 = L"Singer - Album";
    return m;
}

SpectrumView SampleSpectrum()
{
    SpectrumView s;
    s.bands = 24;
    for (int b = 0; b < 24; ++b)
        s.levels[b] = 0.2f + 0.03f * b;
    return s;
}
// 自訂的雙行版面：封面左側跨兩行、第一行「圖示 + 第一行模板（100 px）」、第二行「第二行模板（120 px）」、
// 頻譜右側跨兩行（60 px）
Config CustomDoubleLayout()
{
    Config cfg;
    cfg.doubleElements = { { { DoubleElement::Cover, DoublePlacement::Left },
                             { DoubleElement::StatusIcon, DoublePlacement::Row1 },
                             { DoubleElement::Line1, DoublePlacement::Row1, 100 },
                             { DoubleElement::Line2, DoublePlacement::Row2, 120 },
                             { DoubleElement::Spectrum, DoublePlacement::Right, 60 } } };
    return cfg;
}

// 頻譜（漸層藍紫色）的像素：文字、圖示、音符封面都是白色或灰色
bool IsSpectrumColor(uint32_t px)
{
    const int r = (px >> 16) & 0xFF;
    const int b = px & 0xFF;
    return b - r > 40;
}

bool IsChanged(uint32_t px)
{
    return px != kBackground;
}

int CountIf(const Painted& p, int x0, int y0, int x1, int y1, bool (*pred)(uint32_t))
{
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            n += pred(p.At(x, y)) ? 1 : 0;
    return n;
}
} // namespace

TEST_CASE("Marquee: offset follows elapsed time with a pause at the start")
{
    const MarqueeParams p{ 30.0, 1.5, 24.0 };
    CHECK(MarqueeOffset(0.0, 200.0, 100.0, p) == 0.0);
    CHECK(MarqueeOffset(1000.0, 200.0, 100.0, p) == 0.0); // 起點停頓
    CHECK(std::abs(MarqueeOffset(2500.0, 200.0, 100.0, p) - 30.0) < 1e-6);
    // 一個循環 = 1.5 秒 + (200 + 24) / 30 秒；循環結束前接近 224，下一輪又從停頓開始
    const double period_ms = (1.5 + 224.0 / 30.0) * 1000.0;
    CHECK(MarqueeOffset(period_ms - 1.0, 200.0, 100.0, p) > 223.0);
    CHECK(MarqueeOffset(period_ms - 1.0, 200.0, 100.0, p) <= 224.0);
    CHECK(MarqueeOffset(period_ms + 500.0, 200.0, 100.0, p) == 0.0);
    // 放得下就不捲動
    CHECK(MarqueeOffset(5000.0, 90.0, 100.0, p) == 0.0);
    // DPI 縮放
    Config cfg;
    const MarqueeParams scaled = MakeMarqueeParams(cfg, 120);
    CHECK(std::abs(scaled.speedPx - 25.0) < 1e-9);
    CHECK(std::abs(scaled.gapPx - 30.0) < 1e-9);
}

TEST_CASE("Marquee: state resets only when the text changes")
{
    MarqueeState st;
    st.Update(L"a", 100.0, 1);
    CHECK(st.startMs == 100.0);
    st.measured = true;
    st.Update(L"a", 500.0, 2);
    CHECK(st.startMs == 100.0);
    st.Update(L"b", 900.0, 3);
    CHECK(st.startMs == 900.0);
    CHECK(!st.measured);
}

TEST_CASE("SliceLayout: pairing conditions")
{
    const ItemDrawRecord top{ RECT{ 10, 0, 210, 20 }, 5 };
    ItemDrawRecord bottom{ RECT{ 10, 21, 210, 41 }, 5 };
    SlicePairing p = EvaluateSlicePair(top, bottom, 5);
    CHECK(p.Paired());
    CHECK(p.gap == 1);

    // 另一片停在上一幀仍可配對；更舊就是缺片
    bottom.frame = 4;
    CHECK(EvaluateSlicePair(top, bottom, 5).Paired());
    bottom.frame = 3;
    CHECK(EvaluateSlicePair(top, bottom, 5).status == SliceStatus::OnlyTop);
    CHECK(EvaluateSlicePair(ItemDrawRecord{ RECT{ 10, 0, 210, 20 }, 2 }, ItemDrawRecord{ RECT{ 10, 21, 210, 41 }, 5 }, 5)
              .status == SliceStatus::OnlyBottom);
    CHECK(EvaluateSlicePair(ItemDrawRecord{}, ItemDrawRecord{}, 5).status == SliceStatus::Unused);
    bottom.frame = 5;

    // x、寬度容差 ±1 px
    bottom.rect = RECT{ 11, 21, 211, 41 };
    CHECK(EvaluateSlicePair(top, bottom, 5).Paired());
    bottom.rect = RECT{ 12, 21, 212, 41 };
    CHECK(EvaluateSlicePair(top, bottom, 5).status == SliceStatus::Misaligned);
    bottom.rect = RECT{ 10, 21, 212, 41 };
    CHECK(EvaluateSlicePair(top, bottom, 5).status == SliceStatus::Misaligned);

    // 下片必須在上片下方，間隙不超過一個項目高度
    bottom.rect = RECT{ 10, 15, 210, 35 };
    CHECK(EvaluateSlicePair(top, bottom, 5).status == SliceStatus::NotBelow);
    bottom.rect = RECT{ 10, 40, 210, 60 };
    CHECK(EvaluateSlicePair(top, bottom, 5).Paired()); // gap = 20 = 項目高度
    bottom.rect = RECT{ 10, 41, 210, 61 };
    p = EvaluateSlicePair(top, bottom, 5);
    CHECK(p.status == SliceStatus::GapTooLarge);
    CHECK(p.gap == 21);
}

TEST_CASE("SliceLayout: canvas geometry keeps or skips the gap")
{
    const RECT top{ 10, 0, 210, 20 };
    const RECT bottom{ 10, 21, 210, 41 };
    SliceCanvas c = MakeSliceCanvas(ItemKind::MediaPanelTop, top, bottom, 1, SliceGapMode::Keep);
    CHECK(c.width == 200);
    CHECK(c.height == 41);
    CHECK(c.offsetX == 0 && c.offsetY == 0);
    CHECK(c.row1Top == 0 && c.row1Height == 20);
    CHECK(c.row2Top == 21 && c.row2Height == 20);
    c = MakeSliceCanvas(ItemKind::MediaPanelBottom, top, bottom, 1, SliceGapMode::Keep);
    CHECK(c.offsetY == 21);
    c = MakeSliceCanvas(ItemKind::MediaPanelBottom, top, bottom, 1, SliceGapMode::Skip);
    CHECK(c.height == 40);
    CHECK(c.row2Top == 20);
    CHECK(c.offsetY == 20);
}

TEST_CASE("SliceLayout: only paired slices outside the skin preview get a canvas")
{
    const ItemDrawRecord top{ RECT{ 10, 0, 210, 20 }, 5 };
    const ItemDrawRecord bottom{ RECT{ 10, 21, 210, 41 }, 5 };
    const auto keep = SliceGapMode::Keep;
    // 主視窗與工作列：兩片都會拿到同一張畫布（下片平移到第二行）
    for (DrawTarget t : { DrawTarget::MainWindow, DrawTarget::Taskbar })
    {
        const auto c_top = ResolveSliceCanvas(ItemKind::MediaPanelTop, t, top, bottom, 5, keep);
        const auto c_bottom = ResolveSliceCanvas(ItemKind::MediaPanelBottom, t, top, bottom, 5, keep);
        CHECK(c_top.has_value() && c_bottom.has_value());
        CHECK(c_top->height == 41 && c_bottom->offsetY == 21);
    }
    // 先畫的一片用的是上一幀的矩形：上片在第 6 幀繪製時，下片停在第 5 幀仍配對
    CHECK(ResolveSliceCanvas(ItemKind::MediaPanelTop, DrawTarget::Taskbar, ItemDrawRecord{ top.rect, 6 }, bottom, 6, keep)
              .has_value());
    // 幀號相差 > 1：下片已經不畫了，退回單行
    CHECK(!ResolveSliceCanvas(ItemKind::MediaPanelTop, DrawTarget::Taskbar, ItemDrawRecord{ top.rect, 7 }, bottom, 7, keep)
               .has_value());
    // 皮膚預覽：即使兩片位置正好對齊也不配對
    CHECK(!ResolveSliceCanvas(ItemKind::MediaPanelTop, DrawTarget::SkinPreview, top, bottom, 5, keep).has_value());
    CHECK(!ResolveSliceCanvas(ItemKind::MediaPanelBottom, DrawTarget::SkinPreview, top, bottom, 5, keep).has_value());
    // 不是切片的項目一律沒有畫布
    CHECK(!ResolveSliceCanvas(ItemKind::MediaPanel, DrawTarget::Taskbar, top, bottom, 5, keep).has_value());
}

TEST_CASE("Layout: auto mode switches to double line by height")
{
    CHECK(UseDoubleLine(LayoutMode::Auto, 40, 16.0f, 96));  // 40 ≥ 2 × 16 + 2 × 2
    CHECK(!UseDoubleLine(LayoutMode::Auto, 35, 16.0f, 96));
    CHECK(!UseDoubleLine(LayoutMode::Single, 80, 16.0f, 96));
    CHECK(UseDoubleLine(LayoutMode::Double, 20, 16.0f, 96));
}

TEST_CASE("Layout: double-line widths")
{
    const Config c;
    // MediaPanel 雙行（高 40）：封面 36 + 第一行（圖示 10 + 文字 160）；第二行頻譜 95 較窄
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanel, c, 40, 96, false, true) == 36 + 4 + 10 + 4 + 160 + 4);
    // MediaInfo：雙行時圖示依行高（20）計算
    CHECK(ComputeItemWidthPx(ItemKind::MediaInfo, c, 40, 96, false, true) == 10 + 4 + 160 + 4);
    CHECK(ComputeItemWidthPx(ItemKind::MediaInfo, c, 40, 96, false, false) == 20 + 4 + 160 + 4);
    // 兩片切片都使用上片的版面設定
    Config d;
    d.items[Index(ItemKind::MediaPanelBottom)].padding = 10;
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanelBottom, d, 20, 96) ==
          ComputeItemWidthPx(ItemKind::MediaPanelTop, d, 20, 96));
}

TEST_CASE("Layout: custom double layout widths")
{
    const Config cfg = CustomDoubleLayout();
    // 高 40：封面 36 + 兩行中較寬者（第一行 圖示 10 + 4 + 100 = 114；第二行 120）+ 頻譜 60（上限 60 < 95）
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanel, cfg, 40, 96, false, true) == 36 + 4 + 120 + 4 + 60 + 2 * 2);
    // 切片：畫布高 41 → 封面 37
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanelTop, cfg, 20, 96) == 37 + 4 + 120 + 4 + 60 + 2 * 2);

    // 兩段文字在同一行：寬度相加
    Config same = cfg;
    same.doubleElements[3].placement = DoublePlacement::Row1;
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanel, same, 40, 96, false, true) ==
          36 + 4 + (10 + 4 + 100 + 4 + 120) + 4 + 60 + 2 * 2);

    // 單行版面的寬度覆寫：文字 100、頻譜 50
    Config single;
    single.panelElements[2].width = 100;
    single.panelElements[3].width = 50;
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanel, single, 20, 96) == 16 + 10 + 100 + 50 + 3 * 4 + 2 * 2);
    // 頻譜的寬度覆寫大於長條實際寬度時不會變寬
    single.panelElements[3].width = 300;
    CHECK(ComputeItemWidthPx(ItemKind::MediaPanel, single, 20, 96) == 16 + 10 + 100 + 95 + 3 * 4 + 2 * 2);
    // 寬度覆寫同樣跟隨 DPI
    CHECK(SpectrumWidthPx(Config{}, 120, 50) == 63);
    CHECK(TextWidthPx(Config{}, 120, 100) == 125);
}

TEST_CASE("Layout: spectrum spanning both rows on the right")
{
    const Config cfg = CustomDoubleLayout();
    const MediaView media = SampleMedia();
    const SpectrumView spectrum = SampleSpectrum();
    CoverCache covers;
    const int w = ComputeItemWidthPx(ItemKind::MediaPanel, cfg, 40, 96, false, true);
    const Painted p = Paint(ItemKind::MediaPanel, w, 40,
                            RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    CHECK(p.result.doubleLine);
    // 頻譜在最右邊 60 px，上下兩半都有長條；其他地方沒有頻譜色
    const int sx = w - 2 - 60;
    CHECK(CountIf(p, sx, 0, w, 20, IsSpectrumColor) > 50);
    CHECK(CountIf(p, sx, 20, w, 40, IsSpectrumColor) > 50);
    CHECK(CountIf(p, 0, 0, sx, 40, IsSpectrumColor) == 0);
    // 封面在最左邊跨兩行；兩行文字都在中間
    CHECK(CountIf(p, 2, 2, 38, 38, IsChanged) > 600);
    CHECK(CountIf(p, 42, 0, sx, 20, IsChanged) > 30);
    CHECK(CountIf(p, 42, 20, sx, 40, IsChanged) > 30);
}

TEST_CASE("Layout: narrow double layout shrinks the spanning spectrum before hiding the cover")
{
    Config cfg = CustomDoubleLayout();
    cfg.doubleElements[3].placement = DoublePlacement::Hidden;
    cfg.textEnabled = false; // 中間只剩不能縮的圖示（10 px）
    const MediaView media = SampleMedia();
    const SpectrumView spectrum = SampleSpectrum();
    CoverCache covers;
    auto paint = [&](int w)
    {
        return Paint(ItemKind::MediaPanel, w, 40,
                     RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    };
    // 寬度足夠：封面 36 + 圖示 10 + 頻譜 60 + 間距 8 + 內距 4 = 118
    const Painted full = paint(118);
    const int full_spectrum = CountIf(full, 0, 0, full.w, 40, IsSpectrumColor);
    CHECK(full_spectrum > 200);
    // 少 18 px：頻譜縮成 42 px，封面保留
    const Painted shrunk = paint(100);
    const int shrunk_spectrum = CountIf(shrunk, 0, 0, shrunk.w, 40, IsSpectrumColor);
    CHECK(shrunk_spectrum > 100);
    CHECK(shrunk_spectrum < full_spectrum);
    CHECK(CountIf(shrunk, 2, 2, 38, 38, IsChanged) > 600);
    // 頻譜縮到 0 仍不夠才隱藏封面
    const Painted no_spectrum = paint(60);
    CHECK(CountIf(no_spectrum, 0, 0, no_spectrum.w, 40, IsSpectrumColor) == 0);
    CHECK(CountIf(no_spectrum, 2, 2, 38, 38, IsChanged) > 600);
    const Painted no_cover = paint(50);
    CHECK(no_cover.Changed() > 0);
    CHECK(no_cover.Changed() < 120); // 只剩圖示（10 × 10）
}

TEST_CASE("Layout: paired slices reproduce a custom double layout; unpaired top keeps spanning elements")
{
    Config cfg = CustomDoubleLayout();
    cfg.items[Index(ItemKind::MediaPanel)].mode = LayoutMode::Double;
    cfg.sliceGap = SliceGapMode::Skip;
    const MediaView media = SampleMedia();
    const SpectrumView spectrum = SampleSpectrum();
    CoverCache covers;
    const int w = 300;
    const int h = 20;
    const Painted panel = Paint(ItemKind::MediaPanel, w, 2 * h,
                                RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    const RECT top{ 0, 0, w, h };
    const RECT bottom{ 0, h, w, 2 * h };
    const SliceCanvas ct = MakeSliceCanvas(ItemKind::MediaPanelTop, top, bottom, 0, cfg.sliceGap);
    const SliceCanvas cb = MakeSliceCanvas(ItemKind::MediaPanelBottom, top, bottom, 0, cfg.sliceGap);
    const Painted t = Paint(ItemKind::MediaPanelTop, w, h,
                            RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers, .slice = &ct });
    const Painted b = Paint(ItemKind::MediaPanelBottom, w, h,
                            RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers, .slice = &cb });
    int diff = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            diff += t.At(x, y) != panel.At(x, y) ? 1 : 0;
            diff += b.At(x, y) != panel.At(x, y + h) ? 1 : 0;
        }
    CHECK(diff == 0);

    // 未配對：上片 = 左側 + 第一行 + 右側（頻譜在最右邊）；下片 = 第二行（只有文字，沒有頻譜）
    const Painted lone_top = Paint(ItemKind::MediaPanelTop, w, h,
                                   RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    const Painted lone_bottom = Paint(ItemKind::MediaPanelBottom, w, h,
                                      RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    CHECK(CountIf(lone_top, w - 2 - 60, 0, w, h, IsSpectrumColor) > 20);
    CHECK(CountIf(lone_bottom, 0, 0, w, h, IsSpectrumColor) == 0);
    CHECK(lone_bottom.Changed() > 30);
}

TEST_CASE("Layout: paired slices reproduce the double-line panel")
{
    Config cfg;
    cfg.items[Index(ItemKind::MediaPanel)].mode = LayoutMode::Double;
    cfg.sliceGap = SliceGapMode::Skip;
    const MediaView media = SampleMedia();
    const SpectrumView spectrum = SampleSpectrum();
    CoverCache covers;
    const int w = 300;
    const int h = 20;

    const Painted panel = Paint(ItemKind::MediaPanel, w, 2 * h,
                                RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    CHECK(panel.result.doubleLine);

    const RECT top{ 0, 0, w, h };
    const RECT bottom{ 0, h, w, 2 * h };
    const SliceCanvas ct = MakeSliceCanvas(ItemKind::MediaPanelTop, top, bottom, 0, cfg.sliceGap);
    const SliceCanvas cb = MakeSliceCanvas(ItemKind::MediaPanelBottom, top, bottom, 0, cfg.sliceGap);
    const Painted t = Paint(ItemKind::MediaPanelTop, w, h,
                            RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers, .slice = &ct });
    const Painted b = Paint(ItemKind::MediaPanelBottom, w, h,
                            RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers, .slice = &cb });

    int diff = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            diff += t.At(x, y) != panel.At(x, y) ? 1 : 0;
            diff += b.At(x, y) != panel.At(x, y + h) ? 1 : 0;
        }
    CHECK(diff == 0);
    CHECK(t.Changed() > 100); // 封面上半 + 圖示 + 標題
    CHECK(b.Changed() > 100); // 封面下半 + 頻譜
}

TEST_CASE("Layout: unpaired slices fall back to one line each")
{
    Config cfg;
    const MediaView media = SampleMedia();
    const SpectrumView spectrum = SampleSpectrum();
    CoverCache covers;
    // 預設：第一行「圖示 + 標題」、第二行「頻譜」
    const Painted t = Paint(ItemKind::MediaPanelTop, 250, 20,
                            RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    const Painted b = Paint(ItemKind::MediaPanelBottom, 250, 20,
                            RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    CHECK(t.Changed() > 50);
    CHECK(b.Changed() > 50);
    // 下片只有頻譜：關掉頻譜就什麼都不畫
    cfg.spectrumEnabled = false;
    const Painted empty = Paint(ItemKind::MediaPanelBottom, 250, 20,
                                RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    CHECK(empty.Changed() == 0);
}

TEST_CASE("Layout: double-line MediaInfo centers line 1 when line 2 is empty")
{
    Config cfg;
    cfg.items[Index(ItemKind::MediaInfo)].mode = LayoutMode::Double;
    cfg.statusIconEnabled = false;
    MediaView media = SampleMedia();
    const SpectrumView spectrum;
    CoverCache covers;
    const Painted two = Paint(ItemKind::MediaInfo, 200, 40,
                              RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    media.line2.clear();
    const Painted one = Paint(ItemKind::MediaInfo, 200, 40,
                              RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    CHECK(one.result.doubleLine);
    CHECK(two.MeanChangedY() > 15.0); // 兩行：上下都有字
    CHECK(std::abs(one.MeanChangedY() - 20.0) < 4.0); // 只有第一行：垂直置中
}

TEST_CASE("Layout: auto double line uses the font line spacing, not the GDI cell height")
{
    // Microsoft YaHei UI 8pt（宿主預設工作列字型）：GDI tmHeight 16 px（含 5 px 內部行距），行距約 14 px。
    // 34 px 高的工作列項目要能放下兩行（2 × 14 + 2 × 2 ≤ 34），用 tmHeight 判定會退回單行。
    HFONT yahei = CreateFontW(-11, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, L"Microsoft YaHei UI");
    CHECK(yahei != nullptr);
    Config cfg;
    const SpectrumView spectrum = SampleSpectrum();
    CoverCache covers;
    const MediaView media = SampleMedia();
    const Painted p = Paint(ItemKind::MediaPanel, 200, 34,
                            RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers }, 0.0, 0,
                            yahei);
    CHECK(p.result.doubleLine);
    DeleteObject(yahei);
}

TEST_CASE("Layout: text is drawn with GDI coverage in the text color")
{
    Config cfg;
    cfg.statusIconEnabled = false;
    const SpectrumView spectrum;
    CoverCache covers;
    MediaView media = SampleMedia();
    media.single = L"HIIL"; // 只有直筆畫：灰階抗鋸齒下筆畫中心是完全覆蓋
    const Painted p = Paint(ItemKind::MediaInfo, 200, 20,
                            RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers });
    int solid = 0;
    int partial = 0;
    for (uint32_t px : p.px)
    {
        if (px == 0xFFFFFFFF)
            ++solid;
        else if (px != kBackground)
            ++partial;
        CHECK((px >> 24) == 0xFF); // 不透明背景上合成後仍不透明
    }
    CHECK(solid >= 20);       // 筆畫是實心的文字顏色，不是偏淡的灰
    CHECK(partial < solid);   // 邊緣只有少量半透明像素
}

TEST_CASE("Layout: long text scrolls only with marquee state")
{
    Config cfg;
    cfg.statusIconEnabled = false;
    MediaView media = SampleMedia();
    media.single = L"A very long song title that certainly does not fit in this narrow item";
    const SpectrumView spectrum;
    CoverCache covers;
    MarqueeStore marquees;
    auto paint = [&](double ms, MarqueeStore* store)
    {
        return Paint(ItemKind::MediaInfo, 120, 20,
                     RenderInputs{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = covers, .marquees = store },
                     ms);
    };
    const Painted start = paint(1000.0, &marquees);
    CHECK(start.result.scrolling);
    const Painted paused = paint(2000.0, &marquees); // 起點停頓 1.5 秒內：畫面不變
    CHECK(paused.px == start.px);
    const Painted moved = paint(5000.0, &marquees);
    CHECK(moved.result.scrolling);
    CHECK(moved.px != start.px);

    // 沒有跑馬燈狀態（皮膚預覽）：靜態、不要求動畫
    const Painted preview = paint(5000.0, nullptr);
    CHECK(!preview.result.scrolling);
    CHECK(preview.Changed() > 50);

    // 短文字不捲動
    media.single = L"Short";
    CHECK(!paint(6000.0, &marquees).result.scrolling);
}
