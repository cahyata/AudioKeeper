#pragma once

#include <cstdint>

struct IMMDeviceEnumerator;
struct IAudioSessionManager2;

namespace ak::win {

class SessionMonitor {
public:
    SessionMonitor();
    ~SessionMonitor();

    SessionMonitor(const SessionMonitor&) = delete;
    SessionMonitor& operator=(const SessionMonitor&) = delete;

    bool IsOtherAudioPlaying(int smartHoldMs, double thresholdDbfs);
    void ResetForDeviceChange();

private:
    bool EnsureSessionManager();
    void ReleaseSessionManager();

    IMMDeviceEnumerator* enumerator_ = nullptr;
    IAudioSessionManager2* sessionManager_ = nullptr;
    uint32_t currentPid_ = 0;
    uint64_t lastActiveTickMs_ = 0;
};

} // namespace ak::win
