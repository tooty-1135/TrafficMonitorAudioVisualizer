#include "MediaSession.h"

#include "AppNameResolver.h"
#include "CoverDecoder.h"

#include <shcore.h>
#include <shobjidl_core.h>
#include <wrl/client.h>

#include <winrt/base.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

#include <thread>
#include <vector>

namespace av
{
namespace
{
namespace wmc = winrt::Windows::Media::Control;
using Manager = wmc::GlobalSystemMediaTransportControlsSessionManager;
using Session = wmc::GlobalSystemMediaTransportControlsSession;
using MediaProperties = wmc::GlobalSystemMediaTransportControlsSessionMediaProperties;
using PlaybackStatus = wmc::GlobalSystemMediaTransportControlsSessionPlaybackStatus;

// WinRT 失敗時清空快取並在 5 秒後重試（A.1）
constexpr DWORD kRetryDelayMs = 5000;
// 播放狀態的輪詢間隔：PlaybackInfoChanged 不可靠時的退路（GetPlaybackInfo 是同步呼叫，成本很低）
constexpr DWORD kPlaybackPollMs = 500;

PlaybackState ToPlaybackState(PlaybackStatus s)
{
    switch (s)
    {
    case PlaybackStatus::Playing: return PlaybackState::Playing;
    case PlaybackStatus::Paused: return PlaybackState::Paused;
    default: return PlaybackState::Stopped;
    }
}

// 訂閱中的事件：切換工作階段時先解除舊的訂閱（A.1）
struct WatchedSession
{
    Session session{ nullptr };
    winrt::event_token playback{};
    winrt::event_token properties{};
};

void Unwatch(std::vector<WatchedSession>& list) noexcept
{
    for (auto& w : list)
    {
        try
        {
            if (w.playback.value != 0)
                w.session.PlaybackInfoChanged(w.playback);
        }
        catch (...)
        {
        }
        try
        {
            if (w.properties.value != 0)
                w.session.MediaPropertiesChanged(w.properties);
        }
        catch (...)
        {
        }
    }
    list.clear();
}

// A.6：Thumbnail().OpenReadAsync() → IStream → WIC 解碼並複製像素
std::shared_ptr<const CoverImage> LoadCover(const MediaProperties& props)
{
    auto ref = props.Thumbnail();
    if (!ref)
        return nullptr;
    auto stream = ref.OpenReadAsync().get();
    if (!stream)
        return nullptr;
    Microsoft::WRL::ComPtr<IStream> istream;
    if (FAILED(CreateStreamOverRandomAccessStream(winrt::get_unknown(stream), IID_PPV_ARGS(&istream))))
        return nullptr;
    return DecodeCoverImage(istream.Get());
}

// 「開始」功能表中登記的 App 名稱：shell:AppsFolder\<AUMID>。
// 自行設定 AUMID 的桌面 App（例如 Electron App）AppInfo 查不到，但通常有登記捷徑。
std::wstring AppsFolderDisplayName(const std::wstring& aumid)
{
    Microsoft::WRL::ComPtr<IShellItem> item;
    const std::wstring path = L"shell:AppsFolder\\" + aumid;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))))
        return {};
    PWSTR name = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) || name == nullptr)
        return {};
    std::wstring result = name;
    CoTaskMemFree(name);
    return result == aumid ? std::wstring() : result;
}

std::wstring CoverKey(const MediaSnapshot& s)
{
    return s.aumid + L'\n' + s.title + L'\n' + s.artist + L'\n' + s.album;
}

void ClearTrackFields(MediaSnapshot& s)
{
    s.title.clear();
    s.artist.clear();
    s.album.clear();
    s.albumArtist.clear();
    s.subtitle.clear();
    s.track = 0;
    s.totalTracks = 0;
    s.genres.clear();
}

} // namespace

MediaSession::MediaSession(Notify onChanged) : m_onChanged(std::move(onChanged)) {}

void MediaSession::Start()
{
    if (m_started.exchange(true))
        return;
    m_stopEvent = MakeUniqueHandle(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    m_wakeEvent = MakeUniqueHandle(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!m_stopEvent || !m_wakeEvent)
    {
        DebugLog(L"MediaSession: CreateEvent 失敗（{}），不讀取媒體資訊", GetLastError());
        return;
    }
    // 不 join：解構時（loader lock）只設定停止旗標，行程結束時由系統回收（2.1）
    std::thread([this] { ThreadMain(); }).detach();
}

void MediaSession::RequestStop() noexcept
{
    m_stop = true;
    if (m_stopEvent)
        SetEvent(m_stopEvent.get());
}

std::shared_ptr<const MediaSnapshot> MediaSession::Snapshot() const
{
    std::lock_guard lock(m_mutex);
    return m_snapshot;
}

void MediaSession::Signal(std::uint32_t flags) noexcept
{
    m_dirty.fetch_or(flags);
    if (m_wakeEvent)
        SetEvent(m_wakeEvent.get());
}

void MediaSession::ThreadMain() noexcept
{
    try
    {
        Run();
    }
    catch (...)
    {
        DebugLog(L"MediaSession: 執行緒發生未預期的例外，停止讀取媒體資訊");
    }
}

void MediaSession::Run()
{
    // 專用執行緒：WinRT MTA。宿主 UI 是 MFC/STA，不可在那裡呼叫 .get()（A.1）
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    while (!m_stop)
    {
        if (RunManager() || m_stop)
            break;
        Publish(MediaSnapshot{});
        WaitForSingleObject(m_stopEvent.get(), kRetryDelayMs);
    }
    winrt::uninit_apartment();
}

bool MediaSession::Wait(DWORD timeoutMs)
{
    const HANDLE handles[2]{ m_stopEvent.get(), m_wakeEvent.get() };
    const DWORD r = WaitForMultipleObjects(2, handles, FALSE, timeoutMs);
    return !m_stop && r != WAIT_OBJECT_0 && r != WAIT_FAILED;
}

bool MediaSession::RunManager()
{
    Manager manager{ nullptr };
    winrt::event_token currentToken{};
    winrt::event_token sessionsToken{};
    std::vector<WatchedSession> watched;
    auto cleanup = [&]() noexcept
    {
        Unwatch(watched);
        try
        {
            if (manager && currentToken.value != 0)
                manager.CurrentSessionChanged(currentToken);
            if (manager && sessionsToken.value != 0)
                manager.SessionsChanged(sessionsToken);
        }
        catch (...)
        {
        }
    };

    try
    {
        manager = Manager::RequestAsync().get();
        currentToken = manager.CurrentSessionChanged([this](auto&&, auto&&) { Signal(kSessionsDirty); });
        sessionsToken = manager.SessionsChanged([this](auto&&, auto&&) { Signal(kSessionsDirty); });
        m_dirty.fetch_or(kSessionsDirty);

        Session current{ nullptr };
        MediaSnapshot next;
        std::wstring coverKey;
        while (!m_stop)
        {
            std::uint32_t work = m_dirty.exchange(0);

            if ((work & kSessionsDirty) != 0)
            {
                Unwatch(watched);
                current = manager.GetCurrentSession();
                for (const Session& s : manager.GetSessions())
                {
                    WatchedSession w;
                    w.session = s;
                    w.playback = s.PlaybackInfoChanged([this](auto&&, auto&&) { Signal(kPlaybackDirty); });
                    watched.push_back(std::move(w));
                }
                if (current)
                {
                    WatchedSession w;
                    w.session = current;
                    w.properties = current.MediaPropertiesChanged([this](auto&&, auto&&) { Signal(kPropertiesDirty); });
                    watched.push_back(std::move(w));
                }
                work |= kPropertiesDirty | kPlaybackDirty;
            }

            if ((work & kPropertiesDirty) != 0)
            {
                if (!current)
                {
                    next = MediaSnapshot{};
                    coverKey.clear();
                }
                else
                {
                    // 個別工作階段的失敗（例如來源 App 剛關閉）只清空欄位；之後會收到 SessionsChanged
                    std::shared_ptr<const CoverImage> cover;
                    try
                    {
                        next.hasSession = true;
                        next.aumid = current.SourceAppUserModelId().c_str();
                        next.packagedAppName = PackagedAppName(next.aumid);
                        MediaProperties props = current.TryGetMediaPropertiesAsync().get();
                        ClearTrackFields(next);
                        if (props)
                        {
                            next.title = props.Title().c_str();
                            next.artist = props.Artist().c_str();
                            next.album = props.AlbumTitle().c_str();
                            next.albumArtist = props.AlbumArtist().c_str();
                            next.subtitle = props.Subtitle().c_str();
                            next.track = props.TrackNumber();
                            next.totalTracks = props.AlbumTrackCount();
                            for (const auto& g : props.Genres())
                                next.genres.emplace_back(g.c_str());
                            try
                            {
                                cover = LoadCover(props);
                            }
                            catch (const winrt::hresult_error&)
                            {
                                cover = nullptr;
                            }
                        }
                    }
                    catch (const winrt::hresult_error& e)
                    {
                        DebugLog(L"MediaSession: 讀取媒體屬性失敗：{} (0x{:08X})", std::wstring_view(e.message()),
                                 static_cast<std::uint32_t>(e.code().value));
                        ClearTrackFields(next);
                    }

                    // 封面以 AUMID + 標題 + 演出者 + 專輯 為鍵（A.6）。
                    // 許多 App（Spotify、瀏覽器）的封面比標題晚送達，所以同一個鍵收到新封面時也更新；
                    // 像素相同時沿用舊的指標，快照就不會被當成變更。同一個鍵暫時取不到封面時保留舊的。
                    const std::wstring key = CoverKey(next);
                    if (key != coverKey)
                        next.cover = cover;
                    else if (cover && !SameCoverPixels(cover.get(), next.cover.get()))
                        next.cover = cover;
                    coverKey = key;
                }
            }

            if ((work & (kPropertiesDirty | kPlaybackDirty | kPlaybackPoll)) != 0)
            {
                const PlaybackState before = next.status;
                const bool beforeAny = next.anyPlaying;
                bool anyPlaying = false;
                for (const auto& w : watched)
                {
                    if (w.playback.value == 0)
                        continue;
                    try
                    {
                        auto info = w.session.GetPlaybackInfo();
                        if (info && info.PlaybackStatus() == PlaybackStatus::Playing)
                            anyPlaying = true;
                    }
                    catch (const winrt::hresult_error&)
                    {
                    }
                }
                next.anyPlaying = anyPlaying;
                next.status = PlaybackState::Stopped;
                if (current)
                {
                    try
                    {
                        auto info = current.GetPlaybackInfo();
                        if (info)
                            next.status = ToPlaybackState(info.PlaybackStatus());
                    }
                    catch (const winrt::hresult_error&)
                    {
                    }
                }
                if (next.status != before || next.anyPlaying != beforeAny)
                {
                    // 只靠輪詢才發現的變更 = 來源 App 沒有送 PlaybackInfoChanged（或送的時候狀態還沒更新）
                    const bool byPoll = (work & (kPropertiesDirty | kPlaybackDirty)) == 0;
                    DebugLog(L"MediaSession: 播放狀態 {} → {}（anyPlaying {}）{}", static_cast<int>(before),
                             static_cast<int>(next.status), next.anyPlaying,
                             byPoll ? L"：由輪詢發現，事件沒有送達" : L"：由事件觸發");
                }
            }

            Publish(next);
            // 有工作階段時定期重讀播放狀態：有些 App 不可靠地送出 PlaybackInfoChanged（實測狀態會停在暫停）
            const bool poll = current || !watched.empty();
            if (!Wait(poll ? kPlaybackPollMs : INFINITE))
                break;
            if (poll && m_dirty.load() == 0)
                m_dirty.fetch_or(kPlaybackPoll);
        }
        cleanup();
        return true;
    }
    catch (const winrt::hresult_error& e)
    {
        DebugLog(L"MediaSession: GSMTC 失敗：{} (0x{:08X})，{} 秒後重試", std::wstring_view(e.message()),
                 static_cast<std::uint32_t>(e.code().value), kRetryDelayMs / 1000);
    }
    catch (...)
    {
        DebugLog(L"MediaSession: GSMTC 發生未預期的例外，{} 秒後重試", kRetryDelayMs / 1000);
    }
    cleanup();
    return false;
}

void MediaSession::Publish(MediaSnapshot next)
{
    m_anyPlaying = next.anyPlaying;
    {
        std::lock_guard lock(m_mutex);
        if (m_snapshot->SameContent(next))
            return;
        next.version = m_snapshot->version + 1;
        m_snapshot = std::make_shared<const MediaSnapshot>(std::move(next));
    }
    if (m_onChanged)
        m_onChanged();
}

std::wstring MediaSession::PackagedAppName(const std::wstring& aumid)
{
    if (aumid.empty() || LookupBuiltinAppName(aumid, false))
        return {}; // 內建表優先（A.3 第 1 步），不必查詢
    if (auto it = m_packagedNames.find(aumid); it != m_packagedNames.end())
        return it->second;

    std::wstring name;
    try
    {
        // Windows 10 2004 以上才有 AppInfo::GetFromAppUserModelId
        static const bool available = winrt::Windows::Foundation::Metadata::ApiInformation::IsMethodPresent(
            L"Windows.ApplicationModel.AppInfo", L"GetFromAppUserModelId");
        if (available)
        {
            auto info = winrt::Windows::ApplicationModel::AppInfo::GetFromAppUserModelId(aumid);
            if (info)
                name = info.DisplayInfo().DisplayName().c_str();
        }
    }
    catch (const winrt::hresult_error&)
    {
        // 一般 Win32 App 的 AUMID 查不到
    }
    if (name.empty())
        name = AppsFolderDisplayName(aumid); // 都查不到時交給第 3、4 步
    m_packagedNames.emplace(aumid, name);
    return name;
}

} // namespace av
