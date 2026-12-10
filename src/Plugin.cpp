#include "Plugin.h"

#include "AppNameResolver.h"
#include "Renderer.h"
#include "Version.h"
#include "resource.h"

#include <shellapi.h>

#include <cstdint>

namespace av
{
namespace
{
constexpr int kCommandSettings = 0;
constexpr int kCommandCount = 1;
// 最後一次畫出捲動中的文字之後，重繪排程還要維持動畫多久（宿主自己的重繪會在這段時間內再畫一次）
constexpr double kMarqueeLingerMs = 1000.0;

unsigned StatusTextId(PlaybackState s)
{
    switch (s)
    {
    case PlaybackState::Playing: return IDS_STATUS_PLAYING;
    case PlaybackState::Paused: return IDS_STATUS_PAUSED;
    case PlaybackState::Stopped:
    default: return IDS_STATUS_STOPPED;
    }
}
} // namespace

AudioVisualizerPlugin& AudioVisualizerPlugin::Instance()
{
    static AudioVisualizerPlugin instance;
    return instance;
}

AudioVisualizerPlugin::AudioVisualizerPlugin()
    : m_items{ VisualizerItem{ ItemKind::MediaPanel },    VisualizerItem{ ItemKind::MediaInfo },
               VisualizerItem{ ItemKind::MediaCover },    VisualizerItem{ ItemKind::AudioSpectrum },
               VisualizerItem{ ItemKind::MediaPanelTop }, VisualizerItem{ ItemKind::MediaPanelBottom } },
      m_repaint(RepaintScheduler::Callbacks{
          .fps = [this] { return m_config.Get()->fps; },
          .animating = [this] { return m_spectrum.Active() || MarqueeAnimating(); },
          .invalidate = [this](int fps) { InvalidateHostWindows(fps); },
      }),
      m_pipeline(m_spectrum, [this] { m_repaint.RequestFrame(); }),
      m_audio(m_pipeline, [this] { return MakePipelineParams(*m_config.Get(), m_media.AnyPlaying()); }),
      // 快照變更時喚醒重繪執行緒（C.4）：靜止時也會補發一次重繪，文字與封面立即更新
      m_media([this] { m_repaint.RequestFrame(); })
{
}

// DLL_PROCESS_DETACH（持有 loader lock）：只設定停止旗標並放手，不等待背景執行緒（2.1）
AudioVisualizerPlugin::~AudioVisualizerPlugin()
{
    m_stopping = true;
    m_audio.RequestStop();
    m_media.RequestStop();
    m_repaint.RequestStop();
}

// ---------------------------------------------------------------------------
// ITMPlugin
// ---------------------------------------------------------------------------
IPluginItem* AudioVisualizerPlugin::GetItem(int index)
{
    if (index >= 0 && index < kItemCount)
        return &m_items[index];
    return nullptr;
}

// 宿主的監控背景執行緒（約每秒一次）：只做低成本、非阻塞的工作
void AudioVisualizerPlugin::DataRequired()
{
    m_config.CheckExternalChange();
    GuardedVoid([&] { UpdateStats(); });
}

ITMPlugin::OptionReturn AudioVisualizerPlugin::ShowOptionsDialog(void* hParent)
{
    return Guarded(OR_OPTION_UNCHANGED,
                   [&] { return OpenSettings(static_cast<HWND>(hParent)) ? OR_OPTION_CHANGED : OR_OPTION_UNCHANGED; });
}

const wchar_t* AudioVisualizerPlugin::GetInfo(PluginInfoIndex index)
{
    return Guarded<const wchar_t*>(L"", [&]() -> const wchar_t*
    {
        const auto lang = Language();
        switch (index)
        {
        case TMI_NAME: return Str(IDS_PLUGIN_NAME, lang).c_str();
        case TMI_DESCRIPTION: return Str(IDS_PLUGIN_DESCRIPTION, lang).c_str();
        case TMI_AUTHOR: return L"Asteroid";
        case TMI_COPYRIGHT: return L"Copyright (C) 2026 Asteroid";
        case TMI_VERSION: return AV_VERSION_WSTR;
        case TMI_URL: return L"";
        default: return L"";
        }
    });
}

// UI 執行緒：每次都從最新媒體快照重建（2.2）；無媒體時回傳空字串
const wchar_t* AudioVisualizerPlugin::GetTooltipInfo()
{
    return Guarded<const wchar_t*>(L"", [&]() -> const wchar_t*
    {
        m_tooltip.clear();
        const auto snapshot = m_media.Snapshot();
        if (!snapshot->hasSession)
            return m_tooltip.c_str();
        const auto lang = Language();
        const auto cfg = m_config.Get();
        auto add = [&](unsigned labelId, const std::wstring& value)
        {
            if (value.empty())
                return;
            if (!m_tooltip.empty())
                m_tooltip += L"\n";
            m_tooltip += Str(labelId, lang);
            m_tooltip += value;
        };
        add(IDS_TIP_TITLE, snapshot->title);
        add(IDS_TIP_ARTIST, snapshot->artist);
        add(IDS_TIP_ALBUM, snapshot->album);
        add(IDS_TIP_APP, AppDisplayName(*snapshot, *cfg, lang));
        add(IDS_TIP_STATUS, Str(StatusTextId(snapshot->status), lang));
        return m_tooltip.c_str();
    });
}

void AudioVisualizerPlugin::OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data)
{
    GuardedVoid([&]
    {
        switch (index)
        {
        case EI_DRAW_TASKBAR_WND: m_draw.OnDrawTaskbarWnd(data); break;
        case EI_VALUE_TEXT_COLOR: m_draw.OnTextColor(true, data); break;
        case EI_LABEL_TEXT_COLOR: m_draw.OnTextColor(false, data); break;
        case EI_CONFIG_DIR:
            if (data != nullptr)
                m_hostConfigDir = data;
            break;
        default: break;
        }
    });
}

void* AudioVisualizerPlugin::GetPluginIcon()
{
    if (m_icon == nullptr)
    {
        m_icon = static_cast<HICON>(LoadImageW(ThisModule(), MAKEINTRESOURCEW(IDI_PLUGIN), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                               LR_DEFAULTCOLOR | LR_SHARED));
    }
    return m_icon;
}

int AudioVisualizerPlugin::GetCommandCount()
{
    return kCommandCount;
}

const wchar_t* AudioVisualizerPlugin::GetCommandName(int command_index)
{
    if (command_index != kCommandSettings)
        return nullptr;
    return Guarded<const wchar_t*>(L"", [&] { return Str(IDS_CMD_SETTINGS, Language()).c_str(); });
}

void* AudioVisualizerPlugin::GetCommandIcon(int command_index)
{
    return command_index == kCommandSettings ? GetPluginIcon() : nullptr;
}

void AudioVisualizerPlugin::OnPluginCommand(int command_index, void* hWnd, void* /*para*/)
{
    if (command_index == kCommandSettings)
        GuardedVoid([&] { OpenSettings(static_cast<HWND>(hWnd)); });
}

int AudioVisualizerPlugin::IsCommandChecked(int /*command_index*/)
{
    return 0;
}

// 呼叫順序（實測）：OnExtenedInfo(EI_CONFIG_DIR) → OnInitialize → 其餘 OnExtenedInfo → 開始繪製
void AudioVisualizerPlugin::OnInitialize(ITrafficMonitor* pApp)
{
    GuardedVoid([&]
    {
        m_app = pApp;
        m_hostApi = pApp != nullptr ? pApp->GetAPIVersion() : -1;

        std::wstring host_dir = m_hostConfigDir;
        if (host_dir.empty() && pApp != nullptr && pApp->GetPluginConfigDir() != nullptr)
            host_dir = pApp->GetPluginConfigDir();
        m_config.Initialize(ResolveConfigDirectory(host_dir) + kConfigFileName);
        UpdateLanguage();

        m_hosts.SetHost(pApp, m_hostApi);
        EnsureGdiplus();
        StartBackgroundThreads();

        DebugLog(L"OnInitialize: TrafficMonitor {} ITrafficMonitor API {} -> {}; config '{}'",
                 (pApp != nullptr && pApp->GetVersion() != nullptr) ? pApp->GetVersion() : L"?", m_hostApi.load(),
                 m_hostApi >= 1 ? L"API 8 features enabled" : L"1.86 compatibility", m_config.Path());
    });
}

// ---------------------------------------------------------------------------
// 內部
// ---------------------------------------------------------------------------
int AudioVisualizerPlugin::QueryDpi(ITrafficMonitor::DPIType type) const
{
    ITrafficMonitor* app = m_app.load();
    int dpi = app != nullptr ? app->GetDPI(type) : 96;
    return dpi > 0 ? dpi : 96;
}

void AudioVisualizerPlugin::UpdateLanguage()
{
    ITrafficMonitor* app = m_app.load();
    m_language = ResolveUiLanguage(m_config.Get()->language, app != nullptr ? app->GetLanguageId() : 0);
}

bool AudioVisualizerPlugin::EnsureGdiplus()
{
    if (!m_gdiplusReady)
    {
        Gdiplus::GdiplusStartupInput input;
        m_gdiplusReady = Gdiplus::GdiplusStartup(&m_gdiplusToken, &input, nullptr) == Gdiplus::Ok;
        // 不呼叫 GdiplusShutdown：沒有安全的時機（解構時持有 loader lock），行程結束時由系統回收
    }
    return m_gdiplusReady;
}

void AudioVisualizerPlugin::StartBackgroundThreads()
{
    if (m_threadsStarted)
        return;
    m_threadsStarted = true;
    GuardedVoid([&] { m_repaint.Start(); });
    GuardedVoid([&] { m_audio.Start(); });
    GuardedVoid([&] { m_media.Start(); });
}

std::wstring AudioVisualizerPlugin::AppDisplayName(const MediaSnapshot& snapshot, const Config& cfg,
                                                   UiLanguage lang) const
{
    return ResolveAppName(snapshot.aumid, snapshot.packagedAppName, cfg.appNames, lang == UiLanguage::ZhTW);
}

const MediaView& AudioVisualizerPlugin::CurrentMediaView(const std::shared_ptr<const Config>& cfg)
{
    const auto snapshot = m_media.Snapshot();
    const auto lang = Language();
    MediaViewCache& c = m_mediaView;
    if (!c.valid || c.version != snapshot->version || c.config != cfg || c.language != lang)
    {
        c.view = MakeMediaView(*snapshot, *cfg, AppDisplayName(*snapshot, *cfg, lang),
                               Str(StatusTextId(snapshot->status), lang));
        c.valid = true;
        c.version = snapshot->version;
        c.config = cfg;
        c.language = lang;
    }
    return c.view;
}

const SpectrumView& AudioVisualizerPlugin::FrameSpectrum(const ItemDrawInfo& info)
{
    FrameSpectrumCache& cache = m_frameSpectrum[Index(info.target)];
    if (cache.frame != info.frame)
    {
        cache.frame = info.frame;
        m_frameCounts[Index(info.target)].fetch_add(1, std::memory_order_relaxed);
        cache.view = m_spectrum.Sample(info.frameTimeMs);
    }
    return cache.view;
}

void AudioVisualizerPlugin::UpdateStats()
{
    constexpr double kWindowMs = 5000.0;
    const double now = NowMs();
    StatsSample current;
    current.timeMs = now;
    for (int i = 0; i < kDrawTargetCount; ++i)
        current.frames[i] = m_frameCounts[i].load(std::memory_order_relaxed);
    current.invalidates = m_repaint.InvalidateCount();

    if (m_statsSample.timeMs <= 0.0)
    {
        m_statsSample = current;
        return;
    }
    const double elapsed = now - m_statsSample.timeMs;
    if (elapsed < kWindowMs)
        return;

    const double seconds = elapsed / 1000.0;
    StatsRates rates;
    rates.taskbarFps = (current.frames[Index(DrawTarget::Taskbar)] - m_statsSample.frames[Index(DrawTarget::Taskbar)]) / seconds;
    rates.mainFps =
        (current.frames[Index(DrawTarget::MainWindow)] - m_statsSample.frames[Index(DrawTarget::MainWindow)]) / seconds;
    rates.invalidatesPerSec = static_cast<double>(current.invalidates - m_statsSample.invalidates) / seconds;
    m_statsSample = current;
    {
        std::lock_guard lock(m_statsMutex);
        m_statsRates = rates;
    }

    const std::wstring audio = m_audio.Describe();
    DebugLog(L"stats: taskbar {:.1f} fps, main {:.1f} fps, invalidate {:.1f}/s; spectrum {}; RMS {:.1f} dBFS; audio {}",
             rates.taskbarFps, rates.mainFps, rates.invalidatesPerSec,
             m_spectrum.Idle() ? L"idle" : (m_spectrum.Active() ? L"animating" : L"still"), m_spectrum.RmsDb(),
             audio.empty() ? L"none" : audio);
}

std::wstring AudioVisualizerPlugin::DiagnosticsText(UiLanguage lang) const
{
    StatsRates rates;
    {
        std::lock_guard lock(m_statsMutex);
        rates = m_statsRates;
    }
    std::wstring audio = m_audio.Describe();
    if (audio.empty())
        audio = Str(IDS_AUDIO_NO_DEVICE, lang);
    const std::wstring& state = Str(m_spectrum.Idle()     ? IDS_SPECTRUM_IDLE
                                    : m_spectrum.Active() ? IDS_SPECTRUM_ANIMATING
                                                          : IDS_SPECTRUM_STILL,
                                    lang);
    const double rms = m_spectrum.RmsDb();
    std::wstring text = std::vformat(Str(IDS_DIAGNOSTICS, lang),
                                     std::make_wformat_args(audio, state, rms, rates.taskbarFps, rates.mainFps,
                                                            rates.invalidatesPerSec));

    const auto snapshot = m_media.Snapshot();
    text += L"\n";
    if (snapshot->hasSession)
    {
        std::wstring app = AppDisplayName(*snapshot, *m_config.Get(), lang);
        const std::wstring& status = Str(StatusTextId(snapshot->status), lang);
        std::wstring title = snapshot->title;
        std::wstring aumid = snapshot->aumid;
        text += std::vformat(Str(IDS_DIAG_MEDIA, lang), std::make_wformat_args(app, status, title, aumid));
    }
    else
    {
        text += Str(IDS_DIAG_NO_MEDIA, lang);
    }

    std::wstring taskbar = SliceStatusText(DrawTarget::Taskbar, lang);
    std::wstring main = SliceStatusText(DrawTarget::MainWindow, lang);
    text += L"\n";
    text += std::vformat(Str(IDS_DIAG_SLICES, lang), std::make_wformat_args(taskbar, main));
    return text;
}

void AudioVisualizerPlugin::InvalidateHostWindows(int fps)
{
    if (m_stopping)
        return;
    struct Target
    {
        HostWindow window;
        DrawTarget target;
    };
    for (const Target t : { Target{ HostWindow::Main, DrawTarget::MainWindow },
                            Target{ HostWindow::Taskbar, DrawTarget::Taskbar } })
    {
        // 工作列：宿主本身約每秒重繪 9.2 次，目標 FPS ≤ 10 時不補發（C.4）
        if (t.target == DrawTarget::Taskbar && fps <= 10)
            continue;
        const RECT rect = m_draw.RepaintRect(t.target);
        if (IsRectEmpty(&rect))
            continue;
        if (HWND hwnd = m_hosts.Get(t.window))
            InvalidateRect(hwnd, &rect, FALSE);
    }
}

void AudioVisualizerPlugin::OnUiTick()
{
    if (m_config.ReloadIfChanged())
    {
        UpdateLanguage();
        DebugLog(L"設定檔已重新載入：{}", m_config.Path());
    }
    m_hosts.RefreshFromHost();
}

void AudioVisualizerPlugin::DrawItem(VisualizerItem& item, HDC hdc, int x, int y, int w, int h, bool darkMode)
{
    if (hdc == nullptr)
        return;
    OnUiTick();

    const auto cfg = m_config.Get();
    const ItemDrawInfo info = m_draw.BeginItem(item.Kind(), hdc, x, y, w, h, darkMode, *cfg, m_app.load());
    if (info.target == DrawTarget::Taskbar)
        item.RecordTaskbarHeight(h, info.dpi);
    if (w <= 0 || h <= 0 || !EnsureGdiplus())
        return;

    const SpectrumView& spectrum = FrameSpectrum(info);
    if (ItemHidden(*cfg, spectrum.idle))
        return; // 閒置時「完全隱藏」：不繪製（主視窗仍佔用皮膚給的位置）

    // 切片：依兩片最近一次的位置判定是否配對（4.6.3）；皮膚預覽一律未配對（4.5）
    const std::optional<SliceCanvas> slice =
        ResolveSliceCanvas(item.Kind(), info.target, m_draw.LastRecord(info.target, ItemKind::MediaPanelTop),
                           m_draw.LastRecord(info.target, ItemKind::MediaPanelBottom), info.frame, cfg->sliceGap);

    PargbCanvas canvas(m_draw.Surface(info.target, item.Kind()), hdc, x, y, w, h);
    if (!canvas.Ok())
        return;

    const RenderInputs inputs{
        .cfg = *cfg,
        .spectrum = spectrum,
        .media = CurrentMediaView(cfg),
        .covers = m_covers,
        // 皮膚預覽畫靜態內容：不捲動、不更新主視窗的跑馬燈狀態
        .marquees = info.target != DrawTarget::SkinPreview ? &m_marquees : nullptr,
        .slice = slice ? &*slice : nullptr,
        // 皮膚預覽是靜態畫面，不保留頻譜圖的歷史
        .spectrogram = info.target != DrawTarget::SkinPreview
                           ? &m_spectrograms[Index(info.target)][Index(item.Kind())]
                           : nullptr,
    };
    const RenderResult result = RenderItem(canvas.Graphics(), item.Kind(), info, inputs);

    if (info.target == DrawTarget::Taskbar)
        item.RecordTaskbarDoubleLine(result.doubleLine);
    if (result.scrolling && info.target != DrawTarget::SkinPreview)
    {
        // 跑馬燈開始捲動：喚醒停止中的重繪執行緒（C.4）
        const double now = NowMs();
        const double previous = m_lastScrollMs.exchange(now);
        if (now - previous > kMarqueeLingerMs)
            m_repaint.RequestFrame();
    }
}

bool AudioVisualizerPlugin::MarqueeAnimating() const
{
    return NowMs() - m_lastScrollMs.load() < kMarqueeLingerMs;
}

SlicePairing AudioVisualizerPlugin::CurrentSlicePairing(DrawTarget target) const
{
    return EvaluateSlicePair(m_draw.LastRecord(target, ItemKind::MediaPanelTop),
                             m_draw.LastRecord(target, ItemKind::MediaPanelBottom), m_draw.CurrentFrame(target));
}

std::wstring AudioVisualizerPlugin::SliceStatusText(DrawTarget target, UiLanguage lang) const
{
    const SlicePairing p = CurrentSlicePairing(target);
    switch (p.status)
    {
    case SliceStatus::Paired: return std::vformat(Str(IDS_SLICE_PAIRED, lang), std::make_wformat_args(p.gap));
    case SliceStatus::OnlyTop: return Str(IDS_SLICE_ONLY_TOP, lang);
    case SliceStatus::OnlyBottom: return Str(IDS_SLICE_ONLY_BOTTOM, lang);
    case SliceStatus::Misaligned: return Str(IDS_SLICE_MISALIGNED, lang);
    case SliceStatus::NotBelow: return Str(IDS_SLICE_NOT_BELOW, lang);
    case SliceStatus::GapTooLarge:
        return std::vformat(Str(IDS_SLICE_GAP_TOO_LARGE, lang), std::make_wformat_args(p.gap));
    case SliceStatus::Preview:
    case SliceStatus::Unused:
    default: return Str(IDS_SLICE_UNUSED, lang);
    }
}

// 三個入口（插件管理、插件命令、雙擊）共用同一個對話框（5.1）
bool AudioVisualizerPlugin::OpenSettings(HWND parent)
{
    ITrafficMonitor* app = m_app.load();
    const OptionsDialogHost host{
        .currentConfig = [this] { return m_config.Get(); },
        .apply = [this](Config cfg) { return ApplySettings(std::move(cfg)); },
        .resolveLanguage = [app](const Config& cfg)
        { return ResolveUiLanguage(cfg.language, app != nullptr ? app->GetLanguageId() : 0); },
        .mediaFields = [this](const Config& cfg, UiLanguage lang) { return CurrentFieldValues(cfg, lang); },
        .mediaCover = [this] { return m_media.Snapshot()->cover; },
        .infoText = [this](UiLanguage lang) { return SettingsInfoText(lang); },
        .sliceStatus = [this](UiLanguage lang)
        {
            std::wstring taskbar = SliceStatusText(DrawTarget::Taskbar, lang);
            std::wstring main = SliceStatusText(DrawTarget::MainWindow, lang);
            return std::vformat(Str(IDS_DIAG_SLICES, lang), std::make_wformat_args(taskbar, main));
        },
        .configPath = m_config.Path(),
        .hostApi = m_hostApi.load(),
    };
    return RunOptionsDialog(parent, host);
}

// 「套用」「確定」：原子替換設定並寫檔（5.2）。從插件命令或雙擊開啟時宿主不會收到 OR_OPTION_CHANGED，
// 所以由插件自己重繪；工作列寬度由宿主每秒重讀，雙行獨佔也在下一次讀取時生效。
bool AudioVisualizerPlugin::ApplySettings(Config cfg)
{
    const bool saved = m_config.Apply(std::move(cfg));
    UpdateLanguage();
    m_repaint.RequestFrame();
    InvalidateAllHostWindows();
    DebugLog(L"設定已套用{}：{}", saved ? L"" : L"（寫入設定檔失敗）", m_config.Path());
    return saved;
}

void AudioVisualizerPlugin::InvalidateAllHostWindows()
{
    m_hosts.RefreshFromHost();
    for (HostWindow w : { HostWindow::Main, HostWindow::Taskbar })
        if (HWND hwnd = m_hosts.Get(w))
            InvalidateRect(hwnd, nullptr, FALSE);
}

std::wstring AudioVisualizerPlugin::SettingsInfoText(UiLanguage lang) const
{
    ITrafficMonitor* app = m_app.load();
    std::wstring version = AV_VERSION_WSTR;
    std::wstring host_version = (app != nullptr && app->GetVersion() != nullptr) ? app->GetVersion() : L"?";
    int host_api = m_hostApi.load();
    std::wstring host_desc = Str(host_api >= 1 ? IDS_HOST_API8 : IDS_HOST_LEGACY, lang);
    std::wstring path = m_config.Path();
    std::wstring diagnostics = DiagnosticsText(lang);
    return std::vformat(Str(IDS_INFO_FORMAT, lang),
                        std::make_wformat_args(version, host_version, host_api, host_desc, path, diagnostics));
}

std::optional<MediaFieldValues> AudioVisualizerPlugin::CurrentFieldValues(const Config& cfg, UiLanguage lang) const
{
    const auto snapshot = m_media.Snapshot();
    if (!snapshot->hasSession)
        return std::nullopt;
    return MakeMediaFieldValues(*snapshot, AppDisplayName(*snapshot, cfg, lang),
                                Str(StatusTextId(snapshot->status), lang));
}

} // namespace av
