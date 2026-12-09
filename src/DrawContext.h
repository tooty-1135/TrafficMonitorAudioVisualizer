// 繪圖情境判斷、幀偵測、背景複製與 PARGB 合成（規格 C.1、C.2、4.5、4.6.3）
#pragma once

#include "Common.h"
#include "Config.h"
#include "ItemKind.h"

#include <array>
#include <mutex>
#include <optional>

#include "PluginInterface.h"

namespace av
{
// ---------------------------------------------------------------------------
// 繪圖情境（4.5）
// ---------------------------------------------------------------------------
enum class DrawTarget : int
{
    Taskbar = 0,
    MainWindow = 1,
    SkinPreview = 2, // 「更換皮膚」對話框的預覽：不更新主視窗的狀態，也不排入重繪
};
inline constexpr int kDrawTargetCount = 3;

constexpr int Index(DrawTarget t)
{
    return static_cast<int>(t);
}

// taskbarFlag：最近一次 EI_DRAW_TASKBAR_WND 是否為 "1"；hdcObjectType：GetObjectType(hDC)
DrawTarget ClassifyDrawTarget(bool taskbarFlag, DWORD hdcObjectType);

// EI_*_TEXT_COLOR 的資料：十進位 COLORREF 字串（白色為 "16777215"）
std::optional<COLORREF> ParseColorRefString(const wchar_t* s);

// 文字顏色的採用順序（C.2）：自訂顏色 → 宿主 EI 顏色 → hDC 的文字顏色 → 依 dark_mode
COLORREF ResolveTextColor(bool customEnabled, COLORREF custom, std::optional<COLORREF> hostValueColor,
                          COLORREF dcTextColor, bool darkMode);

// ---------------------------------------------------------------------------
// 幀偵測（4.6.3）：同一個項目在同一繪圖情境中被畫第二次 → 新的一幀。
// 不比對 hDC：工作列每幀都會換新的記憶體 DC。
// ---------------------------------------------------------------------------
class FrameTracker
{
public:
    struct Result
    {
        long long frame;     // 從 0 開始
        double frameStartMs; // 這一幀第一個項目被畫的時間：同一幀的所有項目共用這個動畫時間
    };

    Result OnItemDrawn(int itemIndex, double nowMs);
    long long CurrentFrame() const { return m_frame; }

private:
    unsigned m_drawnMask{};
    long long m_frame{};
    double m_frameStartMs{};
    bool m_started{};
};

// ---------------------------------------------------------------------------
// 32-bit top-down DIB section + 記憶體 DC，尺寸改變時才重建
// ---------------------------------------------------------------------------
class DibSurface
{
public:
    DibSurface() = default;
    DibSurface(const DibSurface&) = delete;
    DibSurface& operator=(const DibSurface&) = delete;
    ~DibSurface() { Reset(); }

    bool Ensure(int w, int h);
    HDC Dc() const { return m_dc.get(); }
    void* Bits() const { return m_bits; }
    int Width() const { return m_w; }
    int Height() const { return m_h; }

private:
    void Reset();

    UniqueDc m_dc;
    UniqueBitmap m_bitmap;
    HGDIOBJ m_oldBitmap{};
    void* m_bits{};
    int m_w{};
    int m_h{};
};

// ---------------------------------------------------------------------------
// 統一的繪圖步驟（C.1）：
//   建構：BitBlt 複製目標 (x, y, w, h) 的背景（含宿主的 alpha）→ 以 PARGB Bitmap 包住同一塊記憶體
//   使用：Graphics() 以預乘 alpha 在複製來的背景上疊加（永遠不要把應透明的像素寫成 alpha = 0）
//   解構：釋放 GDI+ 物件 → GdiFlush → 一次 BitBlt 寫回
// ---------------------------------------------------------------------------
class PargbCanvas
{
public:
    PargbCanvas(DibSurface& surface, HDC target, int x, int y, int w, int h);
    ~PargbCanvas();
    PargbCanvas(const PargbCanvas&) = delete;
    PargbCanvas& operator=(const PargbCanvas&) = delete;

    bool Ok() const { return m_graphics.has_value(); }
    Gdiplus::Graphics& Graphics() { return *m_graphics; }

private:
    DibSurface& m_surface;
    HDC m_target;
    int m_x, m_y, m_w, m_h;
    std::optional<Gdiplus::Bitmap> m_bitmap;
    std::optional<Gdiplus::Graphics> m_graphics;
};

// ---------------------------------------------------------------------------
// 每次 DrawItem 的情境資訊
// ---------------------------------------------------------------------------
struct ItemDrawInfo
{
    DrawTarget target{};
    HDC hdc{};
    RECT rect{};         // 視窗用戶區座標（HB #1）
    long long frame{};
    double frameTimeMs{}; // 動畫時間：該情境這一幀開始的時間
    COLORREF textColor{};
    HFONT font{};        // hDC 目前選入的字型
    int dpi{ 96 };       // 每次繪製時讀取，不快取（兩個視窗的 DPI 可能不同）
    bool darkMode{};
};

// 最近一次繪製的位置與幀號（切片配對、重繪矩形使用）
struct ItemDrawRecord
{
    RECT rect{};
    long long frame{ -100 };
};

// ---------------------------------------------------------------------------
// 所有繪圖情境的狀態。除了 RepaintRect() 之外都只在宿主 UI 執行緒使用。
// ---------------------------------------------------------------------------
class DrawContextManager
{
public:
    void OnDrawTaskbarWnd(const wchar_t* data);
    // isValue：EI_VALUE_TEXT_COLOR（true）或 EI_LABEL_TEXT_COLOR（false）
    void OnTextColor(bool isValue, const wchar_t* data);

    // DrawItem 開頭呼叫：判斷情境、更新幀號與位置、決定文字顏色與 DPI
    ItemDrawInfo BeginItem(ItemKind kind, HDC hdc, int x, int y, int w, int h, bool darkMode, const Config& cfg,
                           ITrafficMonitor* app);

    DibSurface& Surface(DrawTarget target, ItemKind kind);
    ItemDrawRecord LastRecord(DrawTarget target, ItemKind kind) const;
    long long CurrentFrame(DrawTarget target) const { return m_targets[Index(target)].frames.CurrentFrame(); }

    // 任何執行緒：本插件在該視窗中最近兩幀內畫過的所有項目矩形的聯集（InvalidateRect 用；預覽不提供）
    RECT RepaintRect(DrawTarget target) const;

private:
    struct TargetState
    {
        FrameTracker frames;
        std::array<ItemDrawRecord, kItemCount> records{};
        std::optional<COLORREF> valueColor;
        std::optional<COLORREF> labelColor;
        std::array<DibSurface, kItemCount> surfaces;
    };

    bool m_taskbarFlag{};
    // 文字顏色先暫存，到下一次 DrawItem 才歸給實際的情境：
    // 工作列在 EI_DRAW_TASKBAR_WND 之前送顏色（V1.86 TaskBarDlg.cpp:348-357），
    // 而且皮膚預覽與主視窗都送 "0"，只有在 DrawItem 拿到 hDC 時才分得出來。
    std::optional<COLORREF> m_pendingValueColor;
    std::optional<COLORREF> m_pendingLabelColor;
    std::array<TargetState, kDrawTargetCount> m_targets;

    mutable std::mutex m_repaintMutex;
    std::array<RECT, 2> m_repaintRects{}; // Taskbar、MainWindow
};

} // namespace av
