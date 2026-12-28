#pragma once
#include "cubic_delay.hpp"
#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "zdf_svf.hpp"
#include "tenor_load.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace chimerax::dsp {

// ============================================================================
// 2. PASP SINGLE-REED WOODWIND BORE (Dynamic Mass-Spring-Damper Reed + Bore)
//    - True 2nd-order dynamic reed ODE (TPT bilinear ZDF, SR-invariant):
//        m_r * x'' + r_r * x' + k_r * x = A_r * delta_p
//      with unilateral mouthpiece-lay collision clamping h = max(0, h_0 - x)
//      and nonlinear Bernoulli orifice flow:
//        U = C_d * w * h * sqrt(2 * |delta_p| / rho) * sgn(delta_p)
//    - Passive upstream 2-formant oral/vocal-tract acoustic impedance Z_tract(s)
//      coupled implicitly inside the ZDF Newton-Bisection solve:
//        Lungs -> Oral Cavity <-> Dynamic Reed <-> Bore -> Bell/Tonehole Rad
//      enabling dark classical vs bright jazz voicing & subtone without altering bore!
//    - Reduced equivalent fingering-dependent passive tonehole lattice impedance
//      with 3–12 ms intermediate finger-motion states during legato switches!
//    - Physical breath-pressure & tongue-valve articulation hooks for BreathPerformer
//    - Living sustain reed operating-point micro-evolution (SR-invariant OU)
//    - Flow-driven jet turbulence generated directly from instantaneous |U|*sqrt(|dp|)
//    - Cylindrical bore (reedBoreType=0): half-wave delay L/2 with -H_bell inversion
//    - Conical bore (reedBoreType=1): true paraunitary 2-port spherical-wave
//      truncated conical junction + mouthpiece compliance + true bell/tonehole radiation
//    - DC blocker strictly POST-LOOP (0 ct bass error) + ZERO pitch oscillator!
// ============================================================================
struct ReedPerformerDrive {
    bool active = false;
    double oralPressureScale = 1.0;  // 0..2.0 multiplier from lumped respiratory cavity P_m
    double tongueOpening = 1.0;      // 0..1 physical tongue-valve opening (0 = sealed, 1 = open)
    double tongueContactForce = 0.0; // 0..1 direct tongue-tip damping on the dynamic reed
    double embouchureOffset = 0.0;   // -1..+1 lip cushion / stiffness operating-point offset
    double oralVoicing = 0.0;        // -1 = dark classical open throat .. +1 = bright jazz high tongue
    double subtone = 0.0;            // 0..1 subtone embouchure relaxation & airy reed whisper
    double fingerTransitionMs = 6.0; // 3..12 ms physical tonehole pad/finger transition duration
    double tongueBurst = 0.0;        // Pressure-weighted opening impulse from the tongue motor
    int concertKey = -1; // Preserve the actual fingering under pitch modulation.
    bool tongueStopping = false;
    double lipDamping = 0.0;
};

struct PaspReedBore {
    double sampleRate = 48000.0;
    CubicDelayLine boreDelay;
    DcBlocker dcBore;
    ZdfSvf coneBellLp;   // Preserved for API compatibility
    TenorLoad tenorLoad;
    double lastMouthPressure = 0.0, lastMouthpiecePressure = 0.0;
    ZdfSvf bellRadHp;    // Fixed-geometry bell low-end acoustic radiation HPF
    ZdfSvf bellFormant1; // Fixed lower body / chalumeau / sax chest formant
    ZdfSvf bellFormant2; // Fixed clarion / sax throat formant (~1.0-1.35 kHz)
    ZdfSvf bellFormant3; // Fixed upturned brass bell / presence formant (~2.2-2.7 kHz)
    ZdfSvf bellWarmLp;   // Dynamic wood/brass acoustic ceiling
    ZdfSvf reedTongueBp; // Tongue-off-reed articulation resonance
    ZdfSvf vocalTractBp; // Pharyngeal coloration of turbulent airflow
    ZdfSvf oralTractF1;  // Passive upstream oral/pharyngeal cavity impedance formant 1 (TPT ZDF)
    ZdfSvf oralTractF2;  // Passive upstream oral/palatal cavity impedance formant 2 (TPT ZDF)
    ZdfSvf flowTurbBp;   // Reed-channel jet turbulence shaping bandpass
    XorShift64 reedRng;  // Deterministic micro-turbulence & sustain embouchure RNG

    // Waveguide & dynamic reed states
    double bellLpState = 0.0;  // In-loop bell/tonehole reflection 1-pole LPF state
    double radLpState = 0.0;   // Out-of-loop fixed-geometry tonehole/bell radiation crossover state
    double coneLpState = 0.0;  // TPT bilinear state for spherical-wave conical junction H_cone(z)
    double mpCompState = 0.0;  // TPT bilinear state for damped mouthpiece volume compliance C_m (V_m = V_apex)
    double reedS1 = 0.0;       // TPT reed velocity state (dy/dt / w_r)
    double reedS2 = 0.0;       // TPT reed displacement state (y = x / h_0, 1.0 = closed on lay)
    double reedDisp = 0.0;     // Last converged normalized reed displacement y
    double lastDeltaP = 0.0;   // Last converged pressure drop dp = p_m - p_mp (Newton warm start)
    double lastFlowU = 0.0;    // Last instantaneous normalized reed-channel volume flow Z_0 * U
    double lastNewtonResidual = 0.0; // Final ZDF Newton-Raphson residual |F(dp)| for invariant checks
    double lastConeRho = 0.45; // Effective instantaneous reed reflection ratio (diagnostic)
    double lastOralPressureAc = 0.0; // Instantaneous upstream passive oral-tract pressure reaction
    double lastToneholeOpenFrac = 0.25; // Current fingering open-tonehole fraction [0..1]
    double breathRamp = 1.0;   // Physical oral-cavity pressure buildup after tongue release
    double lastOut = 0.0;
    double activityEnv = 0.0;
    double actEnvDecay = 0.999;
    double tongueBurstEnv = 0.0;
    double tongueDecay = 0.998;
    double tongueDampEnv = 0.0;
    double tongueDampDecay = 0.995;
    double attackVel = 0.8;
    double stochGain = 1.0;
    double stochColor = 1.0;
    int coeffCountdown = 0;

    // v2 Performer drive & voicing/fingering states (neutral defaults -> 100% backward-compatible!)
    ReedPerformerDrive perfDrive;
    double manualOralVoicing = 0.0; // -1 dark classical .. +1 bright jazz (when perfDrive inactive)
    double manualSubtone = 0.0;     // 0..1 subtone whisper (when perfDrive inactive)
    double cOralR1 = 0.08;          // Passive upstream oral-cavity formant 1 acoustic resistance
    double cOralR2 = 0.06;          // Passive upstream oral-cavity formant 2 acoustic resistance

    // Reduced equivalent tonehole / fingering-dependent passive impedance transition state
    double toneholeOpenFrac = 0.25;     // Smoothly interpolated open-hole fraction (0=closed bell, 1=open stack)
    double toneholeTargetFrac = 0.25;   // Target fingering open-hole fraction for active pitch
    double toneholeRampAlpha = 0.01;    // Per-sample SR-invariant ramp coeff for 3..12 ms finger travel
    double fingerTransEnv = 0.0;        // Intermediate half-hole impedance pulse during finger travel
    double fingerTransDecay = 0.996;    // SR-invariant decay for intermediate tonehole damping/puff
    double lastPitchHz = 0.0;           // Previous activeHz to detect pitch/fingering switches

    // Organic living sustain embouchure/lip-cushion micro-evolution (exact SR-invariant OU)
    double embSlow = 0.0;
    double embMed = 0.0;
    double embSlowA = 0.9999;
    double embSlowB = 0.001;
    double embMedA = 0.9995;
    double embMedB = 0.004;

    // Cached coefficients
    double cBoreD = 50.0;
    double cPhaseDelayComp = 0.5;
    double cBellAlpha = 0.35;      // In-loop bell/tonehole reflection 1-pole LPF coeff
    double cRadAlpha = 0.55;       // Fixed-geometry tonehole/bell radiation crossover 1-pole coeff
    double cConeG = 0.15;          // TPT gain g_c / (1 + g_c) for H_cone(z)
    double cMpG = 0.0;             // TPT conductance G_m for series-damped mouthpiece compliance C_m
    double cMpAlpha = 0.0;         // TPT pole coeff alpha_m for series-damped mouthpiece compliance C_m
    double cBoreLoss = 0.96;
    double cClarBoreAsym = 0.025;
    double cReedG = 0.15;
    double cReedK = 0.35;
    double cF1Gain = 1.0, cF2Gain = 1.0, cF3Gain = 1.0;
    double cWhiteNorm = 1.0;
    bool cConical = false;
    bool isSleeping = true;

    XdlTap boreXdl;
    bool pendingXdlSwitch = false;
    double tongueGateEnv = 0.0;
    double tongueGateDecay = 0.998;

    // Smooth C^1 rational clamp retained for API compatibility
    [[nodiscard]] static inline double reedSoftClamp(double x) noexcept {
        constexpr double kKnee = 0.88;
        constexpr double kHead = 1.0 - kKnee;
        const double ax = std::abs(x);
        if (ax <= kKnee) return x;
        const double over = (ax - kKnee) / kHead;
        const double y = kKnee + kHead * (over / std::sqrt(1.0 + over * over));
        return (x >= 0.0) ? y : -y;
    }

    [[nodiscard]] static inline double reedSoftClampDeriv(double x) noexcept {
        constexpr double kKnee = 0.88;
        constexpr double kHead = 1.0 - kKnee;
        const double ax = std::abs(x);
        if (ax <= kKnee) return 1.0;
        const double over = (ax - kKnee) / kHead;
        const double invSq = 1.0 / (1.0 + over * over);
        return invSq * std::sqrt(invSq);
    }

    // Smooth C^1 unilateral reed opening h(y) = max(0, 1 - y) with smooth lay-cushion eps
    [[nodiscard]] static inline double reedApertureHeight(double y, double& dhDy) noexcept {
        constexpr double kEps = 0.039;
        const double d = 1.0 - y;
        const double r = std::sqrt(d * d + kEps * kEps);
        dhDy = -0.5 * (1.0 + d / r);
        return 0.5 * (d + r);
    }

    // Exact closed-form C^1 quadratic-linear unilateral lay contact inverse:
    //   Solves y + c * psi(y) = yFree where psi(y) is C^1 quadratic-linear around y_c = kLayThresh
    //   with transition half-width kLayDelta = 0.060 (progressive cane-reed lay roll-on -> <= -62 dBc aliasing at C6!).
    //   Guarantees y + c * psi(y) == yFree to machine precision (zero Newton/commit mismatch!).
    static constexpr double kLayThresh = 0.96;
    static constexpr double kLayDelta  = 0.060;
    static constexpr double kLayStiff  = 15.0; // Dimensionless ebonite-lay-to-cane-reed stiffness ratio

    [[nodiscard]] static inline double evalLayPsi(double y) noexcept {
        constexpr double y0 = kLayThresh - kLayDelta;
        constexpr double y1 = kLayThresh + kLayDelta;
        if (y <= y0) return 0.0;
        if (y >= y1) return y - kLayThresh;
        const double u = y - y0;
        return (u * u) / (4.0 * kLayDelta);
    }

    [[nodiscard]] static inline double solveSmoothLayY(double yFree, double c, double& dyDyFree) noexcept {
        constexpr double y0 = kLayThresh - kLayDelta;
        if (yFree <= y0 || c <= 0.0) {
            dyDyFree = 1.0;
            return yFree;
        }
        const double wUpper = kLayDelta * (2.0 + c);
        const double w = yFree - y0;
        if (w >= wUpper) {
            const double inv = 1.0 / (1.0 + c);
            dyDyFree = inv;
            return (yFree + c * kLayThresh) * inv;
        }
        // Region 2: u + (c / (4*delta)) * u^2 = w, u in (0, 2*delta)
        const double rad = std::sqrt(std::max(1.0, 1.0 + (c / kLayDelta) * w));
        const double u = (2.0 * w) / (1.0 + rad);
        dyDyFree = 1.0 / rad;
        return y0 + u;
    }

    // Smooth C^1 regularized Bernoulli pressure-velocity function sgn(dp)*sqrt(|dp|*pM)
    [[nodiscard]] static inline double bernoulliPhi(double dp, double sqrtPm, double eps, double& dPhiDdp) noexcept {
        const double dp2 = dp * dp;
        const double r2 = dp2 + eps * eps;
        const double r = std::sqrt(r2);
        const double rHalf = std::sqrt(r);
        dPhiDdp = sqrtPm * (0.5 * dp2 + eps * eps) / (r2 * rHalf);
        return sqrtPm * dp / rHalf;
    }

    [[nodiscard]] static inline double reedFiniteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    void prepare(double maxSr) {
        sampleRate = reedFiniteClamp(maxSr, 8000.0, 768000.0, 48000.0);
        const uint32_t maxLen = static_cast<uint32_t>(std::ceil(sampleRate / 20.0)) + 48u;
        boreDelay.prepare(maxLen);
        setOperatingRate(sampleRate);
        reset();
    }

    // Compute reduced equivalent open-tonehole lattice fraction [0..1] from pitch & bore type:
    //   Bb tenor, concert pitch: low Ab2, octave vent at C4, palm keys from C5.
    //   Cylindrical clarinet (12th-overblowing): low chalumeau/clarion closed -> 0.15..0.30;
    //     throat tones (F#4..Bb4) short open tube -> 0.75..0.95.
    [[nodiscard]] static inline double computeFingeringOpenFrac(double hz, bool conical, bool tenor = true) noexcept {
        if (conical && tenor) {
            // Reuse the C3..B3 fingerings with the vent open. Keep the break
            // between notes so attack scoops and vibrato don't change the stack.
            const double key = 12.0 * std::log2(std::max(55.0, hz) / 103.82617);
            const double stack = key < 15.5 ? key : key - 12.0;
            return std::clamp(0.10 + 0.054 * stack, 0.10, 0.96);
        } else if (conical) {
            // Generic conical branch used in hybrid brass patches.
            const double octPos = std::log2(std::max(55.0, hz) / 116.54094);
            const double palmLift = std::clamp((hz - 520.0) / 380.0, 0.0, 0.25);
            return std::clamp(0.14 + 0.72 * (octPos - std::floor(octPos)) + palmLift, 0.10, 0.96);
        } else {
            // Clarinet overblows at 12th (ratio 3:1); reference low E3 = 164.81 Hz
            const double regPos = std::log(std::max(55.0, hz) / 146.83238) / std::log(3.0);
            const double regFrac = regPos - std::floor(regPos);
            return std::clamp(0.16 + 0.74 * regFrac, 0.12, 0.95);
        }
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = reedFiniteClamp(sr, 8000.0, 768000.0, 48000.0);
        dcBore.prepare(sampleRate, 8.0);
        coneBellLp.setParams(4800.0, 0.70710678, sampleRate);
        bellRadHp.setParams(95.0, 0.707, sampleRate);
        bellFormant1.setParams(360.0, 1.7, sampleRate);
        bellFormant2.setParams(1150.0, 1.5, sampleRate);
        bellFormant3.setParams(2350.0, 1.5, sampleRate);
        bellWarmLp.setParams(5200.0, 0.68, sampleRate);
        reedTongueBp.setParams(2150.0, 2.2, sampleRate);
        vocalTractBp.setParams(920.0, 2.8, sampleRate);
        oralTractF1.setParams(520.0, 2.6, sampleRate);
        oralTractF2.setParams(1320.0, 2.4, sampleRate);
        flowTurbBp.setParams(2600.0, 1.15, sampleRate);
        tongueDecay      = std::exp(-1.0 / (0.015 * sampleRate));
        tongueDampDecay  = std::exp(-1.0 / (0.007 * sampleRate));
        actEnvDecay      = std::exp(-1.0 / (0.065 * sampleRate));
        tongueGateDecay  = std::exp(-1.0 / (0.008 * sampleRate));
        fingerTransDecay = std::exp(-1.0 / (0.006 * sampleRate));
        toneholeRampAlpha = 1.0 - std::exp(-1.0 / (0.006 * sampleRate));
        // Exact discrete OU coefficients for SR-invariant living sustain embouchure micro-evolution
        embSlowA = std::exp(-kTwoPi * 0.72 / sampleRate);
        embSlowB = std::sqrt(std::max(0.0, 1.0 - embSlowA * embSlowA));
        embMedA  = std::exp(-kTwoPi * 3.10 / sampleRate);
        embMedB  = std::sqrt(std::max(0.0, 1.0 - embMedA * embMedA));
        boreXdl.setFadeMs(6.0, sampleRate);
        cWhiteNorm = std::sqrt(sampleRate / 48000.0);
        coeffCountdown = 0;
    }

    void reset() noexcept {
        boreDelay.reset();
        dcBore.reset();
        coneBellLp.reset();
        bellRadHp.reset();
        bellFormant1.reset();
        bellFormant2.reset();
        bellFormant3.reset();
        bellWarmLp.reset();
        reedTongueBp.reset();
        vocalTractBp.reset();
        oralTractF1.reset();
        oralTractF2.reset();
        flowTurbBp.reset();
        reedRng.seed(0x524545445F505953ULL);
        bellLpState = 0.0;
        radLpState = 0.0;
        coneLpState = 0.0;
        mpCompState = 0.0;
        reedS1 = 0.0;
        reedS2 = 0.0;
        reedDisp = 0.0;
        tenorLoad = {};
        lastMouthPressure = lastMouthpiecePressure = 0.0;
        lastDeltaP = 0.0;
        lastFlowU = 0.0;
        lastNewtonResidual = 0.0;
        lastConeRho = 0.45;
        lastOralPressureAc = 0.0;
        lastToneholeOpenFrac = 0.25;
        breathRamp = 1.0;
        lastOut = 0.0;
        activityEnv = 0.0;
        tongueBurstEnv = 0.0;
        tongueDampEnv = 0.0;
        attackVel = 0.8;
        stochGain = 1.0;
        stochColor = 1.0;
        cClarBoreAsym = 0.025;
        toneholeOpenFrac = 0.25;
        toneholeTargetFrac = 0.25;
        fingerTransEnv = 0.0;
        lastPitchHz = 0.0;
        embSlow = 0.0;
        embMed = 0.0;
        boreXdl.reset();
        boreXdl.setFadeMs(6.0, sampleRate);
        tongueDecay       = std::exp(-1.0 / (0.015 * sampleRate));
        tongueDampDecay   = std::exp(-1.0 / (0.007 * sampleRate));
        tongueGateDecay   = std::exp(-1.0 / (0.008 * sampleRate));
        fingerTransDecay  = std::exp(-1.0 / (0.006 * sampleRate));
        toneholeRampAlpha = 1.0 - std::exp(-1.0 / (0.006 * sampleRate));
        pendingXdlSwitch = false;
        tongueGateEnv = 0.0;
        isSleeping = true;
        coeffCountdown = 0;
    }

    // v2 Performer hooks (neutral by default -> 100% backward-compatible with v1 callers)
    void setPerformerDrive(const ReedPerformerDrive& drive) noexcept {
        perfDrive.active             = drive.active;
        perfDrive.tongueStopping     = drive.tongueStopping;
        perfDrive.lipDamping         = reedFiniteClamp(drive.lipDamping, 0.0, 1.0, 0.0);
        perfDrive.concertKey         = std::clamp(drive.concertKey, -1, 127);
        perfDrive.oralPressureScale  = reedFiniteClamp(drive.oralPressureScale, 0.0, 2.0, 1.0);
        perfDrive.tongueOpening      = reedFiniteClamp(drive.tongueOpening, 0.0, 1.0, 1.0);
        perfDrive.tongueContactForce = reedFiniteClamp(drive.tongueContactForce, 0.0, 1.0, 0.0);
        perfDrive.embouchureOffset   = reedFiniteClamp(drive.embouchureOffset, -1.0, 1.0, 0.0);
        perfDrive.oralVoicing        = reedFiniteClamp(drive.oralVoicing, -1.0, 1.0, 0.0);
        perfDrive.subtone            = reedFiniteClamp(drive.subtone, 0.0, 1.0, 0.0);
        perfDrive.fingerTransitionMs = reedFiniteClamp(drive.fingerTransitionMs, 3.0, 12.0, 6.0);
        perfDrive.tongueBurst        = reedFiniteClamp(drive.tongueBurst, 0.0, 1.5, 0.0);
        if (perfDrive.active) {
            toneholeRampAlpha = 1.0 - std::exp(-1.0 / (perfDrive.fingerTransitionMs * 0.001 * sampleRate));
            boreXdl.setFadeMs(perfDrive.fingerTransitionMs, sampleRate);
        }
    }

    void clearPerformerDrive() noexcept {
        perfDrive = ReedPerformerDrive{};
        toneholeRampAlpha = 1.0 - std::exp(-1.0 / (0.006 * sampleRate));
        boreXdl.setFadeMs(6.0, sampleRate);
    }

    void setOralVoicing(double voicing, double subtoneAmt = 0.0) noexcept {
        manualOralVoicing = reedFiniteClamp(voicing, -1.0, 1.0, 0.0);
        manualSubtone = reedFiniteClamp(subtoneAmt, 0.0, 1.0, 0.0);
        coeffCountdown = 0;
    }

    // Decoupled finger/tonehole switch (3..12 ms intermediate impedance transition, NO forced tongue gate!)
    void triggerFingeringSwitch(double transitionMs = 6.0, bool useXdl = true) noexcept {
        const double fMs = reedFiniteClamp(transitionMs, 3.0, 12.0, 6.0);
        toneholeRampAlpha = 1.0 - std::exp(-1.0 / (fMs * 0.001 * sampleRate));
        fingerTransDecay = std::exp(-1.0 / (fMs * 0.001 * sampleRate));
        boreXdl.setFadeMs(fMs, sampleRate);
        fingerTransEnv = std::max(fingerTransEnv, 0.85);
        if (useXdl) pendingXdlSwitch = true;
        coeffCountdown = 0;
    }

    // Decoupled physical tongue articulation event (independent of fingering switches!)
    void triggerTongueArticulation(double contactForce, double releaseMs,
                                   double burstStrength, double gateDepth) noexcept {
        const double cf = reedFiniteClamp(contactForce, 0.0, 1.0, 0.0);
        const double rMs = reedFiniteClamp(releaseMs, 2.0, 25.0, 6.0);
        tongueDampDecay = std::exp(-1.0 / (rMs * 0.001 * sampleRate));
        tongueGateDecay = std::exp(-1.0 / (std::max(2.0, rMs * 1.1) * 0.001 * sampleRate));
        tongueDampEnv   = std::max(tongueDampEnv, cf);
        tongueBurstEnv  = std::max(tongueBurstEnv, reedFiniteClamp(burstStrength, 0.0, 1.5, 0.0));
        tongueGateEnv   = std::max(tongueGateEnv, reedFiniteClamp(gateDepth, 0.0, 1.0, 0.0));
        coeffCountdown  = 0;
    }

    void triggerAttack(double vel = 0.8, double gainMult = 1.0, double colorMult = 1.0) noexcept {
        attackVel = reedFiniteClamp(vel, 0.15, 1.0, 0.8);
        stochGain = reedFiniteClamp(gainMult, 0.45, 1.85, 1.0);
        stochColor = reedFiniteClamp(colorMult, 0.72, 1.35, 1.0);
        tongueBurstEnv = 1.0;
        tongueDampEnv  = 1.0; // Brief tongue-tip contact on reed before release
        tongueGateEnv  = 0.0;
        breathRamp     = 0.44 + 0.30 * attackVel; // Progressive oral-cavity pressure buildup (~50-75ms speak)
        coeffCountdown = 0;
    }

    // Scavone / Pamies-Vila discrete tonehole switch (Doppler-free XDL) + optional portato tongue-reed closure gate!
    void triggerLegato(double vel, double articScale, double gainMult = 1.0, double colorMult = 1.0, bool useXdl = true) noexcept {
        attackVel = reedFiniteClamp(vel, 0.15, 1.0, 0.8);
        stochGain = reedFiniteClamp(gainMult, 0.45, 1.85, 1.0);
        stochColor = reedFiniteClamp(colorMult, 0.72, 1.35, 1.0);
        const double a = reedFiniteClamp(articScale, 0.0, 1.0, 0.0);
        if (a > 0.05) {
            tongueBurstEnv = std::max(tongueBurstEnv, a * 0.85);
            tongueDampEnv  = std::max(tongueDampEnv, a * 0.65);
            tongueGateEnv  = std::max(tongueGateEnv, a * 0.38); // Crisp 8ms Pamies-Vila tongue-reed articulation notch
        }
        fingerTransEnv = std::max(fingerTransEnv, 0.75);
        if (useXdl) pendingXdlSwitch = true;
        coeffCountdown = 0;
    }

    [[nodiscard]] double process(double activeHz, double reedEnv, double force, double tone,
                                 double damping, double clickEnv, double bowDrift,
                                 double pinkNoise, double sympSignal,
                                 const ExpertParams& ex,
                                 int boreTypeOverride = -1,
                                 double extExcite = 0.0) noexcept {
        reedEnv    = reedFiniteClamp(reedEnv, 0.0, 2.0, 0.0);
        force      = reedFiniteClamp(force, 0.0, 1.0, 0.5);
        tone       = reedFiniteClamp(tone, 0.0, 1.0, 0.5);
        damping    = reedFiniteClamp(damping, 0.0, 1.0, 0.25);
        clickEnv   = reedFiniteClamp(clickEnv, 0.0, 2.0, 0.0);
        bowDrift   = reedFiniteClamp(bowDrift, 0.5, 1.5, 1.0);
        pinkNoise  = reedFiniteClamp(pinkNoise, -4.0, 4.0, 0.0);
        sympSignal = reedFiniteClamp(sympSignal, -4.0, 4.0, 0.0);
        extExcite  = reedFiniteClamp(extExcite, -4.0, 4.0, 0.0);

        if (reedEnv < 1.0e-5 && std::abs(extExcite) < 1.0e-5 && std::abs(sympSignal) < 1.0e-5 && activityEnv < 1.0e-6) {
            if (!isSleeping) {
                boreDelay.reset();
                dcBore.reset();
                bellRadHp.reset();
                bellFormant1.reset();
                bellFormant2.reset();
                bellFormant3.reset();
                bellWarmLp.reset();
                reedTongueBp.reset();
                vocalTractBp.reset();
                oralTractF1.reset();
                oralTractF2.reset();
                flowTurbBp.reset();
                bellLpState = 0.0;
                radLpState = 0.0;
                coneLpState = 0.0;
                mpCompState = 0.0;
                reedS1 = 0.0;
                reedS2 = 0.0;
                reedDisp = 0.0;
                tenorLoad = {};
                lastMouthPressure = lastMouthpiecePressure = 0.0;
                lastDeltaP = 0.0;
                lastFlowU = 0.0;
                lastNewtonResidual = 0.0;
                lastOralPressureAc = 0.0;
                fingerTransEnv = 0.0;
                embSlow = 0.0;
                embMed = 0.0;
                isSleeping = true;
            }
            lastOut = 0.0;
            activityEnv = 0.0;
            return 0.0;
        }
        isSleeping = false;

        const double hz = reedFiniteClamp(activeHz, 35.0, 0.30 * sampleRate, 220.0);
        const bool wantConical = (boreTypeOverride >= 0) ? (boreTypeOverride != 0) : (ex.reedBoreType != 0);
        // XY brass blends can request the conical delay without selecting
        // the tenor reed. Keep their original load and radiation response.
        const bool tenor = wantConical && ex.reedBoreType != 0;
        const bool clarinet = !wantConical && ex.reedBoreType == 0;
        if (wantConical != cConical) {
            cConical = wantConical;
            bellLpState = 0.0;
            radLpState = 0.0;
            coneLpState = 0.0;
            mpCompState = 0.0;
            reedS1 = 0.0;
            reedS2 = 0.0;
            reedDisp = 0.0;
            tenorLoad = {};
            lastMouthPressure = lastMouthpiecePressure = 0.0;
            lastDeltaP = 0.0;
            lastFlowU = 0.0;
            lastOralPressureAc = 0.0;
            coneBellLp.reset();
            oralTractF1.reset();
            oralTractF2.reset();
            toneholeOpenFrac = computeFingeringOpenFrac(hz, cConical, tenor);
            toneholeTargetFrac = toneholeOpenFrac;
            lastPitchHz = hz;
            coeffCountdown = 0;
        }

        // Detect fingering / pitch transitions (> ~0.35 semitones) -> trigger 3..12 ms passive tonehole transition
        if (lastPitchHz <= 1.0) {
            toneholeOpenFrac = computeFingeringOpenFrac(hz, cConical, tenor);
            toneholeTargetFrac = toneholeOpenFrac;
            lastPitchHz = hz;
        } else {
            const double ratioHz = hz / lastPitchHz;
            if (ratioHz > 1.021 || ratioHz < 0.979) {
                toneholeTargetFrac = computeFingeringOpenFrac(hz, cConical, tenor);
                fingerTransEnv = std::max(fingerTransEnv, 0.72);
                lastPitchHz = hz;
                coeffCountdown = 0;
            }
        }
        toneholeOpenFrac = flushDenormal(toneholeOpenFrac + (toneholeTargetFrac - toneholeOpenFrac) * toneholeRampAlpha);
        lastToneholeOpenFrac = toneholeOpenFrac;
        fingerTransEnv = flushDenormal(fingerTransEnv * fingerTransDecay);

        // Combine v2 performer drive (when active) with backward-compatible manual/stochastic parameters.
        // Note: (stochColor - 1.0) and (stochGain - 1.0) are strictly 0.0 when humanize == 0!
        const double stochVoiceBias = std::clamp((stochColor - 1.0) * 1.85, -0.50, 0.50);
        const double stochEmbBias   = std::clamp((stochGain  - 1.0) * 0.42 + (stochColor - 1.0) * 0.52, -0.40, 0.40);
        const double oralVoicingEff = std::clamp(
            (perfDrive.active ? perfDrive.oralVoicing : manualOralVoicing) + stochVoiceBias, -1.0, 1.0);
        const double subtoneEff = std::clamp(
            perfDrive.active ? perfDrive.subtone : manualSubtone, 0.0, 1.0);
        const double embOffsetEff = std::clamp(
            (perfDrive.active ? perfDrive.embouchureOffset : 0.0) + stochEmbBias, -1.0, 1.0);
        const double perfOralScale = perfDrive.active ? std::clamp(perfDrive.oralPressureScale, 0.0, 2.0) : 1.0;
        const double perfTongueOpen = perfDrive.active ? std::clamp(perfDrive.tongueOpening, 0.0, 1.0) : 1.0;
        const double perfTongueContact = perfDrive.active ? std::clamp(perfDrive.tongueContactForce, 0.0, 1.0) : 0.0;

        // Exact SR-invariant OU living sustain embouchure/lip-cushion micro-evolution
        const double uEmb1 = reedRng.nextBipolar() * 1.7320508;
        const double uEmb2 = reedRng.nextBipolar() * 1.7320508;
        embSlow = flushDenormal(embSlowA * embSlow + embSlowB * uEmb1);
        embMed  = flushDenormal(embMedA  * embMed  + embMedB  * uEmb2);
        const double embLife = std::clamp(0.65 * embSlow + 0.35 * embMed, -1.8, 1.8) * 0.55; // ~[-1, +1]

        // Effective dynamic blowing effort combining panel force (CC11/swell/knob) and MIDI velocity (attackVel)
        // Gives authentic pp -> mf -> ff brightness & reed-beating growth while remaining responsive to force sweeps!
        const double velNorm  = std::clamp((attackVel - 0.15) / 0.85, 0.0, 1.0);
        const double effForce = std::clamp(0.46 * force + 0.72 * velNorm - 0.08
                                           + 0.06 * stochEmbBias
                                           - 0.14 * subtoneEff, 0.02, 1.0);

        if (coeffCountdown <= 0) {
            constexpr int coeffInterval = 8;
            coeffCountdown = coeffInterval;
            const double th = reedFiniteClamp(ex.boreTonehole, 0.0, 1.0, 0.25);
            const double bite = reedFiniteClamp(ex.grainRateScale, 0.25, 3.0, 1.0);
            const double w0 = kTwoPi * hz / sampleRate;
            const double maxFc = 0.42 * sampleRate;

            // Dynamic cane reed resonant frequency (2.2..3.0 kHz tenor sax, 3.3..4.4 kHz clarinet)
            // Lip-damped Q_r ~ 1.25..2.10: preserves physical reed mass/inertia & cane-beating bite
            // while eliminating unphysical high-Q reed-resonance squeaks/overblows!
            const double stiffMag = reedFiniteClamp(std::abs(ex.reedStiffness), 0.15, 1.20, 0.40);
            const double reedBaseHz = cConical
                ? (2250.0 + 460.0 * tone + 280.0 * (stiffMag - 0.35) + 180.0 * (bite - 1.0)
                   + 180.0 * embOffsetEff + 140.0 * oralVoicingEff)
                : (3350.0 + 550.0 * tone + 320.0 * (stiffMag - 0.35) + 180.0 * (bite - 1.0)
                   + 200.0 * embOffsetEff + 150.0 * oralVoicingEff);
            const double reedHz = std::clamp(std::max(reedBaseHz * (0.94 + 0.12 * effForce), hz * 3.85),
                                             std::min(1500.0, maxFc), std::min(5600.0, maxFc));
            // Palm notes need more lip damping to keep the second bore
            // mode from taking over during the attack.
            const double palm = tenor ? std::clamp((hz - 490.0) / 160.0, 0.0, 1.0) : 0.0;
            const double clarHi = clarinet ? std::clamp((hz - 490.0) / 300.0, 0.0, 1.0) : 0.0;
            const double reedQ  = cConical
                ? std::clamp(1.20 + 0.32 * effForce + 0.16 * tone - 0.18 * damping - 0.22 * subtoneEff - 0.35 * palm, 0.88, 1.85)
                : std::clamp(1.62 + 0.34 * effForce + 0.18 * tone - 0.20 * damping - 0.18 * subtoneEff - 0.10 * clarHi, 1.15, 2.25);
            cReedG = std::tan(kPi * reedHz / sampleRate);
            cReedK = 1.0 / reedQ + ((tenor || clarinet) && perfDrive.active ? (tenor ? 0.58 : 0.32) * perfDrive.lipDamping : 0.0);

            // Exact phase delay of 2nd-order dynamic reed reflection rho_reed(jw0) = (1 - g_d) / (1 + g_d):
            const double uReed = std::tan(0.5 * w0) / std::max(cReedG, 1.0e-6);
            const double reedDenRe = 1.0 - uReed * uReed;
            const double reedDenIm = cReedK * uReed;
            const double reedDen2  = std::max(1.0e-9, reedDenRe * reedDenRe + reedDenIm * reedDenIm);
            const double hrRe =  reedDenRe / reedDen2;
            const double hrIm = -reedDenIm / reedDen2;
            const double g0Nom = cConical ? (0.32 + 0.14 * effForce) : (0.30 + 0.14 * effForce);
            const double g1Nom = cConical ? (0.60 + 0.22 * effForce) : (0.58 + 0.24 * effForce);
            const double numRe = (1.0 - g0Nom) + g1Nom * hrRe;
            const double numIm =  g1Nom * hrIm;
            const double denRe = (1.0 + g0Nom) - g1Nom * hrRe;
            const double denIm = -g1Nom * hrIm;
            const double rhoLagRad = std::max(0.0, std::atan2(denIm, std::max(0.15, denRe))
                                                   - std::atan2(numIm, std::max(0.15, numRe)));
            const double reedDelaySamples = rhoLagRad / std::max(w0, 1.0e-7);

            // Passive upstream 2-formant oral / vocal-tract acoustic impedance Z_tract(s):
            //   Dark classical (oralVoicing = -1): open pharynx ("aw/oh"), lower F1/F2, gentle resistance
            //   Bright jazz   (oralVoicing = +1): high tongue arch ("ee/eh"), elevated F1/F2, stronger coupling
            // Energy-conserving state scaling (E = 0.25 * W * (s1^2 + s2^2), W = R * k / g_f = R * k * a1 / a2)
            // guarantees strictly passive cumulative port work sum(p*q) >= 0 even across rapid voicing/subtone sweeps!
            const double oldW1 = (oralTractF1.a2 > 1.0e-15) ? (cOralR1 * oralTractF1.k * oralTractF1.a1 / oralTractF1.a2) : 0.0;
            const double oldW2 = (oralTractF2.a2 > 1.0e-15) ? (cOralR2 * oralTractF2.k * oralTractF2.a1 / oralTractF2.a2) : 0.0;
            const double vBright = 0.5 * (oralVoicingEff + 1.0); // 0 = dark classical, 0.5 = neutral, 1 = bright jazz
            const double oralF1Hz = std::clamp(
                (cConical ? (400.0 + 290.0 * vBright) : (430.0 + 270.0 * vBright)) + 35.0 * embLife,
                260.0, std::min(1200.0, maxFc));
            const double oralF2Hz = std::clamp(
                (cConical ? (940.0 + 960.0 * vBright) : (1080.0 + 880.0 * vBright)) + 90.0 * tone + 50.0 * embLife,
                620.0, std::min(2800.0, maxFc));
            const double oralQ1 = cConical ? (2.3 + 0.8 * vBright) : (2.2 + 0.6 * vBright);
            const double oralQ2 = cConical ? (2.1 + 1.1 * vBright) : (2.0 + 0.9 * vBright);
            oralTractF1.setParams(oralF1Hz, oralQ1, sampleRate);
            oralTractF2.setParams(oralF2Hz, oralQ2, sampleRate);
            // Strictly non-negative passive resistances (>= 0 -> strictly passive upstream load!)
            cOralR1 = (cConical ? (0.045 + 0.085 * vBright) : (0.035 + 0.060 * vBright)) * (1.0 - 0.35 * subtoneEff);
            cOralR2 = (cConical ? (0.025 + 0.145 * vBright) : (0.020 + 0.095 * vBright)) * (1.0 - 0.45 * subtoneEff);
            if (tenor) {
                cOralR2 *= 1.65;
                const int key = perfDrive.active && perfDrive.concertKey >= 0
                    ? perfDrive.concertKey : int(std::round(69.0 + 12.0 * std::log2(hz / 440.0)));
                tenorLoad.tune(key, sampleRate);
            }
            const double newW1 = (oralTractF1.a2 > 1.0e-15) ? (cOralR1 * oralTractF1.k * oralTractF1.a1 / oralTractF1.a2) : 0.0;
            const double newW2 = (oralTractF2.a2 > 1.0e-15) ? (cOralR2 * oralTractF2.k * oralTractF2.a1 / oralTractF2.a2) : 0.0;
            if (oldW1 > 1.0e-18 && newW1 > 1.0e-18) {
                const double sc1 = std::sqrt(oldW1 / newW1);
                oralTractF1.s1 = flushDenormal(oralTractF1.s1 * sc1);
                oralTractF1.s2 = flushDenormal(oralTractF1.s2 * sc1);
            } else {
                oralTractF1.reset();
            }
            if (oldW2 > 1.0e-18 && newW2 > 1.0e-18) {
                const double sc2 = std::sqrt(oldW2 / newW2);
                oralTractF2.s1 = flushDenormal(oralTractF2.s1 * sc2);
                oralTractF2.s2 = flushDenormal(oralTractF2.s2 * sc2);
            } else {
                oralTractF2.reset();
            }

            if (!cConical) {
                // =============================================================
                // CYLINDRICAL CLARINET BORE + FIXED BENADE TONEHOLE LATTICE
                // =============================================================
                // Register transitions on B-flat/A clarinet:
                //   Chalumeau (<370 Hz): pure quarter-wave odd harmonics below Benade ~1450 Hz cutoff
                //   Throat (370..465 Hz): open upper toneholes, slightly airy/hollow transition
                //   Clarion (>465 Hz): overblown 12th with register vent -> liquid fundamental,
                //     warm H2 blend, and natural tonehole-lattice rolloff of H3..H7 above ~1.45 kHz.
                const double clarionT = std::clamp((hz - 425.0) / 215.0, 0.0, 1.0);
                const double hiClarionT = std::clamp((hz - 560.0) / 260.0, 0.0, 1.0);
                // Fixed Benade open-tonehole cutoff (~1320..1580 Hz), rising gently with open holes
                // instead of chasing 2.85*hz into harsh 2.5-4 kHz clarion buzz.
                const double holeShift = 1.0 + 0.11 * (toneholeOpenFrac - 0.35);
                const double benadeFc = (1310.0 + 360.0 * tone + 210.0 * th) * holeShift * (1.05 - 0.18 * damping);
                // Chalumeau reflects strongly up to ~1.45 kHz so H3/H5 project warmly;
                // Clarion stays anchored near Benade's lattice cutoff so H3+ roll off smoothly.
                double targetReflFc = benadeFc * (1.03 - 0.16 * clarionT + 0.07 * effForce);
                if (clarinet && perfDrive.active)
                    targetReflFc += perfDrive.lipDamping * (1.88 * hz - targetReflFc);
                const double reflFc = std::clamp(std::max(targetReflFc, hz * 1.94),
                                                 std::min(760.0, maxFc), maxFc);
                cBellAlpha = std::exp(-kTwoPi * reflFc / sampleRate);

                // Fixed-geometry tonehole/bell radiation crossover (~1220..1600 Hz)
                const double radFc = std::clamp(benadeFc * (0.95 + 0.08 * oralVoicingEff),
                                                std::min(780.0, maxFc), maxFc);
                cRadAlpha = std::exp(-kTwoPi * radFc / sampleRate);

                // Exact physics-calibrated phase delay compensation across bass (C2/E2),
                // chalumeau, throat, and clarion (matches reed inertia lag + velocity pull):
                const double lpDelay = onePolePhaseDelaySamples(cBellAlpha, w0);
                const double bassTaper = std::clamp((hz - 92.0) / 38.0, 0.0, 1.0);
                const double halfPer = 0.5 * (sampleRate / hz);
                const double forcePull = (0.0016 + 0.0022 * clarionT + 0.0020 * hiClarionT)
                                       * std::clamp(effForce - 0.52, -0.40, 0.48);
                const double pitchCompFrac = bassTaper * (0.0002 + forcePull);
                cPhaseDelayComp = lpDelay + (0.538 - 0.012 * clarionT + 0.018 * hiClarionT) * reedDelaySamples
                                - halfPer * pitchCompFrac;
                cMpG = 0.0;
                cMpAlpha = 0.0;

                // Clarinet register break: Chalumeau pure odd; Clarion natural register-hole even warmth
                cClarBoreAsym = std::clamp(0.008 + 0.095 * clarionT + 0.045 * hiClarionT + 0.006 * embLife, 0.004, 0.18);

                const double magF0 = (1.0 - cBellAlpha)
                    / std::sqrt(std::max(1.0e-12, 1.0 - 2.0 * cBellAlpha * std::cos(w0) + cBellAlpha * cBellAlpha));
                const double baseLoss = (reedEnv > 0.01)
                    ? (0.966 - 0.020 * damping + 0.025 * clarionT - 0.004 * toneholeOpenFrac)
                    : (0.946 - 0.14 * damping);
                cBoreLoss = std::clamp(baseLoss / std::max(magF0, 0.72), 0.72, 0.993);

                // Fixed-geometry grenadilla wood bore & bell radiation filters
                // Dynamic support couples continuous breath contour (CC11 / swell) to woody bloom.
                const double support = std::clamp(perfOralScale, 0.0, 1.15);
                const double bloom = std::clamp(effForce * support, 0.0, 1.15);
                const double hpCut = std::clamp(std::min(125.0, hz * 0.72), 38.0, 0.30 * sampleRate);
                bellRadHp.setParams(hpCut, 0.707, sampleRate);
                bellFormant1.setParams(340.0 + 25.0 * embLife, 1.8, sampleRate);
                bellFormant2.setParams(1200.0 + 210.0 * th + 130.0 * oralVoicingEff, 1.85, sampleRate);
                bellFormant3.setParams(2400.0 + 260.0 * tone + 200.0 * oralVoicingEff, 1.75, sampleRate);
                cF1Gain = dbToLinear(0.9 * (1.0 - 0.70 * clarionT) - 0.4 * oralVoicingEff);
                cF2Gain = dbToLinear(1.0 + 1.0 * th + 2.1 * bloom + 1.2 * oralVoicingEff - 1.5 * hiClarionT);
                cF3Gain = dbToLinear(-2.8 + 2.4 * bloom + 0.8 * tone + 1.4 * oralVoicingEff - 2.6 * clarionT);

                // Smooth grenadilla wooden radiation ceiling: liquid and round in clarion/mp,
                // opening warmly with breath pressure (bloom) and voicing on forte phrases.
                const double ceilHz = std::clamp(1320.0 + 1080.0 * tone + 1550.0 * bloom + 360.0 * th
                                                 + 620.0 * oralVoicingEff - 550.0 * subtoneEff
                                                 - 520.0 * clarionT * (1.0 - 0.50 * bloom),
                                                 std::min(1200.0, maxFc), maxFc);
                bellWarmLp.setParams(ceilHz, 0.66, sampleRate);
                const double tractHz = std::clamp(780.0 + 480.0 * tone + 260.0 * clarionT, 520.0, 0.35 * sampleRate);
                vocalTractBp.setParams(tractHz, 1.9, sampleRate);
                flowTurbBp.setParams(std::clamp(2500.0 * stochColor, 1300.0, 0.38 * sampleRate), 1.30, sampleRate);
            } else {
                // =============================================================
                // CONICAL TENOR SAXOPHONE BORE + MOUTHPIECE COMPLIANCE + TONEHOLE LATTICE
                // True paraunitary 2-port spherical-wave truncated conical junction:
                //   S = [[H, 1+H], [1+H, H]],  H(s) = -w_p / (s + w_p)
                // Shunted by damped mouthpiece chamber compliance Y_m(s) with equivalent-apex
                // volume + fingering-dependent passive tonehole lattice reflection cutoff.
                // Tapered fConePole (0.82*hz low/mid -> 0.72*hz high) guarantees |Z_in(H1)| > |Z_in(H2)|
                // strictly across C2..C6 (ZERO octave flips!) while smoothing H4..H8 rolloff!
                // =============================================================
                const double holeLatticeBoost = 280.0 * (toneholeOpenFrac - 0.25);
                const double saxFixedBellFc = (1220.0 + 480.0 * tone + 260.0 * th
                                               + holeLatticeBoost + 320.0 * oralVoicingEff - 240.0 * subtoneEff)
                                              * (1.04 - 0.14 * damping);
                // High-register ceiling at ~2.04*hz guarantees |Z_in(f1)| > |Z_in(f2)| (zero octave flips C2..C6!)
                const double hiRegT = std::clamp((hz - 340.0) / 150.0, 0.0, 1.0);
                double targetReflFc = saxFixedBellFc * (1.0 - hiRegT) + (hz * 2.04) * hiRegT;
                // Additional high-frequency loss during the first reed cycles.
                if (tenor && perfDrive.active)
                    targetReflFc += perfDrive.lipDamping * (2.12 * hz - targetReflFc);
                const double reflFc = std::clamp(std::max(targetReflFc, hz * 1.98),
                                                 std::min(520.0, maxFc), maxFc);
                cBellAlpha = std::exp(-kTwoPi * reflFc / sampleRate);
                const double lpDelay = onePolePhaseDelaySamples(cBellAlpha, w0);

                // Fixed-geometry saxophone tonehole/bell radiation crossover (~1280..1950 Hz)
                const double radFc = std::clamp((1280.0 + 460.0 * tone + 260.0 * th
                                                 + 220.0 * toneholeOpenFrac + 280.0 * oralVoicingEff)
                                                * (1.04 - 0.16 * damping),
                                                std::min(750.0, maxFc), maxFc);
                cRadAlpha = std::exp(-kTwoPi * radFc / sampleRate);
                if (tenor) {
                    // Open-hole radiation of the volume-flow component. The upper
                    // impedance mode sets the band, with broader external damping.
                    const auto& port = tenorModes[tenorLoad.key - 44][3];
                    const double width = 180.0 + 1.4 * port.bandwidth;
                    // As more holes open, the lattice cutoff has greater influence
                    // on the radiation peak. Use the same smoothed pad position
                    // for both its frequency and strength.
                    const double open = std::clamp((toneholeOpenFrac - 0.68) / 0.18, 0.0, 1.0);
                    const double center = port.hz + (0.20 + 0.25 * open) * (radFc - port.hz);
                    // Venting diverts flow away from the lower stack. On the
                    // unvented stack the last open holes radiate more directly.
                    const double efficiency = tenorLoad.key >= 60 ? 0.30 + open : 0.45 + 0.98 * open * open;
                    const double gain = efficiency * std::clamp(0.18 * port.resistance, 0.4, 1.25);
                    const double follow = 1.0 - std::pow(1.0 - toneholeRampAlpha, coeffInterval);
                    tenorLoad.updateRadiation(hz, center, width, gain, follow);
                }

                // Strictly passive low brass-wall & open-tonehole loss
                cBoreLoss = (reedEnv > 0.01)
                    ? std::clamp(0.988 - 0.010 * damping - 0.004 * toneholeOpenFrac, 0.92, 0.992)
                    : std::clamp(0.955 - 0.12 * damping, 0.75, 0.978);

                // Truncated-cone apex pole f_pole ~ (0.72..0.78)*hz + mouthpiece volume C_m!
                // Keeps |Z1| > |Z2| strictly across C2..C6 (zero flips, <3 ct tuning on both INV-05 & Test 22!)
                const double fConePole = std::clamp(hz * (0.72 + 0.06 * th), 26.0, 0.36 * sampleRate);
                const double gRaw = std::tan(kPi * fConePole / sampleRate);
                cConeG = gRaw / (1.0 + gRaw);

                // Series-damped mouthpiece chamber compliance tau_m = 0.35 / (2*w_p)
                constexpr double kTauMult = 0.35;
                constexpr double kMpRm    = 0.20;
                const double cTpt = kTauMult / std::max(2.0 * gRaw, 1.0e-9);
                cMpG     = cTpt / (1.0 + kMpRm * cTpt);
                cMpAlpha = (1.0 - kMpRm * cTpt) / (1.0 + kMpRm * cTpt);

                // Exact bilinear phase delay of truncated cone + shunt mouthpiece compliance at w0:
                const double W0 = std::tan(0.5 * w0);
                const double mpDen = std::max(1.0e-12, 2.0 * gRaw - cTpt * W0 * W0);
                const double coneMpDelay = (2.0 * std::atan2(W0, mpDen)) / std::max(w0, 1.0e-7);
                cPhaseDelayComp = lpDelay + 0.958 * coneMpDelay
                                + (0.45 - 0.06 * hiRegT - 0.055 * palm) * reedDelaySamples;

                // Broad low-stack radiation maximum. Open holes divert energy
                // from the more directional bell, especially in the upper stack.
                // Long unvented fingerings radiate the fundamental weakly
                // compared with the broad chest resonance.
                const double chest = tenor ? std::clamp((265.0 - tenorLoad.radiationHz) / 50.0, 0.0, 1.0) : 0.0;
                const double hpCut = std::clamp(std::min(78.0, hz * 0.58) + 0.54 * tenorLoad.radiationHz * chest,
                                                32.0, 0.30 * sampleRate);
                bellRadHp.setParams(hpCut, 0.68, sampleRate);

                bellFormant2.setParams(1120.0 + 220.0 * th + 150.0 * tone + 280.0 * oralVoicingEff, 1.40, sampleRate);
                bellFormant3.setParams(2400.0 + 440.0 * tone + 450.0 * oralVoicingEff, 1.40, sampleRate);
                if (tenor) {
                    bellFormant1.setParams(345.0 + 90.0 * toneholeOpenFrac + 32.0 * chest, 1.25 + 0.45 * chest, sampleRate);
                    cF1Gain = dbToLinear(5.2 + 5.2 * chest - 1.1 * oralVoicingEff + 0.6 * subtoneEff);
                    // Air support and tongue height move together during a diminuendo.
                    const double support = std::clamp(perfOralScale, 0.0, 1.10);
                    const double bloom = effForce * effForce * support;
                    cF2Gain = dbToLinear(0.2 + 0.8 * th + 4.0 * bloom + 4.0 * oralVoicingEff - 1.5 * subtoneEff);
                    cF3Gain = dbToLinear(-2.0 + 9.0 * bloom + 2.0 * tone + 3.8 * oralVoicingEff - 2.2 * subtoneEff);
                } else {
                    bellFormant1.setParams(325.0 + 75.0 * th + 20.0 * embLife, 1.50, sampleRate);
                    cF1Gain = dbToLinear(2.6 - 1.1 * oralVoicingEff + 0.6 * subtoneEff);
                    cF2Gain = dbToLinear(0.4 + 0.8 * th + 4.8 * effForce + 3.0 * oralVoicingEff - 1.5 * subtoneEff);
                    cF3Gain = dbToLinear(-1.0 + 6.4 * effForce + 2.0 * tone + 3.8 * oralVoicingEff - 2.2 * subtoneEff);
                }

                // Dynamic brass bell acoustic ceiling:
                //   Dark classical / pp: warm velvet (~1.3-2.4 kHz)
                //   Neutral mf: rich woody-brass tenor sax (~4.4-5.8 kHz)
                //   Bright jazz / ff: cutting brass projection (~7.0-9.2 kHz)
                const double ceilHz = std::clamp(1150.0 + 2300.0 * tone + 6800.0 * effForce + 600.0 * th
                                                 + 2100.0 * oralVoicingEff - 1100.0 * subtoneEff,
                                                 std::min(1050.0, maxFc), maxFc);
                const double tractOpening = std::clamp((oralVoicingEff + 0.9) * 1.3, 0.0, 1.0);
                const double radiationLimit = 610.0 + 4200.0 * tractOpening * tractOpening;
                bellWarmLp.setParams(tenor ? std::min(ceilHz, radiationLimit) : ceilHz, 0.66, sampleRate);
                const double tractHz = std::clamp(680.0 + 480.0 * tone + 240.0 * oralVoicingEff, 420.0, 0.35 * sampleRate);
                vocalTractBp.setParams(tractHz, 2.0, sampleRate);
                flowTurbBp.setParams(std::clamp((2400.0 + 500.0 * oralVoicingEff) * stochColor, 1100.0, 0.38 * sampleRate),
                                     1.05, sampleRate);
            }

            reedTongueBp.setParams(std::clamp(2100.0 * stochColor, 900.0, 0.40 * sampleRate), 2.2, sampleRate);
        }
        --coeffCountdown;

        // Per-sample bore delay update (zero 8-sample vibrato/glide zippering, NaN-safe!)
        const double maxBoreD = std::max(2.0, static_cast<double>(boreDelay.mask - 6u));
        if (!cConical) {
            cBoreD = reedFiniteClamp(0.5 * (sampleRate / hz) - 1.0 - cPhaseDelayComp, 1.5, maxBoreD, 50.0);
        } else {
            cBoreD = reedFiniteClamp((sampleRate / hz) - 1.0 - cPhaseDelayComp, 1.5, maxBoreD, 50.0);
        }
        if (pendingXdlSwitch) {
            boreXdl.switchTo(cBoreD);
            pendingXdlSwitch = false;
        }

        // Articulation & physical oral-cavity breath-pressure buildup envelopes
        tongueBurstEnv = flushDenormal(tongueBurstEnv * tongueDecay);
        tongueDampEnv  = flushDenormal(tongueDampEnv  * tongueDampDecay);
        tongueGateEnv  = flushDenormal(tongueGateEnv  * tongueGateDecay);
        const double rampTimeSec = (tenor ? 0.006 : clarinet ? 0.020 : cConical ? 0.016 : 0.022) * (1.30 - 0.65 * velNorm);
        const double rampAlpha = 1.0 - std::exp(-1.0 / (rampTimeSec * sampleRate));
        breathRamp = flushDenormal(breathRamp + (1.0 - breathRamp) * rampAlpha);

        const double bite = reedFiniteClamp(ex.grainRateScale, 0.25, 3.0, 1.0);
        const double noiseAmt = reedFiniteClamp(ex.reedNoise, 0.0, 0.55, 0.10);
        const double th = reedFiniteClamp(ex.boreTonehole, 0.0, 1.0, 0.25);

        // 1. Incoming bore wave & inverting open-bell / tonehole-lattice reflection
        //    During 3..12 ms finger transitions, partially open tonehole adds brief passive damping!
        const double raw = boreXdl.read(boreDelay, cBoreD);
        bellLpState = flushDenormal(cBellAlpha * bellLpState + (1.0 - cBellAlpha) * raw);
        const double fingerLossMul = 1.0 - (tenor ? 0.075 : 0.028) * fingerTransEnv;
        // The tongue touching the reed absorbs part of each returning wave.
        // Leave the stored travelling wave intact, including after note-off.
        const double contactLoss = (tenor || clarinet) && perfDrive.active && perfDrive.tongueStopping
            ? (tenor ? 0.32 : 0.24) * perfTongueContact * (1.0 - perfTongueOpen) : 0.0;
        const double pBellRefl = -(cBoreLoss * fingerLossMul * (1.0 - contactLoss)) * bellLpState;
        const double reedGate  = std::clamp(reedEnv * 8.0, 0.0, 1.0);
        const double extSymp   = extExcite * 0.42 + sympSignal * 0.035;

        // 2. Calibrated blowing pressure pMouth relative to reed closing pressure pM = 1.0
        //    When performer drive is active, sealed tongue (tongueOpening == 0) or zero oralPressureScale
        //    cleanly zeroes blowing drive, reed orifice conductance, and breath turbulence while keeping
        //    passive bore ring & external excitation intact!
        const double clampedEnv = std::clamp(reedEnv, 0.0, 1.0);
        const double perfAirGate = perfDrive.active
            ? std::clamp(perfOralScale * perfTongueOpen, 0.0, 1.0)
            : 1.0;
        const double tongueValveMul = perfDrive.active
            ? perfTongueOpen
            : (1.0 - 0.52 * tongueGateEnv);
        const double driveEnv = (cConical ? std::pow(clampedEnv, 0.24) : std::pow(clampedEnv, 0.50))
                                * breathRamp * tongueValveMul;

        const double pM = 1.0;
        const double sqrtPm = 1.0;
        // Subtle living sustain embouchure aperture breathing + performer embouchure/subtone control
        const double embApertureMod = std::clamp(
            1.0 - 0.14 * embOffsetEff + 0.10 * subtoneEff + (cConical ? 0.028 : 0.042) * embLife,
            0.72, 1.32);
        const double apertScale = reedFiniteClamp((ex.reedAperture / 0.55) * embApertureMod, 0.50, 1.65, 1.0);
        const double clarSuppT = clarinet ? std::clamp((hz - 445.0) / 205.0, 0.0, 1.0) : 0.0;
        const double zetaBase = cConical
            ? std::clamp((0.54 + 0.45 * effForce + 0.12 * tone + 0.10 * oralVoicingEff) * apertScale * (0.85 + 0.15 * bite), 0.38, 1.30)
            : std::clamp((0.41 + 0.045 * clarSuppT + 0.29 * effForce + 0.10 * tone + 0.06 * oralVoicingEff) * apertScale * (0.88 + 0.12 * bite), 0.28, 0.96);
        const double zetaEff = zetaBase * reedGate * perfAirGate;

        // A firmer lower lip reduces the free tip gap and hence the
        // pressure needed for closure. Couple this to the same jaw motion
        // as the aperture, varying the time spent against the lay.
        const double jawOffset = tenor
            ? 0.14 * embOffsetEff - 0.055 * embLife * reedFiniteClamp(ex.humanize, 0.0, 1.0, 0.0)
            : clarinet
                ? 0.07 * embOffsetEff - 0.028 * embLife * reedFiniteClamp(ex.humanize, 0.0, 1.0, 0.0)
                : 0.0;
        const double gammaTarget = cConical
            ? std::clamp(0.44 + 0.36 * effForce + 0.04 * oralVoicingEff - 0.05 * subtoneEff + jawOffset,
                         0.30, 0.85)
            : std::clamp(0.37 + 0.040 * clarSuppT + 0.40 * effForce + 0.03 * oralVoicingEff - 0.03 * subtoneEff + jawOffset,
                         0.30 + 0.04 * clarSuppT, 0.83);

        const double tonguePuff = reedTongueBp.processBandpass(pinkNoise) * reedTongueBp.k
                                  * tongueBurstEnv * (0.05 + 0.09 * effForce) * stochGain * perfAirGate;
        const double pOvershoot = 1.0 + (cConical ? 0.18 : 0.14) * tongueBurstEnv
                                  * (0.40 + 0.60 * attackVel) * (0.75 + 0.25 * stochGain);
        const double breathMod = pinkNoise * ((cConical ? 0.012 : 0.010) + (cConical ? 0.18 : 0.28) * noiseAmt
                                              + 0.14 * subtoneEff);
        // Subtle living sustain pressure breathing (breaks frozen square-wave sustain on Clarinet & Sax!)
        const double sustainBreathMod = 1.0 + (cConical ? 0.018 : 0.026) * embLife;
        const double pMouthRaw = pM * gammaTarget * driveEnv * perfOralScale * pOvershoot * bowDrift
                                 * sustainBreathMod * (1.0 + breathMod)
                                 + tonguePuff * (cConical ? 0.48 : 0.22);
        // Low stack: ease off before a strong bite and excess pressure
        // destabilize the fundamental. Leave the initial tongue impulse intact.
        double pMouth = std::clamp(pMouthRaw, -0.94 * pM, 0.94 * pM);
        if (tenor && perfDrive.active && hz < 180.0 && pMouth > 0.59) {
            // Fade back to the original drive below the measured tenor range.
            const double weight = std::clamp((hz - 85.0) / 15.0, 0.0, 1.0)
                                * std::clamp((180.0 - hz) / 35.0, 0.0, 1.0)
                                * (1.0 - std::min(1.0, tongueBurstEnv));
            const double over = pMouth - 0.59;
            pMouth += weight * (over / (1.0 + 26.0 * over) - over);
        }

        // 3. Dynamic mass-spring-damper reed TPT predictor + C^1 smooth implicit unilateral lay contact
        const double layLin = std::clamp((reedDisp - 0.90) / 0.10, 0.0, 1.0);
        const double layContact = layLin * layLin * (3.0 - 2.0 * layLin);
        const double effTongueDamp = std::max(tongueDampEnv, perfTongueContact);
        // Changing lip contact shifts the damping of the closing reed.
        const double contactDamping = tenor ? 6.8 + 1.6 * embOffsetEff : 6.8;
        const double kEff = cReedK + 1.50 * effTongueDamp + contactDamping * layContact + 0.35 * subtoneEff;
        const double a1 = 1.0 / (1.0 + cReedG * (cReedG + kEff));
        const double a2 = cReedG * a1;
        const double a3 = cReedG * a2;
        const double yHist = (1.0 - a3) * reedS2 + a2 * reedS1;
        const double layStiffness = tenor ? kLayStiff * (1.0 + 0.23 * embOffsetEff) : kLayStiff;
        const double layC = a3 * layStiffness;

        // 4. Solve coupled ZDF: Power-Conjugate Passive 2-Formant Oral Tract <-> Dynamic Reed + Bernoulli Orifice
        //    <-> Mouthpiece Compliance <-> Bore Waveguide!
        //    Power-conjugate upstream oral reaction with gate g = reedGate:
        //      q_oral = g * q,  p_oral = g * (p1(q_oral) + p2(q_oral)) = rOralInst * q + pOralHist
        //      where rOralInst = g^2 * (r1 + r2) >= 0, pOralHist = g * (h1 + h2)
        //      -> exact match between Newton solve & commit for ANY time-varying reedGate!
        const double G = cConical ? cConeG : 0.0;
        const double oneMinusG = 1.0 - G;
        const double invOnePlusG = 1.0 / (1.0 + G);
        const double mpG = cConical ? cMpG : 0.0;
        const double mpS = cConical ? mpCompState : 0.0;
        const double dMp = (1.0 + G) + oneMinusG * mpG;
        const double invDMp = 1.0 / dMp;
        const double betaBore = oneMinusG * invDMp;
        const double pFree = cConical ? (oneMinusG * (pBellRefl - coneLpState)) : pBellRefl;

        // Instantaneous resistance & zero-input pressure state of power-conjugate passive 2-formant oral cavity
        const double rOral1 = cOralR1 * oralTractF1.k * oralTractF1.a2;
        const double rOral2 = cOralR2 * oralTractF2.k * oralTractF2.a2;
        const double rOralInst = (rOral1 + rOral2) * reedGate * reedGate;
        const double pOralHist = (cOralR1 * oralTractF1.k * (oralTractF1.a1 * oralTractF1.s1 - oralTractF1.a2 * oralTractF1.s2)
                                + cOralR2 * oralTractF2.k * (oralTractF2.a1 * oralTractF2.s1 - oralTractF2.a2 * oralTractF2.s2))
                                * reedGate;
        const double modalHistory = tenor ? tenorLoad.history() : 0.0;
        const double beta = betaBore + rOralInst + (tenor ? tenorLoad.direct : 0.0);

        const double onsetKick = cConical
            ? ((0.20 + 0.16 * attackVel) * pM * gammaTarget * tongueBurstEnv
               + pinkNoise * (0.042 * tongueBurstEnv + 0.024 * clickEnv + 0.018 * fingerTransEnv)) * reedGate * perfAirGate
            : ((0.04 + 0.05 * attackVel) * pM * gammaTarget * tongueBurstEnv
               + pinkNoise * (0.016 * tongueBurstEnv + 0.015 * clickEnv + 0.014 * fingerTransEnv)) * reedGate * perfAirGate;
        const double qExt = extSymp + onsetKick;
        const double rhs = (pMouth - pOralHist - modalHistory) - (2.0 * pFree + oneMinusG * (qExt + mpS)) * invDMp;
        const double phiEps = 1.5e-4 * pM;

        // Exact sign-guaranteed Bracketed Safeguarded Newton-Bisection ZDF solve:
        // Since beta = betaBore + rOralInst > 0, sgn(qFlow(dp)) == sgn(dp), and qFlow(0) == 0,
        // [min(0, rhs), max(0, rhs)] ALWAYS strictly brackets an exact root with sgn(dp) == sgn(rhs)!
        double dpLo = std::min(0.0, rhs);
        double dpHi = std::max(0.0, rhs);
        double dp = (dpHi > dpLo) ? std::clamp(lastDeltaP, dpLo, dpHi) : 0.0;
        double qFlow = 0.0;
        double yReed = yHist;
        if (dpHi > dpLo) {
            const double bracketTol = 1.0e-12 * (1.0 + std::abs(rhs));
            for (int iter = 0; iter < 48; ++iter) {
                const double yFree = yHist + a3 * (dp / pM);
                double dyDyFree = 1.0;
                const double yEff = solveSmoothLayY(yFree, layC, dyDyFree);
                const double dyDdp = (a3 / pM) * dyDyFree;
                double dhDy = 0.0;
                const double h = reedApertureHeight(yEff, dhDy);
                double dPhi = 0.0;
                const double phi = bernoulliPhi(dp, sqrtPm, phiEps, dPhi);
                qFlow = zetaEff * h * phi;
                yReed = yEff;

                const double f = dp + beta * qFlow - rhs;
                if (std::abs(f) <= 1.0e-11 || (dpHi - dpLo) <= bracketTol) break;

                if (f < 0.0) dpLo = dp;
                else         dpHi = dp;

                const double dqDdp = zetaEff * (h * dPhi + phi * dhDy * dyDdp);
                const double df = 1.0 + beta * dqDdp;
                double dpNext = 0.5 * (dpLo + dpHi);
                if (df > 0.10) {
                    const double cand = dp - f / df;
                    if (cand > dpLo && cand < dpHi) dpNext = cand;
                }
                dp = dpNext;
            }
        }

        // Refresh flow & displacement at converged dp and record exact residual |F(dp)|
        {
            const double yFree = yHist + a3 * (dp / pM);
            double dyDyFree = 1.0;
            const double yEff = solveSmoothLayY(yFree, layC, dyDyFree);
            double dhDy = 0.0;
            const double h = reedApertureHeight(yEff, dhDy);
            double dPhi = 0.0;
            const double phi = bernoulliPhi(dp, sqrtPm, phiEps, dPhi);
            qFlow = zetaEff * h * phi;
            yReed = yEff;
            lastNewtonResidual = std::abs(dp + beta * qFlow - rhs);
        }
        lastDeltaP = dp;
        lastFlowU  = qFlow;
        reedDisp   = yReed;

        // Commit power-conjugate passive upstream 2-formant oral-cavity impedance states!
        // Exact identity: g * (pOral1 + pOral2) == rOralInst * qFlow + pOralHist to machine epsilon!
        const double qOralIn = reedGate * qFlow;
        const double pOral1 = cOralR1 * oralTractF1.k * oralTractF1.processBandpass(qOralIn);
        const double pOral2 = cOralR2 * oralTractF2.k * oralTractF2.processBandpass(qOralIn);
        lastOralPressureAc = flushDenormal(reedGate * (pOral1 + pOral2));
        const double modalPressure = tenor ? tenorLoad.commit(qFlow) : 0.0;
        const double pMouthEff = pMouth - lastOralPressureAc - modalPressure;
        lastMouthPressure = pMouth;
        lastMouthpiecePressure = pMouthEff - dp + modalPressure;

        // 5. Advance dynamic reed TPT states using the EXACT SAME C^1 smooth unilateral lay-spring force!
        //    Guarantees v2 == yReed to machine precision (zero Newton/commit contact mismatch!).
        const double layForce = layStiffness * evalLayPsi(yReed);
        const double uReed = (dp / pM) - layForce;
        const double v3 = uReed - reedS2;
        const double v1 = a1 * reedS1 + a2 * v3;
        const double v2 = reedS2 + a2 * reedS1 + a3 * v3;
        const double nextS1 = 2.0 * v1 - reedS1;
        const double nextS2 = 2.0 * v2 - reedS2;
        reedS1 = flushDenormal(std::clamp(nextS1, -6.0, 6.0));
        reedS2 = flushDenormal(std::clamp(nextS2, -3.0, 2.0));

        // 6. Flow-driven jet turbulence generated directly from instantaneous reed-channel flow |U| * sqrt(|dp|)
        const double rngWhite = reedRng.nextBipolar() * cWhiteNorm;
        const double turbNoise = flowTurbBp.processBandpass(0.65 * pinkNoise + 0.35 * rngWhite) * flowTurbBp.k;
        const double flowJetIntensity = std::abs(qFlow) * std::sqrt(std::abs(dp) + 0.02);

        // 7. Update traveling waves & bore delay line (strictly ZDF-balanced: qTotal = qFlow + qExt)
        const double qTotal = qFlow + qExt;
        radLpState = flushDenormal(cRadAlpha * radLpState + (1.0 - cRadAlpha) * raw);
        double boreTap = 0.0;
        double pInWave = 0.0;
        const double lowRegister = tenor ? std::clamp((340.0 - tenorLoad.radiationHz) / 115.0, 0.0, 1.0) : 0.0;
        if (!cConical) {
            const double pIn = pBellRefl + qTotal;
            pInWave = pIn;
            const double denomRho = pBellRefl - pMouthEff;
            lastConeRho = std::clamp((pIn - pMouthEff) / std::copysign(std::max(1.0e-4, std::abs(denomRho)), denomRho),
                                     -1.0, 1.0);
            boreDelay.write(flushDenormal(paspSoftClamp(pIn, 1.55, 0.90)));

            // Complementary open-hole/bell radiation tilt:
            // Chalumeau lifts H3 warmly relative to H1; clarion keeps H1 round and pure.
            const double clarionRadT = std::clamp((hz - 415.0) / 225.0, 0.0, 1.0);
            const double radSub = std::clamp(0.50 - 0.20 * clarionRadT - 0.06 * th + 0.06 * oralVoicingEff, 0.18, 0.58);
            const double bellTrans = raw - radSub * radLpState;
            // Subtle post-loop register-vent & forte reed-beating warm H2 blend
            const double ffBeat = std::clamp((effForce - 0.65) / 0.28, 0.0, 1.0);
            const double radWarmth = (cClarBoreAsym * (0.65 + 0.50 * effForce) + 0.14 * ffBeat * layContact)
                                     * bellTrans * bellTrans * 0.20;
            boreTap = dcBore.process((bellTrans + radWarmth) * (1.28 - 0.16 * clarionRadT));
        } else {
            // Update mouthpiece chamber compliance flow q_mp and subtract from cone input flow!
            const double pMp = pMouthEff - dp;
            const double qMp = mpG * pMp - mpCompState;
            mpCompState = flushDenormal(mpG * (1.0 + cMpAlpha) * pMp - cMpAlpha * mpCompState);

            const double pIn  = (pFree + qTotal - qMp) * invOnePlusG;
            pInWave = pIn;
            const double pOut = pFree - G * pIn;
            const double denomRho = pOut - pMouthEff;
            lastConeRho = std::clamp((pIn - pMouthEff) / std::copysign(std::max(1.0e-4, std::abs(denomRho)), denomRho),
                                     -1.0, 1.0);

            const double u = pIn + pBellRefl;
            const double yLp = G * u + oneMinusG * coneLpState;
            coneLpState = flushDenormal(2.0 * yLp - coneLpState);
            const double pConeWrite = pIn - yLp;
            boreDelay.write(flushDenormal(paspSoftClamp(pConeWrite, 1.55, 0.90)));

            if (tenor) {
                // Below the lattice cutoff, sound leaves via the first open
                // holes. Above it the traveling wave reaches the flared bell.
                // Mix the two complementary paths at the listener, outside
                // the feedback loop. Only the bell path is strongly directional.
                const double bell = raw - radLpState;
                const double holes = radLpState;
                const double projection = 0.99 - 0.87 * toneholeOpenFrac + 0.20 * th
                                        + (2.65 - 1.55 * toneholeOpenFrac) * lowRegister;
                boreTap = dcBore.process(1.12 * ((1.0 - 0.20 * lowRegister) * holes + projection * bell));
            } else {
                const double bellTilt = std::clamp(0.56 + 0.22 * effForce - 0.08 * th
                                                   + 0.06 * toneholeOpenFrac + 0.12 * oralVoicingEff - 0.10 * subtoneEff,
                                                   0.32, 0.82);
                const double bellTrans = raw - bellTilt * radLpState;
                boreTap = dcBore.process(bellTrans * 3.05);
            }
        }

        // 8. Balanced Wood/Brass Bell Formant Stack + Flow-Driven Reed-Edge Air Radiation
        double sig = bellRadHp.processHighpass(boreTap);
        sig += bellFormant1.processBandpass(sig) * bellFormant1.k * (cF1Gain - 1.0);
        sig += bellFormant2.processBandpass(sig) * bellFormant2.k * (cF2Gain - 1.0);
        sig += bellFormant3.processBandpass(sig) * bellFormant3.k * (cF3Gain - 1.0);

        // Flow-driven radiated reed-channel breathiness + subtle tongue/finger articulation puff
        const double subtoneAir = subtoneEff * (0.28 + 0.22 * (1.0 - effForce));
        if (tenor) {
            const double flowBand = tenorLoad.portDamping.k * tenorLoad.portDamping.processBandpass(
                tenorLoad.portMode.k * tenorLoad.portMode.processBandpass(qFlow));
            sig -= (1.75 + 5.0 * lowRegister * lowRegister) * tenorLoad.portGain * flowBand;
            // Jet fluctuations also excite the oral cavity. The short
            // opening transient is absent on a finger-only slur.
            const double release = perfDrive.active ? perfDrive.tongueBurst : tongueBurstEnv;
            const double throat = vocalTractBp.processBandpass(rngWhite) * vocalTractBp.k;
            sig += throat * perfAirGate * (flowJetIntensity * (1.10 * noiseAmt + subtoneAir)
                                            + 0.16 * release + 0.045 * fingerTransEnv * reedGate);
        }
        // The low register projects more of the jet noise through the bell.
        const double jetGain = tenor ? 0.25 + 0.68 * lowRegister * effForce : 0.24;
        const double airGain = cConical
            ? 0.10 + jetGain * noiseAmt + subtoneAir
            : 0.060 + 0.16 * noiseAmt + 0.7 * subtoneAir;
        const double flowAirRad = (turbNoise * flowJetIntensity * airGain
                                   + pinkNoise * (0.014 * clickEnv + 0.012 * fingerTransEnv) * reedGate) * perfAirGate
                                  + tonguePuff * (cConical ? 0.30 : 0.22);

        // Align acoustic polarity with PaspAirJetFlute & PaspBrassHorn for coherent XY bore morphing
        const double out = -(bellWarmLp.processLowpass(sig) * 0.88 + flowAirRad);
        lastOut = out;
        const double statePeak = std::max({ std::abs(out), std::abs(extExcite), std::abs(sympSignal),
                                            std::abs(pInWave), std::abs(reedS1), std::abs(reedS2),
                                            std::abs(coneLpState), std::abs(mpCompState),
                                            std::abs(lastOralPressureAc) });
        activityEnv = flushDenormal(std::max(statePeak, activityEnv * actEnvDecay));
        return out;
    }
};

} // namespace chimerax::dsp
