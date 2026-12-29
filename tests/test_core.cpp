#include "core/config.h"
#include "core/dsp.h"
#include "core/state_machine.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <vector>

namespace {

int gFailures = 0;

void Check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] Line " << line << ": " << expr << "\n";
        ++gFailures;
    }
}

#define AK_CHECK(x) Check((x), #x, __LINE__)

void TestDbfsAndClamping() {
    AK_CHECK(std::abs(ak::DbfsToLinear(0.0) - 1.0) < 1e-9);
    AK_CHECK(std::abs(ak::DbfsToLinear(-20.0) - 0.1) < 1e-9);
    AK_CHECK(std::abs(ak::DbfsToLinear(-60.0) - 0.001) < 1e-9);
    AK_CHECK(ak::DbfsToLinear(-120.0) == 0.0);

    AK_CHECK(ak::ClampDbfs(-5.0, false) == -12.0);
    AK_CHECK(ak::ClampDbfs(-5.0, true) == -5.0);
    AK_CHECK(ak::ClampDbfs(0.0, true) == -3.0);
    AK_CHECK(ak::ClampDbfs(-120.0, false) == -90.0);

    AK_CHECK(ak::ClampFrequencyHz(0.1, 48000) == 1.0);
    AK_CHECK(ak::ClampFrequencyHz(25000.0, 48000) <= 48000 * 0.45);
    AK_CHECK(ak::ClampFrequencyHz(25000.0, 44100) <= 44100 * 0.45);
}

void TestSineGeneratorAndRamp() {
    constexpr uint32_t kRate = 48000;
    ak::SignalGenerator gen(kRate);
    const double gain = ak::DbfsToLinear(-20.0); // 0.1
    gen.SetParameters(ak::Waveform::Sine, 1000.0, gain);

    // Render 0.1s stereo -> first 25 ms ramps up smoothly, rest is steady 1 kHz sine
    constexpr size_t kFrames = 4800;
    std::vector<float> buf(kFrames * 2, 0.0f);
    gen.RenderFloat32(buf.data(), kFrames, 2);

    // Verify L == R and no NaN/Inf
    double peak = 0.0;
    for (size_t i = 0; i < kFrames; ++i) {
        AK_CHECK(std::isfinite(buf[i * 2]));
        AK_CHECK(buf[i * 2] == buf[i * 2 + 1]);
        peak = std::max(peak, static_cast<double>(std::abs(buf[i * 2])));
    }
    AK_CHECK(std::abs(peak - gain) < 0.002);

    // Count upward zero crossings in steady tail (frames 2400..4800 = 0.05s -> expect ~50 cycles)
    int crossings = 0;
    for (size_t i = 2401; i < kFrames; ++i) {
        if (buf[(i - 1) * 2] <= 0.0f && buf[i * 2] > 0.0f) {
            ++crossings;
        }
    }
    AK_CHECK(crossings >= 49 && crossings <= 51);

    // Smooth fade to zero
    gen.SetParameters(ak::Waveform::Sine, 1000.0, 0.0);
    std::vector<float> fadeBuf(2000 * 2, 0.0f);
    gen.RenderFloat32(fadeBuf.data(), 2000, 2);
    AK_CHECK(gen.IsSilent());
    AK_CHECK(std::abs(fadeBuf.back()) < 1e-6f);
}

void TestNoiseGenerators() {
    constexpr uint32_t kRate = 48000;
    constexpr size_t kFrames = 12000;
    const double gain = ak::DbfsToLinear(-20.0);

    for (ak::Waveform wf : {ak::Waveform::WhiteNoise, ak::Waveform::PinkNoise}) {
        ak::SignalGenerator gen(kRate);
        gen.SetParameters(wf, 50.0, gain);
        std::vector<float> buf(kFrames, 0.0f);
        gen.RenderFloat32(buf.data(), kFrames, 1);

        double sum = 0.0;
        double sumSq = 0.0;
        double peak = 0.0;
        for (size_t i = 2000; i < kFrames; ++i) {
            const double v = buf[i];
            AK_CHECK(std::isfinite(v));
            sum += v;
            sumSq += v * v;
            peak = std::max(peak, std::abs(v));
        }
        const double n = static_cast<double>(kFrames - 2000);
        const double mean = sum / n;
        const double rms = std::sqrt(sumSq / n);
        AK_CHECK(peak <= gain + 1e-5);
        AK_CHECK(rms > gain * 0.05);
        AK_CHECK(std::abs(mean) < gain * 0.15);
    }
}

void TestConfigRoundTripAndFileIO() {
    ak::AppConfig cfg;
    cfg.enabled = false;
    cfg.waveform = ak::Waveform::PinkNoise;
    cfg.frequencyHz = 19000.0;
    cfg.allowHighGain = true;
    cfg.amplitudeDbfs = -6.5;
    cfg.mode = ak::PlaybackMode::SmartOnSilence;
    cfg.smartHoldMs = 350;
    cfg.smartThresholdDbfs = -65.0;
    cfg.pauseWhenMuted = false;
    cfg.pauseOnLockOrSleep = true;
    cfg.allowedDevices = {
        {"{0.0.0.00000000}.{11111111-2222-3333-4444-555555555555}", "Speakers (Realtek Audio)"},
        {"{0.0.0.00000000}.{aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee}", "USB DAC = Studio"}
    };

    const std::string ini = ak::SerializeConfig(cfg);
    const ak::AppConfig parsed = ak::DeserializeConfig(ini);

    AK_CHECK(parsed.enabled == cfg.enabled);
    AK_CHECK(parsed.waveform == cfg.waveform);
    AK_CHECK(std::abs(parsed.frequencyHz - 19000.0) < 0.01);
    AK_CHECK(parsed.allowHighGain == true);
    AK_CHECK(std::abs(parsed.amplitudeDbfs - (-6.5)) < 0.01);
    AK_CHECK(parsed.mode == ak::PlaybackMode::SmartOnSilence);
    AK_CHECK(parsed.smartHoldMs == 350);
    AK_CHECK(std::abs(parsed.smartThresholdDbfs - (-65.0)) < 0.1);
    AK_CHECK(parsed.pauseWhenMuted == false);
    AK_CHECK(parsed.pauseOnLockOrSleep == true);
    AK_CHECK(parsed.allowedDevices.size() == 2);
    AK_CHECK(parsed.allowedDevices[1].name == "USB DAC = Studio");

    // Verify safety cap enforcement when allow_high_gain=0
    const ak::AppConfig clamped = ak::DeserializeConfig("[AudioKeeper]\nallow_high_gain=0\namplitude_dbfs=-2.0\n");
    AK_CHECK(std::abs(clamped.amplitudeDbfs - (-12.0)) < 0.01);

    // File save/load test in temp dir
    const auto tempDir = std::filesystem::temp_directory_path() / "audiokeeper_test_tmp";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const auto cfgPath = tempDir / "audiokeeper.ini";
    AK_CHECK(ak::SaveConfigFile(cfgPath, cfg));
    ak::AppConfig loaded;
    bool existed = false;
    AK_CHECK(ak::LoadConfigFile(cfgPath, loaded, &existed));
    AK_CHECK(existed);
    AK_CHECK(loaded.allowedDevices.size() == 2);
    std::filesystem::remove_all(tempDir, ec);
}

void TestStateMachineAndMatching() {
    ak::AppConfig cfg;
    cfg.enabled = true;
    cfg.mode = ak::PlaybackMode::SmartOnSilence;
    cfg.pauseWhenMuted = true;
    cfg.pauseOnLockOrSleep = true;
    cfg.allowedDevices = {{"id-1", "Desk Speakers"}};

    ak::RuntimeSignals sig;
    sig.hasDefaultDevice = true;
    sig.defaultDeviceId = "id-1";
    sig.defaultDeviceName = "Desk Speakers";

    AK_CHECK(ak::EvaluatePlaybackState(cfg, sig) == ak::EngineStatus::Active);
    AK_CHECK(ak::ShouldAudioBeAudible(ak::EngineStatus::Active));
    AK_CHECK(ak::ShouldKeepStreamOpen(ak::EngineStatus::Active));

    // FriendlyName fallback when ID changes
    sig.defaultDeviceId = "id-changed";
    AK_CHECK(ak::IsDeviceAllowed(cfg, sig.defaultDeviceId, sig.defaultDeviceName));
    AK_CHECK(ak::EvaluatePlaybackState(cfg, sig) == ak::EngineStatus::Active);

    // Other audio playing in Smart mode -> StandbyOtherAudio, keep stream open at 0 gain
    sig.otherAudioPlaying = true;
    AK_CHECK(ak::EvaluatePlaybackState(cfg, sig) == ak::EngineStatus::StandbyOtherAudio);
    AK_CHECK(!ak::ShouldAudioBeAudible(ak::EngineStatus::StandbyOtherAudio));
    AK_CHECK(ak::ShouldKeepStreamOpen(ak::EngineStatus::StandbyOtherAudio));

    // Continuous mode ignores other audio
    cfg.mode = ak::PlaybackMode::Continuous;
    AK_CHECK(ak::EvaluatePlaybackState(cfg, sig) == ak::EngineStatus::Active);

    // Audio device error keeps retry loop open while remaining silent
    sig.audioEngineError = true;
    AK_CHECK(ak::EvaluatePlaybackState(cfg, sig) == ak::EngineStatus::ErrorAudioDevice);
    AK_CHECK(!ak::ShouldAudioBeAudible(ak::EngineStatus::ErrorAudioDevice));
    AK_CHECK(ak::ShouldKeepStreamOpen(ak::EngineStatus::ErrorAudioDevice));
    sig.audioEngineError = false;

    // Muted
    sig.endpointMuted = true;
    AK_CHECK(ak::EvaluatePlaybackState(cfg, sig) == ak::EngineStatus::StandbyMuted);
    AK_CHECK(!ak::ShouldKeepStreamOpen(ak::EngineStatus::StandbyMuted));

    // Lock screen overrides mute
    sig.systemLockedOrSleeping = true;
    AK_CHECK(ak::EvaluatePlaybackState(cfg, sig) == ak::EngineStatus::StandbyLockedOrSleep);

    // Manual pause overrides everything
    cfg.enabled = false;
    AK_CHECK(ak::EvaluatePlaybackState(cfg, sig) == ak::EngineStatus::PausedManual);
    AK_CHECK(ak::StatusToTrayState(ak::EngineStatus::PausedManual) == ak::TrayVisualState::Paused);

    // Unlisted device
    cfg.enabled = true;
    sig.systemLockedOrSleeping = false;
    sig.endpointMuted = false;
    sig.defaultDeviceId = "id-headphones";
    sig.defaultDeviceName = "Headphones";
    AK_CHECK(ak::EvaluatePlaybackState(cfg, sig) == ak::EngineStatus::StandbyDeviceNotAllowed);
    AK_CHECK(ak::StatusToTrayState(ak::EngineStatus::StandbyDeviceNotAllowed) == ak::TrayVisualState::Standby);
}

} // namespace

int main() {
    TestDbfsAndClamping();
    TestSineGeneratorAndRamp();
    TestNoiseGenerators();
    TestConfigRoundTripAndFileIO();
    TestStateMachineAndMatching();

    if (gFailures == 0) {
        std::cout << "All AudioKeeper core unit tests passed.\n";
        return 0;
    }
    std::cerr << gFailures << " test assertion(s) failed.\n";
    return 1;
}
