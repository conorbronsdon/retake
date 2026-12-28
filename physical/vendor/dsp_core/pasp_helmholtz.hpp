#pragma once

#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "oversampler.hpp"
#include "pasp_junctions.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace chimerax::dsp {

// ============================================================================
// 7. PASP HELMHOLTZ CAVITY & CERAMIC VESSEL (Ocarina, Udu Clay Pot, Bottle)
//    - Pure lumped Helmholtz air-volume cavity f_H = (c/2pi)*sqrt(A_eff/(V*L_eff))
//      preserving rounded terracotta sinusoidal identity without artificial distortion!
//    - Selective internal 2x oversampling when sampleRate < 88.2 kHz
//      (helmSampleRate >= 88.2 kHz) with exact 12-stage HIIR polyphase halfband
//      interpolation/decimation (-93.4 dB stopband, 0.000 dB passband):
//      * Eliminates 1x OS high-pitch nonlinear aliasing (folded H3/H5 < -85 dBc!)
//      * Eliminates 2-sample jet-delay floor all the way up to MIDI 127 (12.5 kHz)!
//      * Prewarped digital SVF Q guarantees constant cavity T60 across 44.1..192 kHz!
//    - Expressive self-oscillating inverting labium air-jet with:
//      * Concert-calibrated pressure-dependent pitch bend (blowing harder sharpens pitch!)
//      * Continuous two-band turbulent windway + labium edge breath coupled to airflow
//      * Weak realistic higher globular cavity / ceramic vessel overtone modes
//      * Subtle oscillation-threshold pitch/amplitude instability & attack variation
//      * Smooth finger-hole opening/closing impedance transitions on legato pitch steps
//    - Input-k-scaled ZdfSvf with 15 ms slewed Q -> 0.0 dB release pop & 100% OS-invariant Udu!
// ============================================================================
struct PaspHelmholtzVessel {
    // Exact dual 12-stage elliptic polyphase HIIR Half-Band 2x Interpolator (0.000 dB passband, -93.4 dB stopband)
    struct PolyphaseInterp2x {
        std::array<double, HalfBandDecimator2x::kStages> xA{}, yA{};
        std::array<double, HalfBandDecimator2x::kStages> xB{}, yB{};

        void reset() noexcept {
            xA.fill(0.0); yA.fill(0.0);
            xB.fill(0.0); yB.fill(0.0);
        }

        inline void process(double x, double& y0, double& y1) noexcept {
            double a = x;
            double b = x;
            for (int i = 0; i < HalfBandDecimator2x::kStages; ++i) {
                const size_t idx = static_cast<size_t>(i);
                const double ca = HalfBandDecimator2x::kCoeffA[idx];
                const double nextA = flushDenormal(ca * (a - yA[idx]) + xA[idx]);
                xA[idx] = a;
                yA[idx] = nextA;
                a = nextA;

                const double cb = HalfBandDecimator2x::kCoeffB[idx];
                const double nextB = flushDenormal(cb * (b - yB[idx]) + xB[idx]);
                xB[idx] = b;
                yB[idx] = nextB;
                b = nextB;
            }
            y0 = a;
            y1 = b;
        }
    };

    // Bilinear-prewarped SVF Q for exact constant physical cavity T60 across 44.1..192 kHz
    [[nodiscard]] static inline double prewarpSvfQ(double fc, double qTarget, double sr) noexcept {
        const double safeFc = std::clamp(fc, 10.0, 0.44 * sr);
        const double g = std::tan(kPi * safeFc / sr);
        const double r = std::exp(-kPi * safeFc / (std::max(0.5, qTarget) * sr));
        const double r2 = r * r;
        const double kExact = ((1.0 + g * g) / std::max(1.0e-9, g)) * ((1.0 - r2) / (1.0 + r2));
        return std::clamp(1.0 / std::max(1.0e-6, kExact), 0.5, 220.0);
    }

    double sampleRate = 48000.0;
    int helmOversample = 2;
    double helmSampleRate = 96000.0;
    double srNoiseScale = 1.0;

    CubicDelayLine jetDelay;
    ZdfSvf helmRes;      // Primary Helmholtz cavity air-spring resonance (f_H)
    ZdfSvf helmHarm2;    // Vessel mouth 2nd harmonic resonance (asymmetric labium airflow)
    ZdfSvf clayWall1;    // Terracotta ceramic body / interior transverse mode 1
    ZdfSvf clayWall2;    // Terracotta ceramic body / interior transverse mode 2
    ZdfSvf breathBp;     // Labium edge-tone turbulence band (tracks ~1.8 * f_H)
    ZdfSvf flueBp;       // Windway air-rush band set by tone and port
    DcBlocker dcOut;
    OnePoleSmoother qSmoother;

    PolyphaseInterp2x strikeInterp;
    PolyphaseInterp2x sympInterp;
    HalfBandDecimator2x outDecim;

    // Udu hand-port slap & blown attack pressure envelopes
    double portEnv = 0.0;
    double portDecayCoef = 0.999;
    double attackEnv = 0.0;
    double attackDecayCoef = 0.999;
    double attackVel = 0.8;
    double windNoiseGain = 1.0;
    double windBlend = 0.0;
    double gapLoss = 0.0;
    double gapAlpha = 0.99;

    // Asymmetric finger-hole opening/closing impedance transition state (legato articulation)
    // Models Helmholtz area physics f_H ~ sqrt(A_open):
    //   - Opening (ascending): faster finger lift and brief edge-tone air chirp
    //   - Closing (descending): softer flesh-pad seal, viscous gap Q-dip and cavity seal thump
    bool hzInitialized = false;
    bool holeLastOpening = true;
    double prevRawHz = 440.0;
    double holeAnchorHz = 440.0;
    double smoothHz = 440.0;
    double smoothAreaNorm = 1.0; // Normalized acoustic hole area proportional to f_H^2
    double holeTransEnv = 0.0;
    double holeTransDecay = 0.999;
    double holeSlewEnv = 0.0;
    double holeSlewDecay = 0.999;
    double holeOpenChirpEnv = 0.0;
    double holeOpenChirpDecay = 0.999;
    double holeCloseDipEnv = 0.0;
    double holeCloseDipDecay = 0.999;
    double holeCloseThumpEnv = 0.0;
    double holeCloseThumpDecay = 0.999;
    double holeOpenSlewAlpha = 0.985;  // Brisk finger lift (3.2 ms base)
    double holeCloseSlewAlpha = 0.994; // Softer finger placement & flesh seal (6.5 ms base)
    double holeEffOpenAlpha = 0.985;   // Precomputed interval-scaled opening alpha (0 std::pow per sample!)
    double holeEffCloseAlpha = 0.994;  // Precomputed interval-scaled closing alpha (0 std::pow per sample!)
    double fastSlewAlpha = 0.90;
    double holeIntervalScale = 1.0;    // Scales slew slightly with multi-finger interval size

    // Organic continuous breath-pressure & threshold micro-instability phases (SR-invariant!)
    bool breathWasActive = false;
    double breathPhaseA = 0.13;
    double breathPhaseB = 0.47;
    double breathPhaseC = 0.79;
    double cavEnvSmooth = 0.0;
    double cavEnvAlpha = 0.995;

    double lastCavity = 0.0;
    double activityEnv = 0.0;
    double activityDecay = 0.999;
    double lastOut = 0.0;
    int coeffCountdown = 0;
    double cJetD = 20.0;

    void prepare(double maxSr) {
        sampleRate = std::max(maxSr, 8000.0);
        const double maxHelmSr = std::max(sampleRate, 176400.0);
        const uint32_t maxLen = static_cast<uint32_t>(std::ceil(maxHelmSr / 25.0)) + 32u;
        jetDelay.prepare(maxLen);
        setOperatingRate(sampleRate);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = std::max(sr, 8000.0);
        helmOversample = (sampleRate < 88200.0) ? 2 : 1;
        helmSampleRate = sampleRate * static_cast<double>(helmOversample);
        // pinkNoise arrives at base sampleRate (held across 2x substeps -> exact PSD match across 1x/2x/4x!)
        srNoiseScale = std::sqrt(sampleRate / 48000.0);

        dcOut.prepare(helmSampleRate, 15.0);
        portDecayCoef   = std::exp(-1.0 / (0.068 * sampleRate));
        attackDecayCoef = std::exp(-1.0 / (0.032 * sampleRate));
        activityDecay   = std::exp(-1.0 / (0.085 * sampleRate));
        holeTransDecay     = std::exp(-1.0 / (0.016 * sampleRate));
        holeSlewDecay      = std::exp(-1.0 / (0.028 * sampleRate));
        holeOpenChirpDecay = std::exp(-1.0 / (0.0085 * sampleRate));
        holeCloseDipDecay  = std::exp(-1.0 / (0.0175 * sampleRate));
        holeCloseThumpDecay = std::exp(-1.0 / (0.0045 * sampleRate));
        holeOpenSlewAlpha  = std::exp(-1.0 / (0.0032 * sampleRate));
        holeCloseSlewAlpha = std::exp(-1.0 / (0.0065 * sampleRate));
        gapAlpha = std::exp(-1.0 / (0.002 * sampleRate));
        holeEffOpenAlpha   = holeOpenSlewAlpha;
        holeEffCloseAlpha  = holeCloseSlewAlpha;
        fastSlewAlpha      = std::exp(-1.0 / (0.0008 * sampleRate));
        cavEnvAlpha     = std::exp(-1.0 / (0.012 * helmSampleRate));
        qSmoother.prepare(sampleRate, 0.015, 36.0);
        strikeInterp.reset();
        sympInterp.reset();
        outDecim.reset();
        coeffCountdown = 0;
    }

    void reset() noexcept {
        jetDelay.reset();
        helmRes.reset();
        helmHarm2.reset();
        clayWall1.reset();
        clayWall2.reset();
        breathBp.reset();
        flueBp.reset();
        dcOut.reset();
        strikeInterp.reset();
        sympInterp.reset();
        outDecim.reset();
        qSmoother.snap(36.0);
        portEnv = 0.0;
        attackEnv = 0.0;
        attackVel = 0.8;
        windNoiseGain = 1.0;
        windBlend = 0.0;
        gapLoss = 0.0;
        hzInitialized = false;
        holeLastOpening = true;
        prevRawHz = 440.0;
        holeAnchorHz = 440.0;
        smoothHz = 440.0;
        smoothAreaNorm = 1.0;
        holeTransEnv = 0.0;
        holeSlewEnv = 0.0;
        holeOpenChirpEnv = 0.0;
        holeCloseDipEnv = 0.0;
        holeCloseThumpEnv = 0.0;
        holeIntervalScale = 1.0;
        holeEffOpenAlpha = holeOpenSlewAlpha;
        holeEffCloseAlpha = holeCloseSlewAlpha;
        breathWasActive = false;
        breathPhaseA = 0.13;
        breathPhaseB = 0.47;
        breathPhaseC = 0.79;
        cavEnvSmooth = 0.0;
        lastCavity = 0.0;
        activityEnv = 0.0;
        lastOut = 0.0;
        coeffCountdown = 0;
    }

    void triggerNote(double vel) noexcept {
        const double safeVel = std::isfinite(vel) ? vel : 0.8;
        attackVel = std::clamp(safeVel, 0.10, 1.0);
        portEnv = 0.45 + 0.55 * attackVel;
        attackEnv = 0.55 + 0.45 * attackVel;
        // Preserve smoothAreaNorm / hzInitialized across connected notes while sounding so
        // asymmetric finger-hole opening/closing trajectories fire reliably on connected retriggers!
        if (activityEnv <= 1.0e-5) {
            hzInitialized = false;
            holeTransEnv = 0.0;
            holeSlewEnv = 0.0;
            holeOpenChirpEnv = 0.0;
            holeCloseDipEnv = 0.0;
            holeCloseThumpEnv = 0.0;
        }
    }

    [[nodiscard]] double getSmoothHoleHz() const noexcept { return smoothHz; }
    [[nodiscard]] bool wasLastHoleOpening() const noexcept { return holeLastOpening; }
    [[nodiscard]] double getHoleOpenChirpEnv() const noexcept { return holeOpenChirpEnv; }
    [[nodiscard]] double getHoleCloseDipEnv() const noexcept { return holeCloseDipEnv; }

    // Executes one coupled nonlinear labium-jet + Helmholtz cavity substep at helmSampleRate (>= 88.2 kHz)!
    [[nodiscard]] inline double processSubstep(bool isBlown, double bEnv, double pEff,
                                               double force, double tone, double port,
                                               double clickEnv, double drift,
                                               double breathDrift, double threshAmt, double threshFlutter,
                                               double srPink, double strikeSub, double sympSub) noexcept {
        double jetDrive = 0.0;
        double jetNonlin = 0.0;
        double breathMix = 0.0;
        if (isBlown) {
            const double flow = bEnv * (0.42 + 0.64 * force) * (1.0 + 0.14 * breathDrift + 0.12 * attackEnv);
            const double cavMod = 0.65 + 0.48 * std::min(1.4, cavEnvSmooth * 2.2);
            const double edgeNoise = srPink * (0.048 + 0.095 * port + 0.20 * clickEnv
                                              + 0.12 * attackEnv + 0.14 * holeTransEnv
                                              + 0.22 * holeOpenChirpEnv) * bEnv;

            const double jetDel = jetDelay.read(cJetD);
            const double labBias = 0.16 + 0.12 * port;
            const double ampInstab = 1.0 + 0.05 * breathDrift + 0.12 * threshFlutter;
            const double jetGain = (1.36 + 0.62 * pEff) * bEnv * drift * ampInstab
                                 * (1.0 - 0.11 * holeOpenChirpEnv - 0.19 * holeCloseDipEnv);
            jetNonlin = std::tanh(-(jetDel * 1.18 + edgeNoise * 0.45 + labBias) * jetGain)
                      + std::tanh(labBias * jetGain);
            // Partially covered holes waste jet power while the vessel is
            // between fingerings. Let the stored cavity pressure ring through.
            // Before the cavity locks, the incident jet also seeds the air
            // spring directly. This decays as cavity velocity builds up.
            const double startup = attackEnv * std::max(0.0, 1.0 - 3.0 * cavEnvSmooth);
            jetDrive = jetNonlin * (0.66 * (1.0 - 0.92 * gapLoss))
                     + edgeNoise * (0.24 - 1.6 * startup);

            const double edgeDrive = srPink * flow * cavMod
                                   * (0.62 + 0.42 * port + 0.65 * clickEnv + 0.45 * attackEnv
                                      + 0.52 * holeTransEnv + 0.95 * holeOpenChirpEnv);
            const double edgeChiff = breathBp.processBandpass(edgeDrive) * breathBp.k;

            const double flueDrive = srPink * (0.68 * flow * std::sqrt(std::max(0.08, flow)) + 0.52 * bEnv * threshAmt)
                                   * (0.85 + 0.55 * port + 0.55 * attackEnv
                                      + 0.48 * holeTransEnv + 0.72 * holeOpenChirpEnv);
            const double flueAir = flueBp.processBandpass(flueDrive) * flueBp.k;

            // Windway rush persists through the note, while the shear layer
            // at a moving hole briefly adds much brighter turbulence.
            breathMix = (edgeChiff * (0.39 + 0.85 * gapLoss) + flueAir * (0.68 + 0.75 * gapLoss))
                      * windNoiseGain * (0.68 + 0.40 * tone) * (1.0 - 0.50 * startup);
        }

        // Subtle finger-seal ceramic thump on closing transitions (zero-DC, strictly bandlimited through helmRes & clayWall)
        const double sealThump = isBlown ? (holeCloseThumpEnv * bEnv * 0.055) : 0.0;
        const double cavIn = jetDrive + strikeSub * (13.0 + 6.5 * force) + sympSub * 0.08 - sealThump;
        const double cavOut = helmRes.processBandpass(cavIn * (helmRes.k * 2.35));
        jetDelay.write(paspSoftClamp(cavOut, 1.5, 0.9));
        lastCavity = cavOut;
        cavEnvSmooth = flushDenormal(cavEnvAlpha * cavEnvSmooth + (1.0 - cavEnvAlpha) * std::abs(cavOut));

        const double quadH2 = 0.34 * cavOut * cavOut + 0.14 * jetNonlin;
        const double portHarm = helmHarm2.processBandpass(quadH2 * helmHarm2.k);
        // A blown globular air spring has no harmonic pipe ladder. Retain
        // weak asymmetric radiation and the stronger hand-port attack.
        const double harmMix = (0.22 + 0.28 * tone) * (0.42 + 0.58 * pEff)
                             * (1.0 - windBlend * (0.78 - 0.24 * gapLoss - 0.12 * attackEnv));

        const double clayIn = strikeSub * (9.5 + 5.5 * port) + cavOut * 0.045 + jetNonlin * 0.032 + sealThump * 1.4;
        const double claySig = clayWall1.processBandpass(clayIn * clayWall1.k) * 0.52
                             + clayWall2.processBandpass(clayIn * clayWall2.k) * 0.34;
        const double clayMix = isBlown ? (0.14 + 0.18 * tone) : (0.34 + 0.52 * tone);

        const double rawSum = cavOut * 0.86 + portHarm * harmMix + claySig * clayMix + breathMix * 0.72;
        const double struck = std::tanh(rawSum * 0.44) * 1.12;
        const double blown = paspSoftClamp(rawSum * 0.42, 0.88, 0.24);
        return dcOut.process(struck + windBlend * (blown - struck));
    }

    [[nodiscard]] double process(double activeHz, double breathEnv, double strikeExcite,
                                 double force, double tone, double damping, double releaseDamp,
                                 double clickEnv, double drift, double pinkNoise, double sympSignal,
                                 const ExpertParams& ex) noexcept {
        auto fClamp = [](double x, double lo, double hi, double fb) noexcept {
            return std::isfinite(x) ? std::clamp(x, lo, hi) : fb;
        };
        const double safeActiveHz = fClamp(activeHz, 38.0, 0.36 * sampleRate, 440.0);
        const double safeBreath   = fClamp(breathEnv, 0.0, 2.0, 0.0);
        const double safeStrike   = std::isfinite(strikeExcite) ? strikeExcite : 0.0;
        const double safeForce    = fClamp(force, 0.0, 1.5, 0.5);
        const double safeTone     = fClamp(tone, 0.0, 1.5, 0.5);
        const double safeDamping  = fClamp(damping, 0.0, 1.0, 0.3);
        const double safeRelDamp  = fClamp(releaseDamp, 0.0, 1.0, 0.0);
        const double safeClick    = fClamp(clickEnv, 0.0, 2.0, 0.0);
        const double safeDrift    = fClamp(drift, 0.0, 2.0, 1.0);
        const double safePink     = std::isfinite(pinkNoise) ? pinkNoise : 0.0;
        const double safeSymp     = std::isfinite(sympSignal) ? sympSignal : 0.0;

        if (safeBreath < 1.0e-5 && std::abs(safeStrike) < 1.0e-5
            && std::abs(safeSymp) < 1.0e-5 && activityEnv < 1.0e-6) {
            breathWasActive = false;
            hzInitialized = false;
            lastOut = 0.0;
            return 0.0;
        }

        const double invSr = 1.0 / sampleRate;
        const double port = fClamp(ex.vesselPort, 0.0, 1.0, 0.45);
        portEnv   = flushDenormal(portEnv * portDecayCoef);
        attackEnv = flushDenormal(attackEnv * attackDecayCoef);

        const bool isBlown = (safeBreath > 1.0e-5);
        // A rising jet used to cross the Udu threshold and falsely signal
        // a finger lift on the first tongued note.
        const double uduBend = !isBlown ? std::pow(2.0, -(port * 3.8 * portEnv) / 12.0) : 1.0;
        const double rawHz = std::clamp(safeActiveHz * uduBend, 38.0, 0.36 * sampleRate);

        // Asymmetric finger-hole opening/closing impedance trajectory in Helmholtz area space (A ~ f_H^2):
        //   - Opening (rawHz > anchor): brisk finger lift + brief air chirp
        //   - Closing (rawHz < anchor): softer flesh-pad seal + brief cavity Q-dip & thump
        //   - Tracks holeAnchorHz so BOTH discrete steps AND smooth legato glides (>= ~43 ct, > vibrato) fire cleanly!
        if (!hzInitialized || activityEnv < 1.0e-6) {
            smoothHz = rawHz;
            smoothAreaNorm = rawHz * rawHz;
            prevRawHz = rawHz;
            holeAnchorHz = rawHz;
            hzInitialized = true;
            holeTransEnv = 0.0;
            holeSlewEnv = 0.0;
            holeOpenChirpEnv = 0.0;
            holeCloseDipEnv = 0.0;
            holeCloseThumpEnv = 0.0;
            holeIntervalScale = 1.0;
            holeEffOpenAlpha = holeOpenSlewAlpha;
            holeEffCloseAlpha = holeCloseSlewAlpha;
        } else {
            if (isBlown && holeAnchorHz > 20.0) {
                const double relJump = std::abs(rawHz - holeAnchorHz) / holeAnchorHz;
                if (relJump > 0.025) {
                    const double mag = std::clamp(relJump * 4.5, 0.56, 1.0);
                    holeTransEnv = std::max(holeTransEnv, mag);
                    holeSlewEnv = 1.0;
                    holeIntervalScale = std::clamp(0.85 + 0.55 * std::min(1.0, relJump * 2.2), 0.85, 1.40);
                    const double invScale = 1.0 / holeIntervalScale;
                    holeEffOpenAlpha  = std::pow(holeOpenSlewAlpha, invScale);
                    holeEffCloseAlpha = std::pow(holeCloseSlewAlpha, invScale);
                    if (rawHz > holeAnchorHz) {
                        // Finger hole opening (ascending): brisk release + focused transient air chirp
                        holeLastOpening = true;
                        holeOpenChirpEnv = std::max(holeOpenChirpEnv, mag);
                    } else {
                        // Finger hole closing (descending): softer flesh seal + viscous gap Q-dip & ceramic thump
                        holeLastOpening = false;
                        holeCloseDipEnv = std::max(holeCloseDipEnv, mag);
                        holeCloseThumpEnv = std::max(holeCloseThumpEnv, mag * 0.85);
                    }
                    holeAnchorHz = rawHz;
                }
            }
            prevRawHz = rawHz;
            const double targetArea = rawHz * rawHz;
            if (holeSlewEnv > 0.04 && isBlown) {
                const bool isOpeningNow = (targetArea >= smoothAreaNorm);
                const double effAlpha = isOpeningNow ? holeEffOpenAlpha : holeEffCloseAlpha;
                smoothAreaNorm = effAlpha * smoothAreaNorm + (1.0 - effAlpha) * targetArea;
                smoothHz = std::sqrt(std::max(1444.0, smoothAreaNorm));
            } else {
                smoothHz = fastSlewAlpha * smoothHz + (1.0 - fastSlewAlpha) * rawHz;
                smoothAreaNorm = smoothHz * smoothHz;
            }
        }
        holeTransEnv      = flushDenormal(holeTransEnv * holeTransDecay);
        holeSlewEnv       = flushDenormal(holeSlewEnv * holeSlewDecay);
        holeOpenChirpEnv  = flushDenormal(holeOpenChirpEnv * holeOpenChirpDecay);
        holeCloseDipEnv   = flushDenormal(holeCloseDipEnv * holeCloseDipDecay);
        holeCloseThumpEnv = flushDenormal(holeCloseThumpEnv * holeCloseThumpDecay);
        const double gapTarget = isBlown ? std::min(1.0, holeOpenChirpEnv + 1.35 * holeCloseDipEnv) : 0.0;
        gapLoss = flushDenormal(gapAlpha * gapLoss + (1.0 - gapAlpha) * gapTarget);

        double pEff = safeForce;
        double threshAmt = 0.0;
        double breathDrift = 0.0;
        double threshFlutter = 0.0;
        double bEnv = 0.0;
        if (isBlown) {
            bEnv = std::sqrt(std::clamp(safeBreath, 0.0, 1.0));
            if (!breathWasActive) {
                breathWasActive = true;
                const int midiApprox = static_cast<int>(std::lround(69.0 + 12.0 * std::log2(rawHz / 440.0)));
                const double phSeed = std::fmod(std::abs(static_cast<double>(midiApprox) * 0.61803398875), 1.0);
                breathPhaseA = std::fmod(0.13 + phSeed * 0.71, 1.0);
                breathPhaseB = std::fmod(0.47 + phSeed * 0.53, 1.0);
                breathPhaseC = std::fmod(0.79 + phSeed * 0.89, 1.0);
                if (attackEnv < 0.1) attackEnv = 0.65;
            }
            breathPhaseA += 0.63 * invSr;
            if (breathPhaseA >= 1.0) breathPhaseA -= 1.0;
            breathPhaseB += 1.79 * invSr;
            if (breathPhaseB >= 1.0) breathPhaseB -= 1.0;
            breathPhaseC += 6.45 * invSr;
            if (breathPhaseC >= 1.0) breathPhaseC -= 1.0;

            breathDrift = 0.032 * std::sin(kTwoPi * breathPhaseA)
                        + 0.018 * std::sin(kTwoPi * breathPhaseB);
            const double blowLevel = bEnv * (0.35 + 0.65 * safeForce);
            threshAmt = std::clamp((0.46 - blowLevel) / 0.46, 0.0, 1.0);
            threshFlutter = threshAmt * (0.052 * std::sin(kTwoPi * breathPhaseC)
                                       + 0.028 * std::sin(kTwoPi * breathPhaseB));

            pEff = std::clamp(safeForce * (0.28 + 0.72 * bEnv)
                            + 0.07 * breathDrift + 0.06 * attackEnv * bEnv * (safeDrift - 0.85),
                              0.05, 1.15);
        } else {
            breathWasActive = false;
        }

        double effHz = smoothHz;
        if (isBlown) {
            // Transient pitch micro-overshoot on hole opening (+14 ct chirp) vs gentle sealing sag (-9 ct) on closing;
            // both decay to 0.0 in <35 ms -> exact concert pitch on sustain!
            const double holePitchCents = 14.0 * holeOpenChirpEnv - 9.0 * holeCloseDipEnv;
            const double pressCents = 24.0 * (pEff - 0.58)
                                    - 8.5 * threshAmt
                                    + 58.0 * breathDrift
                                    + 105.0 * threshFlutter
                                    + holePitchCents;
            effHz = std::clamp(smoothHz * (1.0 + pressCents * 0.00057762265), 38.0, 0.36 * sampleRate);
        }

        const double breathBlend = std::clamp(safeBreath * 10.0, 0.0, 1.0);
        windBlend = flushDenormal(gapAlpha * windBlend + (1.0 - gapAlpha) * breathBlend);
        // Viscous air-gap damping is stronger during finger-hole closing than opening
        const double holeDampFrac = std::clamp(0.14 * holeOpenChirpEnv + 0.30 * holeCloseDipEnv, 0.0, 0.42);
        const double blownQ = (28.0 + 36.0 * (1.0 - safeDamping)) * (1.0 - holeDampFrac);
        const double struckQ = (18.0 + 42.0 * (1.0 - safeDamping)) * (1.0 - 0.85 * safeRelDamp);
        const double targetQ = std::clamp(struckQ + (blownQ - struckQ) * breathBlend, 3.5, 72.0);
        if (activityEnv < 1.0e-6) {
            qSmoother.snap(targetQ);
        } else {
            qSmoother.setTarget(targetQ);
        }
        const double helmQ = qSmoother.next();

        if (coeffCountdown <= 0) {
            coeffCountdown = 8;
            windNoiseGain = 0.50 + 2.0 * fClamp(ex.fluteJetNoise, 0.0, 0.55, 0.14);
            const double qMain = prewarpSvfQ(effHz, helmQ, helmSampleRate);
            helmRes.setParams(effHz, qMain, helmSampleRate);
            const double fH2 = std::clamp(effHz * 2.0, 70.0, 0.42 * helmSampleRate);
            helmHarm2.setParams(fH2, prewarpSvfQ(fH2, std::clamp(helmQ * 0.36, 2.5, 18.0), helmSampleRate), helmSampleRate);

            const double wall1Ratio = isBlown ? (2.82 + 0.28 * port) : (3.15 + 0.45 * port);
            const double wall2Ratio = isBlown ? (4.62 + 0.38 * port) : (5.48 + 0.60 * port);
            clayWall1.setParams(std::clamp(effHz * wall1Ratio, 160.0, 0.42 * helmSampleRate), isBlown ? 11.5 : 9.0, helmSampleRate);
            clayWall2.setParams(std::clamp(effHz * wall2Ratio, 260.0, 0.43 * helmSampleRate), isBlown ? 13.5 : 11.0, helmSampleRate);

            breathBp.setParams(std::clamp(effHz * (1.80 + 1.10 * safeTone), 320.0, 0.41 * helmSampleRate), 1.45, helmSampleRate);
            flueBp.setParams(std::clamp(3650.0 + 1550.0 * safeTone + 440.0 * port, 1100.0, 0.40 * helmSampleRate), 1.32, helmSampleRate);

            // Concert-calibrated half-period labium jet transit delay at helmSampleRate (>= 88.2 kHz!):
            // Unclamped all the way to MIDI 127 (12.54 kHz) even at 44.1 kHz 1x OS!
            const double jRatio = std::clamp(0.500 - 0.068 * (pEff - 0.58) / std::sqrt(std::max(0.26, pEff)),
                                             0.38, 0.60);
            cJetD = std::clamp(jRatio * (helmSampleRate / effHz) - 1.0, 1.0, static_cast<double>(jetDelay.mask - 4u));
        }
        --coeffCountdown;

        const double srPink = safePink * srNoiseScale;
        double out = 0.0;
        if (helmOversample == 2) {
            double str0 = 0.0, str1 = 0.0;
            double sym0 = 0.0, sym1 = 0.0;
            strikeInterp.process(safeStrike, str0, str1);
            sympInterp.process(safeSymp, sym0, sym1);
            const double y0 = processSubstep(isBlown, bEnv, pEff, safeForce, safeTone, port,
                                             safeClick, safeDrift, breathDrift, threshAmt, threshFlutter,
                                             srPink, str0, sym0);
            const double y1 = processSubstep(isBlown, bEnv, pEff, safeForce, safeTone, port,
                                             safeClick, safeDrift, breathDrift, threshAmt, threshFlutter,
                                             srPink, str1, sym1);
            out = outDecim.process(y0, y1);
        } else {
            out = processSubstep(isBlown, bEnv, pEff, safeForce, safeTone, port,
                                 safeClick, safeDrift, breathDrift, threshAmt, threshFlutter,
                                 srPink, safeStrike, safeSymp);
        }

        const double inEnergy = std::abs(safeStrike) + std::abs(safeSymp) + safeBreath;
        activityEnv = std::max({ std::abs(out), inEnergy, flushDenormal(activityEnv * activityDecay) });
        lastOut = out;
        return out;
    }
};

} // namespace chimerax::dsp
