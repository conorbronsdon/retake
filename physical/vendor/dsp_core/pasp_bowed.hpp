#pragma once
#include "cubic_delay.hpp"
#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "rosin_contact.hpp"
#include "zdf_svf.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace chimerax::dsp {

// ============================================================================
// 1. PASP SPLIT-STRING SELF-OSCILLATING BOWED STRING (Smith 1986 / Woodhouse 2003 / Guettler 2002)
//    - String split at bow position beta into nutDelay (1-beta)*L & bridgeDelay beta*L
//    - Dynamic Stribeck / Woodhouse thermal-rosin friction state memory (stick-slip hysteresis,
//      thermal rosin softening/cooling, correlated bow-arm force & velocity micro-fluctuations,
//      and in-junction horsehair asperity modulation -> organic cycle-to-cycle micro-variation)
//    - Register-dependent Guettler pre-Helmholtz startup & bow-change acceleration physics
//      (heavier tactile wound-string grab on low Cello C2-G2; crisp wrist reversal on detache)
//    - SR-invariant 1st-order allpass wound-string stiffness dispersion (exact f0 phase-delay
//      compensated, strictly passive |H|=1) + subtle torsional & longitudinal bridge coupling
//    - Controlled sul ponticello near-bridge acoustic fragility (relaxed Schelleng over-grip
//      at small beta, heightened bow-force sensitivity, metallic upper-partial redistribution)
//    - Eight broad radiation bands plus longer-lived modes for solo strings
//    - ZERO in-loop DC blockers, ZERO pitch oscillator: pure stick-slip self-oscillation!
// ============================================================================
struct PaspBowedString {
    static constexpr int kCorpusBands = 8;

    // Radiation only. The mechanical load seen by the string is still
    // woodAdmitBp. Signed gains here model phase cancellations at the mic.
    // These are listening-model parameters fitted to the solo string excerpts
    // and checked across the chromatic range, not measured bridge mobility.
    struct BodyRadiation {
        struct Mode { double hz, q, gain; };
        using Bank = std::array<Mode, 20>;
        static constexpr Bank violin{{
            { 348, 34,  0.15}, { 410, 38, -0.12}, { 547, 67, -0.79}, { 680, 19, -0.57},
            { 741, 29, -0.72}, { 864, 34,  0.18}, { 993, 32,  0.41}, {1098, 67, -0.33},
            {1317, 28,  0.53}, {1448, 4.1, 0.68}, {1467, 42,  0.49}, {1640, 21,  0.38},
            {1770, 46,  0.40}, {1960, 30,  0.38}, {2235, 46,  0.54}, {2570, 56, -0.85},
            {2930, 56, -0.80}, {3310, 49, -0.56}, {3680, 46,  0.60}, {4640, 35, -0.78}
        }};
        static constexpr Bank cello{{
            { 101, 17, -1.25}, { 124, 17, -0.65}, { 148, 38, -0.01}, { 174, 16,  0.61},
            { 194, 19, -1.14}, { 228, 18,  0.01}, { 254, 24,  0.35}, { 280, 32, -0.20},
            { 296, 50,  0.07}, { 345, 20, -0.57}, { 416, 27,  0.09}, { 445, 35,  0.12},
            { 495, 34, -0.19}, { 576, 37,  0.11}, { 659, 33,  0.68}, { 767, 34,  0.91},
            { 883, 28,  0.78}, {1040, 40, -0.20}, {1487, 24, -1.80}, {1814, 25,  0.77}
        }};
        std::array<ZdfSvf, cello.size()> filters{};
        enum class Type { Off, Violin, Cello };
        Type active = Type::Off;

        void reset() noexcept {
            for (auto& f : filters) f.reset();
        }

        void configure(Type type, double sr, double qScale) noexcept {
            if (active != type) reset();
            active = type;
            if (active == Type::Off) return;
            const auto& modes = active == Type::Violin ? violin : cello;
            for (size_t i = 0; i < modes.size(); ++i)
                filters[i].setParams(modes[i].hz, modes[i].q * qScale, sr);
        }

        [[nodiscard]] double process(double drive, double base) noexcept {
            // Excite all modes from the same bridge wave. Keep the poles
            // fixed through vibrato, finger changes and bow reversals.
            double sum = base;
            if (active == Type::Off) return base;
            const auto& modes = active == Type::Violin ? violin : cello;
            for (size_t i = 0; i < modes.size(); ++i)
                sum += filters[i].processBandpass(drive) * filters[i].k * modes[i].gain;
            return sum;
        }
    };

    // Isolated per-sample physical stage telemetry (read-only diagnostics & closed-loop performance feedback)
    struct BowedStageTelemetry {
        // Filtered bridge waves in internal units. Junction velocity is their sum.
        double incidentBridge = 0.0;
        double reflectedBridge = 0.0;
        double bridgeVelocity = 0.0;
        // Contact quantities before the independent catch/noise and hair filters.
        // SI for calibrated inputs, normalized units otherwise (unit Z and speed scale).
        bool calibrated = false;
        double incomingDifference = 0.0;
        double velocityCorrection = 0.0;
        double normalForceN = 0.0; // load after the player's force control
        double frictionForce = 0.0; // signed tangential force = 2 Zeff * correction
        double bodyRadiated   = 0.0; // Post-corpus radiated wooden body output
        double slipVelocity   = 0.0; // Residual sliding speed after scattering
        double temperatureRiseK = 0.0;
        double rosinTemp      = 0.0; // [0..1] thermal rosin softening state
    };

    // Physical v2 performance-engine input frame (optional; keeps legacy process() 100% compatible)
    struct BowPerformanceInput {
        bool active = false;             // false = legacy process(); true = finite-bow physical drive
        double bowVelocityMps = 0.0;     // Signed physical bow speed in m/s (+down-bow, -up-bow)
        double normalForceN = 0.65;      // Bow-on-string normal force in Newtons (0 = lifted/off-string)
        double beta = 0.125;             // Dynamic bow-to-bridge ratio (0.06..0.44)
        double hairCompliance = 1.0;     // [0.5..1.8] bow hair ribbon compliance
        double rosinTempHint = -1.0;     // <0 = pure internal thermal model; [0..1] = blend with performer
        double stringGaugeScale = 1.0;   // String impedance Z0 multiplier (G3/C2 heavy <-> E5/A3 light)
        double fingerDamping = 0.0;      // [0..1] left-hand fingertip damping (0.0 for open string)
        double vibratoLengthRatio = 1.0; // L_eff / L_nom from physical finger-length vibrato
        double harmonicNodeDamp = 0.0;   // [0..1] flageolet light-touch nodal damping
        double catchImpulse = 0.0;       // [0..1] pre-Helmholtz transient catch energy (martele/reversal/spiccato)
        bool triggerXdlSwitch = false;   // true on Doppler-free finger stop / string crossing
        bool normalViolin = false;
        bool quickStroke = false;
        bool soloCello = false;
        int stringIndex = 2;
        double transverseImpedance = 0.0; // T / (2 L f_open), kg/s
        double expression = 1.0; // Smoothed CC11 including score expression and aftertouch
        double sharedLoad = 0.0; // [0..1] fraction of the transition into a double stop
    };

    double sampleRate = 48000.0;
    double preparedMaxSr = 48000.0;
    CubicDelayLine nutDelay;
    CubicDelayLine bridgeDelay;
    CubicDelayLine torsDelay, torsNutDelay;
    RosinContact contactHeat;
    ZdfSvf bridgeRadHp;
    ZdfSvf woodBodyLp;
    ZdfSvf rosinBiteBp;
    ZdfSvf hairRadiation;
    ZdfSvf woodAdmitBp; // Woodhouse passive in-loop B1+ bridge admittance (wolf-tone coupling)
    ZdfSvf longitHp;    // Subtle high-passed longitudinal tension-modulation presence
    std::array<ZdfSvf, kCorpusBands> corpusEq{};
    BodyRadiation radiation;
    std::array<double, kCorpusBands> corpusGain{ 0.72, -0.58, 0.56, -0.30, 0.42, 0.74, 0.56, 0.24 };
    XorShift64 phisemRng; // Deterministic Poisson rosin micro-fracture & bow-arm OU generator

    // Invalidate all fixed filter coefficients via corpusSize on rate change or reset.
    double corpusSize = -1.0;
    double corpusStrength = -1.0;
    double corpusPont = -1.0;
    double corpusHpfRatio = -1.0;
    double corpusColor = -1.0;
    double corpusQ = -1.0;
    double bridgeLpState = 0.0;
    double prevBridgeLp = 0.0;
    double pontEdgeLp = 0.0;
    double prevPontEdgeLp = 0.0;
    double pontEdgeLpAlpha = 0.35;
    double longitPreLp = 0.0;
    double longitPreLpAlpha = 0.50;
    double pontLowLp = 0.0;
    double pontLowAlpha = 0.90;
    double rosinHintAlpha = 0.0026;
    double bowHairNutLp = 0.0;
    double bowHairBridgeLp = 0.0;
    double torsLpState = 0.0, torsNutLpState = 0.0;
    double dispApX = 0.0; // Strictly passive 1st-order allpass stiffness dispersion state
    double dispApY = 0.0;
    double rosinGrain = 0.0;
    double rosinGrainDecay = 0.96;
    double lastBridgeOut = 0.0;
    double lastVel = 0.0;
    double activityEnv = 0.0;
    BowedStageTelemetry lastTelemetry{};
    double actEnvDecay = 0.999;
    double bowAttackVel = 0.8;
    double stochGain = 1.0;
    double stochColor = 1.0;
    int coeffCountdown = 0;

    // Dynamic thermal-rosin stick-slip friction state memory (Woodhouse 2003)
    double rosinTemp = 0.0;      // [0..1] thermal rosin softening from slip dissipation
    double stickState = 0.85;    // [0..1] static-vs-kinetic friction hysteresis memory
    double prevRho = 0.85;       // previous sample sticking fraction
    double hairAsperity = 0.0;   // bandlimited horsehair rosin asperity state (~320 Hz)
    double hairAspAlpha = 0.96;
    double hairAspGain = 0.28;
    double heatAlpha = 0.95;
    double coolAlpha = 0.995;
    double stickAlpha = 0.94;
    double slipAlpha = 0.88;

    // Physically correlated bow-arm force & velocity micro-fluctuation OU states (updated @ /8 rate)
    double armForceSlow = 0.0;
    double armForceMed = 0.0;
    double armVelFast = 0.0;
    double armSlowA = 0.99, armSlowB = 0.10;
    double armMedA  = 0.96, armMedB  = 0.25;
    double armFastA = 0.92, armFastB = 0.38;

    // Guettler startup & bow-acceleration / turnaround state
    double startupEnv = 0.0;
    double startupDecay = 0.9995;
    double turnCatchEnv = 0.0;
    double turnCatchDecay = 0.998;
    double bowVelState = 0.0;
    double bowVelSmoothAlpha = 0.98;
    double perfVelSmoothAlpha = 0.87;
    double bowAccelState = 0.0;
    double bowAccelDecay = 0.997;

    // Cached coefficients (filter updates every 8 internal samples; delays updated per-sample!)
    double cNutD = 80.0;
    double cBridgeD = 12.0;
    double cTorsD = 22.0, cTorsNutD = 22.0;
    bool delayInitDone = false;
    double cBeta = 0.127;
    double cPontT = 0.0;
    double cInstT = 1.0; // Pitch-independent instrument size: 0.0 = Cello, 0.5 = Viola, 1.0 = Violin
    double cBetaScale = 1.0;
    double cBridgeMobilityMix = 0.0;
    double bridgeLoadZ = -1.0;
    double cBridgeFixed = 1.5;
    double cNutFixed = 1.5;
    double cBridgeAlpha = 0.25;
    double cBowHairAlpha = 0.20;
    double cTorsAlpha = 0.45;
    double cDispAp = 0.0;
    double cBridgeRefl = 0.96;
    double cBodyMix = 0.72;
    double cDirectMix = 0.42;
    double cTorsRadMix = 0.07;
    double cLongitMix = 0.025;
    double cPontEdgeMix = 0.0;
    double cBridgeEdgeMix = 0.0;

    // Guettler (2002) / Serafin (2004) bow-direction reversal & Doppler-free finger stopping
    XdlTap nutXdl, bridgeXdl, torsXdl, torsNutXdl;
    bool pendingXdlSwitch = false;
    double bowDirTarget = 1.0;
    double bowDirSmooth = 1.0;
    bool pendingTurn = false;
    double strokePosition = 0.10; // metres from the frog, legacy drive only
    double bowRevRate = 0.001;
    double fingerDampEnv = 0.0;
    double fingerDampDecay = 0.998;

    // NaN/Inf-safe bounded parameter helper (never propagates nonfinite values)
    [[nodiscard]] static inline double safeParam(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    void prepare(double maxSr) {
        preparedMaxSr = safeParam(maxSr, 8000.0, 768000.0, 48000.0);
        sampleRate = preparedMaxSr;
        const uint32_t maxLen = static_cast<uint32_t>(std::ceil(preparedMaxSr / 20.0)) + 48u;
        nutDelay.prepare(maxLen);
        bridgeDelay.prepare(maxLen);
        torsDelay.prepare(maxLen / 3u + 32u);
        torsNutDelay.prepare(maxLen / 3u + 32u);
        setOperatingRate(preparedMaxSr);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        const double maxSafe = (preparedMaxSr >= 8000.0) ? preparedMaxSr : 768000.0;
        const double fallbackSr = std::min(48000.0, maxSafe);
        sampleRate = safeParam(sr, 8000.0, maxSafe, fallbackSr);
        bridgeRadHp.setParams(90.0, 0.707, sampleRate);
        woodBodyLp.setParams(5400.0, 0.65, sampleRate);
        rosinBiteBp.setParams(2100.0, 1.8, sampleRate);
        hairRadiation.setParams(std::min(8850.0, 0.38 * sampleRate), 1.6, sampleRate);
        contactHeat.prepare(sampleRate);
        woodAdmitBp.setParams(240.0, 14.0, sampleRate);
        longitHp.setParams(1800.0, 0.707, sampleRate);
        corpusSize = -1.0;
        for (auto& eq : corpusEq) eq.setParams(500.0, 10.0, sampleRate);
        actEnvDecay = std::exp(-1.0 / (0.065 * sampleRate));
        rosinGrainDecay = std::exp(-1.0 / (0.00055 * sampleRate));
        cTorsAlpha = std::exp(-kTwoPi * 2600.0 / sampleRate);

        // SR-invariant thermal-rosin & stick-slip hysteresis time constants
        heatAlpha      = std::exp(-1.0 / (0.00045 * sampleRate));
        coolAlpha      = std::exp(-1.0 / (0.00260 * sampleRate));
        rosinHintAlpha = -std::expm1(-1.0 / (0.0080 * sampleRate));
        stickAlpha     = std::exp(-1.0 / (0.00038 * sampleRate));
        slipAlpha      = std::exp(-1.0 / (0.00014 * sampleRate));

        // Band-limiting pre-filters preventing 1x-OS aliasing in brDeriv (pontEdge) and v^2 (longitRaw)
        const double pontEdgeCut = std::min(7800.0, 0.21 * sampleRate);
        pontEdgeLpAlpha  = std::exp(-kTwoPi * pontEdgeCut / sampleRate);
        const double longitCut = std::min(5400.0, 0.19 * sampleRate);
        longitPreLpAlpha = std::exp(-kTwoPi * longitCut / sampleRate);

        hairAspAlpha = std::exp(-kTwoPi * 340.0 / sampleRate);
        hairAspGain  = std::sqrt(std::max(0.0, 1.0 - hairAspAlpha * hairAspAlpha));

        // SR-invariant OU bow-arm micro-fluctuations updated every 8 internal samples
        const double ctrlRate = sampleRate / 8.0;
        armSlowA = std::exp(-kTwoPi * 3.8  / ctrlRate);
        armSlowB = std::sqrt(std::max(0.0, 1.0 - armSlowA * armSlowA));
        armMedA  = std::exp(-kTwoPi * 16.5 / ctrlRate);
        armMedB  = std::sqrt(std::max(0.0, 1.0 - armMedA * armMedA));
        armFastA = std::exp(-kTwoPi * 34.0 / ctrlRate);
        armFastB = std::sqrt(std::max(0.0, 1.0 - armFastA * armFastA));

        bowVelSmoothAlpha = std::exp(-1.0 / (0.0045 * sampleRate));
        perfVelSmoothAlpha = std::exp(-1.0 / (0.0015 * sampleRate));
        bowAccelDecay     = std::exp(-1.0 / (0.016 * sampleRate));
        turnCatchDecay    = std::exp(-1.0 / (0.018 * sampleRate));
        startupDecay      = std::exp(-1.0 / (0.045 * sampleRate));

        nutXdl.setFadeMs(5.0, sampleRate);
        bridgeXdl.setFadeMs(5.0, sampleRate);
        torsXdl.setFadeMs(5.0, sampleRate);
        torsNutXdl.setFadeMs(5.0, sampleRate);
        // Articulated detache bow-direction reversal (~12ms sinusoidal whip through v_b = 0)
        bowRevRate = 2.0 / std::max(8.0, 0.012 * sampleRate);
        fingerDampDecay = std::exp(-1.0 / (0.006 * sampleRate));
        pontLowAlpha = std::exp(-kTwoPi * 720.0 / sampleRate);
        coeffCountdown = 0;
    }

    void reset() noexcept {
        nutDelay.reset();
        bridgeDelay.reset();
        torsDelay.reset();
        torsNutDelay.reset();
        bridgeRadHp.reset();
        woodBodyLp.reset();
        rosinBiteBp.reset();
        hairRadiation.reset();
        woodAdmitBp.reset();
        longitHp.reset();
        corpusSize = -1.0;
        for (auto& eq : corpusEq) eq.reset();
        radiation.reset();
        phisemRng.seed(0x524F53494E5F3031ULL);
        bridgeLpState = 0.0;
        prevBridgeLp = 0.0;
        pontEdgeLp = 0.0;
        prevPontEdgeLp = 0.0;
        longitPreLp = 0.0;
        pontLowLp = 0.0;
        delayInitDone = false;
        bowHairNutLp = 0.0;
        bowHairBridgeLp = 0.0;
        torsLpState = torsNutLpState = 0.0;
        dispApX = 0.0;
        dispApY = 0.0;
        rosinGrain = 0.0;
        lastBridgeOut = 0.0;
        lastVel = 0.0;
        activityEnv = 0.0;
        lastTelemetry = BowedStageTelemetry{};
        bowAttackVel = 0.8;
        stochGain = 1.0;
        stochColor = 1.0;
        contactHeat.reset();
        rosinTemp = 0.0;
        stickState = 0.85;
        prevRho = 0.85;
        hairAsperity = 0.0;
        armForceSlow = 0.0;
        armForceMed = 0.0;
        armVelFast = 0.0;
        startupEnv = 0.0;
        turnCatchEnv = 0.0;
        bowVelState = 0.0;
        bowAccelState = 0.0;
        cPontT = 0.0;
        cInstT = 1.0;
        cBetaScale = 1.0;
        cBridgeMobilityMix = 0.0;
        bridgeLoadZ = -1.0;
        cBridgeFixed = 1.5;
        cNutFixed = 1.5;
        cDispAp = 0.0;
        cDirectMix = 0.42;
        cTorsRadMix = 0.07;
        cLongitMix = 0.025;
        cPontEdgeMix = 0.0;
        cBridgeEdgeMix = 0.0;
        nutXdl.reset();
        bridgeXdl.reset();
        torsXdl.reset();
        torsNutXdl.reset();
        pendingXdlSwitch = false;
        bowDirTarget = 1.0;
        bowDirSmooth = 1.0;
        pendingTurn = false;
        strokePosition = 0.10;
        fingerDampEnv = 0.0;
        coeffCountdown = 0;
    }

    void triggerBowCatch(double vel = 0.8, double gainMult = 1.0, double colorMult = 1.0) noexcept {
        bowAttackVel = safeParam(vel, 0.15, 1.0, 0.8);
        stochGain = safeParam(gainMult, 0.45, 1.85, 1.0);
        stochColor = safeParam(colorMult, 0.72, 1.35, 1.0);
        startupEnv = 1.0;
        pendingTurn = false;
        turnCatchEnv = 0.0;
        bowVelState = 0.0;
        contactHeat.reset();
        rosinTemp = 0.0;
        stickState = 0.92;
        coeffCountdown = 0;
    }

    // Same-string fingered legato slur (Serafin 2004): Doppler-free XDL stop + subtle fingertip damping, continuous bow!
    void triggerFingerStop(double vel, double gainMult = 1.0, double colorMult = 1.0) noexcept {
        bowAttackVel = safeParam(vel, 0.15, 1.0, 0.8);
        stochGain = safeParam(gainMult, 0.45, 1.85, 1.0);
        stochColor = safeParam(colorMult, 0.72, 1.35, 1.0);
        pendingXdlSwitch = true;
        fingerDampEnv = 0.42;
        startupEnv = std::max(startupEnv, 0.12);
        coeffCountdown = 0;
    }

    // Same-string detache bow-direction reversal (Guettler 2002 / Schoonderwaldt): articulated wrist turnaround!
    void triggerBowReversal(double vel, double gainMult = 1.0, double colorMult = 1.0) noexcept {
        bowAttackVel = safeParam(vel, 0.15, 1.0, 0.8);
        stochGain = safeParam(gainMult, 0.45, 1.85, 1.0);
        stochColor = safeParam(colorMult, 0.72, 1.35, 1.0);
        bowDirTarget = -bowDirTarget;
        pendingXdlSwitch = true;
        fingerDampEnv = 0.18;
        // With a physical performer the wrist is still preparing here. Only
        // the legacy drive needs an explicit catch from the MIDI event.
        pendingTurn = true;
        coeffCountdown = 0;
    }

    [[nodiscard]] const BowedStageTelemetry& telemetry() const noexcept {
        return lastTelemetry;
    }

    // Legacy backward-compatible entry point (100% preserved for existing tests & callers)
    [[nodiscard]] double process(double activeHz, double bowEnv, double force, double tone,
                                 double damping, double bowCatchEnv, double bowDrift,
                                 double pinkNoise, double sympSignal,
                                 const ExpertParams& ex) noexcept {
        BowPerformanceInput legacyPerf{};
        legacyPerf.active = false;
        return processCore(activeHz, bowEnv, force, tone, damping, bowCatchEnv, bowDrift,
                           pinkNoise, sympSignal, ex, legacyPerf);
    }

    // Chimera v2 performance-driven entry point: accepts finite BowState kinematics, signed bow
    // direction/velocity, normal force (including 0 N off-string spiccato bounces), continuous beta,
    // persistent string gauge impedance, finger-length physical vibrato, and fingertip damping.
    [[nodiscard]] double processWithPerformance(double baseHz, double tone, double damping,
                                                double pinkNoise, double sympSignal,
                                                const ExpertParams& ex,
                                                const BowPerformanceInput& perf) noexcept {
        const double safeForceN = std::isfinite(perf.normalForceN) ? std::max(0.0, perf.normalForceN) : 0.0;
        const double normForce = std::clamp(safeForceN / 1.30, 0.0, 1.25);
        const double bowTouchEnv = (safeForceN > 0.005)
            ? std::clamp(safeForceN * 12.0, 0.0, 1.0)
            : 0.0;
        const double safeCatch = std::isfinite(perf.catchImpulse) ? std::clamp(perf.catchImpulse, 0.0, 1.0) : 0.0;
        return processCore(baseHz, bowTouchEnv, normForce, tone, damping,
                           safeCatch, 1.0, pinkNoise, sympSignal, ex, perf);
    }

private:
    [[nodiscard]] double processCore(double activeHz, double bowEnv, double force, double tone,
                                     double damping, double bowCatchEnv, double bowDrift,
                                     double pinkNoise, double sympSignal,
                                     const ExpertParams& ex,
                                     const BowPerformanceInput& perf) noexcept {
        bowEnv      = std::isfinite(bowEnv)      ? std::clamp(bowEnv, 0.0, 2.0)        : 0.0;
        tone        = std::isfinite(tone)        ? std::clamp(tone, 0.0, 1.0)          : 0.5;
        damping     = std::isfinite(damping)     ? std::clamp(damping, 0.0, 1.0)       : 0.2;
        bowCatchEnv = std::isfinite(bowCatchEnv) ? std::clamp(bowCatchEnv, 0.0, 1.5)   : 0.0;
        bowDrift    = std::isfinite(bowDrift)    ? std::clamp(bowDrift, 0.25, 2.0)     : 1.0;
        pinkNoise   = std::isfinite(pinkNoise)   ? std::clamp(pinkNoise, -4.0, 4.0)    : 0.0;
        sympSignal  = std::isfinite(sympSignal)  ? std::clamp(sympSignal, -4.0, 4.0)   : 0.0;

        if (bowEnv < 1.0e-5 && activityEnv < 1.0e-6) {
            lastBridgeOut = 0.0;
            lastVel = 0.0;
            activityEnv = 0.0;
            lastTelemetry = BowedStageTelemetry{};
            contactHeat.reset();
            return 0.0;
        }

        const double impedance = safeParam(perf.transverseImpedance, 0.0, 5.0, 0.0);
        const bool calibrated = perf.active && impedance > 0.0;
        const bool thermal = perf.soloCello && calibrated;
        const double rawVibLen = (perf.active && std::isfinite(perf.vibratoLengthRatio)) ? perf.vibratoLengthRatio : 1.0;
        const double vibLenRatio = std::clamp(rawVibLen, 0.85, 1.15);
        const double safeActiveHz = std::isfinite(activeHz) ? activeHz : 220.0;
        const double hz = std::clamp(safeActiveHz / vibLenRatio, 28.0, 0.35 * sampleRate);
        const double effForce = std::clamp(std::isfinite(force) ? force : 0.0, 0.0, 1.25);
        const double dynF = std::clamp(effForce, 0.12, 1.0);
        const double hairComp = (perf.active && std::isfinite(perf.hairCompliance)) ? std::clamp(perf.hairCompliance, 0.55, 1.75) : 1.0;
        const double gaugeScale = (perf.active && std::isfinite(perf.stringGaugeScale)) ? std::clamp(perf.stringGaugeScale, 0.65, 1.65) : 1.0;
        const double fingerDamp = (perf.active && std::isfinite(perf.fingerDamping)) ? std::clamp(perf.fingerDamping, 0.0, 1.0) : 0.0;
        const double harmNode = (perf.active && std::isfinite(perf.harmonicNodeDamp)) ? std::clamp(perf.harmonicNodeDamp, 0.0, 1.0) : 0.0;

        if (pendingTurn) {
            if (!perf.active) {
                turnCatchEnv = 0.90;
                startupEnv = std::max(startupEnv, 0.38);
                rosinTemp *= 0.35;
            }
            pendingTurn = false;
        }
        if (perf.active && perf.triggerXdlSwitch) {
            pendingXdlSwitch = true;
            fingerDampEnv = std::max(fingerDampEnv, 0.30 * fingerDamp);
        }

        const double shared = (perf.normalViolin || perf.soloCello) ? safeParam(perf.sharedLoad, 0.0, 1.0, 0.0) : 0.0;
        const double support = (perf.normalViolin || perf.soloCello) ? safeParam(perf.expression, 0.0, 1.22, 1.0) : 1.0;
        const double wound = perf.normalViolin ? std::clamp((560.0 - hz) / 140.0, 0.0, 1.0) : 0.0;
        const double safeExRosin     = safeParam(ex.bowRosinScale, 0.0, 2.5, 1.0);
        const double safeExSlope     = safeParam(ex.bowSlope, 1.0, 16.0, 4.8);
        const double safeExOffset    = safeParam(ex.bowOffset, -0.35, 0.35, 0.0);

        if (coeffCountdown <= 0) {
            coeffCountdown = 8;
            const double safeExBeta      = safeParam(ex.bowPosBeta, 0.06, 0.44, 0.127);
            const double safeExBridgeHpf = safeParam(ex.bridgeHpfHz, 40.0, 600.0, 150.0);
            const double safeExHpfRatio  = safeParam(ex.bowHpfRatio, 0.5, 3.0, 1.15);
            const double safeExBodyGain  = safeParam(ex.bodyModeGain, 0.15, 2.5, 1.0);
            const double safeExBodyQ     = safeParam(ex.bodyModeQScale, 0.4, 2.2, 1.0);

            auto lerp = [](double a, double b, double t) noexcept { return a + (b - a) * t; };

            // Update correlated bow-arm force & velocity OU micro-fluctuations (deterministic, SR-invariant)
            const double uSlow = phisemRng.nextBipolar();
            const double uMed  = phisemRng.nextBipolar();
            const double uFast = phisemRng.nextBipolar();
            armForceSlow = flushDenormal(armSlowA * armForceSlow + armSlowB * uSlow);
            armForceMed  = flushDenormal(armMedA  * armForceMed  + armMedB  * uMed);
            armVelFast   = flushDenormal(armFastA * armVelFast   + armFastB * uFast);

            cBeta = perf.active ? safeParam(perf.beta, 0.06, 0.44, safeExBeta) : safeExBeta;
            // Pitch-independent instrument size morph: 0.0 = Cello, 0.5 = Viola, 1.0 = Violin
            // (Body/bridge modes belong to the wooden instrument, independent of stopped string length!)
            const double instT = std::clamp((safeExBridgeHpf - 75.0) / 85.0, 0.0, 1.0);
            cInstT = instT;

            // Near-bridge sul ponticello factor (0 for normal violin/cello beta >= 0.105, ramps to 1 near beta=0.072)
            const double pontT = std::clamp((0.105 - cBeta) / 0.033, 0.0, 1.0);
            cPontT = pontT;

            // Sul tasto (over fingerboard, beta > 0.15 -> 0.235) warmth factor: mellows corner & upper partials physically
            const double tastoT = std::clamp((cBeta - 0.15) / 0.085, 0.0, 1.0);

            // Schelleng beta-window scaling with controlled sul ponticello fragility:
            const double lowString   = std::clamp((440.0 - hz) / (440.0 - 293.665), 0.0, 1.0);
            const double pontForceSafe = std::clamp((effForce - 0.28) / 0.20, 0.0, 1.0);
            const double pontForteEase = std::clamp((effForce - 0.56) / 0.16, 0.0, 1.0);
            const double betaExp = 0.85 + pontT * (0.14 + 0.78 * pontForceSafe - 0.28 * pontForteEase);
            cBetaScale = std::clamp(std::pow(0.127 / std::max(cBeta, 0.05), betaExp), 0.42, 3.10);

            // Characteristic string impedance Z = sqrt(T * mu) scaling relative to violin A4:
            const double vlnZScale   = 1.0 / (1.0 - 0.30 * lowString);
            const double celloLow    = std::clamp((220.0 - hz) / (220.0 - 65.406), 0.0, 1.0);
            const double celloForce  = 1.0 + 0.10 * std::clamp(effForce - 0.50, -0.35, 0.45);
            const double celloZScale = (1.84 + 0.36 * celloLow * celloLow) * celloForce;
            // Physical force already includes the gauge and the extra arm weight
            // of the cello. Counting both again pins the low strings in stick.
            if (perf.soloCello) {
                cBetaScale *= 1.27 / gaugeScale;
            } else {
                cBetaScale *= perf.active
                    ? lerp(1.38, 1.24 + 0.18 * lowString, instT) * std::sqrt(gaugeScale)
                    : lerp(celloZScale, vlnZScale, instT);
            }

            // Register-dependent Guettler startup time constant & thermal rosin cooling rate:
            const double lowPitchT = std::clamp((330.0 - hz) / (330.0 - 65.406), 0.0, 1.0);
            const double startTau  = std::clamp(0.026 + 0.056 * lowPitchT + 0.018 * (1.0 - instT), 0.024, 0.105);
            // The hair is already travelling on a slurred crossing. Limit the
            // pre-Helmholtz disturbance to a few cycles of the new string.
            const double catchTime = perf.soloCello ? std::clamp(4.5 / hz, 0.022, 0.062) : startTau;
            startupDecay = std::exp(-1.0 / (catchTime * sampleRate));
            const double coolTau   = std::clamp(0.0018 + 0.0026 * lowPitchT + 0.0010 * (1.0 - instT), 0.0015, 0.0060);
            coolAlpha = std::exp(-1.0 / (coolTau * sampleRate));
            const double revSec = lerp(0.018, 0.011, instT);
            bowRevRate = 2.0 / std::max(8.0, revSec * sampleRate);

            // Cremer/Woodhouse force-dependent Helmholtz corner sharpness (bounded strictly within Period-T stability window!):
            //   In-loop cutoffs remain strictly above the Period-T Schelleng stability floors (identical at mf=0.50),
            //   while softer pp/sul-tasto gently rounds the corner and forte opens upper harmonics cleanly!
            const double cornerBright = std::clamp((0.86 + 0.28 * dynF) * (1.0 - 0.18 * tastoT) / std::sqrt(hairComp), 0.72, 1.28);

            // 1. Pitch-relative in-loop bridge reflection lowpass (preserves wolf-note B1+ & Violin/Cello/Pont Period-T lock!)
            //    At 1x OS (48 kHz), band-limit upper ceiling on near-bridge Sul Ponticello to suppress HF foldback aliasing!
            const double srLoopCeil = (sampleRate < 64000.0 && pontT > 0.25) ? (0.24 * sampleRate) : (0.44 * sampleRate);
            const double loLoop = std::min(2200.0, srLoopCeil);
            const double pontBright = std::clamp((0.14 - cBeta) * 5.2, -0.25, 0.72);
            const double minLoopLp = lerp(3400.0, 4800.0, instT) * (1.0 + 0.40 * pontT);
            const double pitchTrackLp = hz * (9.5 + 12.5 * tone + pontBright * 7.0);
            const double brLpHz = std::clamp(std::max(minLoopLp, pitchTrackLp) * (1.18 - 0.42 * damping - 0.10 * fingerDamp),
                                             loLoop, srLoopCeil);
            cBridgeAlpha = std::exp(-kTwoPi * brLpHz / sampleRate);

            // Finite horsehair ribbon width corner-rounding LPF (exact stability floor preserved at mf, dynamic with force!)
            const double srHairCeil = (sampleRate < 64000.0 && pontT > 0.25) ? (0.22 * sampleRate) : (0.44 * sampleRate);
            const double loHair = std::min(2800.0, srHairCeil);
            const double ribbonMaxHz = lerp(7600.0, 10800.0, instT) * (0.80 + 0.34 * tone + 0.24 * pontT) * cornerBright;
            const double ribbonMinHz = std::max(lerp(4200.0, 6000.0, instT) * (1.0 + 0.26 * pontT) * std::max(0.84, cornerBright),
                                                hz * 4.2);
            const double hairCut = std::clamp(std::max(ribbonMinHz, std::min(ribbonMaxHz, hz * (13.0 + 9.0 * tone + 5.0 * pontT) * cornerBright)),
                                              loHair, srHairCeil);
            cBowHairAlpha = std::exp(-kTwoPi * hairCut / sampleRate);

            // SR-invariant 1st-order allpass wound-string stiffness dispersion (|H|=1, exact f0 phase-delay compensated!)
            const double targetB = lerp((perf.soloCello ? 2.8e-6 : 1.6e-6) * (0.45 + 0.55 * celloLow),
                                        0.9e-6 * (0.55 + 0.45 * lowString), instT) * (0.80 + 0.20 * gaugeScale);
            const double fsOverF0 = sampleRate / hz;
            const double cDisp = (3.0 * targetB / (2.0 * kPi * kPi)) * fsOverF0 * fsOverF0 * fsOverF0;
            const double yMax = std::max(1.0, 0.05 * fsOverF0);
            double yDisp = std::cbrt(std::max(0.0, cDisp) + 1.0);
            for (int iter = 0; iter < 3; ++iter) {
                const double fVal = yDisp * yDisp * yDisp - yDisp - cDisp;
                const double dfVal = std::max(1.0, 3.0 * yDisp * yDisp - 1.0);
                yDisp = std::max(1.0, yDisp - fVal / dfVal);
            }
            yDisp = std::clamp(yDisp, 1.0, yMax);
            cDispAp = (1.0 - yDisp) / (1.0 + yDisp);

            const double w0 = kTwoPi * hz / sampleRate;
            const double brLpDelay   = onePolePhaseDelaySamples(cBridgeAlpha, w0);
            const double hairLpDelay = onePolePhaseDelaySamples(cBowHairAlpha, w0);
            const double dispApDelay = allpassPhaseDelaySamples(cDispAp, w0);
            cBridgeFixed = 1.0 + hairLpDelay + brLpDelay;
            cNutFixed    = 1.0 + hairLpDelay + dispApDelay;

            // Bridge reflection gain compensated for exact loop LPF magnitude at f0 (strictly passive <= 0.992)
            const double magBr = (1.0 - cBridgeAlpha)
                / std::sqrt(std::max(1.0e-12, 1.0 - 2.0 * cBridgeAlpha * std::cos(w0) + cBridgeAlpha * cBridgeAlpha));
            const double magHair = (1.0 - cBowHairAlpha)
                / std::sqrt(std::max(1.0e-12, 1.0 - 2.0 * cBowHairAlpha * std::cos(w0) + cBowHairAlpha * cBowHairAlpha));
            const double magLoop = magBr * magHair * magHair;
            const double baseRefl = (bowEnv > 0.02)
                ? (0.975 - 0.044 * damping)
                : (0.958 - 0.15 * damping + 0.012 * (1.0 - fingerDamp));
            const double reflection = perf.soloCello && bowEnv <= 0.02
                ? 0.990 - 0.028 * damping - 0.045 * fingerDamp : baseRefl;
            cBridgeRefl = std::clamp(reflection / std::max(magLoop, 0.70), 0.70, 0.992);

            // 2. Pitch-Independent 8-Band Luthier Wooden Modal Corpus + Dynamic-Aware woodBodyLp
            // Force-coupled wooden radiation bandwidth: soft pp is warm/velvety, forte opens natural spruce/maple air!
            const double bodyLpBase = lerp(6200.0, 7800.0, instT);
            const double bodyLpHi = std::min(11500.0, 0.44 * sampleRate);
            // String motion has a minimum stable drive. As the player backs
            // off below that point, let the radiated sound keep softening.
            const double soft = std::max(0.0, 1.0 - support);
            const double bandwidth = bodyLpBase * (1.0 - (perf.soloCello ? 0.48 : 0.52 + 0.28 * lowString) * soft);
            const double bodyLpHz = std::clamp(
                bandwidth * (0.46 + 0.68 * dynF + 0.28 * tone + 0.38 * pontT) * (1.0 - 0.36 * tastoT),
                std::min(1600.0, bodyLpHi), bodyLpHi);
            woodBodyLp.setParams(bodyLpHz, 0.65, sampleRate);
            const double bpHi = 0.40 * sampleRate;
            // Air and plate modes stay fixed as the player moves the bow. Redistribute
            // excitation between them instead of sliding the bridge hill with beta.
            // Cello reserves more modes for the low plates and the first few partials
            // of the wound strings. The violin has two distinct bridge resonances.
            const double chest = (1.0 - 0.72 * pontT) * (1.0 + 0.14 * tastoT);
            // The wound string rolls off upper partials strongly under a light
            // bow. As the corner sharpens it couples more of the bridge force
            // into the higher bending modes. Account for the performer's extra
            // static load so a heavier string isn't permanently at forte.
            const double load = perf.active ? dynF * lerp(0.56, 0.72, instT) : dynF;
            const double edge = std::clamp(0.22 + 1.55 * load + 0.45 * (tone - 0.60), 0.40, 1.48);
            const double hill = edge * (1.0 + 0.70 * pontT) * (1.0 - 0.40 * tastoT);
            corpusGain = {
                lerp(0.48, 0.80, instT) * chest,
                lerp(0.66, 0.77, instT) * chest,
                lerp(0.69, 0.79, instT) * chest,
                lerp(0.62, 0.86, instT) * chest,
                lerp(0.73, 0.48, instT) * edge,
                lerp(0.76, 1.16, instT) * hill,
                lerp(0.66, 0.88, instT) * hill,
                lerp(0.37, 0.24, instT) * hill
            };

            // String-dependent bridge coupling. The treble side bears more
            // directly on the soundpost. Reduce low plate motion and feed
            // the upper plate and bridge modes without moving their poles.
            if (perf.normalViolin) {
                const double treble = std::clamp((1.12 - gaugeScale) / 0.30, 0.0, 1.0);
                // A short stopped string puts its first overtones into the
                // bridge hill. Ease that coupling as the speaking length falls.
                const double high = std::clamp((hz - 740.0) / 210.0, 0.0, 1.0);
                // A light bow favours the low plates over the bridge hill.
                const double shade = std::clamp((0.88 - load) * 1.5, 0.0, 1.0);
                const double bite = (1.0 - 0.18 * shade) * (1.0 - 0.10 * lowString - 0.65 * soft);
                // The first overtones on the D and A strings should recede
                // with bow support, leaving a rounder pianissimo.
                const double light = std::clamp(1.65 * soft + 0.11 * shade, 0.0, 1.0);
                const double roundness = light * std::clamp((690.0 - hz) / 140.0, 0.0, 1.0);
                corpusGain[0] *= 0.21 + 0.15 * roundness;
                corpusGain[1] *= 0.12 + 0.08 * wound + 0.10 * lowString + 0.14 * roundness;
                corpusGain[2] *= 0.31 + 0.12 * shade + 0.12 * lowString + 0.22 * roundness;
                corpusGain[3] *= 0.68 + 0.15 * shade + 0.06 * lowString - 0.44 * roundness;
                corpusGain[4] *= 1.16 + 0.06 * treble - 0.69 * roundness;
                corpusGain[5] *= bite * (0.78 + 0.49 * treble) * (1.0 - 0.39 * high);
                corpusGain[6] *= bite * (1.15 + 0.19 * treble) * (1.0 - 0.42 * high);
                const double upper = std::clamp((hz - 920.0) / 340.0, 0.0, 1.0);
                corpusGain[7] *= (1.0 - 0.25 * shade) * (1.68 + 0.30 * shade - 0.38 * upper - 0.18 * lowString - 1.17 * soft);
            }
            if (perf.soloCello) {
                // Relative bridge coupling for C, G, D and A. Signed modal
                // gains allow cancellation without feeding back into the string.
                static constexpr double coupling[4][kCorpusBands] = {
                    { -0.13, 0.76, -0.11, 1.86, -1.13, 1.54, 0.42, 0.02 },
                    { 1.33, 0.14, -0.21, 1.79, -1.72, 1.63, 0.24, 0.96 },
                    { 0.88, 0.34, -0.16, 1.25, -0.56, 1.26, 0.20, 0.96 },
                    { 0.93, 2.25, -0.20, 1.04, -1.26, 0.67, 0.22, 0.74 }
                };
                const int index = std::clamp(perf.stringIndex, 0, 3);
                const auto& g = coupling[index];
                // Shift energy towards the upper plates on the treble side.
                const double high = index >= 2 ? std::clamp((hz - 183.0) / 40.0, 0.0, 1.0) : 0.0;
                corpusGain = {
                    (g[0] + 0.42 * high) * chest, (g[1] + 1.33 * high) * chest,
                    (g[2] - 0.14 * high) * chest, (g[3] - 0.82 * high) * chest,
                    (g[4] - 0.31 * high) * edge, (g[5] + 0.87 * high) * hill,
                    (g[6] + 0.96 * high) * hill, (g[7] + 1.29 * high) * hill
                };
                // On the inner strings let a supported, slow stroke sing
                // through the low plates. Drive the hill with a firmer
                // contact and keep the upper pair clear on a double stop.
                const double shade = std::clamp(0.86 * soft + 1.35 * (cBeta - 0.115), 0.0, 0.68);
                const double core = index == 2 ? (1.0 - high) * (1.0 - shared) : 0.0;
                corpusGain[1] *= 1.0 + 0.20 * core;
                corpusGain[4] *= 1.0 - 0.30 * core - 0.17 * shade;
                corpusGain[5] *= 1.0 - 0.22 * core - 0.32 * shade;
                corpusGain[6] *= 1.0 + 0.35 * high - 0.36 * shade;
                corpusGain[7] *= 1.0 - 0.27 * core + 0.85 * shared - 0.21 * shade;
            }
            const double bodyStrength = safeExBodyGain;
            const double qScale = safeExBodyQ;
            cBodyMix     = std::clamp(0.48 + 0.38 * bodyStrength, 0.26, 1.38);
            cDirectMix   = lerp(0.34, 0.44, instT) * (1.0 + 0.18 * pontT);
            if (perf.normalViolin) {
                cDirectMix *= 0.42;
                cBodyMix *= 1.08;
            }
            if (perf.soloCello) {
                cDirectMix *= 0.471 - 0.16 * soft;
                cBodyMix *= 1.04;
            }
            cTorsRadMix  = lerp(0.095, 0.070, instT) * (1.0 + 0.75 * pontT);
            cLongitMix   = lerp(0.038, 0.030, instT) * (1.0 + 1.35 * pontT);
            cPontEdgeMix = 0.38 * pontT * (0.65 + 0.35 * tone);
            cBridgeEdgeMix = perf.soloCello ? 3.27 - 1.02 * soft + 0.77 * shared : perf.normalViolin ? 0.96 - 0.31 * lowString - 0.39 * soft : 0.0;

            // Only the radiation LP tracks force on every control tick. Avoid
            // recalculating the other poles for a moving finger or a swell.
            using Body = BodyRadiation::Type;
            const auto bank = perf.soloCello ? Body::Cello : perf.normalViolin ? Body::Violin : Body::Off;
            const bool resized = instT != corpusSize || radiation.active != bank;
            const bool moved = resized || pontT != corpusPont;
            if (moved) {
                // Torsional wave HF damping cutoff
                const double torsHi = 0.40 * sampleRate;
                const double torsCut = std::clamp(lerp(2000.0, 3700.0, instT) * (1.0 + 0.25 * pontT), std::min(1400.0, torsHi), torsHi);
                cTorsAlpha = std::exp(-kTwoPi * torsCut / sampleRate);
                longitHp.setParams(std::clamp(lerp(1400.0, 2400.0, instT) * (1.0 + 0.25 * pontT), std::min(600.0, bpHi), bpHi), 0.707, sampleRate);
                corpusPont = pontT;
            }
            if (moved || safeExHpfRatio != corpusHpfRatio) {
                const double bodyHpHz = std::clamp(lerp(56.0, 175.0, instT) * (0.64 + 0.36 * safeExHpfRatio) * (1.0 + 0.65 * pontT),
                                                   35.0, 0.30 * sampleRate);
                bridgeRadHp.setParams(bodyHpHz, 0.72, sampleRate);
                corpusHpfRatio = safeExHpfRatio;
            }
            if (resized || stochColor != corpusColor) {
                rosinBiteBp.setParams(std::clamp(lerp(1850.0, 3050.0, instT) * stochColor, std::min(600.0, bpHi), bpHi), 1.8, sampleRate);
                corpusColor = stochColor;
            }
            const double loadZ = perf.soloCello && calibrated ? impedance : 0.0;
            if (resized || loadZ != bridgeLoadZ || qScale != corpusQ || bodyStrength != corpusStrength) {
                // Zhang & Woodhouse (2014), Table II, player-held cello.
                // Fit only the dominant mechanical mode. For Y = Ypeak BP,
                // R=(ZY-1)/(ZY+1) = -1 + 2g/(1+g) BP(Q/(1+g)).
                // Radiation gain, mic position and radiation Q are independent.
                constexpr double peakMobility = 0.05623413251903491; // -25 dB re 1 m/s/N
                const double wolfHz = loadZ > 0.0 ? 175.1 : lerp(182.0, 558.0, instT);
                const double wolfQ = loadZ > 0.0 ? 13.4 : lerp(13.5, 16.0, instT) * (0.75 + 0.25 * qScale);
                const double g = loadZ > 0.0 ? peakMobility * loadZ : 0.008 * bodyStrength;
                bridgeLoadZ = loadZ;
                woodAdmitBp.setParams(wolfHz, wolfQ / (1.0 + g), sampleRate);
                cBridgeMobilityMix = 2.0 * g / (1.0 + g);
                corpusStrength = bodyStrength;
            }
            if (resized || qScale != corpusQ) {
                constexpr std::array<double, kCorpusBands> celloModes = { 102, 177, 221, 285, 352, 547, 1045, 1943 };
                constexpr std::array<double, kCorpusBands> celloQ = { 6.2, 4.5, 6.1, 6.9, 4.7, 2.2, 4.3, 1.8 };
                // Violin Q values are calibrated at the factory setting of 0.78.
                const double scale = 0.68 + 0.32 * qScale;
                radiation.configure(bank, sampleRate, bank == Body::Violin ? scale / (0.68 + 0.32 * 0.78) : scale);
                const bool celloCorpus = bank == Body::Cello;
                constexpr std::array<double, kCorpusBands> fCello  = { 96, 146, 182, 248, 382, 548, 960, 1940 };
                constexpr std::array<double, kCorpusBands> fViolin = { 282, 455, 552, 731, 1120, 2280, 2870, 4480 };
                constexpr std::array<double, kCorpusBands> qCello  = { 5.2, 5.0, 7.5, 5.8, 4.0, 4.8, 4.2, 3.8 };
                constexpr std::array<double, kCorpusBands> qViolin = { 6.0, 6.8, 8.2, 4.3, 4.8, 4.2, 5.2, 2.8 };
                for (size_t i = 0; i < corpusEq.size(); ++i) {
                    const double fc = std::min(lerp(celloCorpus ? celloModes[i] : fCello[i], fViolin[i], instT), 0.42 * sampleRate);
                    const double q = lerp(celloCorpus ? celloQ[i] : qCello[i], qViolin[i], instT) * (0.68 + 0.32 * qScale);
                    corpusEq[i].setParams(fc, q, sampleRate);
                }
                corpusSize = instT;
                corpusQ = qScale;
            }
        }
        --coeffCountdown;

        // Per-sample delay update with exact independent branch budgeting & strictly forward-time causal slew!
        // Thermal release delays the travelling corner. On a short string
        // this lag scales with the period. Shortening every round trip by
        // 75 us would sharpen a stopped C5 by roughly 40 cents. Sharing
        // the load on a double stop also shortens the lag.
        const double freePeriod = sampleRate / hz;
        const double contactLag = thermal
            ? std::min(sampleRate * 0.000075, freePeriod * (0.0157 - 0.003 * shared))
            : 0.0;
        const double period = freePeriod - contactLag;
        const double maxBridgeD = static_cast<double>(bridgeDelay.mask - 6u);
        const double maxNutD    = static_cast<double>(nutDelay.mask - 6u);
        const double totalNet   = std::max(3.0, period - cBridgeFixed - cNutFixed);
        const double hiBridgeD  = std::max(1.5, std::min(maxBridgeD, totalNet - 1.5));
        const double targetBridgeD = std::clamp(period * cBeta - cBridgeFixed, 1.5, hiBridgeD);
        const double targetNutD    = std::clamp(totalNet - targetBridgeD, 1.5, maxNutD);
        // Torsional waves propagate ~3.57x faster than transverse waves (incommensurate ratio)
        // Each read already contributes one sample. Compensate the lowpass
        // group delay at DC independently at the two terminations.
        const double torsPeriod = period * 0.2801;
        const double torsFixed = 1.0 / (1.0 - cTorsAlpha);
        const double maxTors = static_cast<double>(torsDelay.mask - 6u);
        const double targetTorsD = perf.soloCello
            ? std::clamp(torsPeriod * cBeta - torsFixed, 1.5, maxTors)
            : std::clamp(torsPeriod - 1.0, 1.5, maxTors);
        const double targetTorsNutD = std::clamp(torsPeriod * (1.0 - cBeta) - torsFixed, 1.5, maxTors);
        if (!delayInitDone) {
            cBridgeD = targetBridgeD;
            cNutD    = targetNutD;
            cTorsD   = targetTorsD;
            cTorsNutD = targetTorsNutD;
            delayInitDone = true;
        } else if (pendingXdlSwitch) {
            cBridgeD = targetBridgeD;
            cNutD    = targetNutD;
            cTorsD   = targetTorsD;
            cTorsNutD = targetTorsNutD;
            nutXdl.switchTo(cNutD);
            bridgeXdl.switchTo(cBridgeD);
            torsXdl.switchTo(cTorsD);
            torsNutXdl.switchTo(cTorsNutD);
            pendingXdlSwitch = false;
        } else {
            // Strictly forward-time causal delay slew (|dD/dn| <= 0.70 < 1.0 samples/sample):
            // Clamp against physical delay-buffer capacity (maxBridgeD/maxNutD) rather than transient hiBridgeD
            // so rapid pitch shrinkage never bypasses the 0.70 slew limit!
            constexpr double kMaxDelaySlew = 0.70;
            cTorsNutD += std::clamp(targetTorsNutD - cTorsNutD, -kMaxDelaySlew, kMaxDelaySlew);
            const double dBr = std::clamp(targetBridgeD - cBridgeD, -kMaxDelaySlew, kMaxDelaySlew);
            const double dNu = std::clamp(targetNutD - cNutD,       -kMaxDelaySlew, kMaxDelaySlew);
            const double dTo = std::clamp(targetTorsD - cTorsD,     -kMaxDelaySlew, kMaxDelaySlew);
            cBridgeD = std::clamp(cBridgeD + dBr, 1.5, maxBridgeD);
            cNutD    = std::clamp(cNutD + dNu,    1.5, maxNutD);
            cTorsD   = std::clamp(cTorsD + dTo,   1.5, maxTors);
        }
        fingerDampEnv = flushDenormal(fingerDampEnv * fingerDampDecay);
        startupEnv    = flushDenormal(startupEnv * startupDecay);
        turnCatchEnv  = flushDenormal(turnCatchEnv * turnCatchDecay);
        if (startupEnv < 1.0e-5) startupEnv = 0.0;
        if (turnCatchEnv < 1.0e-5) turnCatchEnv = 0.0;

        // 1. Incoming transverse (with passive wound-string dispersion) & torsional waves + B1+ bridge admittance
        //    Open strings (fingerDamp == 0) reflect with brighter, higher nut Q than stopped strings!
        const double nutReflGain = std::clamp(0.9968 - 0.055 * fingerDampEnv - 0.015 * fingerDamp - 0.018 * harmNode,
                                              0.90, 0.9975);
        const double nutRaw = -nutReflGain * nutXdl.read(nutDelay, cNutD);
        const double nutRefl = flushDenormal(cDispAp * nutRaw + dispApX - cDispAp * dispApY);
        dispApX = flushDenormal(nutRaw);
        dispApY = nutRefl;

        const double brRaw = bridgeXdl.read(bridgeDelay, cBridgeD);
        prevBridgeLp = bridgeLpState;
        bridgeLpState = flushDenormal(cBridgeAlpha * bridgeLpState + (1.0 - cBridgeAlpha) * brRaw);
        const double yWood = woodAdmitBp.processBandpass(bridgeLpState) * woodAdmitBp.k;
        const double bridgeRefl = cBridgeRefl * (cBridgeMobilityMix * yWood - bridgeLpState);

        const double torsRaw = torsXdl.read(torsDelay, cTorsD);
        torsLpState = flushDenormal(cTorsAlpha * torsLpState + (1.0 - cTorsAlpha) * torsRaw);
        const double torsFromBridge = -0.46 * torsLpState;
        double torsFromNut = 0.0;
        if (perf.soloCello) {
            const double nutWave = torsNutXdl.read(torsNutDelay, cTorsNutD);
            torsNutLpState = flushDenormal(cTorsAlpha * torsNutLpState + (1.0 - cTorsAlpha) * nutWave);
            torsFromNut = -(0.46 - 0.20 * fingerDamp) * torsNutLpState;
        }
        const double vTorsIn = torsFromBridge + torsFromNut;

        // 2. Transverse string velocity & surface velocity (transverse + torsional) at bow contact
        const double stringVel  = nutRefl + bridgeRefl;
        const double surfaceVel = stringVel + vTorsIn;
        lastVel = stringVel;

        // 3. Bow kinematics: either v2 finite physical BowState OR legacy Guettler bow-acceleration model
        const double rosin = safeExRosin;
        const double preHelm = startupEnv * startupEnv;
        const double pontLight = cPontT * std::clamp((0.42 - effForce) / 0.22, 0.0, 1.0);
        double absDir = 1.0;
        double turnForceRelief = 1.0;
        double armForceMod = 1.0;
        double vBowTarget = 0.0;
        const double velocityScale = perf.active
            ? (perf.normalViolin ? 0.39 : (perf.soloCello ? 0.37 : 0.25 + 0.045 * cInstT)) : 1.0;

        if (perf.active) {
            // Direct physical kinematics from finite 0.60 m BowPerformer:
            // Normalize to the waveguide velocity headroom. The low-beta slip
            // pulse is roughly v_b / beta. Limit fast wrist strokes smoothly
            // before that pulse saturates the travelling-wave rails.
            const double safeVelMps = std::isfinite(perf.bowVelocityMps) ? perf.bowVelocityMps : 0.0;
            const double drive = std::clamp(safeVelMps, -1.8, 1.8) * velocityScale;
            const double headroom = 1.35 * cBeta;
            vBowTarget = drive * headroom / std::sqrt(headroom * headroom + drive * drive);
            const double prevBowVel = bowVelState;
            // Fast 1.5 ms mechanical contact tracking (inertia is already modeled by BowPerformer's MotorState!)
            bowVelState = flushDenormal(perfVelSmoothAlpha * bowVelState + (1.0 - perfVelSmoothAlpha) * vBowTarget);
            const double instAccel = std::min(2.5, std::abs(bowVelState - prevBowVel) * sampleRate * 0.018);
            bowAccelState = flushDenormal(std::max(instAccel, bowAccelState * bowAccelDecay));
            // Detect physical bow-direction zero crossing -> cool rosin & activate brief turnaround sensitivity
            if ((prevBowVel > 0.004 && bowVelState <= 0.004) || (prevBowVel < -0.004 && bowVelState >= -0.004)) {
                turnCatchEnv = std::max(turnCatchEnv, 0.85);
                if (!thermal) rosinTemp *= 0.40;
            }
            if (!thermal && bowEnv > 1.0e-4 && std::isfinite(perf.rosinTempHint) && perf.rosinTempHint >= 0.0) {
                // Exact SR-invariant thermal blend (tau = 8 ms across all sample rates!)
                const double hint = std::clamp(perf.rosinTempHint, 0.0, 1.0);
                rosinTemp = flushDenormal(rosinTemp + rosinHintAlpha * (hint - rosinTemp));
            }
            absDir = std::clamp(std::abs(bowVelState) / 0.045, 0.0, 1.0);
            turnForceRelief = 1.0;
            armForceMod = 1.0;
        } else {
            // Integrate the legacy stroke across the usable bow [0.045, 0.555] m.
            // Glide asymptotically into the end margin on long holds so sustained notes
            // never trigger an uncommanded mid-note bow reversal or second attack;
            // explicit note-to-note reversals still turn via triggerBowReversal().
            constexpr double kLoPos = 0.045;
            constexpr double kHiPos = 0.555;
            constexpr double kEndTaper = 0.08;
            const double dStroke = bowVelState / (0.43 * sampleRate);
            if (dStroke > 0.0) {
                if (strokePosition < kHiPos) {
                    const double rem = kHiPos - strokePosition;
                    if (rem >= kEndTaper) {
                        strokePosition += dStroke;
                        if (strokePosition > kHiPos - kEndTaper) {
                            const double over = strokePosition - (kHiPos - kEndTaper);
                            strokePosition = kHiPos - kEndTaper * std::exp(-over / kEndTaper);
                        }
                    } else {
                        strokePosition = kHiPos - rem * std::exp(-dStroke / kEndTaper);
                    }
                }
            } else if (dStroke < 0.0) {
                if (strokePosition > kLoPos) {
                    const double rem = strokePosition - kLoPos;
                    if (rem >= kEndTaper) {
                        strokePosition += dStroke;
                        if (strokePosition < kLoPos + kEndTaper) {
                            const double over = (kLoPos + kEndTaper) - strokePosition;
                            strokePosition = kLoPos + kEndTaper * std::exp(-over / kEndTaper);
                        }
                    } else {
                        strokePosition = kLoPos + rem * std::exp(dStroke / kEndTaper);
                    }
                }
            }
            strokePosition = std::clamp(strokePosition, 0.0, 0.60);
            if (bowDirSmooth < bowDirTarget) bowDirSmooth = std::min(bowDirTarget, bowDirSmooth + bowRevRate);
            else if (bowDirSmooth > bowDirTarget) bowDirSmooth = std::max(bowDirTarget, bowDirSmooth - bowRevRate);
            absDir = std::abs(bowDirSmooth);
            const double bowTurnShape = absDir == 1.0 ? bowDirSmooth : std::sin(0.5 * kPi * bowDirSmooth);
            turnForceRelief = 0.78 + 0.22 * absDir + 0.22 * turnCatchEnv * absDir;

            const double instabScale = 1.0 + 0.70 * cPontT + 1.15 * pontLight;
            const double armGate = 1.0 - 0.75 * preHelm;
            armForceMod = std::clamp(1.0 + armGate * (0.042 * armForceSlow + 0.028 * armForceMed) * instabScale,
                                     0.84, 1.22);
            const double armVelMod = std::clamp(1.0 + (0.028 * armForceSlow + 0.022 * armVelFast) * instabScale,
                                                0.88, 1.14);

            const double vRamp = bowEnv * (1.0 - 0.58 * bowCatchEnv - 0.22 * preHelm);
            const double armReach = (strokePosition - 0.30) / 0.30;
            const double strokeArch = 1.045 - 0.20 * armReach * armReach;
            vBowTarget = strokeArch * (0.048 + 0.195 * effForce) * std::max(0.0, vRamp) * bowTurnShape * bowDrift * armVelMod;
            const double prevBowVel = bowVelState;
            bowVelState = flushDenormal(bowVelSmoothAlpha * bowVelState + (1.0 - bowVelSmoothAlpha) * vBowTarget);
            const double instAccel = std::min(2.5, std::abs(bowVelState - prevBowVel) * sampleRate * 0.018);
            bowAccelState = flushDenormal(std::max(instAccel, bowAccelState * bowAccelDecay));
        }

        const double instabScale = 1.0 + 0.70 * cPontT + 1.15 * pontLight + 0.65 * cPontT * turnCatchEnv;

        // Bandlimited horsehair rosin asperity + Poisson PhISEM rosin micro-fractures
        const double vRelEst = std::abs(bowVelState - surfaceVel);
        double fracture = 0.0;
        double ribbonNoise = 0.0;
        if (bowEnv > 1.0e-4) {
            const double aspWhite = phisemRng.nextBipolar();
            hairAsperity = flushDenormal(hairAspAlpha * hairAsperity + hairAspGain * aspWhite);

            const double rosinLambda = (420.0 + 2150.0 * std::clamp(vRelEst, 0.0, 1.6) * (0.48 + 0.82 * effForce))
                                       * (0.35 + 0.65 * rosin) * (1.0 + 1.25 * preHelm + 0.65 * turnCatchEnv);
            const double pEv = std::min(0.45, rosinLambda / sampleRate);
            const double strength = 0.30 + 0.70 * std::min(1.0, vRelEst * 2.2);
            // The string feels individual grains. At the microphone many
            // hairs contribute independently. Match the second moment of
            // the impact train without radiating full-scale single samples.
            if (perf.normalViolin || perf.soloCello)
                ribbonNoise = aspWhite * strength * std::sqrt(pEv);
            if (phisemRng.nextUnipolar() < pEv) {
                fracture = phisemRng.nextBipolar() * strength;
                rosinGrain += fracture;
            }
        } else {
            hairAsperity = flushDenormal(hairAspAlpha * hairAsperity);
        }
        rosinGrain = flushDenormal(rosinGrain * rosinGrainDecay);

        // A reversing bow disturbs the corner when the hair catches again.
        // Let those irregularities subside as the travelling wave settles.
        const double catchAmount = perf.soloCello
            ? std::min(1.0, startupEnv + 0.90 * turnCatchEnv + bowCatchEnv) : perf.normalViolin
            ? std::min(1.0, startupEnv + 1.55 * turnCatchEnv + bowCatchEnv) : 0.0;
        // The wound strings already radiate more of the transient through
        // the body. Too much extra grain rings on after the bow has settled.
        const double jitterGain = perf.soloCello ? 0.25
            : perf.normalViolin ? 0.07 + (0.60 - 0.21 * wound) * catchAmount : 1.0;
        const double rosinMicro = (pinkNoise * (0.008 + 0.012 * effForce)
                                   + rosinGrain * (0.0068 + 0.0100 * effForce)
                                   + hairAsperity * (0.0052 + 0.0065 * effForce))
                                  * rosin * (1.0 + 0.95 * preHelm + 0.55 * turnCatchEnv + 0.75 * pontLight);
        const double vBow = bowVelState + jitterGain * rosinMicro * bowEnv;

        // 4. Thermal yield for solo cello, Stribeck curve for legacy voices.
        const double deltaV = vBow - surfaceVel;
        const double bowTouch = perf.active
            ? std::clamp(bowEnv, 0.0, 1.0)
            : std::clamp(bowEnv * 8.5, 0.0, 1.0);
        // Admittance split: Z_trans / Z_tors = kappa (slightly lighter near bridge for sul ponticello fragility)
        const double kappa = 0.14 - 0.035 * cPontT;
        const double invK  = 1.0 / (1.0 + kappa);
        const double contactZ = 2.0 * (calibrated ? impedance : 1.0) * invK;
        double rho;
        const double normal = safeParam(perf.normalForceN, 0.0, 2.5, 0.0);
        if (thermal) {
            // Load line at the previous sample's temperature. Stick if the
            // required tangential force is below yield, slide at yield otherwise.
            const double demand = contactZ * std::abs(deltaV) / velocityScale;
            // Preserve the grip and offset controls as bounded changes in
            // yield strength around the nominal 4.8 slope, zero offset.
            const double grip = std::clamp(1.0 + 0.045 * (4.8 - safeExSlope) - safeExOffset, 0.6, 1.4);
            const double limit = normal * contactHeat.coefficient() * grip * bowTouch;
            rho = std::min(1.0, limit / std::max(1.0e-12, demand));
        } else {
            const double startupPreload = 1.0 + (0.24 + 0.54 * bowAttackVel) * bowCatchEnv
                                              + 0.28 * bowAttackVel * preHelm * (1.0 - 0.45 * cInstT);
            const double preload = startupPreload * turnForceRelief * armForceMod
                                   * (perf.active ? std::clamp(0.49 + 0.85 * effForce, 0.25, 1.32) : 1.0);

            // Zero-mean centered static-vs-kinetic hysteresis + thermal rosin softening:
            // Sul ponticello during bow turnaround exhibits heightened stick-slip regime variation!
            const double pontTurnRegime = cPontT * (0.45 * turnCatchEnv + 0.30 * (1.0 - absDir));
            const double hystMod = 1.0 - 0.15 * (stickState - 0.55)
                                   + (0.14 + 0.18 * cPontT + 0.22 * pontTurnRegime) * (rosinTemp - 0.35);
            const double aspSlopeMod = 1.0 + (0.068 * hairAsperity + 0.040 * rosinGrain) * (0.45 + 0.55 * rosin) * instabScale;
            const double preHelmRauc = 1.0 + (preHelm + 0.60 * pontTurnRegime) * (0.20 + 0.18 * (1.0 - cInstT))
                                             * (0.55 * hairAsperity + 0.45 * rosinGrain);
            const double pontFragile = 1.0 + 2.15 * pontLight + 0.85 * pontTurnRegime;

            const double baseSlope = (safeExSlope * 0.545 * std::sqrt(hairComp)) / std::max(0.42, preload * cBetaScale);
            const double slope = std::clamp(baseSlope * hystMod * aspSlopeMod * preHelmRauc * pontFragile, 0.78, 15.0);

            const double dynOffset = std::clamp(safeExOffset
                                                + 0.016 * hairAsperity * rosin * instabScale
                                                + 0.055 * (preHelm + 0.55 * pontTurnRegime) * rosinGrain * (0.55 + 0.45 * rosin),
                                                -0.38, 0.38);

            const double d = std::abs(deltaV * slope + dynOffset) + 0.75;
            const double d2 = d * d;
            rho = std::clamp(1.0 / (d2 * d2), 0.01, 0.98) * bowTouch;
        }
        const double newVel = deltaV * rho;
        const double slipFrac = std::max(0.0, 1.0 - rho);
        if (thermal) {
            contactHeat.advance(normal, contactZ * newVel / velocityScale, (deltaV - newVel) / velocityScale);
            rosinTemp = std::min(1.0, contactHeat.rise / 45.0);
        } else {
            const double contactPower = (bowTouch > 1.0e-4 && effForce > 1.0e-4)
                ? std::min(1.4, slipFrac * std::abs(deltaV) * (3.6 + 2.4 * effForce) * bowTouch)
                : 0.0;
            if (contactPower > rosinTemp) {
                rosinTemp = flushDenormal(heatAlpha * rosinTemp + (1.0 - heatAlpha) * std::min(1.0, contactPower));
            } else {
                rosinTemp = flushDenormal(coolAlpha * rosinTemp + (1.0 - coolAlpha) * contactPower * 0.25);
            }
        }
        const double stTarget = std::clamp((rho - 0.18) / 0.68, 0.0, 1.0);
        const double stA = (stTarget > stickState) ? stickAlpha : slipAlpha;
        stickState = flushDenormal(stA * stickState + (1.0 - stA) * stTarget);
        prevRho = rho;

        const double newTrans = newVel * invK;
        const double newTors  = newVel * (kappa * invK);

        // Pre-Helmholtz rosin catch impulse inside the string junction
        const double catchWeight = (0.022 + 0.032 * effForce) * (1.0 + 0.55 * (1.0 - cInstT)) * (0.40 + 0.60 * rosin);
        const double catchSeed = (pinkNoise * 0.50 + rosinGrain * 0.50)
                                 * std::max(bowCatchEnv, 0.78 * preHelm + 0.55 * turnCatchEnv)
                                 * catchWeight * bowTouch;

        // 5. Scatter total waves first, THEN apply bow-hair corner rounding (zero HF sticking leak!)
        const double rawToNut    = bridgeRefl + newTrans + catchSeed + sympSignal * 0.04;
        const double rawToBridge = nutRefl    + newTrans + catchSeed * 0.55;
        bowHairNutLp    = flushDenormal(cBowHairAlpha * bowHairNutLp    + (1.0 - cBowHairAlpha) * rawToNut);
        bowHairBridgeLp = flushDenormal(cBowHairAlpha * bowHairBridgeLp + (1.0 - cBowHairAlpha) * rawToBridge);

        nutDelay.write(paspSoftClamp(bowHairNutLp, 1.15, 0.85));
        bridgeDelay.write(paspSoftClamp(bowHairBridgeLp, 1.15, 0.85));
        // The opposite return passes through the contact. The same velocity
        // increment is launched in both directions, as for the transverse wave.
        torsDelay.write(paspSoftClamp((perf.soloCello ? torsFromNut : torsFromBridge) + newTors, 0.95, 0.75));
        if (perf.soloCello)
            torsNutDelay.write(paspSoftClamp(torsFromBridge + newTors, 0.95, 0.75));

        // 6. Bridge velocity + torsional/longitudinal & slip-coupled micro-air -> Pitch-Independent 8-Band Corpus
        const double slipRadiated = std::min(1.0, slipFrac * std::abs(deltaV) * 2.8);
        const double catchBite = (perf.soloCello ? 0.40 : 1.0) * (0.55 * preHelm + 0.45 * bowCatchEnv);
        const double biteEnv = (catchBite + 0.55 * turnCatchEnv)
                               * (0.45 + 0.55 * std::min(1.0, bowAccelState));
        // A moving ribbon sheds rosin even after the initial catch. Excite the
        // contact resonance with the high-frequency part of the fracture process,
        // weighted by actual slip and load. No sustained grain on a stationary bow.
        const double travel = std::min(1.0, 9.0 * std::abs(bowVelState));
        const double scrape = travel * (0.12 + 0.60 * slipRadiated + 0.28 * rosinTemp);
        // The arrival probability above scales as 1 / sampleRate. Scale the
        // input to preserve radiated noise density at 1x, 2x and 4x.
        const bool solo = perf.normalViolin || perf.soloCello;
        const double impulse = (solo ? ribbonNoise : fracture) * (sampleRate / 48000.0);
        const double grain = rosinBiteBp.processBandpass(0.35 * pinkNoise + rosinGrain
                            + (solo ? 1.25 : 2.6) * impulse) * rosinBiteBp.k;
        // The violin's upper bridge modes already amplify the grain. Retain
        // more texture in the wound register using the same blend as the body.
        // Full arm strokes can carry a longer scrape. At wrist speed the
        // next reversal comes before all the previous grain has decayed.
        // A hard crossing on a wound string already has a strong attack
        // in the bridge signal. Ease off both noise paths at this instant.
        const double woundAccent = wound * std::clamp((bowAttackVel - 0.55) / 0.36, 0.0, 1.0);
        const double catchNoise = (perf.quickStroke ? 0.83 - 0.58 * woundAccent : 1.55 - 0.80 * wound) * catchAmount;
        // On two strings, reduced force at each contact leaves more
        // audible slip between catches. Use the existing grain and ribbon.
        const double noiseGain = perf.soloCello ? (0.29 + 0.32 * catchAmount + 0.43 * shared) * (0.65 + 0.35 * support)
            : perf.normalViolin ? (0.076 + 0.56 * shared + catchNoise) * (0.50 + 0.50 * support) : 1.0;
        const double grainGain = perf.normalViolin ? 0.90 + 1.50 * wound : (perf.soloCello ? 1.08 : 1.0);
        const double rosinBite = (solo ? 0.82 : 1.0) * noiseGain * grain * bowEnv * rosin * stochGain * grainGain
                               * ((0.24 + 0.22 * effForce * bowAttackVel) * biteEnv
                                  + (0.075 + 0.085 * effForce) * scrape);
        const double hairAir = (pinkNoise * (0.005 + 0.007 * effForce) * (0.25 + 0.75 * slipRadiated)
                                + rosinGrain * (0.009 + 0.013 * effForce) * (0.35 + 0.65 * rosinTemp))
                               * rosin * bowEnv * noiseGain;

        const double torsBridge = torsLpState * cTorsRadMix;
        // Band-limit bridgeLpState before squaring (v^2 -> 2*f) so longitudinal doubling cannot alias past Nyquist!
        longitPreLp = flushDenormal(longitPreLpAlpha * longitPreLp + (1.0 - longitPreLpAlpha) * bridgeLpState);
        const double longitRaw  = longitPreLp * longitPreLp;
        const double longitSig  = longitHp.processHighpass(longitRaw) * cLongitMix;
        // Band-limited near-bridge acceleration edge (eliminates 1x OS HF foldback aliasing on Sul Ponticello E5!)
        prevPontEdgeLp = pontEdgeLp;
        pontEdgeLp = flushDenormal(pontEdgeLpAlpha * pontEdgeLp + (1.0 - pontEdgeLpAlpha) * bridgeLpState);
        const double brDeriv    = paspSoftClamp((pontEdgeLp - prevPontEdgeLp) * (sampleRate / 48000.0), 0.75, 0.45);
        const double pontEdge   = brDeriv * (cPontEdgeMix + cBridgeEdgeMix + 2.0 * catchAmount);

        // Let the first returning string waves excite the plates. A separate
        // pressure pulse here made a knock before the string began to speak.
        // The extra radiation decays over the existing few-cycle startup,
        // outside the feedback path. Keep the fingertip noise independent.
        double bridgeGain = 1.15;
        double contact = 0.0;
        if (perf.normalViolin) {
            bridgeGain *= 1.0 + 0.04 * startupEnv;
            contact = bowEnv * rosin * (0.14 * fingerDampEnv + 0.045 * biteEnv)
                * (pinkNoise + 0.26 * hairAsperity);
        } else if (perf.soloCello) {
            bridgeGain *= 1.0 + 0.60 * startupEnv;
            // The moving ribbon also excites the lower plates. Tie
            // this component to the same asperities that drive the
            // friction law. It falls away at a stationary turnaround.
            const double rub = travel * (0.20 + 0.20 * effForce + 0.60 * slipRadiated);
            const double rough = (0.018 + 0.087 * catchAmount + 0.039 * shared) * rub;
            contact = bowEnv * rosin * (
                (0.32 + 0.44 * bowAttackVel) * 0.14 * fingerDampEnv * (pinkNoise + 0.26 * hairAsperity)
                + rough * (0.20 * pinkNoise + hairAsperity));
        }
        double bridgeDrive = bridgeRadHp.processHighpass(
            bridgeLpState * bridgeGain + torsBridge + longitSig + pontEdge + hairAir + rosinBite + contact);
        pontLowLp = flushDenormal(pontLowAlpha * pontLowLp + (1.0 - pontLowAlpha) * bridgeDrive);
        if (cPontT > 1.0e-4) {
            const double brHigh = bridgeDrive - pontLowLp;
            const double tiltSig = brHigh * (1.45 + 0.28 * pontLight) + pontLowLp * (0.45 - 0.16 * pontLight);
            bridgeDrive = bridgeDrive + cPontT * (tiltSig - bridgeDrive);
        }

        double modalSum = 0.0;
        for (int b = 0; b < kCorpusBands; ++b) {
            const size_t bi = static_cast<size_t>(b);
            // The new string changes how the bridge drives each mode.
            // Weighting its output would change the previous string's
            // ringing tail in one sample, especially on the cello C/G pair.
            const double drive = solo ? bridgeDrive * corpusGain[bi] : bridgeDrive;
            const double band = corpusEq[bi].processBandpass(drive) * corpusEq[bi].k;
            modalSum += solo ? band : band * corpusGain[bi];
        }
        if (radiation.active == BodyRadiation::Type::Cello)
            modalSum = radiation.process(bridgeDrive, 0.70 * modalSum);
        // High-frequency hair noise also reaches the mic directly, bypassing
        // the narrow plate modes and their steep high-frequency roll-off.
        const double air = perf.soloCello ? hairAir * 1.06 + rosinBite * (0.48 + 0.10 * catchAmount) : catchAmount * (1.19 * hairAir + 0.72 * rosinBite);
        double sig = bridgeDrive * cDirectMix + modalSum * cBodyMix + air;
        // The narrow violin resonances colour both paths at the microphone.
        // They never feed back into the bridge or bow contact.
        if (radiation.active == BodyRadiation::Type::Violin)
            sig = radiation.process(sig, sig);
        double mic = woodBodyLp.processLowpass(sig);
        if (perf.soloCello) {
            const double ribbon = impulse * travel * bowEnv * rosin * (0.40 + 0.60 * effForce);
            mic += 0.76 * hairRadiation.processBandpass(ribbon) * hairRadiation.k
                * (0.055 + 0.061 * shared + (perf.quickStroke ? 0.031 : 0.102) * catchAmount) * (0.53 + 0.47 * support);
        } else if (perf.normalViolin) {
            // The hair radiates some of the slip noise directly, above
            // the plate roll-off. Use the same fractures as the contact.
            const double ribbon = impulse * travel * bowEnv * rosin * (0.35 + 0.65 * effForce);
            mic += 0.76 * hairRadiation.processBandpass(ribbon) * hairRadiation.k
                * (0.018 + 0.185 * shared + (0.32 - 0.13 * woundAccent) * catchAmount) * (0.56 + 0.44 * support) * (1.0 - 0.26 * wound);
        }
        // Convert normalized performer waves back to bridge force.
        const double radiationGain = perf.active ? 2.80 - 0.55 * cInstT : 1.98;
        const double radiated = paspSoftClamp(mic * radiationGain, 2.2, 1.2);
        // Finite-state commit guard covering ALL recursive filter & waveguide states:
        // guarantees zero permanent NaN/Inf poisoning even under injected state or adversarial inputs
        if (!std::isfinite(radiated) || !std::isfinite(bowHairNutLp) || !std::isfinite(bowHairBridgeLp)
            || !std::isfinite(bridgeLpState) || !std::isfinite(pontLowLp) || !std::isfinite(pontEdgeLp)
            || !std::isfinite(longitPreLp) || !std::isfinite(torsLpState) || !std::isfinite(torsNutLpState) || !std::isfinite(dispApY)
            || !std::isfinite(woodBodyLp.s1) || !std::isfinite(woodBodyLp.s2)) {
            reset();
            return 0.0;
        }
        lastBridgeOut = radiated;
        lastTelemetry.incidentBridge = bridgeLpState;
        lastTelemetry.reflectedBridge = bridgeRefl;
        lastTelemetry.bridgeVelocity = bridgeLpState + bridgeRefl;
        lastTelemetry.calibrated = calibrated;
        const double scale = calibrated ? velocityScale : 1.0;
        lastTelemetry.incomingDifference = deltaV / scale;
        lastTelemetry.velocityCorrection = newVel / scale;
        lastTelemetry.normalForceN = perf.active ? normal : 0.0;
        lastTelemetry.frictionForce = contactZ * lastTelemetry.velocityCorrection;
        lastTelemetry.bodyRadiated = radiated;
        lastTelemetry.slipVelocity = (deltaV - newVel) / scale;
        lastTelemetry.temperatureRiseK = thermal ? contactHeat.rise : 0.0;
        lastTelemetry.rosinTemp = rosinTemp;
        activityEnv = flushDenormal(std::max({ std::abs(radiated), std::abs(rawToNut), activityEnv * actEnvDecay }));
        return radiated;
    }
};

} // namespace chimerax::dsp
