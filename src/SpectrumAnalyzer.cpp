#include "SpectrumAnalyzer.h"

#include "kiss_fftr.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace av
{
namespace
{
// 低於這個值的長條與峰值點直接歸零：指數平滑永遠不會真正到 0，要靠它讓頻譜「靜止」
constexpr float kSnapToZero = 1.0e-3f;
constexpr double kMinMagnitude = 1.0e-10; // −200 dB

float Clamp01(double v)
{
    return static_cast<float>(std::clamp(v, 0.0, 1.0));
}

// 經過 dtMs 後，一階低通濾波要往目標移動的比例（與幀率、分析節奏無關）
double SmoothingCoef(double dtMs, int timeConstantMs)
{
    if (timeConstantMs <= 0)
        return 1.0;
    return 1.0 - std::exp(-dtMs / static_cast<double>(timeConstantMs));
}

double ToDb(double magnitude)
{
    return 20.0 * std::log10((std::max)(magnitude, kMinMagnitude));
}
} // namespace

namespace
{
// 頻率 ↔ 刻度上的位置（對數刻度另外處理）
double ToScale(double hz, FreqScale scale)
{
    switch (scale)
    {
    case FreqScale::Mel: return 2595.0 * std::log10(1.0 + hz / 700.0);
    case FreqScale::Linear: return hz;
    case FreqScale::Log:
    default: return std::log(hz);
    }
}

double FromScale(double v, FreqScale scale)
{
    switch (scale)
    {
    case FreqScale::Mel: return 700.0 * (std::pow(10.0, v / 2595.0) - 1.0);
    case FreqScale::Linear: return v;
    case FreqScale::Log:
    default: return std::exp(v);
    }
}
} // namespace

std::vector<BandRange> ComputeBandRanges(int bands, double sampleRate, int fftSize, double minHz, double maxHz,
                                         FreqScale scale)
{
    bands = std::clamp(bands, kMinBands, kMaxBands);
    std::vector<BandRange> ranges(static_cast<std::size_t>(bands));
    if (sampleRate <= 0.0 || fftSize < 2)
        return ranges;

    const double bin_hz = sampleRate / fftSize;
    const int last_bin = fftSize / 2;
    const double f_max = (std::min)((std::max)(maxHz, 1.0), sampleRate / 2.0);
    const double f_min = std::clamp(minHz, 1.0, f_max / 2.0);
    const double s_min = ToScale(f_min, scale);
    const double s_max = ToScale(f_max, scale);
    auto edge = [&](int i)
    {
        if (i == 0)
            return f_min;
        if (i == bands)
            return f_max;
        return FromScale(s_min + (s_max - s_min) * static_cast<double>(i) / bands, scale);
    };

    for (int i = 0; i < bands; ++i)
    {
        const double lo = edge(i);
        const double hi = edge(i + 1);
        BandRange& r = ranges[static_cast<std::size_t>(i)];
        // 頻段為 [lo, hi)；最後一個頻段包含上限
        r.firstBin = (std::max)(1, static_cast<int>(std::ceil(lo / bin_hz)));
        r.lastBin = (i == bands - 1) ? static_cast<int>(std::floor(hi / bin_hz))
                                     : static_cast<int>(std::ceil(hi / bin_hz)) - 1;
        r.lastBin = (std::min)(r.lastBin, last_bin);
        r.centerBin = std::clamp(std::sqrt(lo * hi) / bin_hz, 0.0, static_cast<double>(last_bin));
    }
    return ranges;
}

AnalyzerParams MakeAnalyzerParams(const Config& cfg)
{
    AnalyzerParams p;
    p.bands = std::clamp(cfg.bands, kMinBands, kMaxBands);
    p.gain = cfg.gain;
    p.noiseFloorDb = cfg.noiseFloorDb;
    p.attackMs = cfg.attackMs;
    p.decayMs = cfg.decayMs;
    p.bandValue = cfg.bandValue;
    p.peakEnabled = cfg.peakEnabled;
    p.peakHoldMs = cfg.peakHoldMs;
    p.peakFallSpeed = cfg.peakFallSpeed;
    p.peakAverage = std::clamp(cfg.peakAverage, 1, kMaxPeakAverage);
    p.minHz = cfg.minFreqHz;
    p.maxHz = cfg.maxFreqHz;
    p.scale = cfg.freqScale;
    p.maxDb = cfg.maxDb;
    return p;
}

// ---------------------------------------------------------------------------
// SpectrumAnalyzer
// ---------------------------------------------------------------------------
SpectrumAnalyzer::SpectrumAnalyzer()
    : m_fft(kiss_fftr_alloc(kFftSize, 0, nullptr, nullptr)),
      m_ring(kFftSize, 0.0f),
      m_window(kFftSize),
      m_time(kFftSize),
      m_freq(2 * (kFftSize / 2 + 1)),
      m_mag(kFftSize / 2 + 1)
{
    static_assert(sizeof(kiss_fft_cpx) == 2 * sizeof(float), "m_freq 以 float 陣列保存 kiss_fft_cpx");
    for (int i = 0; i < kFftSize; ++i)
        m_window[i] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / (kFftSize - 1)));
}

SpectrumAnalyzer::~SpectrumAnalyzer()
{
    kiss_fftr_free(m_fft);
}

void SpectrumAnalyzer::Reset(double sampleRate)
{
    m_sampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    std::fill(m_ring.begin(), m_ring.end(), 0.0f);
    m_writePos = 0;
    m_rangeBands = 0; // 依新的取樣率重算頻段
    m_levels.fill(0.0f);
    m_peaks.fill(0.0f);
    m_peakHoldUntil.fill(0.0);
    m_peakHistoryCount = 0;
    m_hasLast = false;
}

void SpectrumAnalyzer::Push(const float* mono, std::size_t count)
{
    // 超過一個分析窗的部分只保留最新的 kFftSize 點
    if (count > m_ring.size())
    {
        if (mono != nullptr)
            mono += count - m_ring.size();
        count = m_ring.size();
    }
    while (count > 0)
    {
        const std::size_t chunk = (std::min)(count, m_ring.size() - m_writePos);
        if (mono != nullptr)
        {
            std::memcpy(&m_ring[m_writePos], mono, chunk * sizeof(float));
            mono += chunk;
        }
        else
        {
            std::fill_n(m_ring.begin() + static_cast<std::ptrdiff_t>(m_writePos), chunk, 0.0f);
        }
        m_writePos = (m_writePos + chunk) % m_ring.size();
        count -= chunk;
    }
}

void SpectrumAnalyzer::EnsureBands(const AnalyzerParams& params, int bands)
{
    if (bands == m_rangeBands && params.minHz == m_rangeMinHz && params.maxHz == m_rangeMaxHz &&
        params.scale == m_rangeScale)
        return;
    m_ranges = ComputeBandRanges(bands, m_sampleRate, kFftSize, params.minHz, params.maxHz, params.scale);
    m_rangeBands = bands;
    m_rangeMinHz = params.minHz;
    m_rangeMaxHz = params.maxHz;
    m_rangeScale = params.scale;
    m_levels.fill(0.0f);
    m_peaks.fill(0.0f);
    m_peakHoldUntil.fill(0.0);
    m_peakHistoryCount = 0;
}

void SpectrumAnalyzer::Analyze(const AnalyzerParams& params, double nowMs, SpectrumFrame& out)
{
    const int bands = std::clamp(params.bands, kMinBands, kMaxBands);
    EnsureBands(params, bands);

    // 1. 由舊到新取出分析窗、計算 RMS、套用 Hann 窗
    double sum_sq = 0.0;
    for (std::size_t i = 0; i < m_ring.size(); ++i)
    {
        const float s = m_ring[(m_writePos + i) % m_ring.size()];
        sum_sq += static_cast<double>(s) * s;
        m_time[i] = s * m_window[i];
    }
    out.rmsDb = ToDb(std::sqrt(sum_sq / static_cast<double>(m_ring.size())));

    // 2. 實數 FFT；Hann 窗的相干增益 0.5 → 滿刻度正弦波的振幅為 N/4
    auto* freq = reinterpret_cast<kiss_fft_cpx*>(m_freq.data());
    kiss_fftr(m_fft, m_time.data(), freq);
    const double scale = 4.0 / kFftSize;
    for (std::size_t k = 0; k < m_mag.size(); ++k)
        m_mag[k] = static_cast<float>(std::hypot(freq[k].r, freq[k].i) * scale);

    // 3. 平滑係數依實際經過時間計算
    double dt = m_hasLast ? std::clamp(nowMs - m_lastMs, 0.0, 1000.0) : 0.0;
    const double attack = SmoothingCoef(dt, params.attackMs);
    const double decay = SmoothingCoef(dt, params.decayMs);
    const double max_db = params.maxDb;
    const double floor_db = (std::min)(params.noiseFloorDb, max_db - 1.0);
    const double range_db = max_db - floor_db;

    for (int b = 0; b < bands; ++b)
    {
        const BandRange& r = m_ranges[static_cast<std::size_t>(b)];
        double value = 0.0;
        if (r.firstBin <= r.lastBin)
        {
            if (params.bandValue == BandValueMode::Rms)
            {
                double acc = 0.0;
                for (int k = r.firstBin; k <= r.lastBin; ++k)
                    acc += static_cast<double>(m_mag[k]) * m_mag[k];
                value = std::sqrt(acc / (r.lastBin - r.firstBin + 1));
            }
            else
            {
                for (int k = r.firstBin; k <= r.lastBin; ++k)
                    value = (std::max)(value, static_cast<double>(m_mag[k]));
            }
        }
        else
        {
            // 頻段內沒有 bin（低頻、頻段很窄）：以中心頻率在相鄰 bin 間插值
            const int k0 = (std::min)(static_cast<int>(r.centerBin), static_cast<int>(m_mag.size()) - 2);
            const double t = r.centerBin - k0;
            value = m_mag[k0] * (1.0 - t) + m_mag[k0 + 1] * t;
        }

        // 4. [底噪, 上限] dB 線性映射到 0–1，乘上增益
        const float target = Clamp01((ToDb(value) - floor_db) / range_db * params.gain);

        // 5. 時間平滑
        float& level = m_levels[b];
        level += static_cast<float>((target - level) * (target > level ? attack : decay));
        if (level < kSnapToZero && target < kSnapToZero)
            level = 0.0f;

        // 6. 峰值點：保持後以固定速度下落
        float& peak = m_peaks[b];
        if (!params.peakEnabled)
        {
            peak = 0.0f;
        }
        else if (level >= peak)
        {
            peak = level;
            m_peakHoldUntil[b] = nowMs + params.peakHoldMs;
        }
        else if (nowMs > m_peakHoldUntil[b])
        {
            const double fall_ms = nowMs - (std::max)(m_lastMs, m_peakHoldUntil[b]);
            peak = (std::max)(level, static_cast<float>(peak - params.peakFallSpeed * fall_ms / 1000.0));
            if (peak < kSnapToZero)
                peak = 0.0f;
        }
    }

    m_lastMs = nowMs;
    m_hasLast = true;

    out.bands = bands;
    out.levels = m_levels;
    out.peaks = m_peaks;
    out.timeMs = nowMs;

    // 7. 峰值平均：最近 N 次的峰值平均，不低於目前的長條（峰值點才會在長條上方）
    m_peakHistoryPos = (m_peakHistoryPos + 1) % kMaxPeakAverage;
    m_peakHistoryCount = (std::min)(m_peakHistoryCount + 1, kMaxPeakAverage);
    for (int b = 0; b < bands; ++b)
        m_peakHistory[b][m_peakHistoryPos] = m_peaks[b];
    const int n = (std::min)(std::clamp(params.peakAverage, 1, kMaxPeakAverage), m_peakHistoryCount);
    if (n > 1 && params.peakEnabled)
    {
        for (int b = 0; b < bands; ++b)
        {
            float sum = 0.0f;
            for (int k = 0; k < n; ++k)
                sum += m_peakHistory[b][(m_peakHistoryPos + kMaxPeakAverage - k) % kMaxPeakAverage];
            float avg = sum / static_cast<float>(n);
            if (avg < kSnapToZero)
                avg = 0.0f;
            out.peaks[b] = (std::max)(avg, m_levels[b]);
        }
    }
}

// ---------------------------------------------------------------------------
// SpectrumBuffer
// ---------------------------------------------------------------------------
void SpectrumBuffer::Publish(const SpectrumFrame& frame)
{
    {
        std::lock_guard lock(m_mutex);
        m_prev = m_curr;
        m_hasPrev = m_hasCurr;
        m_curr = frame;
        m_hasCurr = true;
    }
    m_active.store(frame.active, std::memory_order_relaxed);
    m_idle.store(frame.idle, std::memory_order_relaxed);
    m_rmsDb.store(frame.rmsDb, std::memory_order_relaxed);
}

SpectrumView SpectrumBuffer::Sample(double nowMs) const
{
    SpectrumFrame prev;
    SpectrumFrame curr;
    bool has_prev = false;
    {
        std::lock_guard lock(m_mutex);
        if (!m_hasCurr)
            return {};
        curr = m_curr;
        prev = m_prev;
        has_prev = m_hasPrev;
    }

    SpectrumView view;
    view.bands = curr.bands;
    view.channels = curr.channels;
    view.idle = curr.idle;
    view.levels = curr.levels;
    view.peaks = curr.peaks;
    view.rightLevels = curr.rightLevels;
    view.rightPeaks = curr.rightPeaks;
    view.wave = curr.wave; // 示波器不插值：最新的樣本就是要顯示的內容

    const double interval = curr.timeMs - prev.timeMs;
    if (!has_prev || prev.bands != curr.bands || prev.channels != curr.channels || interval <= 0.0)
        return view;

    // prev 在 curr.timeMs 顯示，curr 在 curr.timeMs + 間隔時完整顯示
    const float t = static_cast<float>(std::clamp((nowMs - curr.timeMs) / interval, 0.0, 1.0));
    auto lerp = [&](std::array<float, kMaxBands>& out, const std::array<float, kMaxBands>& a,
                    const std::array<float, kMaxBands>& b)
    {
        for (int i = 0; i < curr.bands; ++i)
            out[i] = a[i] + (b[i] - a[i]) * t;
    };
    lerp(view.levels, prev.levels, curr.levels);
    lerp(view.peaks, prev.peaks, curr.peaks);
    if (curr.channels > 1)
    {
        lerp(view.rightLevels, prev.rightLevels, curr.rightLevels);
        lerp(view.rightPeaks, prev.rightPeaks, curr.rightPeaks);
    }
    return view;
}

// ---------------------------------------------------------------------------
// IdleTracker
// ---------------------------------------------------------------------------
bool IdleTracker::Update(double nowMs, bool conditionMet, double delayMs)
{
    if (!conditionMet)
    {
        m_since = -1.0;
        m_idle = false;
    }
    else
    {
        if (m_since < 0.0)
            m_since = nowMs;
        m_idle = nowMs - m_since >= delayMs;
    }
    return m_idle;
}

} // namespace av
