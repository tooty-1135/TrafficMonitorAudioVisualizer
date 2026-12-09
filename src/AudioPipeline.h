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

struct PipelineParams
{
    AnalyzerParams analyzer;
    IdleCondition idleCondition{ IdleCondition::Silence };
    double silenceThresholdDb{ -60.0 };
    double idleDelayMs{ 2000.0 };
    // 是否有播放中的媒體工作階段：由模組 A（第 11 節步驟 4）提供，之前一律視為「有」
    bool mediaPlaying{ true };
};
PipelineParams MakePipelineParams(const Config& cfg, bool mediaPlaying);

// 只在音訊執行緒使用
class AudioPipeline
{
public:
    // notify：頻譜由靜止轉為活動、或閒置狀態改變時呼叫（用來喚醒重繪排程）
    AudioPipeline(SpectrumBuffer& output, std::function<void()> notify);

    // 新的擷取格式：取樣率改變時清空分析狀態
    void SetSampleRate(double sampleRate);

    // 收到擷取資料：每累積約 10 ms 新資料分析一次（與繪圖幀率解耦）
    void OnSamples(const float* mono, std::size_t count, const PipelineParams& params, double nowMs);

    // 等待逾時（系統無聲時 loopback 不送封包）或沒有輸出裝置：送入這段時間的靜音並分析一次
    void OnSilence(double durationMs, const PipelineParams& params, double nowMs);

private:
    void AnalyzeAndPublish(const PipelineParams& params, double nowMs);

    SpectrumBuffer& m_output;
    std::function<void()> m_notify;
    SpectrumAnalyzer m_analyzer;
    IdleTracker m_idle;
    SpectrumFrame m_frame;
    std::size_t m_pending{};
    bool m_lastActive{};
    bool m_lastIdle{};
};

} // namespace av
