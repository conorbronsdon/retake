#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "../dsp_utils.hpp"
#include "expressive_trajectory.hpp"
#include "motor_noise.hpp"
#include "performer_state.hpp"

namespace chimera::perf {

// ============================================================================
// VocalPerformer: 4-Singer Independent Choral Articulation & Breath Engine
//   - Models 4 persistent choral singers feeding dual physical KL vocal tracts:
//       * Asynchronous onset timing (10..65 ms) AND staggered release tails (25..140 ms)
//       * Individual lung breath reserves & staggered micro-breath intakes on long holds
//       * Gently diverging asynchronous vowel trajectories (/a/e/i/o/u/ micro-drift)
//       * Subtle soft onset consonants (/h/ aspiration burst, /m/ brief nasal touch,
//         soft-glottal R_d bloom)
//       * Persistent zero-mean pitch tendencies (+/-3..6 ct) & individual vocal effort curves
//   - Strictly zero-alloc, SR/control-rate invariant, RT-safe, deterministic at movement == 0.
// ============================================================================
struct VocalPerformer {
    static constexpr int kNumSingers = 4;
    static constexpr int kNumTracts  = 2;

    enum class OnsetConsonant : uint8_t {
        SoftH = 0,     // Gentle aspirated /h/ breath-initiated onset
        SoftM = 1,     // Brief bilabial/nasal /m/ hum touch into vowel
        SoftGlottal = 2 // Soft breathy-to-modal glottal adduction
    };

    struct SingerIdentity {
        double pitchTendencyCents; // Persistent zero-mean ensemble pitch tendency (ct)
        double vibRateHz;          // Individual vibrato rate (Hz)
        double vibDepthScale;      // Individual vibrato depth scaling
        double vibInitPhase;       // Initial vibrato phase [0..1)
        double vibDelaySec;        // Vibrato onset bloom delay (s)
        double onsetDelaySec;      // Asynchronous entrance delay (10..65 ms)
        double onsetTauSec;        // Individual glottal onset rise tau (s)
        double releaseDelaySec;    // Asynchronous release hold before fading (s)
        double releaseTailSec;     // Asynchronous release decay tau (25..140 ms)
        double effortBias;         // Individual vocal effort multiplier
        double rdOffset;           // Individual glottal R_d voice-quality offset
        double breathScale;        // Individual aspiration breathiness multiplier
        double tiltScale;          // Individual glottal spectral-tilt cutoff scale
        double vowelBias;          // Baseline vowel position offset along /a/e/i/o/u/
        double vowelDriftSpan;     // Amplitude of asynchronous vowel evolution
        double vowelWanderHz;      // Slow organic vowel trajectory rate (Hz)
        double breathCapacitySec;  // Lung phrase capacity before staggered micro-breath (s)
        double initBreathReserve;  // Staggered initial lung reserve so singers don't breathe together
        double effortMotorMs;      // Biomechanical lung-effort response time (ms)
        double vowelMotorMs;       // Biomechanical vocal-tract adjustment time (ms)
        OnsetConsonant consonant;  // Default soft onset consonant color
        uint64_t rngSeed;          // Deterministic per-singer PRNG seed
        int tractIdx;              // Physical KL vocal tract assignment (0 or 1)
    };

    // Exact zero-mean pitch tendencies (-5.0 + 1.8 + 5.6 - 2.4 = 0.0 ct -> concert pitch!)
    // Staggered onset delays (10..62 ms) & single-exponential staggered release tails (delay 12..62ms + tau 22..86ms)
    static constexpr std::array<SingerIdentity, kNumSingers> kSingerIdentities = {{
        // Singer 0: Warm Alto/Baritone anchor — earliest entrance (10 ms), earliest release (12ms + 22ms tau), longest breath
        { -5.0, 4.74, 0.88, 0.11, 0.17, 0.010, 0.028, 0.012, 0.022, 0.94, +0.10, 1.12, 0.90,
          -0.052, 0.072, 0.18, 6.40, 0.98,  78.0,  82.0, OnsetConsonant::SoftH,       0x564F43305F565032ULL, 0 },
        // Singer 1: Core Lyric Lead — 2nd entrance (25 ms), mid release (26ms + 42ms tau), subtle /m/ hum touch
        { +1.8, 5.31, 1.04, 0.37, 0.22, 0.025, 0.038, 0.026, 0.042, 1.07, -0.08, 0.90, 1.06,
          +0.018, 0.088, 0.25, 5.40, 0.88,  66.0,  68.0, OnsetConsonant::SoftM,       0x564F43315F565032ULL, 1 },
        // Singer 2: Bright Tenor/Soprano — 3rd entrance (44 ms), late release (44ms + 64ms tau)
        { +5.6, 5.89, 1.12, 0.64, 0.28, 0.044, 0.048, 0.044, 0.064, 1.04, -0.04, 0.98, 1.12,
          +0.058, 0.094, 0.31, 4.60, 0.80,  72.0,  76.0, OnsetConsonant::SoftGlottal, 0x564F43325F565032ULL, 1 },
        // Singer 3: Airy Soft Blend — latest entrance (62 ms), longest floating release (62ms + 86ms tau), earliest micro-breath
        { -2.4, 6.32, 0.96, 0.89, 0.34, 0.062, 0.058, 0.062, 0.086, 0.92, +0.20, 1.36, 0.86,
          -0.024, 0.106, 0.15, 4.20, 0.68,  92.0,  96.0, OnsetConsonant::SoftH,       0x564F43335F565032ULL, 0 }
    }};

    struct SingerState {
        MotorState effortMotor{};
        MotorState vowelMotor{};
        OrnsteinUhlenbeck pitchOu{};
        OrnsteinUhlenbeck effortOu{};
        OrnsteinUhlenbeck vowelOu{};
        GaussianRng rng{};

        // Persistent note & staggered breathing state
        double onsetEnv = 0.0;
        double releaseEnv = 0.0;
        double releaseStartLevel = 0.0;
        double peakNoteEnv = 0.0;
        double noteTimeSec = 0.0;
        double releaseTimeSec = 0.0;
        bool releasing = false;

        // Individual onset/release timing offsets (perturbed slightly on noteOn when movement > 0)
        double effOnsetDelaySec = 0.02;
        double effReleaseDelaySec = 0.03;
        double effReleaseTailSec = 0.07;
        double noteVowelTargetOffset = 0.0;
        double notePitchBiasCents = 0.0;
        double noteConsonantGain = 1.0;

        // Asynchronous lung reserve & staggered micro-breath intake
        double breathReserve = 0.90;
        bool takingBreath = false;
        double breathTimerSec = 0.0;
        double breathDuckEnv = 1.0;

        // Organic slow phase clocks (exact continuous-time)
        double vibPhase = 0.0;
        double vowelPhase = 0.0;
        double subglottalPhase = 0.0;

        // Consonant transient envelopes
        double consonantAspEnv = 0.0;
        double consonantNasalEnv = 0.0;
        bool consonantFired = false;

        void reset(const SingerIdentity& id, uint64_t extraSeed = 0ULL) noexcept {
            effortMotor = MotorState::lungPressure(id.effortMotorMs, 0.0);
            vowelMotor  = MotorState::vocalTract(id.vowelMotorMs, id.vowelBias);
            pitchOu.configure(0.62, 1.0);
            effortOu.configure(0.46, 1.0);
            vowelOu.configure(1.65, 1.0);
            pitchOu.reset(0.0);
            effortOu.reset(0.0);
            vowelOu.reset(0.0);
            rng.seed(id.rngSeed ^ (extraSeed * 0x9E3779B97F4A7C15ULL));

            onsetEnv = 0.0;
            releaseEnv = 0.0;
            releaseStartLevel = 0.0;
            peakNoteEnv = 0.0;
            noteTimeSec = 0.0;
            releaseTimeSec = 0.0;
            releasing = false;

            effOnsetDelaySec = id.onsetDelaySec;
            effReleaseDelaySec = id.releaseDelaySec;
            effReleaseTailSec = id.releaseTailSec;
            noteVowelTargetOffset = 0.0;
            notePitchBiasCents = 0.0;
            noteConsonantGain = 1.0;

            breathReserve = id.initBreathReserve;
            takingBreath = false;
            breathTimerSec = 0.0;
            breathDuckEnv = 1.0;

            vibPhase = id.vibInitPhase;
            vowelPhase = std::fmod(id.vibInitPhase * 1.61803398875 + 0.17, 1.0);
            subglottalPhase = std::fmod(id.vibInitPhase * 0.73 + 0.31, 1.0);

            consonantAspEnv = 0.0;
            consonantNasalEnv = 0.0;
            consonantFired = false;
        }
    };

    struct SingerOutput {
        double ampGate = 0.0;          // Staggered onset * release * breath * effort envelope
        double pitchOffsetCents = 0.0; // Persistent tendency + vibrato + drift + release settle
        double rdOffset = 0.0;         // Glottal R_d adjustment (soft onset/release + breath depletion)
        double aspGain = 0.04;         // Continuous glottal aspiration + /h/ consonant burst
        double preBreath = 0.0;        // Pre-phonation / staggered breath-intake whisper cue
        double vibAmpMod = 1.0;        // Coupled vocal vibrato amplitude shimmer
        double subglottalFluct = 0.0;  // Slow subglottal breath-pressure fluctuation
        double vowelOffset = 0.0;      // Singer's individual vowel trajectory offset
        double effortLevel = 0.0;      // Current vocal effort motor output
        double breathReserve = 1.0;    // Individual lung reserve [0..1]
        bool releasing = false;
    };

    struct EnsembleOutput {
        std::array<SingerOutput, kNumSingers> singers{};
        std::array<double, kNumTracts> tractVowelOffset{}; // Diverging asynchronous vowel trajectories
        std::array<double, kNumTracts> tractJawMod{};      // Jaw/lip opening modulation per tract
        std::array<double, kNumTracts> tractTongueMod{};   // Tongue constriction modulation per tract
        std::array<double, kNumTracts> tractNasalBump{};   // Subtle /m/ onset consonant nasal pulse
        bool anySingerActive = false;
        double maxReleaseEnv = 0.0;
    };

    PerformerState performerState{};
    MusicianControls controls{};
    std::array<SingerState, kNumSingers> singers{};
    EnsembleOutput lastOut{};

    bool gateActive = false;
    bool explicitGateMode = false;
    bool explicitReleaseRequested = false;
    double prevVoiceEnv = 0.0;
    double peakVoiceEnv = 0.0;
    double fallingTimeSec = 0.0;
    double prevMidiApprox = 60.0;
    double noteMidi = 60.0;
    double noteVelocity = 0.75;
    double movementAmount = 0.30; // 0.0 = strictly zero stochastic motor noise!
    uint64_t chordNoteCounter = 0ULL;

    [[nodiscard]] static inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    // Cached dt-dependent continuous-time exponential coefficients (recomputed ONLY when dt changes!)
    double cachedDt = -1.0;
    double cAlphaConsAsp = 0.04;
    double cAlphaConsNasal = 0.027;
    double cAlphaBreathDuckFast = 0.026;
    double cAlphaBreathDuckSlow = 0.020;
    double cAlphaBreathDuckIdle = 0.025;
    double cAlphaBreathRefill = 0.0018;
    double cAlphaIdleOnset = 0.033;
    std::array<double, kNumSingers> cAlphaOnset{};

    void updateCachedDt(double dtSec) noexcept {
        if (std::abs(dtSec - cachedDt) <= 1.0e-12) return;
        cachedDt = dtSec;
        auto exA = [dtSec](double tau) noexcept { return -std::expm1(-dtSec / std::max(1.0e-4, tau)); };
        cAlphaConsAsp       = exA(0.024);
        cAlphaConsNasal     = exA(0.036);
        cAlphaBreathDuckFast = exA(0.038);
        cAlphaBreathDuckSlow = exA(0.050);
        cAlphaBreathDuckIdle = exA(0.040);
        cAlphaBreathRefill  = exA(0.55);
        cAlphaIdleOnset     = exA(0.030);
        for (int s = 0; s < kNumSingers; ++s) {
            cAlphaOnset[static_cast<size_t>(s)] = exA(kSingerIdentities[static_cast<size_t>(s)].onsetTauSec);
        }
    }

    void reset(uint64_t seed = 0x564F43414C5F5632ULL) noexcept {
        performerState.reset(seed);
        performerState.setIdentity(PerformerIdentity::OrchestralSection());
        controls = MusicianControls::neutral();
        for (int s = 0; s < kNumSingers; ++s) {
            singers[static_cast<size_t>(s)].reset(kSingerIdentities[static_cast<size_t>(s)], seed);
        }
        lastOut = EnsembleOutput{};
        gateActive = false;
        explicitGateMode = false;
        explicitReleaseRequested = false;
        prevVoiceEnv = 0.0;
        peakVoiceEnv = 0.0;
        fallingTimeSec = 0.0;
        prevMidiApprox = 60.0;
        noteMidi = 60.0;
        noteVelocity = 0.75;
        movementAmount = 0.30;
        chordNoteCounter = 0ULL;
        cachedDt = -1.0;
    }

    void setIdentity(const PerformerIdentity& identity) noexcept {
        performerState.setIdentity(identity);
    }

    void setProfile(PerformerProfile profile) noexcept {
        performerState.setIdentity(PerformerIdentity::fromProfile(profile));
    }

    void setControls(const MusicianControls& newControls) noexcept {
        controls = newControls;
        controls.clampAll();
    }

    void setMovement(double movement01) noexcept {
        movementAmount = finiteClamp(movement01, 0.0, 1.0, 0.0);
    }

    [[nodiscard]] bool isAnySingerActive() const noexcept {
        return lastOut.anySingerActive;
    }

    // Explicit note-on hook (also invoked internally on rising voiceEnv when not in explicit gate mode)
    void onNoteOn(double midiPitch,
                  double velocity,
                  ArticulationIntent articulation = ArticulationIntent::Default,
                  bool fromExplicitCaller = true) noexcept {
        const bool connected = gateActive && (articulation == ArticulationIntent::Default
                                           || articulation == ArticulationIntent::Legato
                                           || articulation == ArticulationIntent::Tenuto);
        noteMidi = finiteClamp(midiPitch, 12.0, 120.0, 60.0);
        prevMidiApprox = noteMidi;
        noteVelocity = finiteClamp(velocity, 0.05, 1.0, 0.75);
        performerState.onNoteOn(noteMidi, noteVelocity, articulation, controls);
        gateActive = true;
        if (fromExplicitCaller) {
            explicitGateMode = true;
        }
        explicitReleaseRequested = false;
        peakVoiceEnv = 0.0;
        fallingTimeSec = 0.0;
        ++chordNoteCounter;

        const double timingLoose = 1.0 - 0.55 * performerState.performerIdentity.timingPrecision;
        const double timingSpread = 0.65 + 0.75 * timingLoose;
        const double chordPhase = std::fmod(
            std::abs(noteMidi * 0.61803398875 + static_cast<double>(chordNoteCounter & 0xFFFFULL) * 0.27182818), 1.0);

        const bool isLegato = (articulation == ArticulationIntent::Legato
                            || articulation == ArticulationIntent::Tenuto);
        const bool isAccent = (articulation == ArticulationIntent::Accent
                            || articulation == ArticulationIntent::Marcato);

        for (int s = 0; s < kNumSingers; ++s) {
            const auto& id = kSingerIdentities[static_cast<size_t>(s)];
            auto& st = singers[static_cast<size_t>(s)];

            // Deterministic per-note timing/vowel micro-variation (strictly zero jitter when movementAmount == 0)
            // Separate simultaneous parts even when fresh voices share a seed.
            const double partPhase = chimerax::dsp::kTwoPi * (chordPhase + 0.31 * s);
            const double jOn  = (movementAmount > 0.0)
                ? (0.008 * st.rng.nextNormal() + 0.038 * std::sin(partPhase)) * movementAmount : 0.0;
            const double jRel = (movementAmount > 0.0)
                ? (0.010 * st.rng.nextNormal() + 0.040 * std::cos(partPhase)) * movementAmount : 0.0;
            const double jVow = (movementAmount > 0.0) ? (st.rng.nextNormal() * 0.032  * movementAmount) : 0.0;
            const double jPit = (movementAmount > 0.0) ? (st.rng.nextNormal() * 1.15   * movementAmount) : 0.0;

            const double onsetScale = isAccent ? 0.65 : (isLegato ? 1.15 : 1.0);
            st.effOnsetDelaySec = std::clamp(id.onsetDelaySec * timingSpread * onsetScale + jOn, 0.008, 0.068);
            st.effReleaseDelaySec = std::clamp(id.releaseDelaySec * timingSpread + 0.5 * jRel, 0.008, 0.070);
            st.effReleaseTailSec  = std::clamp(id.releaseTailSec * (0.90 + 0.20 * timingSpread) + jRel, 0.018, 0.095);

            // Subtle coarticulated vowel approach: each singer starts slightly displaced and blooms asynchronously
            const double approachSign = ((s & 1) == 0) ? -1.0 : +1.0;
            st.noteVowelTargetOffset = jVow + approachSign * 0.022 * std::sin(chimerax::dsp::kTwoPi * (chordPhase + 0.23 * s));
            st.notePitchBiasCents = std::clamp(jPit, -2.2, 2.2);
            st.noteConsonantGain = (isAccent ? 1.35 : (isLegato ? 0.45 : 1.0))
                                 * (1.0 + 0.45 * movementAmount * std::sin(partPhase));

            // A held vowel crosses a pitch change without a new intake.
            // Keep the phrase clocks, lung reserve, vibrato and articulators.
            // Briefly ease adduction according to the size of the interval.
            if (connected && st.consonantFired) {
                const double leap = std::min(1.0, std::abs(noteMidi - performerState.previousPitch) / 7.0);
                st.onsetEnv *= 1.0 - (isLegato ? 0.12 : 0.32) * leap;
                st.consonantAspEnv = std::max(st.consonantAspEnv, 0.18 * leap);
                continue;
            }

            st.noteTimeSec = 0.0;
            st.releaseTimeSec = 0.0;
            st.releasing = false;
            st.onsetEnv = 0.0;
            st.releaseEnv = 1.0;
            st.releaseStartLevel = 0.0;
            st.peakNoteEnv = 0.0;
            st.consonantFired = false;
            st.consonantAspEnv = 0.0;
            st.consonantNasalEnv = 0.0;
            st.takingBreath = false;
            st.breathTimerSec = 0.0;
            st.breathDuckEnv = 1.0;

            // Fresh breath refill if singer rested before this entrance
            if (performerState.connectedNoteCount <= 1) {
                st.breathReserve = std::clamp(std::max(st.breathReserve, id.initBreathReserve), 0.68, 1.0);
            }

            // Initialize phases deterministically from pitch + identity (decorrelates choral chords!)
            st.vibPhase = std::fmod(id.vibInitPhase + chordPhase * 0.77, 1.0);
            st.vowelPhase = std::fmod(id.vibInitPhase * 1.618 + chordPhase * 0.53 + 0.19 * s, 1.0);
            st.subglottalPhase = std::fmod(id.vibInitPhase * 0.73 + chordPhase * 0.67, 1.0);

            // Start vowel motor slightly displaced for natural coarticulated vowel opening!
            st.vowelMotor.snap(id.vowelBias + (isLegato ? 0.01 : 0.055));
            st.effortMotor.snap(0.18 * id.effortBias);
        }
    }

    // Explicit note-off hook (initiates asynchronous per-singer release delays & single-exponential tails)
    void onNoteOff(bool fromExplicitCaller = true) noexcept {
        if (fromExplicitCaller) {
            explicitGateMode = true;
        }
        if (!gateActive && explicitReleaseRequested) return;
        performerState.onNoteOff();
        gateActive = false;
        explicitReleaseRequested = true;
        const double curLevel = std::sqrt(std::clamp(prevVoiceEnv, 0.0, 1.0));
        for (int s = 0; s < kNumSingers; ++s) {
            auto& st = singers[static_cast<size_t>(s)];
            if (!st.releasing) {
                st.releasing = true;
                st.releaseTimeSec = 0.0;
                st.peakNoteEnv = std::max(st.peakNoteEnv, prevVoiceEnv);
                st.releaseStartLevel = curLevel;
                st.releaseEnv = 1.0;
            }
        }
    }

    // Control-rate ensemble update (exact continuous-time dt -> 100% SR/OS-invariant!).
    // Works BOTH with explicit onNoteOn/onNoteOff AND automatically from voiceEnv!
    [[nodiscard]] const EnsembleOutput& update(double dtSec,
                                               double activeHz,
                                               double voiceEnv,
                                               double force,
                                               double clickEnv,
                                               double reedNoise,
                                               double vibDepthCentsParam,
                                               double humanizeParam) noexcept {
        if (!std::isfinite(dtSec) || !(dtSec > 0.0)) {
            return lastOut;
        }

        const double safeDt = std::min(dtSec, 0.05);
        const double clampedEnv = finiteClamp(voiceEnv, 0.0, 1.0, 0.0);
        const double safeHz = finiteClamp(activeHz, 35.0, 4000.0, 261.63);
        const double safeForce = finiteClamp(force, 0.0, 1.5, 0.5);
        const double safeClick = finiteClamp(clickEnv, 0.0, 1.5, 0.0);
        const double safeReedNoise = finiteClamp(reedNoise, 0.0, 0.55, 0.0);
        const double safeVibCents = finiteClamp(vibDepthCentsParam, 0.0, 100.0, 0.0);
        const double midiApprox = 69.0 + 12.0 * std::log2(safeHz / 440.0);
        const double effMove = finiteClamp(humanizeParam, 0.0, 1.0, 0.0);
        movementAmount = effMove;

        // Automatic gate & release detection ONLY when caller drives PaspVocalTract via voiceEnv alone
        // (never reopens an explicitly released gate, never false-releases low-sustain ADSR notes, never resets on glides!)
        if (!explicitGateMode) {
            const bool envRising = (!gateActive)
                                && ((clampedEnv > 1.0e-4 && prevVoiceEnv <= 1.0e-4)
                                    || (clampedEnv > prevVoiceEnv + 0.025 && clampedEnv > 0.08));
            if (envRising) {
                onNoteOn(midiApprox, std::clamp(0.35 + 0.65 * safeForce, 0.15, 1.0), ArticulationIntent::Default, false);
            }
        }
        if (gateActive) {
            // Only nudge vowel coarticulation on a single-tick discrete note jump (>= 0.75 st in one tick);
            // continuous pitch bends/glides NEVER reset singer onset, breath, or vibrato state!
            const double stepMidi = std::abs(midiApprox - prevMidiApprox);
            if (stepMidi >= 0.75) {
                noteMidi = midiApprox;
                for (int s = 0; s < kNumSingers; ++s) {
                    auto& st = singers[static_cast<size_t>(s)];
                    const double sign = ((s & 1) == 0) ? -1.0 : +1.0;
                    st.noteVowelTargetOffset = std::clamp(st.noteVowelTargetOffset + sign * 0.018, -0.08, +0.08);
                    st.consonantAspEnv = std::max(st.consonantAspEnv, 0.22 * (0.65 + 0.35 * safeForce));
                }
            }
        }
        prevMidiApprox = midiApprox;

        if (gateActive) {
            peakVoiceEnv = std::max(peakVoiceEnv, clampedEnv);
            if (clampedEnv < prevVoiceEnv - 1.0e-5) {
                fallingTimeSec += safeDt;
            } else {
                fallingTimeSec = 0.0;
            }
            if (!explicitGateMode) {
                // Ultra-low hysteresis release threshold: never false-triggers even on exEnvSustain=0.10 held notes,
                // while cleanly catching abrupt step-offs (1.0 -> 0.0) and genuine key-off decay tails!
                const bool abruptOff = (clampedEnv <= 1.0e-4) && (prevVoiceEnv > 1.0e-4);
                const bool lowTailRelease = (peakVoiceEnv > 0.15)
                                         && (clampedEnv < 0.02)
                                         && (fallingTimeSec >= 0.050);
                if (abruptOff || lowTailRelease) {
                    onNoteOff(false);
                }
            }
        } else {
            fallingTimeSec = 0.0;
        }
        prevVoiceEnv = clampedEnv;

        performerState.updatePhraseContext(safeDt, gateActive, clampedEnv);

        const double targetVibCents = std::clamp(safeVibCents * 1.18, 5.5, 42.0);
        const double reedNoiseClamped = safeReedNoise;
        const double motorNoiseScale = effMove * performerState.performerIdentity.motorNoiseScale();
        updateCachedDt(safeDt);

        const double dtSecClamped = safeDt;
        auto expAlpha = [dtSecClamped](double tauSec) noexcept -> double {
            return -std::expm1(-dtSecClamped / std::max(1.0e-4, tauSec));
        };

        std::array<double, kNumTracts> tractVSum{};
        std::array<double, kNumTracts> tractJawSum{};
        std::array<double, kNumTracts> tractTongSum{};
        std::array<double, kNumTracts> tractNasalSum{};
        std::array<double, kNumTracts> tractWSum{};

        bool anyActive = false;
        double maxRel = 0.0;

        for (int s = 0; s < kNumSingers; ++s) {
            const auto& id = kSingerIdentities[static_cast<size_t>(s)];
            auto& st = singers[static_cast<size_t>(s)];
            auto& out = lastOut.singers[static_cast<size_t>(s)];

            // 1. Advance singer clocks & asynchronous motor noise (strictly 0 when effMove == 0)
            const double pNoise = (motorNoiseScale > 0.0) ? st.pitchOu.step(safeDt, st.rng) * motorNoiseScale : 0.0;
            const double eNoise = (motorNoiseScale > 0.0) ? st.effortOu.step(safeDt, st.rng) * motorNoiseScale : 0.0;
            const double vNoise = (motorNoiseScale > 0.0) ? st.vowelOu.step(safeDt, st.rng) * motorNoiseScale : 0.0;

            st.subglottalPhase += (0.21 + 0.06 * static_cast<double>(s)) * safeDt;
            if (st.subglottalPhase >= 1.0) st.subglottalPhase -= std::floor(st.subglottalPhase);
            st.vowelPhase += id.vowelWanderHz * safeDt;
            if (st.vowelPhase >= 1.0) st.vowelPhase -= std::floor(st.vowelPhase);

            const double subFluct = 0.068 * std::sin(chimerax::dsp::kTwoPi * st.subglottalPhase)
                                  + 0.036 * std::sin(chimerax::dsp::kTwoPi * st.vowelPhase)
                                  + 0.025 * eNoise;

            // 2. Staggered Onset & Release Envelopes (10..65 ms onset, 25..140 ms release!)
            double effVoiceLevel = 0.0;
            if (!st.releasing && gateActive) {
                st.noteTimeSec += safeDt;
                st.peakNoteEnv = std::max(st.peakNoteEnv, clampedEnv);

                const double onsetTarget = (st.noteTimeSec >= st.effOnsetDelaySec) ? 1.0 : 0.0;
                st.onsetEnv = chimerax::dsp::flushDenormal(
                    st.onsetEnv + (onsetTarget - st.onsetEnv) * cAlphaOnset[static_cast<size_t>(s)]);
                st.releaseEnv = 1.0;

                // Soft onset consonant trigger right as this singer's staggered onset opens
                if (!st.consonantFired && st.noteTimeSec >= std::max(0.0, st.effOnsetDelaySec - 0.008)) {
                    st.consonantFired = true;
                    const double cGain = st.noteConsonantGain * (0.65 + 0.35 * safeForce);
                    if (id.consonant == OnsetConsonant::SoftH) {
                        st.consonantAspEnv = 0.85 * cGain;
                        st.consonantNasalEnv = 0.0;
                    } else if (id.consonant == OnsetConsonant::SoftM) {
                        st.consonantAspEnv = 0.32 * cGain;
                        st.consonantNasalEnv = 0.14 * cGain;
                    } else {
                        st.consonantAspEnv = 0.50 * cGain;
                        st.consonantNasalEnv = 0.0;
                    }
                }
                effVoiceLevel = std::sqrt(clampedEnv);
            } else if (st.releasing) {
                st.noteTimeSec += safeDt;
                st.releaseTimeSec += safeDt;
                // Hold briefly for this singer's asynchronous release delay, then decay with individual tail tau
                if (st.releaseTimeSec >= st.effReleaseDelaySec) {
                    const double relAlpha = expAlpha(st.effReleaseTailSec);
                    st.releaseEnv = chimerax::dsp::flushDenormal(st.releaseEnv * (1.0 - relAlpha));
                    if (st.releaseEnv < 1.0e-5) {
                        st.releaseEnv = 0.0;
                        st.onsetEnv = 0.0;
                        if (clampedEnv <= 1.0e-5) {
                            st.releasing = false;
                        }
                    }
                }
                // Exact single-exponential staggered release decay (zero releaseEnv^2 doubling!):
                // decays cleanly as releaseStartLevel * exp(-(t - delay) / effReleaseTailSec)
                effVoiceLevel = st.releaseStartLevel * st.releaseEnv;
            } else {
                st.onsetEnv = chimerax::dsp::flushDenormal(st.onsetEnv * (1.0 - cAlphaIdleOnset));
                st.releaseEnv = 0.0;
                effVoiceLevel = 0.0;
            }

            // Decay soft onset consonant envelopes (short ~22-34 ms transient)
            st.consonantAspEnv   = chimerax::dsp::flushDenormal(st.consonantAspEnv   * (1.0 - cAlphaConsAsp));
            st.consonantNasalEnv = chimerax::dsp::flushDenormal(st.consonantNasalEnv * (1.0 - cAlphaConsNasal));

            // 3. Individual Breath Reserve & Staggered Choral Micro-Breath Intakes
            if (!st.releasing && gateActive && st.onsetEnv > 0.25) {
                if (st.takingBreath) {
                    st.breathTimerSec += safeDt;
                    // Smooth ~260 ms choral stagger-breath: duck -> inhale -> re-enter
                    constexpr double kBreathDur = 0.26;
                    const double u = std::clamp(st.breathTimerSec / kBreathDur, 0.0, 1.0);
                    const double duckTarget = (u < 0.55) ? 0.14 : 1.0;
                    st.breathDuckEnv = chimerax::dsp::flushDenormal(
                        st.breathDuckEnv + (duckTarget - st.breathDuckEnv) * cAlphaBreathDuckFast);
                    st.breathReserve = std::min(0.92, st.breathReserve + (safeDt / 0.28));
                    if (st.breathTimerSec >= kBreathDur) {
                        st.takingBreath = false;
                        st.breathTimerSec = 0.0;
                    }
                } else {
                    st.breathDuckEnv = chimerax::dsp::flushDenormal(
                        st.breathDuckEnv + (1.0 - st.breathDuckEnv) * cAlphaBreathDuckSlow);
                    const double burnRate = (0.65 + 0.55 * safeForce) / id.breathCapacitySec;
                    st.breathReserve = std::max(0.08, st.breathReserve - burnRate * safeDt);
                    // Only trigger a quiet staggered breath intake on long holds when reserve dips low
                    if (st.breathReserve < 0.20 && st.noteTimeSec > 1.8) {
                        st.takingBreath = true;
                        st.breathTimerSec = 0.0;
                    }
                }
            } else {
                st.takingBreath = false;
                st.breathTimerSec = 0.0;
                st.breathDuckEnv = chimerax::dsp::flushDenormal(
                    st.breathDuckEnv + (1.0 - st.breathDuckEnv) * cAlphaBreathDuckIdle);
                // Quietly refill lungs during rests/releases
                st.breathReserve = std::min(1.0, st.breathReserve + (1.0 - st.breathReserve) * cAlphaBreathRefill);
            }

            // 4. Individual Vocal Effort Curve (2nd-order lung-pressure MotorState)
            const double phraseBloom = std::sin(chimerax::dsp::kPi * std::min(1.0, st.noteTimeSec / 2.2));
            const double breathSupport = 0.84 + 0.16 * st.breathReserve;
            const double effortTarget = (!st.releasing && gateActive)
                ? std::clamp(id.effortBias * breathSupport
                             * (0.86 + 0.14 * phraseBloom + 0.06 * subFluct)
                             * (0.85 + 0.30 * controls.effort), 0.35, 1.35)
                : (id.effortBias * 0.85);
            st.effortMotor.setTarget(effortTarget);
            const double effortVal = std::clamp(st.effortMotor.step(safeDt), 0.0, 1.40);

            // 5. Individual Asynchronous Vowel Trajectory (2nd-order vocal-tract MotorState)
            const double sTime = st.noteTimeSec - st.effOnsetDelaySec;
            const double bloom = std::clamp((sTime - 0.04) / 0.42, 0.0, 1.0);
            const double relCentralize = st.releasing ? (0.10 * (1.0 - st.releaseEnv)) : 0.0;
            const double vowelTarget = id.vowelBias
                                     + st.noteVowelTargetOffset * bloom
                                     + id.vowelDriftSpan * std::sin(chimerax::dsp::kTwoPi * st.vowelPhase) * bloom
                                     + 0.030 * vNoise * bloom
                                     + relCentralize;
            st.vowelMotor.setTarget(std::clamp(vowelTarget, -0.28, +0.28));
            const double vowelOff = st.vowelMotor.step(safeDt);

            // 6. Individual Vibrato, Persistent Pitch Tendency & Gentle Onset/Release Intonation
            const double vibRateInst = id.vibRateHz * (1.0 + 0.042 * std::sin(chimerax::dsp::kTwoPi * st.vowelPhase));
            st.vibPhase += vibRateInst * safeDt;
            if (st.vibPhase >= 1.0) st.vibPhase -= std::floor(st.vibPhase);
            const double uVib = std::clamp((sTime - id.vibDelaySec) / 0.28, 0.0, 1.0);
            const double vibBloom = uVib * uVib * (3.0 - 2.0 * uVib) * (st.releasing ? st.releaseEnv : 1.0);
            const double vibSin = std::sin(chimerax::dsp::kTwoPi * st.vibPhase);
            const double vibCents = targetVibCents * id.vibDepthScale * vibBloom * vibSin
                                  * std::clamp(1.0 + 1.6 * subFluct, 0.7, 1.3);

            // Pitch settles with breath support and falls as the folds relax.
            const double onsetApproachCt = (1.0 - st.onsetEnv) * (((s & 1) == 0) ? -26.0 : -12.0);
            const double releaseDroopCt  = st.releasing ? (-16.0 * (1.0 - st.releaseEnv)) : 0.0;
            const double totalPitchCents = id.pitchTendencyCents
                                         + st.notePitchBiasCents
                                         + vibCents
                                         + 13.0 * subFluct
                                         + 2.4 * pNoise
                                         + onsetApproachCt
                                         + releaseDroopCt;

            // 7. Voice Quality R_d & Aspiration / Soft Consonant Breath
            const double onsetSoftRd   = 0.62 * (1.0 - st.onsetEnv);
            const double releaseSoftRd = st.releasing ? (0.58 * (1.0 - st.releaseEnv)) : 0.0;
            const double lowBreathRd   = 0.22 * std::clamp((0.45 - st.breathReserve) / 0.35, 0.0, 1.0);
            const double breathIntakeCue = 0.16 * (1.0 - st.breathDuckEnv);

            const double ampGate = effVoiceLevel * st.onsetEnv * st.breathDuckEnv * effortVal;
            const double lead = std::clamp(1.0 + sTime / 0.024, 0.0, 1.0);
            const double escape = st.releasing ? 0.24 * (1.0 - st.releaseEnv) : 0.0;
            const double preBreathCue = (lead * (1.0 - st.onsetEnv) * 0.13 * st.noteConsonantGain
                                       + st.consonantAspEnv * 0.19 + escape + breathIntakeCue) * id.breathScale;

            out.ampGate = chimerax::dsp::flushDenormal(ampGate);
            out.pitchOffsetCents = totalPitchCents;
            // Firmer adduction at the crest of the phrase, softer return
            // phase as pressure falls. LF latches this at a cycle boundary.
            out.rdOffset = id.rdOffset + onsetSoftRd + releaseSoftRd + lowBreathRd
                         + 0.42 * (0.90 - effortVal) - 0.78 * subFluct - 0.04 * vibBloom * vibSin;
            out.aspGain = st.onsetEnv * st.breathDuckEnv
                        * (0.030 + 0.095 * reedNoiseClamped + 0.105 * safeClick + 0.085 * st.consonantAspEnv)
                        * id.breathScale * (1.0 + 0.20 * subFluct);
            out.preBreath = chimerax::dsp::flushDenormal(preBreathCue);
            out.vibAmpMod = 1.0 + 0.034 * vibBloom * vibSin;
            out.subglottalFluct = subFluct;
            out.vowelOffset = vowelOff;
            out.effortLevel = effortVal;
            out.breathReserve = st.breathReserve;
            out.releasing = st.releasing;

            if (out.ampGate > 1.0e-5 || (st.releasing && st.releaseEnv > 1.0e-4)) {
                anyActive = true;
            }
            if (st.releasing) {
                maxRel = std::max(maxRel, st.releaseEnv);
            }

            // Accumulate singer's articulatory influence into their assigned physical KL tract
            const size_t ti = static_cast<size_t>(id.tractIdx);
            const double wTract = 0.25 + std::max(0.0, out.ampGate);
            tractVSum[ti]     += vowelOff * wTract;
            tractJawSum[ti]   += (0.12 * std::sin(chimerax::dsp::kTwoPi * st.subglottalPhase)
                                + 0.08 * (effortVal - 0.95) - 0.24 * (1.0 - st.onsetEnv * st.releaseEnv)
                                - 0.10 * st.consonantNasalEnv) * wTract;
            tractTongSum[ti]  += (0.09 * std::sin(chimerax::dsp::kTwoPi * st.vowelPhase)
                                + 0.04 * vNoise) * wTract;
            tractNasalSum[ti] += st.consonantNasalEnv * wTract;
            tractWSum[ti]     += wTract;
        }

        for (int t = 0; t < kNumTracts; ++t) {
            const size_t ti = static_cast<size_t>(t);
            const double invW = 1.0 / std::max(1.0e-6, tractWSum[ti]);
            lastOut.tractVowelOffset[ti] = std::clamp(tractVSum[ti] * invW, -0.25, +0.25);
            lastOut.tractJawMod[ti]      = std::clamp(1.0 + tractJawSum[ti] * invW, 0.78, 1.24);
            lastOut.tractTongueMod[ti]   = std::clamp(1.0 + tractTongSum[ti] * invW, 0.80, 1.22);
            lastOut.tractNasalBump[ti]   = std::clamp(tractNasalSum[ti] * invW, 0.0, 0.35);
        }

        lastOut.anySingerActive = anyActive;
        lastOut.maxReleaseEnv = maxRel;
        return lastOut;
    }
};

} // namespace chimera::perf
