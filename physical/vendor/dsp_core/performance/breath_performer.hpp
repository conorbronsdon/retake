#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

#include "../dsp_utils.hpp"
#include "expressive_trajectory.hpp"
#include "motor_noise.hpp"
#include "note_timing.hpp"
#include "performer_state.hpp"

namespace chimera::perf {

// ============================================================================
// WOODWIND & BREATH PERFORMER MODEL (Chimera v2)
//   - Lumped Respiratory System: C_m * dP_m/dt = U_lung - U_instrument
//     (exact continuous-time exponential integration -> 100% SR/OS-invariant!)
//   - Physical Tongue Valve supporting 7 distinct articulations:
//       Ta, Da, Ka, Ha, Slur, Staccato, Accent
//   - Upstream Oral-Tract Voicing (dark classical <-> bright jazz) & Subtone
//   - Correlated WindMotorNoise (diaphragm / embouchure / tongue) + per-attack
//     biomechanical variation (strictly 0.0 when humanize == 0!)
//   - Decoupled tonguing & tonehole fingering transition speeds (3..12 ms)
//   - Zero heap allocations, zero locks, zero syscalls, deterministic seeded PRNG
// ============================================================================

enum class BreathArticulation : uint8_t {
    Ta = 0,       // Firm tongue closure, brief pressure build, fast crisp release (~3.5 ms)
    Da,           // Softer tongue touch, gentle release (~7.5 ms)
    Ka,           // Velar/dorsal constriction, slower release (~11.5 ms), darker cavity
    Ha,           // Breath-led onset, open tongue valve, progressive diaphragm ramp
    Slur,         // Continuous airflow & inherited oral pressure, zero tongue re-articulation
    Staccato,     // Crisp release followed by early active tongue-stop closure
    Accent,       // Pre-release diaphragm pressure surge behind closed tongue -> punchy burst
    Count
};

[[nodiscard]] inline constexpr BreathArticulation breathArticulationFromIntent(
    ArticulationIntent intent,
    bool isConnectedPhrase = false) noexcept {
    switch (intent) {
        case ArticulationIntent::TonguedTa:  return BreathArticulation::Ta;
        case ArticulationIntent::TonguedDa:
        case ArticulationIntent::Tenuto:     return BreathArticulation::Da;
        case ArticulationIntent::TonguedKa:  return BreathArticulation::Ka;
        case ArticulationIntent::BreathHa:
        case ArticulationIntent::SulTasto:   return BreathArticulation::Ha;
        case ArticulationIntent::Legato:
        case ArticulationIntent::HammerOn:
        case ArticulationIntent::PullOff:    return BreathArticulation::Slur;
        case ArticulationIntent::Staccato:
        case ArticulationIntent::Spiccato:   return BreathArticulation::Staccato;
        case ArticulationIntent::Accent:
        case ArticulationIntent::Marcato:    return BreathArticulation::Accent;
        case ArticulationIntent::Default:
        default:
            return isConnectedPhrase ? BreathArticulation::Da : BreathArticulation::Ta;
    }
}

// Lumped physical respiratory system:
//   C_m * dP_m/dt = U_lung - U_instrument
//   U_lung        = (P_lung - P_m) / R_glottis
//   U_instrument  = G_inst(tongueOpening) * P_m + U_instFeedback
struct RespiratoryState {
    double lungVolume = 1.0;        // 0..1 respiratory reserve (1.0 = full lungs)
    double lungPressure = 0.0;      // 0..1.6 diaphragm-driven alveolar pressure P_lung
    double muscleEffort = 0.0;      // 0..1.4 smoothed respiratory muscle drive
    double oralPressure = 0.0;      // 0..1.6 oral cavity pressure P_m
    double airflow = 0.0;           // instantaneous volume flow U_instrument
    double glottalResistance = 0.35;// R_g (higher on gentle Ha / subtone, lower on forte)
    double tongueOpening = 1.0;     // 0..1 valve opening coupled into oral cavity outflow
    double oralCompliance = 0.011;  // C_m (pneumatic time constant ~11 ms)

    void reset() noexcept {
        lungVolume = 1.0;
        lungPressure = 0.0;
        muscleEffort = 0.0;
        oralPressure = 0.0;
        airflow = 0.0;
        glottalResistance = 0.35;
        tongueOpening = 1.0;
        oralCompliance = 0.011;
    }
};

// Physical tongue valve state (2nd-order biomechanical motor + contact force + release burst)
struct TongueState {
    double opening = 1.0;           // 0 = firmly sealed, 1 = fully open
    double openingVelocity = 0.0;   // d(opening)/dt (1/s)
    double contactForce = 0.0;      // 0..1 mechanical contact pressure against reed / ridge
    double releaseTime = 0.004;     // seconds (2..15 ms)
    double closureTime = 0.006;     // seconds (3..15 ms)
    double burstEnergy = 0.0;       // transient release puff intensity
    double preReleaseTimer = 0.0;   // remaining behind-tongue pressure-build dwell (seconds)
    double staccatoTimer = -1.0;    // countdown to early active tongue-stop (< 0 = inactive)
    bool inReleasePhase = false;

    void reset() noexcept {
        opening = 1.0;
        openingVelocity = 0.0;
        contactForce = 0.0;
        releaseTime = 0.004;
        closureTime = 0.006;
        burstEnergy = 0.0;
        preReleaseTimer = 0.0;
        staccatoTimer = -1.0;
        inReleasePhase = false;
    }
};

// Continuous audio-rate / control-rate output delivered to PaspReedBore or PaspAirJetFlute
struct BreathPerformerOutput {
    double oralPressureScale = 1.0;  // 0..2.0 normalized P_m scale for reed/flute drive
    double tongueOpening = 1.0;      // 0..1 physical tongue-valve opening
    double tongueContactForce = 0.0; // 0..1 direct tongue-tip reed damping
    double tongueBurst = 0.0;        // 0..1.5 tongue-release aerodynamic puff / chiff
    double embouchureOffset = 0.0;   // -1..+1 lip cushion / reed stiffness / jet focus offset
    double oralVoicing = 0.0;        // -1 = dark classical .. +1 = bright jazz oral cavity
    double subtone = 0.0;            // 0..1 subtone embouchure relaxation & airy whisper
    double breathCoherence = 1.0;    // 0..1 Shakuhachi continuous pitched <-> unpitched coherence
    double meriKariOffset = 0.0;     // -1..+1 Shakuhachi continuous meri/kari angle
    double fingerTransitionMs = 6.0; // 3..12 ms tonehole / key-pad finger transition duration
    double pitchMicroCents = 0.0;    // subtle respiratory/embouchure pitch life (0 at humanize=0)
};

// ============================================================================
// BreathPerformer: Complete Woodwind Respiratory + Tongue + Embouchure Performer
// ============================================================================
struct BreathPerformer {
    RespiratoryState resp;
    TongueState tongue;

    // Exact analytical 2nd-order biomechanical motors (SR/control-rate invariant!)
    MotorState diaphragmMotor;   // Lung pressure / muscle effort (50..180 ms)
    MotorState tongueMotor;      // Physical tongue valve opening (2..15 ms)
    MotorState embouchureMotor;  // Lip cushion / embouchure focus (15..60 ms)
    MotorState voicingMotor;     // Oral-cavity vocal-tract voicing (30..150 ms)

    // Correlated 3-axis woodwind motor noise (diaphragm / embouchure / tongue)
    WindMotorNoise motorNoise;
    GaussianRng attackRng;

    // Performer context & expressive parameters
    PerformerIdentity identity = PerformerIdentity::ClassicalSoloist();
    MusicianControls controls = MusicianControls::neutral();
    BreathArticulation currentArtic = BreathArticulation::Ta;

    double sampleRate = 48000.0;
    double humanizeAmount = 0.35;       // 0.0 => strictly deterministic, zero motor noise!
    double baseOralVoicing = 0.0;       // -1 dark classical .. +1 bright jazz
    double baseSubtone = 0.0;           // 0..1
    double breathReleaseMs = 85.0;      // Diaphragm relaxation after an unstopped note
    double baseBreathCoherence = 1.0;   // 0..1 (Shakuhachi continuous pitched<->unpitched)
    double baseMeriKari = 0.0;          // -1..+1
    double targetVelocity = 0.75;
    double targetEffort = 0.75;
    double detTargetEffort = 0.75;      // Deterministic effort target (zero stochastic jitter)
    double detEffortScale = 1.0;        // Active articulation multiplier on targetEffort
    double detVoicingTarget = 0.0;      // Deterministic oral-voicing target
    double detEmbouchureTarget = 0.0;   // Deterministic embouchure target
    double detReleaseTime = 0.004;      // Deterministic tongue release time (s)
    double detClosureTime = 0.006;      // Deterministic tongue closure time (s)
    double detTongueDamp = 0.85;        // Deterministic tongue motor damping ratio
    double lastArticVoiceBias = 0.0;    // Articulation-specific voicing offset (Ka / Accent)
    double accentSurge = 0.0;           // Extra diaphragm pressure behind closed tongue
    double staccatoGateSec = 0.090;     // Default early tongue-stop duration for Staccato

    static constexpr double fingerGapSec = 0.012;
    struct TenorGesture {
        double shortness = 0.0;
        double attack = 0.0;
        double stopSec = 0.0;
        double taper = 0.0;
        bool live = false;
        bool repeat = false;
        bool pendingStop = false;
    } tenor;

    // Per-attack correlated micro-offsets (strictly 0 when humanizeAmount == 0!)
    double atkVoiceJitter = 0.0;
    double atkEmbJitter = 0.0;
    double atkPressJitter = 0.0;
    double atkTongueSpeedMult = 1.0;

    // Phrase & connection memory
    bool noteActive = false;
    bool tongueStopping = false;        // True during active staccato / tongue-stop closure
    double prevRawTongueOpening = 1.0;  // Pre-noise tongueMotor position for SR-invariant burst ODE
    double timeSinceNoteOn = 0.0;
    double restTimer = 2.0;
    int phraseNoteCount = 0;
    double currentMidiPitch = 60.0;
    double previousMidiPitch = 60.0;

    // Cached nominal steady-state pressure so oralPressureScale normalizes cleanly to ~1.0 at mf
    double nominalSteadyPm = 0.65;
    double detNominalSteadyPm = 0.65;

    // Block-size-invariant sample counter for optional control-rate stepping
    int controlStepSamples = 48;
    int controlCounter = 0;
    double controlDt = 0.001;
    BreathPerformerOutput lastOutput;

    [[nodiscard]] static inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    void prepare(double sr, uint64_t seed = 0x57494E445F505246ULL) noexcept {
        sampleRate = finiteClamp(sr, 8000.0, 768000.0, 48000.0);
        controlStepSamples = std::max(1, static_cast<int>(std::llround(sampleRate / 1000.0)));
        controlDt = static_cast<double>(controlStepSamples) / sampleRate;
        reset(seed);
    }

    void reset(uint64_t seed = 0x57494E445F505246ULL) noexcept {
        resp.reset();
        tongue.reset();
        tenor = {};
        const double initVoice = std::clamp(
            baseOralVoicing + (identity.expressionRange - 0.75) * 0.25 + (controls.position - 0.5) * 0.80,
            -1.0, 1.0);
        diaphragmMotor = MotorState::lungPressure(95.0, 0.0);
        tongueMotor    = MotorState::tongueRelease(5.0, 1.0);
        embouchureMotor = MotorState::lipTension(30.0, 0.0);
        voicingMotor   = MotorState::vocalTract(65.0, initVoice);
        motorNoise.reset(seed ^ 0x9E3779B97F4A7C15ULL);
        attackRng.seed(seed ^ 0xBF58476D1CE4E5B9ULL);
        currentArtic = BreathArticulation::Ta;
        targetVelocity = 0.75;
        targetEffort = 0.75;
        detTargetEffort = 0.75;
        detEffortScale = 1.0;
        detVoicingTarget = initVoice;
        detEmbouchureTarget = 0.0;
        detReleaseTime = 0.004;
        detClosureTime = 0.006;
        detTongueDamp = 0.85;
        lastArticVoiceBias = 0.0;
        nominalSteadyPm = 0.65;
        detNominalSteadyPm = 0.65;
        accentSurge = 0.0;
        atkVoiceJitter = 0.0;
        atkEmbJitter = 0.0;
        atkPressJitter = 0.0;
        atkTongueSpeedMult = 1.0;
        noteActive = false;
        tongueStopping = false;
        prevRawTongueOpening = 1.0;
        timeSinceNoteOn = 0.0;
        restTimer = 2.0;
        phraseNoteCount = 0;
        currentMidiPitch = 60.0;
        previousMidiPitch = 60.0;
        controlCounter = 0;
        lastOutput = BreathPerformerOutput{};
    }

    // Synchronize deterministic motor targets whenever noise/humanize drops to 0 (mid-note safe!)
    void syncZeroNoiseState() noexcept {
        const double effNoiseAmt = humanizeAmount * std::clamp(controls.movement * 2.0, 0.0, 1.5)
                                   * identity.motorNoiseScale();
        if (effNoiseAmt <= 1.0e-9) {
            const bool hadStochastic = (atkPressJitter != 0.0 || atkEmbJitter != 0.0
                                        || atkVoiceJitter != 0.0 || atkTongueSpeedMult != 1.0);
            atkPressJitter = 0.0;
            atkEmbJitter = 0.0;
            atkVoiceJitter = 0.0;
            atkTongueSpeedMult = 1.0;
            motorNoise.diaphragm.state = 0.0;
            motorNoise.embouchure.state = 0.0;
            motorNoise.tongue.state = 0.0;
            if (hadStochastic) {
                targetEffort = detTargetEffort;
                nominalSteadyPm = detNominalSteadyPm;
                tongue.releaseTime = detReleaseTime;
                tongue.closureTime = detClosureTime;
                if (tongueStopping) {
                    tongueMotor.setResponseTimeMs(detClosureTime * 1000.0, 0.96);
                } else {
                    tongueMotor.setResponseTimeMs(detReleaseTime * 1000.0, detTongueDamp);
                }
                if (noteActive && !tongueStopping) {
                    diaphragmMotor.setTarget(targetEffort * detEffortScale);
                }
                voicingMotor.setTarget(detVoicingTarget);
                embouchureMotor.setTarget(detEmbouchureTarget);
            }
        }
    }

    void setIdentity(const PerformerIdentity& id) noexcept {
        identity = id;
        identity.timingPrecision  = finiteClamp(identity.timingPrecision, 0.0, 1.0, 0.85);
        identity.motorPrecision   = finiteClamp(identity.motorPrecision, 0.0, 1.0, 0.85);
        identity.attackSpeed      = finiteClamp(identity.attackSpeed, 0.0, 1.0, 0.65);
        identity.vibratoRate      = finiteClamp(identity.vibratoRate, 0.5, 14.0, 5.6);
        identity.vibratoDepth     = finiteClamp(identity.vibratoDepth, 0.0, 1.0, 0.45);
        identity.gestureStrength  = finiteClamp(identity.gestureStrength, 0.0, 1.0, 0.70);
        identity.articulationBias = finiteClamp(identity.articulationBias, 0.0, 1.0, 0.50);
        identity.expressionRange  = finiteClamp(identity.expressionRange, 0.0, 1.0, 0.75);
        syncZeroNoiseState();
    }

    void setControls(const MusicianControls& ctrl) noexcept {
        controls.effort      = finiteClamp(ctrl.effort, 0.0, 1.0, 0.5);
        controls.touch       = finiteClamp(ctrl.touch, 0.0, 1.0, 0.5);
        controls.position    = finiteClamp(ctrl.position, 0.0, 1.0, 0.5);
        controls.movement    = finiteClamp(ctrl.movement, 0.0, 1.0, 0.5);
        controls.expression  = finiteClamp(ctrl.expression, 0.0, 1.0, 0.5);
        controls.precision   = finiteClamp(ctrl.precision, 0.0, 1.0, 0.5);
        controls.resonance   = finiteClamp(ctrl.resonance, 0.0, 1.0, 0.5);
        controls.perspective = finiteClamp(ctrl.perspective, 0.0, 1.0, 0.5);
        syncZeroNoiseState();
    }

    void setHumanize(double amount) noexcept {
        humanizeAmount = finiteClamp(amount, 0.0, 1.0, 0.0);
        syncZeroNoiseState();
    }

    void setOralVoicing(double voicing, double subtoneAmt = 0.0) noexcept {
        breathReleaseMs = 85.0;
        baseOralVoicing = finiteClamp(voicing, -1.0, 1.0, 0.0);
        baseSubtone = finiteClamp(subtoneAmt, 0.0, 1.0, 0.0);
        const double styleVoiceBias = (identity.expressionRange - 0.75) * 0.25
                                      + (controls.position - 0.5) * 0.80;
        detVoicingTarget = std::clamp(baseOralVoicing + styleVoiceBias + lastArticVoiceBias, -1.0, 1.0);
        voicingMotor.setTarget(std::clamp(detVoicingTarget + atkVoiceJitter, -1.0, 1.0));
    }

    // The tongue arches for the upper stack, while soft low notes use a
    // more relaxed lip. Let the existing tract motor follow each fingering.
    void setTenorVoicing(double midiPitch, double velocity) noexcept {
        const double upper = std::clamp((midiPitch - 50.0) / 24.0, 0.0, 1.0);
        const double soft = std::clamp(1.0 - velocity, 0.0, 1.0);
        setOralVoicing(-0.38 + 0.30 * upper - 0.25 * soft,
                       (0.10 + 0.25 * soft) * (1.0 - 0.70 * upper));
        breathReleaseMs = 46.0 + 30.0 * soft;
    }

    // Clarinet classical voicing: open dark pharynx in chalumeau, focused liquid
    // tongue arch in clarion, and softer dark warmth at piano dynamics.
    void setClarinetVoicing(double midiPitch, double velocity) noexcept {
        const double clarion = std::clamp((midiPitch - 69.0) / 12.0, 0.0, 1.0);
        const double soft = std::clamp(1.0 - velocity, 0.0, 1.0);
        setOralVoicing(-0.18 + 0.16 * clarion - 0.20 * soft,
                       (0.04 + 0.08 * soft) * (1.0 - 0.65 * clarion));
        breathReleaseMs = 46.0 + 26.0 * soft;
    }

    void supportClarinetAttack(bool connected, NoteTiming timing = {}, bool automatic = true) noexcept {
        if (currentArtic == BreathArticulation::Ha || currentArtic == BreathArticulation::Slur) return;
        const bool gentle = currentArtic == BreathArticulation::Da;
        const bool repeated = connected && std::abs(currentMidiPitch - previousMidiPitch) < 0.01;
        const bool ordinary = gentle || currentArtic == BreathArticulation::Ta;
        const double duration = finiteClamp(timing.duration, 0.0, 60.0, 0.0);
        const double gap = finiteClamp(timing.gapAfter, 0.0, 60.0, 0.0);
        const double detached = std::clamp((gap - fingerGapSec) / 0.045, 0.0, 1.0);
        const double shortness = std::clamp((0.250 - duration) / 0.060, 0.0, 1.0);
        const bool scored = duration > 0.0;
        const double headroom = std::clamp((targetVelocity - 0.35) / 0.22, 0.0, 1.0);
        const double detachedShort = scored && ordinary && automatic ? shortness * detached : 0.0;
        tenor.live = !scored && ordinary && automatic;
        tenor.repeat = repeated;
        tenor.shortness = detachedShort * headroom;
        tenor.attack = tenor.live ? 0.55 * headroom : tenor.shortness;

        if (detachedShort > 0.0) {
            const double trim = std::min(0.16 * duration, 0.70 * std::max(0.0, duration - 0.155));
            tenor.stopSec = duration - trim * tenor.shortness * std::clamp(gap / 0.110, 0.0, 1.0);
            tenor.taper = 0.22 * tenor.shortness * std::clamp((duration - 0.070) / 0.110, 0.25, 1.0);
            if (tenor.stopSec < duration)
                tongue.staccatoTimer = tenor.stopSec;
        } else if (scored && currentArtic == BreathArticulation::Staccato) {
            tongue.staccatoTimer = std::min(staccatoGateSec, 0.68 * duration);
        }

        if (gentle && connected)
            tongue.preReleaseTimer = repeated ? 0.004 : 0.010 - 0.005 * tenor.shortness;
        const double opening = repeated ? 0.40 : gentle ? 0.56 : 0.54;
        tongueMotor.snap(opening);
        tongueMotor.setTarget(opening);
        prevRawTongueOpening = tongue.opening = resp.tongueOpening = opening;
        const double preload = repeated ? 0.94 : gentle ? 0.80 : 0.88;
        diaphragmMotor.snap(std::max(diaphragmMotor.position, preload * targetEffort));
        diaphragmMotor.setTarget(targetEffort * detEffortScale);
        resp.oralPressure = std::max(resp.oralPressure, preload * nominalSteadyPm);
        breathReleaseMs = gentle ? 55.0 : 44.0;
    }

    [[nodiscard]] double clarinetCushion() const noexcept {
        if (timeSinceNoteOn > 0.070 || (currentArtic != BreathArticulation::Ta &&
                                        currentArtic != BreathArticulation::Da)) return 0.0;
        const double t = std::clamp((timeSinceNoteOn - 0.014) / 0.056, 0.0, 1.0);
        const double clarion = std::clamp((currentMidiPitch - 69.0) / 8.0, 0.0, 1.0);
        const double pressure = std::clamp((targetVelocity - 0.40) / 0.30, 0.0, 1.0);
        return (0.35 + 0.30 * tenor.attack) * clarion * pressure
               * (1.0 - t * t * (3.0 - 2.0 * t));
    }

    // Transient projection from a tongue release. The finger-only
    // path carries the previous articulation, so the caller skips it.
    [[nodiscard]] double tenorTongueAccent() const noexcept {
        if (timeSinceNoteOn >= 0.35 || (currentArtic != BreathArticulation::Ta &&
                                        currentArtic != BreathArticulation::Da)) return 0.0;
        const double upper = std::clamp((currentMidiPitch - 55.0) / 7.0, 0.0, 1.0);
        const double soft = std::clamp((0.79 - targetVelocity) / 0.16, 0.0, 1.0);
        const double front = tenor.attack;
        const double t = std::clamp((timeSinceNoteOn - 0.032 + 0.013 * front) / (0.079 - 0.043 * front), 0.0, 1.0);
        const double settle = t * t * (3.0 - 2.0 * t);
        const double relax = std::clamp((0.35 - timeSinceNoteOn) / 0.16, 0.0, 1.0);
        const double push = (tenor.repeat ? 0.42 : currentArtic == BreathArticulation::Ta ? 0.54 : 0.38)
                          + 0.34 * front;
        const double strength = std::clamp((targetVelocity - 0.22) / 0.37, 0.0, 1.0);
        return upper * strength * (push * (1.0 - settle) - 0.42 * soft * settle * relax);
    }

    // The tongue is already in contact when the key is pressed. Keep the
    // respiratory valve and the aperture seen by the reed on the same motor.
    void supportTenorAttack(bool connected, NoteTiming timing = {}, bool automatic = true) noexcept {
        if (currentArtic == BreathArticulation::Ha || currentArtic == BreathArticulation::Slur) return;
        const bool gentle = currentArtic == BreathArticulation::Da;
        const bool repeated = connected && std::abs(currentMidiPitch - previousMidiPitch) < 0.01;
        const bool ordinary = gentle || currentArtic == BreathArticulation::Ta;
        const double duration = finiteClamp(timing.duration, 0.0, 60.0, 0.0);
        const double gap = finiteClamp(timing.gapAfter, 0.0, 60.0, 0.0);
        const double detached = std::clamp((gap - fingerGapSec) / 0.038, 0.0, 1.0);
        const double shortness = std::clamp((0.285 - duration) / 0.060, 0.0, 1.0);
        const bool scored = duration > 0.0;
        tenor.live = !scored && ordinary && automatic;
        tenor.repeat = repeated;
        // A very soft reed needs the whole gate to establish oscillation.
        // Leave the return of the tongue to key-up near that threshold.
        const double headroom = std::clamp((targetVelocity - 0.35) / 0.20, 0.0, 1.0);
        const double detachedShort = scored && ordinary && automatic ? shortness * detached : 0.0;
        tenor.shortness = detachedShort * headroom;
        tenor.attack = tenor.live ? 0.75 * headroom : tenor.shortness;

        if (detachedShort > 0.0) {
            // Reserve room to articulate a rest, without cutting into fast runs.
            const double trim = std::min(0.29 * duration, 0.90 * std::max(0.0, duration - 0.145));
            tenor.stopSec = duration - trim * tenor.shortness * std::clamp(gap / 0.105, 0.0, 1.0);
            // For a quick run the written gate is already short. Let the
            // pressure fall more gently and use the same release as live input.
            tenor.taper = 0.49 * tenor.shortness * std::clamp((duration - 0.070) / 0.115, 0.25, 1.0);
            if (tenor.stopSec < duration)
                tongue.staccatoTimer = tenor.stopSec;
        } else if (scored && currentArtic == BreathArticulation::Staccato) {
            tongue.staccatoTimer = std::min(staccatoGateSec, 0.68 * duration);
        }

        if (gentle && connected)
            tongue.preReleaseTimer = repeated ? 0.003 : 0.010 - 0.008 * tenor.shortness;
        const double attack = tenor.live ? headroom : tenor.shortness;
        const double opening = repeated ? 0.26 : gentle ? 0.62 : 0.62 - 0.03 * attack;
        tongueMotor.snap(opening);
        tongueMotor.setTarget(opening);
        prevRawTongueOpening = tongue.opening = resp.tongueOpening = opening;
        const double preload = repeated ? 0.99 : gentle ? 0.84 + 0.17 * tenor.shortness : 0.97 + 0.05 * attack;
        diaphragmMotor.snap(std::max(diaphragmMotor.position, preload * targetEffort));
        diaphragmMotor.setTarget(targetEffort * detEffortScale);
        resp.oralPressure = std::max(resp.oralPressure, preload * nominalSteadyPm);
        breathReleaseMs = gentle ? 48.0 : 35.0;
    }

    // A soft lip cushions the reed while the tongue pulls away. Favor the
    // fundamental during buildup and release the cushion as the tone settles.
    [[nodiscard]] double tenorCushion() const noexcept {
        if (timeSinceNoteOn > 0.110 || (currentArtic != BreathArticulation::Ta &&
                                        currentArtic != BreathArticulation::Da)) return 0.0;
        const double t = std::clamp((timeSinceNoteOn - 0.028) / 0.082, 0.0, 1.0);
        const double middle = std::clamp((currentMidiPitch - 55.0) / 5.0, 0.0, 1.0)
                            * std::clamp((73.0 - currentMidiPitch) / 9.0, 0.0, 1.0);
        const double pressure = std::clamp((targetVelocity - 0.38) / 0.24, 0.0, 1.0);
        return tenor.attack * middle * pressure
               * (1.0 - t * t * (3.0 - 2.0 * t));
    }

    [[nodiscard]] double tenorWithdrawal() const noexcept {
        if (tenor.shortness <= 0.0) return 0.0;
        const double onset = std::min(0.021, tenor.stopSec * 0.19);
        const double span = std::max(0.012, std::min(0.102, 0.74 * tenor.stopSec));
        const double t = std::clamp((timeSinceNoteOn - onset) / span, 0.0, 1.0);
        return tenor.taper * t * t * (3.0 - 2.0 * t);
    }

    void setShakuhachiControl(double coherence, double meriKari = 0.0) noexcept {
        baseBreathCoherence = finiteClamp(coherence, 0.0, 1.0, 1.0);
        baseMeriKari = finiteClamp(meriKari, -1.0, 1.0, 0.0);
    }

    // Trigger a new note or connected transition with an explicit physical woodwind articulation!
    // Connected Slur / legato notes inherit live oralPressure & lungVolume rather than resetting!
    void triggerNote(double midiPitch,
                     double velocity,
                     BreathArticulation artic,
                     bool isConnected = false,
                     double staccatoDurSec = 0.095) noexcept {
        midiPitch = finiteClamp(midiPitch, 12.0, 127.0, 60.0);
        const double vel = finiteClamp(velocity, 0.05, 1.0, 0.75);
        const bool freshPhrase = (!isConnected && !noteActive && restTimer >= 0.12) || (phraseNoteCount == 0);

        previousMidiPitch = (phraseNoteCount > 0) ? currentMidiPitch : midiPitch;
        currentMidiPitch = midiPitch;
        tenor = {};
        currentArtic = artic;
        targetVelocity = vel;
        noteActive = true;
        tongueStopping = false;
        timeSinceNoteOn = 0.0;
        restTimer = 0.0;
        staccatoGateSec = finiteClamp(staccatoDurSec, 0.025, 0.400, 0.095);

        if (freshPhrase) {
            phraseNoteCount = 1;
            // Fresh post-rest breath starts with replenished reserve (if rest was long enough)
        } else if (phraseNoteCount < std::numeric_limits<int>::max()) {
            ++phraseNoteCount;
        }

        // Correlated per-attack biomechanical variation (STRICTLY 0 when humanize == 0 or movement == 0!)
        const double effHum = humanizeAmount * std::clamp(controls.movement * 2.0, 0.0, 1.5)
                              * identity.motorNoiseScale();
        if (effHum > 1.0e-9) {
            const double z1 = attackRng.nextNormal();
            const double z2 = attackRng.nextNormal();
            const double z3 = attackRng.nextNormal();
            // Correlated projection: stronger breath impulse slightly firms embouchure & brightens voicing
            // Calibrated for realistic human repeated-note Centroid CV (~2.5-5% at humanize=0.35..0.55)
            atkPressJitter = std::clamp(effHum * (0.200 * z1 + 0.080 * z2), -0.26, 0.26);
            atkEmbJitter   = std::clamp(effHum * (0.260 * z1 + 0.520 * z2), -0.55, 0.55);
            atkVoiceJitter = std::clamp(effHum * (0.360 * z1 + 0.680 * z2 + 0.240 * z3), -0.68, 0.68);
            atkTongueSpeedMult = std::clamp(1.0 + effHum * 0.25 * z3, 0.65, 1.45);
        } else {
            atkPressJitter = 0.0;
            atkEmbJitter = 0.0;
            atkVoiceJitter = 0.0;
            atkTongueSpeedMult = 1.0;
            motorNoise.diaphragm.state = 0.0;
            motorNoise.embouchure.state = 0.0;
            motorNoise.tongue.state = 0.0;
        }

        // Target respiratory effort scaled by velocity, controls.effort, and gentle phrase-fatigue arc
        const double effortBias = 0.72 + 0.56 * controls.effort;
        const double breathReserveScale = 0.84 + 0.16 * resp.lungVolume;
        detTargetEffort = std::clamp((0.46 + 0.58 * vel) * effortBias * breathReserveScale, 0.18, 1.35);
        targetEffort = std::clamp(detTargetEffort * (1.0 + atkPressJitter), 0.18, 1.35);

        // Compute nominal steady-state P_m for this velocity/effort so steady scale sits smoothly around ~1.0
        resp.glottalResistance = 0.34 - 0.10 * vel + 0.16 * baseSubtone;
        const double gInstOpen = 0.95;
        detNominalSteadyPm = std::max(0.15, detTargetEffort / (1.0 + resp.glottalResistance * gInstOpen));
        nominalSteadyPm = std::max(0.15, targetEffort / (1.0 + resp.glottalResistance * gInstOpen));

        // Configure physical tongue valve & respiratory buildup per articulation!
        accentSurge = 0.0;
        detEffortScale = 1.0;
        tongue.staccatoTimer = -1.0;
        tongue.burstEnergy = 0.0; // Burst builds strictly during active tongue release (SR-invariant!)
        const double detSpeedScale = 1.18 - 0.36 * identity.attackSpeed;
        const double speedScale = detSpeedScale * atkTongueSpeedMult;

        switch (artic) {
            case BreathArticulation::Ta: {
                // Firm alveolar tongue seal -> brief 3.5 ms pressure buildup -> fast crisp release!
                detReleaseTime = std::clamp(0.0036 * detSpeedScale, 0.0020, 0.0080);
                detClosureTime = 0.0055;
                detTongueDamp  = 0.78;
                tongue.releaseTime = std::clamp(0.0036 * speedScale, 0.0020, 0.0080);
                tongue.closureTime = detClosureTime;
                tongue.contactForce = 0.88;
                tongue.preReleaseTimer = 0.0035;
                tongue.inReleasePhase = false;
                detEffortScale = 1.12;
                tongueMotor.setResponseTimeMs(tongue.releaseTime * 1000.0, detTongueDamp);
                tongueMotor.snap(0.04); // Sealed behind reed/ridge
                tongueMotor.setTarget(0.04);
                prevRawTongueOpening = 0.04;
                tongue.opening = 0.04;
                resp.tongueOpening = 0.04;
                diaphragmMotor.setResponseTimeMs(55.0, 0.90);
                if (freshPhrase) {
                    // Pre-phonation alveolar & oral pressure already partially loaded behind closed tongue
                    diaphragmMotor.snap(std::max(diaphragmMotor.position, targetEffort * 0.80));
                    resp.oralPressure = std::max(resp.oralPressure, targetEffort * 0.68);
                }
                diaphragmMotor.setTarget(targetEffort * detEffortScale);
                break;
            }
            case BreathArticulation::Da: {
                // Softer tongue touch -> brief 2.0 ms light seal -> smoother release (~7.8 ms)
                detReleaseTime = std::clamp(0.0078 * detSpeedScale, 0.0045, 0.0140);
                detClosureTime = 0.0080;
                detTongueDamp  = 0.88;
                tongue.releaseTime = std::clamp(0.0078 * speedScale, 0.0045, 0.0140);
                tongue.closureTime = detClosureTime;
                tongue.contactForce = 0.50;
                tongue.preReleaseTimer = 0.0020;
                tongue.inReleasePhase = false;
                detEffortScale = 1.03;
                const double daInit = isConnected ? 0.32 : 0.20;
                tongueMotor.setResponseTimeMs(tongue.releaseTime * 1000.0, detTongueDamp);
                tongueMotor.snap(daInit);
                tongueMotor.setTarget(daInit);
                prevRawTongueOpening = daInit;
                tongue.opening = daInit;
                resp.tongueOpening = daInit;
                diaphragmMotor.setResponseTimeMs(75.0, 0.92);
                if (freshPhrase) {
                    diaphragmMotor.snap(std::max(diaphragmMotor.position, targetEffort * 0.65));
                    resp.oralPressure = std::max(resp.oralPressure, targetEffort * 0.52);
                }
                diaphragmMotor.setTarget(targetEffort * detEffortScale);
                break;
            }
            case BreathArticulation::Ka: {
                // Velar constriction -> slower back-of-tongue release (~11.5 ms) + darker oral cavity dip
                detReleaseTime = std::clamp(0.0115 * detSpeedScale, 0.0065, 0.0180);
                detClosureTime = 0.0090;
                detTongueDamp  = 0.85;
                tongue.releaseTime = std::clamp(0.0115 * speedScale, 0.0065, 0.0180);
                tongue.closureTime = detClosureTime;
                tongue.contactForce = 0.68;
                tongue.preReleaseTimer = 0.0045;
                tongue.inReleasePhase = false;
                detEffortScale = 1.08;
                resp.glottalResistance = 0.48 - 0.08 * vel; // Elevated back-of-mouth constriction
                tongueMotor.setResponseTimeMs(tongue.releaseTime * 1000.0, detTongueDamp);
                tongueMotor.snap(0.10);
                tongueMotor.setTarget(0.10);
                prevRawTongueOpening = 0.10;
                tongue.opening = 0.10;
                resp.tongueOpening = 0.10;
                diaphragmMotor.setResponseTimeMs(68.0, 0.90);
                if (freshPhrase) {
                    diaphragmMotor.snap(std::max(diaphragmMotor.position, targetEffort * 0.74));
                    resp.oralPressure = std::max(resp.oralPressure, targetEffort * 0.60);
                }
                diaphragmMotor.setTarget(targetEffort * detEffortScale);
                break;
            }
            case BreathArticulation::Ha: {
                // Breath-led onset: tongue stays completely open, zero contact force, smooth diaphragm swell!
                detReleaseTime = 0.0120;
                detClosureTime = 0.0120;
                detTongueDamp  = 0.95;
                tongue.releaseTime = detReleaseTime;
                tongue.closureTime = detClosureTime;
                tongue.contactForce = 0.0;
                tongue.preReleaseTimer = 0.0;
                tongue.inReleasePhase = true;
                detEffortScale = 1.0;
                resp.glottalResistance = 0.50 - 0.12 * vel;
                tongueMotor.setResponseTimeMs(10.0, detTongueDamp);
                tongueMotor.snap(1.0);
                tongueMotor.setTarget(1.0);
                prevRawTongueOpening = 1.0;
                tongue.opening = 1.0;
                resp.tongueOpening = 1.0;
                diaphragmMotor.setResponseTimeMs(std::clamp(125.0 - 45.0 * vel, 55.0, 160.0), 0.98);
                if (freshPhrase) {
                    diaphragmMotor.snap(0.12);
                    resp.oralPressure = 0.12;
                }
                diaphragmMotor.setTarget(targetEffort);
                break;
            }
            case BreathArticulation::Slur: {
                // Connected slur: tongue stays fully open (1.0), oral cavity pressure inherited continuously!
                detReleaseTime = 0.0060;
                detClosureTime = 0.0080;
                detTongueDamp  = 0.95;
                tongue.releaseTime = detReleaseTime;
                tongue.closureTime = detClosureTime;
                tongue.contactForce = 0.0;
                tongue.preReleaseTimer = 0.0;
                tongue.inReleasePhase = true;
                detEffortScale = 1.0;
                tongueMotor.setResponseTimeMs(6.0, detTongueDamp);
                tongueMotor.setTarget(1.0);
                diaphragmMotor.setResponseTimeMs(80.0, 0.94);
                // If somehow triggered from silence, initialize gently BEFORE setTarget so it ramps to 100%!
                if (resp.oralPressure < 0.10) {
                    resp.oralPressure = targetEffort * 0.45;
                    diaphragmMotor.snap(targetEffort * 0.60);
                }
                diaphragmMotor.setTarget(targetEffort);
                break;
            }
            case BreathArticulation::Staccato: {
                // Crisp Ta release + scheduled early active tongue-stop closure!
                detReleaseTime = std::clamp(0.0032 * detSpeedScale, 0.0020, 0.0070);
                detClosureTime = 0.0045;
                detTongueDamp  = 0.76;
                tongue.releaseTime = std::clamp(0.0032 * speedScale, 0.0020, 0.0070);
                tongue.closureTime = detClosureTime;
                tongue.contactForce = 0.92;
                tongue.preReleaseTimer = 0.0030;
                tongue.staccatoTimer = staccatoGateSec;
                tongue.inReleasePhase = false;
                detEffortScale = 1.15;
                tongueMotor.setResponseTimeMs(tongue.releaseTime * 1000.0, detTongueDamp);
                tongueMotor.snap(0.03);
                tongueMotor.setTarget(0.03);
                prevRawTongueOpening = 0.03;
                tongue.opening = 0.03;
                resp.tongueOpening = 0.03;
                diaphragmMotor.setResponseTimeMs(48.0, 0.88);
                if (freshPhrase) {
                    diaphragmMotor.snap(std::max(diaphragmMotor.position, targetEffort * 0.84));
                    resp.oralPressure = std::max(resp.oralPressure, targetEffort * 0.72);
                }
                diaphragmMotor.setTarget(targetEffort * detEffortScale);
                break;
            }
            case BreathArticulation::Accent:
            default: {
                // Strong behind-tongue pressure build (7 ms dwell) -> explosive release & pressure surge!
                detReleaseTime = std::clamp(0.0028 * detSpeedScale, 0.0018, 0.0065);
                detClosureTime = 0.0050;
                detTongueDamp  = 0.74;
                tongue.releaseTime = std::clamp(0.0028 * speedScale, 0.0018, 0.0065);
                tongue.closureTime = detClosureTime;
                tongue.contactForce = 0.98;
                tongue.preReleaseTimer = 0.0070;
                tongue.inReleasePhase = false;
                accentSurge = 0.30 * (0.50 + 0.50 * vel);
                detEffortScale = 1.0 + accentSurge;
                tongueMotor.setResponseTimeMs(tongue.releaseTime * 1000.0, detTongueDamp);
                tongueMotor.snap(0.02);
                tongueMotor.setTarget(0.02);
                prevRawTongueOpening = 0.02;
                tongue.opening = 0.02;
                resp.tongueOpening = 0.02;
                diaphragmMotor.setResponseTimeMs(42.0, 0.84);
                diaphragmMotor.snap(std::max(diaphragmMotor.position, targetEffort * 0.98));
                resp.oralPressure = std::max(resp.oralPressure, targetEffort * 0.88);
                diaphragmMotor.setTarget(targetEffort * detEffortScale);
                break;
            }
        }

        // Update embouchure & oral-cavity voicing motor targets for this note
        const double pitchBias = std::clamp((midiPitch - 60.0) / 36.0, -0.5, 0.5);
        const double kaDarkDip = (artic == BreathArticulation::Ka) ? -0.22 : 0.0;
        const double accentBright = (artic == BreathArticulation::Accent) ? 0.16 : 0.0;
        lastArticVoiceBias = kaDarkDip + accentBright;
        const double styleVoiceBias = (identity.expressionRange - 0.75) * 0.25
                                      + (controls.position - 0.5) * 0.80;
        detVoicingTarget = std::clamp(baseOralVoicing + styleVoiceBias + lastArticVoiceBias, -1.0, 1.0);
        detEmbouchureTarget = std::clamp(0.18 * pitchBias + (controls.touch - 0.5) * 0.45, -1.0, 1.0);
        voicingMotor.setTarget(std::clamp(detVoicingTarget + atkVoiceJitter, -1.0, 1.0));
        embouchureMotor.setTarget(std::clamp(detEmbouchureTarget + atkEmbJitter, -1.0, 1.0));
    }

    // A flautist interrupts the jet with the tongue while keeping the
    // diaphragm engaged. A short written rest can otherwise leave the
    // motor falling towards zero well into the next tongued note.
    void supportFluteAttack() noexcept {
        if (!noteActive || tongue.inReleasePhase || resp.lungVolume < 0.12) return;
        // Ka changes glottal resistance after the nominal pressure was
        // computed. Use the same open-valve reference as finger legato.
        if (currentArtic == BreathArticulation::Ka) {
            const double load = 1.0 + resp.glottalResistance * 0.95;
            nominalSteadyPm = std::max(0.15, targetEffort / load);
            detNominalSteadyPm = std::max(0.15, detTargetEffort / load);
        }
        const double lowRegister = std::clamp((72.0 - currentMidiPitch) / 10.0, 0.0, 1.0);
        const double support = targetEffort * (0.92 + 0.09 * lowRegister);
        if (diaphragmMotor.position < support || diaphragmMotor.velocity < 0.0) {
            diaphragmMotor.snap(std::max(diaphragmMotor.position, support));
            diaphragmMotor.setTarget(targetEffort * detEffortScale);
        }
        resp.oralPressure = std::max(resp.oralPressure, 0.90 * nominalSteadyPm);
    }

    // Convenience overload mapping chimera::perf::ArticulationIntent directly
    void triggerNote(double midiPitch,
                     double velocity,
                     ArticulationIntent intent,
                     bool isConnected = false,
                     double staccatoDurSec = 0.095) noexcept {
        triggerNote(midiPitch, velocity, breathArticulationFromIntent(intent, isConnected),
                    isConnected, staccatoDurSec);
    }

    // Decoupled finger-only transition: updates pitch/register & subtle embouchure/effort
    // WITHOUT disturbing an active tongue dwell/valve, articulation state, or attack jitter!
    void triggerFingerLegato(double newMidiPitch, double velocity) noexcept {
        if (tenor.stopSec > 0.0) tongue.staccatoTimer = -1.0;
        tenor = {};
        newMidiPitch = finiteClamp(newMidiPitch, 12.0, 127.0, 60.0);
        const double vel = finiteClamp(velocity, 0.05, 1.0, 0.75);
        if (!noteActive) {
            triggerNote(newMidiPitch, vel, BreathArticulation::Slur, true);
            return;
        }
        previousMidiPitch = (phraseNoteCount > 0) ? currentMidiPitch : newMidiPitch;
        currentMidiPitch = newMidiPitch;
        targetVelocity = vel;
        if (phraseNoteCount < std::numeric_limits<int>::max()) {
            ++phraseNoteCount;
        }
        const double effortBias = 0.72 + 0.56 * controls.effort;
        const double breathReserveScale = 0.84 + 0.16 * resp.lungVolume;
        detTargetEffort = std::clamp((0.46 + 0.58 * vel) * effortBias * breathReserveScale, 0.18, 1.35);
        targetEffort = std::clamp(detTargetEffort * (1.0 + atkPressJitter), 0.18, 1.35);
        const double gInstOpen = 0.95;
        detNominalSteadyPm = std::max(0.15, detTargetEffort / (1.0 + resp.glottalResistance * gInstOpen));
        nominalSteadyPm = std::max(0.15, targetEffort / (1.0 + resp.glottalResistance * gInstOpen));
        if (noteActive && !tongueStopping) {
            diaphragmMotor.setTarget(targetEffort * detEffortScale);
        }
        const double pitchBias = std::clamp((newMidiPitch - 60.0) / 36.0, -0.5, 0.5);
        detEmbouchureTarget = std::clamp(0.18 * pitchBias + (controls.touch - 0.5) * 0.45, -1.0, 1.0);
        embouchureMotor.setTarget(std::clamp(detEmbouchureTarget + atkEmbJitter, -1.0, 1.0));
    }

    // Unified active tongue-stop closure (used by both scheduled staccato expiry & explicit release)
    void beginTongueStop() noexcept {
        noteActive = false;
        tongueStopping = true;
        detEffortScale = 0.0;
        tongue.preReleaseTimer = 0.0;
        tongue.staccatoTimer = -1.0;
        tongue.inReleasePhase = false;
        tongue.burstEnergy = 0.0;
        diaphragmMotor.setResponseTimeMs(35.0, 0.95);
        diaphragmMotor.setTarget(0.0);
        tongueMotor.setResponseTimeMs(tongue.closureTime * 1000.0, 0.96);
        tongueMotor.setTarget(0.0);
    }

    // Note release (active tongue-stop for Staccato, gentle breath decay otherwise)
    void releaseNote(bool tongueStop = false) noexcept {
        // A scheduled stop may already have sealed the reed before note-off.
        if (tenor.stopSec > 0.0 && !noteActive) return;
        if (tongueStop || currentArtic == BreathArticulation::Staccato) {
            beginTongueStop();
            return;
        }
        noteActive = false;
        tongueStopping = false;
        // Start withdrawing pressure immediately. A different key arriving
        // inside the live finger gap cancels the pending tongue contact.
        tenor.pendingStop = tenor.stopSec > 0.0 || (tenor.live && timeSinceNoteOn < 0.245);
        detEffortScale = 0.0;
        tongue.preReleaseTimer = 0.0;
        tongue.staccatoTimer = -1.0;
        tongue.inReleasePhase = true;
        diaphragmMotor.setResponseTimeMs(breathReleaseMs, 0.95);
        diaphragmMotor.setTarget(0.0);
    }

    // Advance physical respiratory + tongue + embouchure ODEs by exact step dt (seconds).
    // Strictly SR-invariant & control-rate-invariant for any dt > 0!
    [[nodiscard]] BreathPerformerOutput step(double dt,
                                             double instFlowFeedback = 0.0) noexcept {
        if (!std::isfinite(dt) || dt <= 0.0) {
            return lastOutput;
        }
        dt = std::min(dt, 0.25);
        instFlowFeedback = finiteClamp(instFlowFeedback, -2.0, 2.0, 0.0);

        if (noteActive) {
            timeSinceNoteOn += dt;
            restTimer = 0.0;
        } else {
            restTimer += dt;
            if (tenor.pendingStop && restTimer >= fingerGapSec) {
                tenor.pendingStop = false;
                beginTongueStop();
            }
        }

        // 1. Correlated 3-axis woodwind motor noise (STRICTLY 0 when humanizeAmount == 0 or movement == 0!)
        syncZeroNoiseState();
        const double effNoiseAmt = humanizeAmount * std::clamp(controls.movement * 2.0, 0.0, 1.5)
                                   * identity.motorNoiseScale();
        WindNoiseOutput wNoise{};
        if (effNoiseAmt > 1.0e-9) {
            wNoise = motorNoise.step(dt, effNoiseAmt);
        }

        // 2. Physical Tongue Valve sequencing (behind-tongue dwell -> release -> optional staccato stop)
        if (noteActive) {
            if (!tongue.inReleasePhase) {
                tongue.preReleaseTimer -= dt;
                if (tongue.preReleaseTimer <= 0.0) {
                    tongue.preReleaseTimer = 0.0;
                    tongue.inReleasePhase = true;
                    detEffortScale = 1.0;
                    tongueMotor.setResponseTimeMs(tongue.releaseTime * 1000.0, 0.78);
                    tongueMotor.setTarget(1.0);
                    // After accented release, diaphragm settles smoothly back toward nominal targetEffort
                    diaphragmMotor.setResponseTimeMs(85.0, 0.92);
                    diaphragmMotor.setTarget(targetEffort);
                }
            }
            if (tongue.staccatoTimer > 0.0) {
                tongue.staccatoTimer -= dt;
                if (tongue.staccatoTimer <= 0.0) {
                    beginTongueStop();
                }
            }
        }

        // Exact pre-noise motor kinematics (never differentiate OU noise!)
        const double rawOpening = tongueMotor.step(dt);
        const double meanRawVel = (rawOpening - prevRawTongueOpening) / dt;
        prevRawTongueOpening = rawOpening;
        tongue.opening = std::clamp(rawOpening + 0.03 * wNoise.tongueAperture, 0.0, 1.0);
        tongue.openingVelocity = chimerax::dsp::flushDenormal(tongueMotor.velocity);
        resp.tongueOpening = tongue.opening;

        // Contact force stays high while tongue seals reed/ridge (including active tongue-stop closure!)
        const double sealFrac = std::clamp((0.65 - tongue.opening) / 0.65, 0.0, 1.0);
        const double cfTau = tongueStopping ? std::max(0.002, tongue.closureTime)
                                            : std::max(0.002, tongue.releaseTime);
        const double cfAlpha = -std::expm1(-dt / cfTau);
        const double targetCf = tongueStopping
            ? (0.92 * sealFrac)
            : ((currentArtic == BreathArticulation::Ha || currentArtic == BreathArticulation::Slur)
                ? 0.0
                : (sealFrac * (currentArtic == BreathArticulation::Da ? 0.55 : 0.92)));
        tongue.contactForce = chimerax::dsp::flushDenormal(tongue.contactForce + (targetCf - tongue.contactForce) * cfAlpha);

        // 3. Lumped Respiratory System ODE (exact continuous-time flow conservation!):
        //      C_m * dP_m/dt = U_lung - U_instrument
        //      U_lung        = (P_lung - P_m) / R_g
        //      U_instrument  = G_inst(tongueOpening) * P_m + 0.10 * instFlowFeedback  (SIGNED!)
        const double reserveFrac = std::clamp(resp.lungVolume, 0.0, 1.0);
        const double phraseSag = 1.0 - 0.12 * (1.0 - reserveFrac);
        // True C^1 smoothstep lung-emptying taper: 1.0 for lungVolume >= 0.12, zero slope at both 0 and 1!
        const double emptyX = std::clamp(reserveFrac / 0.12, 0.0, 1.0);
        const double emptySmooth = emptyX * emptyX * (3.0 - 2.0 * emptyX);
        const double effDiaphragm = std::max(0.0, diaphragmMotor.step(dt) * phraseSag * emptySmooth
                                             * (1.0 + 0.045 * wNoise.breathPressure));
        resp.muscleEffort = effDiaphragm;
        resp.lungPressure = effDiaphragm;

        const double rGlot = std::clamp(resp.glottalResistance, 0.12, 1.20);
        const double invRg = 1.0 / rGlot;
        const double gInst = 0.95 * (0.04 + 0.96 * tongue.opening);
        const double gTot  = invRg + gInst;
        const double uFb   = instFlowFeedback * 0.10; // Signed feedback flow!
        const double p0    = resp.oralPressure;
        const double pEqRaw = (resp.lungPressure * invRg - uFb) / gTot;
        const double tauPm = std::max(0.0015, resp.oralCompliance / gTot);
        const double pmAlpha = -std::expm1(-dt / tauPm);
        const double p1Raw = p0 + (pEqRaw - p0) * pmAlpha;

        // Exact analytical step-mean oral pressure & conserved glottal flow:
        //   C_m * (P1 - P0) == dt * (uLungMean - uInstActiveMean) identically, including zero-crossing clamp!
        double p1 = 0.0;
        double pBar = 0.0;
        double uLungMean = 0.0;
        if (p1Raw < 0.0) {
            p1 = 0.0;
            if (p0 > 0.0 && pEqRaw < 0.0 && dt > 1.0e-12) {
                const double tZero = std::min(dt, tauPm * std::log1p(p0 / (-pEqRaw)));
                const double pIntActive = pEqRaw * tZero + tauPm * p0;
                pBar = pIntActive / dt;
                uLungMean = (resp.lungPressure * tZero - pIntActive) * invRg / dt;
            }
        } else if (p1Raw > 1.85) {
            p1 = 1.85;
            const double meanWeight = (dt > 1.0e-12) ? (tauPm / dt) * pmAlpha : 1.0;
            pBar = std::clamp(pEqRaw + (p0 - pEqRaw) * meanWeight, 0.0, 1.85);
            uLungMean = (resp.lungPressure - pBar) * invRg;
        } else {
            p1 = p1Raw;
            const double meanWeight = (dt > 1.0e-12) ? (tauPm / dt) * pmAlpha : 1.0;
            pBar = pEqRaw + (p0 - pEqRaw) * meanWeight;
            uLungMean = (resp.lungPressure - pBar) * invRg;
        }
        resp.oralPressure = chimerax::dsp::flushDenormal(p1);
        resp.airflow = chimerax::dsp::flushDenormal(gInst * resp.oralPressure + uFb);

        // Auto-clear tongueStopping once a tongue-stopped note has fully sealed and depressurized
        if (tongueStopping && !noteActive && tongue.opening < 0.01 && resp.oralPressure < 1.0e-3) {
            tongueStopping = false;
        }

        // Long phrases draw down lungVolume all the way to 0.0; rests inhale smoothly back toward 1.0
        if (noteActive && uLungMean > 1.0e-6) {
            constexpr double kBreathDrainPerSec = 0.075; // ~13 s full-effort phrase capacity
            resp.lungVolume = std::clamp(resp.lungVolume - kBreathDrainPerSec * uLungMean * dt, 0.0, 1.0);
        } else if (!noteActive && restTimer > 0.04) {
            const double inhaleAlpha = -std::expm1(-dt / 0.45);
            resp.lungVolume = std::clamp(resp.lungVolume + (1.0 - resp.lungVolume) * inhaleAlpha, 0.0, 1.0);
        }

        // SR-invariant aerodynamic release puff ODE driven by step-mean release velocity & step-mean P_m:
        //   dB/dt = -B / tau_b + gain * max(0, meanRawVel) * pBar   (active release only, 0 on stop/sustain!)
        if (tongueStopping) {
            tongue.burstEnergy = 0.0;
        } else {
            double articBurstGain = 0.0;
            switch (currentArtic) {
                case BreathArticulation::Ta:       articBurstGain = 1.15; break;
                case BreathArticulation::Da:       articBurstGain = 0.62; break;
                case BreathArticulation::Ka:       articBurstGain = 0.80; break;
                case BreathArticulation::Staccato: articBurstGain = 1.25; break;
                case BreathArticulation::Accent:   articBurstGain = 1.60; break;
                case BreathArticulation::Ha:
                case BreathArticulation::Slur:
                default:                           articBurstGain = 0.0;  break;
            }
            const bool activeReleasePuff = noteActive && tongue.inReleasePhase && (articBurstGain > 0.0);
            const double releaseVel = activeReleasePuff ? std::max(0.0, meanRawVel) : 0.0;
            constexpr double kBurstTau = 0.016;
            const double burstAlpha = -std::expm1(-dt / kBurstTau);
            const double burstEq = articBurstGain * (0.55 + 0.45 * targetVelocity)
                                   * kBurstTau * releaseVel * pBar;
            tongue.burstEnergy = chimerax::dsp::flushDenormal(
                std::clamp(tongue.burstEnergy + (burstEq - tongue.burstEnergy) * burstAlpha, 0.0, 1.5));
        }

        // 4. Advance embouchure & oral-cavity voicing 2nd-order biomechanical motors
        const double embPos = embouchureMotor.step(dt);
        const double voiPos = voicingMotor.step(dt);

        // Assemble continuous performer output
        BreathPerformerOutput out;
        // Scale oralPressure relative to nominalSteadyPm so steady mf = ~1.0,
        // accented release overshoots (~1.15-1.30), Ha ramps smoothly (0.2 -> 1.0),
        // and long-phrase breath drawdown gently tapers energy!
        const double normDenom = std::max(0.18, nominalSteadyPm);
        out.oralPressureScale = std::clamp(resp.oralPressure / normDenom, 0.0, 1.85);
        out.tongueOpening = tongue.opening;
        out.tongueContactForce = tongue.contactForce;
        out.tongueBurst = (currentArtic == BreathArticulation::Ha || currentArtic == BreathArticulation::Slur)
            ? 0.0 : tongue.burstEnergy;
        out.embouchureOffset = std::clamp(embPos + 0.08 * wNoise.embouchure, -1.0, 1.0);
        out.oralVoicing = std::clamp(voiPos + 0.06 * wNoise.embouchure + 0.03 * wNoise.breathPressure, -1.0, 1.0);
        out.subtone = std::clamp(baseSubtone + 0.15 * std::max(0.0, 0.35 - resp.lungVolume), 0.0, 1.0);

        // Shakuhachi continuous pitched <-> unpitched coherence & meri/kari
        const double lowBreathUnpitch = std::clamp((0.32 - out.oralPressureScale) / 0.32, 0.0, 1.0) * 0.45;
        out.breathCoherence = std::clamp(baseBreathCoherence - lowBreathUnpitch
                                         + 0.05 * wNoise.breathPressure, 0.0, 1.0);
        out.meriKariOffset = std::clamp(baseMeriKari + 0.08 * wNoise.embouchure, -1.0, 1.0);

        // Crisp finger transition speed (3..12 ms) modulated by performer precision & leap distance
        const double leapSt = std::abs(currentMidiPitch - previousMidiPitch);
        const double baseFingerMs = 4.2 + 3.2 * (1.0 - identity.attackSpeed) + 0.18 * std::min(12.0, leapSt);
        out.fingerTransitionMs = std::clamp(baseFingerMs, 3.0, 12.0);

        // Subtle biomechanical pitch life (strictly 0.0 when effNoiseAmt == 0!)
        out.pitchMicroCents = chimerax::dsp::flushDenormal(
            3.2 * wNoise.embouchure + 2.4 * wNoise.breathPressure);

        lastOutput = out;
        return out;
    }

    // Audio-rate convenience wrapper (steps exact ODE per sample for zero control-rate staircasing
    // and 100% prime block-size invariance!)
    [[nodiscard]] BreathPerformerOutput processSample(double instFlowFeedback = 0.0) noexcept {
        return step(1.0 / sampleRate, instFlowFeedback);
    }
};

} // namespace chimera::perf
