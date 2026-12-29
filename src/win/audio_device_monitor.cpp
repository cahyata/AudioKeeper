#include "win/audio_device_monitor.h"
#include "win/utf8_util.h"

#include <initguid.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>

#include <atomic>
#include <new>

namespace ak::win {

namespace {

std::string ReadDeviceId(IMMDevice* device) {
    if (!device) {
        return {};
    }
    LPWSTR rawId = nullptr;
    if (FAILED(device->GetId(&rawId)) || !rawId) {
        return {};
    }
    std::string id = WideToUtf8(rawId);
    CoTaskMemFree(rawId);
    return id;
}

std::string ReadDeviceFriendlyName(IMMDevice* device) {
    if (!device) {
        return {};
    }
    IPropertyStore* store = nullptr;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &store)) || !store) {
        return {};
    }
    PROPVARIANT var;
    PropVariantInit(&var);
    std::string name;
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &var))) {
        if (var.vt == VT_LPWSTR && var.pwszVal) {
            name = WideToUtf8(var.pwszVal);
        }
        PropVariantClear(&var);
    }
    store->Release();
    return name;
}

bool IsEffectivelyMuted(bool muted, float volumeScalar) {
    return muted || volumeScalar <= 0.0001f;
}

} // namespace

class AudioDeviceMonitor::NotificationClient final : public IMMNotificationClient {
public:
    NotificationClient(HWND hwnd, UINT msgDefaultChanged, UINT msgListChanged)
        : hwnd_(hwnd),
          msgDefaultChanged_(msgDefaultChanged),
          msgListChanged_(msgListChanged) {}

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(refCount_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const LONG remaining = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (remaining == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(remaining);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) {
            return E_POINTER;
        }
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            AddRef();
            *ppv = static_cast<IMMNotificationClient*>(this);
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        PostToUi(msgListChanged_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {
        PostToUi(msgListChanged_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {
        PostToUi(msgListChanged_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(
        EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eConsole) {
            PostToUi(msgDefaultChanged_);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override {
        PostToUi(msgListChanged_);
        return S_OK;
    }

    void DetachWindow() noexcept {
        hwnd_.store(nullptr, std::memory_order_release);
    }

private:
    void PostToUi(UINT msg) const noexcept {
        HWND target = hwnd_.load(std::memory_order_acquire);
        if (target) {
            PostMessageW(target, msg, 0, 0);
        }
    }

    std::atomic<LONG> refCount_{1};
    std::atomic<HWND> hwnd_{nullptr};
    UINT msgDefaultChanged_ = 0;
    UINT msgListChanged_ = 0;
};

class AudioDeviceMonitor::VolumeCallback final : public IAudioEndpointVolumeCallback {
public:
    VolumeCallback(HWND hwnd, UINT msgVolumeChanged)
        : hwnd_(hwnd), msgVolumeChanged_(msgVolumeChanged) {}

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(refCount_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const LONG remaining = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (remaining == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(remaining);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) {
            return E_POINTER;
        }
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioEndpointVolumeCallback)) {
            AddRef();
            *ppv = static_cast<IAudioEndpointVolumeCallback*>(this);
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA pNotify) override {
        if (!pNotify) {
            return S_OK;
        }
        HWND target = hwnd_.load(std::memory_order_acquire);
        if (target) {
            const bool effMuted = IsEffectivelyMuted(pNotify->bMuted != FALSE, pNotify->fMasterVolume);
            PostMessageW(target, msgVolumeChanged_, effMuted ? 1 : 0, 0);
        }
        return S_OK;
    }

    void DetachWindow() noexcept {
        hwnd_.store(nullptr, std::memory_order_release);
    }

private:
    std::atomic<LONG> refCount_{1};
    std::atomic<HWND> hwnd_{nullptr};
    UINT msgVolumeChanged_ = 0;
};

AudioDeviceMonitor::AudioDeviceMonitor() = default;

AudioDeviceMonitor::~AudioDeviceMonitor() {
    Stop();
}

bool AudioDeviceMonitor::Start(HWND notifyHwnd, const AudioMonitorMessages& msgs) {
    if (started_) {
        Stop();
    }
    notifyHwnd_ = notifyHwnd;
    msgs_ = msgs;

    IMMDeviceEnumerator* enumerator = nullptr;
    const HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator),
        reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) {
        return false;
    }

    auto* client = new (std::nothrow) NotificationClient(
        notifyHwnd_, msgs_.defaultDeviceChanged, msgs_.deviceListChanged);
    if (!client) {
        enumerator->Release();
        return false;
    }

    if (FAILED(enumerator->RegisterEndpointNotificationCallback(client))) {
        client->Release();
        enumerator->Release();
        return false;
    }

    enumerator_ = enumerator;
    notificationClient_ = client;
    started_ = true;
    return true;
}

void AudioDeviceMonitor::Stop() {
    DetachVolumeCallback();

    if (notificationClient_) {
        notificationClient_->DetachWindow();
        if (enumerator_) {
            enumerator_->UnregisterEndpointNotificationCallback(notificationClient_);
        }
        notificationClient_->Release();
        notificationClient_ = nullptr;
    }

    if (enumerator_) {
        enumerator_->Release();
        enumerator_ = nullptr;
    }

    boundDeviceId_.clear();
    notifyHwnd_ = nullptr;
    started_ = false;
}

void AudioDeviceMonitor::DetachVolumeCallback() {
    if (volumeCallback_) {
        volumeCallback_->DetachWindow();
        if (endpointVolume_) {
            endpointVolume_->UnregisterControlChangeNotify(volumeCallback_);
        }
        volumeCallback_->Release();
        volumeCallback_ = nullptr;
    }
    if (endpointVolume_) {
        endpointVolume_->Release();
        endpointVolume_ = nullptr;
    }
    boundDeviceId_.clear();
}

std::vector<RenderDeviceInfo> AudioDeviceMonitor::EnumerateRenderDevices() {
    std::vector<RenderDeviceInfo> result;
    if (!enumerator_) {
        return result;
    }

    std::string defaultId;
    IMMDevice* defaultDev = nullptr;
    if (SUCCEEDED(enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &defaultDev)) && defaultDev) {
        defaultId = ReadDeviceId(defaultDev);
        defaultDev->Release();
    }

    IMMDeviceCollection* collection = nullptr;
    if (FAILED(enumerator_->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection)) || !collection) {
        return result;
    }

    UINT count = 0;
    if (SUCCEEDED(collection->GetCount(&count))) {
        result.reserve(count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* device = nullptr;
            if (SUCCEEDED(collection->Item(i, &device)) && device) {
                RenderDeviceInfo info;
                info.id = ReadDeviceId(device);
                info.name = ReadDeviceFriendlyName(device);
                if (info.name.empty()) {
                    info.name = "Unknown Output Device";
                }
                info.isDefault = (!defaultId.empty() && info.id == defaultId);
                result.push_back(std::move(info));
                device->Release();
            }
        }
    }

    collection->Release();
    return result;
}

DefaultEndpointState AudioDeviceMonitor::RefreshDefaultEndpoint() {
    DefaultEndpointState state;
    if (!enumerator_) {
        DetachVolumeCallback();
        return state;
    }

    IMMDevice* defaultDev = nullptr;
    if (FAILED(enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &defaultDev)) || !defaultDev) {
        DetachVolumeCallback();
        return state;
    }

    state.hasDevice = true;
    state.id = ReadDeviceId(defaultDev);
    state.name = ReadDeviceFriendlyName(defaultDev);
    if (state.name.empty()) {
        state.name = "Unknown Output Device";
    }

    if (boundDeviceId_ != state.id || !endpointVolume_) {
        DetachVolumeCallback();
        IAudioEndpointVolume* epVol = nullptr;
        if (SUCCEEDED(defaultDev->Activate(
                __uuidof(IAudioEndpointVolume),
                CLSCTX_ALL,
                nullptr,
                reinterpret_cast<void**>(&epVol))) && epVol) {
            auto* cb = new (std::nothrow) VolumeCallback(notifyHwnd_, msgs_.volumeChanged);
            if (cb) {
                if (SUCCEEDED(epVol->RegisterControlChangeNotify(cb))) {
                    endpointVolume_ = epVol;
                    volumeCallback_ = cb;
                    boundDeviceId_ = state.id;
                } else {
                    cb->Release();
                    endpointVolume_ = epVol;
                    boundDeviceId_ = state.id;
                }
            } else {
                endpointVolume_ = epVol;
                boundDeviceId_ = state.id;
            }
        }
    }

    if (endpointVolume_) {
        BOOL muted = FALSE;
        float volume = 1.0f;
        const HRESULT hrMute = endpointVolume_->GetMute(&muted);
        const HRESULT hrVol = endpointVolume_->GetMasterVolumeLevelScalar(&volume);
        const bool isMutedFlag = SUCCEEDED(hrMute) && (muted != FALSE);
        const float effVol = SUCCEEDED(hrVol) ? volume : 1.0f;
        state.isMuted = IsEffectivelyMuted(isMutedFlag, effVol);
    }

    defaultDev->Release();
    return state;
}

} // namespace ak::win
