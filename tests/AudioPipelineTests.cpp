#include "TestFramework.h"

#include "AudioPipeline.h"

#include <cmath>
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
