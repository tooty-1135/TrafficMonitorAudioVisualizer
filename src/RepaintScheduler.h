// 高幀率重繪排程（規格 C.4）
#pragma once

#include "Common.h"

#include <atomic>
#include <functional>

namespace av
{
class RepaintScheduler
{
public:
    struct Callbacks
    {
        std::function<int()> fps;              // 目標幀率（15 / 30 / 60）
        std::function<bool()> animating;       // 是否需要動畫（頻譜非靜止、跑馬燈捲動、峰值點下落）
        std::function<void(int fps)> invalidate; // 對各視窗呼叫 InvalidateRect（重繪執行緒）
    };

    explicit RepaintScheduler(Callbacks callbacks);
    RepaintScheduler(const RepaintScheduler&) = delete;
    RepaintScheduler& operator=(const RepaintScheduler&) = delete;

    // UI 執行緒（OnInitialize）：啟動重繪執行緒（只啟動一次）
    void Start();

    // 任何執行緒：喚醒停止中的重繪執行緒，至少補發一次重繪；若此時需要動畫，就依幀率持續重繪
    void RequestFrame() noexcept;

    // 任何時候（包括持有 loader lock 的解構函式中）：只設定旗標並 SetEvent，不等待執行緒結束（2.1）
    void RequestStop() noexcept;

    // 統計：重繪執行緒實際送出的 invalidate 次數
    unsigned long long InvalidateCount() const { return m_invalidates.load(std::memory_order_relaxed); }

private:
    void ThreadMain() noexcept;
    void Run();
    int Fps() const;
    bool Animating() const;
    void Invalidate(int fps);

    Callbacks m_callbacks;
    std::atomic<bool> m_started{ false };
    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_frameRequested{ false };
    std::atomic<unsigned long long> m_invalidates{ 0 };
    UniqueHandle m_stopEvent;
    UniqueHandle m_wakeEvent;
};

} // namespace av
