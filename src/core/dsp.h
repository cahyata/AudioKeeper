#pragma once

#include <cstddef>
#include <cstdint>

namespace ak {

enum class Waveform : int {
    Sine = 0,
    PinkNoise = 1,
    WhiteNoise = 2
};

inline constexpr double kMinFrequencyHz = 1.0;
inline constexpr double kMaxFrequencyHz = 22000.0;
inline constexpr double kMinDbfs = -90.0;
inline constexpr double kDefaultMaxDbfs = -12.0;
inline constexpr double kUnlockedMaxDbfs = -3.0;
inline constexpr double kRampDurationSec = 0.025;

double ClampFrequencyHz(double hz, uint32_t sampleRate = 48000);
double ClampDbfs(double dbfs, bool allowHighGain);
double DbfsToLinear(double dbfs);
double LinearToDbfs(double linear);

class SignalGenerator {
public:
    explicit SignalGenerator(uint32_t sampleRate = 48000);

    void Configure(uint32_t sampleRate);
    void SetParameters(Waveform waveform, double frequencyHz, double targetGainLinear);
    void Reset();

    void RenderFloat32(float* out, size_t frames, uint32_t channels);
    void RenderInt16(int16_t* out, size_t frames, uint32_t channels);

    double CurrentGain() const noexcept { return currentGain_; }
    double TargetGain() const noexcept { return targetGain_; }
    bool IsSilent() const noexcept { return currentGain_ < 1e-7 && targetGain_ < 1e-7; }

private:
    double NextSample();
    double NextWhite();
    double NextPink();
    double AdvanceGain();

    uint32_t sampleRate_ = 48000;
    Waveform waveform_ = Waveform::Sine;

    double phase_ = 0.0;
    double currentFreqHz_ = 50.0;
    double targetFreqHz_ = 50.0;
    double freqSmoothCoeff_ = 0.005;

    double currentGain_ = 0.0;
    double rampStartGain_ = 0.0;
    double targetGain_ = 0.0;
    uint32_t rampSamplesTotal_ = 1200;
    uint32_t rampSamplesDone_ = 1200;

    uint64_t rngState_ = 0x9E3779B97F4A7C15ULL;
    double b0_ = 0.0;
    double b1_ = 0.0;
    double b2_ = 0.0;
    double b3_ = 0.0;
    double b4_ = 0.0;
    double b5_ = 0.0;
    double b6_ = 0.0;
};

} // namespace ak
