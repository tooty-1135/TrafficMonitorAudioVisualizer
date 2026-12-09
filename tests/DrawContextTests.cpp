#include "TestFramework.h"

#include "DrawContext.h"

#include <cstdint>

using namespace av;

namespace
{
bool RectEq(const RECT& a, const RECT& b)
{
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

uint32_t Pixel(const DibSurface& s, int x, int y)
{
    return static_cast<const uint32_t*>(s.Bits())[y * s.Width() + x];
}
} // namespace

TEST_CASE("DrawContext: COLORREF string parsing")
{
    CHECK(ParseColorRefString(L"16777215") == RGB(255, 255, 255));
    CHECK(ParseColorRefString(L"0") == RGB(0, 0, 0));
    CHECK(ParseColorRefString(L"255") == RGB(255, 0, 0)); // 0x00BBGGRR
    CHECK(ParseColorRefString(L" 65280 ") == RGB(0, 255, 0));
    CHECK(!ParseColorRefString(nullptr));
    CHECK(!ParseColorRefString(L""));
    CHECK(!ParseColorRefString(L"-1"));
    CHECK(!ParseColorRefString(L"abc"));
    CHECK(!ParseColorRefString(L"12a"));
    CHECK(!ParseColorRefString(L"16777216"));
    CHECK(!ParseColorRefString(L"99999999999999999999999"));
}

TEST_CASE("DrawContext: target classification")
{
    CHECK(ClassifyDrawTarget(true, OBJ_MEMDC) == DrawTarget::Taskbar);
    CHECK(ClassifyDrawTarget(true, OBJ_DC) == DrawTarget::Taskbar);
    CHECK(ClassifyDrawTarget(false, OBJ_MEMDC) == DrawTarget::MainWindow);
    CHECK(ClassifyDrawTarget(false, OBJ_DC) == DrawTarget::SkinPreview);
}

TEST_CASE("DrawContext: text color priority")
{
    const COLORREF custom = RGB(1, 2, 3), host = RGB(4, 5, 6), dc = RGB(7, 8, 9);
    CHECK(ResolveTextColor(true, custom, host, dc, true) == custom);
    CHECK(ResolveTextColor(false, custom, host, dc, true) == host);
    CHECK(ResolveTextColor(false, custom, std::nullopt, dc, true) == dc);
    CHECK(ResolveTextColor(false, custom, std::nullopt, CLR_INVALID, true) == RGB(255, 255, 255));
    CHECK(ResolveTextColor(false, custom, std::nullopt, CLR_INVALID, false) == RGB(0, 0, 0));
}

TEST_CASE("DrawContext: frame detection")
{
    FrameTracker f;
    auto a = f.OnItemDrawn(4, 10.0); // 上片
    auto b = f.OnItemDrawn(5, 12.0); // 下片：同一幀，共用動畫時間
    CHECK(a.frame == 0 && b.frame == 0);
    CHECK(a.frameStartMs == 10.0 && b.frameStartMs == 10.0);
    auto c = f.OnItemDrawn(5, 20.0); // 下片再畫一次 → 新的一幀（順序顛倒也一樣）
    auto d = f.OnItemDrawn(4, 21.0);
    CHECK(c.frame == 1 && d.frame == 1);
    CHECK(c.frameStartMs == 20.0 && d.frameStartMs == 20.0);

    FrameTracker single;
    CHECK(single.OnItemDrawn(0, 0.0).frame == 0);
    CHECK(single.OnItemDrawn(0, 5.0).frame == 1);
    CHECK(single.OnItemDrawn(0, 9.0).frameStartMs == 9.0);
}

TEST_CASE("DrawContext: manager routes colors and repaint rects per target")
{
    DibSurface target;
    CHECK(target.Ensure(200, 60));
    HDC mem = target.Dc(); // OBJ_MEMDC，等同主視窗與工作列
    CHECK(GetObjectType(mem) == OBJ_MEMDC);
    Config cfg;
    DrawContextManager m;

    // 主視窗：顏色在 EI_DRAW_TASKBAR_WND 之後送達
    m.OnDrawTaskbarWnd(L"0");
    m.OnTextColor(true, L"255");
    auto top = m.BeginItem(ItemKind::MediaPanelTop, mem, 10, 5, 50, 20, false, cfg, nullptr);
    CHECK(top.target == DrawTarget::MainWindow);
    CHECK(top.textColor == RGB(255, 0, 0));
    CHECK(top.dpi == 96);
    CHECK(RectEq(m.RepaintRect(DrawTarget::MainWindow), RECT{ 10, 5, 60, 25 }));
    auto bottom = m.BeginItem(ItemKind::MediaPanelBottom, mem, 10, 26, 50, 20, false, cfg, nullptr);
    CHECK(bottom.frame == top.frame);
    CHECK(bottom.textColor == RGB(255, 0, 0)); // 沒有新顏色時沿用
    CHECK(RectEq(m.RepaintRect(DrawTarget::MainWindow), RECT{ 10, 5, 60, 46 }));

    // 工作列：顏色在 EI_DRAW_TASKBAR_WND 之前送達，也要歸給工作列
    m.OnTextColor(true, L"65280");
    m.OnDrawTaskbarWnd(L"1");
    auto tb = m.BeginItem(ItemKind::AudioSpectrum, mem, 100, 0, 40, 20, true, cfg, nullptr);
    CHECK(tb.target == DrawTarget::Taskbar);
    CHECK(tb.textColor == RGB(0, 255, 0));
    CHECK(RectEq(m.RepaintRect(DrawTarget::Taskbar), RECT{ 100, 0, 140, 20 }));

    // 回到主視窗：主視窗的顏色不受工作列影響
    m.OnDrawTaskbarWnd(L"0");
    auto top2 = m.BeginItem(ItemKind::MediaPanelTop, mem, 10, 5, 50, 20, false, cfg, nullptr);
    CHECK(top2.textColor == RGB(255, 0, 0));
    CHECK(top2.frame == top.frame + 1);
    CHECK(RectEq(m.RepaintRect(DrawTarget::MainWindow), RECT{ 10, 5, 60, 46 })); // 下片是上一幀畫的，仍列入

    // 皮膚預覽（OBJ_DC）：不更新主視窗的重繪矩形與幀號
    HDC screen = GetDC(nullptr);
    CHECK(GetObjectType(screen) == OBJ_DC);
    auto preview = m.BeginItem(ItemKind::MediaPanelTop, screen, 300, 300, 50, 20, false, cfg, nullptr);
    ReleaseDC(nullptr, screen);
    CHECK(preview.target == DrawTarget::SkinPreview);
    CHECK(RectEq(m.RepaintRect(DrawTarget::SkinPreview), RECT{}));
    CHECK(RectEq(m.LastRecord(DrawTarget::MainWindow, ItemKind::MediaPanelTop).rect, RECT{ 10, 5, 60, 25 }));

    // 兩幀以上沒畫的項目（下片被移除）不再列入重繪範圍
    m.BeginItem(ItemKind::MediaPanelTop, mem, 10, 5, 50, 20, false, cfg, nullptr);
    CHECK(RectEq(m.RepaintRect(DrawTarget::MainWindow), RECT{ 10, 5, 60, 25 }));

    // 自訂文字顏色優先
    cfg.customTextColorEnabled = true;
    cfg.customTextColor = RGB(9, 9, 9);
    CHECK(m.BeginItem(ItemKind::MediaInfo, mem, 0, 0, 10, 10, false, cfg, nullptr).textColor == RGB(9, 9, 9));
}

TEST_CASE("DrawContext: PARGB canvas keeps host alpha outside drawn pixels")
{
    // 模擬工作列 D2D 互通層：背景預先填成 0x01000000（alpha = 1 代表透明）
    DibSurface target;
    CHECK(target.Ensure(20, 10));
    auto* px = static_cast<uint32_t*>(target.Bits());
    for (int i = 0; i < 20 * 10; ++i)
        px[i] = 0x01000000;
    GdiFlush();

    DibSurface scratch;
    {
        PargbCanvas canvas(scratch, target.Dc(), 5, 2, 10, 6);
        CHECK(canvas.Ok());
        Gdiplus::SolidBrush red(Gdiplus::Color(128, 255, 0, 0));
        canvas.Graphics().FillRectangle(&red, 0, 0, 4, 6);
    }
    GdiFlush();

    const uint32_t filled = Pixel(target, 5, 2);
    const unsigned a = filled >> 24, r = (filled >> 16) & 0xFF, g = (filled >> 8) & 0xFF, b = filled & 0xFF;
    CHECK(a >= 127 && a <= 130); // 128 + 1 × (1 − 0.5)
    CHECK(r >= 126 && r <= 129); // 預乘
    CHECK(g == 0 && b == 0);
    CHECK(Pixel(target, 12, 2) == 0x01000000); // 畫布內但沒畫到：保持宿主的 alpha
    CHECK(Pixel(target, 0, 0) == 0x01000000);  // 畫布外
    CHECK(Pixel(target, 19, 9) == 0x01000000);
}

TEST_CASE("DrawContext: DibSurface only rebuilds on size change")
{
    DibSurface s;
    CHECK(!s.Ensure(0, 10));
    CHECK(s.Ensure(30, 10));
    HDC first = s.Dc();
    CHECK(s.Ensure(30, 10));
    CHECK(s.Dc() == first);
    CHECK(s.Ensure(31, 10));
    CHECK(s.Width() == 31 && s.Height() == 10);
}
