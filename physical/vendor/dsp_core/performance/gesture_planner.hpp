#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "../dsp_utils.hpp"
#include "performer_state.hpp"

namespace chimera::perf {

// Discrete note-on event with explicit physical articulation and optional MPE initial state.
struct NoteEvent {
    double midiPitch = 60.0;
    double velocity = 0.7;
    ArticulationIntent articulation = ArticulationIntent::Default;
    double pitchBendSemitones = 0.0;
    double mpeSlide = 0.5;
    double mpePressure = 0.0;
};

// Continuous MPE / MIDI controller state.
struct MpeInput {
    double pitchBendSemitones = 0.0;
    double pressure = 0.0;      // 0..1 aftertouch / breath controller
    double slide = 0.5;         // 0..1 CC74 timbral slide
    double expressionCc = 1.0;  // 0..1 CC11 expression
    double modWheel = 0.0;      // 0..1 CC1 vibrato boost
};

// Closed-loop acoustic/mechanical feedback from the instrument physics.
struct InstrumentFeedback {
    double rms = 0.0;              // 0..2 short-term acoustic RMS
    double speakError = 0.0;       // [-1, +1]: >0 = speaking too slowly, <0 = over-excited/gritty
    double centroidNorm = 0.5;     // 0..1 normalized spectral centroid (brightness)
    double pitchErrorCents = 0.0;  // [-100, +100]: positive = sharp, negative = flat
};

// Scheduled biomechanical motor targets produced at control rate (~1000 Hz).
struct GestureTargets {
    double effortTarget = 0.0;          // 0..1 muscular exertion
    double attackEnergy = 0.0;          // 0..1 onset transient drive (decays after attack)
    double sustainDrive = 0.0;          // 0..1 steady bow velocity / breath flow / drive
    double contactForce = 0.0;          // 0..1 bow force / lip tension / finger pressure
    double contactPosition = 0.5;       // 0..1 bow beta / pluck pos / strike radius
    double articulationGate = 0.0;      // 0..1 tongue valve / contact engagement
    double vibratoDepth = 0.0;          // semitones peak vibrato excursion
    double vibratoRateHz = 5.5;         // Hz current vibrato rate
    double vibratoValue = 0.0;          // instantaneous vibrato displacement (semitones)
    double vibratoSlope = 0.0;          // instantaneous vibrato derivative (semitones/s)
    double pitchOffsetSemitones = 0.0;  // bend + portamento/scoop + intonation correction
    double dampingTarget = 0.0;         // 0..1 palm mute / left-hand / staccato damping
    double vocalTractOpen = 0.5;        // 0..1 oral cavity / formant openness
    double releaseSoftness = 0.5;       // 0..1 smooth tail vs crisp stop on release
    bool isFreshPhraseOnset = true;     // true on 1st note after rest, false mid-phrase
    int phraseNoteIndex = 0;            // 1 = post-rest onset, 5 = 5th connected note
};

// Control-rate (~1000 Hz sample-counted, strictly block-size-invariant) musical gesture
// and phrase planner. Schedules biomechanical motor targets from MIDI/MPE, articulation
// intent, performer identity, phrase history, and closed-loop acoustic feedback.
//
// Timeline invariant: committed PerformerState advances strictly by elapsed audio
// samples (flushed at control-tick completion and before any mid-tick noteOn/noteOff),
// never leading the audio timeline by a control tick.
struct GesturePlanner {
    double sampleRate = 48000.0;
    double sampleDt = 1.0 / 48000.0;
    double controlRateHz = 1000.0;
    int samplesPerControlStep = 48;
    double controlDt = 1.0 / 1000.0;
    int sampleCounter = 0;
    int pendingElapsedSamples = 0;

    MpeInput mpe{};
    GestureTargets targets{};

    // Internal gesture evolution state (all exact exponential / continuous-time)
    double attackTransient = 0.0;
    double attackDecayTau = 0.030;
    double pitchApproachOffset = 0.0;
    double pitchApproachTau = 0.045;
    double vibratoPhase = 0.0;
    double vibratoEnv = 0.0;
    double vibratoDelaySec = 0.14;
    double phraseArcLevel = 0.0;

    // Closed-loop bounded adaptation states (zero-mean resting, stable)
    double adaptDrive = 0.0;
    double adaptForce = 0.0;
    double adaptPosition = 0.0;
    double adaptIntonationSt = 0.0;

    // Note-onset phrase snapshot
    bool freshOnset = true;
    double noteVelocity = 0.0;
    double lastIntervalSemitones = 0.0;

    void prepare(double sr, double ctrlRateHz = 1000.0) noexcept {
        sampleRate = detail::finiteClamp(sr, 8000.0, 1536000.0, 48000.0);
        sampleDt = 1.0 / sampleRate;
        controlRateHz = detail::finiteClamp(ctrlRateHz, 100.0, sampleRate, 1000.0);
        samplesPerControlStep = std::max(1, static_cast<int>(std::llround(sampleRate / controlRateHz)));
        controlDt = static_cast<double>(samplesPerControlStep) * sampleDt;
        sampleCounter = 0;
        pendingElapsedSamples = 0;
    }

    void reset() noexcept {
        sampleCounter = 0;
        pendingElapsedSamples = 0;
        mpe = MpeInput{};
        targets = GestureTargets{};
        attackTransient = 0.0;
        attackDecayTau = 0.030;
        pitchApproachOffset = 0.0;
        pitchApproachTau = 0.045;
        vibratoPhase = 0.0;
        vibratoEnv = 0.0;
        vibratoDelaySec = 0.14;
        phraseArcLevel = 0.0;
        adaptDrive = 0.0;
        adaptForce = 0.0;
        adaptPosition = 0.0;
        adaptIntonationSt = 0.0;
        freshOnset = true;
        noteVelocity = 0.0;
        lastIntervalSemitones = 0.0;
    }

    void setMpeInput(const MpeInput& input) noexcept {
        mpe.pitchBendSemitones = detail::finiteClamp(input.pitchBendSemitones, -48.0, 48.0, 0.0);
        mpe.pressure = detail::finiteClamp(input.pressure, 0.0, 1.0, 0.0);
        mpe.slide = detail::finiteClamp(input.slide, 0.0, 1.0, 0.5);
        mpe.expressionCc = detail::finiteClamp(input.expressionCc, 0.0, 1.0, 1.0);
        mpe.modWheel = detail::finiteClamp(input.modWheel, 0.0, 1.0, 0.0);
    }

    // Commits any elapsed audio samples since the last tick/event so PerformerState
    // reflects exact audio time before a discrete event or at tick completion.
    void flushPendingTime(PerformerState& state,
                          const MusicianControls& controls,
                          const InstrumentFeedback& feedback) noexcept {
        if (pendingElapsedSamples > 0) {
            const double elapsedSec = static_cast<double>(pendingElapsedSamples) * sampleDt;
            pendingElapsedSamples = 0;
            stepControlTick(elapsedSec, state, controls, feedback);
        }
    }

    // Recomputes target snapshot from current committed state without advancing time.
    void refreshTargets(const PerformerState& state, const MusicianControls& controls) noexcept {
        MusicianControls safeCtrl = controls;
        safeCtrl.clampAll();
        computeTargets(state, safeCtrl, 0.0);
    }

    // Pure read-only prediction of vibrato (value, slope) dtAhead seconds from current
    // committed phase/envelope — used for C1 Hermite segment endpoints without mutating state.
    void predictVibratoAt(double dtAhead,
                          const PerformerState& state,
                          const MusicianControls& controls,
                          double& outVal,
                          double& outSlope) const noexcept {
        const double dt = detail::isPositiveFinite(dtAhead) ? std::min(dtAhead, 1.0e6) : 0.0;
        const PerformerIdentity& id = state.performerIdentity;
        MusicianControls safeCtrl = controls;
        safeCtrl.clampAll();

        const double vibRate = detail::finiteClamp(targets.vibratoRateHz, 0.5, 15.0, 5.5);
        const double omega = chimerax::dsp::kTwoPi * vibRate;
        const double remDt = std::fmod(dt, 1.0 / vibRate);
        const double futurePhase = detail::finiteOr(std::fmod(vibratoPhase + omega * remDt, chimerax::dsp::kTwoPi), 0.0);

        // Predict vibrato envelope over dtAhead without mutating committed vibratoEnv
        double futureEnv = vibratoEnv;
        if (dt > 0.0) {
            const double futureTimeSinceAttack = state.timeSinceAttack + dt;
            const double targetVibEnv =
                (state.noteActive && futureTimeSinceAttack >= vibratoDelaySec) ? 1.0 : 0.0;
            const double vibTau = (targetVibEnv > futureEnv) ? 0.16 : 0.08;
            const double aVib = -std::expm1(-dt / vibTau);
            futureEnv = futureEnv + (targetVibEnv - futureEnv) * aVib;
        }

        const double vibAllow = articulationVibratoAllow(state.articulationIntent);
        const double futureDepth = std::clamp(
            (id.vibratoDepthSemitones() * (0.35 + 1.15 * safeCtrl.expression) + 0.35 * mpe.modWheel) *
                vibAllow * futureEnv * (0.85 + 0.30 * phraseArcLevel),
            0.0,
            1.0);

        outVal = chimerax::dsp::flushDenormal(futureDepth * std::sin(futurePhase));
        outSlope = chimerax::dsp::flushDenormal(futureDepth * omega * std::cos(futurePhase));
    }

    // Schedules a new note onset, first flushing any elapsed audio samples so phrase
    // timing & rest duration are sample-accurate.
    void onNoteOn(const NoteEvent& ev,
                  PerformerState& state,
                  const MusicianControls& controls,
                  const InstrumentFeedback& feedback = InstrumentFeedback{}) noexcept {
        MusicianControls safeCtrl = controls;
        safeCtrl.clampAll();

        flushPendingTime(state, safeCtrl, feedback);

        const double prevRest = state.restDuration;
        const bool wasActive = state.noteActive;
        const double priorPitch = state.currentPitch;

        mpe.pitchBendSemitones = detail::finiteClamp(ev.pitchBendSemitones, -48.0, 48.0, 0.0);
        mpe.slide = detail::finiteClamp(ev.mpeSlide, 0.0, 1.0, 0.5);
        mpe.pressure = detail::finiteClamp(ev.mpePressure, 0.0, 1.0, 0.0);

        state.onNoteOn(ev.midiPitch, ev.velocity, ev.articulation, safeCtrl);

        freshOnset = (state.connectedNoteCount <= 1) ||
                     (!wasActive && prevRest >= PerformerState::kPhraseRestThresholdSec);
        noteVelocity = state.currentVelocity;
        lastIntervalSemitones = freshOnset ? 0.0 : (state.currentPitch - priorPitch);

        const PerformerIdentity& id = state.performerIdentity;

        // 1. Attack transient magnitude & decay time constant
        const double connectedScale = freshOnset
            ? 1.0
            : std::max(0.45, 1.0 - 0.11 * static_cast<double>(std::min(state.connectedNoteCount - 1, 5)));

        double artAttackScale = 1.0;
        double artDecayMs = 32.0;
        switch (ev.articulation) {
            case ArticulationIntent::Legato:
            case ArticulationIntent::HammerOn:
            case ArticulationIntent::PullOff:
                artAttackScale = 0.42;
                artDecayMs = 45.0;
                break;
            case ArticulationIntent::BreathHa:
            case ArticulationIntent::SulTasto:
                artAttackScale = 0.55;
                artDecayMs = 55.0;
                break;
            case ArticulationIntent::Tenuto:
            case ArticulationIntent::TonguedDa:
                artAttackScale = 0.78;
                artDecayMs = 38.0;
                break;
            case ArticulationIntent::Staccato:
            case ArticulationIntent::Spiccato:
                artAttackScale = 1.18;
                artDecayMs = 18.0;
                break;
            case ArticulationIntent::Accent:
            case ArticulationIntent::TonguedTa:
                artAttackScale = 1.24;
                artDecayMs = 24.0;
                break;
            case ArticulationIntent::Marcato:
            case ArticulationIntent::TonguedKa:
            case ArticulationIntent::CongaSlap:
                artAttackScale = 1.35;
                artDecayMs = 16.0;
                break;
            default:
                break;
        }

        const double speedFactor = 0.65 + 0.70 * (0.5 * id.attackSpeed + 0.5 * safeCtrl.touch);
        attackDecayTau = std::clamp((artDecayMs * 1.0e-3) / speedFactor, 0.008, 0.085);
        attackTransient = std::clamp(state.attackIntent * connectedScale * artAttackScale, 0.05, 1.0);

        // 2. Pitch approach / scoop / legato portamento
        const bool isLegatoLike =
            (ev.articulation == ArticulationIntent::Legato ||
             ev.articulation == ArticulationIntent::HammerOn ||
             ev.articulation == ArticulationIntent::PullOff);

        if (!freshOnset && std::abs(lastIntervalSemitones) > 0.01) {
            const double clampedLeap = std::clamp(lastIntervalSemitones, -12.0, 12.0);
            const double glideFrac = isLegatoLike
                ? (0.28 + 0.22 * id.gestureStrength)
                : (0.06 + 0.10 * (1.0 - id.timingPrecision));
            pitchApproachOffset = -clampedLeap * glideFrac;
            pitchApproachTau = isLegatoLike ? 0.048 : 0.022;
        } else {
            const double scoopMag = (1.0 - id.motorPrecision) * 0.14 +
                                    id.gestureStrength * safeCtrl.expression * 0.04;
            pitchApproachOffset = -scoopMag * (0.5 + 0.5 * (1.0 - safeCtrl.precision));
            pitchApproachTau = 0.032;
        }

        // 3. Vibrato re-entry delay: longer on fresh post-rest note, quicker mid-phrase
        const double baseVibDelay = freshOnset ? 0.18 : 0.065;
        vibratoDelaySec = std::clamp(
            baseVibDelay * (1.25 - 0.50 * id.expressionRange) * (1.20 - 0.40 * safeCtrl.expression),
            0.025,
            0.35);
        if (freshOnset) {
            vibratoEnv = 0.0;
        } else {
            vibratoEnv *= isLegatoLike ? 0.65 : 0.30;
        }

        // Immediately compute exact t=0 onset targets (zero premature decay)
        computeTargets(state, safeCtrl, 0.0);
    }

    void onNoteOff(PerformerState& state,
                   const MusicianControls& controls,
                   const InstrumentFeedback& feedback = InstrumentFeedback{}) noexcept {
        MusicianControls safeCtrl = controls;
        safeCtrl.clampAll();

        flushPendingTime(state, safeCtrl, feedback);
        state.onNoteOff();
        computeTargets(state, safeCtrl, 0.0);
    }

    // Advances one audio sample on the strictly sample-counted control clock.
    // Commits elapsed audio time at the END of each control interval (never ahead).
    // Returns true when a control-rate tick completes, false otherwise.
    bool stepSample(PerformerState& state,
                    const MusicianControls& controls,
                    const InstrumentFeedback& feedback) noexcept {
        ++pendingElapsedSamples;
        ++sampleCounter;
        if (sampleCounter >= samplesPerControlStep) {
            sampleCounter = 0;
            flushPendingTime(state, controls, feedback);
            return true;
        }
        return false;
    }

    // Explicit control-rate step (callable directly in unit tests or custom schedulers).
    void stepControlTick(double dt,
                         PerformerState& state,
                         const MusicianControls& controls,
                         const InstrumentFeedback& feedback) noexcept {
        if (!detail::isPositiveFinite(dt)) {
            return;
        }

        const double safeDt = std::min(dt, 1.0e6);
        MusicianControls safeCtrl = controls;
        safeCtrl.clampAll();

        // 1. Evolve physiological & phrase state
        const double safeRms = detail::finiteClamp(feedback.rms, 0.0, 2.0, 0.0);
        state.updatePhraseContext(safeDt, state.noteActive, safeRms);

        // 2. Exact exponential decay of attack transient and pitch approach
        attackTransient = chimerax::dsp::flushDenormal(
            attackTransient * std::exp(-safeDt / std::max(attackDecayTau, 1.0e-4)));
        pitchApproachOffset = chimerax::dsp::flushDenormal(
            pitchApproachOffset * std::exp(-safeDt / std::max(pitchApproachTau, 1.0e-4)));

        // 3. Closed-loop acoustic/mechanical feedback adaptation
        const double safeSpeakErr = detail::finiteClamp(feedback.speakError, -1.0, 1.0, 0.0);
        const double safeCentroid = detail::finiteClamp(feedback.centroidNorm, 0.0, 1.0, 0.5);
        const double safePitchErr = detail::finiteClamp(feedback.pitchErrorCents, -100.0, 100.0, 0.0);

        auto expAlpha = [safeDt](double tau) noexcept -> double {
            return -std::expm1(-safeDt / std::max(tau, 1.0e-4));
        };

        if (state.noteActive) {
            const double targetDriveAdapt = std::clamp(0.24 * safeSpeakErr, -0.20, 0.25);
            const double targetForceAdapt = std::clamp(0.18 * safeSpeakErr, -0.22, 0.22);
            const double targetPosAdapt = std::clamp(
                0.10 * safeSpeakErr - 0.08 * (safeCentroid - 0.55), -0.15, 0.15);
            const double intonGain = 0.35 + 0.50 * state.performerIdentity.motorPrecision;
            const double targetInton = std::clamp(-(safePitchErr * 0.01) * intonGain, -0.35, 0.35);

            const double aFast = expAlpha(0.080);
            const double aMed = expAlpha(0.140);
            adaptDrive = chimerax::dsp::flushDenormal(adaptDrive + (targetDriveAdapt - adaptDrive) * aFast);
            adaptForce = chimerax::dsp::flushDenormal(adaptForce + (targetForceAdapt - adaptForce) * aFast);
            adaptPosition = chimerax::dsp::flushDenormal(adaptPosition + (targetPosAdapt - adaptPosition) * aMed);
            adaptIntonationSt = chimerax::dsp::flushDenormal(
                adaptIntonationSt + (targetInton - adaptIntonationSt) * aMed);
        } else {
            const double decay = std::exp(-safeDt / 0.12);
            adaptDrive = chimerax::dsp::flushDenormal(adaptDrive * decay);
            adaptForce = chimerax::dsp::flushDenormal(adaptForce * decay);
            adaptPosition = chimerax::dsp::flushDenormal(adaptPosition * decay);
            adaptIntonationSt = chimerax::dsp::flushDenormal(adaptIntonationSt * decay);
        }

        // 4. Advance vibrato envelope & phase and refresh targets
        computeTargets(state, safeCtrl, safeDt);
    }

private:
    [[nodiscard]] static constexpr double articulationVibratoAllow(ArticulationIntent art) noexcept {
        switch (art) {
            case ArticulationIntent::Staccato:
            case ArticulationIntent::Spiccato:
                return 0.15;
            case ArticulationIntent::Marcato:
            case ArticulationIntent::TonguedKa:
                return 0.55;
            case ArticulationIntent::PalmMute:
            case ArticulationIntent::CongaMuted:
            case ArticulationIntent::CongaBass:
            case ArticulationIntent::CongaOpen:
            case ArticulationIntent::CongaSlap:
                return 0.0;
            case ArticulationIntent::Harmonic:
                return 0.25;
            default:
                return 1.0;
        }
    }

    void computeTargets(const PerformerState& state,
                        const MusicianControls& controls,
                        double dt) noexcept {
        const PerformerIdentity& id = state.performerIdentity;
        const ArticulationIntent art = state.articulationIntent;

        const double phraseArc = std::sin(chimerax::dsp::kPi * std::clamp(state.phrasePosition, 0.0, 1.0));
        const double breathHeadroom = 0.65 + 0.35 * state.breathReserve;
        const double connectedIntensity =
            1.0 + id.gestureStrength * 0.18 * phraseArc - 0.12 * state.fatigue;

        phraseArcLevel = phraseArc;

        double posBias = 0.0;
        double forceBias = 0.0;
        double dampBase = 0.0;
        double tractBias = 0.0;
        const double vibAllow = articulationVibratoAllow(art);
        double releaseSoft = 0.55;

        switch (art) {
            case ArticulationIntent::Legato:
            case ArticulationIntent::HammerOn:
            case ArticulationIntent::PullOff:
                forceBias = -0.06;
                releaseSoft = 0.85;
                break;
            case ArticulationIntent::Staccato:
            case ArticulationIntent::Spiccato:
                forceBias = 0.10;
                dampBase = 0.25;
                releaseSoft = 0.15;
                break;
            case ArticulationIntent::Accent:
            case ArticulationIntent::TonguedTa:
                forceBias = 0.12;
                releaseSoft = 0.45;
                break;
            case ArticulationIntent::Marcato:
            case ArticulationIntent::TonguedKa:
                forceBias = 0.18;
                posBias = 0.10;
                releaseSoft = 0.25;
                break;
            case ArticulationIntent::Tenuto:
            case ArticulationIntent::TonguedDa:
                forceBias = 0.04;
                releaseSoft = 0.78;
                break;
            case ArticulationIntent::SulPonticello:
                posBias = 0.35;
                forceBias = -0.08;
                tractBias = 0.15;
                break;
            case ArticulationIntent::SulTasto:
                posBias = -0.35;
                forceBias = -0.10;
                tractBias = -0.15;
                break;
            case ArticulationIntent::BreathHa:
                forceBias = -0.14;
                tractBias = 0.20;
                releaseSoft = 0.80;
                break;
            case ArticulationIntent::PalmMute:
            case ArticulationIntent::CongaMuted:
                dampBase = 0.72;
                releaseSoft = 0.12;
                break;
            case ArticulationIntent::CongaBass:
                posBias = -0.30;
                break;
            case ArticulationIntent::CongaOpen:
                posBias = 0.15;
                break;
            case ArticulationIntent::CongaSlap:
                posBias = 0.35;
                forceBias = 0.25;
                dampBase = 0.35;
                break;
            case ArticulationIntent::Harmonic:
                forceBias = -0.25;
                posBias = 0.18;
                dampBase = 0.10;
                break;
            case ArticulationIntent::Default:
            case ArticulationIntent::Count:
            default:
                break;
        }

        const double mpeDriveBoost = 0.25 * mpe.pressure;
        const double exprScale = 0.25 + 0.75 * mpe.expressionCc;

        if (state.noteActive) {
            const double rawEffort =
                (0.45 * state.effort + 0.30 * controls.effort + 0.25 * noteVelocity + mpeDriveBoost) *
                connectedIntensity * exprScale;
            targets.effortTarget = std::clamp(rawEffort, 0.05, 1.0);

            targets.attackEnergy = std::clamp(attackTransient, 0.0, 1.0);

            const double rawDrive =
                (0.50 * targets.effortTarget + 0.30 * noteVelocity + 0.20 * controls.effort) *
                    breathHeadroom +
                0.28 * attackTransient +
                adaptDrive;
            targets.sustainDrive = std::clamp(rawDrive, 0.05, 1.0);

            const double rawForce =
                0.38 * targets.effortTarget +
                0.30 * controls.touch +
                0.20 * state.tension +
                0.15 * mpe.pressure +
                forceBias +
                0.22 * attackTransient +
                adaptForce;
            targets.contactForce = std::clamp(rawForce, 0.02, 1.0);

            const double phrasePosShift = 0.07 * phraseArc * id.gestureStrength;
            const double rawPos =
                0.55 * controls.position +
                0.25 * mpe.slide +
                0.20 * (0.45 + 0.25 * targets.effortTarget) +
                posBias +
                phrasePosShift +
                adaptPosition;
            targets.contactPosition = std::clamp(rawPos, 0.0, 1.0);

            targets.articulationGate = 1.0;

            const double rawDamp = dampBase + (1.0 - controls.resonance) * 0.25;
            targets.dampingTarget = std::clamp(rawDamp, 0.0, 1.0);

            const double rawTract =
                0.45 + 0.25 * controls.expression + 0.20 * (mpe.slide - 0.5) +
                0.15 * targets.effortTarget + tractBias;
            targets.vocalTractOpen = std::clamp(rawTract, 0.0, 1.0);
        } else {
            targets.effortTarget = 0.0;
            targets.attackEnergy = 0.0;
            targets.sustainDrive = 0.0;
            targets.contactForce = 0.0;
            targets.contactPosition = std::clamp(controls.position + posBias, 0.0, 1.0);
            targets.articulationGate = 0.0;
            targets.dampingTarget = std::clamp(
                dampBase + (1.0 - releaseSoft) * 0.55 + (1.0 - controls.resonance) * 0.25,
                0.0,
                1.0);
            targets.vocalTractOpen = 0.45;
        }

        targets.releaseSoftness = std::clamp(
            releaseSoft * (0.65 + 0.70 * controls.resonance) * (1.25 - 0.50 * id.articulationBias),
            0.05,
            1.0);
        targets.isFreshPhraseOnset = freshOnset;
        targets.phraseNoteIndex = state.connectedNoteCount;

        // Vibrato rate & depth evolution
        const double vibRate = std::clamp(
            id.vibratoRate * (0.94 + 0.12 * state.tension + 0.08 * phraseArc),
            3.0,
            8.5);
        targets.vibratoRateHz = vibRate;

        const double targetVibEnv = (state.noteActive && state.timeSinceAttack >= vibratoDelaySec)
            ? 1.0
            : 0.0;
        if (detail::isPositiveFinite(dt)) {
            const double safeDt = std::min(dt, 1.0e6);
            const double vibTau = (targetVibEnv > vibratoEnv) ? 0.16 : 0.08;
            const double aVib = -std::expm1(-safeDt / vibTau);
            vibratoEnv = chimerax::dsp::flushDenormal(vibratoEnv + (targetVibEnv - vibratoEnv) * aVib);

            const double omega = chimerax::dsp::kTwoPi * vibRate;
            const double remDt = std::fmod(safeDt, 1.0 / vibRate);
            const double nextPhase = std::fmod(vibratoPhase + omega * remDt, chimerax::dsp::kTwoPi);
            vibratoPhase = (std::isfinite(nextPhase) && nextPhase >= 0.0) ? nextPhase : 0.0;
        }

        const double vibDepthSt =
            (id.vibratoDepthSemitones() * (0.35 + 1.15 * controls.expression) + 0.35 * mpe.modWheel) *
            vibAllow * vibratoEnv * (0.85 + 0.30 * phraseArc);
        targets.vibratoDepth = std::clamp(vibDepthSt, 0.0, 1.0);

        const double omega = chimerax::dsp::kTwoPi * vibRate;
        targets.vibratoValue = chimerax::dsp::flushDenormal(targets.vibratoDepth * std::sin(vibratoPhase));
        targets.vibratoSlope = chimerax::dsp::flushDenormal(targets.vibratoDepth * omega * std::cos(vibratoPhase));

        targets.pitchOffsetSemitones = chimerax::dsp::flushDenormal(
            mpe.pitchBendSemitones + pitchApproachOffset + adaptIntonationSt);
    }
};

} // namespace chimera::perf
