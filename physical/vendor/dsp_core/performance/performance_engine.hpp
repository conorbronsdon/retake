#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "../dsp_utils.hpp"
#include "expressive_trajectory.hpp"
#include "gesture_planner.hpp"
#include "motor_noise.hpp"
#include "performer_state.hpp"

namespace chimera::perf {

// Audio-rate performance snapshot emitted by PerformanceEngine::processSample().
// All motor trajectories are C1-continuous cubic Hermite interpolated from the
// 2nd-order biomechanical ODEs; all motor noise fields are strictly 0.0 when
// MusicianControls::movement == 0.0.
struct PerformanceFrame {
    // Smoothed biomechanical motor outputs
    double effort = 0.0;               // 0..1 overall muscular effort
    double attack = 0.0;               // 0..1 transient onset energy
    double sustainDrive = 0.0;         // 0..1 bow velocity / breath flow / excitation drive
    double contactForce = 0.0;         // 0..1 bow force / lip tension / finger force
    double contactPosition = 0.5;      // 0..1 bow beta / pluck pos / strike pos
    double articulationGate = 0.0;     // 0..1 tongue valve / contact engagement
    double vibratoSemitones = 0.0;     // instantaneous vibrato pitch modulation (st)
    double pitchOffsetSemitones = 0.0; // total pitch modulation (bend + approach + vibrato + intonation)
    double damping = 0.0;              // 0..1 damping / mute amount
    double vocalTractOpen = 0.5;       // 0..1 oral cavity openness

    // Correlated family motor noise (strictly 0.0 when movement == 0.0)
    BowNoiseOutput bowNoise{};
    WindNoiseOutput windNoise{};
    PluckNoiseOutput pluckNoise{};
    double generalNoise = 0.0;

    // Performer physiological & phrase context
    double breathReserve = 1.0;
    double tension = 0.12;
    double fatigue = 0.0;
    double phrasePosition = 0.0;
    int connectedNoteCount = 0;
    ArticulationIntent articulation = ArticulationIntent::Default;
    bool noteActive = false;
};

// Top-level zero-allocation Performance Engine for Chimera v2.
// Owns PerformerState, PerformerIdentity, GesturePlanner, biomechanical MotorStates
// (ControlRateMotor), correlated MotorNoise generators, and closed-loop mechanical
// feedback ingestion.
//
// Invariants:
//  - Zero heap allocations, zero locks, zero syscalls, zero exceptions in audio paths
//  - Deterministic bit-exact seeded replay
//  - Strictly zero motor noise when controls.movement == 0.0
//  - Strictly block-size invariant (bit-exact across any block size 1, 7, 13, 64, 127, ...)
//  - Sample-accurate mid-tick noteOn/noteOff retargeting (zero dropped short notes)
//  - Committed PerformerState never leads the audio timeline
//  - Full NaN/Inf resilience at every public entrypoint
class PerformanceEngine {
public:
    PerformanceEngine() noexcept {
        configureDefaultMotors(48000.0, 1000.0);
        reset(0x517CC1B727220A95ULL);
    }

    void prepare(double sr, double ctrlRateHz = 1000.0) noexcept {
        sampleRate_ = detail::finiteClamp(sr, 8000.0, 1536000.0, 48000.0);
        sampleDt_ = 1.0 / sampleRate_;
        controlRateHz_ = detail::finiteClamp(ctrlRateHz, 100.0, sampleRate_, 1000.0);
        planner_.prepare(sampleRate_, controlRateHz_);
        samplesPerControlStep_ = planner_.samplesPerControlStep;
        controlDt_ = planner_.controlDt;
        invSamplesPerStep_ = 1.0 / static_cast<double>(samplesPerControlStep_);

        configureDefaultMotors(sampleRate_, controlRateHz_);
        sampleCounter_ = 0;
        planner_.refreshTargets(state_, controls_);
        applyTargetsToMotors();
        syncVibratoSegment();
        lastFrame_.contactPosition = controls_.position;
    }

    void reset(uint64_t seed = 0x517CC1B727220A95ULL) noexcept {
        const uint64_t safeSeed = (seed == 0ULL) ? 0x517CC1B727220A95ULL : seed;
        seed_ = safeSeed;

        state_.reset(safeSeed);
        state_.setIdentity(identity_);
        planner_.reset();
        feedback_ = InstrumentFeedback{};

        // Seed independent deterministic streams via SplitMix64 mixing
        generalNoise_.reset(mixSeed(safeSeed, 0x9E3779B97F4A7C15ULL));
        bowNoise_.reset(mixSeed(safeSeed, 0xBF58476D1CE4E5B9ULL));
        windNoise_.reset(mixSeed(safeSeed, 0x94D049BB133111EBULL));
        pluckNoise_.reset(mixSeed(safeSeed, 0xD6E8FEB86659FD93ULL));

        motorEffort_.snap(0.0);
        motorAttack_.snap(0.0);
        motorSustainDrive_.snap(0.0);
        motorContactForce_.snap(0.0);
        motorContactPosition_.snap(controls_.position);
        motorArticulationGate_.snap(0.0);
        motorPitchOffset_.snap(0.0);
        motorDamping_.snap(0.0);
        motorVocalTract_.snap(0.5);

        prevVibVal_ = 0.0;
        prevVibSlope_ = 0.0;
        currVibVal_ = 0.0;
        currVibSlope_ = 0.0;
        vibSegStart_ = 0;
        vibSegLen_ = samplesPerControlStep_;
        vibSegDt_ = controlDt_;
        invVibSegLen_ = invSamplesPerStep_;
        vibSegmentDirty_ = true;

        prevBowNoise_ = BowNoiseOutput{};
        currBowNoise_ = BowNoiseOutput{};
        prevWindNoise_ = WindNoiseOutput{};
        currWindNoise_ = WindNoiseOutput{};
        prevPluckNoise_ = PluckNoiseOutput{};
        currPluckNoise_ = PluckNoiseOutput{};
        prevGenNoise_ = 0.0;
        currGenNoise_ = 0.0;

        sampleCounter_ = 0;
        planner_.refreshTargets(state_, controls_);
        applyTargetsToMotors();

        lastFrame_ = PerformanceFrame{};
        lastFrame_.contactPosition = controls_.position;
        lastFrame_.vocalTractOpen = 0.5;
    }

    void setIdentity(const PerformerIdentity& id) noexcept {
        identity_ = id.sanitized();
        state_.setIdentity(identity_);
        updateMotorResponseTimes();
        planner_.refreshTargets(state_, controls_);
    }

    void setProfile(PerformerProfile profile) noexcept {
        setIdentity(PerformerIdentity::fromProfile(profile));
    }

    void setProfileIndex(int profileIndex) noexcept {
        setIdentity(PerformerIdentity::fromIndex(profileIndex));
    }

    void setControls(const MusicianControls& controls) noexcept {
        controls_ = controls;
        controls_.clampAll();
        planner_.refreshTargets(state_, controls_);
        applyTargetsToMotors();
    }

    void setMpeInput(const MpeInput& mpe) noexcept {
        planner_.setMpeInput(mpe);
        planner_.refreshTargets(state_, controls_);
        applyTargetsToMotors();
    }

    void noteOn(double midiPitch,
                double velocity,
                ArticulationIntent articulation = ArticulationIntent::Default) noexcept {
        NoteEvent ev;
        ev.midiPitch = detail::finiteClamp(midiPitch, -128.0, 256.0, 60.0);
        ev.velocity = detail::finiteClamp(velocity, 0.0, 1.0, 0.0);
        ev.articulation = articulation;
        ev.pitchBendSemitones = planner_.mpe.pitchBendSemitones;
        ev.mpeSlide = planner_.mpe.slide;
        ev.mpePressure = planner_.mpe.pressure;
        noteOn(ev);
    }

    void noteOn(const NoteEvent& ev) noexcept {
        commitVibratoAtCurrentSample();
        planner_.onNoteOn(ev, state_, controls_, feedback_);
        retargetMotorsNow();
        vibSegmentDirty_ = true;
    }

    void noteOff() noexcept {
        commitVibratoAtCurrentSample();
        planner_.onNoteOff(state_, controls_, feedback_);
        retargetMotorsNow();
        vibSegmentDirty_ = true;
    }

    // Ingest mechanical/acoustic feedback from the physical instrument.
    // Positive speakError means note is slow to speak -> musician adapts pressure/drive.
    void feedInstrumentState(double rms,
                             double speakError,
                             double centroidNorm = 0.5,
                             double pitchErrorCents = 0.0) noexcept {
        feedback_.rms = detail::finiteClamp(rms, 0.0, 2.0, 0.0);
        feedback_.speakError = detail::finiteClamp(speakError, -1.0, 1.0, 0.0);
        feedback_.centroidNorm = detail::finiteClamp(centroidNorm, 0.0, 1.0, 0.5);
        feedback_.pitchErrorCents = detail::finiteClamp(pitchErrorCents, -100.0, 100.0, 0.0);
    }

    // Advances one audio sample (strictly block-size invariant, zero-alloc).
    [[nodiscard]] PerformanceFrame processSample() noexcept {
        // 1. At master control tick boundary (start of interval), update targets & noise endpoints
        if (sampleCounter_ == 0) {
            applyTargetsToMotors();

            prevBowNoise_ = currBowNoise_;
            prevWindNoise_ = currWindNoise_;
            prevPluckNoise_ = currPluckNoise_;
            prevGenNoise_ = currGenNoise_;

            const double noiseAmount = computeEffectiveNoiseAmount();
            if (!detail::isPositiveFinite(noiseAmount)) {
                currBowNoise_ = BowNoiseOutput{};
                currWindNoise_ = WindNoiseOutput{};
                currPluckNoise_ = PluckNoiseOutput{};
                currGenNoise_ = 0.0;
                prevBowNoise_ = BowNoiseOutput{};
                prevWindNoise_ = WindNoiseOutput{};
                prevPluckNoise_ = PluckNoiseOutput{};
                prevGenNoise_ = 0.0;
            } else {
                currBowNoise_ = bowNoise_.step(controlDt_, noiseAmount);
                currWindNoise_ = windNoise_.step(controlDt_, noiseAmount);
                currPluckNoise_ = pluckNoise_.step(controlDt_, noiseAmount);
                currGenNoise_ = generalNoise_.step(controlDt_, noiseAmount);
            }
        }

        // 2. Begin vibrato Hermite segment at tick start or after mid-tick event
        if (vibSegmentDirty_ || sampleCounter_ == 0) {
            const int remaining = std::max(1, samplesPerControlStep_ - sampleCounter_);
            vibSegStart_ = sampleCounter_;
            vibSegLen_ = remaining;
            vibSegDt_ = static_cast<double>(remaining) * sampleDt_;
            invVibSegLen_ = 1.0 / static_cast<double>(remaining);

            if (sampleCounter_ == 0) {
                prevVibVal_ = planner_.targets.vibratoValue;
                prevVibSlope_ = planner_.targets.vibratoSlope;
            }
            // Predict end-of-segment vibrato cleanly without mutating committed state
            planner_.predictVibratoAt(vibSegDt_, state_, controls_, currVibVal_, currVibSlope_);
            vibSegmentDirty_ = false;
        }

        // 3. Advance C1-continuous biomechanical motors (each handles mid-tick segments internally)
        const double effortVal = std::clamp(motorEffort_.nextSample(), 0.0, 1.0);
        const double attackVal = std::clamp(motorAttack_.nextSample(), 0.0, 1.0);
        const double driveVal = std::clamp(motorSustainDrive_.nextSample(), 0.0, 1.0);
        const double forceVal = std::clamp(motorContactForce_.nextSample(), 0.0, 1.0);
        const double posVal = std::clamp(motorContactPosition_.nextSample(), 0.0, 1.0);
        const double gateVal = std::clamp(motorArticulationGate_.nextSample(), 0.0, 1.0);
        const double pitchBase = motorPitchOffset_.nextSample();
        const double dampVal = std::clamp(motorDamping_.nextSample(), 0.0, 1.0);
        const double tractVal = std::clamp(motorVocalTract_.nextSample(), 0.0, 1.0);

        // 4. Advance sample counter and interpolate vibrato + correlated motor noise
        ++sampleCounter_;
        const double uMaster = static_cast<double>(sampleCounter_) * invSamplesPerStep_;
        const double uVib = static_cast<double>(sampleCounter_ - vibSegStart_) * invVibSegLen_;

        const double vibVal = chimerax::dsp::flushDenormal(
            ControlRateMotor::evalHermite(
                prevVibVal_, prevVibSlope_, currVibVal_, currVibSlope_, vibSegDt_, uVib));

        BowNoiseOutput bowOut{};
        WindNoiseOutput windOut{};
        PluckNoiseOutput pluckOut{};
        double genOut = 0.0;

        if (controls_.movement > 0.0) {
            bowOut.velocity = chimerax::dsp::flushDenormal(
                prevBowNoise_.velocity + uMaster * (currBowNoise_.velocity - prevBowNoise_.velocity));
            bowOut.pressure = chimerax::dsp::flushDenormal(
                prevBowNoise_.pressure + uMaster * (currBowNoise_.pressure - prevBowNoise_.pressure));
            bowOut.beta = chimerax::dsp::flushDenormal(
                prevBowNoise_.beta + uMaster * (currBowNoise_.beta - prevBowNoise_.beta));

            windOut.breathPressure = chimerax::dsp::flushDenormal(
                prevWindNoise_.breathPressure + uMaster * (currWindNoise_.breathPressure - prevWindNoise_.breathPressure));
            windOut.embouchure = chimerax::dsp::flushDenormal(
                prevWindNoise_.embouchure + uMaster * (currWindNoise_.embouchure - prevWindNoise_.embouchure));
            windOut.tongueAperture = chimerax::dsp::flushDenormal(
                prevWindNoise_.tongueAperture + uMaster * (currWindNoise_.tongueAperture - prevWindNoise_.tongueAperture));

            pluckOut.strikePosition = chimerax::dsp::flushDenormal(
                prevPluckNoise_.strikePosition + uMaster * (currPluckNoise_.strikePosition - prevPluckNoise_.strikePosition));
            pluckOut.pluckForce = chimerax::dsp::flushDenormal(
                prevPluckNoise_.pluckForce + uMaster * (currPluckNoise_.pluckForce - prevPluckNoise_.pluckForce));
            pluckOut.plectrumAngle = chimerax::dsp::flushDenormal(
                prevPluckNoise_.plectrumAngle + uMaster * (currPluckNoise_.plectrumAngle - prevPluckNoise_.plectrumAngle));

            genOut = chimerax::dsp::flushDenormal(
                prevGenNoise_ + uMaster * (currGenNoise_ - prevGenNoise_));
        }

        if (sampleCounter_ >= samplesPerControlStep_) {
            sampleCounter_ = 0;
            vibSegmentDirty_ = true;
        }

        // 5. Commit elapsed audio sample on planner (flushes physiology strictly at tick end)
        (void)planner_.stepSample(state_, controls_, feedback_);

        // Subtle micro-intonation wander only when movement > 0
        const double microPitchSt =
            (controls_.movement > 0.0) ? (0.045 * genOut * (1.15 - 0.85 * identity_.motorPrecision)) : 0.0;

        PerformanceFrame frame;
        frame.effort = effortVal;
        frame.attack = attackVal;
        frame.sustainDrive = driveVal;
        frame.contactForce = forceVal;
        frame.contactPosition = posVal;
        frame.articulationGate = gateVal;
        frame.vibratoSemitones = vibVal;
        frame.pitchOffsetSemitones = chimerax::dsp::flushDenormal(pitchBase + vibVal + microPitchSt);
        frame.damping = dampVal;
        frame.vocalTractOpen = tractVal;

        frame.bowNoise = bowOut;
        frame.windNoise = windOut;
        frame.pluckNoise = pluckOut;
        frame.generalNoise = genOut;

        frame.breathReserve = state_.breathReserve;
        frame.tension = state_.tension;
        frame.fatigue = state_.fatigue;
        frame.phrasePosition = state_.phrasePosition;
        frame.connectedNoteCount = state_.connectedNoteCount;
        frame.articulation = state_.articulationIntent;
        frame.noteActive = state_.noteActive;

        lastFrame_ = frame;
        return frame;
    }

    // Block helper strictly delegating to processSample() for guaranteed block-size invariance.
    void processBlock(PerformanceFrame* outFrames, int numSamples) noexcept {
        if (outFrames == nullptr || numSamples <= 0) {
            return;
        }
        for (int i = 0; i < numSamples; ++i) {
            outFrames[i] = processSample();
        }
    }

    // Read-only accessors
    [[nodiscard]] const PerformerState& state() const noexcept { return state_; }
    [[nodiscard]] const PerformerIdentity& identity() const noexcept { return identity_; }
    [[nodiscard]] const MusicianControls& controls() const noexcept { return controls_; }
    [[nodiscard]] const GestureTargets& targets() const noexcept { return planner_.targets; }
    [[nodiscard]] const PerformanceFrame& lastFrame() const noexcept { return lastFrame_; }
    [[nodiscard]] const InstrumentFeedback& feedback() const noexcept { return feedback_; }
    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] double controlRateHz() const noexcept { return controlRateHz_; }

private:
    [[nodiscard]] static uint64_t mixSeed(uint64_t base, uint64_t salt) noexcept {
        uint64_t z = base + salt;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z = z ^ (z >> 31);
        return (z == 0ULL) ? 0x9E3779B97F4A7C15ULL : z;
    }

    [[nodiscard]] double computeEffectiveNoiseAmount() const noexcept {
        if (!detail::isPositiveFinite(controls_.movement)) {
            return 0.0;
        }
        const double precisionScale = std::clamp(1.30 - 0.80 * controls_.precision, 0.20, 1.50);
        const double fatigueBoost = 1.0 + 0.35 * state_.fatigue;
        return controls_.movement * identity_.motorNoiseScale() * precisionScale * fatigueBoost;
    }

    void configureDefaultMotors(double sr, double ctrlRate) noexcept {
        motorEffort_.configure(MotorState::lungPressure(110.0, 0.0), sr, ctrlRate);
        motorAttack_.configure(MotorState::tongueRelease(8.0, 0.0), sr, ctrlRate);
        motorSustainDrive_.configure(MotorState::bowVelocity(55.0, 0.0), sr, ctrlRate);
        motorContactForce_.configure(MotorState::bowPressure(35.0, 0.0), sr, ctrlRate);
        motorContactPosition_.configure(MotorState::fingerPlacement(25.0, controls_.position), sr, ctrlRate);
        motorArticulationGate_.configure(MotorState::tongueRelease(6.0, 0.0), sr, ctrlRate);
        motorPitchOffset_.configure(MotorState::lipTension(25.0, 0.0), sr, ctrlRate);
        motorDamping_.configure(MotorState::fingerRelease(12.0, 0.0), sr, ctrlRate);
        motorVocalTract_.configure(MotorState::vocalTract(65.0, 0.5), sr, ctrlRate);
        updateMotorResponseTimes();
    }

    void updateMotorResponseTimes() noexcept {
        const double speedScale = 1.35 - 0.70 * identity_.attackSpeed;
        motorAttack_.motor.setResponseTimeMs(std::clamp(7.0 * speedScale, 2.5, 15.0), 0.82);
        motorArticulationGate_.motor.setResponseTimeMs(std::clamp(6.0 * speedScale, 2.0, 15.0), 0.80);
        motorContactForce_.motor.setResponseTimeMs(std::clamp(35.0 * speedScale, 20.0, 75.0), 0.90);
        motorSustainDrive_.motor.setResponseTimeMs(std::clamp(55.0 * speedScale, 30.0, 115.0), 0.92);
        motorEffort_.motor.setResponseTimeMs(std::clamp(110.0 * speedScale, 55.0, 220.0), 0.95);
    }

    void applyTargetsToMotors() noexcept {
        const GestureTargets& t = planner_.targets;
        motorEffort_.setTarget(t.effortTarget);
        motorAttack_.setTarget(t.attackEnergy);
        motorSustainDrive_.setTarget(t.sustainDrive);
        motorContactForce_.setTarget(t.contactForce);
        motorContactPosition_.setTarget(t.contactPosition);
        motorArticulationGate_.setTarget(t.articulationGate);
        motorPitchOffset_.setTarget(t.pitchOffsetSemitones);
        motorDamping_.setTarget(t.dampingTarget);
        motorVocalTract_.setTarget(t.vocalTractOpen);
    }

    void retargetMotorsNow() noexcept {
        const GestureTargets& t = planner_.targets;
        motorEffort_.retargetNow(t.effortTarget);
        motorAttack_.retargetNow(t.attackEnergy);
        motorSustainDrive_.retargetNow(t.sustainDrive);
        motorContactForce_.retargetNow(t.contactForce);
        motorContactPosition_.retargetNow(t.contactPosition);
        motorArticulationGate_.retargetNow(t.articulationGate);
        motorPitchOffset_.retargetNow(t.pitchOffsetSemitones);
        motorDamping_.retargetNow(t.dampingTarget);
        motorVocalTract_.retargetNow(t.vocalTractOpen);
    }

    void commitVibratoAtCurrentSample() noexcept {
        if (!vibSegmentDirty_ && sampleCounter_ > vibSegStart_ && vibSegLen_ > 0) {
            const double uCur = std::clamp(
                static_cast<double>(sampleCounter_ - vibSegStart_) * invVibSegLen_, 0.0, 1.0);
            const double curVal = ControlRateMotor::evalHermite(
                prevVibVal_, prevVibSlope_, currVibVal_, currVibSlope_, vibSegDt_, uCur);
            const double curSlope = ControlRateMotor::evalHermiteDeriv(
                prevVibVal_, prevVibSlope_, currVibVal_, currVibSlope_, vibSegDt_, uCur);
            prevVibVal_ = chimerax::dsp::flushDenormal(detail::finiteOr(curVal, 0.0));
            prevVibSlope_ = chimerax::dsp::flushDenormal(detail::finiteOr(curSlope, 0.0));
        } else {
            prevVibVal_ = planner_.targets.vibratoValue;
            prevVibSlope_ = planner_.targets.vibratoSlope;
        }
    }

    void syncVibratoSegment() noexcept {
        prevVibVal_ = planner_.targets.vibratoValue;
        prevVibSlope_ = planner_.targets.vibratoSlope;
        currVibVal_ = planner_.targets.vibratoValue;
        currVibSlope_ = planner_.targets.vibratoSlope;
        vibSegStart_ = 0;
        vibSegLen_ = samplesPerControlStep_;
        vibSegDt_ = controlDt_;
        invVibSegLen_ = invSamplesPerStep_;
        vibSegmentDirty_ = true;
    }

    double sampleRate_ = 48000.0;
    double sampleDt_ = 1.0 / 48000.0;
    double controlRateHz_ = 1000.0;
    int samplesPerControlStep_ = 48;
    double controlDt_ = 1.0 / 1000.0;
    double invSamplesPerStep_ = 1.0 / 48.0;
    int sampleCounter_ = 0;
    uint64_t seed_ = 0x517CC1B727220A95ULL;

    PerformerIdentity identity_ = PerformerIdentity::ClassicalSoloist();
    MusicianControls controls_ = MusicianControls::neutral();
    PerformerState state_{};
    GesturePlanner planner_{};
    InstrumentFeedback feedback_{};

    // Correlated & hierarchical motor noise generators
    HierarchicalMotorNoise generalNoise_{};
    BowMotorNoise bowNoise_{};
    WindMotorNoise windNoise_{};
    PluckMotorNoise pluckNoise_{};

    // Control-rate biomechanical motors with C1 cubic Hermite audio-rate output
    ControlRateMotor motorEffort_{};
    ControlRateMotor motorAttack_{};
    ControlRateMotor motorSustainDrive_{};
    ControlRateMotor motorContactForce_{};
    ControlRateMotor motorContactPosition_{};
    ControlRateMotor motorArticulationGate_{};
    ControlRateMotor motorPitchOffset_{};
    ControlRateMotor motorDamping_{};
    ControlRateMotor motorVocalTract_{};

    // Vibrato sub-segment Hermite endpoints
    int vibSegStart_ = 0;
    int vibSegLen_ = 48;
    double vibSegDt_ = 1.0 / 1000.0;
    double invVibSegLen_ = 1.0 / 48.0;
    bool vibSegmentDirty_ = true;
    double prevVibVal_ = 0.0;
    double prevVibSlope_ = 0.0;
    double currVibVal_ = 0.0;
    double currVibSlope_ = 0.0;

    // Master-tick motor noise endpoints
    BowNoiseOutput prevBowNoise_{};
    BowNoiseOutput currBowNoise_{};
    WindNoiseOutput prevWindNoise_{};
    WindNoiseOutput currWindNoise_{};
    PluckNoiseOutput prevPluckNoise_{};
    PluckNoiseOutput currPluckNoise_{};
    double prevGenNoise_ = 0.0;
    double currGenNoise_ = 0.0;

    PerformanceFrame lastFrame_{};
};

} // namespace chimera::perf
