#pragma once

#include "core/dsp.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <thread>

namespace ak::win {

class WasapiEngine {
public:
    WasapiEngine();
    ~WasapiEngine();

    WasapiEngine(const WasapiEngine&) = delete;
    WasapiEngine& operator=(const WasapiEngine&) = delete;

    bool Start(HWND notifyHwnd, UINT msgEngineError);
    void Stop();

    void SetTarget(
        ak::Waveform waveform,
        double frequencyHz,
        double targetGainLinear,
        bool shouldKeepOpen);

    void NotifyDeviceChanged();
    void ClearError();
    bool HasError() const noexcept { return hasError_.load(std::memory_order_acquire); }

private:
    void ThreadMain();
    void PostErrorState(bool isError);

    HWND notifyHwnd_ = nullptr;
    UINT msgEngineError_ = 0;
    HANDLE wakeEvent_ = nullptr;
    std::thread worker_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};

    std::atomic<int> targetWaveform_{static_cast<int>(ak::Waveform::Sine)};
    std::atomic<double> targetFrequencyHz_{50.0};
    std::atomic<double> targetGain_{0.0};
    std::atomic<bool> shouldKeepOpen_{false};
    std::atomic<uint32_t> deviceGeneration_{0};
    std::atomic<bool> hasError_{false};
};

} // namespace ak::win
