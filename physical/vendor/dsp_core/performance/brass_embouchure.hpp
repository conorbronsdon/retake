#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "../dsp_utils.hpp"
#include "expressive_trajectory.hpp"
#include "motor_noise.hpp"
#include "performer_state.hpp"
#include "trumpet_fingering.hpp"
#include "low_brass_fingering.hpp"

#include "../brass_drive.hpp"

namespace chimera::perf {

// Use the raw preset flare (horn 0.22, trombone 0.36, trumpet 0.48+)
// for both articulation selection and the embouchure driving the bore.
[[nodiscard]] inline constexpr BrassInstrumentType inferBrassTypeFromFlare(double bellFlare) noexcept {
    if (bellFlare < 0.14) return BrassInstrumentType::Tuba;
    if (bellFlare < 0.29) return BrassInstrumentType::FrenchHorn;
    if (bellFlare < 0.42) return BrassInstrumentType::Trombone;
    return BrassInstrumentType::Trumpet;
}

// ============================================================================
// Explicit Brass Physical Transition & Articulation Mechanics
// ============================================================================
enum class BrassTransitionType : uint8_t {
    TonguedAttack = 0,  // Fresh onset or detached re-attack (Ta / Da / Accent / Staccato)
    ValveChange = 1,    // Trumpet/Horn discrete tube-length step (XDL) + coordinated lip adjustment
    LipSlur = 2,        // Fixed bore tube length while actualLipFrequency sweeps across harmonic modes
    SlideLegato = 3     // Trombone continuous bore glide across slide positions + embouchure tracking
};

enum class BrassTongueStyle : uint8_t {
    Ta = 0,       // Crisp dental stop-plosive: pressure builds behind sealed tongue, fast 2.5-4.5 ms snap
    Da = 1,       // Soft connected legato tongue: partial closure, gentler 6-10 ms release
    Accent = 2,   // Emphatic sforzando/marcato: strong pressure buildup + ultra-fast snap + cuivre bloom
    Staccato = 3, // Crisp attack + rapid tongue-stop termination on release
    Slurred = 4   // Zero tongue interruption (continuous airflow through LipSlur / ValveSlur / Slide)
};

// Both times are measured at the incoming note-on, in seconds.
struct BrassTiming {
    double onsetInterval = 0.4;
    double keyGap = 0.0;
};

// ============================================================================
// Independent Physical Embouchure State (Separate from Bore Tube Geometry!)
// ============================================================================
struct EmbouchureState {
    // Core biomechanical lip-valve parameters
    double lipMass = 1.0;               // Normalized effective vibrating lip mass (smaller in upper register)
    double lipStiffness = 1.0;          // Normalized lip muscle stiffness (k = m * w_lip^2 proxy)
    double lipDamping = 0.28;           // Normalized lip damping (1/Q proxy)
    double equilibriumOpening = 0.28;   // Resting lip aperture bias y_0 (0.12..0.44)
    double lipTension = 1.0;            // Effective lip-to-bore tuning ratio (0.70..4.0)
    double mouthpiecePressure = 0.0;    // Instantaneous oral pressure behind lips (lung + tongue + buildup)
    double targetLipFrequency = 261.63; // Commanded target lip frequency (Hz)
    double actualLipFrequency = 261.63; // Actual physical lip frequency (Hz, 15-60 ms 2nd-order inertia)

    // Coupled bore & articulation telemetry
    double boreTargetHz = 261.63;       // Active bore operating frequency (Hz)
    double boreFundamentalHz = 116.54;  // Fixed valve-tube fundamental (Hz) for harmonic slot modeling
    int targetHarmonicSlot = 2;         // Nearest bore harmonic partial n = round(f / f_fund)
    double slotCompetition = 0.0;       // 0..1 bore mode-slot resistance (French Horn high reg & LipSlur!)
    double tongueOpen = 1.0;            // 0 = sealed against teeth, 1 = fully open (2-15 ms motor)
    double tongueReleaseVel = 0.0;      // Instantaneous positive release velocity -> dental "t!" burst
    double storedPressureBoost = 0.0;   // Pressure accumulated behind closed tongue before release
    double breathSupport = 0.0;         // 50-250 ms lung/diaphragm motor state
    double burgersBreathMod = 0.0;      // Breath-coupled modulation of Burgers steepening (-0.30..+0.30)
    double brillianceBias = 0.0;        // Correlated embouchure focus brightness bias (-0.25..+0.25)
    double lipQScale = 1.0;             // Dynamic lip resonance Q multiplier (0.70..1.45)
    double attackCrispness = 1.0;       // Per-attack tongue crispness scale
    BrassTransitionType lastTransition = BrassTransitionType::TonguedAttack;
    BrassTongueStyle lastTongueStyle = BrassTongueStyle::Ta;
    bool useXdlValveSwitch = false;     // True on discrete ValveChange, false on LipSlur / SlideLegato
    bool holdBoreLength = false;        // True during pure LipSlur when bore retains fixed tube length
    bool staccatoStopActive = false;    // True during rapid staccato tongue-stop release
};

// ============================================================================
// BrassEmbouchure: 3-Timescale Biomechanical Brass Performer & Lip-Bore Driver
//   - Breath / Lung Pressure Motor : 50-250 ms (2nd-order ControlRateMotor)
//   - Lip Tension / Pitch Motor    : 15-60 ms  (2nd-order ControlRateMotor, independent!)
//   - Tongue Release Valve Motor   : 2-15 ms   (2nd-order ControlRateMotor + pressure buildup!)
//   - Bore Tube-Length Motor       : discrete XDL (ValveChange), fixed tube (LipSlur),
//                                    or smooth continuous glide (Trombone SlideLegato)
//   - Correlated Brass Motor Noise : WindMotorNoise + deterministic per-attack embouchure spread
//                                    (strictly 0.0 when humanize/movement == 0!)
// ============================================================================
struct BrassEmbouchure {
    double sampleRate = 48000.0;
    double controlDt = 1.0 / 1000.0;
    int samplesPerControlStep = 48;
    int controlCounter = 0;

    BrassInstrumentType instrumentType = BrassInstrumentType::Trumpet;
    EmbouchureState state{};

    // Separate biomechanical 2nd-order motors (C1 cubic Hermite interpolated to audio rate)
    ControlRateMotor breathMotor;      // 50-250 ms lung/diaphragm pressure
    ControlRateMotor lipSemiMotor;     // 15-60 ms lip tension/frequency (log2 semitones)
    ControlRateMotor lipApertureMotor; // 20-55 ms equilibrium lip opening
    ControlRateMotor tongueMotor;      // 2-15 ms oral tongue valve (0=sealed, 1=open)
    ControlRateMotor boreSemiMotor;    // Bore tube-length pitch (semitones)

    // Correlated wind/brass motor noise & per-attack stochastic embouchure state
    WindMotorNoise motorNoise;
    GaussianRng attackRng;
    WindNoiseOutput curNoise{};
    WindNoiseOutput prevNoise{};
    uint64_t baseSeed = 0xB8A55E3B00C40011ULL;

    // Tongue seal & pressure accumulation state (exact continuous-time)
    double tongueSealTimerSec = 0.0;
    double tonguedOnset = 0.0;
    double onsetTarget = 0.0;
    double onsetDecayPerSec = 0.0;
    double pressureBuildTarget = 0.0;
    double storedPressure = 0.0;
    double releaseBurstEnv = 0.0;
    double burstDecayCoeff = 0.996;
    double supportPulse = 0.0;  // Temporary pressure reserve of a tongued note
    double supportDecay = 1.0;
    double slotLoad = 0.0;      // Smoothed loss of lip drive between bore modes
    double slotAlpha = 0.0;

    // Per-attack correlated embouchure micro-variations (strictly 0.0 when humanize == 0!)
    double atkEmbFocus = 0.0;
    double atkBreathVar = 0.0;
    double atkTongueCrisp = 0.0;
    double atkLipTensVar = 0.0;

    // Phrase & note tracking
    double currentMidi = 60.0;
    double previousMidi = 60.0;
    double currentVel = 0.8;
    double expression = 1.0;
    double airLevel = 1.0;
    double bellLevel = 0.0;
    double bellTarget = 0.0;
    double pace = 0.;  // Recent articulation rate, from isolated notes to a fast run
    double wind = 1.0;
    double vibrato = 1.0;
    // Relative shift of the sounding resonance while the lips settle.
    double lipBend = 0.0;
    double settling = 0.0;
    double valveMotion = 0.0;
    double currentHumanize = 0.0;
    double lipSlurTubeFundHz = 116.54;
    double lipSlurWaveguideHz = 116.54; // Safe waveguide bore freq (fixed fundamental for n<=4, mode-quantized for high partials)
    double lipSlurHoldTimerSec = 0.0;
    double lipSlurMaxHoldSec = 0.0;
    bool lipSlurHighOrder = false;
    bool noteActive = false;
    bool hasPlayedNote = false;
    bool xdlPulsePending = false;
    bool pendingFixedBore = false;
    PerformerIdentity identity = PerformerIdentity::ClassicalSoloist();
    MusicianControls controls = MusicianControls::neutral();

    static inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    void prepare(double sr, BrassInstrumentType type = BrassInstrumentType::Trumpet,
                 double controlRateHz = 1000.0) noexcept {
        sampleRate = finiteClamp(sr, 8000.0, 768000.0, 48000.0);
        instrumentType = type;
        const double safeCtrl = finiteClamp(controlRateHz, 200.0, sampleRate, 1000.0);
        samplesPerControlStep = std::max(1, static_cast<int>(std::llround(sampleRate / safeCtrl)));
        controlDt = static_cast<double>(samplesPerControlStep) / sampleRate;
        burstDecayCoeff = std::exp(-1.0 / (0.0055 * sampleRate));
        slotAlpha = -std::expm1(-1.0 / (0.006 * sampleRate));
        supportDecay = std::exp(-1.0 / (0.19 * sampleRate));
        configureMotorsForInstrument();
        reset(baseSeed);
    }

    void setOperatingRate(double sr, double controlRateHz = 1000.0) noexcept {
        sampleRate = finiteClamp(sr, 8000.0, 768000.0, 48000.0);
        const double safeCtrl = finiteClamp(controlRateHz, 200.0, sampleRate, 1000.0);
        samplesPerControlStep = std::max(1, static_cast<int>(std::llround(sampleRate / safeCtrl)));
        controlDt = static_cast<double>(samplesPerControlStep) / sampleRate;
        controlCounter = 0;
        burstDecayCoeff = std::exp(-1.0 / (0.0055 * sampleRate));
        slotAlpha = -std::expm1(-1.0 / (0.006 * sampleRate));
        supportDecay = std::exp(-1.0 / (0.19 * sampleRate));
        breathMotor.prepare(sampleRate, safeCtrl);
        lipSemiMotor.prepare(sampleRate, safeCtrl);
        lipApertureMotor.prepare(sampleRate, safeCtrl);
        tongueMotor.prepare(sampleRate, safeCtrl);
        boreSemiMotor.prepare(sampleRate, safeCtrl);
    }

    void setInstrumentType(BrassInstrumentType type) noexcept {
        if (instrumentType != type) {
            instrumentType = type;
            configureMotorsForInstrument();
        }
    }

    void setIdentity(const PerformerIdentity& id) noexcept {
        identity.timingPrecision  = finiteClamp(id.timingPrecision,  0.0, 1.0, 0.85);
        identity.motorPrecision   = finiteClamp(id.motorPrecision,   0.0, 1.0, 0.85);
        identity.attackSpeed      = finiteClamp(id.attackSpeed,      0.0, 1.0, 0.65);
        identity.vibratoRate      = finiteClamp(id.vibratoRate,      0.5, 12.0, 5.6);
        identity.vibratoDepth     = finiteClamp(id.vibratoDepth,     0.0, 1.0, 0.45);
        identity.gestureStrength  = finiteClamp(id.gestureStrength,  0.0, 1.0, 0.70);
        identity.articulationBias = finiteClamp(id.articulationBias, 0.0, 1.0, 0.50);
        identity.expressionRange  = finiteClamp(id.expressionRange,  0.0, 1.0, 0.75);
    }

    void setControls(const MusicianControls& ctrl) noexcept {
        controls.effort      = finiteClamp(ctrl.effort,      0.0, 1.0, 0.5);
        controls.touch       = finiteClamp(ctrl.touch,       0.0, 1.0, 0.5);
        controls.position    = finiteClamp(ctrl.position,    0.0, 1.0, 0.5);
        controls.movement    = finiteClamp(ctrl.movement,    0.0, 1.0, 0.5);
        controls.expression  = finiteClamp(ctrl.expression,  0.0, 1.0, 0.5);
        controls.precision   = finiteClamp(ctrl.precision,   0.0, 1.0, 0.5);
        controls.resonance   = finiteClamp(ctrl.resonance,   0.0, 1.0, 0.5);
        controls.perspective = finiteClamp(ctrl.perspective, 0.0, 1.0, 0.5);
    }

    void reset(uint64_t seed = 0xB8A55E3B00C40011ULL) noexcept {
        baseSeed = (seed == 0ULL) ? 0xB8A55E3B00C40011ULL : seed;
        motorNoise.reset(baseSeed);
        attackRng.seed(baseSeed ^ 0x9E3779B97F4A7C15ULL);
        curNoise = WindNoiseOutput{};
        prevNoise = WindNoiseOutput{};
        controlCounter = 0;
        expression = 1.0;
        airLevel = 1.0;
        bellLevel = bellTarget = 0.0;
        pace = 0.;
        wind = vibrato = 1.0;
        lipBend = settling = valveMotion = 0.0;

        tongueSealTimerSec = 0.0;
        tonguedOnset = onsetTarget = onsetDecayPerSec = 0.0;
        pressureBuildTarget = 0.0;
        storedPressure = 0.0;
        releaseBurstEnv = 0.0;
        supportPulse = 0.0;
        slotLoad = 0.0;
        atkEmbFocus = 0.0;
        atkBreathVar = 0.0;
        atkTongueCrisp = 0.0;
        atkLipTensVar = 0.0;

        currentMidi = defaultMidiForInstrument();
        previousMidi = currentMidi;
        currentVel = 0.8;
        currentHumanize = 0.0;
        lipSlurTubeFundHz = nominalTubeFundamentalHz(currentMidi);
        lipSlurWaveguideHz = midiDoubleToHz(currentMidi);
        lipSlurHoldTimerSec = 0.0;
        lipSlurMaxHoldSec = 0.0;
        lipSlurHighOrder = false;
        noteActive = false;
        hasPlayedNote = false;
        xdlPulsePending = false;
        pendingFixedBore = false;

        breathMotor.snap(0.0);
        lipSemiMotor.snap(currentMidi);
        lipApertureMotor.snap(0.28);
        tongueMotor.snap(1.0);
        boreSemiMotor.snap(currentMidi);

        state = EmbouchureState{};
        const double hz = chimerax::dsp::midiToHz(static_cast<int>(std::llround(currentMidi)));
        state.targetLipFrequency = hz;
        state.actualLipFrequency = hz;
        state.boreTargetHz = hz;
        state.boreFundamentalHz = lipSlurTubeFundHz;
        updateBiomechanicsFromFreq(hz, 0.28, 0.0, 0.0, 0.0, 0.0);
    }

    // ------------------------------------------------------------------------
    // Fresh / Detached Note Onset (Ta / Da / Accent / Staccato)
    // ------------------------------------------------------------------------
    void triggerAttack(double midiNote,
                       double velocity,
                       ArticulationIntent artic = ArticulationIntent::Default,
                       double humanize = 0.0,
                       const PerformerState* perf = nullptr) noexcept {
        const double safeMidi = finiteClamp(midiNote, 12.0, 120.0, defaultMidiForInstrument());
        const double vel = finiteClamp(velocity, 0.05, 1.0, 0.8);
        const double h = effectiveHumanize(humanize);
        const BrassTongueStyle style = resolveTongueStyle(artic, false);

        previousMidi = hasPlayedNote ? currentMidi : safeMidi;
        currentMidi = safeMidi;
        currentVel = vel;
        currentHumanize = h;
        noteActive = true;
        settling = 1.0;
        valveMotion = 0.0;
        hasPlayedNote = true;
        pendingFixedBore = false;
        lipSlurHoldTimerSec = 0.0;
        lipSlurMaxHoldSec = 0.0;
        lipSlurHighOrder = false;
        xdlPulsePending = false;
        state.lastTransition = BrassTransitionType::TonguedAttack;
        state.lastTongueStyle = style;
        state.staccatoStopActive = false;

        drawAttackVariation(h, perf);

        // Configure tongue release motor & seal buildup duration (2-15 ms inertia!)
        configureTongueGesture(style, vel, perf);

        // Configure lung pressure motor (50-250 ms inertia!)
        // Ensure ready breath support behind closed tongue BEFORE retargeting (snap sets target!)
        const double breathMs = breathResponseMs(style, vel);
        breathMotor.motor.setResponseTimeMs(breathMs, 0.92);
        const double targetBreath = computeTargetBreath(vel, style, perf);
        const double preload = (instrumentType == BrassInstrumentType::Trombone ? 0.92 :
                                instrumentType == BrassInstrumentType::Tuba ? (style == BrassTongueStyle::Da ? 0.88 : 0.91) :
                                style == BrassTongueStyle::Da ? 0.55 : 0.72) * targetBreath;
        if (breathMotor.motor.position < preload) {
            breathMotor.snap(preload);
        }
        breathMotor.retargetNow(targetBreath);

        // Lip tension motor (15-60 ms inertia!): starts slightly below target on fresh onset
        // so lips physically pull into the bore's resonant slot (more pronounced on French Horn!)
        const double lipMs = lipResponseMs(BrassTransitionType::TonguedAttack, std::abs(safeMidi - previousMidi));
        lipSemiMotor.motor.setResponseTimeMs(lipMs, 0.84);
        const double onsetLipFlatSt = onsetFlatSemitones(vel);
        lipSemiMotor.snap(safeMidi - onsetLipFlatSt + atkLipTensVar * 0.14);
        lipSemiMotor.retargetNow(safeMidi);

        // Bore snaps immediately to fingered/slide note on detached attack
        boreSemiMotor.snap(safeMidi);
        state.boreFundamentalHz = nominalTubeFundamentalHz(safeMidi);
        lipSlurTubeFundHz = state.boreFundamentalHz;
        lipSlurWaveguideHz = midiDoubleToHz(safeMidi);

        // Resting aperture adapts to dynamics & register
        const double targetOpen = computeTargetOpening(safeMidi, vel, style);
        lipApertureMotor.retargetNow(targetOpen);

        const double targetHz = midiDoubleToHz(safeMidi);
        state.targetLipFrequency = targetHz;
        state.actualLipFrequency = midiDoubleToHz(lipSemiMotor.motor.position);
        state.boreTargetHz = targetHz;
        state.useXdlValveSwitch = false;
        state.holdBoreLength = false;
    }

    // ------------------------------------------------------------------------
    // Connected Brass Transition: ValveChange / LipSlur / SlideLegato / Tongued Legato
    // ------------------------------------------------------------------------
    void triggerTransition(double targetMidi,
                           double velocity,
                           BrassTransitionType transition,
                           ArticulationIntent artic = ArticulationIntent::Legato,
                           double humanize = 0.0,
                           double explicitSlideMs = 0.0,
                           double explicitTubeFundHz = 0.0,
                           const PerformerState* perf = nullptr,
                           BrassTiming timing = {}) noexcept {
        const double safeTargetMidi = finiteClamp(targetMidi, 12.0, 120.0, currentMidi);
        if (!hasPlayedNote) {
            triggerAttack(safeTargetMidi, velocity, artic, humanize, perf);
            return;
        }

        const double vel = finiteClamp(velocity, 0.05, 1.0, 0.8);
        const double h = effectiveHumanize(humanize);
        const double safeSlideMs = std::isfinite(explicitSlideMs) ? explicitSlideMs : 0.0;
        const double safeTubeFund = std::isfinite(explicitTubeFundHz) ? explicitTubeFundHz : 0.0;
        const double prevMidi = currentMidi;
        const double intervalSt = safeTargetMidi - prevMidi;
        const double absInterval = std::abs(intervalSt);

        previousMidi = prevMidi;
        currentMidi = safeTargetMidi;
        currentVel = vel;
        currentHumanize = h;
        noteActive = true;
        settling = 1.0;
        valveMotion = 0.0;
        state.staccatoStopActive = false;

        drawAttackVariation(h * 0.72, perf);

        // Resolve automatic ValveChange vs pure LipSlur physics:
        // Pure LipSlur holds fixed bore tube length when both pitches sit on partials of a
        // common valve tube (or when explicitTubeFundHz > 0 is provided!).
        BrassTransitionType effTrans = transition;
        double commonFundHz = safeTubeFund;
        if (effTrans == BrassTransitionType::LipSlur) {
            // Keep the actual tube on a charted slur. Inferring a new
            // length from an equal-tempered interval moves both resonances.
            if (commonFundHz <= 0. && instrumentType != BrassInstrumentType::Trumpet
                && nominalTubeFundamentalHz(prevMidi) == nominalTubeFundamentalHz(safeTargetMidi))
                commonFundHz = state.boreFundamentalHz;
            if (commonFundHz <= 0. && instrumentType != BrassInstrumentType::Tuba) {
                commonFundHz = findCommonHarmonicTubeHz(midiDoubleToHz(prevMidi),
                                                        midiDoubleToHz(safeTargetMidi));
            }
            if (commonFundHz < 15.0) {
                // Non-harmonic interval on valved brass -> physical ValveChange with slurred lip sweep!
                effTrans = BrassTransitionType::ValveChange;
            }
        }

        state.lastTransition = effTrans;

        // Determine tongue gesture for this transition
        BrassTongueStyle tStyle = BrassTongueStyle::Slurred;
        if (effTrans == BrassTransitionType::TonguedAttack ||
            (instrumentType == BrassInstrumentType::Trumpet && effTrans == BrassTransitionType::ValveChange)) {
            tStyle = resolveTongueStyle(artic, effTrans == BrassTransitionType::ValveChange);
        } else if (artic == ArticulationIntent::TonguedTa || artic == ArticulationIntent::Accent ||
                   artic == ArticulationIntent::Marcato) {
            tStyle = resolveTongueStyle(artic, false);
        } else if (artic == ArticulationIntent::TonguedDa ||
                   (effTrans == BrassTransitionType::SlideLegato && artic != ArticulationIntent::Legato)) {
            tStyle = BrassTongueStyle::Da;
        } else {
            tStyle = BrassTongueStyle::Slurred;
        }
        state.lastTongueStyle = tStyle;
        if (instrumentType == BrassInstrumentType::Trumpet && tStyle == BrassTongueStyle::Slurred
            && effTrans == BrassTransitionType::ValveChange && absInterval > 0.5) {
            // In a quick change the lips still have the tension of the last
            // note while the piston routes air into a different length of tube.
            const double rapid = finiteClamp((0.23 - timing.onsetInterval) / 0.125, 0.0, 1.0, 0.0);
            valveMotion = rapid * std::clamp((4.0 - absInterval) * 0.5, 0.0, 1.0);
        }
        configureTongueGesture(tStyle, vel, perf, &timing);

        // Breath motor continues seamlessly with smooth dynamic update (50-250 ms, sample-accurate retarget!)
        breathMotor.motor.setResponseTimeMs(breathResponseMs(tStyle, vel), 0.94);
        const double targetBreath = computeTargetBreath(vel, tStyle, perf);
        if (instrumentType == BrassInstrumentType::Trumpet && tStyle != BrassTongueStyle::Slurred) {
            // The tongue interrupts air at the teeth. A short gap leaves
            // pressure behind it, even when the previous note was released.
            const double reserve = tStyle == BrassTongueStyle::Da ? 0.79 : 0.90;
            if (breathMotor.motor.position < reserve * targetBreath)
                breathMotor.snap(reserve * targetBreath);
        }
        breathMotor.retargetNow(targetBreath);

        // Lip tension motor sweeps smoothly with 15-60 ms biomechanical inertia
        const double lipMs = lipResponseMs(effTrans, absInterval);
        lipSemiMotor.motor.setResponseTimeMs(lipMs, (effTrans == BrassTransitionType::LipSlur) ? 0.78 : 0.86);
        // During a detached register change the player can already move
        // the lips in the gap. A slur still traverses the full interval.
        if ((instrumentType == BrassInstrumentType::Trombone || instrumentType == BrassInstrumentType::Tuba
             || instrumentType == BrassInstrumentType::Trumpet)
            && tStyle != BrassTongueStyle::Slurred) {
            const double advance = finiteClamp(timing.keyGap / (0.001 * lipMs), 0.0, 1.0, 0.0);
            if (advance > 0.0)
                lipSemiMotor.snap(prevMidi + advance * intervalSt);
        }
        lipSemiMotor.retargetNow(safeTargetMidi);

        // Aperture updates smoothly
        lipApertureMotor.retargetNow(computeTargetOpening(safeTargetMidi, vel, tStyle));

        // Bore tube mechanics per transition type
        if (effTrans == BrassTransitionType::LipSlur) {
            // Fixed tube length! Bore keeps physical commonFundHz while actualLipFrequency sweeps
            // across adjacent harmonic modes (producing realistic mode-slot resistance & partial jump!).
            lipSlurTubeFundHz = commonFundHz;
            state.boreFundamentalHz = commonFundHz;
            const double maxTargetHz = std::max(midiDoubleToHz(prevMidi), midiDoubleToHz(safeTargetMidi));
            const double maxOrder = maxTargetHz / std::max(32.0, commonFundHz);
            // For partials 1..4 use direct waveguide overblow tube; for higher horn/trumpet partials (5..14),
            // retain fixed physical boreFundamentalHz for slot resistance & mode-quantized partial jump!
            lipSlurHighOrder = (maxOrder > 4.05);
            lipSlurWaveguideHz = lipSlurHighOrder ? midiDoubleToHz(prevMidi) : commonFundHz;
            pendingFixedBore = true;
            // Hold fixed bore through the lip sweep (~2.4x lip response time) with hard upper cap (never latches!)
            lipSlurHoldTimerSec = std::clamp(lipMs * 2.6e-3, 0.055, 0.160);
            lipSlurMaxHoldSec = std::max(lipSlurHoldTimerSec + 0.120, 0.250);
            xdlPulsePending = false;
            state.useXdlValveSwitch = false;
            state.holdBoreLength = true;
            // Keep boreSemiMotor tracking target in background once mode-lock completes
            boreSemiMotor.snap(safeTargetMidi);
        } else if (effTrans == BrassTransitionType::SlideLegato) {
            // Trombone continuous slide motion (no discrete XDL switch!)
            const double slideMs = (safeSlideMs > 1.0)
                ? std::clamp(safeSlideMs, 18.0, 220.0)
                : std::clamp(32.0 + 7.5 * absInterval, 32.0, 95.0);
            boreSemiMotor.motor.setResponseTimeMs(slideMs, 0.92);
            boreSemiMotor.retargetNow(safeTargetMidi);
            pendingFixedBore = false;
            lipSlurHoldTimerSec = 0.0;
            lipSlurMaxHoldSec = 0.0;
            lipSlurHighOrder = false;
            xdlPulsePending = false;
            state.useXdlValveSwitch = false;
            state.holdBoreLength = false;
            state.boreFundamentalHz = nominalTubeFundamentalHz(safeTargetMidi);
            lipSlurWaveguideHz = midiDoubleToHz(safeTargetMidi);
        } else {
            // ValveChange or detached re-attack: discrete tube-length step via Doppler-free XDL!
            boreSemiMotor.snap(safeTargetMidi);
            pendingFixedBore = false;
            lipSlurHoldTimerSec = 0.0;
            lipSlurMaxHoldSec = 0.0;
            lipSlurHighOrder = false;
            xdlPulsePending = (effTrans == BrassTransitionType::ValveChange);
            state.useXdlValveSwitch = xdlPulsePending;
            state.holdBoreLength = false;
            state.boreFundamentalHz = nominalTubeFundamentalHz(safeTargetMidi);
            lipSlurWaveguideHz = midiDoubleToHz(safeTargetMidi);
        }

        state.targetLipFrequency = midiDoubleToHz(safeTargetMidi);
    }

    // Convenience helper for explicit fixed-tube Lip Slur (e.g. Horn/Trumpet natural harmonic slurs!)
    void triggerLipSlur(double targetMidi,
                        double velocity,
                        double humanize = 0.0,
                        double fixedTubeFundHz = 0.0,
                        const PerformerState* perf = nullptr) noexcept {
        triggerTransition(targetMidi, velocity, BrassTransitionType::LipSlur,
                          ArticulationIntent::Legato, humanize, 0.0, fixedTubeFundHz, perf);
    }

    // Convenience helper for Trombone Slide Legato
    void triggerSlideLegato(double targetMidi,
                            double velocity,
                            double slideMs = 55.0,
                            double humanize = 0.0,
                            bool softLegatoTongue = false,
                            const PerformerState* perf = nullptr) noexcept {
        const ArticulationIntent art = softLegatoTongue ? ArticulationIntent::TonguedDa
                                                        : ArticulationIntent::Legato;
        triggerTransition(targetMidi, velocity, BrassTransitionType::SlideLegato,
                          art, humanize, slideMs, 0.0, perf);
    }

    // Convenience helper for Trumpet/Horn Valve Fingering Change
    void triggerValveChange(double targetMidi,
                            double velocity,
                            ArticulationIntent artic = ArticulationIntent::Legato,
                            double humanize = 0.0,
                            const PerformerState* perf = nullptr,
                            BrassTiming timing = {}) noexcept {
        triggerTransition(targetMidi, velocity, BrassTransitionType::ValveChange,
                          artic, humanize, 0.0, 0.0, perf, timing);
    }

    void releaseNote(ArticulationIntent releaseArtic = ArticulationIntent::Default,
                     double durationSec = 0.0) noexcept {
        noteActive = false;
        pendingFixedBore = false;
        lipSlurHoldTimerSec = 0.0;
        lipSlurMaxHoldSec = 0.0;
        lipSlurHighOrder = false;
        // Cancel any pending pre-release tongue seal & pressure buildup so tongue never reopens after note-off!
        tongueSealTimerSec = 0.0;
        pressureBuildTarget = 0.0;

        const bool isStaccato = (state.lastTongueStyle == BrassTongueStyle::Staccato ||
                                 releaseArtic == ArticulationIntent::Staccato);
        const bool tongued = state.lastTongueStyle == BrassTongueStyle::Ta ||
                             state.lastTongueStyle == BrassTongueStyle::Accent;
        const bool trumpet = instrumentType == BrassInstrumentType::Trumpet;
        const bool trombone = instrumentType == BrassInstrumentType::Trombone;
        const bool tuba = instrumentType == BrassInstrumentType::Tuba;
        const double releaseMs = trombone ? 145.0 : trumpet ? 115.0 : (tongued ? 40.0 : 75.0);
        const double heldTuba = std::clamp((durationSec - 0.20) / 0.14, 0.0, 1.0);
        // The tongue stops flow long before the player relaxes pressure.
        // Leave that pressure available for a rearticulation on the same breath.
        const double breathMs = tuba ? (isStaccato ? 128.0 : 228.0 - 73.0 * heldTuba) : (isStaccato ? 35.0 : releaseMs);
        breathMotor.motor.setResponseTimeMs(breathMs, 0.96);
        breathMotor.retargetNow(0.0);

        // Close on key-up while pressure is still available for the next
        // tongue release. Overlapping slurs bypass this gesture.
        if (tuba && !isStaccato) {
            tongueMotor.motor.setResponseTimeMs(5.5 + 12.5 * heldTuba, 0.95);
            tongueMotor.retargetNow(0.05 + 0.08 * heldTuba);
        } else if (trombone && !isStaccato) {
            // Upper partials die away quickly. Taper the air after a light
            // Da or a slur, leaving a firm Ta free to stop the sound.
            const double taper = tongued ? 0.0 : std::clamp((currentMidi - 54.0) / 8.0, 0.0, 1.0);
            tongueMotor.motor.setResponseTimeMs(9.0 + 61.0 * taper, 0.95);
            tongueMotor.retargetNow(0.09 + 0.49 * taper);
        } else if (trumpet && !isStaccato) {
            // Begin closing on key-up. A quick valve slur can reverse this
            // motion while the lung pressure is still available.
            const double firmness = std::clamp((currentVel - 0.45) * 2.8, 0.0, 1.0);
            // On a held note let the air taper. Short attacks need to
            // clear before the next consonant, even on one repeated key.
            const double held = std::clamp((durationSec - 0.16) / 0.41, 0.0, 1.0);
            tongueMotor.motor.setResponseTimeMs(16.0 + (10.0 + 49.0 * held) * (1.0 - 0.70 * firmness), 0.97);
            tongueMotor.retargetNow(0.075);
        } else if (instrumentType == BrassInstrumentType::FrenchHorn && !isStaccato) {
            const double held = std::clamp((durationSec - .14) / .32, 0., 1.);
            tongueMotor.motor.setResponseTimeMs(6. + (tongued ? 9. : 17.) * held, 0.96);
            tongueMotor.retargetNow(0.10);
        }
        // Staccato terminates with a crisp sample-accurate tongue-stop valve closure!
        if (isStaccato) {
            storedPressure = 0.0;
            releaseBurstEnv = 0.0;
            tongueMotor.motor.setResponseTimeMs(tuba ? 8.0 : 4.5, 0.85);
            tongueMotor.retargetNow(0.08);
            state.staccatoStopActive = true;
        }
    }

    [[nodiscard]] bool usesAirControls() const noexcept {
        return instrumentType == BrassInstrumentType::Trumpet || instrumentType == BrassInstrumentType::FrenchHorn
            || instrumentType == BrassInstrumentType::Trombone || instrumentType == BrassInstrumentType::Tuba;
    }

    // Keep an overlapping note on the previous breath. A detached note
    // has a new pressure rise, with a rounder edge at low velocities.
    [[nodiscard]] double lowBrassProjection(double velocity, double secs, double follow, double pedal) noexcept {
        const bool tuba = instrumentType == BrassInstrumentType::Tuba;
        const double effort = velocity * velocity;
        const double target = 0.225 + 1.60 * effort / (1.0 + 0.43 * effort * effort);
        const bool fresh = state.lastTransition == BrassTransitionType::TonguedAttack;
        if (fresh) airLevel = target;
        else airLevel += (target - airLevel) * follow;
        double level = airLevel;
        if (instrumentType == BrassInstrumentType::FrenchHorn) {
            // A horn articulation spends support early, then rounds
            // into the held note. A slur carries the preceding sound.
            const double u = std::min(1., secs / .44);
            const double front = std::max(0., 1. - secs / .148);
            const bool slur = state.lastTongueStyle == BrassTongueStyle::Slurred;
            level *= .87 + .21 * u * u * (3. - 2. * u) + (slur ? .22 : .64 + 1.08 * pace) * front;
            if (!noteActive) level *= .67 + .33 * state.tongueOpen;
        } else if (!tuba && state.lastTongueStyle != BrassTongueStyle::Slurred) {
            const double focus = std::clamp((velocity - 0.43) / 0.53, 0.0, 1.0);
            const double duration = (fresh ? 1.0 : 0.72) * (0.048 - 0.029 * focus);
            const double u = std::min(1.0, secs / duration);
            level *= 0.53 + 0.47 * u * u * (3.0 - 2.0 * u);
            const double arc = std::min(1.0, secs / 0.40);
            const double front = std::max(0.0, 1.0 - secs / 0.153);
            const double low = std::clamp((46. - currentMidi) / 7., 0., 1.);
            level *= .84 + .16 * arc * arc * (3. - 2. * arc)
                   + (1.55 + .72 * low) * std::min(1., 1.64 * front);
        } else if (tuba && state.lastTongueStyle != BrassTongueStyle::Slurred) {
            const double registerWeight = std::clamp((currentMidi - 37.0) / 8.0, 0.0, 1.0);
            const double length = (fresh ? .079 - .011 * registerWeight : .072) - .008 * pace;
            const double rise = std::min(1.0, secs / length);
            const double ease = std::clamp((secs - 0.074) / 0.050, 0.0, 1.0);
            // A firm attack fills the bore sooner. A long overshoot
            // on top of that impulse would flatten the first few cycles.
            const double firm = std::clamp((velocity - 0.70) / 0.30, 0.0, 1.0);
            const double crest = std::clamp(0.83 + (velocity - 0.68) * 1.34 + 0.25 * registerWeight, 0.25, 1.22)
                               * (1.0 - 0.78 * firm * firm * (3.0 - 2.0 * firm));
            const double overshoot = crest * (1. - .39 * std::clamp((38. - currentMidi) / 5., 0., 1.));
            level *= 0.085 + (0.915 + overshoot) * rise * rise * (3.0 - 2.0 * rise)
                        - overshoot * ease * ease * (3.0 - 2.0 * ease);
        } else {
            // A slur carries air across the change. Resistance is briefly
            // higher while the valves travel or the lips change partials.
            const double u = std::min(secs / (tuba ? .148 : .068), 1.);
            level *= 1. + (tuba ? 1.28 : -.78) * u * (1. - u);
        }
        if (tuba) {
            // Save breath for the next stroke in quick passages. A
            // legato valve needs support until the new mode takes over.
            const double relax = std::clamp((secs - .108) / .070, 0., 1.);
            level *= 1. - .32 * pace * relax * relax * (3. - 2. * relax);
            if (!noteActive) level *= .78 + .22 * state.tongueOpen;
        }
        // Keep the pressure and its first derivative continuous as a new
        // articulation takes over an already ringing column.
        const double smooth = std::min(1.0, 1160.0 / sampleRate);
        bellTarget += smooth * (level - bellTarget);
        bellLevel += smooth * (bellTarget - bellLevel);
        return bellLevel * wind * (1.50 - 0.50 * wind) * pedal * (1.44 - 0.44 * pedal);
    }

    // Velocity sets the attack. On a slur the new level belongs to
    // the same column of air, with a brief dip during the change of slot.
    [[nodiscard]] double trumpetProjection(double velocity, double secs, double follow, double pedal) noexcept {
        const double effort = velocity * velocity;
        const double target = 0.38 + 1.33 * effort / (1.0 + 0.21 * effort * effort);
        const double focus = std::clamp((velocity - 0.51) / 0.35, 0.0, 1.0);
        const double pressure = wind * (1.50 - 0.50 * wind) * pedal * (1.54 - 0.54 * pedal);
        if (state.lastTransition == BrassTransitionType::TonguedAttack) {
            airLevel = target;
            const double u = std::min(secs / (0.079 - 0.051 * focus), 1.0);
            return pressure * airLevel * (0.24 + 0.76 * u * u * (3.0 - 2.0 * u));
        }

        airLevel += (target - airLevel) * follow;
        double level = pressure * airLevel;
        if (state.lastTongueStyle == BrassTongueStyle::Slurred) {
            const bool valve = state.lastTransition == BrassTransitionType::ValveChange;
            const double u = std::min(secs / (valve ? 0.042 + 0.033 * valveMotion : 0.057), 1.0);
            const double dip = 9.48 * u * (1.0 - u) * (1.0 - u) * (1.0 - u);
            const double loss = 0.37 + valveMotion * (currentMidi < previousMidi ? 0.175 : 0.087);
            level *= 1.0 - (valve ? loss : 0.22) * dip;
        }
        return level;
    }

    // Consume the one-shot pulse for a crossfaded bore length change.
    [[nodiscard]] bool consumeXdlValveSwitch() noexcept {
        const bool pulse = xdlPulsePending;
        xdlPulsePending = false;
        return pulse;
    }

    // ------------------------------------------------------------------------
    // Per-Sample Audio-Rate Advancement (Control-Rate Sample-Counted + Hermite)
    // Strictly block-size invariant and sample-rate invariant!
    // ------------------------------------------------------------------------
    [[nodiscard]] const EmbouchureState& processSample(double expressionCC = 1.0,
                                                       double humanizeOverride = -1.0) noexcept {
        const double expr = finiteClamp(expressionCC, 0.05, 1.5, 1.0);
        const double requestedH = (std::isfinite(humanizeOverride) && humanizeOverride >= 0.0)
            ? humanizeOverride
            : currentHumanize;
        const double h = effectiveHumanize(requestedH);
        const double sampleDt = 1.0 / sampleRate;

        // Strictly zero stale motor noise & attack variation whenever humanize/movement == 0!
        if (h <= 1.0e-9) {
            prevNoise = WindNoiseOutput{};
            curNoise = WindNoiseOutput{};
        }

        // Control-rate tick (~1000 Hz, sample-counted -> 0.0 block-size diff!)
        if (controlCounter == 0) {
            if (h > 1.0e-9) {
                prevNoise = curNoise;
                const double idNoise = 0.65 + 1.35 * (1.0 - identity.motorPrecision);
                const double noiseAmt = std::clamp(h * idNoise * (0.55 + 0.45 * controls.movement), 0.0, 2.2);
                curNoise = motorNoise.step(controlDt, noiseAmt);
            }

            // Track lip-slur fixed-bore hold window (guaranteed non-latching via lipSlurMaxHoldSec!)
            if (pendingFixedBore) {
                if (lipSlurHoldTimerSec > 0.0) {
                    lipSlurHoldTimerSec = std::max(0.0, lipSlurHoldTimerSec - controlDt);
                }
                lipSlurMaxHoldSec = std::max(0.0, lipSlurMaxHoldSec - controlDt);
                const double lipErrSt = std::abs(lipSemiMotor.motor.position - currentMidi);
                if ((lipSlurHoldTimerSec <= 0.0 && lipErrSt < 0.15) || lipSlurMaxHoldSec <= 0.0) {
                    pendingFixedBore = false;
                    lipSlurHoldTimerSec = 0.0;
                    lipSlurMaxHoldSec = 0.0;
                    lipSlurHighOrder = false;
                }
            }
        }

        // Slew from the current value on fast repeats. Keep the trajectory
        // continuous across note-off and sample-rate changes.
        if (onsetTarget > 0.0) {
            onsetTarget = std::max(0.0, onsetTarget - sampleDt * onsetDecayPerSec);
            tonguedOnset = std::min(onsetTarget, tonguedOnset + sampleDt / 0.0035);
        }
        // Sample-accurate tongue seal timer & oral pressure buildup (immune to coarse control rates!)
        if (tongueSealTimerSec > 0.0) {
            tongueSealTimerSec = std::max(0.0, tongueSealTimerSec - sampleDt);
            const double safeBuildTarget = finiteClamp(pressureBuildTarget, 0.0, 2.0, 0.0);
            const double buildAlpha = -std::expm1(-sampleDt / 0.0022);
            storedPressure = chimerax::dsp::flushDenormal(
                finiteClamp(storedPressure + (safeBuildTarget - storedPressure) * buildAlpha, 0.0, 2.0, 0.0));
            if (tongueSealTimerSec <= 0.0 && noteActive && !state.staccatoStopActive) {
                // Sample-accurate rapid tongue valve release!
                tongueMotor.retargetNow(1.0);
                // Start on the actual release. A valve slur has no seal and
                // an early key-up cancels the gesture before it can fire.
                if (instrumentType == BrassInstrumentType::Trumpet) {
                    const double low = std::clamp((65.0 - currentMidi) / 10.0, 0.0, 1.0);
                    const bool fresh = state.lastTransition == BrassTransitionType::TonguedAttack;
                    const bool gentle = state.lastTongueStyle == BrassTongueStyle::Da;
                    const double firm = std::clamp((currentVel - 0.48) / 0.47, 0.0, 1.0);
                    onsetTarget = std::max(tonguedOnset, fresh ? 1.0 : (gentle ? 0.61 : 0.86));
                    onsetDecayPerSec = onsetTarget / ((0.110 + 0.041 * low - 0.035 * firm) * (fresh ? 1.0 : 0.68));
                } else if (instrumentType == BrassInstrumentType::FrenchHorn) {
                    const bool soft = state.lastTongueStyle == BrassTongueStyle::Da;
                    const bool fresh = state.lastTransition == BrassTransitionType::TonguedAttack;
                    onsetTarget = std::max(tonguedOnset, fresh ? 0.95 : soft ? 0.62 : 0.90);
                    onsetDecayPerSec = onsetTarget / (0.18 - 0.055 * currentVel);
                } else if (instrumentType == BrassInstrumentType::Trombone) {
                    const bool soft = state.lastTongueStyle == BrassTongueStyle::Da;
                    onsetTarget = std::max(tonguedOnset, soft ? 0.62 : 1.0);
                    onsetDecayPerSec = onsetTarget / 0.125;
                } else if (instrumentType == BrassInstrumentType::Tuba) {
                    const bool firm = state.lastTongueStyle == BrassTongueStyle::Accent
                                   || state.lastTongueStyle == BrassTongueStyle::Staccato;
                    const bool soft = state.lastTongueStyle == BrassTongueStyle::Da;
                    const bool fresh = state.lastTransition == BrassTransitionType::TonguedAttack;
                    onsetTarget = std::max(tonguedOnset, firm || fresh ? 1.0 : soft ? 0.64 : 0.86);
                    onsetDecayPerSec = onsetTarget / 0.165;
                }
            }
        } else {
            // Accumulated pressure discharges rapidly into mouthpiece cup as tongue opens
            const double openFrac = finiteClamp(tongueMotor.motor.position, 0.0, 1.0, 1.0);
            const double dischargeTau = 0.0055 + 0.006 * (1.0 - openFrac);
            storedPressure = chimerax::dsp::flushDenormal(
                finiteClamp(storedPressure * std::exp(-sampleDt / dischargeTau), 0.0, 2.0, 0.0));
        }

        const double interpU = static_cast<double>(controlCounter + 1) / static_cast<double>(samplesPerControlStep);
        ++controlCounter;
        if (controlCounter >= samplesPerControlStep) {
            controlCounter = 0;
        }

        const double nBreath = (h > 1.0e-9)
            ? (prevNoise.breathPressure + interpU * (curNoise.breathPressure - prevNoise.breathPressure))
            : 0.0;
        const double nEmb = (h > 1.0e-9)
            ? (prevNoise.embouchure + interpU * (curNoise.embouchure - prevNoise.embouchure))
            : 0.0;
        const double nTongue = (h > 1.0e-9)
            ? (prevNoise.tongueAperture + interpU * (curNoise.tongueAperture - prevNoise.tongueAperture))
            : 0.0;
        const double effAtkFocus   = (h > 1.0e-9) ? atkEmbFocus    : 0.0;
        const double effAtkBreath  = (h > 1.0e-9) ? atkBreathVar   : 0.0;
        const double effAtkTongue  = (h > 1.0e-9) ? atkTongueCrisp : 0.0;
        const double effAtkLipTens = (h > 1.0e-9) ? atkLipTensVar  : 0.0;

        // Advance all 5 independent 2nd-order ControlRateMotors (Hermite C1 smooth!)
        const double breathRaw = finiteClamp(breathMotor.nextSample(), 0.0, 1.5, 0.0);
        const double lipSemi   = finiteClamp(lipSemiMotor.nextSample(), 12.0, 120.0, currentMidi);
        const double openRaw   = finiteClamp(lipApertureMotor.nextSample(), 0.10, 0.48, 0.28);
        const double tongueRaw = finiteClamp(tongueMotor.nextSample(), 0.04, 1.0, 1.0);
        const double boreSemi  = finiteClamp(boreSemiMotor.nextSample(), 12.0, 120.0, currentMidi);

        // A new seal can be wider than the preceding tongue stop (Ta -> Da).
        // Only motion after the seal releases expels stored air.
        const double tVelPos = tongueSealTimerSec > 0.0 ? 0.0
            : std::max(0.0, (tongueRaw - state.tongueOpen) * sampleRate);
        const double crispScale = std::clamp(1.0 + 0.24 * effAtkTongue + 0.10 * nTongue, 0.55, 1.65);
        const double styleBoost = (state.lastTongueStyle == BrassTongueStyle::Accent) ? 1.38
                                : ((state.lastTongueStyle == BrassTongueStyle::Da) ? 0.62 : 1.0);
        const double targetBurst = (noteActive && !state.staccatoStopActive && state.lastTongueStyle != BrassTongueStyle::Slurred)
            ? std::clamp(tVelPos * (0.0016 + 0.0020 * storedPressure) * crispScale * styleBoost * (0.45 + 0.75 * currentVel), 0.0, 2.2)
            : 0.0;
        releaseBurstEnv = chimerax::dsp::flushDenormal(std::max(targetBurst, releaseBurstEnv * burstDecayCoeff));

        // Compute physical lip frequency & bore frequency
        const double lipPitchNoiseSt = 0.080 * nEmb + 0.060 * effAtkLipTens;
        const double actualLipHz = finiteClamp(midiDoubleToHz(lipSemi + lipPitchNoiseSt), 28.0, 0.35 * sampleRate, 261.63);
        const double boreHz = finiteClamp(midiDoubleToHz(boreSemi), 35.0, 0.28 * sampleRate, 261.63);

        // Harmonic mode-slot competition (highest on high French Horn partials & during LipSlur crossings!)
        const double tubeFund = finiteClamp(pendingFixedBore ? lipSlurTubeFundHz : state.boreFundamentalHz,
                                           instrumentType == BrassInstrumentType::Tuba ? 15.0 : 30.0, 400.0, 116.54);
        const double harmonicPos = finiteClamp(actualLipHz / tubeFund, 0.5, 64.0, 2.0);
        const int nearestSlot = std::max(1, static_cast<int>(std::llround(harmonicPos)));
        const double fracDist = std::abs(harmonicPos - static_cast<double>(nearestSlot)); // 0 at mode center, 0.5 mid-slot!
        const double midSlotPeak = std::clamp(fracDist * 2.0, 0.0, 1.0); // 1.0 right between adjacent bore modes!

        // For high-order harmonic LipSlurs (e.g. Horn partials 5..12), mode-lock the waveguide bore to
        // nearestSlot * tubeFund so the standing wave snaps discretely between adjacent bore harmonics!
        if (pendingFixedBore && lipSlurHighOrder) {
            lipSlurWaveguideHz = finiteClamp(static_cast<double>(nearestSlot) * tubeFund, 35.0, 0.28 * sampleRate, boreHz);
        }

        double registerSlotBase = 0.0;
        if (instrumentType == BrassInstrumentType::FrenchHorn) {
            // Horn high register (partials 6..14) naturally carries tighter adjacent-mode resistance
            registerSlotBase = std::clamp((static_cast<double>(nearestSlot) - 4.5) / 7.5, 0.0, 0.65);
        } else if (instrumentType == BrassInstrumentType::Trumpet) {
            registerSlotBase = std::clamp((static_cast<double>(nearestSlot) - 5.0) / 8.0, 0.0, 0.35);
        }
        // Resistance also rises when changing valves with the lips still
        // moving across a neighboring high partial of the new tube.
        const double crossing = midSlotPeak * midSlotPeak;
        const double slurCrossing = crossing * (pendingFixedBore ? 0.92 : 0.90 * registerSlotBase);
        const double slotComp = std::clamp(registerSlotBase * 0.55 + slurCrossing, 0.0, 1.0);

        // A bore mode takes several cycles to build. Keep the pressure dip
        // through a slot crossing even after the nearest harmonic switches.
        slotLoad = chimerax::dsp::flushDenormal(slotLoad + slotAlpha * (slurCrossing - slotLoad));
        // The tongue releases a short jet and a longer pressure surplus
        // that subsides as air flows. Slurs carry the same air supply.
        supportPulse = chimerax::dsp::flushDenormal(supportPulse * supportDecay);
        const double support = 1.0 + supportPulse * tongueRaw - 0.52 * slotLoad;
        // Mouthpiece pressure = lung pressure (50-250 ms) gated by tongue valve (2-15 ms) +
        // accumulated pressure pulse released when tongue snaps open!
        const double breathSupport = std::clamp(
            breathRaw * expr * support * (1.0 + 0.12 * effAtkBreath + 0.13 * nBreath + 0.065 * nEmb),
            0.0, 1.65);
        const double dischargeBoost = storedPressure * tongueRaw;
        const double mouthpieceP = std::clamp(
            breathSupport * (0.18 + 0.82 * tongueRaw) + dischargeBoost,
            0.0, 1.90);

        // Populate EmbouchureState
        if (instrumentType == BrassInstrumentType::Trumpet) {
            // Keep the scoop brief. The same motor noise that perturbs
            // tension can move the landing more than the held pitch.
            // Limit the steady bend to about four cents.
            const bool connected = state.lastTransition != BrassTransitionType::TonguedAttack;
            const double move = std::clamp(std::abs(currentMidi - previousMidi) / 5.0, 0.0, 1.0);
            const double direction = currentMidi < previousMidi ? 1.0 - 1.55 * valveMotion : 1.0;
            const double delta = connected ? direction * (0.009 + 0.015 * move) : -0.002;
            settling = chimerax::dsp::flushDenormal(settling * (1.0 - 0.118 * slotAlpha));
            const double drift = std::clamp(0.0028 * nEmb + 0.0007 * nBreath, -0.0024, 0.0024);
            const double landing = std::clamp(0.018 * nEmb + 0.12 * effAtkLipTens, -0.017, 0.017);
            const double bend = drift + (landing - delta) * settling - (noteActive ? 0.0 : 0.009);
            lipBend = chimerax::dsp::flushDenormal(lipBend + 0.66 * slotAlpha * (bend - lipBend));
        } else if (usesAirControls()) {
            // Light lip adjustment as the player centres the new slot.
            settling = chimerax::dsp::flushDenormal(settling * (1.0 - 0.105 * slotAlpha));
            const double drift = std::clamp(0.0040 * nEmb + 0.0015 * nBreath, -0.0030, 0.0030);
            const double attack = std::clamp(0.022 * nEmb + 0.15 * effAtkLipTens, -0.013, 0.013);
            const double bend = drift + attack * settling - (noteActive ? 0.0 : 0.006);
            lipBend = chimerax::dsp::flushDenormal(lipBend + 0.57 * slotAlpha * (bend - lipBend));
        }
        state.breathSupport = breathSupport;
        state.tongueOpen = tongueRaw;
        state.tongueReleaseVel = releaseBurstEnv;
        state.storedPressureBoost = storedPressure;
        state.mouthpiecePressure = mouthpieceP;
        state.targetLipFrequency = midiDoubleToHz(currentMidi);
        state.actualLipFrequency = actualLipHz;
        state.boreTargetHz = boreHz;
        state.targetHarmonicSlot = nearestSlot;
        state.slotCompetition = slotComp;
        state.holdBoreLength = pendingFixedBore;
        state.attackCrispness = crispScale;

        updateBiomechanicsFromFreq(actualLipHz, openRaw, nEmb, nBreath, effAtkFocus, effAtkBreath);
        return state;
    }

    // Convert current EmbouchureState cleanly into PaspBrassHorn::BrassEmbouchureDrive (zero alloc!)
    [[nodiscard]] chimerax::dsp::BrassEmbouchureDrive toBrassDrive() const noexcept {
        chimerax::dsp::BrassEmbouchureDrive d{};
        d.active = true;
        d.instrument = instrumentType;
        d.tonguedOnset = tonguedOnset;
        d.tubeFundamentalHz = state.boreFundamentalHz;
        d.targetHz = state.targetLipFrequency;
        if (instrumentType == BrassInstrumentType::Trombone) {
            d.tongueStopLoss = 0.40;
            d.continuousSlide = state.lastTransition == BrassTransitionType::SlideLegato;
            if (d.continuousSlide && d.targetHz > 0.)
                d.slideRatio = state.boreTargetHz / d.targetHz;
        }
        if (instrumentType == BrassInstrumentType::Tuba) d.tongueStopLoss = 0.38;
        if (instrumentType == BrassInstrumentType::Trumpet &&
            (!noteActive || state.lastTransition == BrassTransitionType::ValveChange))
            d.tongueStopLoss = 0.38;
        d.actualLipHz = state.actualLipFrequency;
        // Scale around unity at nominal mf breath (~0.68) so legacy dynamics stay calibrated!
        d.mouthPressureScale = std::clamp(0.45 + 0.85 * state.mouthpiecePressure, 0.20, 1.85);
        d.tongueOpen = state.tongueOpen;
        d.tongueBurstBoost = state.tongueReleaseVel;
        d.equilibriumBias = std::clamp(state.equilibriumOpening - 0.28, -0.16, 0.16);
        d.lipQScale = state.lipQScale;
        d.slotCompetition = state.slotCompetition;
        d.burgersBreathMod = state.burgersBreathMod;
        d.brillianceBias = state.brillianceBias;
        d.holdBoreLength = state.holdBoreLength;
        d.fixedBoreHz = state.holdBoreLength
            ? (lipSlurHighOrder ? lipSlurWaveguideHz : state.boreFundamentalHz)
            : state.boreTargetHz;
        return d;
    }

private:
    [[nodiscard]] static inline double midiDoubleToHz(double midi) noexcept {
        return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0);
    }

    [[nodiscard]] double defaultMidiForInstrument() const noexcept {
        switch (instrumentType) {
            case BrassInstrumentType::Trumpet:    return 62.0; // D4
            case BrassInstrumentType::FrenchHorn: return 50.0; // D3
            case BrassInstrumentType::Trombone:   return 50.0; // D3
            case BrassInstrumentType::Tuba:       return 38.0; // D2
            default:                              return 60.0;
        }
    }

    [[nodiscard]] double effectiveHumanize(double h) const noexcept {
        const double clamped = finiteClamp(h, 0.0, 1.0, 0.0);
        if (clamped <= 1.0e-9 || controls.movement <= 1.0e-9) {
            return 0.0;
        }
        return clamped;
    }

    void configureMotorsForInstrument() noexcept {
        const double ctrlHz = 1.0 / std::max(controlDt, 1.0e-5);
        double breathMs = 110.0;
        double lipMs = 28.0;
        double tongueMs = 4.5;
        switch (instrumentType) {
            case BrassInstrumentType::Trumpet:
                breathMs = 85.0;
                lipMs = 22.0;
                tongueMs = 3.6;
                break;
            case BrassInstrumentType::FrenchHorn:
                breathMs = 125.0;
                lipMs = 36.0;
                tongueMs = 6.0;
                break;
            case BrassInstrumentType::Trombone:
                breathMs = 135.0;
                lipMs = 34.0;
                tongueMs = 5.5;
                break;
            case BrassInstrumentType::Tuba:
                breathMs = 185.0;
                lipMs = 44.0;
                tongueMs = 11.0;
                break;
        }
        breathMotor.configure(MotorState::lungPressure(breathMs, 0.0), sampleRate, ctrlHz);
        lipSemiMotor.configure(MotorState::lipTension(lipMs, defaultMidiForInstrument()), sampleRate, ctrlHz);
        lipApertureMotor.configure(MotorState::lipTension(32.0, 0.28), sampleRate, ctrlHz);
        tongueMotor.configure(MotorState::tongueRelease(tongueMs, 1.0), sampleRate, ctrlHz);
        boreSemiMotor.configure(MotorState::fromResponseTimeMs(55.0, 0.92, 0.0, 0.0, defaultMidiForInstrument()),
                                sampleRate, ctrlHz);
    }

    [[nodiscard]] BrassTongueStyle resolveTongueStyle(ArticulationIntent artic, bool isLegato) const noexcept {
        switch (artic) {
            case ArticulationIntent::TonguedTa:
            case ArticulationIntent::TonguedKa:
                return BrassTongueStyle::Ta;
            case ArticulationIntent::TonguedDa:
            case ArticulationIntent::Tenuto:
                return BrassTongueStyle::Da;
            case ArticulationIntent::Accent:
            case ArticulationIntent::Marcato:
                return BrassTongueStyle::Accent;
            case ArticulationIntent::Staccato:
            case ArticulationIntent::Spiccato:
                return BrassTongueStyle::Staccato;
            case ArticulationIntent::Legato:
            case ArticulationIntent::BreathHa:
                return BrassTongueStyle::Slurred;
            default:
                if (isLegato) return BrassTongueStyle::Slurred;
                return (instrumentType == BrassInstrumentType::FrenchHorn || instrumentType == BrassInstrumentType::Tuba)
                    ? BrassTongueStyle::Da
                    : BrassTongueStyle::Ta;
        }
    }

    void configureTongueGesture(BrassTongueStyle style, double vel, const PerformerState* perf,
                                const BrassTiming* timing = nullptr) noexcept {
        const double attackSpeed = (perf != nullptr)
            ? finiteClamp(perf->performerIdentity.attackSpeed, 0.0, 1.0, identity.attackSpeed)
            : identity.attackSpeed;
        const double speedScale = std::clamp(1.25 - 0.45 * attackSpeed, 0.72, 1.35);

        if (style != BrassTongueStyle::Slurred) {
            const double emphasis = style == BrassTongueStyle::Accent ? 0.27
                                  : style == BrassTongueStyle::Da ? 0.07 : 0.18;
            supportPulse = emphasis * vel * (1.0 + 0.32 * atkBreathVar);
            if (instrumentType == BrassInstrumentType::FrenchHorn && timing) {
                const bool soft = style == BrassTongueStyle::Da;
                tongueMotor.motor.setResponseTimeMs((soft ? 7.0 : 4.5) * speedScale, 0.93);
                tongueMotor.retargetNow(soft ? 0.15 : 0.08);
                const double time = std::min(0.16 * timing->onsetInterval, (soft ? 0.022 : 0.034) * speedScale);
                tongueSealTimerSec = std::max(0.004, time - timing->keyGap);
                pressureBuildTarget = (soft ? 0.14 : 0.26) * (0.65 + vel);
                return;
            }
            if (instrumentType == BrassInstrumentType::Trombone) {
                // A light legato tongue briefly interrupts the standing wave
                // while the player keeps the air supported behind it.
                const bool soft = style == BrassTongueStyle::Da;
                const bool accent = style == BrassTongueStyle::Accent;
                const double seal = soft ? 0.14 : 0.07;
                tongueMotor.motor.setResponseTimeMs((soft ? 8.0 : 5.0) * speedScale, 0.90);
                if (timing) {
                    const double interval = finiteClamp(timing->onsetInterval, 0.0, 2.0, 0.4);
                    const double gap = finiteClamp(timing->keyGap, 0.0, interval, 0.0);
                    const double cycles = std::clamp(2.0 / midiDoubleToHz(currentMidi), 0.005, 0.017);
                    const double contact = std::min(0.19 * interval, (soft ? 0.025 + cycles : 0.052) * speedScale);
                    // A short key gap only saves tongue travel if the
                    // previous release actually started closing the valve.
                    const double closed = std::clamp(2.0 * (1.0 - tongueMotor.motor.position), 0.0, 1.0);
                    tongueMotor.retargetNow(seal);
                    tongueSealTimerSec = std::max(0.003, contact - gap * (soft ? closed : 1.0));
                } else {
                    tongueMotor.snap(seal);
                    tongueSealTimerSec = 0.003;
                }
                pressureBuildTarget = (soft ? 0.14 : accent ? 0.38 : 0.27) * (0.65 + vel);
                return;
            }
            if (timing && instrumentType == BrassInstrumentType::Trumpet) {
                // A re-tongue has to unload a sounding bore. Keep the lung
                // motor running and build pressure behind the closed valve.
                const bool soft = style == BrassTongueStyle::Da;
                const bool accent = style == BrassTongueStyle::Accent;
                const double interval = finiteClamp(timing->onsetInterval, 0.0, 2.0, 0.4);
                const double gap = finiteClamp(timing->keyGap, 0.0, interval, 0.0);
                // Allow a few cycles for the lips to speak again, especially
                // in the low register. Shorten the gesture in a fast run.
                const double recovery = 3.0 / midiDoubleToHz(currentMidi);
                // A repeated pitch has no valve change to separate it from
                // the previous note. Leave room for a distinct consonant
                // on longer values without cutting off a fast turn.
                const double space = std::clamp((interval - 0.175) / 0.205, 0.0, 1.0);
                const double repeat = std::abs(currentMidi - previousMidi) < 0.5 ? 0.007 : 0.0;
                const double gesture = (soft ? 0.026 : 0.045) + space * ((soft ? 0.012 : 0.015) + repeat);
                // On a repeated pitch the tongue alone must interrupt the flow.
                // Keep a quarter of very short notes available to the consonant.
                const double contact = std::min((repeat > 0.0 ? 0.24 : 0.17) * interval,
                                                gesture * speedScale - recovery);
                tongueMotor.motor.setResponseTimeMs((soft ? 7.0 : 3.5) * speedScale, 0.90);
                tongueMotor.retargetNow(soft ? 0.10 : 0.05);
                tongueSealTimerSec = std::max(0.003, contact - gap);
                pressureBuildTarget = (soft ? 0.12 : accent ? 0.34 : 0.23) * (0.65 + vel);
                return;
            }
            if (instrumentType == BrassInstrumentType::Tuba) {
                // Broad Toh / Doh. Let the seal empty into the large cup gradually.
                const bool soft = style == BrassTongueStyle::Da;
                const bool firm = style == BrassTongueStyle::Accent || style == BrassTongueStyle::Staccato;
                const double ms = soft ? 10.0 : (firm ? 8.0 : 9.0);
                tongueMotor.motor.setResponseTimeMs(ms * speedScale, 0.94);
                const double seal = soft ? 0.18 : 0.10;
                if (timing) {
                    const double interval = finiteClamp(timing->onsetInterval, 0.0, 2.0, 0.4);
                    const double gap = finiteClamp(timing->keyGap, 0.0, interval, 0.0);
                    // Do not charge a second full stop if key-up already
                    // closed the tongue. Leave time to speak in fast runs.
                    const double contact = std::min(0.14 * interval, (soft ? 0.030 : 0.038) * speedScale);
                    tongueMotor.retargetNow(seal);
                    tongueSealTimerSec = std::max(0.004, contact - gap);
                } else {
                    tongueMotor.snap(seal);
                    tongueSealTimerSec = soft ? 0.003 : 0.005;
                }
                pressureBuildTarget = (soft ? 0.13 : 0.29) * (0.65 + vel) * (1.0 + 0.12 * atkTongueCrisp);
                return;
            }
        }
        switch (style) {
            case BrassTongueStyle::Ta: {
                const double baseMs = (instrumentType == BrassInstrumentType::Trumpet) ? 3.2 : 4.6;
                tongueMotor.motor.setResponseTimeMs(std::clamp(baseMs * speedScale, 2.0, 12.0), 0.76);
                tongueMotor.snap(0.08);
                tongueSealTimerSec = (instrumentType == BrassInstrumentType::Trumpet) ? 0.0032 : 0.0065;
                pressureBuildTarget = finiteClamp((0.30 + 0.36 * vel) * (1.0 + 0.16 * atkTongueCrisp), 0.0, 1.8, 0.5);
                break;
            }
            case BrassTongueStyle::Accent: {
                const double baseMs = (instrumentType == BrassInstrumentType::Trumpet) ? 2.4 : 3.4;
                tongueMotor.motor.setResponseTimeMs(std::clamp(baseMs * speedScale, 2.0, 10.0), 0.72);
                tongueMotor.snap(0.05);
                tongueSealTimerSec = (instrumentType == BrassInstrumentType::Trumpet) ? 0.0036 : 0.0048;
                pressureBuildTarget = finiteClamp((0.50 + 0.48 * vel) * (1.0 + 0.18 * atkTongueCrisp), 0.0, 1.9, 0.8);
                break;
            }
            case BrassTongueStyle::Staccato: {
                const double baseMs = (instrumentType == BrassInstrumentType::Trumpet) ? 2.8 : 4.0;
                tongueMotor.motor.setResponseTimeMs(std::clamp(baseMs * speedScale, 2.0, 10.0), 0.75);
                tongueMotor.snap(0.06);
                tongueSealTimerSec = 0.0026;
                pressureBuildTarget = finiteClamp((0.34 + 0.34 * vel) * (1.0 + 0.16 * atkTongueCrisp), 0.0, 1.8, 0.55);
                break;
            }
            case BrassTongueStyle::Da: {
                const double baseMs = (instrumentType == BrassInstrumentType::Trumpet) ? 7.5 : 9.5;
                tongueMotor.motor.setResponseTimeMs(std::clamp(baseMs * speedScale, 4.5, 15.0), 0.90);
                tongueMotor.snap(0.32);
                tongueSealTimerSec = 0.0032;
                pressureBuildTarget = finiteClamp((0.12 + 0.14 * vel) * (1.0 + 0.12 * atkTongueCrisp), 0.0, 1.2, 0.2);
                break;
            }
            case BrassTongueStyle::Slurred:
            default: {
                tongueMotor.motor.setResponseTimeMs(8.0, 0.92);
                tongueMotor.retargetNow(1.0);
                tongueSealTimerSec = 0.0;
                pressureBuildTarget = 0.0;
                break;
            }
        }
    }

    void drawAttackVariation(double h, const PerformerState* perf) noexcept {
        if (h <= 1.0e-9) {
            atkEmbFocus = 0.0;
            atkBreathVar = 0.0;
            atkTongueCrisp = 0.0;
            atkLipTensVar = 0.0;
            return;
        }
        const double motorPrec = (perf != nullptr)
            ? finiteClamp(perf->performerIdentity.motorPrecision, 0.0, 1.0, identity.motorPrecision)
            : identity.motorPrecision;
        const double fatigue = (perf != nullptr)
            ? finiteClamp(perf->fatigue, 0.0, 1.0, 0.0)
            : 0.0;
        const double idScale = 0.68 + 1.32 * (1.0 - motorPrec);
        const double precScale = std::clamp(1.35 - 0.70 * controls.precision, 0.55, 1.45);
        const double fatigueBoost = 1.0 + 0.35 * fatigue;
        const double amp = finiteClamp(h * idScale * precScale * fatigueBoost, 0.0, 2.2, 0.0);

        // Correlated 3-factor embouchure draw (diaphragm/support + lip-focus + tongue-crispness)
        const double zSup = attackRng.nextNormal();
        const double zLip = attackRng.nextNormal();
        const double zTng = attackRng.nextNormal();
        atkBreathVar   = finiteClamp(amp * (0.80 * zSup + 0.25 * zLip) * 0.44, -0.75, 0.75, 0.0);
        atkEmbFocus    = finiteClamp(amp * (0.35 * zSup + 0.78 * zLip + 0.20 * zTng) * 0.48, -0.80, 0.80, 0.0);
        atkTongueCrisp = finiteClamp(amp * (0.20 * zSup + 0.25 * zLip + 0.82 * zTng) * 0.54, -0.85, 0.85, 0.0);
        atkLipTensVar  = finiteClamp(amp * (0.15 * zSup + 0.85 * zLip) * 0.34, -0.60, 0.60, 0.0);
    }

    [[nodiscard]] double breathResponseMs(BrassTongueStyle style, double vel) const noexcept {
        double base = 110.0;
        switch (instrumentType) {
            case BrassInstrumentType::Trumpet:    base = 78.0;  break;
            case BrassInstrumentType::FrenchHorn: base = 122.0; break;
            case BrassInstrumentType::Trombone:   base = 132.0; break;
            case BrassInstrumentType::Tuba:       base = 185.0; break;
        }
        if (style == BrassTongueStyle::Accent)   base *= 0.72;
        if (style == BrassTongueStyle::Staccato) base *= 0.78;
        if (style == BrassTongueStyle::Da)       base *= 1.12;
        base *= (1.18 - 0.36 * vel);
        return std::clamp(base, 50.0, 250.0);
    }

    [[nodiscard]] double lipResponseMs(BrassTransitionType trans, double absIntervalSt) const noexcept {
        double base = 26.0;
        switch (instrumentType) {
            case BrassInstrumentType::Trumpet:    base = 20.0; break;
            case BrassInstrumentType::FrenchHorn: base = 36.0; break;
            case BrassInstrumentType::Trombone:   base = 30.0; break;
            case BrassInstrumentType::Tuba:       base = 32.0; break;
        }
        if (instrumentType == BrassInstrumentType::Trumpet) {
            if (trans == BrassTransitionType::ValveChange) return 11.0;
            if (trans == BrassTransitionType::LipSlur) return 16.0 + 1.15 * std::min(absIntervalSt, 12.0);
        }
        if (trans == BrassTransitionType::LipSlur) {
            base += 1.6 * std::min(absIntervalSt, 12.0);
        } else if (trans == BrassTransitionType::SlideLegato) {
            base += 1.2 * std::min(absIntervalSt, 12.0);
        } else if (trans == BrassTransitionType::ValveChange) {
            base *= 0.85;
        }
        return std::clamp(base, 15.0, 60.0);
    }

    [[nodiscard]] double onsetFlatSemitones(double vel) const noexcept {
        double base = 0.38;
        if (instrumentType == BrassInstrumentType::FrenchHorn) base = 0.68;
        else if (instrumentType == BrassInstrumentType::Trombone) base = 0.46;
        return base * (0.65 + 0.35 * (1.0 - vel));
    }

    [[nodiscard]] double computeTargetBreath(double vel, BrassTongueStyle style,
                                             const PerformerState* perf) const noexcept {
        double base = 0.28 + 0.68 * vel;
        if (style == BrassTongueStyle::Accent)   base *= 1.18;
        if (style == BrassTongueStyle::Staccato) base *= 0.96;
        if (style == BrassTongueStyle::Da)       base *= 0.94;
        base *= (0.75 + 0.50 * controls.effort);
        if (perf != nullptr) {
            const double reserve = finiteClamp(perf->breathReserve, 0.0, 1.0, 1.0);
            base *= instrumentType == BrassInstrumentType::Tuba ? (1.02 + 0.13 * reserve) : (0.85 + 0.30 * reserve);
        }
        return finiteClamp(base, 0.15, 1.35, 0.75);
    }

    [[nodiscard]] double computeTargetOpening(double midi, double vel, BrassTongueStyle style) const noexcept {
        // Higher notes tighten aperture (smaller equilibrium opening); louder notes widen slightly
        const double regFactor = std::clamp((midi - 48.0) / 36.0, 0.0, 1.0);
        double open = 0.31 - 0.08 * regFactor + 0.05 * (vel - 0.5);
        if (instrumentType == BrassInstrumentType::Tuba) open += 0.035;
        if (style == BrassTongueStyle::Accent) open += 0.025;
        if (style == BrassTongueStyle::Da)     open -= 0.012;
        return std::clamp(open, 0.16, 0.40);
    }

    // Physical brass tube fundamental (Hz) for typical fingering/slide positions
    [[nodiscard]] double nominalTubeFundamentalHz(double midi) const noexcept {
        const double hz = midiDoubleToHz(midi);
        switch (instrumentType) {
            case BrassInstrumentType::Trumpet: {
                // Bb trumpet 7 valve combinations span E2 (82.4 Hz) .. Bb2 (116.5 Hz)
                const int note = static_cast<int>(std::llround(midi));
                if (note >= TrumpetFingering::lowest && note <= TrumpetFingering::highest)
                    return midiDoubleToHz(TrumpetFingering::tubeMidi(note));
                const int n = std::clamp(static_cast<int>(std::llround(hz / 105.0)), 2, 10);
                return std::clamp(hz / static_cast<double>(n), 78.0, 132.0);
            }
            case BrassInstrumentType::FrenchHorn:
                return midiDoubleToHz(LowBrassFingering::hornTubeMidi(static_cast<int>(std::llround(midi))));
            case BrassInstrumentType::Tuba:
                return midiDoubleToHz(LowBrassFingering::tubaTubeMidi(static_cast<int>(std::llround(midi))));
            case BrassInstrumentType::Trombone:
            default:
                return midiDoubleToHz(LowBrassFingering::slideTubeMidi(static_cast<int>(std::llround(midi))));
        }
    }

    // Finds a shared physical valve-tube harmonic fundamental for a Lip Slur across each
    // instrument's physical partial range (Horn partials 1..14 including 4:5, 5:6, 8:9, 9:10;
    // Trumpet 1..10; Trombone 1..11). Prefers lower-order clean harmonic matches when tied.
    [[nodiscard]] double findCommonHarmonicTubeHz(double fA, double fB) const noexcept {
        const double fLow = std::min(fA, fB);
        const double fHigh = std::max(fA, fB);
        if (!std::isfinite(fLow) || !std::isfinite(fHigh) || fLow < 36.0) {
            return 0.0;
        }
        const double ratio = fHigh / fLow;
        // Reject unison (< 1.045, ~75 cents) or extreme leaps (> 4.10)
        if (ratio < 1.045 || ratio > 4.10) {
            return 0.0;
        }

        double minFund = 75.0, maxFund = 138.0;
        int maxPartial = 10;
        if (instrumentType == BrassInstrumentType::FrenchHorn) {
            minFund = 38.0; maxFund = 76.0; maxPartial = 14;
        } else if (instrumentType == BrassInstrumentType::Trombone) {
            minFund = 36.0; maxFund = 72.0; maxPartial = 11;
        }

        // First search exact physical tube fundamentals for the instrument (e.g. Horn 4:5, 8:9, 9:10, 2:3, 3:4)
        double bestScore = 1.0e9;
        double bestFund = 0.0;
        constexpr double kMaxRelErr = 0.032; // ~55 cents tolerance for ET vs natural harmonic partials
        for (int nLow = 1; nLow < maxPartial; ++nLow) {
            for (int nHigh = nLow + 1; nHigh <= maxPartial; ++nHigh) {
                const double harmRatio = static_cast<double>(nHigh) / static_cast<double>(nLow);
                const double err = std::abs(ratio - harmRatio) / harmRatio;
                const double candFund = fHigh / static_cast<double>(nHigh);
                if (err < kMaxRelErr && candFund >= minFund && candFund <= maxFund) {
                    // Slight preference for lower partial order when accuracy is comparable
                    const double score = err + 0.0012 * static_cast<double>(nHigh);
                    if (score < bestScore) {
                        bestScore = score;
                        bestFund = candFund;
                    }
                }
            }
        }
        if (bestFund > 0.0) {
            return bestFund;
        }

        // Fallback for general low-order 1..4 harmonic overblow intervals (1:2, 2:3, 3:4) across any register
        double bestLowErr = 0.040;
        for (int nLow = 1; nLow <= 3; ++nLow) {
            for (int nHigh = nLow + 1; nHigh <= 4; ++nHigh) {
                const double harmRatio = static_cast<double>(nHigh) / static_cast<double>(nLow);
                const double err = std::abs(ratio - harmRatio) / harmRatio;
                const double candFund = fHigh / static_cast<double>(nHigh);
                if (err < bestLowErr && candFund >= 36.0) {
                    bestLowErr = err;
                    bestFund = candFund;
                }
            }
        }
        return bestFund;
    }

    void updateBiomechanicsFromFreq(double actualLipHz, double openRaw,
                                    double nEmb, double nBreath,
                                    double effAtkFocus, double effAtkBreath) noexcept {
        // Lip mass decreases gently in upper register (smaller vibrating lip pad),
        // stiffness rises quadratically with frequency: k ~ m * (f / f_ref)^2
        const double fNorm = std::clamp(actualLipHz / 261.63, 0.20, 4.50);
        const bool tuba = instrumentType == BrassInstrumentType::Tuba;
        const double massBase = tuba ? 1.65 : (instrumentType == BrassInstrumentType::Trumpet) ? 0.78
                              : ((instrumentType == BrassInstrumentType::Trombone) ? 1.32 : 1.02);
        state.lipMass = std::clamp(massBase / std::pow(fNorm, 0.35), 0.35, tuba ? 3.0 : 2.20);
        state.lipStiffness = std::clamp(state.lipMass * fNorm * fNorm * (1.0 + 0.14 * effAtkFocus + 0.08 * nEmb),
                                        0.08, 20.0);
        state.lipDamping = std::clamp(0.28 - 0.05 * state.slotCompetition - 0.04 * effAtkFocus - 0.03 * nEmb,
                                      0.12, 0.48);
        state.equilibriumOpening = std::clamp(openRaw + 0.030 * effAtkFocus + 0.020 * nEmb, 0.12, 0.44);

        const double denomBore = std::max(35.0, state.holdBoreLength
            ? (lipSlurHighOrder ? lipSlurWaveguideHz : state.boreFundamentalHz)
            : state.boreTargetHz);
        state.lipTension = std::clamp(actualLipHz / denomBore, 0.70, 4.0);

        // Correlated output biases feeding PaspBrassHorn:
        // Random deviations vanish at zero humanization. Articulation still acts.
        const double accentBoost = (state.lastTongueStyle == BrassTongueStyle::Accent) ? 0.11 : 0.0;
        const double daSoften    = (state.lastTongueStyle == BrassTongueStyle::Da)     ? -0.05 : 0.0;
        const double ctrlBright  = 0.18 * (controls.touch - 0.5) + 0.14 * (controls.effort - 0.5);
        state.brillianceBias = std::clamp(
            0.34 * effAtkFocus + 0.14 * nEmb + accentBoost + daSoften + ctrlBright,
            -0.32, 0.32);

        const double tbnModScale = (instrumentType == BrassInstrumentType::Trombone) ? 1.35 : 1.0;
        state.burgersBreathMod = std::clamp(
            (0.36 * effAtkBreath + 0.30 * nBreath + 0.12 * nEmb
             + 0.84 * supportPulse - 0.42 * slotLoad) * tbnModScale + accentBoost * 1.4,
            -0.36, 0.36);

        state.lipQScale = std::clamp(
            1.0 + 0.18 * effAtkFocus + 0.09 * nEmb + 0.15 * state.slotCompetition,
            0.70, 1.45);
    }
};

} // namespace chimera::perf
