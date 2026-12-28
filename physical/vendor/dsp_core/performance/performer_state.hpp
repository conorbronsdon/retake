#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

#include "../dsp_utils.hpp"

namespace chimera::perf {

#ifndef CHIMERA_PERF_FINITE_HELPERS
#define CHIMERA_PERF_FINITE_HELPERS
namespace detail {

[[nodiscard]] inline double finiteOr(double x, double fallback) noexcept {
    return std::isfinite(x) ? x : fallback;
}

[[nodiscard]] inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
    return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
}

[[nodiscard]] inline bool isPositiveFinite(double x) noexcept {
    return std::isfinite(x) && (x > 0.0);
}

} // namespace detail
#endif

// Explicit physical articulation intents shared across PerformanceEngine,
// family performers, DemoMidiPlayer, and offline render tools.
enum class ArticulationIntent : uint8_t {
    Default = 0,
    Legato,
    Staccato,
    Accent,
    Marcato,
    Tenuto,
    Spiccato,
    SulPonticello,
    SulTasto,
    TonguedTa,
    TonguedDa,
    TonguedKa,
    BreathHa,
    CongaBass,
    CongaOpen,
    CongaMuted,
    CongaSlap,
    HammerOn,
    PullOff,
    PalmMute,
    Harmonic,
    Count
};

inline constexpr int kArticulationIntentCount =
    static_cast<int>(ArticulationIntent::Count);

[[nodiscard]] inline constexpr ArticulationIntent articulationFromInt(int code) noexcept {
    if (code < 0 || code >= kArticulationIntentCount) {
        return ArticulationIntent::Default;
    }
    return static_cast<ArticulationIntent>(code);
}

enum class PerformerProfile : uint8_t {
    ClassicalSoloist = 0,
    OrchestralSection = 1,
    JazzImproviser = 2,
    DelicateChamber = 3,
    AggressiveContemporary = 4,
    Beginner = 5,
    Count
};

inline constexpr int kPerformerProfileCount =
    static_cast<int>(PerformerProfile::Count);

// Musician-oriented macro controls (8 controls, neutral 0.5 defaults).
// movement == 0.0 strictly disables stochastic motor noise.
struct MusicianControls {
    double effort = 0.5;       // 0 = whisper/pp, 0.5 = mf, 1 = fff/straining
    double touch = 0.5;        // 0 = gentle/soft contact, 1 = crisp/hard attack
    double position = 0.5;     // 0 = sul tasto / neck / edge, 1 = sul pont / bridge / center
    double movement = 0.5;     // 0 = zero motor noise (deterministic), 1 = animated human motion
    double expression = 0.5;   // 0 = static/flat, 1 = vivid vibrato & phrase shaping
    double precision = 0.5;    // 0 = loose/unsteady, 1 = studio-tight motor/timing precision
    double resonance = 0.5;    // 0 = dry/damped, 1 = open/ringing/sympathetic
    double perspective = 0.5;  // 0 = close/player, 1 = distant/audience

    [[nodiscard]] static constexpr MusicianControls neutral() noexcept {
        return MusicianControls{};
    }

    void clampAll() noexcept {
        effort = detail::finiteClamp(effort, 0.0, 1.0, 0.5);
        touch = detail::finiteClamp(touch, 0.0, 1.0, 0.5);
        position = detail::finiteClamp(position, 0.0, 1.0, 0.5);
        movement = detail::finiteClamp(movement, 0.0, 1.0, 0.5);
        expression = detail::finiteClamp(expression, 0.0, 1.0, 0.5);
        precision = detail::finiteClamp(precision, 0.0, 1.0, 0.5);
        resonance = detail::finiteClamp(resonance, 0.0, 1.0, 0.5);
        perspective = detail::finiteClamp(perspective, 0.0, 1.0, 0.5);
    }
};

// Characteristic physical/stylistic traits of a performer.
struct PerformerIdentity {
    double timingPrecision = 0.85;   // 0..1: onset & phrase timing steadiness
    double motorPrecision = 0.85;    // 0..1: inverse motor noise magnitude
    double attackSpeed = 0.65;       // 0..1: speed of attack gestures
    double vibratoRate = 5.6;        // Hz: idiomatic vibrato oscillation rate
    double vibratoDepth = 0.45;      // 0..1: normalized expressive vibrato depth
    double gestureStrength = 0.70;   // 0..1: phrase arc & micro-dynamic shaping strength
    double articulationBias = 0.50;  // 0..1: 0 = legato-leaning, 1 = detached/crisp
    double expressionRange = 0.75;   // 0..1: dynamic & timbral expressivity span

    // Approximate vibrato peak excursion in semitones (0.0 .. ~0.45 st)
    [[nodiscard]] constexpr double vibratoDepthSemitones() const noexcept {
        return vibratoDepth * 0.45;
    }

    // Motor noise scale factor in [0.15, 1.85] derived from motorPrecision
    [[nodiscard]] constexpr double motorNoiseScale() const noexcept {
        return 0.15 + 1.70 * (1.0 - motorPrecision);
    }

    [[nodiscard]] PerformerIdentity sanitized() const noexcept {
        PerformerIdentity out;
        out.timingPrecision = detail::finiteClamp(timingPrecision, 0.0, 1.0, 0.85);
        out.motorPrecision = detail::finiteClamp(motorPrecision, 0.0, 1.0, 0.85);
        out.attackSpeed = detail::finiteClamp(attackSpeed, 0.0, 1.0, 0.65);
        out.vibratoRate = detail::finiteClamp(vibratoRate, 0.5, 15.0, 5.6);
        out.vibratoDepth = detail::finiteClamp(vibratoDepth, 0.0, 1.0, 0.45);
        out.gestureStrength = detail::finiteClamp(gestureStrength, 0.0, 1.0, 0.70);
        out.articulationBias = detail::finiteClamp(articulationBias, 0.0, 1.0, 0.50);
        out.expressionRange = detail::finiteClamp(expressionRange, 0.0, 1.0, 0.75);
        return out;
    }

    [[nodiscard]] static constexpr PerformerIdentity ClassicalSoloist() noexcept {
        return PerformerIdentity{
            0.90,  // timingPrecision
            0.90,  // motorPrecision
            0.68,  // attackSpeed
            5.8,   // vibratoRate (Hz)
            0.62,  // vibratoDepth
            0.82,  // gestureStrength
            0.48,  // articulationBias
            0.88   // expressionRange
        };
    }

    [[nodiscard]] static constexpr PerformerIdentity OrchestralSection() noexcept {
        return PerformerIdentity{
            0.82,  // timingPrecision
            0.84,  // motorPrecision
            0.55,  // attackSpeed
            5.3,   // vibratoRate (Hz)
            0.45,  // vibratoDepth
            0.58,  // gestureStrength
            0.42,  // articulationBias
            0.65   // expressionRange
        };
    }

    [[nodiscard]] static constexpr PerformerIdentity JazzImproviser() noexcept {
        return PerformerIdentity{
            0.74,  // timingPrecision (laid-back / elastic pocket)
            0.78,  // motorPrecision
            0.76,  // attackSpeed
            5.1,   // vibratoRate (Hz)
            0.52,  // vibratoDepth
            0.86,  // gestureStrength
            0.64,  // articulationBias
            0.92   // expressionRange
        };
    }

    [[nodiscard]] static constexpr PerformerIdentity DelicateChamber() noexcept {
        return PerformerIdentity{
            0.92,  // timingPrecision
            0.94,  // motorPrecision
            0.46,  // attackSpeed
            5.2,   // vibratoRate (Hz)
            0.34,  // vibratoDepth
            0.68,  // gestureStrength
            0.35,  // articulationBias (smooth, connected)
            0.74   // expressionRange
        };
    }

    [[nodiscard]] static constexpr PerformerIdentity AggressiveContemporary() noexcept {
        return PerformerIdentity{
            0.88,  // timingPrecision
            0.76,  // motorPrecision (raw physical grit)
            0.94,  // attackSpeed
            6.3,   // vibratoRate (Hz)
            0.55,  // vibratoDepth
            0.95,  // gestureStrength
            0.84,  // articulationBias (marcato/detached)
            0.96   // expressionRange
        };
    }

    [[nodiscard]] static constexpr PerformerIdentity Beginner() noexcept {
        return PerformerIdentity{
            0.38,  // timingPrecision
            0.32,  // motorPrecision (pronounced tremor/drift)
            0.40,  // attackSpeed
            4.5,   // vibratoRate (Hz)
            0.20,  // vibratoDepth
            0.35,  // gestureStrength
            0.55,  // articulationBias
            0.42   // expressionRange
        };
    }

    [[nodiscard]] static constexpr PerformerIdentity fromProfile(PerformerProfile profile) noexcept {
        switch (profile) {
            case PerformerProfile::ClassicalSoloist:       return ClassicalSoloist();
            case PerformerProfile::OrchestralSection:      return OrchestralSection();
            case PerformerProfile::JazzImproviser:         return JazzImproviser();
            case PerformerProfile::DelicateChamber:        return DelicateChamber();
            case PerformerProfile::AggressiveContemporary: return AggressiveContemporary();
            case PerformerProfile::Beginner:               return Beginner();
            case PerformerProfile::Count:
            default:                                       return ClassicalSoloist();
        }
    }

    [[nodiscard]] static constexpr PerformerIdentity fromIndex(int index) noexcept {
        if (index < 0 || index >= kPerformerProfileCount) {
            return ClassicalSoloist();
        }
        return fromProfile(static_cast<PerformerProfile>(index));
    }
};

// Continuous physical & musical state of a virtual performer.
// All time evolution uses exact continuous-time exponential integration so
// state trajectories are invariant across sample rates and control rates.
struct PerformerState {
    double effort = 0.5;                 // 0..1 current physical exertion
    double tension = 0.15;               // 0..1 muscular/embouchure/arm tension
    double fatigue = 0.0;                // 0..1 accumulated fatigue across sustained effort
    double breathReserve = 1.0;          // 0..1 respiratory reserve (1 = full lungs)
    double phrasePosition = 0.0;         // 0..1 normalized progress through current phrase
    double timeSinceAttack = 0.0;        // seconds since latest note onset
    double timeSinceRest = 0.0;          // seconds spent in current continuous phrase
    double restDuration = 2.0;           // seconds spent in current/preceding rest
    double previousVelocity = 0.0;       // 0..1 previous note velocity
    double previousPitch = 60.0;         // MIDI pitch of previous note
    double currentPitch = 60.0;          // MIDI pitch of current note
    double currentVelocity = 0.0;        // 0..1 current note velocity
    double attackIntent = 0.5;           // 0..1 sharpness/energy of current onset
    ArticulationIntent articulationIntent = ArticulationIntent::Default;
    double expressionIntent = 0.5;       // 0..1 planned expressive intensity
    PerformerIdentity performerIdentity = PerformerIdentity::ClassicalSoloist();

    // Phrase continuity & feedback memory
    int connectedNoteCount = 0;          // 1 on first note after rest, increments across phrase
    double lastRmsFeedback = 0.0;        // latest smoothed acoustic RMS feedback
    double lastSpeakError = 0.0;         // latest speak deficit/overshoot feedback
    bool noteActive = false;
    uint64_t seed = 0x517CC1B727220A95ULL;

    // Minimum silence duration (s) that counts as a phrase-resetting rest/breath
    static constexpr double kPhraseRestThresholdSec = 0.12;

    void reset(uint64_t newSeed = 0x517CC1B727220A95ULL) noexcept {
        seed = (newSeed == 0ULL) ? 0x517CC1B727220A95ULL : newSeed;
        effort = 0.5;
        tension = 0.12;
        fatigue = 0.0;
        breathReserve = 1.0;
        phrasePosition = 0.0;
        timeSinceAttack = 0.0;
        timeSinceRest = 0.0;
        restDuration = 2.0;
        previousVelocity = 0.0;
        previousPitch = 60.0;
        currentPitch = 60.0;
        currentVelocity = 0.0;
        attackIntent = 0.5;
        articulationIntent = ArticulationIntent::Default;
        expressionIntent = 0.5;
        connectedNoteCount = 0;
        lastRmsFeedback = 0.0;
        lastSpeakError = 0.0;
        noteActive = false;
    }

    void setIdentity(const PerformerIdentity& identity) noexcept {
        performerIdentity = identity.sanitized();
    }

    // Records a new note event and updates phrase memory (fresh post-rest onset
    // vs connected phrase continuation).
    void onNoteOn(double midiPitch,
                  double velocity,
                  ArticulationIntent articulation = ArticulationIntent::Default,
                  const MusicianControls& controls = MusicianControls{}) noexcept {
        const double safePitch = detail::finiteClamp(midiPitch, -128.0, 256.0, 60.0);
        const double vel = detail::finiteClamp(velocity, 0.0, 1.0, 0.0);
        MusicianControls safeCtrl = controls;
        safeCtrl.clampAll();

        const bool isFreshPhrase =
            (!noteActive && restDuration >= kPhraseRestThresholdSec) || (connectedNoteCount == 0);

        if (connectedNoteCount > 0) {
            previousPitch = currentPitch;
            previousVelocity = currentVelocity;
        } else {
            previousPitch = safePitch;
            previousVelocity = 0.0;
        }

        currentPitch = safePitch;
        currentVelocity = vel;
        articulationIntent = articulation;
        timeSinceAttack = 0.0;
        noteActive = true;

        if (isFreshPhrase) {
            connectedNoteCount = 1;
            timeSinceRest = 0.0;
            phrasePosition = 0.0;
        } else if (connectedNoteCount < std::numeric_limits<int>::max()) {
            ++connectedNoteCount;
        }
        restDuration = 0.0;

        // Compute attack & expression intents from velocity, articulation,
        // identity, controls, and phrase position.
        double artAttackOffset = 0.0;
        switch (articulation) {
            case ArticulationIntent::Legato:
            case ArticulationIntent::HammerOn:
            case ArticulationIntent::PullOff:
            case ArticulationIntent::BreathHa:
            case ArticulationIntent::SulTasto:
                artAttackOffset = -0.25;
                break;
            case ArticulationIntent::Tenuto:
            case ArticulationIntent::TonguedDa:
                artAttackOffset = -0.10;
                break;
            case ArticulationIntent::Accent:
            case ArticulationIntent::TonguedTa:
            case ArticulationIntent::Spiccato:
                artAttackOffset = 0.18;
                break;
            case ArticulationIntent::Marcato:
            case ArticulationIntent::TonguedKa:
            case ArticulationIntent::CongaSlap:
                artAttackOffset = 0.28;
                break;
            case ArticulationIntent::Staccato:
                artAttackOffset = 0.14;
                break;
            default:
                break;
        }

        const double phraseContinuityAtten =
            isFreshPhrase ? 0.0 : -0.10 * std::min(1.0, static_cast<double>(connectedNoteCount - 1) * 0.25);

        const double baseAttack =
            0.45 * vel +
            0.25 * safeCtrl.touch +
            0.20 * performerIdentity.attackSpeed +
            0.10 * performerIdentity.articulationBias +
            artAttackOffset +
            phraseContinuityAtten;
        attackIntent = std::clamp(baseAttack, 0.05, 1.0);

        const double baseEffort =
            0.50 * vel +
            0.35 * safeCtrl.effort +
            0.15 * performerIdentity.gestureStrength;
        // Blend smoothly if already mid-phrase so connected notes inherit momentum
        const double blend = isFreshPhrase ? 0.80 : 0.45;
        effort = std::clamp(effort + blend * (baseEffort - effort), 0.05, 1.0);

        const double phraseArcBoost =
            performerIdentity.gestureStrength * 0.22 * std::sin(chimerax::dsp::kPi * std::min(phrasePosition, 1.0));
        expressionIntent = std::clamp(
            0.45 * safeCtrl.expression +
                0.35 * performerIdentity.expressionRange +
                0.20 * vel +
                phraseArcBoost,
            0.0,
            1.0);

        // Fresh onset from rest carries a brief muscular readiness transient;
        // deep phrase continuation carries accumulated tension.
        const double intervalSemitones = std::abs(currentPitch - previousPitch);
        const double leapTension = std::min(0.18, intervalSemitones * 0.012);
        tension = std::clamp(
            tension + (isFreshPhrase ? 0.06 : 0.04) + leapTension * (1.0 - 0.4 * performerIdentity.motorPrecision),
            0.0,
            1.0);
    }

    void onNoteOff() noexcept {
        noteActive = false;
    }

    // Exact continuous-time phrase & physiological state update.
    // Sample-rate and control-rate invariant for any finite dt > 0.
    void updatePhraseContext(double dt, bool isNoteActive, double rmsFeedback = 0.0) noexcept {
        if (!detail::isPositiveFinite(dt)) {
            return;
        }

        const double safeDt = std::min(dt, 1.0e6);
        noteActive = isNoteActive;
        const double safeRms = detail::finiteClamp(rmsFeedback, 0.0, 2.0, 0.0);
        lastRmsFeedback = chimerax::dsp::flushDenormal(safeRms);

        // Exact exponential step helper: 1 - exp(-dt / tau)
        auto expAlpha = [safeDt](double tau) noexcept -> double {
            const double safeTau = std::max(tau, 1.0e-5);
            return -std::expm1(-safeDt / safeTau);
        };

        constexpr double kMaxElapsedSec = 1.0e9;
        if (isNoteActive) {
            timeSinceAttack = std::min(timeSinceAttack + safeDt, kMaxElapsedSec);
            timeSinceRest = std::min(timeSinceRest + safeDt, kMaxElapsedSec);
            restDuration = 0.0;

            // Phrase position smoothly advances across a ~3.5 s nominal phrase
            constexpr double kPhraseTauSec = 3.5;
            phrasePosition = std::clamp(-std::expm1(-timeSinceRest / kPhraseTauSec), 0.0, 1.0);

            // Breath reserve depletes exponentially according to exertion & acoustic demand
            const double depleteRate = 0.07 + 0.14 * effort + 0.03 * safeRms;
            breathReserve = std::clamp(
                chimerax::dsp::flushDenormal(breathReserve * std::exp(-depleteRate * safeDt)),
                0.05,
                1.0);

            // Fatigue accumulates slowly during sustained high-effort playing
            const double targetFatigue = std::clamp(
                0.10 + 0.65 * effort + 0.25 * tension - 0.15 * performerIdentity.motorPrecision,
                0.0,
                1.0);
            constexpr double kFatigueTauSec = 16.0;
            fatigue = std::clamp(
                chimerax::dsp::flushDenormal(fatigue + (targetFatigue - fatigue) * expAlpha(kFatigueTauSec)),
                0.0,
                1.0);

            // Muscular tension rises with effort, fatigue, and depleted breath
            const double targetTension = std::clamp(
                0.10 + 0.42 * effort + 0.28 * fatigue + 0.22 * (1.0 - breathReserve),
                0.0,
                1.0);
            constexpr double kTensionTauSec = 0.35;
            tension = std::clamp(
                chimerax::dsp::flushDenormal(tension + (targetTension - tension) * expAlpha(kTensionTauSec)),
                0.0,
                1.0);

            // Closed-loop micro-compensation: if instrument RMS is significantly below
            // expected effort level after initial attack, musician slightly increases effort.
            const double expectedRms = 0.10 + 0.55 * effort;
            const double speakDeficit = (timeSinceAttack > 0.03)
                ? std::clamp(expectedRms - safeRms, -0.35, 0.35)
                : 0.0;
            lastSpeakError = chimerax::dsp::flushDenormal(speakDeficit);

            const double targetEffort = std::clamp(
                0.55 * currentVelocity + 0.45 * effort + 0.18 * speakDeficit,
                0.05,
                1.0);
            constexpr double kEffortTauSec = 0.25;
            effort = std::clamp(
                chimerax::dsp::flushDenormal(effort + (targetEffort - effort) * expAlpha(kEffortTauSec)),
                0.05,
                1.0);
        } else {
            restDuration = std::min(restDuration + safeDt, kMaxElapsedSec);
            lastSpeakError = 0.0;

            if (restDuration >= kPhraseRestThresholdSec) {
                timeSinceRest = 0.0;
                phrasePosition = 0.0;
                connectedNoteCount = 0;
            }

            // Breath refills briskly on rest (~0.45 s inhale time constant)
            constexpr double kBreathRefillTauSec = 0.45;
            breathReserve = std::clamp(
                chimerax::dsp::flushDenormal(breathReserve + (1.0 - breathReserve) * expAlpha(kBreathRefillTauSec)),
                0.05,
                1.0);

            // Fatigue recovers over a few seconds of rest
            constexpr double kFatigueRecoverTauSec = 4.0;
            fatigue = std::clamp(
                chimerax::dsp::flushDenormal(fatigue * std::exp(-safeDt / kFatigueRecoverTauSec)),
                0.0,
                1.0);

            // Tension relaxes to resting posture
            constexpr double kTensionRelaxTauSec = 0.25;
            constexpr double kRestingTension = 0.08;
            tension = std::clamp(
                chimerax::dsp::flushDenormal(tension + (kRestingTension - tension) * expAlpha(kTensionRelaxTauSec)),
                0.0,
                1.0);

            // Effort settles toward ready/neutral state
            constexpr double kEffortRestTauSec = 0.22;
            constexpr double kRestingEffort = 0.20;
            effort = std::clamp(
                chimerax::dsp::flushDenormal(effort + (kRestingEffort - effort) * expAlpha(kEffortRestTauSec)),
                0.05,
                1.0);
        }
    }
};

} // namespace chimera::perf
