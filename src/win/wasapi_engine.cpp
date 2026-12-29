#include "win/wasapi_engine.h"

#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <avrt.h>
#include <mmreg.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace ak::win {

namespace {

constexpr GUID kSubTypePcm = {
    0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 }
};

constexpr GUID kSubTypeFloat = {
    0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 }
};

enum class SampleFormat {
    Unsupported,
    Float32,
    Int16,
    Int24,
    Int32
};

SampleFormat DetectSampleFormat(const WAVEFORMATEX* wf) {
    if (!wf || wf->nChannels == 0 || wf->nSamplesPerSec == 0) {
        return SampleFormat::Unsupported;
    }

    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wf->wBitsPerSample == 32) {
        return SampleFormat::Float32;
    }
    if (wf->wFormatTag == WAVE_FORMAT_PCM) {
        if (wf->wBitsPerSample == 16) return SampleFormat::Int16;
        if (wf->wBitsPerSample == 24) return SampleFormat::Int24;
        if (wf->wBitsPerSample == 32) return SampleFormat::Int32;
    }
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        if (IsEqualGUID(ext->SubFormat, kSubTypeFloat) && wf->wBitsPerSample == 32) {
            return SampleFormat::Float32;
        }
        if (IsEqualGUID(ext->SubFormat, kSubTypePcm)) {
            if (wf->wBitsPerSample == 16) return SampleFormat::Int16;
            if (wf->wBitsPerSample == 24) return SampleFormat::Int24;
            if (wf->wBitsPerSample == 32) return SampleFormat::Int32;
        }
    }

    return SampleFormat::Unsupported;
}

void RenderToBuffer(
    ak::SignalGenerator& gen,
    SampleFormat format,
    uint32_t channels,
    uint32_t frames,
    BYTE* outData,
    std::vector<float>& scratchFloat) {
    if (frames == 0 || !outData) {
        return;
    }

    switch (format) {
        case SampleFormat::Float32:
            gen.RenderFloat32(reinterpret_cast<float*>(outData), frames, channels);
            break;
        case SampleFormat::Int16:
            gen.RenderInt16(reinterpret_cast<int16_t*>(outData), frames, channels);
            break;
        case SampleFormat::Int24: {
            const size_t totalSamples = static_cast<size_t>(frames) * channels;
            if (scratchFloat.size() < totalSamples) {
                scratchFloat.resize(totalSamples);
            }
            gen.RenderFloat32(scratchFloat.data(), frames, channels);
            for (size_t i = 0; i < totalSamples; ++i) {
                const float clamped = std::clamp(scratchFloat[i], -1.0f, 1.0f);
                const int32_t sample = static_cast<int32_t>(std::lround(clamped * 8388607.0f));
                outData[i * 3 + 0] = static_cast<BYTE>(sample & 0xFF);
                outData[i * 3 + 1] = static_cast<BYTE>((sample >> 8) & 0xFF);
                outData[i * 3 + 2] = static_cast<BYTE>((sample >> 16) & 0xFF);
            }
            break;
        }
        case SampleFormat::Int32: {
            const size_t totalSamples = static_cast<size_t>(frames) * channels;
            if (scratchFloat.size() < totalSamples) {
                scratchFloat.resize(totalSamples);
            }
            gen.RenderFloat32(scratchFloat.data(), frames, channels);
            auto* dst = reinterpret_cast<int32_t*>(outData);
            for (size_t i = 0; i < totalSamples; ++i) {
                const double clamped = std::clamp(static_cast<double>(scratchFloat[i]), -1.0, 1.0);
                dst[i] = static_cast<int32_t>(std::llround(clamped * 2147483647.0));
            }
            break;
        }
        case SampleFormat::Unsupported:
            break;
    }
}

struct ActiveStream {
    IAudioClient* audioClient = nullptr;
    IAudioRenderClient* renderClient = nullptr;
    HANDLE audioEvent = nullptr;
    UINT32 bufferFrames = 0;
    uint32_t sampleRate = 48000;
    uint32_t channels = 2;
    SampleFormat format = SampleFormat::Unsupported;

    void Release() {
        if (audioClient) {
            audioClient->Stop();
        }
        if (renderClient) {
            renderClient->Release();
            renderClient = nullptr;
        }
        if (audioClient) {
            audioClient->Release();
            audioClient = nullptr;
        }
        if (audioEvent) {
            CloseHandle(audioEvent);
            audioEvent = nullptr;
        }
        bufferFrames = 0;
        format = SampleFormat::Unsupported;
    }
};

bool OpenDefaultRenderStream(ActiveStream& stream, ak::SignalGenerator& gen) {
    stream.Release();

    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator),
        reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) {
        return false;
    }

    IMMDevice* device = nullptr;
    hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    enumerator->Release();
    if (FAILED(hr) || !device) {
        return false;
    }

    IAudioClient* client = nullptr;
    hr = device->Activate(
        __uuidof(IAudioClient),
        CLSCTX_ALL,
        nullptr,
        reinterpret_cast<void**>(&client));
    device->Release();
    if (FAILED(hr) || !client) {
        return false;
    }

    WAVEFORMATEX* mixFormat = nullptr;
    hr = client->GetMixFormat(&mixFormat);
    if (FAILED(hr) || !mixFormat) {
        client->Release();
        return false;
    }

    const SampleFormat fmt = DetectSampleFormat(mixFormat);
    if (fmt == SampleFormat::Unsupported) {
        CoTaskMemFree(mixFormat);
        client->Release();
        return false;
    }

    REFERENCE_TIME defaultPeriod = 0;
    client->GetDevicePeriod(&defaultPeriod, nullptr);
    const REFERENCE_TIME bufferDuration = std::max<REFERENCE_TIME>(35 * 10000, defaultPeriod);
    hr = client->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        bufferDuration,
        0,
        mixFormat,
        nullptr);
    if (FAILED(hr)) {
        // Retry once with 0 so WASAPI picks the endpoint's exact aligned native buffer size
        hr = client->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
            0,
            0,
            mixFormat,
            nullptr);
    }
    if (FAILED(hr)) {
        CoTaskMemFree(mixFormat);
        client->Release();
        return false;
    }

    const uint32_t sampleRate = mixFormat->nSamplesPerSec;
    const uint32_t channels = mixFormat->nChannels;
    CoTaskMemFree(mixFormat);

    IAudioSessionControl* sessionCtrl = nullptr;
    if (SUCCEEDED(client->GetService(
            __uuidof(IAudioSessionControl), reinterpret_cast<void**>(&sessionCtrl))) && sessionCtrl) {
        sessionCtrl->SetDisplayName(L"AudioKeeper", nullptr);
        sessionCtrl->Release();
    }

    HANDLE eventHandle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!eventHandle) {
        client->Release();
        return false;
    }

    hr = client->SetEventHandle(eventHandle);
    if (FAILED(hr)) {
        CloseHandle(eventHandle);
        client->Release();
        return false;
    }

    UINT32 bufferFrames = 0;
    hr = client->GetBufferSize(&bufferFrames);
    if (FAILED(hr) || bufferFrames == 0) {
        CloseHandle(eventHandle);
        client->Release();
        return false;
    }

    IAudioRenderClient* renderClient = nullptr;
    hr = client->GetService(
        __uuidof(IAudioRenderClient), reinterpret_cast<void**>(&renderClient));
    if (FAILED(hr) || !renderClient) {
        CloseHandle(eventHandle);
        client->Release();
        return false;
    }

    gen.Configure(sampleRate);
    gen.Reset();

    BYTE* data = nullptr;
    if (SUCCEEDED(renderClient->GetBuffer(bufferFrames, &data)) && data) {
        const size_t bytesPerFrame =
            static_cast<size_t>(channels) *
            ((fmt == SampleFormat::Int16) ? 2 :
             (fmt == SampleFormat::Int24) ? 3 : 4);
        std::memset(data, 0, static_cast<size_t>(bufferFrames) * bytesPerFrame);
        renderClient->ReleaseBuffer(bufferFrames, AUDCLNT_BUFFERFLAGS_SILENT);
    }

    hr = client->Start();
    if (FAILED(hr)) {
        renderClient->Release();
        CloseHandle(eventHandle);
        client->Release();
        return false;
    }

    stream.audioClient = client;
    stream.renderClient = renderClient;
    stream.audioEvent = eventHandle;
    stream.bufferFrames = bufferFrames;
    stream.sampleRate = sampleRate;
    stream.channels = channels;
    stream.format = fmt;
    return true;
}

} // namespace

WasapiEngine::WasapiEngine() = default;

WasapiEngine::~WasapiEngine() {
    Stop();
}

bool WasapiEngine::Start(HWND notifyHwnd, UINT msgEngineError) {
    if (running_.load(std::memory_order_acquire)) {
        return true;
    }

    notifyHwnd_ = notifyHwnd;
    msgEngineError_ = msgEngineError;
    stopRequested_.store(false, std::memory_order_release);
    hasError_.store(false, std::memory_order_release);

    wakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wakeEvent_) {
        return false;
    }

    running_.store(true, std::memory_order_release);
    worker_ = std::thread(&WasapiEngine::ThreadMain, this);
    return true;
}

void WasapiEngine::Stop() {
    if (!running_.load(std::memory_order_acquire) && !worker_.joinable()) {
        if (wakeEvent_) {
            CloseHandle(wakeEvent_);
            wakeEvent_ = nullptr;
        }
        return;
    }

    stopRequested_.store(true, std::memory_order_release);
    shouldKeepOpen_.store(false, std::memory_order_release);
    targetGain_.store(0.0, std::memory_order_release);
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }

    if (worker_.joinable()) {
        worker_.join();
    }

    if (wakeEvent_) {
        CloseHandle(wakeEvent_);
        wakeEvent_ = nullptr;
    }
    running_.store(false, std::memory_order_release);
    notifyHwnd_ = nullptr;
}

void WasapiEngine::SetTarget(
    ak::Waveform waveform,
    double frequencyHz,
    double targetGainLinear,
    bool shouldKeepOpen) {
    targetWaveform_.store(static_cast<int>(waveform), std::memory_order_release);
    targetFrequencyHz_.store(frequencyHz, std::memory_order_release);
    targetGain_.store(targetGainLinear, std::memory_order_release);
    shouldKeepOpen_.store(shouldKeepOpen, std::memory_order_release);
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }
}

void WasapiEngine::NotifyDeviceChanged() {
    deviceGeneration_.fetch_add(1, std::memory_order_acq_rel);
    hasError_.store(false, std::memory_order_release);
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }
}

void WasapiEngine::ClearError() {
    hasError_.store(false, std::memory_order_release);
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }
}

void WasapiEngine::PostErrorState(bool isError) {
    const bool prev = hasError_.exchange(isError, std::memory_order_acq_rel);
    if (prev != isError && notifyHwnd_) {
        PostMessageW(notifyHwnd_, msgEngineError_, isError ? 1 : 0, 0);
    }
}

void WasapiEngine::ThreadMain() {
    const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Audio", &taskIndex);

    ActiveStream stream;
    ak::SignalGenerator gen(48000);
    std::vector<float> scratchFloat;
    uint32_t activeGeneration = deviceGeneration_.load(std::memory_order_acquire);
    bool fadingOut = false;
    uint64_t fadeStartMs = 0;

    while (!stopRequested_.load(std::memory_order_acquire)) {
        const bool wantOpen = shouldKeepOpen_.load(std::memory_order_acquire);
        const uint32_t curGen = deviceGeneration_.load(std::memory_order_acquire);

        if (!stream.audioClient) {
            if (!wantOpen) {
                fadingOut = false;
                WaitForSingleObject(wakeEvent_, INFINITE);
                continue;
            }

            activeGeneration = curGen;
            if (!OpenDefaultRenderStream(stream, gen)) {
                PostErrorState(true);
                WaitForSingleObject(wakeEvent_, 400);
                continue;
            }

            PostErrorState(false);
            fadingOut = false;
        }

        if ((!wantOpen || curGen != activeGeneration) && !fadingOut) {
            fadingOut = true;
            fadeStartMs = GetTickCount64();
        } else if (wantOpen && curGen == activeGeneration && fadingOut) {
            fadingOut = false;
        }

        const bool wantStopNow = stopRequested_.load(std::memory_order_acquire);
        if (fadingOut && (gen.IsSilent() || wantStopNow || (GetTickCount64() - fadeStartMs) >= 60)) {
            stream.Release();
            fadingOut = false;
            activeGeneration = curGen;
            continue;
        }

        const auto wf = static_cast<ak::Waveform>(targetWaveform_.load(std::memory_order_acquire));
        const double freq = ak::ClampFrequencyHz(
            targetFrequencyHz_.load(std::memory_order_acquire), stream.sampleRate);
        const double gain = (fadingOut || !wantOpen || wantStopNow)
                                ? 0.0
                                : targetGain_.load(std::memory_order_acquire);
        gen.SetParameters(wf, freq, gain);

        HANDLE waits[2] = { stream.audioEvent, wakeEvent_ };
        const DWORD waitRes = WaitForMultipleObjects(2, waits, FALSE, 100);
        if (waitRes == WAIT_OBJECT_0 + 1) {
            // Re-evaluate desired state immediately
            continue;
        }

        UINT32 padding = 0;
        HRESULT hr = stream.audioClient->GetCurrentPadding(&padding);
        if (FAILED(hr)) {
            stream.Release();
            fadingOut = false;
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                PostErrorState(true);
            } else {
                PostErrorState(true);
                WaitForSingleObject(wakeEvent_, 250);
            }
            continue;
        }

        const UINT32 availFrames = (stream.bufferFrames > padding) ? (stream.bufferFrames - padding) : 0;
        if (availFrames > 0) {
            BYTE* data = nullptr;
            hr = stream.renderClient->GetBuffer(availFrames, &data);
            if (FAILED(hr)) {
                stream.Release();
                fadingOut = false;
                PostErrorState(true);
                if (hr != AUDCLNT_E_DEVICE_INVALIDATED) {
                    WaitForSingleObject(wakeEvent_, 250);
                }
                continue;
            }

            RenderToBuffer(gen, stream.format, stream.channels, availFrames, data, scratchFloat);
            hr = stream.renderClient->ReleaseBuffer(availFrames, 0);
            if (FAILED(hr)) {
                stream.Release();
                fadingOut = false;
                PostErrorState(true);
                if (hr != AUDCLNT_E_DEVICE_INVALIDATED) {
                    WaitForSingleObject(wakeEvent_, 250);
                }
                continue;
            }
        }
    }

    stream.Release();

    if (mmcss) {
        AvRevertMmThreadCharacteristics(mmcss);
    }
    if (SUCCEEDED(hrCom)) {
        CoUninitialize();
    }
}

} // namespace ak::win
