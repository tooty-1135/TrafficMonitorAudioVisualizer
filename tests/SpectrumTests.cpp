#include "TestFramework.h"

#include "SpectrumAnalyzer.h"

#include <cmath>
#include <numbers>
#include <vector>

using namespace av;

namespace
{
constexpr double kRate = 48000.0;

std::vector<float> Sine(double freqHz, double amplitude, int count = kFftSize, double rate = kRate)
{
    std::vector<float> s(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i)
        s[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * freqHz * i / rate));
    return s;
}

AnalyzerParams Instant()
{
    AnalyzerParams p;
    p.attackMs = 0;
    p.decayMs = 0;
    p.peakEnabled = false;
    return p;
}

int BandOfBin(const std::vector<BandRange>& ranges, int bin)
{
    for (std::size_t i = 0; i < ranges.size(); ++i)
        if (ranges[i].firstBin <= bin && bin <= ranges[i].lastBin)
            return static_cast<int>(i);
    return -1;
}

bool Near(double a, double b, double tol)
{
    return std::fabs(a - b) <= tol;
}
} // namespace

TEST_CASE("Spectrum: logarithmic band ranges")
{
    const double bin_hz = kRate / kFftSize;
    for (int bands : { 4, 24, 64 })
    {
        const auto r = ComputeBandRanges(bands, kRate, kFftSize);
        CHECK(static_cast<int>(r.size()) == bands);
        int last_used = 0;
        for (const auto& b : r)
        {
            CHECK(b.centerBin * bin_hz >= 30.0 - 1e-9);
            CHECK(b.centerBin * bin_hz <= 16000.0 + 1e-9);
            if (b.firstBin <= b.lastBin)
            {
                CHECK(b.firstBin > last_used); // 頻段不重疊
                last_used = b.lastBin;
            }
        }
        CHECK(r.front().firstBin >= static_cast<int>(std::ceil(30.0 / bin_hz)) || r.front().firstBin > r.front().lastBin);
        CHECK(last_used <= static_cast<int>(16000.0 / bin_hz));
    }
    // 64 個頻段時最低頻的頻段比 bin 還窄：沒有 bin，以中心頻率插值
    const auto narrow = ComputeBandRanges(64, kRate, kFftSize);
    CHECK(narrow[0].firstBin > narrow[0].lastBin);
    // 範圍外的頻段數截斷到 4–64
    CHECK(ComputeBandRanges(1, kRate, kFftSize).size() == 4);
    CHECK(ComputeBandRanges(100, kRate, kFftSize).size() == 64);
    // 低取樣率：上限不超過 Nyquist
    const auto low = ComputeBandRanges(24, 22050.0, kFftSize);
    CHECK(low.back().lastBin <= kFftSize / 2);
}

TEST_CASE("Spectrum: full-scale sine peaks in its band; RMS is -3 dBFS")
{
    SpectrumAnalyzer a;
    a.Reset(kRate);
    const auto s = Sine(1000.0, 1.0);
    a.Push(s.data(), s.size());
    SpectrumFrame f;
    a.Analyze(Instant(), 0.0, f);

    const auto ranges = ComputeBandRanges(24, kRate, kFftSize);
    const int band = BandOfBin(ranges, static_cast<int>(1000.0 / (kRate / kFftSize)));
    CHECK(band >= 0);
    CHECK(f.bands == 24);
    CHECK(f.levels[band] > 0.95f);
    CHECK(f.levels[0] < 0.2f);
    CHECK(f.levels[23] < 0.2f);
    CHECK(Near(f.rmsDb, -3.01, 0.1));
}

TEST_CASE("Spectrum: silence is all zero")
{
    SpectrumAnalyzer a;
    a.Reset(kRate);
    a.Push(nullptr, kFftSize);
    SpectrumFrame f;
    a.Analyze(Instant(), 0.0, f);
    for (int b = 0; b < f.bands; ++b)
        CHECK(f.levels[b] == 0.0f);
    CHECK(f.rmsDb <= -190.0);
}

TEST_CASE("Spectrum: noise floor maps linearly and gain multiplies")
{
    const auto ranges = ComputeBandRanges(24, kRate, kFftSize);
    // 讓頻率落在 bin 中心，避免扇形損失
    const int bin = 85;
    const double freq = bin * kRate / kFftSize;
    const int band = BandOfBin(ranges, bin);
    const auto s = Sine(freq, std::pow(10.0, -35.0 / 20.0)); // −35 dB

    for (double gain : { 1.0, 2.0 })
    {
        SpectrumAnalyzer a;
        a.Reset(kRate);
        a.Push(s.data(), s.size());
        AnalyzerParams p = Instant();
        p.gain = gain;
        SpectrumFrame f;
        a.Analyze(p, 0.0, f);
        // [−70, 0] dB → [0, 1]：−35 dB ≈ 0.5；增益 2 → 1.0
        CHECK(Near(f.levels[band], 0.5 * gain, 0.03));
    }
}

TEST_CASE("Spectrum: smoothing depends on elapsed time, not call rate")
{
    const auto s = Sine(1000.0, 1.0);
    AnalyzerParams p;
    p.attackMs = 30;
    p.peakEnabled = false;

    SpectrumAnalyzer once;
    once.Reset(kRate);
    once.Push(s.data(), s.size());
    SpectrumFrame f1;
    once.Analyze(p, 0.0, f1);
    for (int b = 0; b < 24; ++b)
        CHECK(f1.levels[b] == 0.0f); // 第一次分析沒有經過時間
    once.Analyze(p, 30.0, f1);

    SpectrumAnalyzer steps;
    steps.Reset(kRate);
    steps.Push(s.data(), s.size());
    SpectrumFrame f3;
    for (double t : { 0.0, 10.0, 20.0, 30.0 })
        steps.Analyze(p, t, f3);

    SpectrumAnalyzer target;
    target.Reset(kRate);
    target.Push(s.data(), s.size());
    SpectrumFrame ft;
    target.Analyze(Instant(), 0.0, ft);

    for (int b = 0; b < 24; ++b)
    {
        CHECK(Near(f1.levels[b], f3.levels[b], 1e-4));
        // 經過一個時間常數：走完 1 − 1/e ≈ 63.2%
        CHECK(Near(f1.levels[b], ft.levels[b] * (1.0 - std::exp(-1.0)), 1e-3));
    }
}

TEST_CASE("Spectrum: decays to exactly zero after the sound stops")
{
    SpectrumAnalyzer a;
    a.Reset(kRate);
    AnalyzerParams p; // 預設：attack 30 ms、decay 300 ms、峰值點開啟
    const auto s = Sine(1000.0, 1.0, 480);
    SpectrumFrame f;
    double t = 0.0;
    for (int i = 0; i < 30; ++i, t += 10.0)
    {
        a.Push(s.data(), s.size());
        a.Analyze(p, t, f);
    }
    float max_level = 0.0f;
    for (int b = 0; b < f.bands; ++b)
        max_level = (std::max)(max_level, f.levels[b]);
    CHECK(max_level > 0.5f);

    for (int i = 0; i < 400; ++i, t += 10.0)
    {
        a.Push(nullptr, 480);
        a.Analyze(p, t, f);
    }
    for (int b = 0; b < f.bands; ++b)
    {
        CHECK(f.levels[b] == 0.0f);
        CHECK(f.peaks[b] == 0.0f);
    }
}

TEST_CASE("Spectrum: peak holds, then falls at a fixed speed")
{
    SpectrumAnalyzer a;
    a.Reset(kRate);
    AnalyzerParams p = Instant();
    p.peakEnabled = true;
    p.peakHoldMs = 500;
    p.peakFallSpeed = 1.5;

    const auto s = Sine(1000.0, 1.0);
    a.Push(s.data(), s.size());
    SpectrumFrame f;
    a.Analyze(p, 0.0, f);
    const int band = BandOfBin(ComputeBandRanges(24, kRate, kFftSize), static_cast<int>(1000.0 / (kRate / kFftSize)));
    const float top = f.peaks[band];
    CHECK(top > 0.9f);
    CHECK(top == f.levels[band]);

    a.Push(nullptr, kFftSize);
    a.Analyze(p, 10.0, f);
    CHECK(f.levels[band] == 0.0f);
    CHECK(f.peaks[band] == top);
    a.Analyze(p, 400.0, f);
    CHECK(f.peaks[band] == top);
    a.Analyze(p, 700.0, f); // 保持到 500 ms，之後 200 ms 下落 0.3
    CHECK(Near(f.peaks[band], top - 0.3, 1e-4));
    a.Analyze(p, 2000.0, f);
    CHECK(f.peaks[band] == 0.0f);

    p.peakEnabled = false;
    a.Push(s.data(), s.size());
    a.Analyze(p, 2010.0, f);
    CHECK(f.peaks[band] == 0.0f);
}

TEST_CASE("Spectrum: band count change resets state")
{
    SpectrumAnalyzer a;
    a.Reset(kRate);
    const auto s = Sine(1000.0, 1.0);
    a.Push(s.data(), s.size());
    SpectrumFrame f;
    AnalyzerParams p = Instant();
    a.Analyze(p, 0.0, f);
    CHECK(f.bands == 24);
    p.bands = 8;
    a.Analyze(p, 10.0, f);
    CHECK(f.bands == 8);
    p.bands = 200;
    a.Analyze(p, 20.0, f);
    CHECK(f.bands == kMaxBands);
}

TEST_CASE("SpectrumBuffer: interpolates between the last two results")
{
    SpectrumBuffer buf;
    CHECK(buf.Sample(0.0).bands == 0);
    CHECK(!buf.Active());

    SpectrumFrame a;
    a.bands = 4;
    a.timeMs = 100.0;
    buf.Publish(a);
    CHECK(buf.Sample(100.0).levels[0] == 0.0f);

    SpectrumFrame b = a;
    b.timeMs = 110.0;
    b.levels.fill(1.0f);
    b.peaks.fill(0.5f);
    b.active = true;
    b.idle = false;
    buf.Publish(b);
    CHECK(buf.Active());
    CHECK(!buf.Idle());
    CHECK(Near(buf.Sample(110.0).levels[0], 0.0, 1e-6));
    CHECK(Near(buf.Sample(115.0).levels[1], 0.5, 1e-6));
    CHECK(Near(buf.Sample(115.0).peaks[2], 0.25, 1e-6));
    CHECK(Near(buf.Sample(130.0).levels[3], 1.0, 1e-6));
    CHECK(Near(buf.Sample(50.0).levels[0], 0.0, 1e-6));

    // 頻段數改變：不插值
    SpectrumFrame c;
    c.bands = 8;
    c.timeMs = 120.0;
    c.levels.fill(0.25f);
    c.idle = true;
    buf.Publish(c);
    CHECK(buf.Sample(120.0).bands == 8);
    CHECK(buf.Sample(120.0).levels[0] == 0.25f);
    CHECK(buf.Sample(120.0).idle);
    CHECK(buf.Idle());
}

TEST_CASE("IdleTracker: enters after the delay, leaves immediately")
{
    IdleTracker t;
    CHECK(!t.Update(0.0, true, 2000.0));
    CHECK(!t.Update(1999.0, true, 2000.0));
    CHECK(t.Update(2000.0, true, 2000.0));
    CHECK(t.Idle());
    CHECK(!t.Update(2001.0, false, 2000.0));
    CHECK(!t.Update(2002.0, true, 2000.0)); // 重新計時
    CHECK(t.Update(4002.0, true, 2000.0));
    CHECK(t.Update(4003.0, true, 0.0));
}
