#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

#include "../dsp_utils.hpp"
#include "expressive_trajectory.hpp"
#include "motor_noise.hpp"
#include "performer_state.hpp"

namespace chimera::perf {

// ============================================================================
// Bowed String Physical Performance Model (Chimera v2)
//   - Finite 0.60 m physical bow with kinematic integration x(t) = x(0) + int v(s) ds,
//     smooth end-margin glide on extended sustains, and note-boundary bow-direction planning
//   - 5-Phase Physical Bow Reversals (Preparation -> Deceleration -> Reversal
//     zero-crossing -> Re-engagement -> Stabilization) preserving residual vibration
//   - Separated left-hand fingering vs right-hand bowing (10 BowGestureType gestures)
//   - 4 Persistent Strings (Violin G3/D4/A4/E5, Cello C2/G2/D3/A3, Viola C3/G3/D4/A4)
//     with automatic string/fingering assignment & residual string-crossing overlap
//   - Physical finger-length vibrato (delayed onset, short-note suppression, strictly
//     zero on open strings, asymmetric roll, phrase-varying depth, coupled damping)
//   - Correlated BowMotorNoise (arm/wrist/finger/contact -> velocity/pressure/beta)
//   - Strictly RT-safe (zero allocs/locks/syscalls), deterministic at movement=0,
//     SR-invariant across 44.1 / 48 / 96 / 192 kHz.
// ============================================================================

enum class BowedInstrumentType : uint8_t {
    Violin = 0,
    Cello = 1,
    Viola = 2
};

enum class BowGestureType : uint8_t {
    NewStroke = 0,
    SameBowFingerChange,
    BowReversal,
    StringCrossing,
    Detache,
    Martele,
    Spiccato,
    Tremolo,
    Portamento,
    Harmonic
};

enum class ReversalPhase : uint8_t {
    Idle = 0,
    Preparation,    // 20-60 ms: subtle normal-force adjustment before deceleration
    Deceleration,   // 10-50 ms: smooth velocity ramp toward 0 m/s
    Reversal,       // 2-15 ms:  zero-crossing, direction flips, string rings freely, rosin cools
    ReEngagement,   // 10-40 ms: opposite-direction acceleration & rosin re-catch
    Stabilization   // 20-100 ms: force & speed settle into steady Helmholtz regime
};

// Finite physical bow state (0.0 m = frog/heel, 0.60 m = tip)
struct BowState {
    double positionM = 0.14;         // Current contact point along bow hair [0..lengthM]
    double lengthM = 0.60;           // Usable bow hair length (0.60 m)
    double velocityMps = 0.0;        // Signed bow speed (m/s): + down-bow, - up-bow
    double accelerationMps2 = 0.0;   // Instantaneous bow acceleration (m/s^2)
    double normalForceN = 0.0;       // Normal force on string (N); 0 = lifted/off-string
    double bridgeDistanceM = 0.039;  // Physical distance from bridge to bow contact (m)
    double hairTension = 1.0;        // Screw hair tension [0.5..1.5]
    double hairCompliance = 1.0;     // Ribbon compliance [0.5..1.8]
    double rosinTemperature = 0.20;  // Thermal rosin state [0..1]
    int direction = 1;               // +1 = down-bow (frog->tip), -1 = up-bow (tip->frog)
};

// Persistent physical state of one of the 4 strings on the instrument
struct PersistentStringState {
    int openMidi = 55;
    double openHz = 196.0;
    double speakingLengthM = 0.328;  // Open string vibrating length (m)
    double gaugeScale = 1.0;         // Relative characteristic impedance Z0
    double tensionN = 50.0;          // Nominal string tension (N)
    double currentMidi = 55.0;       // Currently stopped pitch on this string
    double stopSemitones = 0.0;      // Semitones above open string (0 = open)
    bool isOpen = true;
    double residualEnergy = 0.0;     // [0..1] residual free vibration when bow leaves string
    double bowContactWeight = 0.0;   // [0..1] instantaneous bow coupling weight on this string
    double freeDecayTauSec = 0.55;   // Natural unbowed decay time constant (s)
};

// Per-sample physical control output consumed by PaspBowedString::processWithPerformance
struct BowControlOutput {
    double bowVelocityMps = 0.0;
    double normalForceN = 0.0;
    double beta = 0.125;
    double hairCompliance = 1.0;
    double rosinTemperature = 0.20;
    double stringGaugeScale = 1.0;
    double fingerDamping = 0.0;
    double vibratoLengthRatio = 1.0; // L_eff / L_nom (strictly 1.0 on open strings)
    double harmonicNodeDamp = 0.0;
    double catchImpulse = 0.0;
    bool triggerXdlSwitch = false;

    // Physical kinematics & string state telemetry
    double nominalHz = 440.0;        // Stopped string pitch before vibrato
    double effectiveHz = 440.0;      // Instantaneous pitch after finger-length vibrato
    int activeStringIndex = 1;       // 0..3
    int previousStringIndex = 1;     // 0..3
    bool isOpenString = false;
    double bowPositionM = 0.14;
    int bowDirection = 1;
    ReversalPhase reversalPhase = ReversalPhase::Idle;
    BowGestureType activeGesture = BowGestureType::NewStroke;
    double stringCrossingOverlap = 0.0;
    double previousStringResidual = 0.0;
    std::array<double, 4> stringResidual{ 0.0, 0.0, 0.0, 0.0 };

    // Zero-overhead adapter into chimerax::dsp::PaspBowedString::BowPerformanceInput (or matching struct)
    template <typename PerfInputT>
    void fillBowInput(PerfInputT& dst) const noexcept {
        dst.active = true;
        dst.bowVelocityMps = bowVelocityMps;
        dst.normalForceN = normalForceN;
        dst.beta = beta;
        dst.hairCompliance = hairCompliance;
        dst.rosinTempHint = rosinTemperature;
        dst.stringGaugeScale = stringGaugeScale;
        dst.fingerDamping = fingerDamping;
        dst.vibratoLengthRatio = vibratoLengthRatio;
        dst.harmonicNodeDamp = harmonicNodeDamp;
        dst.catchImpulse = catchImpulse;
        dst.triggerXdlSwitch = triggerXdlSwitch;
    }
};

struct BowPerformer {
    static constexpr int kNumStrings = 4;
    static constexpr double kFrogMarginM = 0.045;
    static constexpr double kTipMarginM = 0.045;

    BowedInstrumentType instrument = BowedInstrumentType::Violin;
    BowState bow{};
    std::array<PersistentStringState, kNumStrings> strings{};
    BowMotorNoise motorNoise{};
    OrnsteinUhlenbeck vibRateWander{};
    GaussianRng vibRng{};

    // Biomechanical 2nd-order ODEs (exact continuous-time analytical integration -> SR-invariant!)
    MotorState velMotor = MotorState::bowVelocity(55.0, 0.0);
    MotorState forceMotor = MotorState::bowPressure(38.0, 0.0);
    MotorState betaMotor = MotorState::fromResponseTimeMs(45.0, 0.92, 0.0, 0.0, 0.125);
    MotorState pitchMotor = MotorState::fingerPlacement(20.0, 69.0);

    // Active musical & gesture state
    BowGestureType activeGesture = BowGestureType::NewStroke;
    ArticulationIntent activeArticulation = ArticulationIntent::Default;
    ReversalPhase reversalPhase = ReversalPhase::Idle;
    int pendingReversalDir = 1;
    double phaseElapsedSec = 0.0;
    double prepDurSec = 0.028;
    double decelDurSec = 0.022;
    double revDurSec = 0.006;
    double reEngageDurSec = 0.020;
    double stabDurSec = 0.045;
    double revStartVelMps = 0.0;
    double revTargetVelMps = 0.32;
    double revTargetForceN = 0.65;
    uint32_t reversalCount = 0;
    bool soloCello = false;
    bool normalViolin = false;  // Violin body, ordinary contact point (outside sul ponticello)
    bool shortStroke = false;
    bool doubleStop = false;  // Protect this line across rests in its partner.
    double sharedLoad = 0.0;  // Bow weight shared with a second sounding string.
    int chordSize = 1;
    int chordRank = 0;
    double approachSt = 0.0;
    double positionShift = 0.0;
    double projection = 0.0;
    double expression = 1.0;

    // Finger & string assignment memory
    int defaultStringIndex = 2;
    double defaultMidi = 69.0;
    int activeString = 2;
    int previousString = 2;
    double handPositionSemitones = 2.0; // Left hand neck position (0 = 1st position)
    double stringCrossingEnv = 0.0;     // [0..1] brief crossing overlap window
    double fingerTransitionEnv = 0.0;   // [0..1] fingertip placement transient damping
    bool pendingXdlSwitch = false;

    // Note timing, spiccato bounce, martele bite, tremolo oscillation
    bool noteHeld = false;
    double noteElapsedSec = 0.0;
    double strokeElapsedSec = 0.0;
    double timeSinceLastOnsetSec = 1.0;
    double recentIoiSec = 0.50;
    double targetMidi = 69.0;
    double targetVelocity = 0.75;
    double baseTargetVelMps = 0.34;
    double baseTargetForceN = 0.68;
    double baseTargetBeta = 0.120;
    double spiccatoContactSec = 0.055;
    double martelePreloadSec = 0.018;
    double tremoloTimerSec = 0.0;
    double tremoloPeriodSec = 0.095;
    double catchImpulseEnv = 0.0;
    double harmonicNodeEnv = 0.0;

    // Physical finger-length vibrato state
    // Wrist motion is continuous across the individual rolls of a note.
    // The player can change the speed and reach slightly on each return.
    // Ease toward those targets over part of a cycle, never jump the pitch.
    struct FingerRoll {
        double rate = 0.0, reach = 0.0;
        double targetRate = 0.0, targetReach = 0.0;
        double lastPhase = 1.0;

        void advance(double phase, double step, GaussianRng& rng) noexcept {
            if (phase < lastPhase) {
                targetRate = 0.42 * targetRate + 0.58 * std::clamp(rng.nextNormal(), -2.0, 2.0);
                targetReach = 0.58 * targetReach + 0.42 * std::clamp(rng.nextNormal(), -2.0, 2.0);
            }
            lastPhase = phase;
            rate += step * (targetRate - rate);
            reach += step * (targetReach - reach);
        }
    } rollMotion;

    void violinRoll(double& rate, double& depth, double phase, double elapsed,
                    double hz, double velocity, double pressure, double dynamics,
                    double humanize, double smoothing) noexcept {
        rollMotion.advance(phase, 0.50 * smoothing, vibRng);
        const double upper = std::clamp((hz - 520.0) / 420.0, 0.0, 1.0);
        const double settle = std::clamp((elapsed - 0.40) / (0.75 + 0.70 * velocity), 0.0, 1.0);
        const double relax = settle * settle * (3.0 - 2.0 * settle);
        const double turning = std::clamp(std::abs(bow.velocityMps) / 0.17, 0.0, 1.0);
        const double motion = std::min(1.0, 2.5 * humanize);
        rate = 1.045 + 0.09 * (velocity - 0.62) + 0.085 * upper
             - 0.058 * relax - 0.049 * (1.0 - pressure) + 0.075 * motion * rollMotion.rate;
        const double lower = (0.9 + 0.1 * std::clamp((hz - 380.0) / 250.0, 0.0, 1.0))
                           * (0.78 + 0.37 * velocity) * (0.54 + 0.41 * pressure)
                           * (0.67 + 0.37 * dynamics);
        // The shorter speaking length needs less fingertip travel. In a long
        // diminuendo the hand relaxes with the bow instead of sawing on at
        // the width of the accent.
        const double singing = (0.76 + 0.23 * velocity) * (0.86 + 0.14 * pressure)
                             * (0.89 + 0.11 * dynamics);
        const double range = lower + upper * (singing - lower);
        depth = range * (1.0 - (0.15 + 0.13 * upper) * relax)
              * (0.84 + 0.16 * turning) * (1.0 + 0.21 * motion * rollMotion.reach)
              * (1.0 - sharedLoad * (chordRank == 0 ? 0.75 : 0.53));
    }

    double vibPhaseRad = 0.0;
    double vibEnv = 0.0;
    double vibDelaySec = 0.165;
    double vibCurrentLengthRatio = 1.0;
    double vibCurrentDampCouple = 0.0;
    double nominalStringLengthM = 0.328;

    // Sample-rate & determinism
    double sampleRate = 48000.0;
    double invSampleRate = 1.0 / 48000.0;
    uint64_t baseSeed = 0xB070571234ABCDEFULL;

    // Strict NaN/Inf-safe clamp (unlike std::clamp, never propagates NaN into motor/bow state)
    [[nodiscard]] static inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    BowPerformer() noexcept {
        configureInstrument(BowedInstrumentType::Violin);
        reset(baseSeed);
    }

    void prepare(double sr, BowedInstrumentType inst = BowedInstrumentType::Violin) noexcept {
        sampleRate = std::isfinite(sr) ? std::clamp(sr, 8000.0, 384000.0) : 48000.0;
        invSampleRate = 1.0 / sampleRate;
        configureInstrument(inst);
        reset(baseSeed);
    }

    void configureInstrument(BowedInstrumentType inst) noexcept {
        instrument = inst;
        if (inst == BowedInstrumentType::Cello) {
            nominalStringLengthM = 0.695;
            const std::array<int, 4> openM = { 36, 43, 50, 57 }; // C2, G2, D3, A3
            const std::array<double, 4> gauge = { 1.38, 1.16, 1.00, 0.86 };
            const std::array<double, 4> tens = { 132.0, 138.0, 148.0, 176.0 };
            const std::array<double, 4> tau = { 0.88, 0.78, 0.68, 0.56 };
            for (int i = 0; i < kNumStrings; ++i) {
                const size_t idx = static_cast<size_t>(i);
                strings[idx].openMidi = openM[idx];
                strings[idx].openHz = chimerax::dsp::midiToHz(openM[idx]);
                strings[idx].speakingLengthM = nominalStringLengthM;
                strings[idx].gaugeScale = gauge[idx];
                strings[idx].tensionN = tens[idx];
                strings[idx].freeDecayTauSec = tau[idx];
                strings[idx].currentMidi = static_cast<double>(openM[idx]);
                strings[idx].stopSemitones = 0.0;
                strings[idx].isOpen = true;
            }
            velMotor = MotorState::bowVelocity(30.0, 0.0);
            velMotor.setBounds(0.0, 0.0);
            forceMotor = MotorState::bowPressure(22.0, 0.0);
            forceMotor.setBounds(0.0, 0.0);
            betaMotor = MotorState::fromResponseTimeMs(48.0, 0.92, 0.0, 0.0, 0.115);
            pitchMotor = MotorState::fingerPlacement(24.0, 50.0);
            defaultStringIndex = 2; // D3 default
            defaultMidi = 50.0;
            activeString = defaultStringIndex;
            previousString = defaultStringIndex;
            targetMidi = defaultMidi;
        } else if (inst == BowedInstrumentType::Viola) {
            nominalStringLengthM = 0.375;
            const std::array<int, 4> openM = { 48, 55, 62, 69 }; // C3, G3, D4, A4
            const std::array<double, 4> gauge = { 1.34, 1.14, 0.98, 0.84 };
            const std::array<double, 4> tens = { 62.0, 64.0, 70.0, 82.0 };
            const std::array<double, 4> tau = { 0.68, 0.60, 0.52, 0.44 };
            for (int i = 0; i < kNumStrings; ++i) {
                const size_t idx = static_cast<size_t>(i);
                strings[idx].openMidi = openM[idx];
                strings[idx].openHz = chimerax::dsp::midiToHz(openM[idx]);
                strings[idx].speakingLengthM = nominalStringLengthM;
                strings[idx].gaugeScale = gauge[idx];
                strings[idx].tensionN = tens[idx];
                strings[idx].freeDecayTauSec = tau[idx];
                strings[idx].currentMidi = static_cast<double>(openM[idx]);
                strings[idx].stopSemitones = 0.0;
                strings[idx].isOpen = true;
            }
            velMotor = MotorState::bowVelocity(30.0, 0.0);
            velMotor.setBounds(0.0, 0.0);
            forceMotor = MotorState::bowPressure(20.0, 0.0);
            forceMotor.setBounds(0.0, 0.0);
            betaMotor = MotorState::fromResponseTimeMs(42.0, 0.92, 0.0, 0.0, 0.120);
            pitchMotor = MotorState::fingerPlacement(20.0, 62.0);
            defaultStringIndex = 2; // D4 default
            defaultMidi = 62.0;
            activeString = defaultStringIndex;
            previousString = defaultStringIndex;
            targetMidi = defaultMidi;
        } else {
            // Violin: G3(55), D4(62), A4(69), E5(76)
            nominalStringLengthM = 0.328;
            const std::array<int, 4> openM = { 55, 62, 69, 76 };
            const std::array<double, 4> gauge = { 1.32, 1.12, 0.96, 0.82 };
            const std::array<double, 4> tens = { 45.0, 47.0, 54.0, 76.0 };
            const std::array<double, 4> tau = { 0.58, 0.52, 0.46, 0.38 };
            for (int i = 0; i < kNumStrings; ++i) {
                const size_t idx = static_cast<size_t>(i);
                strings[idx].openMidi = openM[idx];
                strings[idx].openHz = chimerax::dsp::midiToHz(openM[idx]);
                strings[idx].speakingLengthM = nominalStringLengthM;
                strings[idx].gaugeScale = gauge[idx];
                strings[idx].tensionN = tens[idx];
                strings[idx].freeDecayTauSec = tau[idx];
                strings[idx].currentMidi = static_cast<double>(openM[idx]);
                strings[idx].stopSemitones = 0.0;
                strings[idx].isOpen = true;
            }
            velMotor = MotorState::bowVelocity(30.0, 0.0);
            velMotor.setBounds(0.0, 0.0);
            forceMotor = MotorState::bowPressure(20.0, 0.0);
            forceMotor.setBounds(0.0, 0.0);
            betaMotor = MotorState::fromResponseTimeMs(36.0, 0.92, 0.0, 0.0, 0.120);
            pitchMotor = MotorState::fingerPlacement(16.0, 69.0);
            defaultStringIndex = 2; // A4 default
            defaultMidi = 69.0;
            activeString = defaultStringIndex;
            previousString = defaultStringIndex;
            targetMidi = defaultMidi;
        }
    }

    void reset(uint64_t seed = 0xB070571234ABCDEFULL) noexcept {
        baseSeed = (seed == 0ULL) ? 0xB070571234ABCDEFULL : seed;
        // Restore instrument-default string, pitch, and motor geometry so reset() is 100% history-independent!
        configureInstrument(instrument);
        bow = BowState{};
        bow.lengthM = 0.60;
        bow.positionM = 0.12;
        bow.direction = 1;
        bow.bridgeDistanceM = 0.120 * nominalStringLengthM;
        bow.hairTension = 1.0;
        bow.hairCompliance = 1.0;
        bow.rosinTemperature = 0.18;

        motorNoise.reset(baseSeed);
        vibRng.seed(baseSeed ^ 0x9E3779B97F4A7C15ULL);
        vibRateWander.configure(1.4, 1.0);
        vibRateWander.reset(0.0);

        activeString = defaultStringIndex;
        previousString = defaultStringIndex;
        targetMidi = defaultMidi;
        targetVelocity = 0.75;
        baseTargetVelMps = 0.34;
        baseTargetForceN = 0.68;
        baseTargetBeta = 0.120;

        for (int i = 0; i < kNumStrings; ++i) {
            const size_t idx = static_cast<size_t>(i);
            strings[idx].currentMidi = static_cast<double>(strings[idx].openMidi);
            strings[idx].stopSemitones = 0.0;
            strings[idx].isOpen = true;
            strings[idx].residualEnergy = 0.0;
            strings[idx].bowContactWeight = (i == activeString) ? 1.0 : 0.0;
        }

        velMotor.snap(0.0);
        forceMotor.snap(0.0);
        betaMotor.snap(0.120);
        pitchMotor.snap(defaultMidi);

        activeGesture = BowGestureType::NewStroke;
        activeArticulation = ArticulationIntent::Default;
        reversalPhase = ReversalPhase::Idle;
        pendingReversalDir = 1;
        phaseElapsedSec = 0.0;
        prepDurSec = 0.028;
        decelDurSec = 0.022;
        revDurSec = 0.006;
        reEngageDurSec = 0.020;
        stabDurSec = 0.045;
        revStartVelMps = 0.0;
        revTargetVelMps = 0.32;
        revTargetForceN = 0.65;
        reversalCount = 0;
        soloCello = false;
        normalViolin = false;
        shortStroke = false;
        doubleStop = false;
        sharedLoad = 0.0;
        chordSize = 1;
        chordRank = 0;
        approachSt = positionShift = projection = 0.0;
        expression = 1.0;

        handPositionSemitones = 2.0;
        stringCrossingEnv = 0.0;
        fingerTransitionEnv = 0.0;
        pendingXdlSwitch = false;

        noteHeld = false;
        noteElapsedSec = 0.0;
        strokeElapsedSec = 0.0;
        timeSinceLastOnsetSec = 1.0;
        recentIoiSec = 0.50;
        spiccatoContactSec = 0.055;
        martelePreloadSec = 0.018;
        tremoloTimerSec = 0.0;
        tremoloPeriodSec = 0.095;
        catchImpulseEnv = 0.0;
        harmonicNodeEnv = 0.0;

        rollMotion = {};
        vibPhaseRad = 0.0;
        vibEnv = 0.0;
        vibDelaySec = 0.165;
        vibCurrentLengthRatio = 1.0;
        vibCurrentDampCouple = 0.0;
    }

    // Automatic physical string & fingering assignment based on:
    //   - previous string (string-crossing cost, higher on legato)
    //   - left-hand neck position (shift distance)
    //   - fingerboard stop height (very high positions penalized unless needed)
    //   - open-string availability (preferred in 1st position; avoided if already high on adjacent string)
    [[nodiscard]] int selectStringForNote(int midiNote,
                                          bool isLegato,
                                          bool preferStoppedForExpression = false) const noexcept {
        const int safeMidi = std::clamp(midiNote, 12, 120);
        int bestIdx = -1;
        double bestCost = 1.0e9;

        for (int s = 0; s < kNumStrings; ++s) {
            const auto& st = strings[static_cast<size_t>(s)];
            const int stopSt = safeMidi - st.openMidi;
            if (stopSt < 0 || stopSt > 26) {
                continue;
            }

            double cost = 0.0;
            // Hand-position shift distance cost
            const double shiftDist = std::abs(static_cast<double>(stopSt) - handPositionSemitones);
            cost += 0.75 * shiftDist;

            // High-position timbre/ergonomic cost (prefer lower neck positions naturally)
            if (stopSt > 7) {
                cost += 0.45 * static_cast<double>(stopSt - 7);
            }
            if (stopSt > 14) {
                cost += 0.80 * static_cast<double>(stopSt - 14);
            }

            // String crossing cost (adjacent strings cheaper than skipping across two strings)
            const int strDiff = std::abs(s - activeString);
            if (strDiff > 0) {
                const double crossWeight = isLegato ? 2.6 : 1.3;
                cost += crossWeight * static_cast<double>(strDiff);
                if (strDiff >= 2) {
                    cost += 3.0; // Double-crossing penalty
                }
            }

            // Open-string ergonomics: free finger stop in 1st position,
            // slightly penalized if hand is already high up the neck or expressive vibrato is demanded
            if (stopSt == 0) {
                if (handPositionSemitones <= 4.5 && !preferStoppedForExpression) {
                    cost -= 2.2; // Natural 1st-position open string preference!
                } else {
                    cost += 1.4; // Stay stopped on current string in high lyrical passage
                }
            }

            if (cost < bestCost) {
                bestCost = cost;
                bestIdx = s;
            }
        }

        if (bestIdx < 0) {
            // Clamp to lowest or highest playable string if MIDI note is out of nominal range
            bestIdx = (safeMidi < strings[0].openMidi) ? 0 : (kNumStrings - 1);
        }
        return bestIdx;
    }

    [[nodiscard]] bool soloBowed() const noexcept { return soloCello || normalViolin; }

    static constexpr int celloString(int midi, bool preferStopped = false) noexcept {
        if (preferStopped && (midi == 50 || midi == 57)) return midi == 50 ? 1 : 2;
        return midi >= 57 ? 3 : midi >= 50 ? 2 : midi >= 43 ? 1 : 0;
    }

    [[nodiscard]] bool canContinueStroke(double minTravelM = 0.23) const noexcept {
        // Allow approximately half a second of travel plus braking distance.
        const double remaining = bow.direction > 0 ? bow.lengthM - bow.positionM : bow.positionM;
        return remaining > minTravelM;
    }

    // Default durations for full strokes (short wrist strokes are scaled below):
    //   Preparation (20-60ms) -> Deceleration (10-50ms) -> Reversal (2-15ms)
    //   -> ReEngagement (10-40ms) -> Stabilization (20-100ms)
    void initiateReversal(int newDirection,
                          double speedScale = 1.0,
                          bool urgentBoundary = false) noexcept {
        const bool isCello = (instrument == BowedInstrumentType::Cello);
        const bool isViola = (instrument == BowedInstrumentType::Viola);
        const double sizeScale = isCello ? 1.45 : (isViola ? 1.18 : 1.0);
        const double spd = finiteClamp(speedScale, 0.55, 1.85, 1.0);
        const double urg = urgentBoundary ? 0.72 : 1.0;

        prepDurSec     = std::clamp(0.028 * sizeScale * urg / spd, 0.020, 0.060);
        decelDurSec    = std::clamp(0.022 * sizeScale * urg / spd, 0.010, 0.050);
        revDurSec      = std::clamp(0.006 * sizeScale / spd,       0.002, 0.015);
        reEngageDurSec = std::clamp(0.019 * sizeScale / spd,       0.010, 0.040);
        stabDurSec     = std::clamp(0.045 * sizeScale / spd,       0.020, 0.100);

        // In fast détaché the wrist prepares during the preceding stroke.
        // Only the turn itself remains after the new finger lands.
        if (shortStroke && !urgentBoundary) {
            const double weight = strings[static_cast<size_t>(activeString)].gaugeScale;
            prepDurSec = (soloCello ? 0.0025 : 0.0015) * weight;
            decelDurSec = 0.007 * weight;
            revDurSec = 0.0015;
            reEngageDurSec = (soloCello ? 0.013 : 0.009) * weight;
            stabDurSec = 0.018;
        }

        // An inferred bow change arrives at the onset. The wrist has
        // already prepared during the preceding stroke or key release.
        if (normalViolin && !urgentBoundary && !shortStroke && activeArticulation == ArticulationIntent::Default) {
            prepDurSec = 0.002;
            decelDurSec = 0.009;
            revDurSec = 0.002;
            reEngageDurSec = 0.010;
        }

        if (soloCello && !shortStroke) {
            prepDurSec = urgentBoundary ? 0.010 : 0.002;
            decelDurSec = 0.011;
            revDurSec = 0.002;
            reEngageDurSec = 0.012;
            stabDurSec = 0.028;
        }
        pendingReversalDir = (newDirection >= 0) ? 1 : -1;
        revStartVelMps = bow.velocityMps;
        reversalPhase = ReversalPhase::Preparation;
        phaseElapsedSec = 0.0;
        if (reversalCount < std::numeric_limits<uint32_t>::max()) {
            ++reversalCount;
        }
    }

    void placeFinger(int stringIndex, int midiNote, BowGestureType gesture) noexcept {
        activeString = stringIndex;
        auto& st = strings[static_cast<size_t>(activeString)];
        const int stop = midiNote - st.openMidi;
        st.currentMidi = static_cast<double>(midiNote);
        st.stopSemitones = static_cast<double>(std::max(0, stop));
        st.isOpen = stop == 0 && gesture != BowGestureType::Harmonic;
        if (!st.isOpen)
            handPositionSemitones = 0.35 * handPositionSemitones + 0.65 * std::max(1.0, st.stopSemitones);
    }

    // Trigger a note with explicit BowGestureType (or automatic inference from PerformerState/ArticulationIntent).
    // forcedString in [0..3] overrides automatic string assignment (e.g. open E5 vs stopped E5 on A string).
    void triggerNote(int midiNote,
                     double velocity,
                     BowGestureType gesture,
                     ArticulationIntent articulation = ArticulationIntent::Default,
                     const PerformerState& perf = PerformerState{},
                     const MusicianControls& controls = MusicianControls{},
                     int forcedString = -1) noexcept {
        const int safeMidi = std::clamp(midiNote, 12, 120);
        midiNote = safeMidi;
        const double vel = finiteClamp(velocity, 0.05, 1.0, 0.75);
        const double ctrlEffort = finiteClamp(controls.effort, 0.0, 1.0, 0.5);
        const double ctrlTouch = finiteClamp(controls.touch, 0.0, 1.0, 0.5);
        const double ctrlPos = finiteClamp(controls.position, 0.0, 1.0, 0.5);
        const double ctrlExpr = finiteClamp(controls.expression, 0.0, 1.0, 0.5);
        const double perfEffort = finiteClamp(perf.effort, 0.0, 1.0, 0.5);
        const bool wasHeld = noteHeld;
        const bool isConnected = wasHeld || (timeSinceLastOnsetSec < 0.085 && bow.normalForceN > 0.04);

        recentIoiSec = std::clamp(timeSinceLastOnsetSec, 0.025, 2.0);
        shortStroke = soloBowed() && recentIoiSec < 0.32
                   && (gesture == BowGestureType::BowReversal || gesture == BowGestureType::StringCrossing);
        // A left-hand change restarts the finger envelope. The wrist
        // continues to spend the same bow through a slur.
        if (!soloBowed() || gesture != BowGestureType::SameBowFingerChange)
            strokeElapsedSec = 0.0;
        timeSinceLastOnsetSec = 0.0;
        noteElapsedSec = 0.0;
        noteHeld = true;
        targetVelocity = vel;
        activeArticulation = articulation;

        // 1. Choose string (explicit override or automatic physical fingering)
        const bool isLegatoLike = (gesture == BowGestureType::SameBowFingerChange
                                || gesture == BowGestureType::Portamento
                                || articulation == ArticulationIntent::Legato);
        const bool preferStopped = (gesture == BowGestureType::Portamento)
                                || (ctrlExpr > 0.78 && handPositionSemitones > 4.0);
        previousString = activeString;
        if (forcedString >= 0 && forcedString < kNumStrings
            && midiNote >= strings[static_cast<size_t>(forcedString)].openMidi) {
            activeString = forcedString;
        } else if (gesture == BowGestureType::Portamento && isConnected) {
            // Portamento stays on the same string when physically reachable
            const int stopSame = midiNote - strings[static_cast<size_t>(activeString)].openMidi;
            if (stopSame >= 0 && stopSame <= 24) {
                // Keep activeString
            } else {
                activeString = selectStringForNote(midiNote, true, true);
            }
        } else {
            activeString = selectStringForNote(midiNote, isLegatoLike, preferStopped);
        }

        const bool crossedString = isConnected && (activeString != previousString);
        if (crossedString && gesture == BowGestureType::SameBowFingerChange) {
            // A slurred crossing preserves direction.
            stringCrossingEnv = 1.0;
            strings[static_cast<size_t>(previousString)].residualEnergy =
                std::max(strings[static_cast<size_t>(previousString)].residualEnergy, 0.78);
        }

        // Refine gesture if StringCrossing was triggered explicitly or naturally
        activeGesture = gesture;
        if (gesture == BowGestureType::StringCrossing || (crossedString && gesture == BowGestureType::NewStroke)) {
            activeGesture = BowGestureType::StringCrossing;
            stringCrossingEnv = 1.0;
            strings[static_cast<size_t>(previousString)].residualEnergy =
                std::max(strings[static_cast<size_t>(previousString)].residualEnergy, 0.85);
        }

        placeFinger(activeString, midiNote, gesture);
        auto& st = strings[static_cast<size_t>(activeString)];

        // 2. Pitch motor: Doppler-free XDL switch vs continuous Portamento slide
        // A shift approaches the new stop from the previous finger. There
        // is no previous position to travel from after starting from rest.
        const double interval = midiNote - targetMidi;
        approachSt = isConnected || recentIoiSec < 0.48 ? std::clamp(interval, -6.0, 6.0) : 0.0;
        // Decide how far to shift at finger contact. A note-off on the
        // lower string during the slide must not change its trajectory.
        positionShift = 0.0;
        if (soloCello && isConnected && gesture == BowGestureType::SameBowFingerChange
            && std::abs(interval) <= 9 && !st.isOpen) {
            const double time = std::clamp((recentIoiSec - 0.32) / 0.48, 0.0, 1.0);
            const double reach = std::clamp((std::abs(interval) - 1.0) / 4.0, 0.0, 1.0);
            positionShift = time * reach * (interval > 0.0 ? 1.0 : 0.64);
        }
        targetMidi = static_cast<double>(midiNote);
        if (gesture == BowGestureType::Portamento && isConnected) {
            const double glideMs = std::clamp(65.0 + 9.0 * std::abs(targetMidi - pitchMotor.position), 65.0, 165.0);
            pitchMotor.setResponseTimeMs(glideMs, 0.94);
            pitchMotor.setTarget(targetMidi);
            pendingXdlSwitch = false;
            fingerTransitionEnv = 0.85;
        } else {
            pitchMotor.snap(targetMidi);
            pendingXdlSwitch = isConnected;
            fingerTransitionEnv = st.isOpen ? 0.12 : (isConnected ? 0.72 : 0.35);
        }

        // 3. Target bow speed, normal force, and contact point beta from gesture + articulation + controls
        const bool isCello = (instrument == BowedInstrumentType::Cello);
        const double sizeForceScale = isCello ? 1.28 : 1.0;
        const double eff = std::clamp(0.45 * vel + 0.35 * ctrlEffort + 0.20 * perfEffort, 0.10, 1.0);

        // Base physical bow speed (0.14..0.56 m/s) and normal force (0.30..1.35 N)
        baseTargetVelMps = (0.12 + 0.42 * eff) * (isCello ? 0.88 : 1.0);
        baseTargetForceN = (0.30 + 0.78 * eff) * sizeForceScale * (0.85 + 0.30 * st.gaugeScale);

        // Contact point beta from controls.position (0 = sul tasto ~0.22, 0.5 = normale ~0.120, 1 = sul pont ~0.075)
        double posBeta = 0.120;
        if (ctrlPos < 0.5) {
            const double t = (0.5 - ctrlPos) * 2.0; // 0..1 toward fingerboard
            posBeta = 0.120 + 0.110 * t; // up to 0.230
        } else {
            const double t = (ctrlPos - 0.5) * 2.0; // 0..1 toward bridge
            posBeta = 0.120 - 0.044 * t; // down to 0.076
        }
        if (articulation == ArticulationIntent::SulPonticello) {
            posBeta = 0.076;
            baseTargetForceN *= 0.82;
            baseTargetVelMps *= 1.08;
        } else if (articulation == ArticulationIntent::SulTasto) {
            posBeta = 0.235;
            baseTargetForceN *= 0.72;
            baseTargetVelMps *= 1.04;
        }
        if (articulation == ArticulationIntent::Legato || activeGesture == BowGestureType::SameBowFingerChange) {
            // Keep momentum across quick changes, conserve more bow on long notes.
            const double shortSlur = std::clamp((0.42 - recentIoiSec) / 0.30, 0.0, 1.0);
            baseTargetVelMps *= soloBowed() ? 0.91 + 0.06 * shortSlur : 0.66 + 0.18 * shortSlur;
            baseTargetForceN *= 0.84 + 0.10 * shortSlur;
        }
        if (soloCello && articulation != ArticulationIntent::SulPonticello
                      && articulation != ArticulationIntent::SulTasto) {
            // Sink into the wound strings further from the bridge. The A
            // responds to a faster, lighter stroke.
            posBeta += 0.012 * st.gaugeScale;
            const double impulse = std::clamp(vel - 0.72, -0.3, 0.28);
            baseTargetVelMps *= 0.72 + 0.06 * (1.10 - st.gaugeScale) + 0.30 * impulse;
            // Seat the C winding with extra arm weight. Keep the more
            // responsive G free to release into its first full slip.
            baseTargetForceN *= 0.90 + 0.20 * impulse + (activeString == 0 ? 0.06 : 0.0);
        }
        if (normalViolin) {
            // Save bow for a long line. Spend more of it on accented notes.
            baseTargetVelMps *= 0.79 + 0.36 * (vel - 0.70);
            if (gesture == BowGestureType::BowReversal) baseTargetVelMps *= 0.92;
        }
        baseTargetBeta = std::clamp(posBeta, 0.068, 0.280);
        betaMotor.setTarget(baseTargetBeta);

        // Gesture-specific physical bow kinematics!
        // Only place bow.positionM at frog/balance/upper-half when truly stopped & off-string
        // (prevents mid-motion position teleportation on quick release + immediate retrigger!).
        const bool bowStoppedOffString = (std::abs(bow.velocityMps) < 0.02) && (bow.normalForceN < 0.02);
        harmonicNodeEnv = 0.0;
        switch (activeGesture) {
            case BowGestureType::NewStroke: {
                if (bowStoppedOffString && !isConnected) {
                    // Fresh stroke from rest starts near frog (down-bow); slow legato conserves bow from 0.06 m
                    bow.direction = 1;
                    bow.positionM = (articulation == ArticulationIntent::Legato) ? 0.06 : (0.11 + 0.04 * (1.0 - vel));
                    velMotor.snap(0.0);
                    forceMotor.snap(0.08 * sizeForceScale);
                    reversalPhase = ReversalPhase::Idle;
                    catchImpulseEnv = 0.55 + 0.35 * vel;
                } else {
                    // Bow is still moving or on-string: initiate physical reversal from current position (zero teleport!)
                    initiateReversal(-bow.direction, 0.95 + 0.35 * ctrlTouch, false);
                }
                break;
            }
            case BowGestureType::SameBowFingerChange: {
                // CRITICAL: Same bow continues in SAME direction with ZERO reversal!
                if (bowStoppedOffString && !isConnected) {
                    bow.direction = 1;
                    bow.positionM = 0.06;
                    velMotor.snap(0.0);
                    forceMotor.snap(0.10 * sizeForceScale);
                }
                catchImpulseEnv = normalViolin ? 0.04 : 0.12;
                break;
            }
            case BowGestureType::BowReversal: {
                if (bowStoppedOffString && !isConnected) {
                    // A small gap can stop the hair between two quick strokes.
                    // Return from the previous position instead of retaking at the frog.
                    if ((normalViolin && shortStroke) || soloCello) {
                        bow.direction = -bow.direction;
                    } else {
                        bow.direction = 1;
                        bow.positionM = normalViolin ? 0.26 : 0.14;
                    }
                    velMotor.snap(0.0);
                    forceMotor.snap(0.10 * sizeForceScale);
                    reversalPhase = ReversalPhase::Idle;
                    catchImpulseEnv = 0.55;
                } else {
                    // Do NOT emit catchImpulse during Preparation — it fires strictly at physical ReEngagement!
                    initiateReversal(-bow.direction, 1.0 + 0.45 * ctrlTouch, false);
                }
                break;
            }
            case BowGestureType::StringCrossing: {
                // Fast alternating crossings need both the plane transfer and
                // the wrist turn. Slurred crossings use SameBowFingerChange.
                const bool turn = shortStroke || (soloCello && (articulation == ArticulationIntent::Tenuto
                        || articulation == ArticulationIntent::Default));
                if (turn && isConnected && bowStoppedOffString && soloCello) {
                    bow.direction = -bow.direction;
                    reversalPhase = ReversalPhase::Idle;
                    velMotor.snap(0.0);
                    catchImpulseEnv = 0.48;
                } else if (turn && isConnected && !bowStoppedOffString) {
                    initiateReversal(-bow.direction, 1.0 + 0.45 * ctrlTouch, false);
                    break;
                }
                // Smooth bow-plane transfer onto new string; preserve residual vibration on previous string!
                if (bowStoppedOffString && !isConnected) {
                    bow.direction = 1;
                    bow.positionM = 0.14;
                    velMotor.snap(0.0);
                }
                stringCrossingEnv = 1.0;
                catchImpulseEnv = 0.38;
                break;
            }
            case BowGestureType::Detache: {
                // Crisp alternating articulated strokes on every note
                baseTargetVelMps *= 1.06;
                baseTargetForceN *= 1.08;
                if (bowStoppedOffString && !isConnected) {
                    bow.direction = 1;
                    bow.positionM = 0.16;
                    velMotor.snap(0.0);
                    forceMotor.snap(0.14 * sizeForceScale);
                    reversalPhase = ReversalPhase::Idle;
                    catchImpulseEnv = 0.72;
                } else {
                    // Emit catchImpulse strictly at ReEngagement entry, never prematurely during Preparation!
                    initiateReversal(-bow.direction, 0.95 + 0.30 * ctrlTouch, false);
                }
                break;
            }
            case BowGestureType::Martele: {
                // Hammered bite-and-release: high static preload -> explosive velocity burst -> taper
                baseTargetVelMps *= 1.42;
                baseTargetForceN *= 1.38;
                martelePreloadSec = isCello ? 0.024 : 0.016;
                if (bowStoppedOffString && !isConnected) {
                    bow.direction = 1;
                    bow.positionM = 0.12;
                } else {
                    bow.direction = -bow.direction;
                }
                reversalPhase = ReversalPhase::Idle;
                velMotor.snap(0.0);
                forceMotor.snap(baseTargetForceN * 1.45);
                catchImpulseEnv = 1.0;
                break;
            }
            case BowGestureType::Spiccato: {
                // Off-string bouncing stroke around balance point (~0.24 m): brief parabolic contact, then airborne ring-out!
                // Never teleport bow.positionM mid-stroke; only place at balance point when truly stopped & off-string.
                bow.direction = isConnected ? -bow.direction : 1;
                if (bowStoppedOffString && !isConnected) {
                    bow.positionM = (bow.direction > 0) ? 0.21 : 0.29;
                } else {
                    // Gently bias direction back toward balance point (0.25 m) if drifting near ends
                    if (bow.positionM > 0.42) bow.direction = -1;
                    else if (bow.positionM < 0.12) bow.direction = 1;
                }
                reversalPhase = ReversalPhase::Idle;
                baseTargetVelMps *= 1.26;
                baseTargetForceN *= 1.28;
                spiccatoContactSec = std::clamp((isCello ? 0.068 : 0.052) * (0.85 + 0.35 * (1.0 - ctrlTouch)), 0.034, 0.082);
                velMotor.snap(static_cast<double>(bow.direction) * baseTargetVelMps * 0.32);
                forceMotor.snap(0.0);
                catchImpulseEnv = 0.92;
                break;
            }
            case BowGestureType::Tremolo: {
                // Rapid light near-tip wrist reversals (~10-13 Hz); never teleport mid-stroke!
                if (bowStoppedOffString && !isConnected) {
                    bow.positionM = 0.46;
                    bow.direction = 1;
                    velMotor.snap(0.0);
                }
                baseTargetVelMps *= 1.08;
                baseTargetForceN *= 0.62;
                tremoloPeriodSec = std::clamp(0.095 - 0.025 * ctrlTouch, 0.068, 0.115);
                tremoloTimerSec = 0.0;
                catchImpulseEnv = 0.35;
                break;
            }
            case BowGestureType::Portamento: {
                // Continuous singing bow with smooth finger slide
                if (bowStoppedOffString && !isConnected) {
                    bow.direction = 1;
                    bow.positionM = 0.12;
                    velMotor.snap(0.0);
                }
                catchImpulseEnv = 0.15;
                break;
            }
            case BowGestureType::Harmonic: {
                // Flageolet light nodal touch: fast light bow near bridge
                baseTargetBeta = std::clamp(baseTargetBeta * 0.82, 0.078, 0.110);
                betaMotor.setTarget(baseTargetBeta);
                baseTargetVelMps *= 1.25;
                baseTargetForceN *= 0.52;
                harmonicNodeEnv = 0.85;
                if (bowStoppedOffString && !isConnected) {
                    bow.direction = 1;
                    bow.positionM = 0.18;
                    velMotor.snap(0.0);
                }
                catchImpulseEnv = 0.22;
                break;
            }
        }

        // Vibrato onset delay (suppressed on open strings, short notes, spiccato, harmonic)
        vibDelaySec = std::clamp(0.175 - 0.055 * ctrlExpr + (isCello ? 0.025 : 0.0), 0.090, 0.260);
        if (!isConnected) {
            vibEnv = 0.0;
        } else {
            // Preserve partial vibrato momentum on legato finger change, drop cleanly on open string
            vibEnv = st.isOpen ? 0.0 : (vibEnv * 0.45);
        }
    }

    // Convenience overload that automatically infers BowGestureType from ArticulationIntent & phrase state
    void triggerNoteAuto(int midiNote,
                         double velocity,
                         ArticulationIntent articulation,
                         const PerformerState& perf,
                         const MusicianControls& controls,
                         int forcedString = -1) noexcept {
        const bool isConnected = noteHeld || (timeSinceLastOnsetSec < 0.085 && bow.normalForceN > 0.04);
        const int safeMidi = std::clamp(midiNote, 12, 120);
        const double ctrlExpr = finiteClamp(controls.expression, 0.0, 1.0, 0.5);
        const bool preferStopped = (ctrlExpr > 0.78 && handPositionSemitones > 4.0);
        const bool validForced = (forcedString >= 0 && forcedString < kNumStrings
                               && safeMidi >= strings[static_cast<size_t>(forcedString)].openMidi);
        const bool isLegatoArt = (articulation == ArticulationIntent::Legato);
        const int resolvedStr = validForced
            ? forcedString
            : selectStringForNote(safeMidi, isLegatoArt, preferStopped);

        BowGestureType gesture = BowGestureType::NewStroke;

        switch (articulation) {
            case ArticulationIntent::Spiccato:
            case ArticulationIntent::Staccato:
                gesture = BowGestureType::Spiccato;
                break;
            case ArticulationIntent::Marcato:
            case ArticulationIntent::Accent:
                gesture = BowGestureType::Martele;
                break;
            case ArticulationIntent::Harmonic:
                gesture = BowGestureType::Harmonic;
                break;
            case ArticulationIntent::Legato:
                gesture = isConnected ? BowGestureType::SameBowFingerChange : BowGestureType::NewStroke;
                break;
            case ArticulationIntent::Tenuto:
                gesture = isConnected ? BowGestureType::BowReversal : BowGestureType::NewStroke;
                break;
            default: {
                if (!isConnected) {
                    gesture = BowGestureType::NewStroke;
                } else if (resolvedStr != activeString) {
                    gesture = BowGestureType::StringCrossing;
                } else {
                    gesture = BowGestureType::Detache;
                }
                break;
            }
        }

        triggerNote(safeMidi, velocity, gesture, articulation, perf, controls, resolvedStr);
    }

    void releaseNote() noexcept {
        noteHeld = false;
    }

    [[nodiscard]] double fingerArrival(double humanize, double pitchCents) const noexcept {
        if (strings[static_cast<size_t>(activeString)].isOpen) return 0.0;
        const bool slur = activeGesture == BowGestureType::SameBowFingerChange;
        // The left hand can take time over a large shift in a singing
        // line. Leave short passing notes and open strings clean.
        const double duration = slur ? std::min(0.095, 0.39 * recentIoiSec) + 0.071 * positionShift
                                     : shortStroke ? 0.076 : 0.126;
        const double left = std::max(0.0, 1.0 - noteElapsedSec / duration);
        const double reach = slur ? std::clamp(-0.28 * approachSt, -0.82, 0.58)
            : std::abs(approachSt) < 0.01 ? -0.25 : std::clamp(-0.07 - 0.106 * approachSt, -0.52, 0.35);
        // Reuse the note's seeded deviation, which already includes Humanize.
        return std::min(1.0, 3.0 * humanize) * left * left * reach * (1.0 + 1.35 * positionShift)
             + std::clamp(0.063 * pitchCents, -0.08, 0.08) * (0.45 + 0.55 * left);
    }

    // One bow can lean on two adjacent strings. Roll a larger chord
    // from the bottom pair to the top pair, then release the attack
    // weight. Keep the notes alive for their individual MIDI releases.
    [[nodiscard]] double chordWeight(double t) const noexcept {
        if (chordSize <= 2) {
            if (sharedLoad == 0.0) return 1.0;
            // As the stroke settles, let the thicker string speak through
            // the upper one. Keep the attack weight the same on both.
            const double move = std::clamp((t - 0.075) / 0.31, 0.0, 1.0);
            if (soloCello)
                return 1.0 + sharedLoad * (move * (chordRank == 0 ? -0.085 : 0.21) - 0.075);
            return 1.0 + sharedLoad * (move * (chordRank == 0 ? 0.18 : -0.08) - 0.10);
        }
        const double duration = soloCello ? 0.18 - 0.087 * targetVelocity : 0.13 - 0.065 * targetVelocity;
        const double u = std::clamp(t / duration, 0.0, 1.0);
        const double roll = u * u * (3.0 - 2.0 * u);
        const double lower = chordRank == 0 ? 0.92 : chordRank == 1 ? 0.54 : 0.18;
        const double upper = chordRank == chordSize - 1 ? 0.73 : chordRank == chordSize - 2 ? 0.54 : 0.08;
        const double relief = std::clamp((t - 0.07) / 0.14, 0.0, 1.0);
        return (lower + roll * (upper - lower)) * (1.0 - (soloCello ? 0.39 : 0.68) * relief);
    }

    // The string's stable travelling-wave range compresses the difference
    // between soft and firm strokes. Restore it outside the feedback path.
    // The attack follows the finger. The swell spans the full stroke.
    [[nodiscard]] double violinProjection(double smoothing, double expressivity) noexcept {
        const double t = noteElapsedSec;
        const double touch = std::clamp((targetVelocity - 0.20) / 0.72, 0.0, 1.12);
        const double level = 0.84 + touch * (0.57 + 0.20 * touch);
        // Recover the low register's weight without driving the string
        // harder, which changes the bow's slipping regime.
        const double low = std::clamp((73.0 - targetMidi) / 15.0, 0.0, 1.0);
        const double treble = std::clamp((targetMidi - 79.0) / 10.0, 0.0, 1.0);
        const bool slur = activeGesture == BowGestureType::SameBowFingerChange;
        // An arm stroke has room to grow. The wrist unloads just before
        // the next turn. Let the sound recover if the last note is held.
        const double lift = shortStroke
            ? std::max(0.0, 1.0 - 2.0 * std::abs(t / recentIoiSec - 1.0)) : 0.0;
        const double lead = shortStroke
            ? 0.069 * bow.direction + std::clamp(0.02 * approachSt, -0.05, 0.08) : 0.0;
        const double attack = slur ? -0.031 * std::max(0.0, 1.0 - t / 0.035)
            : (0.14 + 0.60 * (touch - 0.55)) * std::max(0.0, 1.0 - t / 0.088);
        const double soft = (1.0 - touch) * std::max(0.0, 1.0 - strokeElapsedSec / 0.36);
        const double bloom = std::clamp((strokeElapsedSec - 0.05) / 0.82, 0.0, 1.0);
        const double relax = std::clamp((strokeElapsedSec - 0.85) / 1.85, 0.0, 1.0);
        const double arc = 0.45 * bloom * bloom * (3.0 - 2.0 * bloom) - 0.15 * relax;
        const double entry = slur || shortStroke ? 0.0 : std::max(0.0, 1.0 - t / 0.054);
        const double shape = attack - 0.55 * soft + arc + lead - 0.73 * lift - 0.28 * entry;
        const double target = level * chordWeight(t) * (1.0 + 0.33 * treble + 0.25 * low)
            * std::max(0.16, 1.0 + (0.46 + 1.08 * expressivity) * shape);
        if (projection <= 0.0) projection = target;
        projection += smoothing * (target - projection);
        return projection;
    }

    // Give the winding time to catch. Release some weight before a
    // short return stroke. A left-hand slur carries the arc of the arm.
    [[nodiscard]] double celloProjection(double smoothing, double expressivity) noexcept {
        const double t = noteElapsedSec;
        const double touch = std::clamp((targetVelocity - 0.30) / 0.64, 0.0, 1.06);
        const double low = std::clamp((54.0 - targetMidi) / 18.0, 0.0, 1.0);
        const bool slur = activeGesture == BowGestureType::SameBowFingerChange;
        const double lift = shortStroke
            ? std::max(0.0, 1.0 - 2.15 * std::abs(t / recentIoiSec - 1.0)) : 0.0;
        const double lead = shortStroke ? 0.044 * bow.direction : 0.0;
        // A bow travelling onto a fresh string has to establish a
        // new oscillation. A change of finger on one string does not.
        const bool transfer = slur && activeString != previousString && recentIoiSec < 0.32;
        const double attack = slur ? (transfer ? 0.36 : -0.014) * std::max(0.0, 1.0 - t / (transfer ? 0.069 : 0.044))
            : (0.29 + 0.31 * (touch - 0.50)) * std::max(0.0, 1.0 - t / 0.142);
        const double soft = (1.0 - touch) * std::max(0.0, 1.0 - strokeElapsedSec / 0.36);
        const double bloom = std::clamp((strokeElapsedSec - 0.075) / 0.75, 0.0, 1.0);
        const double relax = std::clamp((strokeElapsedSec - 0.9) / 1.7, 0.0, 1.0);
        const double arc = 0.29 * bloom * bloom * (3.0 - 2.0 * bloom) - 0.255 * relax;
        const double settle = slur || shortStroke ? 0.0 : std::max(0.0, 1.0 - t / (0.056 + 0.035 * low));
        const double shape = attack - 0.34 * soft + arc + lead - 0.31 * lift - 0.18 * settle;
        // Wound strings carry more weight. A short stopped A string
        // otherwise projects disproportionately above the piano.
        const double treble = std::clamp((targetMidi - 61.0) / 8.0, 0.0, 1.0);
        const double target = (1.51 + 0.32 * low - 0.38 * treble + (shortStroke ? 0.14 : 0.0)) * chordWeight(t)
            * std::max(0.20, 1.0 + (0.50 + expressivity) * shape);
        if (projection <= 0.0) projection = target;
        projection += smoothing * (target - projection);
        return projection;
    }

    // Two contacts share the stick's motion along the hair. Each
    // winding still has its own pressure, catch and finger damping.
    void followArm(const BowPerformer& arm) noexcept {
        bow.positionM = arm.bow.positionM;
        bow.velocityMps = arm.bow.velocityMps;
        bow.accelerationMps2 = arm.bow.accelerationMps2;
        bow.direction = arm.bow.direction;
        velMotor = arm.velMotor;
        strokeElapsedSec = arm.strokeElapsedSec;
        reversalPhase = arm.reversalPhase;
        phaseElapsedSec = arm.phaseElapsedSec;
        pendingReversalDir = arm.pendingReversalDir;
        revStartVelMps = arm.revStartVelMps;
        reversalCount = arm.reversalCount;
    }

    // Advances the complete finite-bow, 5-phase reversal, 4-string, vibrato, and correlated motor-noise
    // physics by exact time step dt (seconds; default = 1 / sampleRate). Strictly SR-invariant!
    [[nodiscard]] BowControlOutput step(double dt,
                                        const PerformerState& perf = PerformerState{},
                                        const MusicianControls& controls = MusicianControls{},
                                        double externalPitchRatio = 0.0) noexcept {
        BowControlOutput out{};
        if (!std::isfinite(dt) || dt <= 0.0) {
            dt = invSampleRate;
        }
        dt = std::min(dt, 0.05); // Guard against pathological caller stalls

        if (soloBowed() && (chordSize == 2 || sharedLoad > 0.0)) {
            const double target = chordSize == 2 ? 1.0 : 0.0;
            sharedLoad += std::min(dt * 26.0, 1.0) * (target - sharedLoad);
            if (sharedLoad < 1.0e-7) sharedLoad = 0.0;
        }
        noteElapsedSec += dt;
        strokeElapsedSec += dt;
        timeSinceLastOnsetSec += dt;

        // 1. Decay transient gesture envelopes & residual vibration on all 4 persistent strings
        const double crossDecay = std::exp(-dt / 0.028);
        const double fingerDecay = std::exp(-dt / 0.020);
        const double catchDecay = std::exp(-dt / (instrument == BowedInstrumentType::Cello ? 0.035 : 0.024));
        stringCrossingEnv = chimerax::dsp::flushDenormal(stringCrossingEnv * crossDecay);
        fingerTransitionEnv = chimerax::dsp::flushDenormal(fingerTransitionEnv * fingerDecay);
        catchImpulseEnv = chimerax::dsp::flushDenormal(catchImpulseEnv * catchDecay);
        if (stringCrossingEnv < 1.0e-5) stringCrossingEnv = 0.0;
        if (fingerTransitionEnv < 1.0e-5) fingerTransitionEnv = 0.0;
        if (catchImpulseEnv < 1.0e-5) catchImpulseEnv = 0.0;

        for (int s = 0; s < kNumStrings; ++s) {
            auto& st = strings[static_cast<size_t>(s)];
            const double rDecay = std::exp(-dt / std::max(0.08, st.freeDecayTauSec));
            if (s == activeString && bow.normalForceN > 0.02) {
                st.residualEnergy = std::min(1.0, st.residualEnergy + (1.0 - st.residualEnergy) * (1.0 - std::exp(-dt / 0.045)));
                st.bowContactWeight = 1.0 - 0.45 * stringCrossingEnv;
            } else {
                st.residualEnergy = chimerax::dsp::flushDenormal(st.residualEnergy * rDecay);
                if (s == previousString && stringCrossingEnv > 1.0e-4) {
                    st.bowContactWeight = 0.45 * stringCrossingEnv;
                } else {
                    st.bowContactWeight = 0.0;
                }
            }
            out.stringResidual[static_cast<size_t>(s)] = st.residualEnergy;
        }

        // 2. Correlated BowMotorNoise (strictly zero when controls.movement <= 0.0!)
        const double safeMove = finiteClamp(controls.movement, 0.0, 1.0, 0.0);
        const double safePrec = finiteClamp(controls.precision, 0.0, 1.0, 0.5);
        const double safeExpr = finiteClamp(controls.expression, 0.0, 1.0, 0.5);
        const double safePhrasePos = finiteClamp(perf.phrasePosition, 0.0, 1.0, 0.0);
        const double idNoiseScale = finiteClamp(perf.performerIdentity.motorNoiseScale(), 0.0, 3.0, 0.4);
        const double noiseScale = safeMove * idNoiseScale
            * std::clamp(1.25 - 0.55 * safePrec, 0.35, 1.35);
        const BowNoiseOutput mNoise = motorNoise.step(dt, noiseScale);

        // 3. Natural frog-to-tip bow-stick weight asymmetry & finite-bow phrasing arc
        const double normPos = std::clamp(bow.positionM / std::max(0.1, bow.lengthM), 0.0, 1.0);
        // Natural bow stick feels heavier near frog (+14%) and lighter near tip (-12%)
        const double stickWeightFactor = 1.14 - 0.26 * normPos;
        // Phrase & natural stroke bow-speed arch (slightly fuller in mid-stroke, tapering organically)
        const double midStrokeArch = 0.90 + 0.16 * std::sin(chimerax::dsp::kPi * normPos);

        // 4. Compute desired instantaneous bow velocity & normal force from gesture + universal finite-bow 5-phase reversal
        double desiredVelMps = 0.0;
        double desiredForceN = 0.0;

        const double phraseSwell = 1.0 + 0.14 * safeExpr * std::sin(chimerax::dsp::kPi * safePhrasePos);
        // The wrist gives the stroke some speed as the initial load comes off.
        // Peak after one half-decay of the catch, later for a heavier string.
        const double transfer = 4.0 * catchImpulseEnv * (1.0 - catchImpulseEnv);
        // Shorten the outward stroke and spend more hair coming back to
        // the balance point, so unequal groups don't force a mid-note turn.
        double balance = 1.0;
        if (soloBowed()) {
            const double towardBalance = bow.direction * 1.35 * (0.28 - bow.positionM);
            balance += normalViolin ? std::clamp(towardBalance, -0.18, 0.06)
                                    : std::clamp(towardBalance, -0.30, 0.08);
        }
        // Release a little weight towards the end of a quick stroke.
        // Leave the string speaking if the next note turns out to be long.
        const double easeOff = shortStroke
            ? std::clamp((noteElapsedSec / recentIoiSec - 0.50) * 2.0, 0.0, 1.0) : 0.0;
        // On a sustained note spend the first part of the bow freely,
        // then save hair and relax the load together.
        const double reserve = soloBowed() ? std::clamp((strokeElapsedSec - 0.20) / 0.32, 0.0, 1.0) : 0.0;
        const double draw = reserve * reserve * (3.0 - 2.0 * reserve);
        // Settle the weight early, then accelerate into the sustained note.
        // On a slow draw conserve hair at the start instead of fading away.
        const double speedArc = soloCello ? 0.73 + 0.18 * draw : 1.0 - (normalViolin ? 0.22 : 0.30) * draw;
        const double steadySpeed = (speedArc - (normalViolin ? 0.27 : 0.10) * easeOff) * balance * baseTargetVelMps * midStrokeArch * phraseSwell
                                 * (1.0 + ((soloCello ? 0.15 : 0.08) + 0.09 * safeExpr) * transfer);
        const double steadyForce = (1.0 - (normalViolin ? 0.22 : 0.10) * easeOff - (soloCello ? 0.10 : 0.19) * draw)
                                 * baseTargetForceN * stickWeightFactor * (0.94 + 0.12 * phraseSwell);

        if (!noteHeld) {
            // Smooth bow lift / release: zero velocity & zero normal force so string rings freely!
            reversalPhase = ReversalPhase::Idle;
            desiredVelMps = 0.0;
            desiredForceN = 0.0;
        } else if (activeGesture == BowGestureType::Spiccato) {
            // Off-string spiccato bounce: parabolic contact window, then bow lifts completely off string!
            if (noteElapsedSec < spiccatoContactSec) {
                const double u = noteElapsedSec / std::max(0.005, spiccatoContactSec);
                const double arch = std::sin(chimerax::dsp::kPi * u);
                const double forceArch = arch * std::sqrt(std::max(0.0, arch));
                // Gentle centering bias around balance point (0.25 m) prevents boundary drift without teleporting
                const double centerBias = std::clamp((0.25 - bow.positionM) * 0.65, -0.10, 0.10);
                desiredVelMps = static_cast<double>(bow.direction) * baseTargetVelMps * (0.35 + 0.95 * arch) + centerBias;
                desiredForceN = baseTargetForceN * forceArch * stickWeightFactor;
            } else {
                // Bow airborne! Zero normal force -> free acoustic ring-out between bounces
                desiredVelMps = 0.0;
                desiredForceN = 0.0;
            }
        } else {
            // All on-string gestures execute explicit note-onset reversals cleanly without
            // forcing an uncommanded mid-note turnaround while a single note is held.
            if (reversalPhase != ReversalPhase::Idle) {
                // Execute exact 5-Phase Physical Bow Reversal where Reversal coincides with true v == 0 zero-crossing!
                phaseElapsedSec += dt;
                switch (reversalPhase) {
                    case ReversalPhase::Preparation: {
                        // Phase 1 (20-60 ms): subtle normal-force relief & wrist preparation before deceleration
                        const double u = std::clamp(phaseElapsedSec / prepDurSec, 0.0, 1.0);
                        const double ease = 0.5 - 0.5 * std::cos(chimerax::dsp::kPi * u);
                        desiredVelMps = static_cast<double>(bow.direction) * steadySpeed * (1.0 - 0.22 * ease);
                        desiredForceN = steadyForce * (1.0 - 0.26 * ease);
                        if (phaseElapsedSec >= prepDurSec) {
                            revStartVelMps = bow.velocityMps;
                            reversalPhase = ReversalPhase::Deceleration;
                            phaseElapsedSec = 0.0;
                        }
                        break;
                    }
                    case ReversalPhase::Deceleration: {
                        // Phase 2 (10-50 ms): smooth deceleration to true physical zero-crossing (< 0.004 m/s).
                        // Target ramps to 0 by 45% of decelDurSec so critically-damped velMotor settles smoothly
                        // below 0.004 m/s with ZERO hard velocity discontinuity at Reversal entry!
                        const double u = std::clamp(phaseElapsedSec / std::max(0.004, 0.45 * decelDurSec), 0.0, 1.0);
                        const double cosRem = 0.5 * (1.0 + std::cos(chimerax::dsp::kPi * u));
                        desiredVelMps = revStartVelMps * cosRem;
                        desiredForceN = steadyForce * (0.42 + 0.32 * cosRem);
                        const bool reachedZero = (std::abs(bow.velocityMps) <= 0.004)
                                              || (revStartVelMps > 0.0 && bow.velocityMps <= 0.0)
                                              || (revStartVelMps < 0.0 && bow.velocityMps >= 0.0);
                        if ((phaseElapsedSec >= 0.50 * decelDurSec && reachedZero)
                            || (phaseElapsedSec >= decelDurSec + 0.020)) {
                            velMotor.snap(0.0);
                            bow.velocityMps = 0.0;
                            bow.direction = pendingReversalDir;
                            reversalPhase = ReversalPhase::Reversal;
                            phaseElapsedSec = 0.0;
                        }
                        break;
                    }
                    case ReversalPhase::Reversal: {
                        // Phase 3 (2-15 ms): exact physical zero-crossing! v == 0, string rings freely, rosin cools
                        const double revForceScale = (activeGesture == BowGestureType::Detache) ? 0.22 : 0.44;
                        velMotor.snap(0.0);
                        desiredVelMps = 0.0;
                        desiredForceN = std::max(0.05, steadyForce * revForceScale);
                        bow.rosinTemperature = chimerax::dsp::flushDenormal(bow.rosinTemperature * std::exp(-dt / 0.008));
                        if (phaseElapsedSec >= revDurSec) {
                            reversalPhase = ReversalPhase::ReEngagement;
                            phaseElapsedSec = 0.0;
                            catchImpulseEnv = std::max(catchImpulseEnv, 0.62);
                        }
                        break;
                    }
                    case ReversalPhase::ReEngagement: {
                        // Phase 4 (10-40 ms): new-direction acceleration from exact v == 0 + firm tactile rosin catch bite!
                        const double u = std::clamp(phaseElapsedSec / reEngageDurSec, 0.0, 1.0);
                        const double ramp = 0.5 - 0.5 * std::cos(chimerax::dsp::kPi * u);
                        const double bite = std::sin(chimerax::dsp::kPi * u);
                        desiredVelMps = static_cast<double>(bow.direction) * steadySpeed * (1.06 * ramp + 0.12 * bite);
                        desiredForceN = steadyForce * (0.44 + 0.64 * ramp + 0.35 * bite);
                        if (phaseElapsedSec >= reEngageDurSec) {
                            reversalPhase = ReversalPhase::Stabilization;
                            phaseElapsedSec = 0.0;
                        }
                        break;
                    }
                    case ReversalPhase::Stabilization: {
                        // Phase 5 (20-100 ms): smooth settling into steady Helmholtz stroke
                        const double u = std::clamp(phaseElapsedSec / stabDurSec, 0.0, 1.0);
                        const double settle = 0.5 - 0.5 * std::cos(chimerax::dsp::kPi * u);
                        desiredVelMps = static_cast<double>(bow.direction) * steadySpeed * (1.0 + 0.06 * (1.0 - settle));
                        desiredForceN = steadyForce * (1.08 - 0.08 * settle);
                        if (phaseElapsedSec >= stabDurSec) {
                            reversalPhase = ReversalPhase::Idle;
                            phaseElapsedSec = 0.0;
                        }
                        break;
                    }
                    case ReversalPhase::Idle:
                    default:
                        break;
                }
            } else if (activeGesture == BowGestureType::Martele) {
                // Martele: brief high-pressure static bite, then explosive stroke & tapering release!
                if (noteElapsedSec < martelePreloadSec) {
                    desiredVelMps = static_cast<double>(bow.direction) * 0.015;
                    desiredForceN = baseTargetForceN * 1.48 * stickWeightFactor;
                } else {
                    const double tAfter = noteElapsedSec - martelePreloadSec;
                    const double burst = std::exp(-tAfter / 0.11);
                    desiredVelMps = static_cast<double>(bow.direction) * baseTargetVelMps * (0.28 + 0.95 * burst);
                    desiredForceN = baseTargetForceN * (0.32 + 0.78 * burst) * stickWeightFactor;
                }
            } else if (activeGesture == BowGestureType::Tremolo) {
                // Continuous rapid light reversals with gentle drift toward upper half (0.46 m), never teleporting!
                tremoloTimerSec += dt;
                if (tremoloTimerSec >= tremoloPeriodSec) {
                    tremoloTimerSec -= tremoloPeriodSec;
                    bow.direction = -bow.direction;
                    catchImpulseEnv = std::max(catchImpulseEnv, 0.25);
                }
                const double u = std::clamp(tremoloTimerSec / std::max(0.02, tremoloPeriodSec), 0.0, 1.0);
                const double sinArc = std::sin(chimerax::dsp::kPi * u);
                const double upperDrift = std::clamp((0.46 - bow.positionM) * 0.35, -0.06, 0.06);
                desiredVelMps = static_cast<double>(bow.direction) * baseTargetVelMps * (0.18 + 0.92 * sinArc) + upperDrift;
                desiredForceN = baseTargetForceN * (0.72 + 0.35 * sinArc) * stickWeightFactor;
            } else {
                // Normal continuous / connected stroke with brief string-crossing force dip
                const double crossDip = 1.0 - (soloCello ? 0.10 : 0.46) * stringCrossingEnv;
                desiredVelMps = static_cast<double>(bow.direction) * steadySpeed * (1.0 - (soloCello ? 0.025 : 0.27) * stringCrossingEnv);
                desiredForceN = steadyForce * crossDip;
            }
        }

        // Ride a crescendo with more speed and weight nearer the bridge.
        // Keep enough motion at the heel to resume without a second attack.
        double targetBeta = baseTargetBeta;
        if (soloCello) {
            // The arm gives up weight along with speed during a diminuendo.
            // Pull the contact point towards the fingerboard at light load.
            const double effort = 0.64 * (expression - 0.75) + 0.41 * (targetVelocity - 0.73);
            const double catchUp = activeGesture == BowGestureType::SameBowFingerChange
                ? 0.0 : std::max(0.0, 1.0 - noteElapsedSec / 0.13);
            desiredVelMps *= 1.0 + 0.28 * effort + 0.105 * catchUp;
            desiredForceN *= 1.0 + 0.27 * effort + 0.043 * catchUp;
            // Start the heavy C winding a little farther from the bridge
            // and sink into it to avoid two slips per period. Ease off as
            // the bow moves, staying farther up the string for a quiet draw.
            // A slur or a reversal already has a travelling wave.
            if (activeString == 0 && activeGesture == BowGestureType::NewStroke) {
                desiredForceN *= 1.0 + 0.48 * catchUp;
                const double quiet = std::clamp(0.65 - targetVelocity, 0.0, 0.32);
                targetBeta *= 1.0 + 0.20 * catchUp + 0.50 * quiet;
            }
            targetBeta *= 1.0 - 0.32 * effort + 0.018 * catchUp;
        } else if (normalViolin) {
            const double effort = 0.70 * (targetVelocity - 0.73) + 0.55 * (expression - 0.78);
            const double onset = activeGesture == BowGestureType::SameBowFingerChange
                ? 0.0 : std::max(0.0, 1.0 - noteElapsedSec / 0.12);
            desiredVelMps *= 1.0 + 0.28 * effort + 0.10 * onset - 0.08 * (1.0 - expression);
            desiredForceN *= 1.0 + 0.18 * effort + 0.085 * onset - 0.108 * (1.0 - expression);
            targetBeta *= 1.0 - 0.30 * effort + 0.06 * onset;
        }

        // 5. Apply correlated BowMotorNoise into velocity, normal force, and beta simultaneously!
        const double noiseActive = (desiredForceN > 0.01 && reversalPhase != ReversalPhase::Reversal) ? 1.0 : 0.0;
        double velTargetNoisy = desiredVelMps * (1.0 + (soloCello ? 0.081 : 0.055) * mNoise.velocity * noiseActive);
        const double forceTargetNoisy = std::max(0.0, desiredForceN * (1.0 + 0.068 * mNoise.pressure * noiseActive));
        const double betaTargetNoisy = std::clamp(targetBeta + (soloCello ? 0.016 : 0.012) * mNoise.beta * noiseActive, 0.062, 0.340);

        // Adaptive mechanical tracking bandwidth: brisk critically-damped tracking during 5-phase reversals
        // & spiccato bounces prevents double-smoothing or negative-overshoot bounce when lifting off string!
        const bool isFastPhase = (reversalPhase != ReversalPhase::Idle)
                              || (activeGesture == BowGestureType::Spiccato)
                              || (activeGesture == BowGestureType::Martele);
        const double vRespMs = (reversalPhase == ReversalPhase::Deceleration)
            ? ((instrument == BowedInstrumentType::Cello) ? 8.5 : 5.5)
            : (isFastPhase
                ? ((instrument == BowedInstrumentType::Cello) ? 13.0 : 9.0)
                : ((instrument == BowedInstrumentType::Cello) ? 38.0 : 28.0));
        const double fRespMs = isFastPhase
            ? ((instrument == BowedInstrumentType::Cello) ? 13.0 : 8.0)
            : ((instrument == BowedInstrumentType::Cello) ? 28.0 : 20.0);
        const bool quickTurn = (shortStroke && isFastPhase) || (soloCello && reversalPhase != ReversalPhase::Idle);
        // The wrist starts a resting bow before the forearm takes over.
        const bool starting = soloBowed() && noteHeld && !isFastPhase && strokeElapsedSec < 0.045;
        const double startMs = normalViolin ? 11.0 : 12.0;
        velMotor.setResponseTimeMs(quickTurn ? 3.5 : (starting ? startMs : vRespMs), 1.00);
        // Lift the hair before losing tangential speed. Leaving weight on
        // the stationary string damps the open pedal at every crossing.
        // Seat the hair as the wrist accelerates. A slower pressure ramp
        // leaves the first few cycles slipping under a fast, light bow.
        const bool seatHair = starting && (normalViolin || activeGesture == BowGestureType::NewStroke);
        const bool liftHair = soloBowed() && !noteHeld;
        forceMotor.setResponseTimeMs(liftHair ? 6.0 : (seatHair ? startMs : fRespMs), 1.00);

        // Step biomechanical ODEs (exact continuous-time)
        const double prevVelMps = bow.velocityMps;
        if (reversalPhase == ReversalPhase::Reversal) {
            velTargetNoisy = 0.0;
        }
        velMotor.setTarget(velTargetNoisy);
        forceMotor.setTarget(forceTargetNoisy);
        betaMotor.setTarget(betaTargetNoisy);
        double newVelMps = (reversalPhase == ReversalPhase::Reversal)
            ? 0.0
            : std::clamp(velMotor.step(dt), -1.80, 1.80);
        double newForceN = std::max(0.0, forceMotor.step(dt));
        if (desiredForceN <= 1.0e-6 && newForceN < 0.006) {
            forceMotor.snap(0.0);
            newForceN = 0.0;
        }
        const double newBeta = std::clamp(betaMotor.step(dt), 0.062, 0.360);

        // Integrate finite bow position smoothly across the usable hair [kFrogMarginM, lengthM - kTipMarginM].
        // Over the main stroke (rem >= kEndTaperM), kinematics are exact trapezoidal integration.
        // On extended sustained notes, position glides asymptotically into the end margin (exact continuous-time
        // exponential -> C1-smooth and SR-invariant) without braking bow velocity or triggering a mid-note
        // second attack, while canContinueStroke() still sees the bow is near the end for the next connected note.
        const double loPos = kFrogMarginM;
        const double hiPos = std::max(loPos + 0.05, bow.lengthM - kTipMarginM);
        constexpr double kEndTaperM = 0.08;
        const double meanVel = 0.5 * (prevVelMps + newVelMps);
        double nextPosM = bow.positionM;
        if (meanVel > 0.0) {
            if (nextPosM < hiPos) {
                const double rem = hiPos - nextPosM;
                if (rem >= kEndTaperM) {
                    nextPosM += meanVel * dt;
                    if (nextPosM > hiPos - kEndTaperM) {
                        const double over = nextPosM - (hiPos - kEndTaperM);
                        nextPosM = hiPos - kEndTaperM * std::exp(-over / kEndTaperM);
                    }
                } else {
                    nextPosM = hiPos - rem * std::exp(-(meanVel * dt) / kEndTaperM);
                }
            }
        } else if (meanVel < 0.0) {
            if (nextPosM > loPos) {
                const double rem = nextPosM - loPos;
                if (rem >= kEndTaperM) {
                    nextPosM += meanVel * dt;
                    if (nextPosM < loPos + kEndTaperM) {
                        const double over = (loPos + kEndTaperM) - nextPosM;
                        nextPosM = loPos + kEndTaperM * std::exp(-over / kEndTaperM);
                    }
                } else {
                    nextPosM = loPos + rem * std::exp((meanVel * dt) / kEndTaperM);
                }
            }
        }
        nextPosM = std::clamp(nextPosM, 0.0, bow.lengthM);
        bow.accelerationMps2 = chimerax::dsp::flushDenormal((newVelMps - prevVelMps) / dt);
        bow.velocityMps = chimerax::dsp::flushDenormal(newVelMps);
        bow.normalForceN = chimerax::dsp::flushDenormal(newForceN);
        bow.positionM = nextPosM;
        bow.bridgeDistanceM = newBeta * nominalStringLengthM;
        // Hair compliance softens slightly near tip and under lower screw tension
        bow.hairCompliance = std::clamp((1.0 / std::max(0.5, bow.hairTension)) * (0.90 + 0.22 * normPos), 0.55, 1.70);

        // Solo cello receives solved contact heat from the string after scattering.
        if (!soloCello) {
            const double powerProxy = std::min(1.0, std::abs(bow.velocityMps) * bow.normalForceN * 1.45);
            const double rosinTau = (powerProxy > bow.rosinTemperature) ? 0.012 : 0.045;
            bow.rosinTemperature = chimerax::dsp::flushDenormal(
                bow.rosinTemperature + (powerProxy - bow.rosinTemperature) * (-std::expm1(-dt / rosinTau)));
        }

        // 6. Pitch & Physical Finger-Length Vibrato (strictly zero on open strings!)
        const double curMidi = std::clamp(pitchMotor.step(dt), 12.0, 120.0);
        const double nomHz = chimerax::dsp::midiToHz(static_cast<int>(std::floor(curMidi)),
                                                     curMidi - std::floor(curMidi));
        const auto& st = strings[static_cast<size_t>(activeString)];

        // Short-note suppression + delayed onset + open-string hard lockout!
        const bool vibAllowed = noteHeld
            && !st.isOpen
            && (activeGesture != BowGestureType::Spiccato)
            && (activeGesture != BowGestureType::Harmonic)
            && (safeExpr > 0.02);

        // Short-note suppression uses max(recentIoiSec, noteElapsedSec) so sustained notes after fast notes bloom cleanly!
        const double effDurSec = std::max(recentIoiSec, noteElapsedSec);
        const double shortNoteGate = std::clamp((effDurSec - 0.11) / 0.14, 0.0, 1.0);
        const double onsetGate = (noteElapsedSec > vibDelaySec)
            ? std::clamp((noteElapsedSec - vibDelaySec) / 0.22, 0.0, 1.0)
            : 0.0;
        const double vibTargetEnv = vibAllowed ? (shortNoteGate * onsetGate) : 0.0;
        const double vibEnvTau = (vibTargetEnv > vibEnv) ? 0.095 : 0.035;
        vibEnv = chimerax::dsp::flushDenormal(vibEnv + (vibTargetEnv - vibEnv) * (-std::expm1(-dt / vibEnvTau)));

        // The voice owns the delayed gesture. Use the same instantaneous
        // displacement for finger-pad losses, including during its release.
        if (externalPitchRatio > 0.0 && std::isfinite(externalPitchRatio)) {
            vibCurrentLengthRatio = st.isOpen ? 1.0 : 1.0 / std::clamp(externalPitchRatio, 0.94, 1.06);
            // About 0.14 additional damping at a 20-cent excursion.
            vibCurrentDampCouple = std::min(0.30, 12.0 * std::abs(1.0 - vibCurrentLengthRatio));
        } else if (!vibAllowed || st.isOpen || vibEnv < 1.0e-5) {
            vibCurrentLengthRatio = 1.0;
            vibCurrentDampCouple = 0.0;
        } else {
            const double rateWander = (noiseScale > 0.0) ? vibRateWander.step(dt, vibRng) : 0.0;
            const double idVibRate = finiteClamp(perf.performerIdentity.vibratoRate, 2.0, 10.0, 5.6);
            const double idVibSemi = finiteClamp(perf.performerIdentity.vibratoDepthSemitones(), 0.0, 1.0, 0.25);
            const double vibRateHz = std::clamp(
                idVibRate * (0.94 + 0.06 * vibEnv + 0.045 * rateWander * std::min(1.0, noiseScale)),
                3.5, 8.2);
            vibPhaseRad += chimerax::dsp::kTwoPi * vibRateHz * dt;
            if (vibPhaseRad >= chimerax::dsp::kTwoPi) {
                vibPhaseRad -= chimerax::dsp::kTwoPi;
            }

            // Asymmetric fingertip roll (violin/cello vibrato dips slightly wider below pitch than above)
            const double asymWave = std::sin(vibPhaseRad) - 0.16 * std::sin(2.0 * vibPhaseRad) - 0.08;
            // Phrase-varying amplitude (peaks mid-phrase, scaled by PerformerIdentity & controls.expression)
            const double phraseScale = 0.72 + 0.48 * std::sin(chimerax::dsp::kPi * safePhrasePos);
            const double maxSemi = idVibSemi * (0.35 + 0.95 * safeExpr) * phraseScale;
            // Let the finger roll narrow through the wrist turn without resetting phase.
            const double turnDepth = 0.78 + 0.22 * std::min(1.0, std::abs(bow.velocityMps) / 0.16);
            const double semiDelta = maxSemi * vibEnv * turnDepth * asymWave;
            // Physical length ratio L_eff / L_nom = 2^(-semiDelta / 12) so f_eff = f0 / (L_eff / L_nom) = f0 * 2^(semiDelta/12)
            vibCurrentLengthRatio = std::clamp(std::pow(2.0, -semiDelta / 12.0), 0.94, 1.06);
            // Coupled fingertip pad damping modulation as finger rolls on string
            vibCurrentDampCouple = 0.14 * vibEnv * std::abs(asymWave);
        }

        // Continuous left-hand fingertip damping: strictly 0.0 on open strings!
        // Higher stopped positions on the fingerboard have shorter speaking length -> proportionally higher finger damping!
        const double stopDampBase = st.isOpen
            ? 0.0
            : std::clamp(0.16 + 0.022 * st.stopSemitones, 0.16, 0.65);
        const double totalFingerDamp = st.isOpen
            ? 0.0
            : std::clamp(stopDampBase + 0.35 * fingerTransitionEnv + vibCurrentDampCouple, 0.0, 1.0);

        // 7. Pack BowControlOutput
        out.bowVelocityMps = bow.velocityMps;
        out.normalForceN = bow.normalForceN;
        out.beta = newBeta;
        out.hairCompliance = bow.hairCompliance;
        out.rosinTemperature = bow.rosinTemperature;
        out.stringGaugeScale = st.gaugeScale;
        out.fingerDamping = totalFingerDamp;
        out.vibratoLengthRatio = vibCurrentLengthRatio;
        out.harmonicNodeDamp = harmonicNodeEnv;
        out.catchImpulse = catchImpulseEnv;
        out.triggerXdlSwitch = pendingXdlSwitch;
        pendingXdlSwitch = false;

        out.nominalHz = nomHz;
        out.effectiveHz = nomHz / vibCurrentLengthRatio;
        out.activeStringIndex = activeString;
        out.previousStringIndex = previousString;
        out.isOpenString = st.isOpen;
        out.bowPositionM = bow.positionM;
        out.bowDirection = bow.direction;
        out.reversalPhase = reversalPhase;
        out.activeGesture = activeGesture;
        out.stringCrossingOverlap = stringCrossingEnv;
        out.previousStringResidual = strings[static_cast<size_t>(previousString)].residualEnergy;
        return out;
    }
};

} // namespace chimera::perf
