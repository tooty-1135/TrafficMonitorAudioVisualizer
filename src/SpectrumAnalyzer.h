// FFT 與頻段映射、時間平滑、峰值點、給繪圖端的雙緩衝（規格 B.3）
#pragma once

#include "Common.h"
#include "Config.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <vector>

struct kiss_fftr_state;

namespace av
{
inline constexpr int kFftSize = 4096; // 48 kHz 下頻率解析度約 11.7 Hz
inline constexpr int kMinBands = 4;
inline constexpr int kMaxBands = 64;
inline constexpr double kSpectrumMinHz = 30.0;
inline constexpr double kSpectrumMaxHz = 16000.0;
inline constexpr int kMaxChannels = 2;  // 左右聲道分開時
inline constexpr int kWavePoints = 256; // 示波器每個聲道的點數上限
inline constexpr int kMaxPeakAverage = 30;

// 一個頻段涵蓋的 FFT bin：firstBin > lastBin 表示頻段內沒有任何 bin，改以 centerBin（可為小數）在相鄰 bin 間插值
struct BandRange
{
    int firstBin{};
    int lastBin{};
    double centerBin{};
};

// 在 minHz–maxHz（上限不超過 Nyquist，下限不超過上限的一半）之間依頻率刻度切出 bands 個頻段（bands 截斷到 4–64）
std::vector<BandRange> ComputeBandRanges(int bands, double sampleRate, int fftSize, double minHz = kSpectrumMinHz,
                                         double maxHz = kSpectrumMaxHz, FreqScale scale = FreqScale::Log);

struct AnalyzerParams
{
    int bands{ 24 };
    double gain{ 1.0 };
    double noiseFloorDb{ -70.0 };
    int attackMs{ 30 };
    int decayMs{ 300 };
    BandValueMode bandValue{ BandValueMode::Max };
    bool peakEnabled{ true };
    int peakHoldMs{ 500 };
    double peakFallSpeed{ 1.5 }; // 每秒下落幾倍頻譜高度
    int peakAverage{ 1 };        // 輸出的峰值點 = 最近 N 次分析的峰值平均（不低於長條）
    double minHz{ kSpectrumMinHz };
    double maxHz{ kSpectrumMaxHz };
    FreqScale scale{ FreqScale::Log };
    double maxDb{ 0.0 };
};
AnalyzerParams MakeAnalyzerParams(const Config& cfg);

// 示波器：最近一段時間的時域樣本（已乘增益、截斷到 [-1, 1]），每點是一小段樣本的平均
struct WaveformData
{
    int points{};   // 0 = 沒有資料
    int channels{}; // 1（單聲道）或 2（左、右）
    std::array<std::array<float, kWavePoints>, kMaxChannels> samples{};
};

// 一次分析的結果（音訊執行緒產生）
struct SpectrumFrame
{
    int bands{};
    int channels{ 1 };                     // 2：levels / peaks 是左聲道，right* 是右聲道
    std::array<float, kMaxBands> levels{}; // 0–1，已平滑
    std::array<float, kMaxBands> peaks{};  // 0–1；峰值點關閉時全為 0
    std::array<float, kMaxBands> rightLevels{};
    std::array<float, kMaxBands> rightPeaks{};
    WaveformData wave;                     // 只有顯示種類是示波器時才有資料
    double rmsDb{ -200.0 };                // 分析窗內的整體 RMS（dBFS）
    double timeMs{};                       // NowMs() 時間
    bool idle{};                           // C.5 閒置判定的結果
    bool active{};                         // 頻譜非靜止（有長條或峰值點），需要高幀率重繪
};

class SpectrumAnalyzer
{
public:
    SpectrumAnalyzer();
    ~SpectrumAnalyzer();
    SpectrumAnalyzer(const SpectrumAnalyzer&) = delete;
    SpectrumAnalyzer& operator=(const SpectrumAnalyzer&) = delete;

    // 清空環形緩衝與平滑狀態（取樣率改變、重新連線時）
    void Reset(double sampleRate);
    double SampleRate() const { return m_sampleRate; }

    // 寫入單聲道樣本；mono 為 nullptr 時寫入 count 個 0（靜音）
    void Push(const float* mono, std::size_t count);

    // 以最新 kFftSize 點分析，依經過時間更新平滑值與峰值點，結果寫入 out（不含 idle / active）
    void Analyze(const AnalyzerParams& params, double nowMs, SpectrumFrame& out);

private:
    void EnsureBands(const AnalyzerParams& params, int bands);

    kiss_fftr_state* m_fft{};
    double m_sampleRate{ 48000.0 };
    std::vector<float> m_ring;    // kFftSize
    std::size_t m_writePos{};
    std::vector<float> m_window;  // Hann
    std::vector<float> m_time;    // 加窗後的時域資料
    std::vector<float> m_freq;    // kiss_fft_cpx[kFftSize / 2 + 1]（r, i 交錯）
    std::vector<float> m_mag;     // 正規化振幅：滿刻度正弦波 ≈ 1.0
    std::vector<BandRange> m_ranges;
    int m_rangeBands{};
    double m_rangeMinHz{};
    double m_rangeMaxHz{};
    FreqScale m_rangeScale{};
    std::array<float, kMaxBands> m_levels{};
    std::array<float, kMaxBands> m_peaks{};
    std::array<double, kMaxBands> m_peakHoldUntil{};
    // 峰值平均：最近 kMaxPeakAverage 次分析的峰值（環形）
    std::array<std::array<float, kMaxPeakAverage>, kMaxBands> m_peakHistory{};
    int m_peakHistoryPos{};
    int m_peakHistoryCount{};
    double m_lastMs{};
    bool m_hasLast{};
};

// 繪圖端在某個時間點看到的頻譜
struct SpectrumView
{
    int bands{};
    int channels{ 1 }; // 2：levels / peaks 是左聲道，right* 是右聲道
    std::array<float, kMaxBands> levels{};
    std::array<float, kMaxBands> peaks{};
    std::array<float, kMaxBands> rightLevels{};
    std::array<float, kMaxBands> rightPeaks{};
    WaveformData wave;
    bool idle{};

    const std::array<float, kMaxBands>& Levels(int channel) const { return channel == 0 ? levels : rightLevels; }
    const std::array<float, kMaxBands>& Peaks(int channel) const { return channel == 0 ? peaks : rightPeaks; }
};

// 音訊執行緒 → 繪圖端：保留最近兩次分析結果，繪圖端依幀時間在兩者之間線性插值（C.1「頻譜插值」）。
// 持鎖時間只有複製兩個小陣列。
class SpectrumBuffer
{
public:
    // 音訊執行緒
    void Publish(const SpectrumFrame& frame);

    // 任何執行緒：在 nowMs 時要顯示的頻譜。最新結果延遲一個分析間隔顯示，換來平順的動畫。
    SpectrumView Sample(double nowMs) const;

    // 任何執行緒（重繪排程、寬度計算）
    bool Active() const { return m_active.load(std::memory_order_relaxed); }
    bool Idle() const { return m_idle.load(std::memory_order_relaxed); }
    double RmsDb() const { return m_rmsDb.load(std::memory_order_relaxed); }

private:
    mutable std::mutex m_mutex;
    SpectrumFrame m_prev;
    SpectrumFrame m_curr;
    bool m_hasPrev{};
    bool m_hasCurr{};
    std::atomic<bool> m_active{ false };
    std::atomic<bool> m_idle{ false };
    std::atomic<double> m_rmsDb{ -200.0 };
};

// C.5 閒置判定：條件持續超過延遲時間才進入閒置，條件不成立時立即退出
class IdleTracker
{
public:
    bool Update(double nowMs, bool conditionMet, double delayMs);
    bool Idle() const { return m_idle; }

private:
    double m_since{ -1.0 };
    bool m_idle{};
};

} // namespace av
