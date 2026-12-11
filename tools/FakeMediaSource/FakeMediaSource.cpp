// 假的媒體來源：向 Windows 系統媒體控制（SMTC）發布媒體資訊，給插件的 GSMTC 讀取。
// 用於第 9 節情境測試（快速切歌、播放狀態快速切換、來源關閉與重開、多個來源）與
// 第 8.2 節「頻繁切歌」的長時間資源測試。不播放任何聲音。
//
// 桌面程式透過 ISystemMediaTransportControlsInterop::GetForWindow 為隱藏視窗取得 SMTC。
// 每個視窗以 PKEY_AppUserModel_ID 設定自己的 AUMID，所以一個行程開多個視窗就是多個 GSMTC 來源。

#include <windows.h>
#include <shcore.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shobjidl_core.h>
#include <propsys.h>
#include <propkey.h>
#include <propvarutil.h>
#include <systemmediatransportcontrolsinterop.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>

#include <fcntl.h>
#include <io.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace
{
namespace wm = winrt::Windows::Media;
namespace wss = winrt::Windows::Storage::Streams;
namespace wmc = winrt::Windows::Media::Control;

enum class Scenario
{
    Tracks, // 每次換曲目（標題、演出者、專輯、封面、曲目編號），狀態維持播放中
    Status, // 曲目不變，播放／暫停／停止等狀態快速切換
    Mixed,  // 隨機混合換曲目與換狀態
    Churn,  // Mixed，並且每隔一段時間關閉所有 SMTC 後重新建立（來源關閉後重開）
    List,   // 列出目前 GSMTC 看到的工作階段後結束（驗證用）
};

struct Options
{
    Scenario scenario = Scenario::Mixed;
    double rate = 4.0;     // 每秒變更次數
    double duration = 0;   // 秒；0 = 直到 Ctrl+C
    int windows = 1;       // 每個視窗一個 SMTC 來源
    std::wstring aumid = L"AVTest.FakeMediaSource";
    double up = 10;        // Churn：每次存活秒數
    double down = 3;       // Churn：關閉後等待秒數
    unsigned seed = 1;
    bool verbose = false;  // 每次變更都印出
};

void PrintUsage()
{
    std::fwprintf(stderr,
                  L"FakeMediaSource [選項]\n"
                  L"  --scenario tracks|status|mixed|churn|list  預設 mixed\n"
                  L"  --rate <每秒次數>      預設 4\n"
                  L"  --duration <秒>        0 = 直到 Ctrl+C（預設）\n"
                  L"  --windows <數量>       同一行程開幾個來源（預設 1），AUMID 依序加上 .1 .2 …\n"
                  L"  --aumid <識別碼>       預設 AVTest.FakeMediaSource\n"
                  L"  --up <秒> --down <秒>  churn：存活與關閉的時間（預設 10 / 3）\n"
                  L"  --seed <數字>          亂數種子\n"
                  L"  --verbose              每次變更都印出\n");
}

bool ParseOptions(Options& o)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv)
        return false;
    std::unique_ptr<LPWSTR, decltype(&LocalFree)> guard(argv, LocalFree);
    for (int i = 1; i < argc; ++i)
    {
        const std::wstring a = argv[i];
        auto value = [&]() -> const wchar_t* { return i + 1 < argc ? argv[++i] : nullptr; };
        if (a == L"--scenario")
        {
            const wchar_t* v = value();
            if (!v)
                return false;
            const std::wstring s = v;
            if (s == L"tracks") o.scenario = Scenario::Tracks;
            else if (s == L"status") o.scenario = Scenario::Status;
            else if (s == L"mixed") o.scenario = Scenario::Mixed;
            else if (s == L"churn") o.scenario = Scenario::Churn;
            else if (s == L"list") o.scenario = Scenario::List;
            else return false;
        }
        else if (a == L"--rate") { auto v = value(); if (!v) return false; o.rate = _wtof(v); }
        else if (a == L"--duration") { auto v = value(); if (!v) return false; o.duration = _wtof(v); }
        else if (a == L"--windows") { auto v = value(); if (!v) return false; o.windows = _wtoi(v); }
        else if (a == L"--aumid") { auto v = value(); if (!v) return false; o.aumid = v; }
        else if (a == L"--up") { auto v = value(); if (!v) return false; o.up = _wtof(v); }
        else if (a == L"--down") { auto v = value(); if (!v) return false; o.down = _wtof(v); }
        else if (a == L"--seed") { auto v = value(); if (!v) return false; o.seed = static_cast<unsigned>(_wtoi(v)); }
        else if (a == L"--verbose") o.verbose = true;
        else return false;
    }
    if (o.rate <= 0 || o.rate > 100 || o.windows < 1 || o.windows > 16 || o.up <= 0 || o.down < 0)
        return false;
    return true;
}

// ---------- 測試資料 ----------

// 長短交替：短字、長到需要跑馬燈、中文、emoji（含 ZWJ 與代理對）、CJK 擴充 B、RTL、空字串
const wchar_t* const kTitles[] = {
    L"Short",
    L"A very long English title that definitely does not fit in the taskbar so the marquee has to scroll it",
    L"短",
    L"非常長的中文歌曲標題，用來測試跑馬燈捲動與切歌時捲動位置是否正確重設，而且不會造成資源洩漏",
    L"🎵 Emoji 曲名 🎶✨👩‍🎤🏳️‍🌈",
    L"",
    L"Mixed 混合 テスト 한국어 Ελληνικά",
    L"𠀀𠀁𠀂 CJK Ext-B",
    L"مرحبا بالعالم (RTL)",
    L"Tab\tand   spaces",
};
const wchar_t* const kArtists[] = {
    L"Artist",
    L"",
    L"周杰倫",
    L"A Really Long Artist Name Featuring Several Other Artists And An Orchestra",
    L"😀 Emoji Band",
    L"米津玄師",
};
const wchar_t* const kAlbums[] = {
    L"Album",
    L"",
    L"專輯名稱很長很長很長很長很長很長很長很長很長",
    L"🎧",
    L"Greatest Hits (Deluxe Remastered Anniversary Edition)",
};

enum class CoverKind
{
    None,    // 沒有封面
    Square,  // 正方形
    Wide,    // 寬
    Tall,    // 高
    Tiny,    // 1×1
    Huge,    // 大於解碼上限
    Corrupt, // 不是圖片的資料
};

struct CoverSpec
{
    CoverKind kind;
    int w;
    int h;
};

const CoverSpec kCovers[] = {
    { CoverKind::Square, 128, 128 }, { CoverKind::None, 0, 0 },    { CoverKind::Wide, 300, 120 },
    { CoverKind::Square, 64, 64 },   { CoverKind::Tall, 90, 240 }, { CoverKind::Huge, 900, 900 },
    { CoverKind::Tiny, 1, 1 },       { CoverKind::None, 0, 0 },    { CoverKind::Corrupt, 0, 0 },
    { CoverKind::Square, 256, 256 },
};

// 24 位元 BMP（WIC 可解碼）。顏色由序號決定，每首都不同
std::vector<std::uint8_t> MakeBmp(int w, int h, std::uint32_t seed)
{
    const int stride = (w * 3 + 3) & ~3;
    const std::uint32_t imageSize = static_cast<std::uint32_t>(stride) * static_cast<std::uint32_t>(h);
    std::vector<std::uint8_t> data(14 + 40 + imageSize);
    auto put16 = [&](size_t at, std::uint16_t v) { data[at] = v & 0xFF; data[at + 1] = v >> 8; };
    auto put32 = [&](size_t at, std::uint32_t v) {
        for (int i = 0; i < 4; ++i)
            data[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
    };
    data[0] = 'B';
    data[1] = 'M';
    put32(2, static_cast<std::uint32_t>(data.size()));
    put32(10, 54);
    put32(14, 40);
    put32(18, static_cast<std::uint32_t>(w));
    put32(22, static_cast<std::uint32_t>(h)); // 由下往上
    put16(26, 1);
    put16(28, 24);
    put32(34, imageSize);

    const std::uint8_t r0 = static_cast<std::uint8_t>(seed * 97);
    const std::uint8_t g0 = static_cast<std::uint8_t>(seed * 57 + 80);
    const std::uint8_t b0 = static_cast<std::uint8_t>(seed * 31 + 160);
    for (int y = 0; y < h; ++y)
    {
        std::uint8_t* row = data.data() + 54 + static_cast<size_t>(y) * stride;
        for (int x = 0; x < w; ++x)
        {
            const bool stripe = ((x / 16) + (y / 16)) % 2 == 0;
            row[x * 3 + 0] = static_cast<std::uint8_t>(b0 + (stripe ? 0 : 40));
            row[x * 3 + 1] = static_cast<std::uint8_t>(g0 + y * 64 / (h ? h : 1));
            row[x * 3 + 2] = static_cast<std::uint8_t>(r0 + x * 64 / (w ? w : 1));
        }
    }
    return data;
}

// 同步建立 IRandomAccessStream（不需要在 STA 上 .get()）
wss::IRandomAccessStream MakeStream(const std::vector<std::uint8_t>& bytes)
{
    winrt::com_ptr<IStream> mem;
    mem.attach(SHCreateMemStream(bytes.data(), static_cast<UINT>(bytes.size())));
    if (!mem)
        winrt::throw_hresult(E_OUTOFMEMORY);
    wss::IRandomAccessStream ras{ nullptr };
    winrt::check_hresult(CreateRandomAccessStreamOverStream(mem.get(), BSOS_DEFAULT,
                                                            winrt::guid_of<wss::IRandomAccessStream>(),
                                                            winrt::put_abi(ras)));
    return ras;
}

// ---------- 來源 ----------

constexpr wchar_t kWindowClass[] = L"AVTestFakeMediaSource";

struct Source
{
    std::wstring aumid;
    HWND hwnd = nullptr;
    wm::SystemMediaTransportControls smtc{ nullptr };
    std::uint32_t track = 0;
    wm::MediaPlaybackStatus status = wm::MediaPlaybackStatus::Playing;
    std::wstring lastText;
};

void SetWindowAumid(HWND hwnd, const std::wstring& aumid)
{
    winrt::com_ptr<IPropertyStore> store;
    if (FAILED(SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(store.put()))))
        return;
    PROPVARIANT pv;
    if (SUCCEEDED(InitPropVariantFromString(aumid.c_str(), &pv)))
    {
        store->SetValue(PKEY_AppUserModel_ID, pv);
        PropVariantClear(&pv);
    }
}

bool Open(Source& s)
{
    s.hwnd = CreateWindowExW(0, kWindowClass, s.aumid.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             200, 100, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!s.hwnd)
        return false;
    SetWindowAumid(s.hwnd, s.aumid);
    try
    {
        auto interop = winrt::get_activation_factory<wm::SystemMediaTransportControls,
                                                     ISystemMediaTransportControlsInterop>();
        winrt::check_hresult(
            interop->GetForWindow(s.hwnd, winrt::guid_of<wm::SystemMediaTransportControls>(), winrt::put_abi(s.smtc)));
        s.smtc.IsEnabled(true);
        s.smtc.IsPlayEnabled(true);
        s.smtc.IsPauseEnabled(true);
        s.smtc.IsStopEnabled(true);
        s.smtc.IsNextEnabled(true);
        s.smtc.IsPreviousEnabled(true);
        s.smtc.DisplayUpdater().Type(wm::MediaPlaybackType::Music);
        return true;
    }
    catch (const winrt::hresult_error& e)
    {
        std::fwprintf(stderr, L"[%s] 取得 SMTC 失敗：0x%08X %s\n", s.aumid.c_str(),
                      static_cast<unsigned>(e.code().value), e.message().c_str());
        s.smtc = nullptr;
        DestroyWindow(s.hwnd);
        s.hwnd = nullptr;
        return false;
    }
}

// 來源關閉：先告知 Closed、清空，再釋放 SMTC 並銷毀視窗
void Close(Source& s)
{
    if (s.smtc)
    {
        try
        {
            s.smtc.PlaybackStatus(wm::MediaPlaybackStatus::Closed);
            s.smtc.DisplayUpdater().ClearAll();
            s.smtc.DisplayUpdater().Update();
            s.smtc.IsEnabled(false);
        }
        catch (const winrt::hresult_error&)
        {
        }
        s.smtc = nullptr;
    }
    if (s.hwnd)
    {
        DestroyWindow(s.hwnd);
        s.hwnd = nullptr;
    }
}

const wchar_t* StatusName(wm::MediaPlaybackStatus st)
{
    switch (st)
    {
    case wm::MediaPlaybackStatus::Closed: return L"Closed";
    case wm::MediaPlaybackStatus::Changing: return L"Changing";
    case wm::MediaPlaybackStatus::Stopped: return L"Stopped";
    case wm::MediaPlaybackStatus::Playing: return L"Playing";
    case wm::MediaPlaybackStatus::Paused: return L"Paused";
    }
    return L"?";
}

void SetTrack(Source& s, std::uint32_t n)
{
    s.track = n;
    auto du = s.smtc.DisplayUpdater();
    du.Type(wm::MediaPlaybackType::Music);
    auto mp = du.MusicProperties();
    std::wstring title = kTitles[n % std::size(kTitles)];
    if (!title.empty() && n % 3 != 0)
        title += L" #" + std::to_wstring(n); // 大多數曲目唯一；每 3 首有一首與前一輪同名（封面鍵重複）
    mp.Title(title);
    mp.Artist(kArtists[n % std::size(kArtists)]);
    mp.AlbumTitle(kAlbums[n % std::size(kAlbums)]);
    mp.AlbumArtist(n % 4 == 0 ? L"" : L"Album Artist");
    mp.TrackNumber(n % 5 == 0 ? 0 : n % 20 + 1);
    mp.AlbumTrackCount(n % 5 == 0 ? 0 : 20);
    mp.Genres().Clear();
    if (n % 2 == 0)
        mp.Genres().Append(L"Test");

    const CoverSpec& c = kCovers[n % std::size(kCovers)];
    switch (c.kind)
    {
    case CoverKind::None:
        du.Thumbnail(nullptr);
        break;
    case CoverKind::Corrupt:
    {
        std::vector<std::uint8_t> junk(512);
        for (size_t i = 0; i < junk.size(); ++i)
            junk[i] = static_cast<std::uint8_t>(i * 7 + n);
        du.Thumbnail(wss::RandomAccessStreamReference::CreateFromStream(MakeStream(junk)));
        break;
    }
    default:
        du.Thumbnail(wss::RandomAccessStreamReference::CreateFromStream(MakeStream(MakeBmp(c.w, c.h, n))));
        break;
    }
    du.Update();
    s.lastText = title;
}

void SetStatus(Source& s, wm::MediaPlaybackStatus st)
{
    s.status = st;
    s.smtc.PlaybackStatus(st);
}

// ---------- list ----------

int ListSessions()
{
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    auto mgr = wmc::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
    auto current = mgr.GetCurrentSession();
    std::wprintf(L"目前工作階段：%s\n", current ? current.SourceAppUserModelId().c_str() : L"（無）");
    for (const auto& s : mgr.GetSessions())
    {
        std::wstring title;
        try
        {
            auto p = s.TryGetMediaPropertiesAsync().get();
            if (p)
                title = std::wstring(p.Title()) + L" / " + std::wstring(p.Artist());
        }
        catch (const winrt::hresult_error&)
        {
            title = L"（讀取失敗）";
        }
        const auto info = s.GetPlaybackInfo();
        std::wprintf(L"  %s  status=%d  %s\n", s.SourceAppUserModelId().c_str(),
                     info ? static_cast<int>(info.PlaybackStatus()) : -1, title.c_str());
    }
    return 0;
}

// ---------- 主迴圈 ----------

DWORD g_mainThread = 0;

BOOL WINAPI CtrlHandler(DWORD)
{
    PostThreadMessageW(g_mainThread, WM_QUIT, 0, 0);
    return TRUE;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int wmain()
{
    SetConsoleOutputCP(CP_UTF8);
    _setmode(_fileno(stdout), _O_U8TEXT);
    _setmode(_fileno(stderr), _O_U8TEXT);

    Options opt;
    if (!ParseOptions(opt))
    {
        PrintUsage();
        return 2;
    }
    if (opt.scenario == Scenario::List)
    {
        try
        {
            return ListSessions();
        }
        catch (const winrt::hresult_error& e)
        {
            std::fwprintf(stderr, L"GSMTC 失敗：0x%08X\n", static_cast<unsigned>(e.code().value));
            return 1;
        }
    }

    // SMTC 的封面串流在 Update 之後非同步讀取，需要本執行緒持續處理訊息
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    g_mainThread = GetCurrentThreadId();
    SetConsoleCtrlHandler(CtrlHandler, TRUE);

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kWindowClass;
    RegisterClassW(&wc);

    std::vector<Source> sources(static_cast<size_t>(opt.windows));
    for (int i = 0; i < opt.windows; ++i)
        sources[static_cast<size_t>(i)].aumid = opt.windows == 1 ? opt.aumid : opt.aumid + L"." + std::to_wstring(i + 1);

    std::mt19937 rng(opt.seed);
    std::uint32_t nextTrack = opt.seed * 1000;
    std::uint64_t changes = 0;
    std::uint64_t reopenCount = 0;
    const auto start = std::chrono::steady_clock::now();
    auto lastReport = start;

    auto openAll = [&]() {
        for (auto& s : sources)
        {
            if (!Open(s))
                continue;
            SetTrack(s, nextTrack++);
            SetStatus(s, wm::MediaPlaybackStatus::Playing);
        }
    };
    auto closeAll = [&]() {
        for (auto& s : sources)
            Close(s);
    };

    openAll();
    bool open = true;
    std::wprintf(L"開始：scenario=%d rate=%.2f/s windows=%d aumid=%s\n", static_cast<int>(opt.scenario), opt.rate,
                 opt.windows, opt.aumid.c_str());
    std::fflush(stdout);

    // 執行緒計時器（hwnd = NULL）的識別碼由系統指定，以 SetTimer 的回傳值比對
    const UINT tickMs = static_cast<UINT>(1000.0 / opt.rate);
    MSG msg;
    const UINT_PTR tickId = SetTimer(nullptr, 0, tickMs < USER_TIMER_MINIMUM ? USER_TIMER_MINIMUM : tickMs, nullptr);
    const UINT_PTR endId = opt.duration > 0 ? SetTimer(nullptr, 0, static_cast<UINT>(opt.duration * 1000), nullptr) : 0;
    UINT_PTR churnId =
        opt.scenario == Scenario::Churn ? SetTimer(nullptr, 0, static_cast<UINT>(opt.up * 1000), nullptr) : 0;

    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (msg.message == WM_TIMER && msg.hwnd == nullptr)
        {
            if (msg.wParam == endId && endId != 0)
                break;
            if (msg.wParam == churnId && churnId != 0)
            {
                KillTimer(nullptr, churnId);
                if (open)
                {
                    closeAll();
                    open = false;
                    std::wprintf(L"[%.1fs] 關閉所有來源\n",
                                 std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
                    churnId = SetTimer(nullptr, 0, static_cast<UINT>(opt.down * 1000 + 1), nullptr);
                }
                else
                {
                    openAll();
                    open = true;
                    ++reopenCount;
                    std::wprintf(L"[%.1fs] 重新建立來源（第 %llu 次）\n",
                                 std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(),
                                 reopenCount);
                    churnId = SetTimer(nullptr, 0, static_cast<UINT>(opt.up * 1000), nullptr);
                }
                std::fflush(stdout);
                continue;
            }
            if (msg.wParam == tickId && open)
            {
                for (auto& s : sources)
                {
                    if (!s.smtc)
                        continue;
                    try
                    {
                        bool changeTrack = false;
                        bool changeStatus = false;
                        switch (opt.scenario)
                        {
                        case Scenario::Tracks: changeTrack = true; break;
                        case Scenario::Status: changeStatus = true; break;
                        default:
                        {
                            const auto r = rng() % 10;
                            changeTrack = r < 6;
                            changeStatus = r >= 4;
                            break;
                        }
                        }
                        if (changeTrack)
                            SetTrack(s, nextTrack++);
                        if (changeStatus)
                        {
                            static const wm::MediaPlaybackStatus kCycle[] = {
                                wm::MediaPlaybackStatus::Paused,  wm::MediaPlaybackStatus::Playing,
                                wm::MediaPlaybackStatus::Stopped, wm::MediaPlaybackStatus::Playing,
                                wm::MediaPlaybackStatus::Changing, wm::MediaPlaybackStatus::Playing,
                            };
                            SetStatus(s, kCycle[rng() % std::size(kCycle)]);
                        }
                        else if (opt.scenario == Scenario::Tracks)
                        {
                            SetStatus(s, wm::MediaPlaybackStatus::Playing);
                        }
                        ++changes;
                        if (opt.verbose)
                            std::wprintf(L"[%s] #%u %s  %s\n", s.aumid.c_str(), s.track, StatusName(s.status),
                                         s.lastText.c_str());
                    }
                    catch (const winrt::hresult_error& e)
                    {
                        std::fwprintf(stderr, L"[%s] 更新失敗：0x%08X\n", s.aumid.c_str(),
                                      static_cast<unsigned>(e.code().value));
                    }
                }
                const auto now = std::chrono::steady_clock::now();
                if (now - lastReport >= std::chrono::seconds(30))
                {
                    lastReport = now;
                    std::wprintf(L"[%.0fs] 變更 %llu 次，重開 %llu 次，目前 #%u %s\n",
                                 std::chrono::duration<double>(now - start).count(), changes, reopenCount,
                                 sources[0].track, StatusName(sources[0].status));
                    std::fflush(stdout);
                }
            }
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    closeAll();
    std::wprintf(L"結束：變更 %llu 次，重開 %llu 次\n", changes, reopenCount);
    return 0;
}
