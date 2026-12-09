// WASAPI loopback 擷取執行緒與預設裝置切換（規格 B.1、B.2）
#pragma once

#include "AudioPipeline.h"
#include "Common.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

struct IMMDeviceEnumerator;

namespace av
{
class AudioCapture
{
public:
    using ParamsSource = std::function<PipelineParams()>;

    // pipeline 與 paramsSource 只在擷取執行緒中使用
    AudioCapture(AudioPipeline& pipeline, ParamsSource paramsSource);
    AudioCapture(const AudioCapture&) = delete;
    AudioCapture& operator=(const AudioCapture&) = delete;

    // UI 執行緒（OnInitialize）：啟動專用執行緒（只啟動一次）
    void Start();

    // 任何時候（包括持有 loader lock 的解構函式中）：只設定停止旗標並 SetEvent，不等待執行緒結束（2.1）
    void RequestStop() noexcept;

    // IMMNotificationClient 回呼（音訊服務的執行緒）：只設定旗標並 SetEvent（B.2）
    void OnDefaultDeviceChanged() noexcept;

    // 任何執行緒：目前擷取的格式，例如「48000 Hz / 2 ch / float32」；沒有在擷取時回傳空字串
    std::wstring Describe() const;

private:
    enum class SessionEnd
    {
        Stop,          // 收到停止要求
        Reconnect,     // 預設裝置改變或裝置失效：立即重新連線
        RetryLater,    // 其他錯誤：等 2 秒再試
    };

    void ThreadMain() noexcept;
    void Run();
    SessionEnd RunSession(IMMDeviceEnumerator* enumerator);
    // 沒有可用的裝置：等待最多 waitMs（期間每 50 ms 送入靜音），收到停止要求時回傳 false
    bool WaitWithSilence(double waitMs);
    PipelineParams Params() const;

    AudioPipeline& m_pipeline;
    ParamsSource m_paramsSource;
    std::atomic<bool> m_started{ false };
    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_deviceChanged{ false };
    std::atomic<std::uint32_t> m_captureRate{ 0 }; // 0 = 沒有在擷取
    std::atomic<int> m_captureChannels{ 0 };
    std::atomic<SampleFormat> m_captureFormat{ SampleFormat::Float32 };
    UniqueHandle m_stopEvent;
    UniqueHandle m_deviceEvent;
    UniqueHandle m_audioEvent;
};

} // namespace av
