#pragma once
#include "cubic_delay.hpp"
#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "zdf_svf.hpp"
#include <algorithm>
#include <array>
#include <cmath>

#include "brass_drive.hpp"
#include "coupled_low_brass.hpp"
#include "low_brass_bell.hpp"
#ifdef CHIMERAX_MOUTH_STUDY
#include "trumpet_mouth.hpp"
#include "coupled_trumpet.hpp"
#endif

namespace chimerax::dsp {

// ============================================================================
// 4. PASP LIP-REED + FLARED BRASS BELL HORN (Smith / Cook TBone / Adachi-Sato / Hirschberg)
//    - Outward-striking 2nd-order LP mass-spring Lip-Reed valve with viscoelastic Kelvin-Voigt
//      lip-to-lip collision damping, pressure-dependent aperture bias, and Bernoulli flow corner
//    - Partial lip-bore resonance independence: finite neuromuscular lip settling into bore
//      impedance slot + continuous embouchure drift + tongue-seal -> release articulation
//    - Raised brassLipTension range (0.70..4.0) for real harmonic overblowing / lip slurs!
//    - 2-stage SR-invariant flared bell dispersion allpasses + complementary bell reflection /
//      transmission crossover with high-register reflection floor (dark Horn never stifles!)
//    - True SR-invariant characteristic Burgers wave steepening p(t - D0 + tau * p_ctrl(t)):
//      pressure-dependent convective shock steepening (even+odd brass N-wave, zero square-wave
//      peak crushing, dramatic pp->ff cuivre bloom, identical across 1x/2x/4x OS!)
//    - Instrument-specific physically fixed bell termination & dynamic radiation ceiling
//      (Horn hand-in-bell pp->ff bloom, Trombone wide-bore growl, Trumpet heroic brilliance)
//    - ZERO pitch oscillator!
// ============================================================================
struct PaspBrassHorn {
    CoupledLowBrass lower;
    LowBrassBell lowerBell;
    bool lowerActive = false;
#ifdef CHIMERAX_MOUTH_STUDY
    TrumpetMouth mouth;
    CoupledTrumpet coupled;
    bool useCoupled = false;
#endif
    double sampleRate = 48000.0;
    CubicDelayLine boreDelay;
    CubicDelayLine burgersDelay; // Dedicated SR-invariant characteristic Burgers propagation delay
    ZdfSvf lipFilter;      // 2nd-order mass-spring resonant lip-reed valve (LP displacement output!)
    DcBlocker dcBore;      // Strictly POST-LOOP DC blocker
    AdaaTanh flareAdaa;    // High-headroom anti-aliased gentle bell-flare warmth/limiter
    ZdfSvf bellRadHp;      // Brass low-end acoustic cutoff
    ZdfSvf bellFormant1;   // Horn warmth / Trombone throat / Trumpet body
    ZdfSvf bellFormant2;   // Signature brass flare formant (French Horn 900 Hz <-> Trumpet 1520 Hz)
    ZdfSvf bellFormant3;   // Heroic projection brilliance (Horn 1850 Hz <-> Trumpet 2750 Hz)
    ZdfSvf bellCeilingLp;  // Dynamic pitch-independent acoustic bell radiation ceiling
    ZdfSvf bellSkirt;      // Open bell high-frequency loss after nonlinear propagation
    ZdfSvf mouthCupBp;     // Brass mouthpiece cup Helmholtz pop resonance (360 Hz Horn <-> 840 Hz Trumpet)
    ZdfSvf tongueAirBp;    // Oral/dental "tu!" consonant air-jet burst (2.0..3.9 kHz)

    double coneState = 0.0, coneG = 0.0;
    double tubaDrive = 0.0;
    double bellRegisterHz = 0.0;
    double tubaStart = 0.0;  // Initial bore filling, independent of subsequent tongue strokes
    double bellLpState = 0.0;     // In-loop reflection LPF state (with high-register floor)
    double bellRadLpState = 0.0;  // 2-pole flared-bell crossover LPF stage 1
    double bellRadLp2 = 0.0;      // 2-pole flared-bell crossover LPF stage 2
    double bellPostLp = 0.0;      // 3rd-pole acoustic bell radiation skirt (>ceilHz natural rolloff)
    double bellPostLp2 = 0.0;     // 4th-pole acoustic bell radiation skirt (24 dB/oct >4kHz, wide-open 1-3.5kHz!)
    double burgersGuardLp = 0.0;  // Anti-alias guard LPF before characteristic Burgers steepener
    double burgersCtrlLp = 0.0;   // Smooth low-order wave driving characteristic advection (alias-free!)
    double prevBellGuard = 0.0;   // Retained for API compatibility
    double bellDcX = 0.0, bellDcY = 0.0; // Passive normalized 2.0 Hz open-bell DC vent (exact phase-compensated!)
    double bellDcR = 0.9997;
    double ap1X = 0.0, ap1Y = 0.0; // Flared bell dispersion allpass stage 1
    double ap2X = 0.0, ap2Y = 0.0; // Flared bell dispersion allpass stage 2
    double lastBoreP = 0.0;
    double lastOut = 0.0;
    double prevEffD = 100.0;
    bool delayInit = false;
    double activityEnv = 0.0;
    double actEnvDecay = 0.999;
    double tongueBurstEnv = 0.0;
    double tSnapEnv = 0.0;       // Ultra-crisp 0-8ms dental "t!" stop-plosive burst
    double tongueSealEnv = 0.0;  // Brief physical tongue airflow seal before release (0-7ms)
    double lipDetuneEnv = 0.0;   // Onset lip-to-bore slot settling (player finding bore mode!)
    double cupPopEnv = 0.0;
    double boreEnergyEnv = 0.0;
    double tongueDecay = 0.998;
    double tSnapDecay = 0.995;
    double tongueSealDecay = 0.995;
    double lipDetuneDecay = 0.999;
    double cupPopDecay = 0.9985;
    double boreEnvAlpha = 0.001;
    double attackVel = 0.8;
    double stochGain = 1.0;
    double stochColor = 1.0;
    int coeffCountdown = 0;

    double cBoreD = 100.0;
    double cPhaseDelayComp = 1.0; // Total bell LPF + 2x allpass - dcLead - cupLead - lipLead (in samples)
    double cBellAlpha = 0.35;
    double cBellRadAlpha = 0.35;
    double cBellPostAlpha = 0.25;
    double cBellDirect = 0.0, cBellFront = 0.0, cBellRadiation = 0.0;
    double cBellSkirtHz = 3020.0;
    double cBurgersGuardAlpha = 0.25;
    double cBurgersCtrlAlpha = 0.50;
    double burgersD0 = 144.0;     // Fixed 3.0ms center delay for Doppler-free Burgers advection
    double prevBurgersD = 144.0;  // Slew-limited Burgers tap (|d(readD)/dn| <= 0.90 -> strictly positive read velocity!)
    double cBurgersCtrlReadD = 140.0; // Zero-phase retarded tap matching burgersCtrlLp lag!
    double cLipCollideDamp = 0.98;// SR-invariant Kelvin-Voigt viscoelastic lip-closure damping
    double cBellApA = -0.35;
    double cBoreLoss = 0.95;
    double cCupLoopGain = 0.10;
    double cCupBoost = 0.16;
    double cMuteOutGain = 1.0, bellGain = 1.0;
    double cMuteBleedScale = 1.0;
    double cF1Gain = 1.0, cF2Gain = 1.0, cF3Gain = 1.0;

    // Embouchure coupling and sustain modulation
    BrassEmbouchureDrive embDrive{};
    double breathPhaseA = 0.0;
    double breathPhaseB = 0.0;
    double breathPhaseC = 0.0;
    double cColorBright = 1.0;
    double cShockSupport = 1.0;
    double cLipQVar = 1.0;
    double cSlotResist = 0.0;
    double cTbnBody = 0.0;
    double cHighHorn = 0.0;
    double cOperBoreHz = 261.63;

    [[nodiscard]] static inline double brassFiniteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    void setEmbouchureDrive(const BrassEmbouchureDrive& drive) noexcept {
        embDrive.active             = drive.active;
        embDrive.tongueStopLoss     = brassFiniteClamp(drive.tongueStopLoss, 0.0, 0.40, 0.0);
        embDrive.tonguedOnset       = brassFiniteClamp(drive.tonguedOnset, 0.0, 1.0, 0.0);
        embDrive.instrument         = drive.instrument;
        embDrive.tubeFundamentalHz  = brassFiniteClamp(drive.tubeFundamentalHz, 0., 200., 0.);
        embDrive.targetHz           = brassFiniteClamp(drive.targetHz, 0., 8000., 0.);
        embDrive.continuousSlide    = drive.continuousSlide;
        embDrive.slideRatio         = brassFiniteClamp(drive.slideRatio, .5, 2., 1.);
        embDrive.lipSetting         = brassFiniteClamp(drive.lipSetting, .7, 4.1, 1.);
        embDrive.tuning             = brassFiniteClamp(drive.tuning, .25, 4., 1.);
        embDrive.actualLipHz        = brassFiniteClamp(drive.actualLipHz,        0.0, 0.35 * sampleRate, 0.0);
        embDrive.mouthPressureScale = brassFiniteClamp(drive.mouthPressureScale, 0.20, 1.85, 1.0);
        embDrive.tongueOpen         = brassFiniteClamp(drive.tongueOpen,         0.04, 1.0,  1.0);
        embDrive.tongueBurstBoost   = brassFiniteClamp(drive.tongueBurstBoost,   0.0,  2.5,  0.0);
        embDrive.equilibriumBias    = brassFiniteClamp(drive.equilibriumBias,   -0.18, 0.18, 0.0);
        embDrive.lipQScale          = brassFiniteClamp(drive.lipQScale,          0.70, 1.45, 1.0);
        embDrive.slotCompetition    = brassFiniteClamp(drive.slotCompetition,    0.0,  1.0,  0.0);
        embDrive.burgersBreathMod   = brassFiniteClamp(drive.burgersBreathMod,  -0.38, 0.38, 0.0);
        embDrive.brillianceBias     = brassFiniteClamp(drive.brillianceBias,    -0.34, 0.34, 0.0);
        embDrive.holdBoreLength     = drive.holdBoreLength;
        embDrive.fixedBoreHz        = brassFiniteClamp(drive.fixedBoreHz,        0.0, 0.28 * sampleRate, 0.0);
    }

    void clearEmbouchureDrive() noexcept {
        embDrive = BrassEmbouchureDrive{};
    }

    void prepare(double maxSr) {
        sampleRate = brassFiniteClamp(maxSr, 8000.0, 768000.0, 48000.0);
        const uint32_t maxLen = static_cast<uint32_t>(std::ceil(sampleRate / 20.0)) + 48u;
        boreDelay.prepare(maxLen);
        // The BBb extension can take over 30 ms to reach the bell.
        // Both forward paths need the complete propagation interval.
        burgersDelay.prepare(maxLen);
        setOperatingRate(sampleRate);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = brassFiniteClamp(sr, 8000.0, 768000.0, 48000.0);
#ifdef CHIMERAX_MOUTH_STUDY
        mouth.prepare(sampleRate);
        coupled.prepare(sampleRate);
#endif
        if (lowerActive) {
            boreDelay.reset();
            burgersDelay.reset();
            lowerActive = false;
        }
        lower.prepare(sampleRate);
        lowerBell.prepare(sampleRate);
        dcBore.prepare(sampleRate, 8.0);
        bellDcR = std::exp(-kTwoPi * 2.0 / sampleRate);
        // Fixed 9.6 kHz guard cutoff (strictly identical at 48k, 96k, 192k for OS invariance!)
        const double guardFc = std::min(9600.0, 0.22 * sampleRate);
        cBurgersGuardAlpha = std::exp(-kTwoPi * guardFc / sampleRate);
        cBurgersCtrlAlpha  = std::exp(-kTwoPi * 600.0 / sampleRate);
        burgersD0 = std::clamp(0.0030 * sampleRate, 4.0, static_cast<double>(burgersDelay.mask - 16u));
        prevBurgersD = burgersD0;
        cBurgersCtrlReadD = burgersD0;
        lipFilter.setParams(220.0, 3.8, sampleRate);
        bellRadHp.setParams(65.0, 0.707, sampleRate);
        bellFormant1.setParams(480.0, 2.0, sampleRate);
        bellFormant2.setParams(1350.0, 2.1, sampleRate);
        bellFormant3.setParams(2600.0, 1.9, sampleRate);
        bellCeilingLp.setParams(5600.0, 0.68, sampleRate);
        cBellSkirtHz = 3020.0;
        bellSkirt.setParams(cBellSkirtHz, 0.75, sampleRate);
        mouthCupBp.setParams(560.0, 3.4, sampleRate);
        tongueAirBp.setParams(2650.0, 2.1, sampleRate);
        tongueDecay     = std::exp(-1.0 / (0.013 * sampleRate)); // 13ms crisp "tu!" dental burst
        tSnapDecay      = std::exp(-1.0 / (0.0040 * sampleRate)); // 4.0ms ultra-crisp "t!" stop-plosive snap
        tongueSealDecay = std::exp(-1.0 / (0.0028 * sampleRate)); // 2.8ms brief tongue airflow seal -> crisp release
        lipDetuneDecay  = std::exp(-1.0 / (0.028 * sampleRate));  // 28ms lip-to-bore resonant slot settling
        cupPopDecay     = std::exp(-1.0 / (0.018 * sampleRate));  // 18ms mouthpiece cup Helmholtz pop
        boreEnvAlpha    = 1.0 - std::exp(-1.0 / (0.028 * sampleRate)); // 28ms responsive Risset brass bloom
        actEnvDecay     = std::exp(-1.0 / (0.065 * sampleRate));
        tongueGateDecay = std::exp(-1.0 / (0.0060 * sampleRate)); // 6.0ms crisp brass tongue-release articulation notch
        boreXdl.setFadeMs(5.5, sampleRate);                        // 5.5ms Doppler-free valve switch
        coeffCountdown = 0;
    }

    void reset() noexcept {
        lowerActive = false;
        lower.reset();
        lowerBell.reset();
        boreDelay.reset();
        burgersDelay.reset();
        lipFilter.reset();
        dcBore.reset();
        flareAdaa.reset();
        bellRadHp.reset();
        bellFormant1.reset();
        bellFormant2.reset();
        bellFormant3.reset();
        bellCeilingLp.reset();
        bellSkirt.reset();
        cBellDirect = cBellFront = cBellRadiation = 0.0;
        mouthCupBp.reset();
        tongueAirBp.reset();
#ifdef CHIMERAX_MOUTH_STUDY
        mouth.reset();
        coupled.reset();
#endif
        coneState = coneG = tubaDrive = tubaStart = bellRegisterHz = 0.0;
        bellLpState = 0.0;
        bellRadLpState = 0.0;
        bellRadLp2 = 0.0;
        bellPostLp = 0.0;
        bellPostLp2 = 0.0;
        burgersGuardLp = 0.0;
        burgersCtrlLp = 0.0;
        prevBellGuard = 0.0;
        bellDcX = 0.0; bellDcY = 0.0;
        ap1X = 0.0; ap1Y = 0.0;
        ap2X = 0.0; ap2Y = 0.0;
        lastBoreP = 0.0;
        lastOut = 0.0;
        prevEffD = 100.0;
        prevBurgersD = burgersD0;
        delayInit = false;
        activityEnv = 0.0;
        tongueBurstEnv = 0.0;
        tSnapEnv = 0.0;
        tongueSealEnv = 0.0;
        lipDetuneEnv = 0.0;
        cupPopEnv = 0.0;
        boreEnergyEnv = 0.0;
        attackVel = 0.8;
        stochGain = 1.0;
        stochColor = 1.0;
        cCupLoopGain = 0.10;
        cCupBoost = 0.16;
        cMuteOutGain = bellGain = 1.0;
        cMuteBleedScale = 1.0;
        cLipCollideDamp = 0.98;
        boreXdl.reset();
        pendingXdlSwitch = false;
        tongueGateEnv = 0.0;
        embDrive = BrassEmbouchureDrive{};
        breathPhaseA = 0.0;
        breathPhaseB = 0.0;
        breathPhaseC = 0.0;
        cColorBright = 1.0;
        cShockSupport = 1.0;
        cLipQVar = 1.0;
        cSlotResist = 0.0;
        cTbnBody = 0.0;
        cHighHorn = 0.0;
        cOperBoreHz = 261.63;
        coeffCountdown = 0;
    }

    void triggerAttack(double vel = 0.8, double gainMult = 1.0, double colorMult = 1.0) noexcept {
        attackVel  = brassFiniteClamp(vel,       0.15, 1.0,  0.8);
        stochGain  = brassFiniteClamp(gainMult,  0.45, 1.85, 1.0);
        stochColor = brassFiniteClamp(colorMult, 0.72, 1.35, 1.0);
        // Deterministic per-attack physiological phase offset (0.0 when gainMult==1 && colorMult==1!)
        if (std::abs(stochGain - 1.0) > 1.0e-9 || std::abs(stochColor - 1.0) > 1.0e-9) {
            breathPhaseA = std::fmod(std::abs((stochGain - 1.0) * 3.713 + (stochColor - 1.0) * 5.291), 1.0);
            breathPhaseB = std::fmod(std::abs((stochGain - 1.0) * 7.127 + (stochColor - 1.0) * 2.839 + 0.37), 1.0);
            breathPhaseC = std::fmod(std::abs((stochGain - 1.0) * 1.931 + (stochColor - 1.0) * 8.417 + 0.61), 1.0);
        } else {
            breathPhaseA = 0.0;
            breathPhaseB = 0.0;
            breathPhaseC = 0.0;
        }
        tubaStart = 1.0;
        tongueBurstEnv = 1.0;
        tSnapEnv = 1.0;
        tongueSealEnv = 1.0;
        lipDetuneEnv = 1.0;
        cupPopEnv = 1.0;
        tongueGateEnv = 0.0;
        boreEnergyEnv = 0.0;
        delayInit = false;
        coeffCountdown = 0;
    }

    // Campbell/Vergez/Pamies-Vila discrete Doppler-free valve switch + optional tonguing airflow interruption!
    void triggerLegato(double vel, double articScale, double gainMult = 1.0, double colorMult = 1.0, bool useXdl = true) noexcept {
        attackVel  = brassFiniteClamp(vel,       0.15, 1.0,  0.8);
        stochGain  = brassFiniteClamp(gainMult,  0.45, 1.85, 1.0);
        stochColor = brassFiniteClamp(colorMult, 0.72, 1.35, 1.0);
        const double a = brassFiniteClamp(articScale, 0.0, 1.0, 0.0);
        // Overlapping slur (a==0): subtle lip re-slotting without tongue interruption;
        // Connected tonguing (a>0): crisp tongue-release "tuh/duh" airflow interruption + lip re-lock!
        tongueBurstEnv = std::max(tongueBurstEnv, std::max(0.08, a * 0.92));
        tSnapEnv       = std::max(tSnapEnv, a * 0.90);
        tongueSealEnv  = std::max(tongueSealEnv, a * 0.68);
        lipDetuneEnv   = std::max(lipDetuneEnv, 0.30 + 0.45 * a);
        cupPopEnv      = std::max(cupPopEnv, a * 0.64);
        tongueGateEnv  = std::max(tongueGateEnv, a * 0.34);
        if (useXdl) pendingXdlSwitch = true;
        coeffCountdown = 0;
    }

    XdlTap boreXdl;
    bool pendingXdlSwitch = false;
    double tongueGateEnv = 0.0;
    double tongueGateDecay = 0.998;

    [[nodiscard]] double processWithEmbouchure(double activeHz, double lipEnv, double force, double tone,
                                               double damping, double clickEnv, double bowDrift,
                                               double pinkNoise, double sympSignal,
                                               const ExpertParams& ex,
                                               const BrassEmbouchureDrive& drive,
                                               double extExcite = 0.0) noexcept {
        setEmbouchureDrive(drive);
        return process(activeHz, lipEnv, force, tone, damping, clickEnv, bowDrift, pinkNoise, sympSignal, ex, extExcite);
    }

    [[nodiscard]] double process(double activeHz, double lipEnv, double force, double tone,
                                 double damping, double clickEnv, double bowDrift,
                                 double pinkNoise, double sympSignal,
                                 const ExpertParams& ex,
                                 double extExcite = 0.0) noexcept {
        const double safeLipEnv   = brassFiniteClamp(lipEnv,     0.0,   1.5, 0.0);
        const double safeExt      = brassFiniteClamp(extExcite, -4.0,   4.0, 0.0);
        if (safeLipEnv < 1.0e-5 && std::abs(safeExt) < 1.0e-5 && activityEnv < 1.0e-6) {
            lastOut = 0.0;
            activityEnv = 0.0;
            return 0.0;
        }

        const double safeForce    = brassFiniteClamp(force,      0.0,   1.5, 0.5);
        const double safeTone     = brassFiniteClamp(tone,       0.0,   1.0, 0.5);
        const double safeDamp     = brassFiniteClamp(damping,    0.0,   1.0, 0.3);
        const double safeClick    = brassFiniteClamp(clickEnv,   0.0,   2.0, 0.0);
        const double safeBowDrift = brassFiniteClamp(bowDrift,   0.5,   1.5, 1.0);
        const double safePink     = brassFiniteClamp(pinkNoise, -4.0,   4.0, 0.0);
        const double safeSymp     = brassFiniteClamp(sympSignal,-4.0,   4.0, 0.0);
        lipEnv = safeLipEnv; force = safeForce; tone = safeTone; damping = safeDamp;
        clickEnv = safeClick; bowDrift = safeBowDrift; pinkNoise = safePink;
        sympSignal = safeSymp; extExcite = safeExt;

        const double nominalHz = brassFiniteClamp(activeHz, 35.0, 0.28 * sampleRate, 261.63);
        const bool useEmb = embDrive.active;
        const bool holdBore = useEmb && embDrive.holdBoreLength && std::isfinite(embDrive.fixedBoreHz) && (embDrive.fixedBoreHz > 30.0);
        const bool trombone = useEmb && embDrive.instrument == BrassEmbouchureDrive::Type::Trombone;
        const bool trumpet = useEmb && embDrive.instrument == BrassEmbouchureDrive::Type::Trumpet;
        const bool modal = ex.brassMute == 0 && CoupledLowBrass::supports(embDrive);
        if (modal != lowerActive || (modal && lower.instrument != embDrive.instrument)) {
            // Do not feed a forward radiation buffer back into a waveguide
            // when the patch is muted or leaves the playable chart.
            if (lowerActive) {
                // In particular, discard the old reflection filters on
                // returning to a guide after an open-bell passage.
                const auto drive = embDrive;
                const double vel = attackVel, gain = stochGain, color = stochColor;
                reset();
                triggerAttack(vel, gain, color);
                embDrive = drive;
            } else {
                boreDelay.reset();
                burgersDelay.reset();
            }
            lowerActive = modal;
        }
        if (modal) {
            const bool switched = lower.fingeredHz != embDrive.tubeFundamentalHz && !embDrive.continuousSlide;
            lower.advance(embDrive, lipEnv, force, attackVel, .014 * extExcite + .001 * sympSignal);
            lastOut = lowerBell.process(embDrive, {
                lower.tubeHz, force, attackVel, tone, damping,
                brassFiniteClamp(ex.brassShock, 0., 1., .50),
                brassFiniteClamp(ex.brassBellFlare, 0., 1., .25),
                brassFiniteClamp(ex.reedNoise, 0., 1., .15),
                lower.noise, lower.strain, lower.motion.brightness, switched
            }, lower.valve, boreDelay, burgersDelay);
            activityEnv = flushDenormal(std::max(std::abs(lastOut), activityEnv * actEnvDecay));
            return lastOut;
        }
#ifdef CHIMERAX_MOUTH_STUDY
        if (useCoupled && CoupledTrumpet::supports(embDrive)) {
            lastOut = coupled.process(embDrive, lipEnv, force, attackVel,
                                      .014 * extExcite + .001 * sympSignal, burgersDelay, boreDelay);
            activityEnv = flushDenormal(std::max(std::abs(lastOut), activityEnv * actEnvDecay));
            return lastOut;
        }
#endif
        const double release = useEmb && !holdBore ? embDrive.tonguedOnset : 0.0;
        const double flare = brassFiniteClamp(ex.brassBellFlare, 0.0, 1.0, 0.55);
        const bool tuba = useEmb ? embDrive.instrument == BrassEmbouchureDrive::Type::Tuba : (flare < 0.14 && ex.directHpfHz < 45.0);
        const double tubaOnset = tuba ? release : 0.0;
        const double trumpetOnset = (trombone || tuba) ? 0.0 : release;
        const double tbnOnset = trombone ? release : 0.0;
        const double low = std::clamp((360.0 - nominalHz) / 155.0, 0.0, 1.0);
        // The breath transient comes first, then a short, fundamental-rich
        // tone. Let the upper partials return as the lip tension settles.
        const double warmth = trumpetOnset * (2.15 - 1.85 * trumpetOnset);
        // Approximate the initial pitch sag of the coupled lips and bore.
        // Move both together to preserve the lip ratio and avoid overblowing.
        const double pull = (trumpet ? 0.033 + 0.003 * low : 0.063 + 0.009 * low) * std::clamp(2.6 - 2.4 * attackVel, 0.40, 1.05);
        const double tbnLow = std::clamp((245.0 - nominalHz) / 135.0, 0.0, 1.0);
        // The bore takes several cycles to fill. Compensate for the initial
        // sharp bias of the tuba's low modes, especially on a soft attack.
        // A valve change continues the same air column.
        const double tubaLow = tuba ? std::clamp((121.0 - nominalHz) / 53.0, 0.0, 1.0) : 0.0;
        double startPull = 0.0;
        if (tuba && tubaStart > 0.0) {
            tubaStart = std::max(0.0, tubaStart - 1.0 / (0.230 * sampleRate));
            const double pedal = std::clamp((74.0 - nominalHz) / 23.0, 0.0, 1.0);
            const double soft = std::max(0.0, 1.0 - 2.4 * tubaOnset);
            const double bias = 0.001 + 0.010 * tubaLow + 0.006 * pedal * soft;
            startPull = bias * tubaStart * std::min(1.0, 4.0 * (1.0 - tubaStart));
        }
        const double ratio = 1.0 - startPull - pull * trumpetOnset * trumpetOnset + 0.045 * tbnLow * tbnOnset;
        const double hz = std::max(35.0, nominalHz * ratio);
        // A valve can switch delay taps while the bell filters still
        // contain energy. Follow the new register in about 4 ms,
        // keeping the bore length and its phase compensation separate.
        const bool bellPlaying = delayInit && (trumpet || trombone || tuba);
        const double targetHz = trumpet ? hz : nominalHz;
        bellRegisterHz = bellPlaying && bellRegisterHz > 0.0
            ? bellRegisterHz + (7.0 * boreEnvAlpha) * (targetHz - bellRegisterHz) : targetHz;
        const double radiationHz = trumpet ? bellRegisterHz : hz;
        const double lipPitch = embDrive.actualLipHz * ratio;
        const double boreHz = holdBore ? brassFiniteClamp(embDrive.fixedBoreHz, 35.0, 0.28 * sampleRate, hz) : hz;
        const double shock = brassFiniteClamp(ex.brassShock, 0.0, 1.0, 0.45);
        const double safeReedNoise = brassFiniteClamp(ex.reedNoise, 0.0, 0.5, 0.14);
        const int mute = std::clamp(ex.brassMute, 0, 3); // 0=Open, 1=Straight, 2=Cup, 3=Harmon

        // Unified physical blowing drive combining Force/Expression AND per-note MIDI velocity:
        // At nominal vel=0.82..0.85 -> scale~1.03; pp (vel=0.25) -> 0.39 (soft linear bore);
        // ff (vel=1.00) -> 1.24 (full fortissimo / cuivre nonlinear bloom even on moderate-force presets!).
        const double velDriveScale = 0.14 + 1.10 * std::pow(attackVel, 1.08);
        const double embPressScale = useEmb ? std::clamp(embDrive.mouthPressureScale, 0.20, 1.85) : 1.0;
        double dynDrive = std::clamp(force * velDriveScale * (0.70 + 0.30 * embPressScale), 0.06, 1.0);
        // Pitch-independent instrument geometry indicators from bell flare
        if (tuba) {
            // Carry air support across valve changes, even with large velocity steps.
            tubaDrive = delayInit ? tubaDrive + boreEnvAlpha * (dynDrive - tubaDrive) : dynDrive;
            dynDrive = tubaDrive;
        }
        constexpr double coneShunt = 0.065;
        const double hornHand  = tuba ? 0.0 : std::clamp((0.25 - flare) / 0.11, 0.0, 1.0); // French Horn hand-in-bell
        const double trpBright = std::clamp((flare - 0.27) / 0.12, 0.0, 1.0); // Trombone -> Trumpet projection
        const double trpArtic  = std::clamp((flare - 0.28) / 0.10, 0.0, 1.0); // Trumpet crisp dental tongue articulation

        // SR-invariant physiological breath/lip sustain micro-evolution (3 incommensurate slow rates,
        // 0.0 reset diff, 0.0 block-size diff, identical across 1x/2x/4x OS!)
        if (lipEnv > 1.0e-4) {
            breathPhaseA += 0.71 / sampleRate; if (breathPhaseA >= 1.0) breathPhaseA -= 1.0;
            breathPhaseB += 1.67 / sampleRate; if (breathPhaseB >= 1.0) breathPhaseB -= 1.0;
            breathPhaseC += 3.83 / sampleRate; if (breathPhaseC >= 1.0) breathPhaseC -= 1.0;
        }
        const double livingWave = 0.50 * std::sin(kTwoPi * breathPhaseA)
                                + 0.32 * std::sin(kTwoPi * breathPhaseB + 1.1)
                                + 0.18 * std::sin(kTwoPi * breathPhaseC + 2.4);

        if (coeffCountdown <= 0) {
            coeffCountdown = 8;
            auto lerp = [](double a, double b, double t) noexcept { return a + (b - a) * t; };

            // Per-note physical embouchure placement & breath support variation (strictly 0 when humanize==0!)
            const double colorDev   = stochColor - 1.0;
            const double gainDev    = stochGain - 1.0;
            const double embBright  = useEmb ? std::clamp(embDrive.brillianceBias, -0.34, 0.34) : 0.0;
            const double embBurgers = useEmb ? std::clamp(embDrive.burgersBreathMod, -0.38, 0.38) : 0.0;
            cColorBright  = std::clamp(1.0 + 1.05 * colorDev + embBright, 0.64, 1.48);
            cShockSupport = std::clamp(1.0 + 0.78 * gainDev + embBurgers, 0.58, 1.52);
            cLipQVar      = std::clamp(1.0 + 0.62 * colorDev, 0.70, 1.38)
                          * (useEmb ? std::clamp(embDrive.lipQScale, 0.70, 1.45) : 1.0);

            // Physical acoustic regime descriptors:
            //   - highHornReg: narrow-bore French Horn upper partials (partials 5..14 -> tight harmonic slots!)
            //   - tbnBody:     wide-bore low/mid Trombone sustain region (living throat/Burgers evolution)
            //   - upperRad:    Trumpet upper-register ka bell radiation efficiency (prevents dull round high notes!)
            const double hornModeIdx = std::clamp(hz / 55.0, 1.0, 14.0);
            cHighHorn  = hornHand * std::clamp((hornModeIdx - 3.8) / 5.5, 0.0, 1.0);
            cSlotResist = std::clamp(cHighHorn * 0.65 + (useEmb ? std::clamp(embDrive.slotCompetition, 0.0, 1.0) : 0.0), 0.0, 1.0);
            cTbnBody   = std::clamp(1.0 - std::abs(flare - 0.275) / 0.11, 0.0, 1.0)
                       * std::clamp((340.0 - hz) / 180.0, 0.0, 1.0);
            // The higher slots need a wider radiation band. Keep the
            // roll-off above the fifth harmonic without brightening
            // the bottom octave or changing the other brass instruments.
            double skirtHz = 3020.0;
            if (trumpet && mute == 0) {
                const double u = std::clamp((radiationHz - 468.0) / 140.0, 0.0, 1.0);
                const double upper = u * u * (3.0 - 2.0 * u);
                // Below the bell cutoff it takes a steep pressure front to
                // carry the top partials. Higher slots already radiate
                // directly. Keep some of that direct path at pianissimo.
                const double push = std::clamp((dynDrive - 0.39) / 0.27, 0.0, 1.0);
                const double drive = std::clamp((dynDrive - 0.39) / 0.39, 0.0, 1.0);
                cBellFront = (1.0 - upper) * push * push * (3.0 - 2.0 * push);
                cBellDirect = upper * (0.21 + 0.78 * drive * drive * (3.0 - 2.0 * drive));
                // The brief pressure surplus on releasing the tongue reaches
                // the bell before the sustained sound. Let its edge die
                // with that surplus, even if the player keeps blowing hard.
                const double burst = trumpetOnset * (2.0 - trumpetOnset);
                cBellRadiation = cBellDirect + cBellFront * burst;
                skirtHz = std::min(0.42 * sampleRate, 2520.0 + 4900.0 * cBellRadiation);
            } else if (mute == 0 && (tuba || trombone)) {
                const double push = std::clamp((dynDrive - 0.39) / 0.43, 0.0, 1.0);
                cBellDirect = cBellFront = 0.0;
                cBellRadiation = 0.23 + 0.65 * push * push * (3.0 - 2.0 * push);
                skirtHz = std::min(0.42 * sampleRate, 2280.0 + 4050.0 * cBellRadiation);
            } else {
                cBellDirect = cBellFront = cBellRadiation = 0.0;
            }
            if (std::abs(cBellSkirtHz - skirtHz) > 1.0e-8) {
                cBellSkirtHz = skirtHz;
                bellSkirt.setParams(skirtHz, 0.75, sampleRate);
            }
            const double upperRad = trpBright * std::clamp((radiationHz - 300.0) / 420.0, 0.0, 1.0);
            cOperBoreHz = boreHz;

            // Mute in-loop bell cutoff & bore-loss shifts
            constexpr std::array<double, 4> kMuteBellMult  = { 1.00, 0.82, 0.62, 0.72 };
            constexpr std::array<double, 4> kMuteLossDelta = { 0.000, -0.008, -0.012, -0.018 };
            const double muteBellMult  = kMuteBellMult[static_cast<size_t>(mute)];
            const double muteLossDelta = kMuteLossDelta[static_cast<size_t>(mute)];

            // 1. Physically fixed Flared Brass Bell cutoff f_bell (Horn ~580 Hz, Trombone ~820 Hz, Trumpet ~1100..1850 Hz)
            //    Strictly independent of played f0 so timbre never pitch-tracks like a synth!
            const double bellBaseHz = tuba ? 190.0 : 540.0 + 1280.0 * flare;
            const double bellFc = std::clamp(bellBaseHz * (0.82 + 0.36 * tone) * (1.06 - 0.18 * damping) * muteBellMult,
                                             tuba ? 150.0 : 420.0, 0.40 * sampleRate);
            // 2-pole bell radiation cascade stage cutoff (1.48x matches -3 dB corner at bellFc!)
            const double bellRadStageFc = std::clamp(bellFc * 1.48, tuba ? 220.0 : 560.0, 0.44 * sampleRate);
            cBellRadAlpha = std::exp(-kTwoPi * bellRadStageFc / sampleRate);

            // High-register in-bore reflection floor + preserve bore harmonic content up to 2.5..3.5 * operHz
            const double operHz = (useEmb && lipPitch > 30.0)
                ? std::clamp(std::max(hz, lipPitch), 35.0, 0.28 * sampleRate)
                : hz;
            const double reflMult = 2.45 + 0.90 * flare + 0.55 * cHighHorn
                                  + 0.35 * (trpBright * std::clamp((hz - 300.0) / 420.0, 0.0, 1.0));
            const double reflFc = std::clamp(std::max(bellFc * 1.25, operHz * reflMult),
                                             tuba ? 340.0 : 650.0, 0.43 * sampleRate);
            cBellAlpha = std::exp(-kTwoPi * reflFc / sampleRate);

            // Smooth low-order control wave LPF for Burgers characteristic advection (~2.6*f0, clamped <= 3200 Hz)
            // Zero-phase retarded tap: read at (burgersD0 - ctrlLpLag) so burgersCtrlLp is 0.0 deg phase-aligned
            // with burgersDelay.read(burgersD0) across ALL pitches (C2..C6) and ALL sample rates (48k/96k/192k)!
            const double w0 = kTwoPi * (holdBore ? operHz : hz) / sampleRate;
            const double ctrlFc = std::clamp(operHz * 2.6, 120.0, std::min(3200.0, 0.16 * sampleRate));
            cBurgersCtrlAlpha = std::exp(-kTwoPi * ctrlFc / sampleRate);
            const double ctrlLpLag = onePolePhaseDelaySamples(cBurgersCtrlAlpha, w0);
            cBurgersCtrlReadD = std::clamp(burgersD0 - ctrlLpLag, 2.0, static_cast<double>(burgersDelay.mask - 4u));

            // 2-stage SR-invariant flared bell dispersion allpasses (strictly lossless |H_ap|=1)
            const double dispFc = std::clamp(std::max(bellFc * 1.45, operHz * 2.4), 600.0, 0.44 * sampleRate);
            const double gDisp = std::tan(kPi * dispFc / sampleRate);
            cBellApA = -(1.0 - gDisp) / (1.0 + gDisp);

            const double lpDelay = onePolePhaseDelaySamples(cBellAlpha, w0);
            const double apDelay = 2.0 * allpassPhaseDelaySamples(cBellApA, w0);
            const double dcLead  = dcBlockerPhaseLeadSamples(bellDcR, w0);

            // The divergent cone adds a shunt inertance at the mouthpiece.
            // Passive shelf H = 1 - b/(1 + j*u), using a trapezoidal integrator.
            // Longer valve paths lower the corner. Include its complex response
            // in the loop gain and phase before solving for the delay.
            double coneLead = 0.0;
            double coneMag = 1.0;
            if (tuba) {
                const double tubeHz = useEmb ? embDrive.tubeFundamentalHz : 29.14;
                const double g = std::tan(kPi * (2.8 * tubeHz) / sampleRate);
                coneG = g / (1.0 + g);
                const double u = std::tan(0.5 * w0) / g;
                const double b = coneShunt / (1.0 + u * u);
                coneLead = std::atan2(b * u, 1.0 - b) / w0;
                coneMag = std::hypot(1.0 - b, b * u);
            }
            const double magF0 = coneMag * (1.0 - cBellAlpha)
                / std::sqrt(std::max(1.0e-12, 1.0 - 2.0 * cBellAlpha * std::cos(w0) + cBellAlpha * cBellAlpha));
            const double baseLoss = ((lipEnv > 0.01) ? (0.964 - 0.032 * damping) : (0.945 - 0.16 * damping)) + muteLossDelta;
            cBoreLoss = std::clamp(baseLoss / std::max(magF0, 0.72), 0.72, 0.988);

            // Mouthpiece cup Helmholtz impedance coupled IN-LOOP before lip valve (zero extra SVFs!)
            constexpr double kCupQ = 3.4;
            const double cupHz = std::clamp((tuba ? 285.0 : lerp(360.0, 840.0, flare)) * (0.5 + 0.5 * stochColor), 220.0, 0.35 * sampleRate);
            mouthCupBp.setParams(cupHz, kCupQ, sampleRate);
            const double wCup = kTwoPi * cupHz / sampleRate;
            const double magBellAtCup = (1.0 - cBellAlpha)
                / std::sqrt(std::max(1.0e-12, 1.0 - 2.0 * cBellAlpha * std::cos(wCup) + cBellAlpha * cBellAlpha));
            // Strictly passive in-loop cap: cBoreLoss * |H_bell(f_cup)| * (1 + cCupLoopGain) <= 0.985 everywhere!
            const double maxPassiveCup = std::max(0.0, (0.985 / std::max(cBoreLoss * magBellAtCup, 0.20)) - 1.0);
            cCupLoopGain = std::clamp(std::min(0.10 + 0.10 * flare, maxPassiveCup), 0.0, 0.22);
            cCupBoost    = std::clamp(0.14 + 0.08 * flare, 0.08, 0.22);

            // Exact complex response of in-loop mouthpiece cup impedance at w0 (0 ct C2/E2 & OS-invariant!)
            const double gCup = std::tan(kPi * cupHz / sampleRate);
            const double uCup = std::tan(0.5 * w0) / std::max(gCup, 1.0e-6);
            const double kCup = 1.0 / kCupQ;
            const double aCup = 1.0 - uCup * uCup;
            const double bCup = kCup * uCup;
            const double dCup = std::max(1.0e-12, aCup * aCup + bCup * bCup);
            const double hCupRe = (bCup * bCup) / dCup;
            const double hCupIm = (aCup * bCup) / dCup;
            const double c1Re = 1.0 + cCupLoopGain * hCupRe;
            const double c1Im = cCupLoopGain * hCupIm;
            const double c2Re = 1.0 + cCupBoost * hCupRe;
            const double c2Im = cCupBoost * hCupIm;
            const double cupLoopLeadRad = std::atan2(c1Im, c1Re);
            const double cupLoopLeadSamples = cupLoopLeadRad / w0;
            const double cupLipRelRad = std::atan2(c2Im, c2Re) - cupLoopLeadRad;
            const double magCupLoop = std::hypot(c1Re, c1Im);

            // 2. Outward-striking 2nd-order LP mass-spring lip valve with partial lip-bore independence:
            //    Supports real harmonic overblowing / lip slurs (up to 4.0x) AND external v2 EmbouchureDrive!
            //    On high French Horn notes, lipDetuneEnv + slotResist model mode-slot settling & shimmer!
            const double baseLipRatio = brassFiniteClamp(ex.brassLipTension, 0.70, 4.0, 1.0);
            const double lipRatio = (useEmb && lipPitch > 30.0)
                ? std::clamp(lipPitch / std::max(boreHz, 35.0), 0.70, 4.0)
                : baseLipRatio;
            const double detuneDepth = (0.022 + 0.048 * hornHand + 0.028 * cHighHorn)
                                     * (0.65 + 0.35 * (1.0 - attackVel));
            const double hornShimmer = 1.0 + (0.014 * cHighHorn + 0.008 * cTbnBody) * livingWave;
            const double lipDrift = (1.0 + (bowDrift - 1.0) * (0.04 + 0.05 * hornHand)) * hornShimmer;
            const double lipTargetHz = (useEmb && lipPitch > 30.0)
                ? (lipPitch * 0.89 * lipDrift)
                : (hz * lipRatio * 0.89 * (1.0 - detuneDepth * lipDetuneEnv) * lipDrift);
            const double lipHz = std::clamp(lipTargetHz, 28.0, 0.38 * sampleRate);
            const double lipQBase = 3.2 + 2.2 * (1.0 - damping) + 0.70 * cSlotResist
                                  + 0.35 * cTbnBody * livingWave;
            const double lipQ = std::clamp(lipQBase * cLipQVar, 2.2, 7.2);
            lipFilter.setParams(lipHz, lipQ, sampleRate);
            // SR-invariant Kelvin-Voigt viscoelastic lip-to-lip collision damping during closed phase
            constexpr double kCollideRate = 0.10;
            cLipCollideDamp = std::exp(-kTwoPi * (kCollideRate * lipHz) / sampleRate);

            // Exact describing-function phase-lead compensation of R_lip(e^jw0) = r0*H_cup1 - K*H_lp*H_cup2
            // Hold reference at steady-state nominal lipRatio so bore length stays fixed while lips slot in!
            const double obBlend = std::clamp((lipRatio - 1.25) / 0.30, 0.0, 1.0);
            const double lipRatioRef = std::clamp(lipRatio, 0.78, 1.25) * (1.0 - obBlend) + 1.0 * obBlend;
            const double lipHzRef = std::clamp((holdBore ? operHz : hz) * lipRatioRef * 0.89, 28.0, 0.38 * sampleRate);
            const double gLip = std::tan(kPi * lipHzRef / sampleRate);
            const double u = std::tan(0.5 * w0) / std::max(gLip, 1.0e-6);
            const double kLip = (1.0 / lipQ) + 0.035;
            const double reDen = 1.0 - u * u;
            const double imDen = kLip * u;
            const double den2 = std::max(1.0e-12, reDen * reDen + imDen * imDen);
            // -H_lp(e^jw0) rotated by relative cup impedance phase (H_cup2 / H_cup1)
            const double rawNegHRe = -reDen / den2;
            const double rawNegHIm =  imDen / den2;
            const double cosRel = std::cos(cupLipRelRad);
            const double sinRel = std::sin(cupLipRelRad);
            const double negHRe = rawNegHRe * cosRel - rawNegHIm * sinRel;
            const double negHIm = rawNegHRe * sinRel + rawNegHIm * cosRel;
            const double negHMag = std::sqrt(negHRe * negHRe + negHIm * negHIm);
            // Mean closed-lip fraction r0 = 1 - mean(aOpen) decreases when lip operates closer to
            // resonance (higher |H_lp(w0)| -> wider opening) and rises when detuned below f0!
            const double lipResShift = std::clamp((negHMag - 2.50) * 0.055, -0.14, 0.14);
            // Hand-loaded bells return more of the low-frequency pressure.
            const double r0 = std::clamp(0.750 + 0.035 * hornHand - 0.068 * dynDrive - lipResShift, 0.50, 0.88);
            const double M = 1.0 / std::max(cBoreLoss * magF0 * magCupLoop, 0.65);
            const double cosH = negHRe / std::max(negHMag, 1.0e-9);
            const double sinH = negHIm / std::max(negHMag, 1.0e-9);
            const double disc = std::max(0.0, M * M - r0 * r0 * sinH * sinH);
            const double Kmag = std::max(0.04, -r0 * cosH + std::sqrt(disc));
            const double lipLeadRad = std::atan2(Kmag * sinH, r0 + Kmag * cosH);
            // When overblowing to harmonic n = lipRatio, lip phase lead acts at n*w0 (1/n as many samples)
            const double obDiv = (1.0 - obBlend) + obBlend * std::max(1.0, lipRatio);
            const double lipLeadSamples = (lipLeadRad / w0) / obDiv;

            // Loop lag: (cBoreD + 1) + lpDelay + apDelay - dcLead - cupLoopLeadSamples - lipLeadSamples = sampleRate / boreHz
            // Bound proportionally to period (SR-invariant across 44.1..768 kHz so C2/E2 phase-lead never clips!)
            const double maxCompSamples = 0.45 * (sampleRate / std::max(boreHz, 35.0));
            const double rawComp = lpDelay + apDelay - dcLead - cupLoopLeadSamples - lipLeadSamples;
            // The broad contact area changes the effective reflection phase at
            // low pressure, especially near the cup's lower impedance shoulder.
            const double contactPhase = tuba ? (0.0034 - 0.012 * dynDrive + 0.007 * dynDrive * dynDrive
                + 0.0024 * std::clamp(1.0 - std::abs(boreHz - 0.43 * cupHz) / 60.0, 0.0, 1.0)) : 0.0;
            const double highSlot = std::clamp((boreHz - 477.0) / 43.0, 0.0, 1.0);
            // Correct the residual low-register phase error measured at
            // low pressure. Both terms are fractions of one period.
            const double softLag = std::clamp((0.55 - dynDrive) / 0.34, 0.0, 1.0);
            const double lipLag = trumpet ? 0.0006 + 0.0077 * highSlot * highSlot * (3.0 - 2.0 * highSlot)
                + 0.0026 * softLag * std::clamp((505.0 - boreHz) / 240.0, 0.0, 1.0) : 0.0;
            // Residual phase measured on the straight tenor scale. Its
            // broadest lag is near the fourth open partial (Bb3).
            const double tenorLag = trombone ? 0.00052 + 0.0015 * softLag
                + 0.0030 * std::clamp(1.0 - std::abs(boreHz - 225.0) / 97.0, 0.0, 1.0) : 0.0;
            const double residual = (contactPhase + lipLag + tenorLag) * sampleRate / boreHz;
            cPhaseDelayComp = brassFiniteClamp(rawComp - coneLead + residual, -maxCompSamples, maxCompSamples, 1.0);

            // 3. 3-Band Fixed Brass Bell Formant Stack + Dynamic Bell Radiation Ceiling + Tier-2 Mutes
            const double boreBloomNow = std::clamp(boreEnergyEnv * 2.35, 0.0, 1.0);
            // Co-vary radiation and wave steepening with breath. Strong
            // pressure lights the upper bands, which recede as the note relaxes.
            const double support = std::clamp(1.0 + 0.9 * embBurgers
                                  + (0.10 + 0.24 * cTbnBody) * livingWave, 0.55, 1.45);
            const double dynBloom = std::clamp(dynDrive * (0.18 + 0.82 * boreBloomNow) * support, 0.0, 1.0);
            const double bloomAmt = 0.52 + 0.48 * boreBloomNow;
            if (tuba && mute == 0) {
                // In the upper dynamic range the broad upper band continues
                // to open even after the 375 Hz throat response has saturated.
                const double highAir = std::clamp((dynDrive - 0.60) / 0.28, 0.0, 1.0);
                const double cuivre = highAir * highAir * (3.0 - 2.0 * highAir);
                // A wide bell rolls off low frequencies. On pedal notes a
                // low band near 100 Hz carries the second partial. As
                // support builds, more energy reaches the upper throat.
                const double bottom = std::clamp((115.0 - bellRegisterHz) / 70.0, 0.0, 1.0);
                const double highSlotBell = std::clamp((bellRegisterHz - 107.0) / 48.0, 0.0, 1.0);
                const double f = std::clamp((dynDrive - 0.32 + 0.048 * highSlotBell) / 0.40, 0.0, 1.0);
                const double forte = f * f * (3.0 - 2.0 * f);
                // Only firm strokes open the upper band fully. A light
                // tongue starts the note with a rounder, quieter spectrum.
                const double push = std::min(1.0, 1.8 * tubaOnset);
                const double edgeDrive = push * (0.25 + 0.75 * forte);
                bellRadHp.setParams(bellFc * (0.49 + 0.39 * bottom + 0.40 * forte + 0.22 * edgeDrive + 1.05 * cuivre), 0.66, sampleRate);
                bellFormant1.setParams(375.0, 3.65 - 1.17 * cuivre, sampleRate);
                const double pedalBand = std::clamp((71.0 - bellRegisterHz) / 13.0, 0.0, 1.0);
                bellFormant2.setParams(100.0, 4.3, sampleRate);
                bellFormant3.setParams(624.0, 2.1 - 0.74 * cuivre, sampleRate);
                cF1Gain = dbToLinear(1.3 + 0.65 * bottom + 10.6 * forte - 4.1 * cuivre + 4.2 * highSlotBell + 1.8 * livingWave * boreBloomNow);
                cF2Gain = dbToLinear(4.5 - 8.0 * forte + 9.0 * pedalBand - 3.9 * highSlotBell - 4.2 * cuivre);
                cF3Gain = dbToLinear(-7.9 + 1.5 * bottom + 7.1 * forte + 9.6 * cuivre + (8.0 + 2.0 * bottom - 8.0 * cuivre) * edgeDrive);
                const double rimHz = 480.0 + 85.0 * bottom + 914.0 * forte + 39.0 * highSlotBell + 1020.0 * edgeDrive + 1560.0 * cuivre;
                const double cutoff = std::clamp(rimHz * cColorBright, 420.0, 0.40 * sampleRate);
                bellCeilingLp.setParams(cutoff, 0.72, sampleRate);
                cBellPostAlpha = std::exp(-kTwoPi * cutoff * 1.25 / sampleRate);
                cMuteOutGain = (0.80 + 0.62 * dynDrive) * (1.0 + 0.31 * bottom)
                             / (1.06 + 0.18 * edgeDrive + 0.44 * cuivre + 0.25 * forte * bottom + 0.77 * highSlotBell + 0.16 * pedalBand);
                // The soft, sustained sound develops over more lip cycles.
                cMuteOutGain *= 1.0 - (0.24 - 0.13 * bottom) * tubaStart * (1.0 - push);
                cMuteBleedScale = 0.48;
            } else if (trombone && mute == 0) {
                const double highAir = std::clamp((dynDrive - 0.55) / 0.28, 0.0, 1.0);
                const double cuivre = highAir * highAir * (3.0 - 2.0 * highAir);
                // Open trombone bell. The moving harmonic series crosses a
                // fixed throat resonance and a weaker upper radiation band.
                bellRadHp.setParams(406.0, 0.66, sampleRate);
                bellFormant1.setParams(489.0, 3.8, sampleRate);
                bellFormant2.setParams(315.0, 4.8, sampleRate);
                bellFormant3.setParams(1090.0, 1.65, sampleRate);
                cF1Gain = dbToLinear(8.3 - 3.6 * cuivre + 2.2 * livingWave * boreBloomNow);
                cF2Gain = dbToLinear(-9.1 + 4.7 * cuivre);
                cF3Gain = dbToLinear(-8.6 + 10.9 * dynBloom + 6.1 * embBright + 4.7 * cuivre + 4.8 * tbnOnset + 3.7 * tbnLow);
                const double cutoff = std::clamp((672.0 + 1250.0 * dynBloom + 798.0 * tbnLow + 469.0 * tbnOnset + 965.0 * cuivre) * cColorBright
                                                 * (0.82 + 0.36 * tone), 760.0, 0.4 * sampleRate);
                bellCeilingLp.setParams(cutoff, 0.72, sampleRate);
                cBellPostAlpha = std::exp(-kTwoPi * cutoff * 1.26 / sampleRate);
                // The first lip cycles move more air in the bottom register.
                // Ease the radiated attack there without starving the bore.
                const double bottom = std::clamp((125.0 - bellRegisterHz) / 35.0, 0.0, 1.0);
                const double upper = std::clamp((bellRegisterHz - 115.0) / 130.0, 0.0, 1.0);
                cMuteOutGain = (1.26 - 0.46 * upper - (0.50 - 0.28 * upper) * cuivre) * (1.0 + (0.36 - 0.68 * bottom) * tbnOnset);
                cMuteBleedScale = 0.8;
            } else if (mute == 0) {
                // Open Bell: pitch-independent fixed geometry + pressure-driven brassy opening!
                // Mouth radius sets the low-frequency radiation knee. Blend a
                // first-order component below it to retain pedal-note pressure.
                const double hpHz = trumpet ? 525.0 : 345.0 + 245.0 * trpBright - 30.0 * hornHand;
                bellRadHp.setParams(hpHz, 0.72, sampleRate);
                // Hand loading lowers the horn throat resonance. The trumpet's
                // upper band moves up as more direct sound leaves the bell.
                const double f1Freq = trumpet ? 564.0 : 470.0 + 120.0 * trpBright - 75.0 * hornHand;
                const double f2Freq = 1130.0 + 35.0 * trpBright - 340.0 * hornHand - 160.0 * cBellFront;
                const double knee = trumpet ? std::clamp((radiationHz - 395.0) / 74.0, 0.0, 1.0)
                    * std::clamp((703.0 - radiationHz) / 158.0, 0.0, 1.0) : 0.0;
                const double f3Freq = 1920.0 + 480.0 * trpBright - 360.0 * hornHand + 460.0 * cBellDirect;
                bellFormant1.setParams(std::clamp(f1Freq, 240.0, 0.35 * sampleRate), trumpet ? 2.5 : 1.9, sampleRate);
                bellFormant2.setParams(std::clamp(f2Freq, 650.0, 0.38 * sampleRate), 1.8, sampleRate);
                bellFormant3.setParams(std::clamp(f3Freq, 1400.0, 0.40 * sampleRate), 1.65, sampleRate);
                if (trumpet) {
                    // The second partial carries low notes. Around the
                    // bell cutoff, lift the upper bands for projection
                    // and ease off again as the fundamental passes it.
                    const double push = std::clamp((dynDrive - 0.23) * 1.73, 0.0, 1.0);
                    const double bottom = std::clamp((433.0 - radiationHz) / 106.0, 0.0, 1.0);
                    const double upperSlot = std::clamp((radiationHz - 525.0) / 225.0, 0.0, 1.0);
                    const double abovePeak = std::clamp((radiationHz - 570.0) / 170.0, 0.0, 1.0);
                    cF1Gain = dbToLinear(0.9 - 5.2 * push + warmth - 3.2 * upperSlot
                                      + 5.5 * bottom + 11.6 * abovePeak - 5.2 * cBellDirect
                                      + (4.65 - 2.50 * cBellFront) * knee);
                    cF2Gain = dbToLinear(-0.8 + 4.85 * push - 2.8 * warmth + 3.1 * embBright
                                      + 3.7 * cBellDirect - 1.45 * bottom - 7.2 * abovePeak
                                      + (2.0 * cBellFront - 0.9) * knee);
                    cF3Gain = dbToLinear(-1.8 + 7.0 * push + 9.4 * upperRad - 2.6 * warmth + 6.2 * embBright
                                      - 4.2 * upperSlot + 3.4 * cBellDirect - 2.0 * abovePeak - 1.8 * knee);
                } else {
                    const double tbnThroatBreath = 0.75 * cTbnBody * livingWave * boreBloomNow;
                    cF1Gain = dbToLinear(2.3 - 2.7 * trpBright + 3.2 * hornHand + tbnThroatBreath + 4.0 * warmth);
                    cF2Gain = dbToLinear(3.6 - 3.5 * hornHand - 0.6 * trpBright - 8.0 * warmth
                                         + (2.4 + 2.4 * hornHand + trpBright) * dynBloom
                                         + 0.6 * cHighHorn - 1.9 * upperRad
                                         + 4.6 * colorDev + 3.0 * gainDev + 5.8 * embBright
                                         + 0.90 * cTbnBody * livingWave * boreBloomNow);
                    cF3Gain = dbToLinear(0.6 - 4.2 * hornHand - 1.5 * trpBright - 8.0 * warmth
                                         + (6.6 + 3.0 * trpBright) * dynBloom
                                         + 3.0 * upperRad + 4.6 * cHighHorn
                                         + 6.4 * colorDev + 3.8 * gainDev + 7.5 * embBright);
                }
                const double ppCeil = (1600.0 + 350.0 * trpBright - 360.0 * hornHand) * (0.84 + 0.32 * tone) * cColorBright;
                const double ffCeil = (3480.0 + 200.0 * trpBright - 860.0 * hornHand) * (0.82 + 0.36 * tone) * (0.94 + 0.14 * shock) * cColorBright;
                const double radLift = 1.0 + (trumpet ? 0.62 : 0.12) * upperRad + 0.19 * cHighHorn + 0.045 * cTbnBody * livingWave * boreBloomNow;
                const double openness = trumpet ? 1.08 + 0.47 * cBellRadiation : 1.0;
                const double ceilHz = std::clamp(lerp(ppCeil, ffCeil, std::pow(dynBloom, 0.78)) * radLift * openness,
                                                 980.0, std::min(trumpet ? 6850.0 : 3920.0, 0.42 * sampleRate));
                bellCeilingLp.setParams(ceilHz, 0.74, sampleRate);
                const double postRollHz = std::clamp(ceilHz * (1.26 + 0.10 * flare), 1650.0, std::min(trumpet ? 7240.0 : 4020.0, 0.43 * sampleRate));
                cBellPostAlpha = std::exp(-kTwoPi * postRollHz / sampleRate);
                // Reserve headroom as the lip pitch approaches the open bell's
                // radiation knee. Below it the bell already attenuates the bass.
                // Follow the moving lip through slurs, not the valve switch.
                const double pitch = lipPitch > 30.0 ? lipPitch : hz;
                const double pitchPart = std::clamp((pitch / hpHz - 0.30) / 0.45, 0.0, 1.0);
                const double projection = pitchPart * pitchPart * (3.0 - 2.0 * pitchPart);
                const double highBell = std::clamp((radiationHz - 540.0) / 195.0, 0.0, 1.0);
                cMuteOutGain = trumpet
                    ? (0.91 - 0.16 * projection) * (1.0 - 0.66 * upperRad + 0.375 * highBell)
                        / (1.0 + 0.17 * cBellDirect + 0.135 * knee + 0.08 * cBellFront)
                    : useEmb ? 1.0 - 0.20 * (1.0 + hornHand + trpBright) * projection : 1.0;
                cMuteBleedScale = 1.0;
            } else if (mute == 1) {
                // Straight Mute: metallic nasality (cut < 580 Hz, strong 2.0-3.6 kHz peak, bright edge)
                bellRadHp.setParams(std::clamp(lerp(420.0, 620.0, flare), 300.0, 0.30 * sampleRate), 0.84, sampleRate);
                bellFormant1.setParams(lerp(820.0, 1120.0, flare), 2.4, sampleRate);
                bellFormant2.setParams(lerp(1950.0, 2650.0, flare), 3.1, sampleRate);
                bellFormant3.setParams(lerp(2900.0, 3800.0, flare), 2.5, sampleRate);
                cF1Gain = dbToLinear(-3.0);
                cF2Gain = dbToLinear(7.8);
                cF3Gain = dbToLinear(6.2);
                const double ceilHz = std::clamp(lerp(4000.0, 5600.0, flare) * (0.80 + 0.34 * tone) * bloomAmt,
                                                 1800.0, 0.42 * sampleRate);
                bellCeilingLp.setParams(ceilHz, 0.72, sampleRate);
                cBellPostAlpha = 0.0;
                cMuteOutGain = 0.90;
                cMuteBleedScale = 0.90;
            } else if (mute == 2) {
                // Cup Mute: warm veiled jazzy dark tone (620-880 Hz warm resonance, felt-damped 4-pole rolloff)
                bellRadHp.setParams(std::clamp(lerp(120.0, 210.0, flare), 80.0, 0.30 * sampleRate), 0.72, sampleRate);
                bellFormant1.setParams(lerp(620.0, 880.0, flare), 2.6, sampleRate);
                bellFormant2.setParams(lerp(1200.0, 1580.0, flare), 2.2, sampleRate);
                bellFormant3.setParams(lerp(2000.0, 2450.0, flare), 1.8, sampleRate);
                cF1Gain = dbToLinear(5.8);
                cF2Gain = dbToLinear(-3.5);
                cF3Gain = dbToLinear(-6.0);
                const double ceilHz = std::clamp(lerp(1350.0, 1850.0, flare) * (0.76 + 0.32 * tone) * bloomAmt,
                                                 950.0, 0.40 * sampleRate);
                bellCeilingLp.setParams(ceilHz, 0.70, sampleRate);
                cBellPostAlpha = std::exp(-kTwoPi * std::clamp(ceilHz * 0.95, 900.0, 0.40 * sampleRate) / sampleRate);
                cMuteOutGain = 0.96;
                cMuteBleedScale = 0.40;
            } else {
                // Harmon / Stem-Out Mute: iconic Miles Davis buzzy 1.8-3.4 kHz band + deep low-end cut
                bellRadHp.setParams(std::clamp(lerp(680.0, 960.0, flare), 500.0, 0.32 * sampleRate), 0.95, sampleRate);
                bellFormant1.setParams(lerp(1650.0, 2100.0, flare), 3.6, sampleRate);
                bellFormant2.setParams(lerp(2450.0, 3150.0, flare), 3.3, sampleRate);
                bellFormant3.setParams(lerp(3600.0, 4600.0, flare), 2.4, sampleRate);
                cF1Gain = dbToLinear(7.4);
                cF2Gain = dbToLinear(7.2);
                cF3Gain = dbToLinear(4.0);
                const double ceilHz = std::clamp(lerp(3600.0, 5000.0, flare) * (0.82 + 0.30 * tone) * bloomAmt,
                                                 1800.0, 0.42 * sampleRate);
                bellCeilingLp.setParams(ceilHz, 0.78, sampleRate);
                cBellPostAlpha = 0.0;
                cMuteOutGain = 0.84;
                cMuteBleedScale = 0.85;
            }

            // Crisp oral "tuh!" dental air-jet filter
            tongueAirBp.setParams(std::clamp((tuba ? 1320.0 : lerp(2000.0, 3850.0, flare)) * (0.84 + 0.32 * tone) * stochColor, 1200.0, 0.42 * sampleRate), 1.70, sampleRate);
        }
        --coeffCountdown;

        // Per-sample bore delay update (zero 8-sample vibrato/glide zippering!)
        const double maxBoreD = std::max(2.0, static_cast<double>(boreDelay.mask - 8u));
        cBoreD = brassFiniteClamp((sampleRate / boreHz) - 1.0 - cPhaseDelayComp, 2.0, maxBoreD, 100.0);

        // 1. SR-invariant in-loop Hirschberg delay modulation + Doppler-free XDL valve switching
        tongueBurstEnv = flushDenormal(tongueBurstEnv * tongueDecay);
        tSnapEnv       = flushDenormal(tSnapEnv * tSnapDecay);
        tongueSealEnv  = flushDenormal(tongueSealEnv * tongueSealDecay);
        lipDetuneEnv   = flushDenormal(lipDetuneEnv * lipDetuneDecay);
        cupPopEnv      = flushDenormal(cupPopEnv * cupPopDecay);
        tongueGateEnv  = flushDenormal(tongueGateEnv * tongueGateDecay);

        const double shockScale = (0.56 + 0.54 * shock) * cShockSupport; // Physical baseline bore nonlinearity + brassShock depth
        const double boreBrassB = 0.48 + 0.52 * flare;
        const double boreBloom  = std::clamp(boreEnergyEnv * 2.4, 0.0, 1.0);
        const double bloomDrive = 0.25 * lipEnv + 0.75 * boreBloom;
        const double livingShock = 1.0 + (0.24 * cTbnBody + 0.09 * cHighHorn + 0.07) * livingWave * boreBloom;
        const double shockFrac  = shockScale * boreBrassB * livingShock * (0.0012 + 0.0042 * dynDrive * dynDrive) * bloomDrive;
        const double shockDelayMod = shockFrac * cBoreD * brassFiniteClamp(lastBoreP, -1.0, 1.0, 0.0);

        const double maxEffD = std::max(2.0, static_cast<double>(boreDelay.mask - 6u));
        double effD = brassFiniteClamp(cBoreD - shockDelayMod, 2.0, maxEffD, cBoreD);
        if (pendingXdlSwitch) {
            boreXdl.setFadeMs(tuba ? 14.0 : 5.5, sampleRate);
            boreXdl.switchTo(effD);
            prevEffD = effD;
            delayInit = true;
            pendingXdlSwitch = false;
        } else if (!delayInit) {
            prevEffD = effD;
            delayInit = true;
        } else {
            effD = brassFiniteClamp(effD, prevEffD - 0.82, prevEffD + 0.82, prevEffD);
            effD = brassFiniteClamp(effD, 2.0, maxEffD, cBoreD);
            prevEffD = effD;
        }
        const double boreRaw = boreXdl.read(boreDelay, effD);

        // 2-stage flared bell dispersion allpass (strictly lossless, SR-invariant!)
        const double ap1Out = flushDenormal(cBellApA * (boreRaw - ap1Y) + ap1X);
        ap1X = boreRaw;
        ap1Y = ap1Out;
        const double ap2Out = flushDenormal(cBellApA * (ap1Out - ap2Y) + ap2X);
        ap2X = ap1Out;
        ap2Y = ap2Out;

        // Complementary Bell Reflection LPF (in-loop) & 2-pole physical flared-bell radiation crossover LPF
        bellLpState    = flushDenormal(cBellAlpha    * bellLpState    + (1.0 - cBellAlpha)    * ap2Out);
        bellRadLpState = flushDenormal(cBellRadAlpha * bellRadLpState + (1.0 - cBellRadAlpha) * boreRaw);
        bellRadLp2     = flushDenormal(cBellRadAlpha * bellRadLp2     + (1.0 - cBellRadAlpha) * bellRadLpState);
        // Passive normalized 2.0 Hz open-bell atmospheric DC vent (exact phase lead compensated in cPhaseDelayComp!)
        const double dcNorm = 0.5 * (1.0 + bellDcR);
        const double boreAc = flushDenormal(dcNorm * (bellLpState - bellDcX) + bellDcR * bellDcY);
        bellDcX = bellLpState;
        bellDcY = boreAc;
        double pRefl = cBoreLoss * boreAc;
        if (tuba) {
            const double v = coneG * (pRefl - coneState);
            coneState = flushDenormal(coneState + 2.0 * v);
            pRefl -= coneShunt * (coneState - v);
        }

        // Track pure AC standing-wave energy for Risset bloom & Burgers shock (DC-blocked before envelope & lastBoreP!)
        const double bellTrans = boreRaw - (tuba ? 0.43 : 0.78 - 0.18 * flare) * bellRadLp2;
        const double bellAc = dcBore.process(bellTrans);
        boreEnergyEnv = flushDenormal(boreEnergyEnv + (std::abs(bellAc) * 1.60 - boreEnergyEnv) * boreEnvAlpha);
        lastBoreP = bellAc;

        // 2. Outward-Striking Brass Lip-Reed + Physical Tongue Seal/Release + Lip Collision Damping
        const double lipGate  = std::clamp(lipEnv * 10.0, 0.0, 1.0);
        // Brief physical tongue airflow seal on attack/tongued legato releases crisply into lip startup!
        // When v2 BrassEmbouchure is active, embDrive.tongueOpen directly gates the oral airway!
        const double embTongueValve = useEmb ? std::clamp(embDrive.tongueOpen, 0.05, 1.0) : 1.0;
        const double embBurst = useEmb ? std::clamp(embDrive.tongueBurstBoost, 0.0, 2.5) : 0.0;
        const double tongueSeal = tongueSealEnv * (0.32 + 0.36 * (1.0 - trpArtic));
        const double voiceEnv = std::pow(std::clamp(lipEnv, 0.0, 1.0), 0.42)
                                * (1.0 - 0.70 * tongueGateEnv) * (1.0 - 0.44 * tongueSeal) * embTongueValve;

        // Stored pressure does work on the jet as the tongue withdraws.
        // Leave the short legacy excitation available without a performer.
        const double releasePulse = std::max(0.0, tongueBurstEnv - 0.32 * tongueSealEnv) * embTongueValve;
        const double snap = tSnapEnv * embTongueValve + embBurst * (0.58 + 0.42 * embTongueValve);
        const double snapDrive = snap * (1.1 + 1.1 * trpArtic)
                               + releasePulse * (1.2 + 0.45 * trpArtic) + clickEnv * 0.25;
        // With a performer, the cup already carries the pressure pulse. Excite
        // the dental jet with turbulence alone and limit its flow through the
        // opening. Otherwise the release velocity drives both the bandpass
        // input and its gain, producing a disproportionately loud accent.
        const double jetDrive = useEmb ? embTongueValve * snapDrive / (1.0 + snapDrive) : snapDrive;
        const double tongueSrc = pinkNoise * (1.35 + 0.72 * trpArtic)
                               + (useEmb ? 0.0 : (0.32 + 0.32 * trpArtic) * attackVel * snap);
        const double airBand = tongueAirBp.processBandpass(tongueSrc) * tongueAirBp.k;
        const double tongueJet = airBand * jetDrive
                                 * (0.22 + 0.40 * dynDrive * attackVel) * stochGain;
#ifdef CHIMERAX_MOUTH_STUDY
        if (trumpet) mouth.tick(embTongueValve, embBurst, embPressScale, boreEnergyEnv);
        // Soften the imposed cup impulse, leaving the returning wave and
        // the passive reflection filter untouched.
        const double cupImpulse = trumpet ? 1. - mouth.cup : 1.;
#else
        constexpr double cupImpulse = 1.;
#endif
        const double cupStep     = cupImpulse * (0.48 + 0.72 * trpArtic) * attackVel * snap;
        const double cupPopSrc   = (pinkNoise * 0.78 + 0.42 * attackVel) * cupPopEnv * embTongueValve + cupStep;
        const double cupPopScale = (0.18 + 0.30 * dynDrive * attackVel) * (1.0 + 0.62 * trpArtic) * (0.65 + 0.35 * stochGain);
        // Single mouthCupBp serves BOTH in-loop mouthpiece cup impedance AND crisp Helmholtz attack pop (0 extra SVFs!)
        const double yCup = mouthCupBp.processBandpass(pRefl + cupPopSrc * cupPopScale) * mouthCupBp.k;
        const double cupAttackGate = std::clamp(cupPopEnv * 2.4 + snap, 0.0, 1.0);
        const double mouthCupPop   = yCup * cupAttackGate;
        const double yCupSteady    = yCup * (1.0 - 0.65 * cupAttackGate);
        // Closing the airway loads the returning wave. Apply the loss
        // once per bore transit, so re-tonguing releases the old mode.
        const double closure = 1.0 - embTongueValve;
        const double sealLoss = (0.32 + 0.26 * hornHand + embDrive.tongueStopLoss) * closure * closure;
        const double pReflLoop = (pRefl + cCupLoopGain * yCupSteady) * (1.0 - sealLoss);
        const double pReflLip      = pRefl + cCupBoost    * yCupSteady;

        // Subtle lip-edge airflow turbulence (slightly richer on Trombone & high French Horn for organic living sustain)
        const double airEdgeDepth = 0.025 + 0.045 * safeReedNoise
                                  + 0.048 * cTbnBody + 0.044 * cHighHorn + (tuba ? 0.055 : 0.0);
        const double airEdge = pinkNoise * airEdgeDepth * lipEnv * embTongueValve;

        // Post-tongue-release mouth pressure pulse (peaks decisively as tongue releases for crisp trumpet onset!)
        const double pOvershoot = 1.0 + ((0.38 + 0.48 * attackVel) * releasePulse
                                       + (0.25 * trpArtic * attackVel) * tSnapEnv * embTongueValve
                                       + 0.32 * embBurst * attackVel)
                                        * (0.75 + 0.25 * stochGain);
        // Stored air peaks after tongue release. The cup envelope is zero
        // on valve slurs, so no extra pressure impulse interrupts the slur.
        // A charged bore already has moving lips. Reapplying the full
        // startup impulse during a re-tongue can overwhelm the closure.
        const double jetPulse = tuba ? std::max(0.0, 1.0 - 2.4 * boreEnergyEnv)
                                      * tongueBurstEnv * (1.0 - tongueBurstEnv)
                                      * std::min(1.0, 5.0 * cupPopEnv) : 0.0;
        // Only a moving tongue displaces air through the cup. Limit the
        // release speed so a hard accent cannot keep the lips forced open.
        const double impulse = embTongueValve * std::min(1.0, embBurst * 2.3) * trumpetOnset;
        const double tbnPulse = embTongueValve * std::min(1.0, embBurst * (2.0 + 4.0 * tbnLow)) * tbnOnset;
        const double preload = (trumpet ? 0.11 * impulse : 0.0) + (5.8 + 3.9 * (1.0 - tubaLow)) * jetPulse * (1.0 - tongueBurstEnv)
                             + 0.06 * (trumpetOnset * trumpetOnset * trumpetOnset * trumpetOnset + impulse)
                             + 0.18 * tbnOnset * tbnOnset;
        const double pMouth = (0.42 + 0.44 * dynDrive + preload) * voiceEnv * pOvershoot * bowDrift * embPressScale;

        // Outward-striking 2nd-order LP mass-spring lip displacement driven through mouthpiece cup impedance:
        const double articKick = mouthCupPop * (0.68 + 0.22 * trpArtic) + tongueJet * (0.58 + 0.22 * trpArtic) + airEdge * 0.42;
        const double deltaP = pMouth - pReflLip + articKick * lipGate;
        const double lipDisp = lipFilter.processLowpass(deltaP);

        // A wider resting aperture lowers the pressure threshold for
        // separation. The contact region dissipates lip velocity.
        const double embEqBias = useEmb ? std::clamp(embDrive.equilibriumBias, -0.18, 0.18) : 0.0;
        const double livingBias = ((tuba ? 0.04 : 0.0) + 0.037 * cTbnBody + 0.023 * cHighHorn) * livingWave * boreBloom;
        const double yBias = std::clamp(0.25 + 0.05 * dynDrive - embEqBias + livingBias, 0.10, 0.45) * pMouth;
        // Finite contact width: integrate max(0, gap) over a uniform
        // spread of local closure heights. The slope is the open fraction.
        double gap = lipDisp - yBias;
#ifdef CHIMERAX_MOUTH_STUDY
        if (trumpet) gap += mouth.apertureOffset;
#endif
        const double edge = tuba ? 0.105 : 0.048 + 0.016 * hornHand;
        const double openFraction = std::clamp(0.5 + gap / (2.0 * edge), 0.0, 1.0);
        const double hOpen = gap >= edge ? gap : edge * openFraction * openFraction;
        const double contactLoss = (1.0 - openFraction) * (1.0 - cLipCollideDamp);
        lipFilter.s1 = flushDenormal(lipFilter.s1 * (1.0 - lipGate * contactLoss));
        const double slotEfficiency = 1.0 - (useEmb ? 0.24 * std::clamp(embDrive.slotCompetition, 0.0, 1.0) : 0.0);
        const double openGain = (1.05 + 0.68 * dynDrive) * slotEfficiency;
        // Smooth the upper limit on jet admittance as the opening
        // approaches the mouthpiece throat. Bounded convex scattering.
        const double area = hOpen * (0.42 + 0.58 * hOpen) * openGain;
        const double shoulder = std::clamp((1.02 - area) / 0.20, 0.0, 1.0);
        const double aOpen = area <= 0.82 ? area : 0.92 - 0.10 * shoulder * shoulder;
        const double lipScatter = pReflLoop + aOpen * (pMouth - pReflLoop);

        // Couple lip velocity to the first cycles. The low tuba modes
        // need less of this impulse, especially on a firm stroke.
        const double softFlow = tubaLow * std::max(0.0, 1.0 - 2.0 * tubaOnset);
        const double sweptFlow = ((7.5 - 4.5 * tubaLow + 2.0 * softFlow) * jetPulse + 2.4 * low * impulse
                                  + (1.3 + 3.7 * tbnLow) * tbnPulse) * lipFilter.s1;
        double lipWrite = lipScatter + sweptFlow + mouthCupPop * (0.36 + 0.22 * trpArtic) + tongueJet * (0.30 + 0.20 * trpArtic) + airEdge * 0.24;
#ifdef CHIMERAX_MOUTH_STUDY
        if (trumpet) lipWrite += mouth.turbulence;
#endif
        // Keep the tuba's closed-tongue loss in the return path when
        // lip motion dies away. Otherwise the previous note rings on.
        const double passive = tuba ? pReflLoop : pRefl;
        const double pNext = lipWrite * lipGate + passive * (1.0 - lipGate)
                           + extExcite * 0.44 + sympSignal * 0.035;
        boreDelay.write(std::isfinite(pNext) ? paspSoftClamp(pNext, 1.45, 0.85) : 0.0);

        // 3. True SR-Invariant Characteristic Burgers Nonlinear Wave Steepening (Hirschberg / Fubini-Blackstock)
        //    p_steep(t) = p_in(t - D0 + tau_nl * p_ctrl(t - D0))
        //    Zero-phase retarded control tap ensures rising wavefronts steepen coherently at ALL pitches (C2..C6)
        //    and ALL sample rates (48k/96k/192k), with |d(readD)/dn| <= 0.90 guaranteeing zero time reversal!
        burgersGuardLp = flushDenormal(cBurgersGuardAlpha * burgersGuardLp + (1.0 - cBurgersGuardAlpha) * bellAc);
        prevBellGuard  = burgersGuardLp;
        burgersDelay.write(std::isfinite(burgersGuardLp) ? burgersGuardLp : 0.0);

        const double maxBurgersD = std::max(2.0, static_cast<double>(burgersDelay.mask - 4u));
        const double safeCtrlReadD = brassFiniteClamp(cBurgersCtrlReadD, 2.0, maxBurgersD, burgersD0);
        const double pCtrlRaw = burgersDelay.read(safeCtrlReadD);
        burgersCtrlLp = flushDenormal(cBurgersCtrlAlpha * burgersCtrlLp + (1.0 - cBurgersCtrlAlpha) * pCtrlRaw);

        // Blend the released pressure front into sustained bore energy.
        const double front = lipDetuneEnv * (1.0 - tongueSealEnv) * attackVel;
        const double pressureNL = std::clamp(boreEnergyEnv * 2.4, 0.0, 1.30)
                                * (0.06 + 0.94 * dynDrive * dynDrive + 0.62 * front);
        const double pathFactor = tuba ? 2.1
            : trumpet ? 1.53 + 1.38 * cBellDirect + 0.70 * cBellFront
            : 1.08 + 1.18 * cTbnBody + 0.75 * cHighHorn;
        const double targetBeta = brassFiniteClamp(pathFactor * shockScale * boreBrassB * pressureNL * livingShock,
                                                    0.0, 0.66 + 0.08 * (cBellDirect + cBellFront), 0.0);
        const double fEff = std::pow(std::max(hz, 40.0), 0.88) * std::pow(220.0, 0.12);
        const double scale = std::max(0.16, boreEnergyEnv * 0.90);
        const double ctrlNorm = std::tanh(burgersCtrlLp / scale);
        const double travel = std::min(0.0024, targetBeta / (kTwoPi * fEff)) * sampleRate;
        // Correct the low-order predictor with pressure at the midpoint
        // of the characteristic. Bound the contribution of sharp fronts.
        const double halfD = std::clamp(burgersD0 - 0.5 * travel * ctrlNorm, 2.0, maxBurgersD);
        const double midCtrl = std::tanh(burgersDelay.read(halfD) / scale);
        const double shift = travel * (ctrlNorm + 0.65 * (midCtrl - ctrlNorm));
        const double requestedD = brassFiniteClamp(burgersD0 - shift, 2.0, maxBurgersD, burgersD0);
        const double readD = brassFiniteClamp(std::clamp(requestedD, prevBurgersD - 0.90, prevBurgersD + 0.90),
                                              2.0, maxBurgersD, burgersD0);
        prevBurgersD = readD;
        const double steep = burgersDelay.read(readD);

        // High-headroom gentle bell-flare warmth/protection (NO heavy square-wave peak crushing!)
        const double brassDrive = 1.0 + 0.22 * shockScale * boreBrassB * dynDrive * boreBloom;
        const double flareBias = 0.04 * shockScale * dynDrive;
        const double flareIn = (steep * 1.06 + flareBias) * brassDrive;
        const double adaaOut = flareAdaa.process(flareIn);
        const double flared = (adaaOut - std::tanh(flareBias * brassDrive)) / std::tanh(brassDrive);

        // 4. 3-Band Fixed Brass Bell / Mute Formant Stack + Tactile Mouthpiece Cup & Crisp "Tuh!" Plosive Radiation
        const double mouthTrans = (mouthCupPop * (0.46 + 0.52 * trpArtic) + tongueJet * (0.48 + 0.54 * trpArtic))
                                  * (0.35 + 0.65 * lipGate);
        // Project the trumpet cup resonance through the bell as the tongue
        // lifts. Ease off on hard accents and leave lip feedback unchanged.
        const double cupAccent = (trumpet ? 2.85 : 2.1) * impulse * (2.0 - impulse) + 1.3 * tbnPulse;
        // The large tuba cup also transmits some lip motion directly.
        const double cupRadiation = tuba ? 0.50 * mouthTrans + 0.18 * sweptFlow
                                         : mouthTrans + cupAccent * yCup * lipGate + (trombone ? 0.26 * sweptFlow : 0.0);
        const auto rad = bellRadHp.processAll(flared * 1.24 + cupRadiation);
        double sig = (tuba && mute == 0) ? rad.hp + (0.55 - 0.37 * tubaLow - 0.32 * cBellRadiation) * rad.bp - 0.048 * rad.lp
                    : (trombone && mute == 0) ? rad.hp + (0.665 - 0.437 * tbnLow) * rad.bp
                                         : rad.hp + (mute == 0 ? (0.37 + 1.05 * warmth) * rad.bp : 0.0);
        if (trumpet && mute == 0) {
            const double soft = std::clamp(1.68 - 1.99 * dynDrive, 0.0, 1.0);
            const double lowBell = std::clamp((367.0 - radiationHz) / 145.0, 0.0, 1.0);
            sig = rad.hp + (0.36 + 0.50 * soft + 0.55 * warmth - 0.29 * lowBell) * rad.bp
                - (0.30 * soft + 0.041) * (1.0 - 0.86 * lowBell) * rad.lp;
        }
        sig += bellFormant1.processBandpass(sig) * bellFormant1.k * (cF1Gain - 1.0);
        sig += bellFormant2.processBandpass(sig) * bellFormant2.k * (cF2Gain - 1.0);
        sig += bellFormant3.processBandpass(sig) * bellFormant3.k * (cF3Gain - 1.0);
        // The peak pressure arriving at the bell increases with register.
        // Model the falling incremental transmission of a driven open flare.
        const double load = (mute == 0) ? std::max(0.0, boreEnergyEnv - 0.42) : 0.0;
        const double radiationGain = mute == 0 ? 1.14 / (1.0 + 1.45 * load) : 0.96;
        const double flareNorm = radiationGain / (1.0 + 0.48 * flare);
        // Direct consonant radiation bypasses the bell losses.
        const double attackBleedEnv = std::clamp(snap * 0.85 + releasePulse * 0.45, 0.0, 1.4);
        // Let a little more of the dental jet through only as the tongue
        // lifts. The longer breath noise stays at its original level.
        const double airRadiation = trumpet ? 2.85 + 2.10 * cBellDirect : 1.0;
        const double airColumn = (tuba ? 0.35 - 0.14 * tubaLow : trombone ? 0.30 - 0.13 * tbnLow : 0.0) * voiceEnv * (0.62 + 0.38 * dynDrive);
        const double airLeak = airRadiation * safeReedNoise * airBand
            * (0.12 * trumpetOnset * trumpetOnset * embTongueValve
                                                         + 0.48 * impulse + airColumn + (trumpet ? (0.043 + 0.051 * dynDrive) * voiceEnv : 0.0));
        double tuhArticBleed = ((tongueJet * 0.68 + mouthCupPop * 0.36) * (0.42 + 0.58 * trpArtic) * attackBleedEnv
                                      + airLeak) * lipGate * cMuteBleedScale;
#ifdef CHIMERAX_MOUTH_STUDY
        if (trumpet) tuhArticBleed += mouth.escapingAir * lipGate * cMuteBleedScale;
#endif
        const double ceilOut = bellCeilingLp.processLowpass(sig);
        bellPostLp  = flushDenormal(cBellPostAlpha * bellPostLp  + (1.0 - cBellPostAlpha) * ceilOut);
        bellPostLp2 = flushDenormal(cBellPostAlpha * bellPostLp2 + (1.0 - cBellPostAlpha) * bellPostLp);
        // A single continuous path avoids a cancellation notch in the
        // upper partials from mixing around the two-pole bell loss.
        const double openBell = bellSkirt.processLowpass(
            bellPostLp2 + cBellRadiation * (bellPostLp - bellPostLp2));
        // This is a gain on a ringing waveform. Follow it sample by
        // sample (about 2.8 ms), even between coefficient updates.
        bellGain = bellPlaying ? bellGain + (10.0 * boreEnvAlpha) * (cMuteOutGain - bellGain) : cMuteOutGain;
        double out = ((mute == 0 ? openBell : bellPostLp2) + tuhArticBleed) * flareNorm * bellGain;
        // A re-tongued pedal can add coherently to a returning wave. Keep
        // headroom on those peaks without compressing sustained dynamics.
        if (tuba && mute == 0) out = paspSoftClamp(out, 2.35, 1.05);
        lastOut = out;
        activityEnv = flushDenormal(std::max({ std::abs(out), std::abs(extExcite), activityEnv * actEnvDecay }));
        return out;
    }
};

} // namespace chimerax::dsp
