#include "win/session_monitor.h"

#include "core/dsp.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>

namespace ak::win {

SessionMonitor::SessionMonitor()
    : currentPid_(static_cast<uint32_t>(GetCurrentProcessId())) {}

SessionMonitor::~SessionMonitor() {
    ReleaseSessionManager();
    if (enumerator_) {
        enumerator_->Release();
        enumerator_ = nullptr;
    }
}

void SessionMonitor::ResetForDeviceChange() {
    ReleaseSessionManager();
    lastActiveTickMs_ = 0;
}

void SessionMonitor::ReleaseSessionManager() {
    if (sessionManager_) {
        sessionManager_->Release();
        sessionManager_ = nullptr;
    }
}

bool SessionMonitor::EnsureSessionManager() {
    if (sessionManager_) {
        return true;
    }

    if (!enumerator_) {
        const HRESULT hr = CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(&enumerator_));
        if (FAILED(hr) || !enumerator_) {
            enumerator_ = nullptr;
            return false;
        }
    }

    IMMDevice* defaultDev = nullptr;
    const HRESULT hrDev = enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &defaultDev);
    if (FAILED(hrDev) || !defaultDev) {
        if (hrDev == RPC_E_DISCONNECTED ||
            hrDev == AUDCLNT_E_SERVICE_NOT_RUNNING ||
            hrDev == HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE)) {
            enumerator_->Release();
            enumerator_ = nullptr;
        }
        return false;
    }

    IAudioSessionManager2* mgr = nullptr;
    const HRESULT hr = defaultDev->Activate(
        __uuidof(IAudioSessionManager2),
        CLSCTX_ALL,
        nullptr,
        reinterpret_cast<void**>(&mgr));
    defaultDev->Release();

    if (FAILED(hr) || !mgr) {
        return false;
    }

    sessionManager_ = mgr;
    return true;
}

bool SessionMonitor::IsOtherAudioPlaying(int smartHoldMs, double thresholdDbfs) {
    const uint64_t now = GetTickCount64();
    const uint64_t holdMs = (smartHoldMs > 0) ? static_cast<uint64_t>(smartHoldMs) : 0;
    const float thresholdLinear = static_cast<float>(ak::DbfsToLinear(thresholdDbfs));

    bool detectedNow = false;

    if (EnsureSessionManager()) {
        IAudioSessionEnumerator* sessionEnum = nullptr;
        const HRESULT hrEnum = sessionManager_->GetSessionEnumerator(&sessionEnum);
        if (FAILED(hrEnum) || !sessionEnum) {
            ReleaseSessionManager();
        } else {
            int count = 0;
            if (SUCCEEDED(sessionEnum->GetCount(&count))) {
                for (int i = 0; i < count; ++i) {
                    IAudioSessionControl* ctrl = nullptr;
                    if (FAILED(sessionEnum->GetSession(i, &ctrl)) || !ctrl) {
                        continue;
                    }

                    AudioSessionState state = AudioSessionStateInactive;
                    if (SUCCEEDED(ctrl->GetState(&state)) && state == AudioSessionStateActive) {
                        IAudioSessionControl2* ctrl2 = nullptr;
                        bool isOwnProcess = false;
                        if (SUCCEEDED(ctrl->QueryInterface(
                                __uuidof(IAudioSessionControl2),
                                reinterpret_cast<void**>(&ctrl2))) && ctrl2) {
                            DWORD pid = 0;
                            if (SUCCEEDED(ctrl2->GetProcessId(&pid)) && pid == currentPid_) {
                                isOwnProcess = true;
                            }
                            ctrl2->Release();
                        }

                        if (!isOwnProcess) {
                            IAudioMeterInformation* meter = nullptr;
                            if (SUCCEEDED(ctrl->QueryInterface(
                                    __uuidof(IAudioMeterInformation),
                                    reinterpret_cast<void**>(&meter))) && meter) {
                                float peak = 0.0f;
                                if (SUCCEEDED(meter->GetPeakValue(&peak)) && peak > thresholdLinear) {
                                    detectedNow = true;
                                }
                                meter->Release();
                            }
                        }
                    }

                    ctrl->Release();
                    if (detectedNow) {
                        break;
                    }
                }
            }
            sessionEnum->Release();
        }
    }

    if (detectedNow) {
        lastActiveTickMs_ = now;
        return true;
    }

    if (lastActiveTickMs_ != 0 && (now - lastActiveTickMs_) < holdMs) {
        return true;
    }

    return false;
}

} // namespace ak::win
