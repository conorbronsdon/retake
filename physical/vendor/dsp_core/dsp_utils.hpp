#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace chimerax::dsp {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 6.28318530717958647692;
inline constexpr double kLn2 = 0.693147180559945309417;

[[nodiscard]] inline double flushDenormal(double x) noexcept {
    return (std::abs(x) < 1.0e-24) ? 0.0 : x;
}

[[nodiscard]] inline float flushDenormalF(float x) noexcept {
    return (std::abs(x) < 1.0e-20f) ? 0.0f : x;
}

[[nodiscard]] inline double dbToLinear(double db) noexcept {
    return std::pow(10.0, db * 0.05);
}

[[nodiscard]] inline double midiToHz(int midiNote, double pitchBendSemitones = 0.0) noexcept {
    return 440.0 * std::pow(2.0, (static_cast<double>(midiNote) - 69.0 + pitchBendSemitones) / 12.0);
}

// Sample-rate-invariant 1-pole exponential smoother (tau in seconds)
struct OnePoleSmoother {
    double coeff = 0.0;
    double current = 0.0;
    double target = 0.0;

    void prepare(double sampleRate, double tauSeconds, double initialValue = 0.0) noexcept {
        const double safeSr = std::max(sampleRate, 8000.0);
        const double safeTau = std::max(tauSeconds, 1.0e-4);
        coeff = std::exp(-1.0 / (safeTau * safeSr));
        current = initialValue;
        target = initialValue;
    }

    void setTimeConstant(double sampleRate, double tauSeconds) noexcept {
        const double safeSr = std::max(sampleRate, 8000.0);
        const double safeTau = std::max(tauSeconds, 1.0e-4);
        coeff = std::exp(-1.0 / (safeTau * safeSr));
    }

    void setTarget(double t) noexcept { target = t; }
    void snap(double v) noexcept { current = v; target = v; }

    [[nodiscard]] double next() noexcept {
        current = flushDenormal(coeff * current + (1.0 - coeff) * target);
        return current;
    }
};

// Sample-rate-invariant strictly passive 1-pole DC blocker (default 10 Hz)
// Normalized by PASP passivity gain 0.5 * (1 + R) so |H_dc(e^jw)| <= 1.0 everywhere.
struct DcBlocker {
    double poleR = 0.998;
    double xPrev = 0.0;
    double yPrev = 0.0;

    void prepare(double sampleRate, double cutoffHz = 10.0) noexcept {
        setCutoff(sampleRate, cutoffHz);
        reset();
    }

    void setCutoff(double sampleRate, double cutoffHz = 10.0) noexcept {
        const double safeSr = std::max(sampleRate, 8000.0);
        const double fc = std::clamp(cutoffHz, 0.05, 0.25 * safeSr);
        poleR = std::exp(-kTwoPi * fc / safeSr);
    }

    void reset() noexcept {
        xPrev = 0.0;
        yPrev = 0.0;
    }

    [[nodiscard]] double process(double x) noexcept {
        const double g = 0.5 * (1.0 + poleR);
        const double y = flushDenormal(g * (x - xPrev) + poleR * yPrev);
        xPrev = x;
        yPrev = y;
        return y;
    }

    // Exact phase delay in samples at freqHz (negative = phase lead, so subtract from loop delay: D -= phaseDelaySamples(f, sr))
    [[nodiscard]] double phaseDelaySamples(double freqHz, double sr) const noexcept {
        const double safeSr = std::max(sr, 8000.0);
        const double f = std::clamp(freqHz, 1.0, 0.499 * safeSr);
        const double w = kTwoPi * f / safeSr;
        const double halfW = 0.5 * w;
        const double phaseLead = std::atan2((1.0 - poleR) * std::cos(halfW),
                                            (1.0 + poleR) * std::sin(halfW));
        return -phaseLead / w;
    }
};

// Overflow-proof First-Order Antiderivative Anti-Aliasing (ADAA1) tanh
struct AdaaTanh {
    double xPrev = 0.0;

    void reset() noexcept { xPrev = 0.0; }

    [[nodiscard]] static inline double f1(double x) noexcept {
        const double ax = std::abs(x);
        return ax + std::log1p(std::exp(-2.0 * ax)) - kLn2;
    }

    [[nodiscard]] double process(double x) noexcept {
        const double dx = x - xPrev;
        double y = 0.0;
        if (std::abs(dx) > 1.0e-6) {
            y = (f1(x) - f1(xPrev)) / dx;
        } else {
            y = std::tanh(0.5 * (x + xPrev));
        }
        xPrev = x;
        return y;
    }
};

// Deterministic xorshift64* PRNG (zero global state, re-seeded on reset())
struct XorShift64 {
    uint64_t state = 0x9E3779B97F4A7C15ULL;

    void seed(uint64_t s) noexcept {
        state = (s == 0ULL) ? 0x9E3779B97F4A7C15ULL : s;
    }

    [[nodiscard]] uint64_t nextU64() noexcept {
        uint64_t x = state;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        state = x;
        return x * 2685821657736338717ULL;
    }

    // Uniform in [-1.0, +1.0]
    [[nodiscard]] double nextBipolar() noexcept {
        const uint32_t top = static_cast<uint32_t>(nextU64() >> 40);
        return (static_cast<double>(top) * (1.0 / 8388608.0)) - 1.0;
    }

    // Uniform in [0.0, 1.0)
    [[nodiscard]] double nextUnipolar() noexcept {
        const uint32_t top = static_cast<uint32_t>(nextU64() >> 40);
        return static_cast<double>(top) * (1.0 / 16777216.0);
    }

    // Fast bounded bell-curve (Irwin-Hall 4-sum, zero log/sin, mean 0, std ~0.58, range [-2, +2])
    [[nodiscard]] double nextGaussian() noexcept {
        return 0.5 * (nextBipolar() + nextBipolar() + nextBipolar() + nextBipolar());
    }
};

// Sample-rate-invariant Ornstein-Uhlenbeck (1/f mean-reverting) continuous stochastic walk.
// Variance stays invariant across 44.1k..384k (1x/2x/4x OS) and never drifts away from 0.
struct OuDrift {
    double state = 0.0;
    double alpha = 0.999;
    double sigma = 0.04;

    void prepare(double sampleRate, double cutoffHz) noexcept {
        const double safeSr = std::max(sampleRate, 8000.0);
        const double fc = std::clamp(cutoffHz, 0.05, 0.25 * safeSr);
        alpha = std::exp(-kTwoPi * fc / safeSr);
        sigma = std::sqrt(std::max(0.0, 1.0 - alpha * alpha));
    }

    void reset(double initialVal = 0.0) noexcept {
        state = initialVal;
    }

    // Advances one sample with white noise in [-1, +1] (std ~0.577) -> output roughly in [-1.5, +1.5]
    [[nodiscard]] double next(double whiteBipolar) noexcept {
        state = flushDenormal(alpha * state + sigma * whiteBipolar * 1.45);
        return std::clamp(state, -2.0, 2.0);
    }
};

} // namespace chimerax::dsp
