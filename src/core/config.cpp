#include "core/config.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>

namespace ak {

namespace {

std::string Trim(std::string s) {
    auto notSpace = [](unsigned char c) { return c != ' ' && c != '\t' && c != '\r' && c != '\n'; };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

std::string SanitizeValue(std::string s) {
    for (char& c : s) {
        if (c == '\r' || c == '\n') {
            c = ' ';
        }
    }
    return s;
}

bool ParseBool(const std::string& v, bool fallback) {
    if (v == "1" || v == "true" || v == "True" || v == "TRUE" || v == "yes") {
        return true;
    }
    if (v == "0" || v == "false" || v == "False" || v == "FALSE" || v == "no") {
        return false;
    }
    return fallback;
}

int ParseInt(const std::string& v, int fallback) {
    int out = fallback;
    const auto res = std::from_chars(v.data(), v.data() + v.size(), out);
    if (res.ec != std::errc{}) {
        return fallback;
    }
    return out;
}

double ParseDouble(const std::string& v, double fallback) {
    try {
        size_t idx = 0;
        const double val = std::stod(v, &idx);
        if (idx == 0 || !std::isfinite(val)) {
            return fallback;
        }
        return val;
    } catch (...) {
        return fallback;
    }
}

const char* WaveformToString(Waveform w) {
    switch (w) {
        case Waveform::Sine: return "sine";
        case Waveform::PinkNoise: return "pink";
        case Waveform::WhiteNoise: return "white";
    }
    return "sine";
}

Waveform StringToWaveform(const std::string& s) {
    if (s == "pink" || s == "1") return Waveform::PinkNoise;
    if (s == "white" || s == "2") return Waveform::WhiteNoise;
    return Waveform::Sine;
}

const char* ModeToString(PlaybackMode m) {
    return m == PlaybackMode::SmartOnSilence ? "smart" : "continuous";
}

PlaybackMode StringToMode(const std::string& s) {
    if (s == "smart" || s == "1") return PlaybackMode::SmartOnSilence;
    return PlaybackMode::Continuous;
}

bool IsDirectoryWritable(const std::filesystem::path& dir) {
    std::error_code ec;
    if (dir.empty() || !std::filesystem::exists(dir, ec)) {
        return false;
    }
    const auto probe = dir / ".audiokeeper_write_probe.tmp";
    {
        std::ofstream f(probe, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) {
            return false;
        }
        f << "ok";
        if (!f.good()) {
            f.close();
            std::filesystem::remove(probe, ec);
            return false;
        }
    }
    std::filesystem::remove(probe, ec);
    return true;
}

} // namespace

std::string SerializeConfig(const AppConfig& cfg) {
    std::ostringstream oss;
    oss << std::fixed;
    oss << "# AudioKeeper configuration (UTF-8)\n";
    oss << "# Set allow_high_gain=1 to unlock amplitude up to -3.0 dBFS (default max -12.0 dBFS)\n\n";
    oss << "[AudioKeeper]\n";
    oss << "enabled=" << (cfg.enabled ? 1 : 0) << "\n";
    oss << "waveform=" << WaveformToString(cfg.waveform) << "\n";
    oss << "frequency_hz=" << std::setprecision(2) << ClampFrequencyHz(cfg.frequencyHz) << "\n";
    oss << "amplitude_dbfs=" << std::setprecision(2) << ClampDbfs(cfg.amplitudeDbfs, cfg.allowHighGain) << "\n";
    oss << "allow_high_gain=" << (cfg.allowHighGain ? 1 : 0) << "\n";
    oss << "mode=" << ModeToString(cfg.mode) << "\n";
    oss << "smart_hold_ms=" << std::clamp(cfg.smartHoldMs, 0, 5000) << "\n";
    oss << "smart_threshold_dbfs=" << std::setprecision(1) << std::clamp(cfg.smartThresholdDbfs, -96.0, -20.0) << "\n";
    oss << "pause_when_muted=" << (cfg.pauseWhenMuted ? 1 : 0) << "\n";
    oss << "pause_on_lock_or_sleep=" << (cfg.pauseOnLockOrSleep ? 1 : 0) << "\n\n";

    oss << "[AllowedDevices]\n";
    oss << "count=" << cfg.allowedDevices.size() << "\n";
    for (size_t i = 0; i < cfg.allowedDevices.size(); ++i) {
        oss << "device_" << i << "_id=" << SanitizeValue(cfg.allowedDevices[i].id) << "\n";
        oss << "device_" << i << "_name=" << SanitizeValue(cfg.allowedDevices[i].name) << "\n";
    }
    return oss.str();
}

AppConfig DeserializeConfig(const std::string& text) {
    AppConfig cfg;
    std::string section;
    std::map<std::string, std::string> mainVals;
    std::map<std::string, std::string> devVals;

    std::istringstream iss(text);
    std::string line;
    bool firstLine = true;
    while (std::getline(iss, line)) {
        if (firstLine) {
            firstLine = false;
            if (line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
        }
        const std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') {
            continue;
        }
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            section = Trim(trimmed.substr(1, trimmed.size() - 2));
            continue;
        }
        const size_t eq = trimmed.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = Trim(trimmed.substr(0, eq));
        const std::string val = Trim(trimmed.substr(eq + 1));
        if (section == "AllowedDevices") {
            devVals[key] = val;
        } else {
            mainVals[key] = val;
        }
    }

    if (auto it = mainVals.find("allow_high_gain"); it != mainVals.end()) {
        cfg.allowHighGain = ParseBool(it->second, cfg.allowHighGain);
    }
    if (auto it = mainVals.find("enabled"); it != mainVals.end()) {
        cfg.enabled = ParseBool(it->second, cfg.enabled);
    }
    if (auto it = mainVals.find("waveform"); it != mainVals.end()) {
        cfg.waveform = StringToWaveform(it->second);
    }
    if (auto it = mainVals.find("frequency_hz"); it != mainVals.end()) {
        cfg.frequencyHz = ClampFrequencyHz(ParseDouble(it->second, cfg.frequencyHz));
    }
    if (auto it = mainVals.find("amplitude_dbfs"); it != mainVals.end()) {
        cfg.amplitudeDbfs = ClampDbfs(ParseDouble(it->second, cfg.amplitudeDbfs), cfg.allowHighGain);
    }
    if (auto it = mainVals.find("mode"); it != mainVals.end()) {
        cfg.mode = StringToMode(it->second);
    }
    if (auto it = mainVals.find("smart_hold_ms"); it != mainVals.end()) {
        cfg.smartHoldMs = std::clamp(ParseInt(it->second, cfg.smartHoldMs), 0, 5000);
    }
    if (auto it = mainVals.find("smart_threshold_dbfs"); it != mainVals.end()) {
        cfg.smartThresholdDbfs = std::clamp(ParseDouble(it->second, cfg.smartThresholdDbfs), -96.0, -20.0);
    }
    if (auto it = mainVals.find("pause_when_muted"); it != mainVals.end()) {
        cfg.pauseWhenMuted = ParseBool(it->second, cfg.pauseWhenMuted);
    }
    if (auto it = mainVals.find("pause_on_lock_or_sleep"); it != mainVals.end()) {
        cfg.pauseOnLockOrSleep = ParseBool(it->second, cfg.pauseOnLockOrSleep);
    }

    const int count = devVals.count("count") ? std::clamp(ParseInt(devVals["count"], 0), 0, 256) : 0;
    cfg.allowedDevices.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        const std::string idKey = "device_" + std::to_string(i) + "_id";
        const std::string nameKey = "device_" + std::to_string(i) + "_name";
        DeviceEntry entry;
        if (auto it = devVals.find(idKey); it != devVals.end()) {
            entry.id = it->second;
        }
        if (auto it = devVals.find(nameKey); it != devVals.end()) {
            entry.name = it->second;
        }
        if (!entry.id.empty() || !entry.name.empty()) {
            cfg.allowedDevices.push_back(std::move(entry));
        }
    }

    return cfg;
}

std::filesystem::path ResolveConfigPath(
    const std::filesystem::path& exeDir,
    const std::filesystem::path& appDataDir,
    bool* isPortableOut) {
    const auto portablePath = exeDir / "audiokeeper.ini";
    std::error_code ec;
    if (!exeDir.empty() && (std::filesystem::exists(portablePath, ec) || IsDirectoryWritable(exeDir))) {
        if (isPortableOut) *isPortableOut = true;
        return portablePath;
    }
    if (isPortableOut) *isPortableOut = false;
    return appDataDir / "AudioKeeper" / "config.ini";
}

bool LoadConfigFile(const std::filesystem::path& path, AppConfig& outCfg, bool* existedOut) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        if (existedOut) *existedOut = false;
        outCfg = AppConfig{};
        return true;
    }
    if (existedOut) *existedOut = true;
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    outCfg = DeserializeConfig(ss.str());
    return true;
}

bool SaveConfigFile(const std::filesystem::path& path, const AppConfig& cfg) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const auto tmpPath = path.parent_path() / (path.filename().string() + ".tmp");
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        const std::string data = SerializeConfig(cfg);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        if (!out.good()) {
            out.close();
            std::filesystem::remove(tmpPath, ec);
            return false;
        }
    }
    std::filesystem::rename(tmpPath, path, ec);
    if (ec) {
        // Windows rename fails if destination already exists on some toolchains; replace via copy + remove.
        ec.clear();
        std::filesystem::copy_file(tmpPath, path, std::filesystem::copy_options::overwrite_existing, ec);
        const bool copied = !ec;
        std::error_code removeEc;
        std::filesystem::remove(tmpPath, removeEc);
        return copied;
    }
    return true;
}

} // namespace ak
