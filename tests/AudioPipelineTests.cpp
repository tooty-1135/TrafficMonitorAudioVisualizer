#include "TestFramework.h"

#include "AudioPipeline.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <vector>

using namespace av;

namespace
{
constexpr GUID kSubtypePcm{ 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
constexpr GUID kSubtypeFloat{ 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

WAVEFORMATEXTENSIBLE Extensible(const GUID& sub, WORD bits, WORD channels, DWORD rate)
{
    WAVEFORMATEXTENSIBLE w{};
    w.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    w.Format.nChannels = channels;
    w.Format.nSamplesPerSec = rate;
    w.Format.wBitsPerSample = bits;
    w.Format.nBlockAlign = static_cast<WORD>(bits / 8 * channels);
    w.Format.nAvgBytesPerSec = rate * w.Format.nBlockAlign;
    w.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    w.Samples.wValidBitsPerSample = bits;
    w.SubFormat = sub;
    return w;
}

std::vector<float> Sine(double freq, double amp, int count)
{
    std::vector<float> s(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i)
        s[i] = static_cast<float>(amp * std::sin(2.0 * std::numbers::pi * freq * i / 48000.0));
    return s;
}

bool Near(double a, double b, double tol)
{
    return std::fabs(a - b) <= tol;
}
} // namespace

TEST_CASE("AudioPipeline: mix format description")
{
    auto f = Extensible(kSubtypeFloat, 32, 2, 48000);
    auto d = DescribeWaveFormat(&f.Format);
    CHECK(d.has_value() && d->format == SampleFormat::Float32 && d->channels == 2 && d->sampleRate == 48000 &&
          d->blockAlign == 8);

    auto p24 = Extensible(kSubtypePcm, 24, 6, 44100);
    d = DescribeWaveFormat(&p24.Format);
    CHECK(d.has_value() && d->format == SampleFormat::Int24 && d->channels == 6);

    WAVEFORMATEX pcm16{ WAVE_FORMAT_PCM, 2, 44100, 44100 * 4, 4, 16, 0 };
    d = DescribeWaveFormat(&pcm16);
    CHECK(d.has_value() && d->format == SampleFormat::Int16);

    WAVEFORMATEX pcm8{ WAVE_FORMAT_PCM, 1, 8000, 8000, 1, 8, 0 };
    CHECK(!DescribeWaveFormat(&pcm8).has_value());
    WAVEFORMATEX bad_align{ WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 0, 4, 32, 0 };
    CHECK(!DescribeWaveFormat(&bad_align).has_value());
    CHECK(!DescribeWaveFormat(nullptr).has_value());
}

TEST_CASE("AudioPipeline: downmix converts every sample format")
{
    std::vector<float> out;

    const std::int16_t i16[] = { 16384, 16384, 32767, -32768 };
    DownmixToMono(reinterpret_cast<const BYTE*>(i16), 2, AudioFormatDesc{ SampleFormat::Int16, 2, 4, 48000 }, out);
    CHECK(out.size() == 2 && Near(out[0], 0.5, 1e-6) && Near(out[1], 0.0, 1e-4));

    // 24-bit：0x400000 = 0.5、0xC00000 = −0.5
    const BYTE i24[] = { 0x00, 0x00, 0x40, 0x00, 0x00, 0xC0 };
    DownmixToMono(i24, 2, AudioFormatDesc{ SampleFormat::Int24, 1, 3, 48000 }, out);
    CHECK(Near(out[0], 0.5, 1e-6) && Near(out[1], -0.5, 1e-6));

    const std::int32_t i32[] = { 0x40000000, -0x40000000 };
    DownmixToMono(reinterpret_cast<const BYTE*>(i32), 1, AudioFormatDesc{ SampleFormat::Int32, 2, 8, 48000 }, out);
    CHECK(Near(out[0], 0.0, 1e-6));

    const float f32[] = { 0.25f, 0.75f, std::nanf(""), 1.0f };
    DownmixToMono(reinterpret_cast<const BYTE*>(f32), 2, AudioFormatDesc{ SampleFormat::Float32, 2, 8, 48000 }, out);
    CHECK(Near(out[0], 0.5, 1e-6) && Near(out[1], 0.5, 1e-6)); // NaN 視為 0

    DownmixToMono(nullptr, 3, AudioFormatDesc{}, out); // AUDCLNT_BUFFERFLAGS_SILENT
    CHECK(out.size() == 3 && out[0] == 0.0f && out[2] == 0.0f);
}

TEST_CASE("AudioPipeline: analyses about every 10 ms of new data")
{
    SpectrumBuffer buf;
    int notified = 0;
    AudioPipeline pipe(buf, [&] { ++notified; });
    pipe.SetSampleRate(48000.0);
    PipelineParams params;

    const auto s = Sine(1000.0, 1.0, 480);
    pipe.OnSamples(s.data(), 200, params, 0.0);
    CHECK(buf.Sample(0.0).bands == 0); // 還不到 10 ms
    pipe.OnSamples(s.data(), 280, params, 5.0);
    CHECK(buf.Sample(5.0).bands == 24);
}

TEST_CASE("AudioPipeline: activity, silence timeout and idle state")
{
    SpectrumBuffer buf;
    int notified = 0;
    AudioPipeline pipe(buf, [&] { ++notified; });
    pipe.SetSampleRate(48000.0);
    PipelineParams params; // 靜音門檻 −60 dBFS、延遲 2 秒、行為由設定決定

    const auto s = Sine(1000.0, 0.5, 480);
    double t = 0.0;
    for (int i = 0; i < 20; ++i, t += 10.0)
        pipe.OnSamples(s.data(), s.size(), params, t);
    CHECK(buf.Active());
    CHECK(!buf.Idle());
    CHECK(notified == 1); // 只在由靜止轉為活動時喚醒一次

    // 系統無聲：每 50 ms 逾時一次；長條衰減到 0 後停止動畫，之後才進入閒置（延遲 5 秒）
    params.idleDelayMs = 5000.0;
    bool stopped_before_idle = false;
    for (int i = 0; i < 140; ++i, t += 50.0)
    {
        pipe.OnSilence(50.0, params, t);
        if (!buf.Active() && !buf.Idle())
            stopped_before_idle = true;
    }
    CHECK(stopped_before_idle);
    CHECK(buf.Idle());
    CHECK(!buf.Active());
    CHECK(notified == 2); // 進入閒置

    // 恢復聲音：立即退出閒置並喚醒
    for (int i = 0; i < 3; ++i, t += 10.0)
        pipe.OnSamples(s.data(), s.size(), params, t);
    CHECK(!buf.Idle());
    CHECK(buf.Active());
    CHECK(notified == 3);

    // 「無播放中媒體」條件：有聲音但沒有媒體 → 2 秒後閒置
    params.idleCondition = IdleCondition::NoMedia;
    params.mediaPlaying = false;
    params.idleDelayMs = 2000.0;
    for (int i = 0; i < 250; ++i, t += 10.0)
        pipe.OnSamples(s.data(), s.size(), params, t);
    CHECK(buf.Idle());
    CHECK(!buf.Active());
    params.idleCondition = IdleCondition::Both; // 有聲音 → 不成立
    pipe.OnSamples(s.data(), s.size(), params, t);
    CHECK(!buf.Idle());
}

TEST_CASE("AudioPipeline: settings map to parameters")
{
    Config c;
    c.bands = 32;
    c.idleDelaySec = 5;
    c.silenceThresholdDb = -50.0;
    c.idleCondition = IdleCondition::Both;
    const auto p = MakePipelineParams(c, false);
    CHECK(p.analyzer.bands == 32);
    CHECK(p.idleDelayMs == 5000.0);
    CHECK(p.silenceThresholdDb == -50.0);
    CHECK(p.idleCondition == IdleCondition::Both);
    CHECK(!p.mediaPlaying);
}

TEST_CASE("AudioPipeline: stereo extraction takes the first two channels")
{
    // 16-bit、4 聲道：L = 0.5、R = −0.25，其餘聲道不影響
    std::vector<std::int16_t> pcm;
    for (int f = 0; f < 3; ++f)
        pcm.insert(pcm.end(), { 16384, -8192, 32000, 32000 });
    AudioFormatDesc fmt{ SampleFormat::Int16, 4, 8, 48000 };
    std::vector<float> left, right;
    ExtractStereo(reinterpret_cast<const BYTE*>(pcm.data()), 3, fmt, left, right);
    CHECK(left.size() == 3 && right.size() == 3);
    CHECK(Near(left[2], 0.5, 1e-6));
    CHECK(Near(right[2], -0.25, 1e-6));
    // 單聲道：左右相同；靜音：全為 0
    AudioFormatDesc mono{ SampleFormat::Int16, 1, 2, 48000 };
    ExtractStereo(reinterpret_cast<const BYTE*>(pcm.data()), 2, mono, left, right);
    CHECK(left[1] == right[1]);
    ExtractStereo(nullptr, 2, fmt, left, right);
    CHECK(left[0] == 0.0f && right[1] == 0.0f);
}

TEST_CASE("AudioPipeline: split channels are analysed separately")
{
    SpectrumBuffer buf;
    AudioPipeline pipe(buf, [] {});
    pipe.SetSampleRate(48000.0);
    PipelineParams params;
    params.channels = ChannelLayout::TopBottom;
    const auto s = Sine(1000.0, 0.5, 480);
    const std::vector<float> silence(480, 0.0f);
    std::vector<float> mono(480);
    for (std::size_t i = 0; i < mono.size(); ++i)
        mono[i] = s[i] / 2.0f;
    double t = 0.0;
    for (int i = 0; i < 20; ++i, t += 10.0)
        pipe.OnSamples(mono.data(), s.data(), silence.data(), 480, params, t);
    const SpectrumView v = buf.Sample(t);
    CHECK(v.channels == 2);
    float left = 0.0f, right = 0.0f;
    for (int b = 0; b < v.bands; ++b)
    {
        left = (std::max)(left, v.levels[b]);
        right = (std::max)(right, v.rightLevels[b]);
    }
    CHECK(left > 0.5f);
    CHECK(right == 0.0f);
    CHECK(buf.Active());

    // 混合：只有一個聲道
    params.channels = ChannelLayout::Mix;
    pipe.OnSamples(mono.data(), s.data(), silence.data(), 480, params, t);
    CHECK(buf.Sample(t).channels == 1);
}

TEST_CASE("AudioPipeline: waveform is aligned to a rising zero crossing and scaled by gain")
{
    SpectrumBuffer buf;
    AudioPipeline pipe(buf, [] {});
    pipe.SetSampleRate(48000.0);
    PipelineParams params;
    params.style = SpectrumStyle::Waveform;
    params.waveMs = 10; // 480 個樣本 → 256 點
    // 1 kHz（週期 48 個樣本），每次送入的長度不是週期的整數倍
    std::vector<float> s(100000);
    for (std::size_t i = 0; i < s.size(); ++i)
        s[i] = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * 1000.0 * i / 48000.0 + 1.0));
    double t = 0.0;
    std::size_t pos = 0;
    for (int i = 0; i < 30; ++i, t += 10.0)
    {
        pipe.OnSamples(s.data() + pos, 490, params, t);
        pos += 490;
    }
    SpectrumView v = buf.Sample(t);
    CHECK(v.wave.points == kWavePoints);
    CHECK(v.wave.channels == 1);
    CHECK(std::fabs(v.wave.samples[0][0]) < 0.1f);          // 從零點開始
    CHECK(v.wave.samples[0][5] > v.wave.samples[0][0]);      // 上升
    float peak = 0.0f;
    for (int p = 0; p < v.wave.points; ++p)
        peak = (std::max)(peak, std::fabs(v.wave.samples[0][p]));
    CHECK(Near(peak, 0.5, 0.02));
    CHECK(buf.Active());

    // 增益 3：截斷到 1
    params.analyzer.gain = 3.0;
    pipe.OnSamples(s.data() + pos, 490, params, t);
    v = buf.Sample(t);
    peak = 0.0f;
    for (int p = 0; p < v.wave.points; ++p)
        peak = (std::max)(peak, std::fabs(v.wave.samples[0][p]));
    CHECK(peak == 1.0f);

    // 左右分開：兩個聲道
    params.channels = ChannelLayout::LeftRight;
    pipe.OnSamples(s.data(), s.data(), nullptr, 490, params, t + 10.0);
    CHECK(buf.Sample(t + 10.0).wave.channels == 2);
}

TEST_CASE("AudioPipeline: spectrogram keeps animating until the history scrolls out")
{
    SpectrumBuffer buf;
    AudioPipeline pipe(buf, [] {});
    pipe.SetSampleRate(48000.0);
    PipelineParams params;
    params.style = SpectrumStyle::Spectrogram;
    params.spectrogramMs = 3000.0;
    params.idleDelayMs = 30000.0;
    const auto s = Sine(1000.0, 0.5, 480);
    double t = 0.0;
    for (int i = 0; i < 10; ++i, t += 10.0)
        pipe.OnSamples(s.data(), s.size(), params, t);
    // 靜音：長條與峰值點歸零後（頻譜本身已靜止），歷史還在畫面上，仍需要重繪
    auto still = [&]
    {
        const SpectrumView v = buf.Sample(t + 1000.0);
        for (int b = 0; b < v.bands; ++b)
            if (v.levels[b] > 0.0f || v.peaks[b] > 0.0f)
                return false;
        return true;
    };
    int guard = 0;
    while (!still() && ++guard < 200)
    {
        pipe.OnSilence(50.0, params, t);
        t += 50.0;
    }
    CHECK(guard < 200);
    pipe.OnSilence(50.0, params, t);
    CHECK(buf.Active());
    // 時間範圍（3 秒）過後停止
    for (int i = 0; i < 62; ++i, t += 50.0)
        pipe.OnSilence(50.0, params, t);
    CHECK(!buf.Active());
}
