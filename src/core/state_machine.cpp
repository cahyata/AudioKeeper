#include "core/state_machine.h"

namespace ak {

bool IsDeviceAllowed(
    const AppConfig& cfg,
    const std::string& deviceId,
    const std::string& deviceName) {
    if (cfg.allowedDevices.empty()) {
        return false;
    }
    // Primary match: exact WASAPI endpoint ID
    if (!deviceId.empty()) {
        for (const auto& entry : cfg.allowedDevices) {
            if (!entry.id.empty() && entry.id == deviceId) {
                return true;
            }
        }
    }
    // Secondary fallback: exact FriendlyName (resilient across USB port / BT re-pair)
    if (!deviceName.empty()) {
        for (const auto& entry : cfg.allowedDevices) {
            if (!entry.name.empty() && entry.name == deviceName) {
                return true;
            }
        }
    }
    return false;
}

EngineStatus EvaluatePlaybackState(const AppConfig& cfg, const RuntimeSignals& signals) {
    if (!cfg.enabled) {
        return EngineStatus::PausedManual;
    }
    if (cfg.pauseOnLockOrSleep && signals.systemLockedOrSleeping) {
        return EngineStatus::StandbyLockedOrSleep;
    }
    if (!signals.hasDefaultDevice || (signals.defaultDeviceId.empty() && signals.defaultDeviceName.empty())) {
        return EngineStatus::StandbyNoDefaultDevice;
    }
    if (!IsDeviceAllowed(cfg, signals.defaultDeviceId, signals.defaultDeviceName)) {
        return EngineStatus::StandbyDeviceNotAllowed;
    }
    if (cfg.pauseWhenMuted && signals.endpointMuted) {
        return EngineStatus::StandbyMuted;
    }
    if (signals.audioEngineError) {
        return EngineStatus::ErrorAudioDevice;
    }
    if (cfg.mode == PlaybackMode::SmartOnSilence && signals.otherAudioPlaying) {
        return EngineStatus::StandbyOtherAudio;
    }
    return EngineStatus::Active;
}

TrayVisualState StatusToTrayState(EngineStatus status) {
    switch (status) {
        case EngineStatus::Active:
            return TrayVisualState::Active;
        case EngineStatus::PausedManual:
            return TrayVisualState::Paused;
        default:
            return TrayVisualState::Standby;
    }
}

bool ShouldAudioBeAudible(EngineStatus status) {
    return status == EngineStatus::Active;
}

bool ShouldKeepStreamOpen(EngineStatus status) {
    return status == EngineStatus::Active ||
           status == EngineStatus::StandbyOtherAudio ||
           status == EngineStatus::ErrorAudioDevice;
}

std::string StatusSummaryText(EngineStatus status, const std::string& deviceName) {
    const std::string dev = deviceName.empty() ? "Unknown device" : deviceName;
    switch (status) {
        case EngineStatus::Active:
            return "Active on " + dev;
        case EngineStatus::StandbyNoDefaultDevice:
            return "Standby: No default output device";
        case EngineStatus::StandbyDeviceNotAllowed:
            return "Standby: " + dev + " not selected";
        case EngineStatus::StandbyOtherAudio:
            return "Standby: Other audio playing";
        case EngineStatus::StandbyMuted:
            return "Standby: Output is muted";
        case EngineStatus::StandbyLockedOrSleep:
            return "Standby: Screen locked or sleeping";
        case EngineStatus::PausedManual:
            return "Paused";
        case EngineStatus::ErrorAudioDevice:
            return "Standby: Audio stream reconnecting";
    }
    return "Standby";
}

} // namespace ak
