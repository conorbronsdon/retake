#pragma once
#include "cubic_delay.hpp"
#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "zdf_svf.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace chimerax::dsp {

// ============================================================================
// TRUE PASP SELF-OSCILLATING COUPLED WAVEGUIDE JUNCTIONS (ZERO OSCILLATORS!)
// Following Julius O. Smith III, "Physical Audio Signal Processing" (CCRMA):
//   1. PaspBowedString : Split nut/bridge velocity waveguides + torsional damping
//                        + Friedlander bow table + parallel high-Q wooden corpus
//   2. PaspReedBore    : Cylindrical (-1 bell) & Spherical-Wave Conical bore
//                        waveguide + real Single-Reed reflection table rho(dp)
//   3. PaspAirJetFlute : Open-open bore waveguide + pressure-coupled jet delay
//                        + Verge/Coltman bounded tanh sigmoid + complementary rad
//   4. PaspBrassHorn   : Outward-striking 2nd-order LP lip-reed valve + dispersive
//                        flared bell + SR-invariant Hirschberg shock + ADAA flare
// ============================================================================

[[nodiscard]] inline double paspSoftClamp(double x, double knee = 1.25, double head = 0.95) noexcept {
    const double ax = std::abs(x);
    if (ax <= knee) return x;
    const double over = (ax - knee) / head;
    const double y = knee + head * (over / (1.0 + over));
    return (x >= 0.0) ? y : -y;
}

// Exact phase delay (in samples) of 1-pole lowpass y[n] = a*y[n-1] + (1-a)*x[n] at angular frequency w
[[nodiscard]] inline double onePolePhaseDelaySamples(double a, double w) noexcept {
    if (a < 1.0e-6 || w < 1.0e-7) return a / std::max(1.0 - a, 1.0e-6);
    const double num = a * std::sin(w);
    const double den = 1.0 - a * std::cos(w);
    return std::atan2(num, den) / w;
}

// Exact phase delay (in samples) of 1st-order allpass H(z) = (a + z^-1) / (1 + a*z^-1) at angular frequency w
[[nodiscard]] inline double allpassPhaseDelaySamples(double a, double w) noexcept {
    if (w < 1.0e-7) return (1.0 - a) / std::max(1.0 + a, 1.0e-6);
    return 1.0 - (2.0 * std::atan2(a * std::sin(w), 1.0 + a * std::cos(w))) / w;
}

// Exact phase LEAD (in samples, > 0) of 1-pole DC blocker H(z) = ((1+R)/2) * (1 - z^-1)/(1 - R*z^-1) at angular freq w
[[nodiscard]] inline double dcBlockerPhaseLeadSamples(double poleR, double w) noexcept {
    if (w < 1.0e-7) return 0.0;
    const double leadRad = 0.5 * (kPi - w) - std::atan2(poleR * std::sin(w), 1.0 - poleR * std::cos(w));
    return leadRad / w;
}

// Doppler-free Crossfading Dual-Tap Delay Reader (Smith PASP / Valimaki & Karjalainen)
// Eliminates both clicks (abrupt jump) and synth-like Doppler pitch chirps on discrete finger/valve/tonehole switches!
struct XdlTap {
    double curD = 0.0;
    double fromD = 0.0;
    double toD = 0.0;
    double fade = 1.0;
    double fadeStep = 0.002;
    bool initialized = false;

    void reset() noexcept {
        curD = fromD = toD = 0.0;
        fade = 1.0;
        initialized = false;
    }

    void setFadeMs(double ms, double sr) noexcept {
        fadeStep = 1.0 / std::max(4.0, ms * 0.001 * sr);
    }

    void switchTo(double newD) noexcept {
        if (!initialized) {
            curD = fromD = toD = newD;
            fade = 1.0;
            initialized = true;
            return;
        }
        if (std::abs(newD - curD) > 0.75) {
            fromD = curD;
            toD   = newD;
            fade  = 0.0;
        } else {
            curD = toD = newD;
        }
    }

    [[nodiscard]] inline double read(const CubicDelayLine& dl, double targetD) noexcept {
        if (!initialized) {
            curD = fromD = toD = targetD;
            fade = 1.0;
            initialized = true;
            return dl.read(curD);
        }
        if (fade < 1.0) {
            toD = targetD;
            fade = std::min(1.0, fade + fadeStep);
            const double w = 0.5 - 0.5 * std::cos(kPi * fade); // C^1 raised-cosine, strictly passive (1-w)+w=1
            const double y = (1.0 - w) * dl.read(fromD) + w * dl.read(toD);
            if (fade >= 1.0) curD = toD;
            return y;
        }
        curD = targetD;
        return dl.read(curD);
    }
};

// ============================================================================
// 3. PASP AIR-JET FLUTE / SHAKUHACHI (Verge / Coltman / Fabre / Smith PASP Ch. 9)
//    - Open-open bore waveguide (length L) + pressure-coupled jet propagation delay:
//      tau_j = W / (c_p * U_j), U_j ~ sqrt(p_mouth) -> blowing harder simultaneously
//      shortens jet delay, shifts pitch naturally, increases amplitude & brightness,
//      and drives overblowing!
//    - Dynamic jet-edge interaction: instantaneous Bickley sech^2(y/b) labium
//      impingement modulates in-loop turbulent dipole noise & eddy shedding so
//      breath airiness lives inside the acoustic bore oscillation.
//    - Tongue-release ("tu-chiff") + tonehole-switch transients for Concert Flute
//      with low/mid/high register differentiation (warm airy low, singing mid,
//      airy-brilliant non-piercing high).
//    - Continuous open-utaguchi Shakuhachi physics: coupled meri/kari embouchure
//      angle (end-correction pitch, harmonic balance, breath-to-tone coherence,
//      organic sustain evolution) + velocity-coupled muraiki explosive onset.
//    - ZERO sine oscillator!
// ============================================================================
struct PaspAirJetFlute {
    // v2 Performer drive hook (neutral defaults -> 100% backward-compatible with v1 callers)
    struct PerformerDrive {
        bool active = false;
        double oralPressureScale = 1.0;  // 0..2.0 multiplier from BreathPerformer respiratory cavity P_m
        double tongueOpening = 1.0;      // 0..1 physical tongue-valve opening (decoupled from fingering!)
        double tongueBurst = 0.0;        // 0..1.5 focused tongue-release chiff burst
        double embouchureFocus = 0.0;    // -1 = wide airy jet .. +1 = focused singing jet
        double meriKariOffset = 0.0;     // -1 = deep meri .. +1 = open kari
        double breathCoherence = 1.0;    // 0 = pure resonant bamboo whisper .. 1 = locked pitched tone
        double fingerTransitionMs = 4.8; // 3..12 ms crisp key-pad / finger-hole switch duration
    };

    double sampleRate = 48000.0;
    CubicDelayLine boreDelay;
    CubicDelayLine jetDelay;
    DcBlocker dcBore;
    ZdfSvf outHp;
    ZdfSvf apertureLp; // Finite bandwidth of coherent radiation through the tonehole lattice
    double cUpper = 0.0;
    ZdfSvf chiffBp;   // Embouchure labium chiff resonance ("tu-chiff" / muraiki edge resonance)
    ZdfSvf jetEdgeBp; // Strouhal jet-edge turbulent dipole resonator (in-loop + embouchure air)
    XorShift64 eddyRng; // Deterministic Poisson breath-eddy & organic embouchure wander RNG

    double endLpState = 0.0;
    double jetShearLp = 0.0;  // 1-pole jet shear-layer LPF (phase-compensated in cJetD)
    double embEdgeLp = 0.0;   // 1-pole embouchure labium-edge dipole LPF (even-harmonic H2/H4 radiation)
    double turbLpState = 0.0; // Pinkish internal jet-shear turbulence state (SR-normalized)
    double eddyGrain = 0.0;
    double eddyDecay = 0.98;
    double lastOut = 0.0;
    double lastCoherence = 1.0; // Diagnostic: effective pitched oscillation coherence [0..1]
    double activityEnv = 0.0;
    double actEnvDecay = 0.999;
    double extDriveEnv = 0.0;
    double extEnvAttack = 0.05;
    double extEnvDecay = 0.9995;

    // Articulation, tongue-release, tonehole switch & shakuhachi muraiki envelopes
    double tongueBurstEnv = 0.0;
    double tongueDecay = 0.998;
    double tongueGateEnv = 0.0;
    double tongueGateDecay = 0.998;
    double attackInstabEnv = 0.0; // Pre-lock jet-edge instability window (~25..45 ms)
    double attackInstabDecay = 0.999;
    double holeTransEnv = 0.0;    // Legato finger/tonehole acoustic transition (~5..11 ms)
    double holeTransDecay = 0.998;
    double muraikiEnv = 0.0;      // Shakuhachi explosive breath onset (~65..90 ms)
    double muraikiDecay = 0.9995;

    // v2 Performer drive state
    PerformerDrive perfDrive;
    double manualBreathCoherence = 1.0; // Optional manual pitched<->unpitched control (Shakuhachi)

    // Dynamic blowing velocity U_j & organic embouchure wander (breaks static sustain!)
    double projection = 1.0;
    double velSmooth = 0.8;
    double velSmoothAlpha = 0.995;
    double uJetSmooth = 1.0;
    double uJetAlpha = 0.98;
    double prevBreathEnv = 0.0;
    double embWanderSlow = 0.0;   // ~0.75 Hz organic embouchure/meri-kari drift
    double embWanderMed = 0.0;    // ~3.6 Hz breath-stream micro-turbulence
    double embWanderSlowA = 0.9999;
    double embWanderSlowB = 0.001;
    double embWanderMedA = 0.9995;
    double embWanderMedB = 0.004;

    double attackVel = 0.8;
    double stochGain = 1.0;
    double stochColor = 1.0;
    double cNoiseSrNorm = 1.0;    // sqrt(sr / 96000) for OS-invariant noise spectral density
    int coeffCountdown = 0;

    double cBoreD = 80.0;
    double cJetD  = 25.0;
    double cPhaseDelayComp = 0.5;
    double cNomPhaseComp = 0.5;
    double cEffJetRatio = 0.48;
    double cEndAlpha = 0.30;
    double cBaseEndRefl = 0.56;
    double cJetShearAlpha = 0.40;
    double cJetShearDelay = 0.5;
    double cJetShearInvMag = 1.02;
    double cTurbLpAlpha = 0.85;
    double cUtaguchi = 0.0;
    double cRegLow = 0.0;
    double cRegHigh = 0.0;
    double cW0 = 0.05;
    double cMagF0 = 0.99;

    XdlTap boreXdl, jetXdl;
    bool pendingXdlSwitch = false;

    [[nodiscard]] static inline double fluteFiniteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    void prepare(double maxSr) {
        sampleRate = fluteFiniteClamp(maxSr, 8000.0, 768000.0, 48000.0);
        const uint32_t maxLen = static_cast<uint32_t>(std::ceil(sampleRate / 20.0)) + 48u;
        boreDelay.prepare(maxLen);
        jetDelay.prepare(maxLen);
        setOperatingRate(sampleRate);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = fluteFiniteClamp(sr, 8000.0, 768000.0, 48000.0);
        dcBore.prepare(sampleRate, 8.0);
        outHp.setParams(150.0, 0.707, sampleRate);
        chiffBp.setParams(2200.0, 2.4, sampleRate);
        jetEdgeBp.setParams(1900.0, 1.35, sampleRate);
        tongueDecay       = std::exp(-1.0 / (0.014 * sampleRate));
        tongueGateDecay   = std::exp(-1.0 / (0.0032 * sampleRate));
        attackInstabDecay = std::exp(-1.0 / (0.028 * sampleRate));
        holeTransDecay    = std::exp(-1.0 / (0.0065 * sampleRate));
        muraikiDecay      = std::exp(-1.0 / (0.068 * sampleRate));
        actEnvDecay       = std::exp(-1.0 / (0.065 * sampleRate));
        eddyDecay         = std::exp(-1.0 / (0.0014 * sampleRate));
        extEnvAttack      = 1.0 - std::exp(-1.0 / (0.002 * sampleRate));
        extEnvDecay       = std::exp(-1.0 / (0.240 * sampleRate));
        velSmoothAlpha    = std::exp(-1.0 / (0.012 * sampleRate));
        uJetAlpha         = std::exp(-1.0 / (0.0022 * sampleRate));
        cTurbLpAlpha      = std::exp(-kTwoPi * std::min(3400.0, 0.36 * sampleRate) / sampleRate);
        cNoiseSrNorm      = std::sqrt(sampleRate / 96000.0);

        // Exact discrete OU parameters for SR-invariant organic embouchure/breath wander
        embWanderSlowA = std::exp(-kTwoPi * 0.78 / sampleRate);
        embWanderSlowB = std::sqrt(std::max(0.0, 1.0 - embWanderSlowA * embWanderSlowA));
        embWanderMedA  = std::exp(-kTwoPi * 3.60 / sampleRate);
        embWanderMedB  = std::sqrt(std::max(0.0, 1.0 - embWanderMedA * embWanderMedA));

        // Crisp Boehm key-pad / finger transition (~5.2 ms default; tunable per-gesture via triggerFingeringChange)
        boreXdl.setFadeMs(5.2, sampleRate);
        jetXdl.setFadeMs(5.2, sampleRate);
        coeffCountdown = 0;
    }

    void reset() noexcept {
        boreDelay.reset();
        jetDelay.reset();
        dcBore.reset();
        outHp.reset();
        apertureLp.reset();
        cUpper = 0.0;
        chiffBp.reset();
        jetEdgeBp.reset();
        eddyRng.seed(0x464C5554455F3031ULL);
        endLpState = 0.0;
        jetShearLp = 0.0;
        embEdgeLp = 0.0;
        turbLpState = 0.0;
        eddyGrain = 0.0;
        lastOut = 0.0;
        lastCoherence = 1.0;
        activityEnv = 0.0;
        extDriveEnv = 0.0;
        tongueBurstEnv = 0.0;
        tongueGateEnv = 0.0;
        attackInstabEnv = 0.0;
        holeTransEnv = 0.0;
        muraikiEnv = 0.0;
        projection = 1.0;
        velSmooth = 0.8;
        uJetSmooth = 1.0;
        prevBreathEnv = 0.0;
        embWanderSlow = 0.0;
        embWanderMed = 0.0;
        attackVel = 0.8;
        stochGain = 1.0;
        stochColor = 1.0;
        cJetShearAlpha = 0.40;
        cJetShearDelay = 0.5;
        cJetShearInvMag = 1.02;
        cUtaguchi = 0.0;
        cRegLow = 0.0;
        cRegHigh = 0.0;
        boreXdl.reset();
        jetXdl.reset();
        boreXdl.setFadeMs(5.2, sampleRate);
        jetXdl.setFadeMs(5.2, sampleRate);
        tongueDecay       = std::exp(-1.0 / (0.014 * sampleRate));
        tongueGateDecay   = std::exp(-1.0 / (0.0032 * sampleRate));
        holeTransDecay    = std::exp(-1.0 / (0.0065 * sampleRate));
        pendingXdlSwitch = false;
        coeffCountdown = 0;
    }

    // v2 Performer hooks (100% backward-compatible; neutral when inactive)
    void setPerformerDrive(const PerformerDrive& d) noexcept {
        perfDrive.active             = d.active;
        perfDrive.oralPressureScale  = fluteFiniteClamp(d.oralPressureScale, 0.0, 2.0, 1.0);
        perfDrive.tongueOpening      = fluteFiniteClamp(d.tongueOpening, 0.0, 1.0, 1.0);
        perfDrive.tongueBurst        = fluteFiniteClamp(d.tongueBurst, 0.0, 1.5, 0.0);
        perfDrive.embouchureFocus    = fluteFiniteClamp(d.embouchureFocus, -1.0, 1.0, 0.0);
        perfDrive.meriKariOffset     = fluteFiniteClamp(d.meriKariOffset, -1.0, 1.0, 0.0);
        perfDrive.breathCoherence    = fluteFiniteClamp(d.breathCoherence, 0.0, 1.0, 1.0);
        perfDrive.fingerTransitionMs = fluteFiniteClamp(d.fingerTransitionMs, 3.0, 12.0, 4.8);
        if (perfDrive.active) {
            boreXdl.setFadeMs(perfDrive.fingerTransitionMs, sampleRate);
            jetXdl.setFadeMs(perfDrive.fingerTransitionMs, sampleRate);
        }
    }

    void clearPerformerDrive() noexcept {
        perfDrive = PerformerDrive{};
        boreXdl.setFadeMs(5.2, sampleRate);
        jetXdl.setFadeMs(5.2, sampleRate);
    }

    void setBreathCoherence(double coh) noexcept {
        manualBreathCoherence = fluteFiniteClamp(coh, 0.0, 1.0, 1.0);
    }

    // Decoupled tonehole fingering change (crisp key-pad/finger transition, ZERO forced tongue gate!)
    void triggerFingeringChange(double fingerSpeedMs = 4.5, double padTransient = 0.72, bool useXdl = true) noexcept {
        const double fMs = fluteFiniteClamp(fingerSpeedMs, 2.5, 14.0, 4.5);
        boreXdl.setFadeMs(fMs, sampleRate);
        jetXdl.setFadeMs(fMs, sampleRate);
        holeTransDecay = std::exp(-1.0 / (std::max(3.0, fMs * 1.35) * 0.001 * sampleRate));
        holeTransEnv   = std::max(holeTransEnv, fluteFiniteClamp(padTransient, 0.0, 1.25, 0.72));
        if (useXdl) pendingXdlSwitch = true;
        coeffCountdown = 0;
    }

    // Decoupled physical tongue articulation event (independent of tonehole fingering switches!)
    void triggerTongueEvent(double contactForce, double releaseMs, double burstStrength) noexcept {
        const double cf = fluteFiniteClamp(contactForce, 0.0, 1.0, 0.0);
        const double rMs = fluteFiniteClamp(releaseMs, 2.0, 22.0, 4.5);
        tongueGateDecay = std::exp(-1.0 / (std::max(1.8, rMs * 0.55) * 0.001 * sampleRate));
        tongueDecay     = std::exp(-1.0 / (std::max(6.0, rMs * 1.8) * 0.001 * sampleRate));
        tongueGateEnv   = std::max(tongueGateEnv, cf * 0.92);
        tongueBurstEnv  = std::max(tongueBurstEnv, fluteFiniteClamp(burstStrength, 0.0, 1.5, 0.0));
        attackInstabEnv = std::max(attackInstabEnv, 0.35 + 0.50 * cf);
        coeffCountdown  = 0;
    }

    void triggerAttack(double vel = 0.8, double gainMult = 1.0, double colorMult = 1.0) noexcept {
        attackVel = fluteFiniteClamp(vel, 0.15, 1.0, 0.8);
        velSmooth = attackVel;
        stochGain = fluteFiniteClamp(gainMult, 0.45, 1.85, 1.0);
        stochColor = fluteFiniteClamp(colorMult, 0.72, 1.35, 1.0);
        // Tongue-release articulation: brief initial occlusion (~5.5 ms) -> pressure burst + jet instability
        tongueGateEnv   = 0.55 + 0.35 * attackVel;
        tongueBurstEnv  = 1.0;
        attackInstabEnv = 0.75 + 0.25 * attackVel;
        holeTransEnv    = 0.0;
        // Shakuhachi muraiki explosive onset scales nonlinearly with attack velocity
        const double murNorm = std::clamp((attackVel - 0.32) / 0.68, 0.0, 1.0);
        muraikiEnv = murNorm * std::sqrt(murNorm);
        coeffCountdown = 0;
    }

    void triggerLegato(double vel, double articScale, double gainMult = 1.0, double colorMult = 1.0, bool useXdl = true) noexcept {
        attackVel = fluteFiniteClamp(vel, 0.15, 1.0, 0.8);
        stochGain = fluteFiniteClamp(gainMult, 0.45, 1.85, 1.0);
        stochColor = fluteFiniteClamp(colorMult, 0.72, 1.35, 1.0);
        const double a = fluteFiniteClamp(articScale, 0.0, 1.0, 0.0);
        // Decoupled flute legato: ALWAYS triggers crisp finger-hole transition;
        // ONLY triggers tongue gate & chiff when articScale > 0.05 (so pure slurs stay genuinely slurred!)
        holeTransEnv = std::max(holeTransEnv, 0.65 + 0.35 * a);
        if (a > 0.05) {
            tongueGateEnv   = std::max(tongueGateEnv, 0.18 + 0.62 * a);
            tongueBurstEnv  = std::max(tongueBurstEnv, 0.22 + 0.78 * a);
            attackInstabEnv = std::max(attackInstabEnv, 0.20 + 0.58 * a);
            const double murNorm = std::clamp((attackVel - 0.45) / 0.55, 0.0, 1.0);
            muraikiEnv = std::max(muraikiEnv, a * murNorm * murNorm * 0.65);
        } else {
            // Pure slurred finger change: brief acoustic jet re-settlement without tongue occlusion
            attackInstabEnv = std::max(attackInstabEnv, 0.18);
        }
        if (useXdl) pendingXdlSwitch = true;
        coeffCountdown = 0;
    }

    [[nodiscard]] double process(double activeHz, double breathEnv, double force, double tone,
                                 double damping, double clickEnv, double bowDrift,
                                 double pinkNoise, double sympSignal,
                                 const ExpertParams& ex,
                                 double extExcite = 0.0) noexcept {
        breathEnv  = fluteFiniteClamp(breathEnv, 0.0, 2.0, 0.0);
        force      = fluteFiniteClamp(force, 0.0, 1.0, 0.5);
        tone       = fluteFiniteClamp(tone, 0.0, 1.0, 0.5);
        damping    = fluteFiniteClamp(damping, 0.0, 1.0, 0.25);
        clickEnv   = fluteFiniteClamp(clickEnv, 0.0, 2.0, 0.0);
        bowDrift   = fluteFiniteClamp(bowDrift, 0.5, 1.5, 1.0);
        pinkNoise  = fluteFiniteClamp(pinkNoise, -4.0, 4.0, 0.0);
        sympSignal = fluteFiniteClamp(sympSignal, -4.0, 4.0, 0.0);
        extExcite  = fluteFiniteClamp(extExcite, -4.0, 4.0, 0.0);

        if (breathEnv < 1.0e-5 && std::abs(extExcite) < 1.0e-5 && activityEnv < 1.0e-6) {
            lastOut = 0.0;
            activityEnv = 0.0;
            prevBreathEnv = 0.0;
            return 0.0;
        }

        const double hz       = fluteFiniteClamp(activeHz, 55.0, 0.30 * sampleRate, 440.0);
        const double jetNoise = fluteFiniteClamp(ex.fluteJetNoise, 0.0, 0.60, 0.14);
        const double jRatio   = fluteFiniteClamp(ex.fluteJetRatio, 0.14, 0.68, 0.48);
        const double th       = fluteFiniteClamp(ex.boreTonehole, 0.0, 1.0, 0.20);

        // Smoothly approach full edge exposure before the strongest
        // muraiki bursts so normal bamboo playing retains lip shading.
        if (coeffCountdown <= 0) {
            const double n = std::clamp((jetNoise - 0.16) / 0.13, 0.0, 1.0);
            const double holes = std::clamp((th - 0.10) / 0.18, 0.0, 1.0);
            cUtaguchi = n * n * (3.0 - 2.0 * n) * (0.45 + 0.55 * holes);
            const double r = std::clamp((hz - 380.0) / 420.0, 0.0, 1.0);
            cUpper = r * r * (3.0 - 2.0 * r) * (1.0 - cUtaguchi);
        }

        // Smoothly track MIDI velocity & instantaneous pressure derivative (detects breath spikes for muraiki!)
        velSmooth = velSmoothAlpha * velSmooth + (1.0 - velSmoothAlpha) * attackVel;
        const double dBreath = std::max(0.0, breathEnv - prevBreathEnv) * sampleRate;
        prevBreathEnv = breathEnv;
        if (cUtaguchi > 0.15 && dBreath > 6.0 && force > 0.55) {
            const double spike = std::clamp((dBreath - 6.0) * 0.015 * force, 0.0, 0.45);
            muraikiEnv = std::max(muraikiEnv, spike);
        }

        // Slow & medium SR-invariant Ornstein-Uhlenbeck organic embouchure/jet wander
        const double wRand1 = eddyRng.nextBipolar() * 1.7320508; // unit variance
        const double wRand2 = eddyRng.nextBipolar() * 1.7320508;
        embWanderSlow = flushDenormal(embWanderSlowA * embWanderSlow + embWanderSlowB * wRand1);
        embWanderMed  = flushDenormal(embWanderMedA  * embWanderMed  + embWanderMedB  * wRand2);
        const double wSlow = std::clamp(embWanderSlow, -2.2, 2.2) * 0.45; // roughly [-1, +1]
        const double wMed  = std::clamp(embWanderMed,  -2.2, 2.2) * 0.45;

        // 1. Blowing pressure -> Bernoulli jet exit velocity U_j ~ sqrt(p_mouth)
        //    Coupled continuously to force, MIDI velocity, breath envelope, performer oral cavity, and tongue valve.
        const double voiceEnvRaw = std::sqrt(std::clamp(breathEnv, 0.0, 1.0));
        const double hasBreath   = std::clamp(breathEnv * 8.0, 0.0, 1.0);
        // Physical tongue occlusion valve: decoupled from tonehole fingering!
        const double perfOralScale = perfDrive.active ? std::clamp(perfDrive.oralPressureScale, 0.0, 2.0) : 1.0;
        const double perfTongueOpen = perfDrive.active ? std::clamp(perfDrive.tongueOpening, 0.0, 1.0) : 1.0;
        const double perfTongueBurst = perfDrive.active ? std::clamp(perfDrive.tongueBurst, 0.0, 1.5) : 0.0;
        const double stochEmbBias = std::clamp((stochColor - 1.0) * 0.75 + (stochGain - 1.0) * 0.25, -0.35, 0.35);
        const double embFocusEff = std::clamp(
            (perfDrive.active ? perfDrive.embouchureFocus : 0.0) + stochEmbBias, -1.0, 1.0);
        const double meriKariExt = perfDrive.active ? std::clamp(perfDrive.meriKariOffset, -1.0, 1.0) : 0.0;
        const double effTongueBurst = std::max(tongueBurstEnv, perfTongueBurst);

        const double perfAirScale = perfDrive.active ? (perfOralScale * perfTongueOpen) : 1.0;
        const double perfAirGate  = perfDrive.active ? std::clamp(perfAirScale, 0.0, 1.0) : 1.0;
        const double tongueGateMul = perfDrive.active
            ? perfTongueOpen
            : std::clamp(1.0 - 0.78 * tongueGateEnv, 0.08, 1.0);
        const double voiceEnv = voiceEnvRaw * tongueGateMul;

        const double forcePress  = 0.92 + 0.34 * force;       // 0.10->0.95, 0.18->0.98, 0.65->1.14, 0.96->1.25
        const double velPress    = 0.91 + 0.23 * velSmooth;   // 0.35->0.99, 0.72->1.08, 0.85->1.11, 0.98->1.14
        const double envPress    = 0.92 + 0.08 * voiceEnvRaw; // smooth attack/release pressure ramp
        const double tongueSurge = 1.0 + (0.20 * effTongueBurst + 0.30 * muraikiEnv * cUtaguchi) * attackVel;
        const double driftMul    = std::clamp(bowDrift, 0.86, 1.14);
        const double pMouthInst  = std::clamp(forcePress * velPress * envPress * std::max(0.0, perfOralScale) * tongueSurge * driftMul, 0.56, 1.85);
        const double uJetTarget  = std::sqrt(pMouthInst);
        uJetSmooth = flushDenormal(uJetAlpha * uJetSmooth + (1.0 - uJetAlpha) * uJetTarget);
        const double uJet = uJetSmooth; // Dimensionless jet velocity U_j (~0.97 pp .. ~1.03-1.11 mf .. ~1.19 ff)

        // 2. Coupled Shakuhachi Meri/Kari embouchure angle (-1 = deep meri, 0 = neutral, +1 = open kari)
        //    Driven continuously by blowing velocity U_j, tone, breath envelope, performer meri/kari, and wander.
        const double dynNorm  = std::clamp((uJet - 1.105) * 9.5 + (tone - 0.56) * 0.50 + meriKariExt, -1.0, 1.0);
        const double embAngle = cUtaguchi * std::clamp(dynNorm + 0.20 * wSlow - 0.22 * (1.0 - voiceEnvRaw), -1.0, 1.0);
        const double meriAmt  = std::max(0.0, -embAngle); // 0..1 lip shading / downward tilt
        const double kariAmt  = std::max(0.0,  embAngle); // 0..1 open bright / upward tilt
        // Slow lip shading changes both the end correction and the jet path.
        // Leave fast turbulent motion out of the propagation delay.
        const double movement = fluteFiniteClamp(ex.humanize, 0.0, 1.0, 0.0);
        const double embPitchAngle = cUtaguchi * std::clamp(dynNorm + movement * wSlow
                                                          - 0.16 * (1.0 - voiceEnvRaw), -1.0, 1.0);
        const double meriPitch = std::max(0.0, -embPitchAngle);
        const double kariPitch = std::max(0.0,  embPitchAngle);

        // Continuous Shakuhachi pitched <-> unpitched coherence continuum (smooth, branch-free!):
        //   - At normal playing mf/ff (coherence = 1.0), bore locks strongly into pitched bamboo core
        //   - At deep meri, very soft pp, or low breathCoherence, smoothstep cohJetGain crosses cleanly
        //     to strictly 0.0 at coh=0 (zero self-oscillation; passive bore excited by breath dipole only!)
        const double baseCoh = perfDrive.active ? std::clamp(perfDrive.breathCoherence, 0.0, 1.0) : manualBreathCoherence;
        const double autoMeriUnpitch = cUtaguchi * std::clamp((meriAmt - 0.58) / 0.42, 0.0, 1.0)
                                       * std::clamp((0.38 - force) / 0.30, 0.0, 1.0) * 0.52;
        const double focusUnpitch = cUtaguchi * std::max(0.0, -embFocusEff) * 0.32;
        const double effCoherence = std::clamp(baseCoh - autoMeriUnpitch - focusUnpitch, 0.0, 1.0);
        lastCoherence = effCoherence;

        // Pressure-coupled jet propagation delay ratio: tau_j = W / (c_p * U_j)
        // Strictly inside [0.14, 0.595] -> zero multiphonic split at pp, full physical overblow at high U_j!
        const double wEffScale = 1.0 + cUtaguchi * (0.014 * meriPitch - 0.008 * kariPitch);
        cEffJetRatio = std::clamp((jRatio * wEffScale) / std::max(0.70, uJet), 0.14, 0.595);

        // Preserve the open-edge response for muraiki and blend out the
        // lip plate as the exposed bamboo edge takes over.
        const double transverse = perfDrive.active
            ? fluteFiniteClamp(1.0 - 5.0 * ex.fluteMuraiki, 0.0, 1.0, 0.0) * (1.0 - cUtaguchi) : 0.0;

        if (coeffCountdown <= 0) {
            coeffCountdown = 8;

            // Register zones: warm airy low (<370 Hz), singing mid, airy-warm high (>640 Hz)
            cRegLow  = std::clamp((390.0 - hz) / 140.0, 0.0, 1.0);
            cRegHigh = std::clamp((hz - 640.0) / 540.0, 0.0, 1.0);

            // Bore open-end & wall-loss cutoff:
            //   - Concert flute: warm woody low, singing mid, warm silvery high (retains H2/H3 warmth -> non-whistle!)
            //   - Shakuhachi: porous bamboo damping + meri shading darkens, kari opens; eliminates brassy high-register buzz!
            const double shakHiWarmth = 1.0 - cUtaguchi * (0.34 + 0.34 * cRegHigh + 0.22 * meriAmt - 0.14 * kariAmt);
            const double fltRegShape  = 1.0 - 0.06 * cRegLow - 0.06 * cRegHigh + 0.10 * embFocusEff;
            const double dynBright    = 0.86 + 0.65 * std::clamp(uJet - 0.92, 0.0, 0.32);
            const double endCutMul    = (4.4 + 10.6 * tone + 2.8 * th) * (1.15 - 0.48 * damping)
                                        * shakHiWarmth * fltRegShape * dynBright * (1.0 - 0.44 * cUpper);
            const double endCut = std::clamp(hz * endCutMul, 800.0, std::min(7200.0, 0.41 * sampleRate));
            cEndAlpha = std::exp(-kTwoPi * endCut / sampleRate);

            cW0 = kTwoPi * hz / sampleRate;
            const double lpDelay = onePolePhaseDelaySamples(cEndAlpha, cW0);
            cMagF0 = (1.0 - cEndAlpha)
                / std::sqrt(std::max(1.0e-12, 1.0 - 2.0 * cEndAlpha * std::cos(cW0) + cEndAlpha * cEndAlpha));

            cBaseEndRefl = fluteFiniteClamp(ex.fluteEndRefl * (1.0 - 0.14 * damping), 0.30, 0.92, 0.56);

            // Exact closed-loop describing-function embouchure phase compensation:
            auto calcJetPhaseSamples = [&](double ratio) noexcept {
                const double fw = std::clamp((ratio - 0.24) / 0.10, 0.0, 1.0);
                const double dPhi = std::clamp(kTwoPi * (ratio - 0.50), -1.12, 1.12);
                const double M = 1.0 / std::max(cMagF0, 0.55);
                const double sinD = std::sin(dPhi);
                const double cosD = std::cos(dPhi);
                const double rEff = std::max(0.22, cBaseEndRefl - 0.048);
                const double disc = std::max(0.0, M * M - rEff * rEff * sinD * sinD);
                const double gEff = std::max(0.02, -rEff * cosD + std::sqrt(disc));
                return fw * (std::atan2(gEff * sinD, rEff + gEff * cosD) / cW0);
            };
            const double uRef       = 1.07 + 0.008 * cUtaguchi;
            const double refRatio   = std::clamp(jRatio / uRef, 0.14, 0.595);
            const double fullComp   = calcJetPhaseSamples(cEffJetRatio);
            const double refComp    = calcJetPhaseSamples(refRatio);
            const double uncompFrac = 0.28 + 0.10 * cUtaguchi;
            cNomPhaseComp = lpDelay + (1.0 - uncompFrac) * fullComp + uncompFrac * refComp;

            // Jet shear-layer LPF (warmer in shakuhachi upper register -> zero brassy/reedy buzz!)
            const double shearMul = (3.6 + 1.35 * tone) * (1.0 - 0.45 * cUpper)
                                    * (1.0 - cUtaguchi * (0.22 + 0.24 * cRegHigh + 0.12 * meriAmt - 0.06 * kariAmt));
            const double shearCut = std::clamp(hz * shearMul, 220.0, std::min(5400.0, 0.39 * sampleRate));
            cJetShearAlpha = std::exp(-kTwoPi * shearCut / sampleRate);
            cJetShearDelay = onePolePhaseDelaySamples(cJetShearAlpha, cW0);
            const double magShear = (1.0 - cJetShearAlpha)
                / std::sqrt(std::max(1.0e-12, 1.0 - 2.0 * cJetShearAlpha * std::cos(cW0) + cJetShearAlpha * cJetShearAlpha));
            cJetShearInvMag = std::clamp(1.0 / std::max(magShear, 0.72), 1.0, 1.25);

            outHp.setParams(std::clamp(hz * (0.72 + 0.16 * th), 42.0, 0.35 * sampleRate), 0.707, sampleRate);

            // Shorter resonating lengths place the upper partials beyond
            // the effective passband of the open holes. Keep the local jet
            // sound separate from this path and out of the tuning loop.
            const double vent = std::clamp((hz - 315.0) / 180.0, 0.0, 1.0);
            const double midLoss = transverse * vent * (1.0 - cUpper);
            // A softer jet spreads at the lip plate and radiates fewer
            // upper partials, especially on the long fingerings.
            const double diffuse = transverse * std::clamp((0.72 - velSmooth) / 0.45, 0.0, 1.0);
            const double cutoff = std::max((1.47 + 0.18 * transverse * cRegHigh) * hz,
                7100.0 / (1.0 + 5.2 * cUpper + 2.6 * cUtaguchi + 5.2 * midLoss + 3.8 * diffuse));
            apertureLp.setParams(std::min(cutoff, 0.40 * sampleRate), 0.71, sampleRate);

            // Chiff & Strouhal jet-edge air resonators (band-shaped below ~3.4 kHz -> woody/airy, zero >4k hiss!)
            const double chiffHz = std::clamp(hz * (2.10 + 1.10 * tone) * stochColor * (1.0 - 0.20 * cUtaguchi),
                                              920.0, std::min(3350.0, 0.35 * sampleRate));
            chiffBp.setParams(chiffHz, 2.1 - 0.45 * cUtaguchi, sampleRate);

            // High-register Concert Flute air halo stays warm & silvery (1.8..3.1 kHz, Q slightly broader!)
            const double airFloor = 760.0 + cUtaguchi * (240.0 + 1300.0 * velSmooth * velSmooth);
            const double edgeAirHz = std::clamp(
                (hz * (1.75 + 0.80 * uJet + 0.45 * tone) * (1.0 - 0.24 * cUtaguchi * (0.5 + 0.5 * meriAmt)))
                * (1.0 - 0.15 * (1.0 - cUtaguchi) * cRegHigh),
                airFloor, std::min(3100.0, 0.34 * sampleRate));
            const double edgeAirQ = std::clamp(1.20 + 0.20 * (1.0 - cUtaguchi) - 0.25 * (1.0 - cUtaguchi) * cRegHigh, 0.80, 1.60);
            jetEdgeBp.setParams(edgeAirHz, edgeAirQ, sampleRate);
        }
        --coeffCountdown;

        // 3. Per-sample bore & jet waveguide delays (exact meri/kari lip-coverage end-correction!)
        const double period = sampleRate / hz;
        const double meriEndCorrSamples = cUtaguchi * (0.0035 * meriPitch - 0.0025 * kariPitch) * period;
        // A newly released jet covers more of the embouchure hole until
        // the stream focuses. Lengthen the bore by at most half a percent.
        const double lipCover = transverse * 0.005 * std::min(1.0, effTongueBurst) * period;
        cPhaseDelayComp = cNomPhaseComp - meriEndCorrSamples - lipCover;
        const double maxBoreD = std::max(2.5, static_cast<double>(boreDelay.mask - 6u));
        const double maxJetD  = std::max(2.0, static_cast<double>(jetDelay.mask - 6u));
        cBoreD = fluteFiniteClamp(period - 1.0 - cPhaseDelayComp, 2.0, maxBoreD, 80.0);
        cJetD  = fluteFiniteClamp(period * cEffJetRatio - cJetShearDelay, 1.5, maxJetD, 25.0);
        if (pendingXdlSwitch) {
            boreXdl.switchTo(cBoreD);
            jetXdl.switchTo(cJetD);
            pendingXdlSwitch = false;
        }

        // Decay articulation & transient envelopes
        tongueGateEnv   = flushDenormal(tongueGateEnv   * tongueGateDecay);
        tongueBurstEnv  = flushDenormal(tongueBurstEnv  * tongueDecay);
        attackInstabEnv = flushDenormal(attackInstabEnv * attackInstabDecay);
        holeTransEnv    = flushDenormal(holeTransEnv    * holeTransDecay);
        muraikiEnv      = flushDenormal(muraikiEnv      * muraikiDecay);

        // Track external pluck/bow excitation smoothly (separate from breathEnv -> monotonic release!)
        const double absExt = std::abs(extExcite);
        if (absExt > 1.0e-5) {
            extDriveEnv = flushDenormal(extDriveEnv + (1.0 - extDriveEnv) * extEnvAttack);
        } else {
            extDriveEnv = flushDenormal(extDriveEnv * extEnvDecay);
        }

        // 4. Open-open bore reflection through 1-pole lowpass (NO in-loop DC blocker -> 0 ct bass error!)
        const double boreRaw = boreXdl.read(boreDelay, cBoreD);
        endLpState = flushDenormal(cEndAlpha * endLpState + (1.0 - cEndAlpha) * boreRaw);
        const double boreRefl = endLpState;

        // 5. Jet momentum, integrated SR-invariant turbulence & dynamic labium-edge interaction
        const double holeLoss = 1.0 - 0.085 * holeTransEnv;
        // Continuous shakuhachi breath-to-tone scaling: pp/meri stays gently near threshold (airy hollow tone),
        // while ff/kari drives a strong, forceful, coherent bamboo core!
        const double shakDynScale = 1.0 - cUtaguchi * (0.035 * meriAmt - 0.065 * kariAmt);
        // Transverse volume flux scales with opening * sqrt(pressure).
        // As the jet decelerates at release it spreads and loses
        // coupling. A tongue burst briefly collimates the emerging jet.
        const double focus = std::min(1.0, 3.0 * attackInstabEnv);
        const double capture = perfAirGate + focus * (1.0 - perfAirGate);
        const double jetFlow = std::sqrt(perfOralScale) * tongueGateMul * capture;
        // The exposed edge retains pressure-dependent spill past the bore.
        const double jetCapture = jetFlow + cUtaguchi * (perfOralScale * tongueGateMul * perfAirGate - jetFlow);
        const double tongueDrive = (1.0 - cUtaguchi) * std::max(attackInstabEnv, effTongueBurst);
        const double pBreath = (0.40 + 0.24 * force) * (0.91 + 0.14 * velSmooth) * jetCapture
                               * (voiceEnvRaw + 0.38 * effTongueBurst * attackVel * (0.75 + 0.25 * stochGain))
                               * driftMul * shakDynScale * (1.0 + 0.70 * tongueDrive);

        // SR-normalized internal turbulent source (pinkNoise + internal filtered white eddy noise)
        const double wTurbRaw = eddyRng.nextBipolar();
        turbLpState = flushDenormal(cTurbLpAlpha * turbLpState + (1.0 - cTurbLpAlpha) * wTurbRaw);
        const double airSrc = (pinkNoise * 0.58 + turbLpState * 0.92) * cNoiseSrNorm;

        // Cook PhISEM discrete breath-eddy vortex packets (rate & intensity scale with U_j, jetNoise & perfAirGate)
        if (breathEnv > 1.0e-4 && perfAirGate > 1.0e-4) {
            const double eddyLambda = (260.0 + 1350.0 * pBreath * uJet) * (0.35 + 1.45 * jetNoise + 0.45 * cUtaguchi) * perfAirGate;
            const double eddyPEv = std::min(0.45, eddyLambda / sampleRate);
            if (eddyRng.nextUnipolar() < eddyPEv) {
                const double eddyBurst = (0.34 + 0.52 * std::min(1.2, pBreath * 1.4))
                                         * (1.0 + 1.65 * muraikiEnv * cUtaguchi + 0.65 * (1.0 - effCoherence))
                                         * perfAirGate;
                eddyGrain += eddyRng.nextBipolar() * eddyBurst;
            }
        }
        eddyGrain = flushDenormal(eddyGrain * eddyDecay);

        // Resonant labium chiff ("tu-chiff" erupts right as tongue releases occlusion, key-pad puff on finger change)
        const double chiffBpOut = chiffBp.processBandpass(airSrc + eddyGrain * 0.45) * chiffBp.k;
        const double muraikiBurst = cUtaguchi * muraikiEnv * (0.72 + 1.05 * attackVel) * voiceEnvRaw * perfAirGate;
        const double tongueReleaseGate = perfDrive.active
            ? perfTongueOpen
            : std::clamp(1.0 - 0.80 * tongueGateEnv, 0.10, 1.0);
        const double chiffJet = chiffBpOut * (
            effTongueBurst * tongueReleaseGate * (0.18 + 0.24 * force * attackVel) * (0.48 + 1.40 * jetNoise) * stochGain
            + holeTransEnv * 0.16 * (0.45 + jetNoise)
            + muraikiBurst * 0.75
        ) * perfAirGate;

        // Strouhal jet-edge turbulent dipole air (modulated by instantaneous jet-edge crossing!)
        const double edgeAirBp = jetEdgeBp.processBandpass(airSrc + eddyGrain * 0.35) * jetEdgeBp.k;

        // Register-coupled airiness: warm woody low, singing mid, aerated silvery Concert Flute high (anti-whistle!)
        const double regAirScale = 1.0 + 0.35 * cRegLow + 0.42 * cRegHigh;
        // Organic breath-stream turbulence modulation (breaks static sustain, stronger on shakuhachi!)
        const double turbBreathMod = 1.0 + (0.15 + 0.26 * cUtaguchi) * wMed + 0.22 * cUtaguchi * wSlow;
        // Continuous Shakuhachi pitched <-> unpitched breath bloom as effCoherence drops
        const double unpitchAirBoost = 1.0 + 1.45 * (1.0 - effCoherence);
        const double shakSustainAir = (1.0 + cUtaguchi * (0.05 + 0.22 * meriAmt - 0.10 * kariAmt)) * unpitchAirBoost;
        const double shakMuraikiAir = 1.0 + cUtaguchi * (1.60 * muraikiEnv);
        // Attack-onset heightened jet instability before standing wave locks
        const double instabBoost = 1.0 + (0.60 + 0.75 * cUtaguchi) * attackInstabEnv;

        // 6. Embouchure jet waveguide + dynamic labium-edge offset & Bickley sech^2(y/b) interaction
        const double jetFb = fluteFiniteClamp(ex.fluteJetFb, 0.15, 0.90, 0.52);
        const double turbInLoopScale = (1.0 - 0.48 * cUtaguchi * kariAmt) * (1.0 + 0.28 * cUtaguchi * meriAmt);
        const double jetTurbLoop = ((
            edgeAirBp * (0.15 + 0.32 * jetNoise) * regAirScale * shakSustainAir * shakMuraikiAir * turbBreathMod * instabBoost * turbInLoopScale
            + eddyGrain * (0.040 + 0.080 * jetNoise) * shakSustainAir * shakMuraikiAir
        ) * (0.45 + 0.55 * voiceEnv)
          + airSrc * (clickEnv * (0.10 + 0.12 * force) + effTongueBurst * (0.10 + 0.14 * attackVel)
                      + holeTransEnv * 0.09 + muraikiBurst * 0.72)
          + chiffJet * 0.85) * perfAirGate;

        // Only a fraction of free shear turbulence travels coherently
        // across the gap. The rest radiates locally at the edge.
        const double jetIn = -jetFb * boreRefl + jetTurbLoop * (1.0 - 0.24 * cUpper - 0.54 * cUtaguchi);
        jetDelay.write(flushDenormal(std::clamp(jetIn, -2.5, 2.5)));
        const double jRaw = jetXdl.read(jetDelay, cJetD);
        jetShearLp = flushDenormal(cJetShearAlpha * jetShearLp + (1.0 - cJetShearAlpha) * jRaw);

        // Dynamic jet-edge offset relative to labium:
        const double regNorm = std::clamp((hz - 260.0) / 720.0, 0.0, 1.0);
        const double baseLabOff = (0.036 + 0.118 * tone + 0.024 * embFocusEff) * (0.78 + 0.28 * uJet)
                                  * (1.06 - 0.06 * regNorm);
        const double wanderOff = (0.012 + 0.032 * cUtaguchi) * wSlow
                                 + (0.014 + 0.026 * cUtaguchi) * attackInstabEnv * wMed
                                 - cUtaguchi * (0.030 * meriAmt - 0.022 * kariAmt);
        const double labOff = std::clamp(baseLabOff + wanderOff, 0.018, 0.185);

        // Jet gain slope: expressive singing flute core; softer wide-edge profile on shakuhachi upper register
        const double shakSlopeTrim = 1.0 - cUtaguchi * (0.04 + 0.09 * cRegHigh + 0.025 * meriAmt - 0.035 * kariAmt);
        const double jetSlope = (3.12 + 0.95 * tone + 0.42 * std::clamp(uJet - 1.02, -0.15, 0.25) + 0.25 * embFocusEff)
                                * cJetShearInvMag * shakSlopeTrim;
        const double thOff      = std::tanh(jetSlope * labOff);
        const double jetTanh    = std::tanh(jetSlope * (jetShearLp + labOff));
        const double jetSigmoid = jetTanh - thOff;

        // Instantaneous jet-on-edge impingement sech^2(y/b) = 1 - tanh^2(y/b):
        const double jetAtEdge = 0.24 + 0.76 * std::max(0.0, 1.0 - jetTanh * jetTanh);

        // In-loop labium turbulent dipole injected DIRECTLY into the bore waveguide so air resonates at bore modes!
        // When effCoherence == 0 (Shakuhachi pure unpitched whisper), cohJetGain == 0.0 strictly and ONLY
        // boreAirDipole excites the passive bamboo bore!
        const double boreAirDipole = edgeAirBp * jetAtEdge * voiceEnv * perfAirGate
                                     * (0.064 + 0.145 * jetNoise) * regAirScale * shakSustainAir * shakMuraikiAir * turbBreathMod;

        // Smoothstep coherent jet gain: strictly 0.0 at effCoherence == 0 (zero self-oscillation!), 1.0 at 1.0!
        const double cohJetGain = effCoherence * effCoherence * (3.0 - 2.0 * effCoherence);
        const double boreGainScale = 0.55 + 0.95 * (1.0 - cBaseEndRefl);
        const double jetOut = pBreath * boreGainScale * cohJetGain * jetSigmoid;

        // 7. Smooth bore reflection + quadratic labium vortex shedding loss (Verge/Fabre/Hirschberg 1997)
        const double extEndRefl = std::clamp(0.958 - 0.12 * damping, 0.70, 0.982);
        const double extBlend = extDriveEnv * (1.0 - hasBreath * perfAirGate);
        const double endRefl = (cBaseEndRefl * holeLoss) + (extEndRefl - cBaseEndRefl * holeLoss) * extBlend;

        const double vortexCoeff = 0.045 + 0.024 * cUtaguchi;
        const double vortexLoss = -vortexCoeff * boreRefl * std::abs(boreRefl);
        const double boreWrite = endRefl * boreRefl + vortexLoss
                                 + (jetOut + boreAirDipole) * hasBreath
                                 + extExcite * 0.45 + sympSignal * 0.035;
        boreDelay.write(flushDenormal(paspSoftClamp(boreWrite, 1.35, 0.90)));

        // 8. Complementary open-end + embouchure radiation (warm H2/H3 in high flute register -> zero whistle!)
        const double jt0 = std::tanh(jetSlope * jetShearLp);
        const double labiumEdgeRaw = -(jt0 * jt0);
        embEdgeLp = flushDenormal(cJetShearAlpha * embEdgeLp + (1.0 - cJetShearAlpha) * labiumEdgeRaw);
        const double labiumRegKeep = (1.0 - 0.20 * regNorm) * (1.0 - 0.28 * cUtaguchi * cRegHigh);
        const double edgeExposure = 1.0 - cUtaguchi * (0.32 + 0.18 * meriAmt - 0.22 * kariAmt - 0.15 * wSlow);
        // Lip coverage varies with the jet speed. A relaxed embouchure
        // exposes less of the asymmetric (even-harmonic) edge source.
        const double edgeFocus = 1.0 + transverse * std::clamp(1.6 * (uJet - 1.08)
                               + 0.35 * embFocusEff + 0.16 * movement * wMed, -0.32, 0.20);
        const double labiumRadW = (0.90 + 0.52 * tone) * labiumRegKeep * cohJetGain * edgeExposure * edgeFocus;
        const double embEdgeRad = embEdgeLp * (labiumRadW * pBreath * boreGainScale * hasBreath);

        const double radNorm = 1.0 / std::sqrt(std::max(0.18, 1.0 - endRefl * endRefl));
        const double hiRegLevelBal = 1.0 - 0.18 * cRegHigh;
        const double boreRad = ((boreRaw - endRefl * endLpState) * (0.54 * radNorm) + 0.34 * boreRaw + embEdgeRad) * hiRegLevelBal;

        // Coupled direct embouchure dipole air (cleanly zeroed when tongueOpening==0 or oralPressureScale==0!)
        const double directAir = (edgeAirBp * jetAtEdge * breathEnv
                                  * (0.052 + 0.112 * jetNoise) * regAirScale * shakSustainAir * shakMuraikiAir * turbBreathMod
                                  + eddyGrain * jetAtEdge * (0.018 + 0.040 * jetNoise) * breathEnv * shakSustainAir * shakMuraikiAir) * perfAirGate
                                 + chiffJet * (0.82 + 0.72 * cUtaguchi);

        // Wide exposed utaguchi: shed air continues after lock, with
        // the same impingement and lip shading as the in-bore dipole.
        const double openAir = cUtaguchi * edgeAirBp * (0.48 + 0.52 * jetAtEdge)
                             * voiceEnv * perfAirGate * shakSustainAir * turbBreathMod
                             * (0.10 + 0.38 * velSmooth * velSmooth + 0.42 * muraikiEnv);
        // The free part of a transverse jet radiates around the lip
        // plate. A smaller share reaches the edge as the bore takes hold.
        const double spill = transverse * edgeAirBp * (0.62 + 0.38 * jetAtEdge)
                           * voiceEnv * perfAirGate * turbBreathMod * jetNoise * velSmooth
                           * (2.6 + 1.8 * cUpper + 10.0 * attackInstabEnv);
        // A pad change interrupts projection briefly. Smooth the change
        // before radiation so it cannot step the waveform at a note edge.
        const double target = perfAirGate * std::clamp(
            1.0 + 0.95 * (velSmooth - 0.80) + 0.28 * movement * wMed
            - 0.36 * holeTransEnv - 0.32 * attackInstabEnv, 0.20, 1.30);
        projection = flushDenormal(projection + (1.0 - uJetAlpha) * (target - projection));
        const double radiatedGain = 1.0 + transverse * (projection - 1.0);
        const double radiated = apertureLp.processLowpass(boreRad * radiatedGain);
        // The short puff at tongue release escapes around the lip
        // plate even while the standing wave is still building up.
        const double puff = (1.0 - cUtaguchi) * effTongueBurst * tongueReleaseGate * perfAirGate;
        const double lipAir = directAir * (1.15 + 2.10 * cUpper)
                            + chiffBpOut * puff * (0.85 + 0.65 * attackVel);
        const double filtered = outHp.processHighpass(dcBore.process(radiated * 2.48) + lipAir + openAir + spill);
        // Taper residual filter energy over the last part of the closing valve.
        const double out = perfAirGate == 0.0 ? 0.0 : filtered * std::min(1.0, 8.0 * perfAirGate);
        lastOut = out;
        activityEnv = flushDenormal(std::max({ std::abs(out), std::abs(extExcite), activityEnv * actEnvDecay }));
        return out;
    }
};

} // namespace chimerax::dsp

#include "pasp_bowed.hpp"
#include "pasp_reed.hpp"
#include "pasp_brass.hpp"
