// ITMPlugin 單例、宿主版本偵測（規格 2.1、2.2、2.4）
#pragma once

#include "Common.h"
#include "Config.h"
#include "DrawContext.h"
#include "HostWindows.h"
#include "Items.h"
#include "ItemKind.h"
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

    // UI 執行緒：VisualizerItem::DrawItem 轉呼叫
    void DrawItem(VisualizerItem& item, HDC hdc, int x, int y, int w, int h, bool darkMode);
    // UI 執行緒：三個入口共用（插件管理、插件命令、雙擊）。回傳是否變更了設定。
    bool OpenSettings(HWND parent);

private:
    AudioVisualizerPlugin();

    void OnUiTick();
    void UpdateLanguage();
    bool EnsureGdiplus();

    std::array<VisualizerItem, kItemCount> m_items;

    std::atomic<ITrafficMonitor*> m_app{ nullptr };
    std::atomic<int> m_hostApi{ -1 };
    std::wstring m_hostConfigDir; // EI_CONFIG_DIR（早於 OnInitialize 送達）

    ConfigStore m_config;
    DrawContextManager m_draw;
    HostWindows m_hosts;
    std::atomic<UiLanguage> m_language{ UiLanguage::English };

    std::wstring m_tooltip; // 只在 UI 執行緒（GetTooltipInfo）中更新
    HICON m_icon{};
    bool m_gdiplusReady{};
    ULONG_PTR m_gdiplusToken{};
    bool m_settingsOpen{};
    std::atomic<bool> m_stopping{ false };
};

} // namespace av
