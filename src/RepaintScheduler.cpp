#include "RepaintScheduler.h"

#include <thread>

namespace av
{
namespace
{
// 停止狀態下多久醒來檢查一次（正常情況由 RequestFrame 喚醒）
constexpr DWORD kIdleCheckMs = 1000;
} // namespace

RepaintScheduler::RepaintScheduler(Callbacks callbacks) : m_callbacks(std::move(callbacks)) {}

void RepaintScheduler::Start()
{
    if (m_started.exchange(true))
        return;
    m_stopEvent = MakeUniqueHandle(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    m_wakeEvent = MakeUniqueHandle(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!m_stopEvent || !m_wakeEvent)
    {
        DebugLog(L"RepaintScheduler: CreateEvent 失敗（{}），不補發重繪", GetLastError());
        return;
    }
    std::thread([this] { ThreadMain(); }).detach();
}

void RepaintScheduler::RequestFrame() noexcept
{
    m_frameRequested = true;
    if (m_wakeEvent)
        SetEvent(m_wakeEvent.get());
}

void RepaintScheduler::RequestStop() noexcept
{
    m_stop = true;
    if (m_stopEvent)
        SetEvent(m_stopEvent.get());
}

int RepaintScheduler::Fps() const
{
    return Guarded(30, [&] { return m_callbacks.fps ? m_callbacks.fps() : 30; });
}

bool RepaintScheduler::Animating() const
{
    return Guarded(false, [&] { return m_callbacks.animating ? m_callbacks.animating() : false; });
}

void RepaintScheduler::Invalidate(int fps)
{
    GuardedVoid([&]
    {
        if (m_callbacks.invalidate)
            m_callbacks.invalidate(fps);
    });
    m_invalidates.fetch_add(1, std::memory_order_relaxed);
}

void RepaintScheduler::ThreadMain() noexcept
{
    try
    {
        Run();
    }
    catch (...)
    {
        DebugLog(L"RepaintScheduler: 重繪執行緒發生例外，停止補發重繪");
    }
}

void RepaintScheduler::Run()
{
    // 高精度可等待計時器（已驗證可穩定達到 60 FPS）；不支援時退回一般計時器，不使用 timeBeginPeriod
    UniqueHandle timer = MakeUniqueHandle(
        CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));
    const bool high_res = static_cast<bool>(timer);
    if (!timer)
        timer = MakeUniqueHandle(CreateWaitableTimerW(nullptr, FALSE, nullptr));
    if (!timer)
    {
        DebugLog(L"RepaintScheduler: 無法建立計時器（{}）", GetLastError());
        return;
    }
    DebugLog(L"RepaintScheduler: 啟動，高精度計時器 = {}", high_res);

    const HANDLE timer_handles[] = { m_stopEvent.get(), timer.get() };
    const HANDLE idle_handles[] = { m_stopEvent.get(), m_wakeEvent.get() };
    bool was_animating = false;

    while (!m_stop)
    {
        if (Animating())
        {
            const int fps = std::clamp(Fps(), 1, 240);
            LARGE_INTEGER due{};
            due.QuadPart = -static_cast<LONGLONG>(10'000'000 / fps); // 相對時間，100 ns 單位
            if (!SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE))
                return;
            WaitForMultipleObjects(2, timer_handles, FALSE, 1000);
            if (m_stop)
                break;
            m_frameRequested = false;
            Invalidate(fps);
            was_animating = true;
            continue;
        }

        // 完全靜止：停止計時，回到宿主自身的更新頻率。
        // 剛停下來時補發最後一次，讓最終的靜止畫面（歸零、基準線）立刻顯示，不必等宿主的下一次重繪。
        if (was_animating || m_frameRequested.exchange(false))
        {
            Invalidate(Fps());
            was_animating = false;
        }
        WaitForMultipleObjects(2, idle_handles, FALSE, kIdleCheckMs);
    }
}

} // namespace av
