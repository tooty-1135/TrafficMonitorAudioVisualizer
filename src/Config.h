// 設定值、設定檔載入／儲存／驗證（規格 5.3、第 10 節）
#pragma once

#include "Common.h"
#include "ItemKind.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace av
{
enum class LanguageSetting { Auto, ZhTW, English };
enum class StatusIconColorSource { Text, Spectrum };
enum class LayoutMode { Auto, Single, Double };
enum class PanelElement { Cover, StatusIcon, Text, Spectrum };
// 雙行版面（4.4）：可放置的元素與位置
enum class DoubleElement { Cover, StatusIcon, Line1, Line2, Spectrum };
enum class DoublePlacement { Row1, Row2, Left, Right, Hidden }; // Left / Right：靠該側、跨兩行
enum class SliceGapMode { Keep, Skip };
enum class BandValueMode { Max, Rms };
enum class SpectrumColorMode { Solid, Gradient, FollowText };
enum class PeakColorMode { TopColor, Custom };
enum class IdleCondition { Silence, NoMedia, Both };
enum class IdleBehavior { Baseline, Collapse, Hide };
// 頻譜的顯示種類與各種類的選項
enum class SpectrumStyle { Bars, Line, Spectrogram, Waveform };
enum class FreqScale { Log, Mel, Linear };
enum class ChannelLayout { Mix, TopBottom, LeftRight }; // 上下：左聲道在上、右聲道在下，都由中線向外
enum class BarMirror { None, Vertical, Horizontal };   // 上下：由中線上下對稱；左右：低頻在中間
enum class LineFill { None, Solid, Gradient };
enum class SpectrogramColors { Heat, Gray, Spectrum }; // Spectrum：沿用頻譜的色彩模式
enum class SpectrogramBackground { Transparent, Opaque };

inline constexpr int kPanelElementCount = 4;
inline constexpr int kDoubleElementCount = 5;

// 數值設定的合法範圍（第 10 節）：設定檔讀取與設定視窗共用
struct IntRange
{
    int lo;
    int hi;
};
struct DoubleRange
{
    double lo;
    double hi;
};
namespace limits
{
inline constexpr IntRange kTextMaxWidth{ 40, 600 };
inline constexpr IntRange kMarqueeSpeed{ 5, 200 };
inline constexpr DoubleRange kMarqueePause{ 0.0, 10.0 };
inline constexpr IntRange kMarqueeGap{ 0, 200 };
inline constexpr IntRange kCoverRadius{ 0, 20 };
inline constexpr IntRange kPadding{ 0, 20 };
inline constexpr IntRange kSpacing{ 0, 20 };
inline constexpr IntRange kBands{ 4, 64 };
inline constexpr IntRange kBarWidth{ 1, 20 };
inline constexpr IntRange kBarGap{ 0, 10 };
inline constexpr IntRange kBarRadius{ 0, 10 };
inline constexpr IntRange kSpectrumMaxWidth{ 20, 600 };
inline constexpr IntRange kElementWidth{ 0, 600 }; // 個別元素的寬度覆寫；0 = 沿用全域設定
inline constexpr DoubleRange kGain{ 0.1, 10.0 };
inline constexpr DoubleRange kNoiseFloorDb{ -100.0, -30.0 };
inline constexpr IntRange kAttackMs{ 0, 500 };
inline constexpr IntRange kDecayMs{ 20, 3000 };
inline constexpr IntRange kPeakHoldMs{ 0, 3000 };
inline constexpr DoubleRange kPeakFallSpeed{ 0.1, 10.0 };
inline constexpr DoubleRange kSilenceThresholdDb{ -90.0, -20.0 };
inline constexpr IntRange kIdleDelaySec{ 0, 30 };
inline constexpr IntRange kMinFreqHz{ 10, 2000 };
inline constexpr IntRange kMaxFreqHz{ 1000, 24000 };
inline constexpr DoubleRange kMaxDb{ -20.0, 20.0 };
inline constexpr IntRange kPeakAverage{ 1, 30 };
inline constexpr IntRange kLedHeight{ 1, 20 };
inline constexpr IntRange kLedGap{ 0, 10 };
inline constexpr IntRange kMinBarHeight{ 0, 10 };
inline constexpr DoubleRange kLineWidth{ 0.5, 10.0 };
inline constexpr IntRange kFillAlpha{ 0, 100 };
inline constexpr DoubleRange kSpectrogramSeconds{ 1.0, 60.0 };
inline constexpr DoubleRange kSpectrogramGamma{ 0.2, 5.0 };
inline constexpr IntRange kWaveMs{ 5, 500 };
} // namespace limits

// 文字與頻譜可以覆寫寬度（96 DPI px）：0 = 沿用「文字最大寬度」「頻譜總寬度上限」。其他元素忽略。
struct PanelElementSlot
{
    PanelElement element{};
    bool enabled{ true };
    int width{};
    bool operator==(const PanelElementSlot&) const = default;
};

// 雙行版面的一個元素：位置 + 寬度覆寫。同一位置內依清單順序由左到右排列（4.4）。
struct DoubleElementSlot
{
    DoubleElement element{};
    DoublePlacement placement{ DoublePlacement::Hidden };
    int width{};
    bool operator==(const DoubleElementSlot&) const = default;
};

// 文字、頻譜才有寬度覆寫
inline bool HasWidthOverride(PanelElement e) { return e == PanelElement::Text || e == PanelElement::Spectrum; }
inline bool HasWidthOverride(DoubleElement e)
{
    return e == DoubleElement::Line1 || e == DoubleElement::Line2 || e == DoubleElement::Spectrum;
}

// 每個 Item 的版面設定（規格 4.2）
struct ItemLayoutConfig
{
    bool doubleLineExclusive{ false }; // 只有 API 8 宿主會讀取；切片固定不獨佔
    LayoutMode mode{ LayoutMode::Auto }; // 只對 MediaInfo、MediaPanel 有意義
    int padding{ 2 };                    // 左右內距（96 DPI px）
    int spacing{ 4 };                    // 元素間距（96 DPI px）
    bool operator==(const ItemLayoutConfig&) const = default;
};

// 預設值即第 10 節的預設值
struct Config
{
    // ---- 一般 ----
    bool doubleClickOpensSettings{ true };
    int fps{ 30 }; // 15 / 30 / 60
    LanguageSetting language{ LanguageSetting::Auto };
    bool customTextColorEnabled{ false };
    COLORREF customTextColor{ RGB(255, 255, 255) };

    // ---- 媒體資訊 ----
    bool textEnabled{ true };
    std::wstring templateSingle{ L"{title}[ - {artist}]" };
    std::wstring templateLine1{ L"{title}" };
    std::wstring templateLine2{ L"{artist}[ - {album}]" };
    std::wstring noMediaText;
    int textMaxWidth{ 160 };
    int marqueeSpeed{ 20 };        // px/秒（96 DPI）
    double marqueePauseSec{ 1.5 }; // 起點停頓
    int marqueeGap{ 24 };          // 循環間距 px
    bool marqueeFadeEdges{ true }; // 兩端淡出遮罩
    bool coverEnabled{ true };
    int coverRadius{ 3 };
    bool statusIconEnabled{ true };
    StatusIconColorSource statusIconColor{ StatusIconColorSource::Text };

    // ---- 版面 ----
    std::array<ItemLayoutConfig, kItemCount> items{};
    std::array<PanelElementSlot, kPanelElementCount> panelElements{ {
        { PanelElement::Cover, true },
        { PanelElement::StatusIcon, true },
        { PanelElement::Text, true },
        { PanelElement::Spectrum, true },
    } };
    // 預設：封面在左側跨兩行；第一行「狀態圖示 + 第一行模板」；第二行「頻譜」
    std::array<DoubleElementSlot, kDoubleElementCount> doubleElements{ {
        { DoubleElement::Cover, DoublePlacement::Left },
        { DoubleElement::StatusIcon, DoublePlacement::Row1 },
        { DoubleElement::Line1, DoublePlacement::Row1 },
        { DoubleElement::Spectrum, DoublePlacement::Row2 },
        { DoubleElement::Line2, DoublePlacement::Hidden },
    } };
    SliceGapMode sliceGap{ SliceGapMode::Keep };

    // ---- 頻譜 ----
    bool spectrumEnabled{ true };
    int bands{ 24 };
    int barWidth{ 3 };
    int barGap{ 1 };
    int barRadius{ 1 };
    int spectrumMaxWidth{ 120 };
    double gain{ 1.0 };
    double noiseFloorDb{ -70.0 };
    int attackMs{ 30 };
    int decayMs{ 300 };
    BandValueMode bandValue{ BandValueMode::Max };
    bool peakEnabled{ true };
    int peakHoldMs{ 500 };
    double peakFallSpeed{ 1.5 }; // 每秒下落幾倍頻譜高度
    SpectrumColorMode colorMode{ SpectrumColorMode::Gradient };
    COLORREF solidColor{ RGB(0x3F, 0xA9, 0xF5) };
    COLORREF gradientBottom{ RGB(0x3F, 0xA9, 0xF5) };
    COLORREF gradientTop{ RGB(0xB4, 0x4C, 0xFF) };
    PeakColorMode peakColorMode{ PeakColorMode::TopColor };
    COLORREF peakColor{ RGB(255, 255, 255) };
    SpectrumStyle style{ SpectrumStyle::Bars };
    int minFreqHz{ 30 };
    int maxFreqHz{ 16000 };
    FreqScale freqScale{ FreqScale::Log };
    double maxDb{ 0.0 }; // 動態範圍上限：[底噪, 上限] dB 映射到 0–1
    ChannelLayout channels{ ChannelLayout::Mix };
    // 長條
    BarMirror barMirror{ BarMirror::None };
    int peakAverage{ 1 }; // 峰值點取最近 N 次分析的平均（1 = 不平均）
    bool ledEnabled{ false };
    int ledHeight{ 2 };
    int ledGap{ 1 };
    int minBarHeight{ 0 };
    // 線條（點數 = 長條數；峰值線沿用峰值點的設定）
    bool lineMirror{ false };
    LineFill lineFill{ LineFill::Gradient };
    int lineFillAlpha{ 40 }; // %
    double lineWidth{ 1.5 };
    bool lineSmooth{ true };
    // 頻譜圖（頻率解析度 = 長條數）
    double spectrogramSeconds{ 5.0 };
    SpectrogramColors spectrogramColors{ SpectrogramColors::Heat };
    double spectrogramGamma{ 1.0 };
    SpectrogramBackground spectrogramBackground{ SpectrogramBackground::Transparent };
    // 示波器
    double waveLineWidth{ 1.0 };
    int waveMs{ 50 };
    bool waveFill{ false };
    int waveFillAlpha{ 40 }; // %

    // ---- 閒置 ----
    IdleCondition idleCondition{ IdleCondition::Silence };
    double silenceThresholdDb{ -60.0 };
    int idleDelaySec{ 2 };
    IdleBehavior idleBehavior{ IdleBehavior::Baseline };

    // ---- [AppNames]：AUMID 子字串 → 顯示名稱（只由使用者手動編輯）----
    std::vector<std::pair<std::wstring, std::wstring>> appNames;

    const ItemLayoutConfig& Layout(ItemKind k) const { return items[Index(k)]; }

    bool operator==(const Config&) const = default;
};

inline constexpr wchar_t kConfigFileName[] = L"AudioVisualizer.ini";

// "#RRGGBB" ↔ COLORREF
std::optional<COLORREF> ParseHexColor(std::wstring_view s);
std::wstring FormatHexColor(COLORREF c);

// 讀取設定檔。檔案不存在時回傳預設值；個別欄位非法時改回該欄位的預設值。
// 檔案不是 UTF-16 LE（例如被存成 UTF-8）時，先轉換成 UTF-16 LE + BOM 再讀取。
Config LoadConfig(const std::wstring& path);

// 寫入設定檔。檔案不存在時先建立 UTF-16 LE + BOM 的新檔（並附上 [AppNames] 範例）；
// 檔案已存在時不改動 [AppNames]。
bool SaveConfig(const std::wstring& path, const Config& cfg);

// 依規格 5.3 決定設定檔所在目錄（結尾含 '\'）：
// 宿主設定目錄 → DLL 所在目錄 → %LOCALAPPDATA%\TrafficMonitorAudioVisualizer\，取第一個可寫入的。
std::wstring ResolveConfigDirectory(const std::wstring& hostConfigDir);

// 檔案最後修改時間（FILETIME 的 64 位元值）；檔案不存在時為 nullopt
std::optional<std::uint64_t> GetFileWriteTime(const std::wstring& path);

// ---------------------------------------------------------------------------
// 執行期的設定：以 shared_ptr<const Config> 原子替換，任何執行緒都可以取用快照
// ---------------------------------------------------------------------------
class ConfigStore
{
public:
    // UI 執行緒（OnInitialize）：載入設定，檔案不存在時以預設值建立
    void Initialize(const std::wstring& path);

    // 任何執行緒：目前設定的快照（未初始化時為預設值）
    std::shared_ptr<const Config> Get() const;

    // UI 執行緒：替換目前設定並寫入設定檔（設定視窗的「確定」「套用」）
    bool Apply(Config cfg);

    // 宿主監控執行緒（DataRequired）：只比對修改時間並設定旗標，不讀檔、不阻塞
    void CheckExternalChange() noexcept;

    // UI 執行緒：若偵測到外部修改就重新載入；設定內容有變化時回傳 true
    bool ReloadIfChanged();

    // 初始化後不再改變
    std::wstring Path() const;

private:
    mutable std::mutex m_mutex;
    std::shared_ptr<const Config> m_config{ std::make_shared<const Config>() };
    std::wstring m_path;
    std::atomic<bool> m_ready{ false };
    std::atomic<std::uint64_t> m_knownWriteTime{ 0 };
    std::atomic<bool> m_reloadPending{ false };
};

} // namespace av
