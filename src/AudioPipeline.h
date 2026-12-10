// 擷取格式轉換、分析節奏、閒置判定（規格 B.1、B.3、C.5）。與 WASAPI 無關，可單元測試。
#pragma once

#include "Common.h"
#include "Config.h"
#include "SpectrumAnalyzer.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <mmreg.h>

namespace av
{
enum class SampleFormat
{
    Float32,
    Int16,
    Int24, // 3 bytes，little-endian
    Int32, // 也涵蓋 32-bit 容器中的 24-bit 有效位元（靠左對齊）
};

struct AudioFormatDesc
{
    SampleFormat format{ SampleFormat::Float32 };
    int channels{ 2 };
    int blockAlign{ 8 };
    std::uint32_t sampleRate{ 48000 };
};

// GetMixFormat() 的格式 → 支援的樣本格式；不支援時回傳 nullopt
std::optional<AudioFormatDesc> DescribeWaveFormat(const WAVEFORMATEX* wfx);

// 多聲道降混為單聲道（各聲道平均），轉成 [-1, 1] 的 float
void DownmixToMono(const BYTE* data, std::size_t frames, const AudioFormatDesc& fmt, std::vector<float>& out);

// 取出左右聲道（第 0、1 聲道；單聲道時兩者相同），data 為 nullptr 時輸出靜音
void ExtractStereo(const BYTE* data, std::size_t frames, const AudioFormatDesc& fmt, std::vector<float>& left,
                   std::vector<float>& right);

struct PipelineParams
{
    AnalyzerParams analyzer;
    IdleCondition idleCondition{ IdleCondition::Silence };
    double silenceThresholdDb{ -60.0 };
    double idleDelayMs{ 2000.0 };
    // 是否有播放中的媒體工作階段：由模組 A（第 11 節步驟 4）提供，之前一律視為「有」
    bool mediaPlaying{ true };
    // 顯示種類相關：左右聲道分開、頻譜圖的時間範圍（歷史還沒捲出畫面前都需要重繪）、示波器的時間長度
    SpectrumStyle style{ SpectrumStyle::Bars };
    ChannelLayout channels{ ChannelLayout::Mix };
    double spectrogramMs{ 5000.0 };
    int waveMs{ 50 };

    bool NeedsStereo() const { return channels != ChannelLayout::Mix; }
};
PipelineParams MakePipelineParams(const Config& cfg, bool mediaPlaying);

// 最近的時域樣本（環形緩衝）
class SampleRing
{
public:
    void Reset(std::size_t capacity);
    // samples 為 nullptr 時寫入 count 個 0
    void Push(const float* samples, std::size_t count);
    std::size_t Capacity() const { return m_buf.size(); }
    std::size_t Size() const { return m_size; }
    // 最新的 count 個樣本（由舊到新）；不足時前面補 0
    void Latest(std::size_t count, std::vector<float>& out) const;

private:
    std::vector<float> m_buf;
    std::size_t m_pos{};
    std::size_t m_size{};
};

// 示波器：取最近 windowSamples 個樣本，往前最多一個視窗長度內找上升零交越點對齊（畫面才不會左右晃動），
// 再平均成最多 kWavePoints 點、乘上增益並截斷到 [-1, 1]。trigger 為對齊用的聲道。
void BuildWaveform(const SampleRing& trigger, const SampleRing* const* channels, int channelCount,
                   std::size_t windowSamples, double gain, WaveformData& out);

// 只在音訊執行緒使用
class AudioPipeline
{
public:
    // notify：頻譜由靜止轉為活動、或閒置狀態改變時呼叫（用來喚醒重繪排程）
    AudioPipeline(SpectrumBuffer& output, std::function<void()> notify);

    // 新的擷取格式：取樣率改變時清空分析狀態
    void SetSampleRate(double sampleRate);

    // 收到擷取資料：每累積約 10 ms 新資料分析一次（與繪圖幀率解耦）。
    // left / right 為 nullptr 時以單聲道代替（左右聲道分開時才需要）。
    void OnSamples(const float* mono, std::size_t count, const PipelineParams& params, double nowMs);
    void OnSamples(const float* mono, const float* left, const float* right, std::size_t count,
                   const PipelineParams& params, double nowMs);

    // 等待逾時（系統無聲時 loopback 不送封包）或沒有輸出裝置：送入這段時間的靜音並分析一次
    void OnSilence(double durationMs, const PipelineParams& params, double nowMs);

private:
    void AnalyzeAndPublish(const PipelineParams& params, double nowMs);

    void Push(const float* mono, const float* left, const float* right, std::size_t count);

    SpectrumBuffer& m_output;
    std::function<void()> m_notify;
    SpectrumAnalyzer m_analyzer; // 單聲道：混合顯示與整體 RMS
    SpectrumAnalyzer m_left;
    SpectrumAnalyzer m_right;
    SampleRing m_waveMono;
    SampleRing m_waveLeft;
    SampleRing m_waveRight;
    IdleTracker m_idle;
    SpectrumFrame m_frame;
    SpectrumFrame m_scratch;
    std::size_t m_pending{};
    double m_lastMovingMs{ -1.0e12 };
    bool m_lastActive{};
    bool m_lastIdle{};
};

} // namespace av
