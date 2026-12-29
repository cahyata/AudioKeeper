#include "core/dsp.h"

#include <algorithm>
#include <cmath>

namespace ak {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;
} // namespace

double ClampFrequencyHz(double hz, uint32_t sampleRate) {
    const double nyquistSafe = sampleRate > 0 ? static_cast<double>(sampleRate) * 0.45 : kMaxFrequencyHz;
    const double upper = std::min(kMaxFrequencyHz, std::max(kMinFrequencyHz, nyquistSafe));
    if (!std::isfinite(hz)) {
        return 50.0;
    }
    return std::clamp(hz, kMinFrequencyHz, upper);
}

double ClampDbfs(double dbfs, bool allowHighGain) {
    if (!std::isfinite(dbfs)) {
        return -48.0;
    }
    const double maxDb = allowHighGain ? kUnlockedMaxDbfs : kDefaultMaxDbfs;
    return std::clamp(dbfs, kMinDbfs, maxDb);
}

double DbfsToLinear(double dbfs) {
    if (!std::isfinite(dbfs) || dbfs <= -120.0) {
        return 0.0;
    }
    return std::pow(10.0, dbfs / 20.0);
}

double LinearToDbfs(double linear) {
    if (!std::isfinite(linear) || linear <= 1e-6) {
        return -120.0;
    }
    return 20.0 * std::log10(linear);
}

SignalGenerator::SignalGenerator(uint32_t sampleRate) {
    Configure(sampleRate);
}

void SignalGenerator::Configure(uint32_t sampleRate) {
    sampleRate_ = sampleRate >= 8000 ? sampleRate : 48000;
    targetFreqHz_ = ClampFrequencyHz(targetFreqHz_, sampleRate_);
    currentFreqHz_ = ClampFrequencyHz(currentFreqHz_, sampleRate_);
    rampSamplesTotal_ = std::max<uint32_t>(1, static_cast<uint32_t>(std::round(sampleRate_ * kRampDurationSec)));
    rampSamplesDone_ = rampSamplesTotal_;
    // ~15 ms exponential time constant for glitch-free frequency sweeps
    freqSmoothCoeff_ = 1.0 - std::exp(-1.0 / (static_cast<double>(sampleRate_) * 0.015));
}

void SignalGenerator::SetParameters(Waveform waveform, double frequencyHz, double targetGainLinear) {
    waveform_ = waveform;
    targetFreqHz_ = ClampFrequencyHz(frequencyHz, sampleRate_);

    const double clampedGain = std::isfinite(targetGainLinear)
        ? std::clamp(targetGainLinear, 0.0, 1.0)
        : 0.0;

    if (std::abs(clampedGain - targetGain_) > 1e-9) {
        rampStartGain_ = currentGain_;
        targetGain_ = clampedGain;
        rampSamplesDone_ = 0;
    }
}

void SignalGenerator::Reset() {
    phase_ = 0.0;
    currentFreqHz_ = targetFreqHz_;
    currentGain_ = 0.0;
    rampStartGain_ = 0.0;
    targetGain_ = 0.0;
    rampSamplesDone_ = rampSamplesTotal_;
    b0_ = b1_ = b2_ = b3_ = b4_ = b5_ = b6_ = 0.0;
}

double SignalGenerator::NextWhite() {
    // xorshift64* PRNG
    uint64_t x = rngState_;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rngState_ = x;
    const uint64_t mixed = x * 2685821657736338717ULL;
    // Map top 53 bits to [-1.0, 1.0]
    const double unit = static_cast<double>(mixed >> 11) * (1.0 / 9007199254740992.0);
    return unit * 2.0 - 1.0;
}

double SignalGenerator::NextPink() {
    // Paul Kellet's refined 7-pole pink noise filter
    const double white = NextWhite();
    b0_ = 0.99886 * b0_ + white * 0.0555179;
    b1_ = 0.99332 * b1_ + white * 0.0750759;
    b2_ = 0.96900 * b2_ + white * 0.1538520;
    b3_ = 0.86650 * b3_ + white * 0.3104856;
    b4_ = 0.55000 * b4_ + white * 0.5329522;
    b5_ = -0.7616 * b5_ - white * 0.0168980;
    const double pink = (b0_ + b1_ + b2_ + b3_ + b4_ + b5_ + b6_ + white * 0.5362) * 0.11;
    b6_ = white * 0.115926;
    return std::clamp(pink, -1.0, 1.0);
}

double SignalGenerator::AdvanceGain() {
    if (rampSamplesDone_ < rampSamplesTotal_) {
        ++rampSamplesDone_;
        const double t = static_cast<double>(rampSamplesDone_) / static_cast<double>(rampSamplesTotal_);
        // Raised cosine envelope: C1 continuous at endpoints (zero clicks)
        const double smooth = 0.5 - 0.5 * std::cos(kPi * t);
        currentGain_ = rampStartGain_ + (targetGain_ - rampStartGain_) * smooth;
        if (rampSamplesDone_ >= rampSamplesTotal_) {
            currentGain_ = targetGain_;
        }
    } else {
        currentGain_ = targetGain_;
    }
    return currentGain_;
}

double SignalGenerator::NextSample() {
    const double gain = AdvanceGain();

    double raw = 0.0;
    switch (waveform_) {
        case Waveform::Sine: {
            currentFreqHz_ += (targetFreqHz_ - currentFreqHz_) * freqSmoothCoeff_;
            raw = std::sin(kTwoPi * phase_);
            phase_ += currentFreqHz_ / static_cast<double>(sampleRate_);
            if (phase_ >= 1.0) {
                phase_ -= std::floor(phase_);
            }
            break;
        }
        case Waveform::PinkNoise:
            raw = NextPink();
            break;
        case Waveform::WhiteNoise:
            raw = NextWhite();
            break;
    }

    return raw * gain;
}

void SignalGenerator::RenderFloat32(float* out, size_t frames, uint32_t channels) {
    if (!out || frames == 0 || channels == 0) {
        return;
    }
    for (size_t i = 0; i < frames; ++i) {
        const float sample = static_cast<float>(NextSample());
        const size_t base = i * channels;
        for (uint32_t ch = 0; ch < channels; ++ch) {
            out[base + ch] = sample;
        }
    }
}

void SignalGenerator::RenderInt16(int16_t* out, size_t frames, uint32_t channels) {
    if (!out || frames == 0 || channels == 0) {
        return;
    }
    for (size_t i = 0; i < frames; ++i) {
        const double s = std::clamp(NextSample(), -1.0, 1.0);
        const int16_t sample = static_cast<int16_t>(std::lrint(s * 32767.0));
        const size_t base = i * channels;
        for (uint32_t ch = 0; ch < channels; ++ch) {
            out[base + ch] = sample;
        }
    }
}

} // namespace ak
