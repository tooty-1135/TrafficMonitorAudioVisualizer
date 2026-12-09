// 媒體資訊：GSMTC（規格 A.1、A.2、A.3 第 2 步、A.6）
//
// 專用背景執行緒（WinRT MTA）。GSMTC 的事件回呼只設定旗標並喚醒這個執行緒，
// 所有 WinRT 呼叫（查詢屬性、播放狀態、封面、AppInfo）都在這個執行緒上進行。
// 結果寫入受鎖保護的 MediaSnapshot，繪圖端與 GetTooltipInfo 只複製 shared_ptr。
#pragma once

#include "Common.h"
#include "MediaTypes.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace av
{
class MediaSession
{
public:
    using Notify = std::function<void()>;

    // onChanged：快照內容變更後在媒體執行緒上呼叫（用來喚醒重繪執行緒）
    explicit MediaSession(Notify onChanged);
    MediaSession(const MediaSession&) = delete;
    MediaSession& operator=(const MediaSession&) = delete;

    // UI 執行緒（OnInitialize）：啟動專用執行緒（只啟動一次）
    void Start();

    // 任何時候（包括持有 loader lock 的解構函式中）：只設定停止旗標並 SetEvent，不等待（2.1）
    void RequestStop() noexcept;

    // 任何執行緒：最新快照（永遠不是 nullptr）
    std::shared_ptr<const MediaSnapshot> Snapshot() const;

    // 任何執行緒：是否有任何一個工作階段正在播放（C.5 閒置判定）
    bool AnyPlaying() const { return m_anyPlaying.load(); }

    // GSMTC 事件回呼（系統的執行緒）：只設定旗標並 SetEvent
    enum DirtyFlag : std::uint32_t
    {
        kSessionsDirty = 1u << 0, // 目前工作階段或工作階段清單改變：重新訂閱
        kPropertiesDirty = 1u << 1,
        kPlaybackDirty = 1u << 2,
        kPlaybackPoll = 1u << 3,  // 定期重讀播放狀態（不是事件）
    };
    void Signal(std::uint32_t flags) noexcept;

private:
    void ThreadMain() noexcept;
    void Run();
    // 連線到工作階段管理員並處理事件，直到停止（回傳 true）或發生錯誤（回傳 false）
    bool RunManager();
    // 等待事件；收到停止要求時回傳 false
    bool Wait(DWORD timeoutMs);
    void Publish(MediaSnapshot next);
    // A.3 第 2 步：AppInfo 顯示名稱，依 AUMID 快取（只在媒體執行緒使用）
    std::wstring PackagedAppName(const std::wstring& aumid);

    Notify m_onChanged;
    std::atomic<bool> m_started{ false };
    std::atomic<bool> m_stop{ false };
    std::atomic<std::uint32_t> m_dirty{ 0 };
    std::atomic<bool> m_anyPlaying{ false };
    UniqueHandle m_stopEvent;
    UniqueHandle m_wakeEvent;

    mutable std::mutex m_mutex;
    std::shared_ptr<const MediaSnapshot> m_snapshot{ std::make_shared<const MediaSnapshot>() };

    std::map<std::wstring, std::wstring> m_packagedNames; // 媒體執行緒
};

} // namespace av
