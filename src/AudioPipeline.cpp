#include "AudioPipeline.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace av
{
namespace
{
// KSDATAFORMAT_SUBTYPE_PCM / KSDATAFORMAT_SUBTYPE_IEEE_FLOAT（自行定義，避免 INITGUID 與 ksmedia.h 的相依）
constexpr GUID kSubtypePcm{ 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
constexpr GUID kSubtypeFloat{ 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

float ReadSample(const BYTE* p, SampleFormat format)
{
    switch (format)
    {
    case SampleFormat::Float32:
    {
        float v;
        std::memcpy(&v, p, sizeof(v));
        return std::isfinite(v) ? v : 0.0f;
    }
    case SampleFormat::Int16:
    {
        std::int16_t v;
        std::memcpy(&v, p, sizeof(v));
        return static_cast<float>(v / 32768.0);
    }
    case SampleFormat::Int24:
    {
        std::int32_t v = static_cast<std::int32_t>(static_cast<std::uint32_t>(p[0]) << 8 |
                                                   static_cast<std::uint32_t>(p[1]) << 16 |
                                                   static_cast<std::uint32_t>(p[2]) << 24);
        return static_cast<float>(v / 2147483648.0);
    }
    case SampleFormat::Int32:
    default:
    {
        std::int32_t v;
        std::memcpy(&v, p, sizeof(v));
        return static_cast<float>(v / 2147483648.0);
    }
    }
}
} // namespace

std::optional<AudioFormatDesc> DescribeWaveFormat(const WAVEFORMATEX* wfx)
{
    if (wfx == nullptr || wfx->nChannels == 0 || wfx->nSamplesPerSec == 0)
        return std::nullopt;

    bool is_float = false;
    bool is_pcm = false;
    switch (wfx->wFormatTag)
    {
    case WAVE_FORMAT_IEEE_FLOAT: is_float = true; break;
    case WAVE_FORMAT_PCM: is_pcm = true; break;
    case WAVE_FORMAT_EXTENSIBLE:
    {
        if (wfx->cbSize < sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))
            return std::nullopt;
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
        is_float = IsEqualGUID(ext->SubFormat, kSubtypeFloat) != FALSE;
        is_pcm = IsEqualGUID(ext->SubFormat, kSubtypePcm) != FALSE;
        break;
    }
    default: return std::nullopt;
    }

    AudioFormatDesc d;
    d.channels = wfx->nChannels;
    d.blockAlign = wfx->nBlockAlign;
    d.sampleRate = wfx->nSamplesPerSec;
    if (is_float && wfx->wBitsPerSample == 32)
        d.format = SampleFormat::Float32;
    else if (is_pcm && wfx->wBitsPerSample == 16)
        d.format = SampleFormat::Int16;
    else if (is_pcm && wfx->wBitsPerSample == 24)
        d.format = SampleFormat::Int24;
    else if (is_pcm && wfx->wBitsPerSample == 32)
        d.format = SampleFormat::Int32;
    else
        return std::nullopt;

    const int bytes = wfx->wBitsPerSample / 8;
    if (d.blockAlign < bytes * d.channels)
        return std::nullopt;
    return d;
}

void DownmixToMono(const BYTE* data, std::size_t frames, const AudioFormatDesc& fmt, std::vector<float>& out)
{
    out.resize(frames);
    if (data == nullptr || fmt.channels <= 0)
    {
        std::fill(out.begin(), out.end(), 0.0f);
        return;
    }
    const int bytes = fmt.format == SampleFormat::Int16 ? 2 : fmt.format == SampleFormat::Int24 ? 3 : 4;
    const float inv = 1.0f / static_cast<float>(fmt.channels);
    for (std::size_t f = 0; f < frames; ++f)
    {
        const BYTE* frame = data + f * static_cast<std::size_t>(fmt.blockAlign);
        float sum = 0.0f;
        for (int c = 0; c < fmt.channels; ++c)
            sum += ReadSample(frame + static_cast<std::size_t>(c) * bytes, fmt.format);
        out[f] = sum * inv;
    }
}

PipelineParams MakePipelineParams(const Config& cfg, bool mediaPlaying)
{
    PipelineParams p;
    p.analyzer = MakeAnalyzerParams(cfg);
    p.idleCondition = cfg.idleCondition;
    p.silenceThresholdDb = cfg.silenceThresholdDb;
    p.idleDelayMs = cfg.idleDelaySec * 1000.0;
    p.mediaPlaying = mediaPlaying;
    return p;
}

// ---------------------------------------------------------------------------
// AudioPipeline
// ---------------------------------------------------------------------------
AudioPipeline::AudioPipeline(SpectrumBuffer& output, std::function<void()> notify)
    : m_output(output), m_notify(std::move(notify))
{
    m_analyzer.Reset(48000.0);
}

void AudioPipeline::SetSampleRate(double sampleRate)
{
    if (sampleRate > 0.0 && sampleRate != m_analyzer.SampleRate())
    {
        m_analyzer.Reset(sampleRate);
        m_pending = 0;
    }
}

void AudioPipeline::OnSamples(const float* mono, std::size_t count, const PipelineParams& params, double nowMs)
{
    if (count == 0)
        return;
    m_analyzer.Push(mono, count);
    m_pending += count;
    const auto hop = static_cast<std::size_t>(m_analyzer.SampleRate() / 100.0); // 約 10 ms
    if (m_pending >= hop)
    {
        m_pending = 0;
        AnalyzeAndPublish(params, nowMs);
    }
}

void AudioPipeline::OnSilence(double durationMs, const PipelineParams& params, double nowMs)
{
    const double ms = std::clamp(durationMs, 0.0, 1000.0);
    m_analyzer.Push(nullptr, static_cast<std::size_t>(m_analyzer.SampleRate() * ms / 1000.0));
    m_pending = 0;
    AnalyzeAndPublish(params, nowMs);
}

void AudioPipeline::AnalyzeAndPublish(const PipelineParams& params, double nowMs)
{
    m_analyzer.Analyze(params.analyzer, nowMs, m_frame);

    const bool silent = m_frame.rmsDb < params.silenceThresholdDb;
    const bool no_media = !params.mediaPlaying;
    bool condition = silent;
    switch (params.idleCondition)
    {
    case IdleCondition::Silence: condition = silent; break;
    case IdleCondition::NoMedia: condition = no_media; break;
    case IdleCondition::Both: condition = silent && no_media; break;
    }
    m_frame.idle = m_idle.Update(nowMs, condition, params.idleDelayMs);

    bool moving = false;
    for (int b = 0; b < m_frame.bands && !moving; ++b)
        moving = m_frame.levels[b] > 0.0f || m_frame.peaks[b] > 0.0f;
    m_frame.active = moving && !m_frame.idle;

    m_output.Publish(m_frame);

    const bool wake = (m_frame.active && !m_lastActive) || m_frame.idle != m_lastIdle;
    m_lastActive = m_frame.active;
    m_lastIdle = m_frame.idle;
    if (wake && m_notify)
        m_notify();
}

} // namespace av
