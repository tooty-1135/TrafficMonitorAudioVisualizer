// ITMPlugin 單例、宿主版本偵測（規格 2.1、2.2、2.4）
#pragma once

#include "AudioCapture.h"
#include "AudioPipeline.h"
#include "Common.h"
#include "Config.h"
#include "DrawContext.h"
#include "HostWindows.h"
#include "Items.h"
#include "ItemKind.h"
#include "MediaSession.h"
#include "OptionsDialog.h"
#include "Renderer.h"
#include "RepaintScheduler.h"
#include "SliceLayout.h"
#include "SpectrumAnalyzer.h"
#include "Strings.h"

#include <array>
#include <atomic>
#include <string>

#include "PluginInterface.h"

namespace av
{
class AudioVisualizerPlugin final : public ITMPlugin
{
public:
    static AudioVisualizerPlugin& Instance();

    // DLL_PROCESS_DETACH 時（持有 loader lock）執行：只設定停止旗標，
    // 不 join 執行緒、不等待 WinRT、不呼叫 GdiplusShutdown（2.1）
    ~AudioVisualizerPlugin();

    AudioVisualizerPlugin(const AudioVisualizerPlugin&) = delete;
    AudioVisualizerPlugin& operator=(const AudioVisualizerPlugin&) = delete;

    // ---- ITMPlugin（GetAPIVersion 不覆寫：回傳 8）----
    IPluginItem* GetItem(int index) override;
    void DataRequired() override;
    OptionReturn ShowOptionsDialog(void* hParent) override;
    const wchar_t* GetInfo(PluginInfoIndex index) override;
    const wchar_t* GetTooltipInfo() override;
    void OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data) override;
    void* GetPluginIcon() override;
    int GetCommandCount() override;
    const wchar_t* GetCommandName(int command_index) override;
    void* GetCommandIcon(int command_index) override;
    void OnPluginCommand(int command_index, void* hWnd, void* para) override;
    int IsCommandChecked(int command_index) override;
    void OnInitialize(ITrafficMonitor* pApp) override;

    // ---- 給項目使用 ----
    ConfigStore& Configs() { return m_config; }
    HostWindows& Hosts() { return m_hosts; }
    UiLanguage Language() const { return m_language.load(); }
    // ITrafficMonitor::GetAPIVersion()：0 = 1.86；≥ 1 = 插件 API 8 的宿主（2.4）。OnInitialize 之前為 -1。
    int HostApiVersion() const { return m_hostApi.load(); }
    // 每次需要時讀取，不快取（OnInitialize 時固定回傳 96，數秒後才是實際值）
    int QueryDpi(ITrafficMonitor::DPIType type) const;
    // 任何執行緒：目前是否處於閒置（C.5；寬度計算使用）
    bool SpectrumIdle() const { return m_spectrum.Idle(); }

    // UI 執行緒：VisualizerItem::DrawItem 轉呼叫
    void DrawItem(VisualizerItem& item, HDC hdc, int x, int y, int w, int h, bool darkMode);
    // UI 執行緒：三個入口共用（插件管理、插件命令、雙擊）。回傳是否變更了設定。
    bool OpenSettings(HWND parent);

private:
    AudioVisualizerPlugin();

    void OnUiTick();
    void UpdateLanguage();
    bool EnsureGdiplus();
    // UI 執行緒：同一個繪圖情境的同一幀共用一份頻譜（取樣時間 = 幀開始時間），切片上下才不會錯開
    const SpectrumView& FrameSpectrum(const ItemDrawInfo& info);
    // 重繪執行緒：對主視窗與工作列補發 InvalidateRect（C.4）
    void InvalidateHostWindows(int fps);
    void StartBackgroundThreads();
    // 宿主監控執行緒（DataRequired）：每 5 秒統計一次繪製與重繪頻率，寫入除錯輸出
    void UpdateStats();
    std::wstring DiagnosticsText(UiLanguage lang) const;
    // UI 執行緒：模板只在設定、介面語言或快照 version 變更時重新展開（A.4）
    const MediaView& CurrentMediaView(const std::shared_ptr<const Config>& cfg);
    std::wstring AppDisplayName(const MediaSnapshot& snapshot, const Config& cfg, UiLanguage lang) const;
    // 任何執行緒：最近是否有文字在跑馬燈（重繪排程的「需要動畫」條件，C.4）
    bool MarqueeAnimating() const;
    // UI 執行緒：切片在某個情境目前的配對狀態（4.6.3）
    SlicePairing CurrentSlicePairing(DrawTarget target) const;
    std::wstring SliceStatusText(DrawTarget target, UiLanguage lang) const;
    // 設定視窗：資訊文字、模板預覽的欄位值、套用設定
    std::wstring SettingsInfoText(UiLanguage lang) const;
    std::optional<MediaFieldValues> CurrentFieldValues(const Config& cfg, UiLanguage lang) const;
    bool ApplySettings(Config cfg);
    // UI 執行緒：讓兩個宿主視窗整個重畫（設定變更時，靜止中的內容也要立即更新）
    void InvalidateAllHostWindows();

    std::array<VisualizerItem, kItemCount> m_items;

    std::atomic<ITrafficMonitor*> m_app{ nullptr };
    std::atomic<int> m_hostApi{ -1 };
    std::wstring m_hostConfigDir; // EI_CONFIG_DIR（早於 OnInitialize 送達）

    ConfigStore m_config;
    DrawContextManager m_draw;
    HostWindows m_hosts;
    std::atomic<UiLanguage> m_language{ UiLanguage::English };

    // ---- 模組 B：音訊擷取 → 分析 → 雙緩衝 → 繪圖；重繪排程 ----
    SpectrumBuffer m_spectrum;
    RepaintScheduler m_repaint;
    AudioPipeline m_pipeline; // 只在音訊執行緒使用
    AudioCapture m_audio;
    struct FrameSpectrumCache
    {
        long long frame{ -1 };
        SpectrumView view;
    };
    std::array<FrameSpectrumCache, kDrawTargetCount> m_frameSpectrum{}; // UI 執行緒
    // 頻譜圖的歷史：每個繪圖情境的每個項目各一份（UI 執行緒）
    std::array<std::array<SpectrogramHistory, kItemCount>, kDrawTargetCount> m_spectrograms;

    // ---- 模組 A：媒體資訊（GSMTC 執行緒 → 快照 → 繪圖端）----
    MediaSession m_media;
    struct MediaViewCache
    {
        bool valid{};
        std::uint64_t version{};
        std::shared_ptr<const Config> config; // 持有參照：避免新設定配置在同一個位址而被誤認為沒有變更
        UiLanguage language{};
        MediaView view;
    };
    MediaViewCache m_mediaView; // UI 執行緒
    CoverCache m_covers;        // UI 執行緒

    // ---- 模組 C：跑馬燈與切片拼接 ----
    MarqueeStore m_marquees;                        // UI 執行緒
    std::atomic<double> m_lastScrollMs{ -1.0e12 }; // 最近一次畫出捲動中文字的時間（UI 執行緒寫入）

    // ---- 統計（驗證高幀率重繪與閒置停止）----
    std::array<std::atomic<long long>, kDrawTargetCount> m_frameCounts{}; // UI 執行緒寫入
    struct StatsSample
    {
        double timeMs{};
        std::array<long long, kDrawTargetCount> frames{};
        unsigned long long invalidates{};
    };
    struct StatsRates
    {
        double taskbarFps{};
        double mainFps{};
        double invalidatesPerSec{};
    };
    StatsSample m_statsSample{}; // 只在宿主監控執行緒使用
    mutable std::mutex m_statsMutex;
    StatsRates m_statsRates{};

    std::wstring m_tooltip; // 只在 UI 執行緒（GetTooltipInfo）中更新
    HICON m_icon{};
    bool m_gdiplusReady{};
    ULONG_PTR m_gdiplusToken{};
    bool m_threadsStarted{};
    std::atomic<bool> m_stopping{ false };
};

} // namespace av
