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

void ExtractStereo(const BYTE* data, std::size_t frames, const AudioFormatDesc& fmt, std::vector<float>& left,
                   std::vector<float>& right)
{
    left.resize(frames);
    right.resize(frames);
    if (data == nullptr || fmt.channels <= 0)
    {
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
        return;
    }
    const int bytes = fmt.format == SampleFormat::Int16 ? 2 : fmt.format == SampleFormat::Int24 ? 3 : 4;
    const std::size_t right_offset = fmt.channels > 1 ? static_cast<std::size_t>(bytes) : 0;
    for (std::size_t f = 0; f < frames; ++f)
    {
        const BYTE* frame = data + f * static_cast<std::size_t>(fmt.blockAlign);
        left[f] = ReadSample(frame, fmt.format);
        right[f] = ReadSample(frame + right_offset, fmt.format);
    }
}

// ---------------------------------------------------------------------------
// SampleRing / 示波器
// ---------------------------------------------------------------------------
void SampleRing::Reset(std::size_t capacity)
{
    m_buf.assign(capacity, 0.0f);
    m_pos = 0;
    m_size = 0;
}

void SampleRing::Push(const float* samples, std::size_t count)
{
    if (m_buf.empty())
        return;
    if (count > m_buf.size())
    {
        if (samples != nullptr)
            samples += count - m_buf.size();
        count = m_buf.size();
    }
    m_size = (std::min)(m_size + count, m_buf.size());
    while (count > 0)
    {
        const std::size_t chunk = (std::min)(count, m_buf.size() - m_pos);
        if (samples != nullptr)
        {
            std::memcpy(&m_buf[m_pos], samples, chunk * sizeof(float));
            samples += chunk;
        }
        else
        {
            std::fill_n(m_buf.begin() + static_cast<std::ptrdiff_t>(m_pos), chunk, 0.0f);
        }
        m_pos = (m_pos + chunk) % m_buf.size();
        count -= chunk;
    }
}

void SampleRing::Latest(std::size_t count, std::vector<float>& out) const
{
    out.assign(count, 0.0f);
    const std::size_t n = (std::min)(count, m_buf.size());
    for (std::size_t i = 0; i < n; ++i)
        out[count - 1 - i] = m_buf[(m_pos + m_buf.size() - 1 - i) % m_buf.size()];
}

void BuildWaveform(const SampleRing& trigger, const SampleRing* const* channels, int channelCount,
                   std::size_t windowSamples, double gain, WaveformData& out)
{
    out.points = 0;
    out.channels = std::clamp(channelCount, 1, kMaxChannels);
    const std::size_t capacity = trigger.Capacity();
    if (capacity < 4 || windowSamples < 2)
        return;
    windowSamples = (std::min)(windowSamples, capacity / 2);
    // 往前最多一個視窗長度內找觸發點；樣本不足時不往前找
    const std::size_t available = (std::min)(trigger.Size(), capacity);
    const std::size_t search = available > windowSamples ? (std::min)(windowSamples, available - windowSamples) : 0;
    const std::size_t total = windowSamples + search;

    thread_local std::vector<float> ref;
    thread_local std::vector<float> data;
    trigger.Latest(total, ref);
    // 視窗起點 start ∈ [0, search]，越大越新；找最新的上升零交越
    std::size_t start = search;
    for (std::size_t s = search; s >= 1; --s)
    {
        if (ref[s - 1] < 0.0f && ref[s] >= 0.0f)
        {
            start = s;
            break;
        }
    }

    const int points = static_cast<int>((std::min)(static_cast<std::size_t>(kWavePoints), windowSamples));
    for (int c = 0; c < out.channels; ++c)
    {
        const SampleRing* ring = channels != nullptr && channels[c] != nullptr ? channels[c] : &trigger;
        ring->Latest(total, data);
        for (int p = 0; p < points; ++p)
        {
            const std::size_t a = start + windowSamples * static_cast<std::size_t>(p) / points;
            const std::size_t b = (std::max)(a + 1, start + windowSamples * static_cast<std::size_t>(p + 1) / points);
            double sum = 0.0;
            for (std::size_t i = a; i < b; ++i)
                sum += data[i];
            out.samples[c][p] = static_cast<float>(std::clamp(sum / static_cast<double>(b - a) * gain, -1.0, 1.0));
        }
    }
    out.points = points;
}

PipelineParams MakePipelineParams(const Config& cfg, bool mediaPlaying)
{
    PipelineParams p;
    p.analyzer = MakeAnalyzerParams(cfg);
    p.idleCondition = cfg.idleCondition;
    p.silenceThresholdDb = cfg.silenceThresholdDb;
    p.idleDelayMs = cfg.idleDelaySec * 1000.0;
    p.mediaPlaying = mediaPlaying;
    p.style = cfg.style;
    p.channels = cfg.channels;
    p.spectrogramMs = cfg.spectrogramSeconds * 1000.0;
    p.waveMs = cfg.waveMs;
    return p;
}

// ---------------------------------------------------------------------------
// AudioPipeline
// ---------------------------------------------------------------------------
AudioPipeline::AudioPipeline(SpectrumBuffer& output, std::function<void()> notify)
    : m_output(output), m_notify(std::move(notify))
{
    m_analyzer.Reset(48000.0);
    m_left.Reset(48000.0);
    m_right.Reset(48000.0);
    for (SampleRing* r : { &m_waveMono, &m_waveLeft, &m_waveRight })
        r->Reset(48000);
}

void AudioPipeline::SetSampleRate(double sampleRate)
{
    if (sampleRate > 0.0 && sampleRate != m_analyzer.SampleRate())
    {
        m_analyzer.Reset(sampleRate);
        m_left.Reset(sampleRate);
        m_right.Reset(sampleRate);
        // 示波器最長 500 ms，再往前找觸發點最多 500 ms：保留 1 秒
        for (SampleRing* r : { &m_waveMono, &m_waveLeft, &m_waveRight })
            r->Reset(static_cast<std::size_t>(sampleRate));
        m_pending = 0;
    }
}

void AudioPipeline::Push(const float* mono, const float* left, const float* right, std::size_t count)
{
    m_analyzer.Push(mono, count);
    m_left.Push(left != nullptr ? left : mono, count);
    m_right.Push(right != nullptr ? right : mono, count);
    m_waveMono.Push(mono, count);
    m_waveLeft.Push(left != nullptr ? left : mono, count);
    m_waveRight.Push(right != nullptr ? right : mono, count);
}

void AudioPipeline::OnSamples(const float* mono, std::size_t count, const PipelineParams& params, double nowMs)
{
    OnSamples(mono, nullptr, nullptr, count, params, nowMs);
}

void AudioPipeline::OnSamples(const float* mono, const float* left, const float* right, std::size_t count,
                              const PipelineParams& params, double nowMs)
{
    if (count == 0)
        return;
    Push(mono, left, right, count);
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
    Push(nullptr, nullptr, nullptr, static_cast<std::size_t>(m_analyzer.SampleRate() * ms / 1000.0));
    m_pending = 0;
    AnalyzeAndPublish(params, nowMs);
}

void AudioPipeline::AnalyzeAndPublish(const PipelineParams& params, double nowMs)
{
    m_analyzer.Analyze(params.analyzer, nowMs, m_frame);
    m_frame.channels = 1;
    m_frame.wave.points = 0;
    if (params.style == SpectrumStyle::Waveform)
    {
        const SampleRing* stereo[]{ &m_waveLeft, &m_waveRight };
        const SampleRing* mono[]{ &m_waveMono };
        const auto window = static_cast<std::size_t>(m_analyzer.SampleRate() * params.waveMs / 1000.0);
        if (params.NeedsStereo())
            BuildWaveform(m_waveLeft, stereo, 2, window, params.analyzer.gain, m_frame.wave);
        else
            BuildWaveform(m_waveMono, mono, 1, window, params.analyzer.gain, m_frame.wave);
    }
    else if (params.NeedsStereo())
    {
        // 左右聲道各自分析；整體 RMS（靜音判定）仍取單聲道
        m_left.Analyze(params.analyzer, nowMs, m_scratch);
        m_frame.levels = m_scratch.levels;
        m_frame.peaks = m_scratch.peaks;
        m_right.Analyze(params.analyzer, nowMs, m_scratch);
        m_frame.rightLevels = m_scratch.levels;
        m_frame.rightPeaks = m_scratch.peaks;
        m_frame.channels = 2;
    }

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
    if (params.style == SpectrumStyle::Waveform)
    {
        for (int c = 0; c < m_frame.wave.channels && !moving; ++c)
            for (int p = 0; p < m_frame.wave.points && !moving; ++p)
                moving = std::fabs(m_frame.wave.samples[c][p]) > 1.0e-4f;
    }
    else
    {
        for (int b = 0; b < m_frame.bands && !moving; ++b)
            moving = m_frame.levels[b] > 0.0f || m_frame.peaks[b] > 0.0f ||
                     (m_frame.channels > 1 && (m_frame.rightLevels[b] > 0.0f || m_frame.rightPeaks[b] > 0.0f));
    }
    if (moving)
        m_lastMovingMs = nowMs;
    // 頻譜圖：聲音停止後，歷史還要繼續捲出畫面
    const bool scrolling = params.style == SpectrumStyle::Spectrogram && nowMs - m_lastMovingMs < params.spectrogramMs;
    m_frame.active = (moving || scrolling) && !m_frame.idle;

    m_output.Publish(m_frame);

    const bool wake = (m_frame.active && !m_lastActive) || m_frame.idle != m_lastIdle;
    m_lastActive = m_frame.active;
    m_lastIdle = m_frame.idle;
    if (wake && m_notify)
        m_notify();
}

} // namespace av
