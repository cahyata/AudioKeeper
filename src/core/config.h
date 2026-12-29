#pragma once

#include "core/dsp.h"

#include <filesystem>
#include <string>
#include <vector>

namespace ak {

enum class PlaybackMode : int {
    Continuous = 0,
    SmartOnSilence = 1
};

struct DeviceEntry {
    std::string id;
    std::string name;
};

struct AppConfig {
    bool enabled = true;
    Waveform waveform = Waveform::Sine;
    double frequencyHz = 50.0;
    double amplitudeDbfs = -48.0;
    bool allowHighGain = false;
    PlaybackMode mode = PlaybackMode::Continuous;
    int smartHoldMs = 200;
    double smartThresholdDbfs = -70.0;
    bool pauseWhenMuted = true;
    bool pauseOnLockOrSleep = true;
    std::vector<DeviceEntry> allowedDevices;
};

std::string SerializeConfig(const AppConfig& cfg);
AppConfig DeserializeConfig(const std::string& text);

std::filesystem::path ResolveConfigPath(
    const std::filesystem::path& exeDir,
    const std::filesystem::path& appDataDir,
    bool* isPortableOut = nullptr);

bool LoadConfigFile(const std::filesystem::path& path, AppConfig& outCfg, bool* existedOut = nullptr);
bool SaveConfigFile(const std::filesystem::path& path, const AppConfig& cfg);

} // namespace ak
