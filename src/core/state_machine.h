#pragma once

#include "core/config.h"

#include <string>

namespace ak {

enum class EngineStatus : int {
    Active = 0,
    StandbyNoDefaultDevice,
    StandbyDeviceNotAllowed,
    StandbyOtherAudio,
    StandbyMuted,
    StandbyLockedOrSleep,
    PausedManual,
    ErrorAudioDevice
};

enum class TrayVisualState : int {
    Active = 0,
    Standby = 1,
    Paused = 2
};

struct RuntimeSignals {
    bool hasDefaultDevice = false;
    std::string defaultDeviceId;
    std::string defaultDeviceName;
    bool endpointMuted = false;
    bool systemLockedOrSleeping = false;
    bool otherAudioPlaying = false;
    bool audioEngineError = false;
};

bool IsDeviceAllowed(
    const AppConfig& cfg,
    const std::string& deviceId,
    const std::string& deviceName);

EngineStatus EvaluatePlaybackState(const AppConfig& cfg, const RuntimeSignals& signals);
TrayVisualState StatusToTrayState(EngineStatus status);
bool ShouldAudioBeAudible(EngineStatus status);
bool ShouldKeepStreamOpen(EngineStatus status);
std::string StatusSummaryText(EngineStatus status, const std::string& deviceName);

} // namespace ak
