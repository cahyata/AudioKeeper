#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

struct IMMDeviceEnumerator;
struct IAudioEndpointVolume;

namespace ak::win {

struct RenderDeviceInfo {
    std::string id;
    std::string name;
    bool isDefault = false;
};

struct DefaultEndpointState {
    bool hasDevice = false;
    std::string id;
    std::string name;
    bool isMuted = false;
};

struct AudioMonitorMessages {
    UINT defaultDeviceChanged = WM_APP + 1;
    UINT deviceListChanged = WM_APP + 2;
    UINT volumeChanged = WM_APP + 3;
};

class AudioDeviceMonitor {
public:
    AudioDeviceMonitor();
    ~AudioDeviceMonitor();

    AudioDeviceMonitor(const AudioDeviceMonitor&) = delete;
    AudioDeviceMonitor& operator=(const AudioDeviceMonitor&) = delete;

    bool Start(HWND notifyHwnd, const AudioMonitorMessages& msgs);
    void Stop();

    std::vector<RenderDeviceInfo> EnumerateRenderDevices();
    DefaultEndpointState RefreshDefaultEndpoint();

private:
    void DetachVolumeCallback();

    IMMDeviceEnumerator* enumerator_ = nullptr;
    IAudioEndpointVolume* endpointVolume_ = nullptr;
    std::string boundDeviceId_;

    class NotificationClient;
    class VolumeCallback;

    NotificationClient* notificationClient_ = nullptr;
    VolumeCallback* volumeCallback_ = nullptr;

    HWND notifyHwnd_ = nullptr;
    AudioMonitorMessages msgs_{};
    bool started_ = false;
};

} // namespace ak::win
