#include "AudioCapture.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <memory>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace av
{
namespace
{
// 系統無聲時 loopback 不送封包、事件也不觸發：逾時就送入靜音，讓頻譜衰減與靜音判定照常運作（B.1）
constexpr DWORD kSilenceTimeoutMs = 50;
// 找不到輸出裝置或初始化失敗時的重試間隔（B.2）
constexpr double kRetryDelayMs = 2000.0;

struct CoTaskMemDeleter
{
    void operator()(void* p) const noexcept { CoTaskMemFree(p); }
};

const wchar_t* FormatName(SampleFormat f)
{
    switch (f)
    {
    case SampleFormat::Float32: return L"float32";
    case SampleFormat::Int16: return L"int16";
    case SampleFormat::Int24: return L"int24";
    case SampleFormat::Int32:
    default: return L"int32";
    }
}

// 預設裝置變更通知：回呼在音訊服務的執行緒上，只設定旗標並 SetEvent，不碰音訊用戶端（B.2）
class DeviceNotifier final : public IMMNotificationClient
{
public:
    explicit DeviceNotifier(AudioCapture& owner) : m_owner(owner) {}

    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG refs = --m_refs;
        if (refs == 0)
            delete this;
        return refs;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (ppv == nullptr)
            return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient))
        {
            *ppv = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR /*id*/) override
    {
        if (flow == eRender && role == eConsole)
            m_owner.OnDefaultDeviceChanged();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    ~DeviceNotifier() = default;

    AudioCapture& m_owner;
    std::atomic<ULONG> m_refs{ 1 };
};

// 離開時停止擷取，並清除對外顯示的擷取格式
struct ClientStopper
{
    IAudioClient* client;
    std::atomic<std::uint32_t>& rate;
    ~ClientStopper()
    {
        rate = 0;
        if (client != nullptr)
            client->Stop();
    }
};
} // namespace

AudioCapture::AudioCapture(AudioPipeline& pipeline, ParamsSource paramsSource)
    : m_pipeline(pipeline), m_paramsSource(std::move(paramsSource))
{
}

void AudioCapture::Start()
{
    if (m_started.exchange(true))
        return;
    m_stopEvent = MakeUniqueHandle(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    m_deviceEvent = MakeUniqueHandle(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    m_audioEvent = MakeUniqueHandle(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!m_stopEvent || !m_deviceEvent || !m_audioEvent)
    {
        DebugLog(L"AudioCapture: CreateEvent 失敗（{}），不擷取音訊", GetLastError());
        return;
    }
    // 不 join：解構時（loader lock）只設定停止旗標，行程結束時由系統回收（2.1）
    std::thread([this] { ThreadMain(); }).detach();
}

void AudioCapture::RequestStop() noexcept
{
    m_stop = true;
    if (m_stopEvent)
        SetEvent(m_stopEvent.get());
}

void AudioCapture::OnDefaultDeviceChanged() noexcept
{
    m_deviceChanged = true;
    if (m_deviceEvent)
        SetEvent(m_deviceEvent.get());
}

std::wstring AudioCapture::Describe() const
{
    const std::uint32_t rate = m_captureRate.load();
    if (rate == 0)
        return {};
    return std::format(L"{} Hz / {} ch / {}", rate, m_captureChannels.load(), FormatName(m_captureFormat.load()));
}

PipelineParams AudioCapture::Params() const
{
    return Guarded(PipelineParams{}, [&] { return m_paramsSource ? m_paramsSource() : PipelineParams{}; });
}

void AudioCapture::ThreadMain() noexcept
{
    try
    {
        Run();
    }
    catch (...)
    {
        DebugLog(L"AudioCapture: 擷取執行緒發生例外，停止擷取");
    }
}

void AudioCapture::Run()
{
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    struct CoUninitializer
    {
        bool active;
        ~CoUninitializer()
        {
            if (active)
                CoUninitialize();
        }
    } co_guard{ SUCCEEDED(co) }; // 最後解構：所有 COM 物件都要在它之前釋放

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<DeviceNotifier> notifier;
    bool registered = false;

    while (!m_stop)
    {
        if (!enumerator)
        {
            HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                          IID_PPV_ARGS(enumerator.ReleaseAndGetAddressOf()));
            if (FAILED(hr))
            {
                DebugLog(L"AudioCapture: 無法建立 MMDeviceEnumerator（0x{:08X}）", static_cast<unsigned>(hr));
                enumerator.Reset();
                if (!WaitWithSilence(kRetryDelayMs))
                    break;
                continue;
            }
            notifier.Attach(new DeviceNotifier(*this));
            registered = SUCCEEDED(enumerator->RegisterEndpointNotificationCallback(notifier.Get()));
        }

        // 接下來開啟的就是目前的預設裝置，之前累積的變更通知已無意義
        m_deviceChanged = false;
        const SessionEnd end = RunSession(enumerator.Get());
        if (end == SessionEnd::Stop)
            break;
        if (end == SessionEnd::RetryLater && !WaitWithSilence(kRetryDelayMs))
            break;
    }

    if (registered)
        enumerator->UnregisterEndpointNotificationCallback(notifier.Get());
}

AudioCapture::SessionEnd AudioCapture::RunSession(IMMDeviceEnumerator* enumerator)
{
    ComPtr<IMMDevice> device;
    HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    if (FAILED(hr))
    {
        DebugLog(L"AudioCapture: 沒有預設輸出裝置（0x{:08X}），2 秒後重試", static_cast<unsigned>(hr));
        return SessionEnd::RetryLater;
    }

    ComPtr<IAudioClient> client;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void**>(client.GetAddressOf()));
    if (FAILED(hr))
        return SessionEnd::RetryLater;

    WAVEFORMATEX* raw_format = nullptr;
    hr = client->GetMixFormat(&raw_format);
    std::unique_ptr<WAVEFORMATEX, CoTaskMemDeleter> mix_format(raw_format);
    if (FAILED(hr) || !mix_format)
        return SessionEnd::RetryLater;
    const auto format = DescribeWaveFormat(mix_format.get());
    if (!format)
    {
        DebugLog(L"AudioCapture: 不支援的混音格式（tag {}，{} bit）", mix_format->wFormatTag,
                 mix_format->wBitsPerSample);
        return SessionEnd::RetryLater;
    }

    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                            0, 0, mix_format.get(), nullptr);
    if (hr == AUDCLNT_E_DEVICE_INVALIDATED)
        return SessionEnd::Reconnect;
    if (FAILED(hr))
    {
        DebugLog(L"AudioCapture: IAudioClient::Initialize 失敗（0x{:08X}）", static_cast<unsigned>(hr));
        return SessionEnd::RetryLater;
    }

    ResetEvent(m_audioEvent.get());
    if (FAILED(client->SetEventHandle(m_audioEvent.get())))
        return SessionEnd::RetryLater;
    ComPtr<IAudioCaptureClient> capture;
    if (FAILED(client->GetService(IID_PPV_ARGS(&capture))))
        return SessionEnd::RetryLater;

    m_pipeline.SetSampleRate(static_cast<double>(format->sampleRate));
    if (FAILED(client->Start()))
        return SessionEnd::RetryLater;
    m_captureChannels = format->channels;
    m_captureFormat = format->format;
    m_captureRate = format->sampleRate;
    ClientStopper stopper{ client.Get(), m_captureRate };
    DebugLog(L"AudioCapture: 開始擷取（{} Hz，{} 聲道，{}）", format->sampleRate, format->channels,
             FormatName(format->format));

    const HANDLE handles[] = { m_stopEvent.get(), m_deviceEvent.get(), m_audioEvent.get() };
    std::vector<float> mono;
    std::vector<float> left;
    std::vector<float> right;
    mono.reserve(4096);
    double last_feed = NowMs();

    for (;;)
    {
        const DWORD wait = WaitForMultipleObjects(3, handles, FALSE, kSilenceTimeoutMs);
        if (m_stop)
            return SessionEnd::Stop;
        if (m_deviceChanged.exchange(false))
        {
            DebugLog(L"AudioCapture: 預設輸出裝置已變更，重新連線");
            return SessionEnd::Reconnect;
        }
        if (wait == WAIT_FAILED)
            return SessionEnd::RetryLater;

        if (wait == WAIT_OBJECT_0 + 2)
        {
            const PipelineParams params = Params();
            UINT32 packet = 0;
            hr = capture->GetNextPacketSize(&packet);
            while (SUCCEEDED(hr) && packet > 0)
            {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (FAILED(hr))
                    break;
                const BYTE* samples = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 ? nullptr : data;
                DownmixToMono(samples, frames, *format, mono);
                const bool stereo = params.NeedsStereo();
                if (stereo)
                    ExtractStereo(samples, frames, *format, left, right);
                hr = capture->ReleaseBuffer(frames);
                if (frames > 0)
                {
                    const double now = NowMs();
                    m_pipeline.OnSamples(mono.data(), stereo ? left.data() : nullptr, stereo ? right.data() : nullptr,
                                         frames, params, now);
                    last_feed = now;
                }
                if (FAILED(hr))
                    break;
                hr = capture->GetNextPacketSize(&packet);
            }
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED)
            {
                DebugLog(L"AudioCapture: 裝置已失效，重新連線");
                return SessionEnd::Reconnect;
            }
            if (FAILED(hr))
            {
                DebugLog(L"AudioCapture: 擷取失敗（0x{:08X}），2 秒後重試", static_cast<unsigned>(hr));
                return SessionEnd::RetryLater;
            }
        }

        // 逾時，或事件觸發了卻一直沒有資料：補上這段時間的靜音
        const double now = NowMs();
        if (now - last_feed >= kSilenceTimeoutMs)
        {
            m_pipeline.OnSilence(now - last_feed, Params(), now);
            last_feed = now;
        }
    }
}

bool AudioCapture::WaitWithSilence(double waitMs)
{
    const HANDLE handles[] = { m_stopEvent.get(), m_deviceEvent.get() };
    const double start = NowMs();
    double last_feed = start;
    for (;;)
    {
        const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, kSilenceTimeoutMs);
        if (m_stop)
            return false;
        if (wait == WAIT_OBJECT_0 + 1 && m_deviceChanged.exchange(false))
            return true; // 有新的預設裝置：立即重試
        const double now = NowMs();
        m_pipeline.OnSilence(now - last_feed, Params(), now);
        last_feed = now;
        if (now - start >= waitMs)
            return true;
        if (wait == WAIT_FAILED)
            Sleep(kSilenceTimeoutMs);
    }
}

} // namespace av
