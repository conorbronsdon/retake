#pragma once
#include "dsp_utils.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace chimerax::dsp {

enum class ModDest : int {
    Off = 0,
    ExciterX,
    ExciterY,
    Force,
    Tone,
    ResonatorX,
    ResonatorY,
    Stiffness,
    Damping,
    Coupling,
    CavitySize,
    WallMaterial,
    MicX,
    MicY,
    Pitch,
    Count
};

enum class LfoShape : int {
    Sine = 0,
    Triangle,
    SmoothDrift,
    SawOrSH,
    Count
};

struct ModSlotParams {
    int dest = 0;        // ModDest
    double amount = 0.0; // [-1.0, +1.0]
    double paramA = 0.3; // LFO: rate norm [0..1], Env: attack norm, Follower: gain norm
    double paramB = 0.0; // LFO: shape [0..3],     Env: decay norm,  Follower: release norm
};

struct ModOutputs {
    std::array<double, static_cast<size_t>(ModDest::Count)> offsets{};
    std::array<float, 4> sourceValues{}; // Live telemetry for UI meters
};

// Pure Zone 1 C++20 Modulation Engine (2 LFOs + 1 AD Mod Envelope + 1 Audio Env Follower)
// Sample-rate invariant, deterministic on reset(), zero allocations.
struct ModMatrix {
    double sampleRate = 48000.0;

    // LFO 1 & LFO 2 state
    std::array<double, 2> lfoPhase{};
    std::array<double, 2> lfoShCurrent{};
    std::array<double, 2> lfoShTarget{};
    std::array<double, 2> lfoDriftSmooth{};
    std::array<XorShift64, 2> rng{};

    // AD Mod Envelope (triggered on Note-On)
    double envVal = 0.0;
    bool envAttacking = false;

    // Audio Energy Envelope Follower
    double followVal = 0.0;

    void prepare(double sr) noexcept {
        sampleRate = std::max(sr, 8000.0);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = std::max(sr, 8000.0);
    }

    void reset() noexcept {
        for (int i = 0; i < 2; ++i) {
            const size_t idx = static_cast<size_t>(i);
            lfoPhase[idx] = (i == 0) ? 0.0 : 0.25; // 90 deg quadrature offset for natural circular orbits!
            rng[idx].seed(0xC0FFEE01ULL + static_cast<uint64_t>(i) * 104729ULL);
            lfoShCurrent[idx] = rng[idx].nextBipolar();
            lfoShTarget[idx] = rng[idx].nextBipolar();
            lfoDriftSmooth[idx] = 0.0;
        }
        envVal = 0.0;
        envAttacking = false;
        followVal = 0.0;
    }

    void triggerNoteOn() noexcept {
        envAttacking = true;
    }

    [[nodiscard]] double stepLfo(int idxInt, double rateNorm, int shapeInt) noexcept {
        const size_t idx = static_cast<size_t>(idxInt);
        // Exponential rate: 0.04 Hz to 10.0 Hz
        const double rateHz = 0.04 * std::pow(250.0, std::clamp(rateNorm, 0.0, 1.0));
        const double inc = rateHz / sampleRate;
        lfoPhase[idx] += inc;
        if (lfoPhase[idx] >= 1.0) {
            lfoPhase[idx] -= 1.0;
            lfoShCurrent[idx] = lfoShTarget[idx];
            lfoShTarget[idx] = rng[idx].nextBipolar();
        }
        const double ph = lfoPhase[idx];
        const auto shape = static_cast<LfoShape>(std::clamp(shapeInt, 0, static_cast<int>(LfoShape::Count) - 1));

        switch (shape) {
            case LfoShape::Sine:
                return std::sin(kTwoPi * ph);
            case LfoShape::Triangle:
                return 1.0 - 4.0 * std::abs(ph - 0.5);
            case LfoShape::SmoothDrift: {
                // Cosine-interpolated organic smooth random drift
                const double t = 0.5 * (1.0 - std::cos(kPi * ph));
                const double interp = lfoShCurrent[idx] + (lfoShTarget[idx] - lfoShCurrent[idx]) * t;
                const double smoothAlpha = std::exp(-1.0 / (0.04 * sampleRate));
                lfoDriftSmooth[idx] = flushDenormal(smoothAlpha * lfoDriftSmooth[idx] + (1.0 - smoothAlpha) * interp);
                return lfoDriftSmooth[idx];
            }
            case LfoShape::SawOrSH:
                return (idxInt == 0) ? (2.0 * ph - 1.0) : lfoShCurrent[idx];
            case LfoShape::Count:
            default:
                return 0.0;
        }
    }

    [[nodiscard]] ModOutputs processSample(const std::array<ModSlotParams, 4>& slots,
                                           double audioEnergyAbs) noexcept {
        ModOutputs out{};

        // 1. LFO 1 (bipolar [-1, +1])
        const double v0 = stepLfo(0, slots[0].paramA, static_cast<int>(std::lround(slots[0].paramB)));

        // 2. LFO 2 (bipolar [-1, +1])
        const double v1 = stepLfo(1, slots[1].paramA, static_cast<int>(std::lround(slots[1].paramB)));

        // 3. AD Mod Envelope (unipolar [0, +1])
        {
            const double attSec = 0.004 * std::pow(500.0, std::clamp(slots[2].paramA, 0.0, 1.0)); // 4 ms .. 2.0 s
            const double decSec = 0.025 * std::pow(160.0, std::clamp(slots[2].paramB, 0.0, 1.0)); // 25 ms .. 4.0 s
            if (envAttacking) {
                const double attStep = 1.0 / (std::max(attSec, 1.0e-3) * sampleRate);
                envVal += attStep;
                if (envVal >= 1.0) {
                    envVal = 1.0;
                    envAttacking = false;
                }
            } else {
                const double decCoeff = std::exp(-1.0 / (std::max(decSec, 1.0e-3) * sampleRate));
                envVal = flushDenormal(envVal * decCoeff);
            }
        }
        const double v2 = envVal;

        // 4. Audio Energy Envelope Follower (unipolar [0, +1])
        {
            const double gain = 0.6 + 4.4 * std::clamp(slots[3].paramA, 0.0, 1.0);
            const double relSec = 0.025 * std::pow(60.0, std::clamp(slots[3].paramB, 0.0, 1.0)); // 25 ms .. 1.5 s
            const double attCoeff = std::exp(-1.0 / (0.008 * sampleRate));
            const double relCoeff = std::exp(-1.0 / (relSec * sampleRate));
            const double target = std::clamp(audioEnergyAbs * gain, 0.0, 1.0);
            const double c = (target > followVal) ? attCoeff : relCoeff;
            followVal = flushDenormal(c * followVal + (1.0 - c) * target);
        }
        const double v3 = followVal;

        const std::array<double, 4> vals = { v0, v1, v2, v3 };
        for (int i = 0; i < 4; ++i) {
            const size_t si = static_cast<size_t>(i);
            out.sourceValues[si] = static_cast<float>(vals[si]);
            const int d = slots[si].dest;
            if (d > 0 && d < static_cast<int>(ModDest::Count)) {
                // Scale bipolar LFOs by 0.5 so ±100% covers full ±0.5 range cleanly
                const double scale = (i < 2) ? 0.5 : 1.0;
                out.offsets[static_cast<size_t>(d)] += vals[si] * slots[si].amount * scale;
            }
        }

        return out;
    }
};

} // namespace chimerax::dsp
