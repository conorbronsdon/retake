#pragma once

#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "pasp_junctions.hpp"
#include "zdf_svf.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace chimerax::dsp {

// ============================================================================
// 6. PASP DOUBLY-CURVED SHELL & HARMONIC BELL (Singing Bowl / Handpan / Bell)
//    - 7 primary curved-shell eigenmodes x 2 rotational doublet pairs (14 modes!)
//    - Slot 0 aligned at 1.0 across ALL 3 archetypes (zero pitch dead zone during morph!)
//    - Slot 1 dedicated to Cathedral Bell sub-octave Hum (0.5 * hz) ONLY when shape > 0.5;
//      Handpan (shape ~ 0.5) uses explicit ToneField physics:
//        * Short bare-fingertip impact + rapid steel-dome knock + decoupled FIXED 98 Hz Gu air cavity
//        * Independently damped & coupled 1:2:3 ToneField modes with passive 2-stage coupled-dimple
//          bloom (softly emerging harmonic bloom rather than instant electric-piano attack!)
//        * Strong center-dimple vs shoulder mode-balance contrast & field-dependent Gu/dome coupling!
//    - Tibetan Singing Bowl (shape ~ 0.0 / rim rubbing): finite-aperture Stribeck
//      stick-slip friction junction guaranteeing P_rub > P_damp on the fundamental (2,0)
//      and singing (3,0) doublet pairs, with non-uniform irrational doublet splitting,
//      per-mode principal-axis azimuthal offsets, and humanize-gated deterministic OU
//      rotational stick velocity variation!
//    - Exposes optional Phase 2 shared-shell coupling taps (getGuExcitationTap,
//      getDomeExcitationTap, injectSharedShellEnergy, setHandpanShellTuning) + ToneField API.
// ============================================================================
struct ToneField {
    double fundamentalRatio      = 1.000;
    double octaveRatio           = 2.000;
    double twelfthRatio          = 2.998;

    double fundamentalDecayScale = 0.48; // Natural nitrided-steel Handpan sustain (~2.3-3.2 s)
    double octaveDecayScale      = 0.40; // Independently damped octave (~1.4-2.0 s)
    double twelfthDecayScale     = 0.30; // Independently damped compound fifth (~0.9-1.3 s)

    double fundamentalBloomSec   = 0.0110; // Dimple-to-mode bloom tau (~28-40 ms peak)
    double octaveBloomSec        = 0.0100; // Recomputed for the active field and strike position
    double twelfthBloomSec       = 0.0068; // Recomputed independently of the octave

    double strikePosition        = 0.25; // 0 = center dimple (warm H1+Gu), 1 = shoulder (bright H2+H3+dome)
    double guCoupling            = 1.0;  // Field-dependent coupling to fixed 98 Hz Gu cavity
    double domeCoupling          = 1.0;  // Field-dependent coupling to shared steel dome
};

struct ToneFieldTelemetry {
    double strikePosition      = 0.0;
    double fundamentalEnergy   = 0.0;
    double octaveEnergy        = 0.0;
    double twelfthEnergy       = 0.0;
    double guCavityEnergy      = 0.0;
    double domeShellEnergy     = 0.0;
    double dimpleStoredEnergy  = 0.0; // Total stored energy |z_dimple|^2 across coupled ToneField dimple modes
    double bloomTransferEnergy = 0.0; // Instantaneous Givens-coupled energy transfer rate sin^2(theta)*E_dimple
};

struct BowlMotionTelemetry {
    double rubVelocityRevPerSec = 0.0;
    double effectivePressure    = 0.0;
    double fundamentalBeatHz    = 0.0;
    double overtoneBeatHz       = 0.0;
};

struct PaspBellShell {
    static constexpr int kPairs = 7;      // 7 primary modes x 2 rotational doublets = 14 complex resonators
    static constexpr int kDomeModes = 3;  // 3 fixed nitrided-steel Handpan dome shell coupling modes
    static constexpr int kBloomModes = 3; // 3 independently coupled Handpan ToneField modes (1.0, 2.0, 3.0)
    static constexpr int kBloomPairIdx[kBloomModes] = { 0, 2, 3 };

    [[nodiscard]] static inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    [[nodiscard]] static inline double finiteOr(double x, double fallback = 0.0) noexcept {
        return std::isfinite(x) ? x : fallback;
    }

    double sampleRate = 48000.0;
    double reA[kPairs]{}, imA[kPairs]{};
    double reB[kPairs]{}, imB[kPairs]{};
    double cReA[kPairs]{}, cImA[kPairs]{};
    double cReB[kPairs]{}, cImB[kPairs]{};
    double modeR[kPairs]{};
    double gainM[kPairs]{};
    double rubAmpM[kPairs]{};
    double rubSelM[kPairs]{};
    double panM[kPairs]{};
    double cosPhiM[kPairs]{};
    double sinPhiM[kPairs]{};

    // Exact passive orthogonal Givens-coupled dimple bloom modes for Handpan ToneField (1.0, 2.0, 3.0):
    //   [z_d']   [ r_d * e^{jw}       0       ] [ cos(theta)  -sin(theta) ] [ z_d ]
    //   [z_a'] = [       0       r_a * e^{jw} ] [ sin(theta)   cos(theta) ] [ z_a ]
    // Guarantees exact Euclidean energy passivity E[n] <= max(r_d, r_a)^2 * E[n-1] < E[n-1]
    // unconditionally for ALL states, ALL sample rates, and ALL theta!
    double dimpleARe[kBloomModes]{}, dimpleAIm[kBloomModes]{};
    double dimpleBRe[kBloomModes]{}, dimpleBIm[kBloomModes]{};
    double bloomPhaseRem[kBloomModes]{};
    double bloomStepFrac[kBloomModes]{}; // (1 - exp(-1 / (tau_bloom * sr))): exact SR-invariant pi/2 rotation!
    double directFracM[kBloomModes]{ 1.0, 1.0, 1.0 };
    double bloomFracM[kBloomModes]{ 0.0, 0.0, 0.0 };
    double strikeEdgeEnv = 0.0;
    double strikeEdgeDecay = 0.995;
    double strikePosOverride = -1.0; // <0 = auto from tone/force/pluckPos; [0..1] = explicit dimple->shoulder
    ToneField activeToneField{};
    ToneFieldTelemetry toneFieldTelemetry{};

    // Singing Bowl organic rotational stick velocity & pressure OU drift (strictly 0 when humanize=0!)
    XorShift64 rubRng;
    OuDrift rubVelSlow;
    OuDrift rubVelMed;
    OuDrift rubPressDrift;
    BowlMotionTelemetry bowlTelemetry{};

    // Decoupled fixed-frequency Handpan Helmholtz Gu air cavity (never pitch-tracks activeHz!)
    double guFreqHz = 98.0; // G2 (~98 Hz), classic D-Kurd Handpan Helmholtz Gu port tuning
    double guRe = 0.0, guIm = 0.0;
    double guCRe = 1.0, guCIm = 0.0;
    double guGain = 0.0;

    // 3 fixed-frequency shared nitrided-steel Handpan dome body modes (independent of note pitch!)
    double domeRootHz = 293.6648; // D4 shell dome reference
    double domeRe[kDomeModes]{}, domeIm[kDomeModes]{};
    double domeCRe[kDomeModes]{}, domeCIm[kDomeModes]{};
    double domeGain[kDomeModes]{};

    // Physical mallet / bare-fingertip flesh contact compliance + suede rub friction noise filter
    double malletLpState = 0.0;
    double malletLpAlpha = 0.7;
    double slapLpState = 0.0;
    double slapLpAlpha = 0.85;
    ZdfSvf skinContact;
    // A broad finger-pad knock and three short, unpitched shell responses.
    ZdfSvf padKnock;
    ZdfSvf shellTap[3];
    double padDecay = 0.0;
    double padNoiseGain = 1.0;
    bool padActive = false;
    double pointOffset = 0.0;
    double skinLoad = 0.0;
    double skinDecay = 0.0;
    double rubNoiseLpState = 0.0;
    double rubNoiseLpAlpha = 0.85;

    // Warm interior bowl air-body lowpass halo (gives Tibetan bowl vocal warmth on high notes)
    double bowlBodyLpState = 0.0;
    double bowlBodyLpAlpha = 0.90;

    // Anti-aliased output saturation (ADAA1 + 2x midpoint when sr < 88.2 kHz -> zero 1x OS aliasing!)
    AdaaTanh outSatL;
    AdaaTanh outSatR;
    double prevSumL = 0.0;
    double prevSumR = 0.0;

    // Optional Phase 2 shared engine-level Handpan cavity/shell coupling hooks
    double sharedGuFeed = 0.0;
    double sharedDomeFeed = 0.0;
    double lastGuTap = 0.0;
    double lastDomeTap = 0.0;

    double rubPhase = 0.0;
    double lastOut = 0.0;
    int coeffCountdown = 0;

    // Doubly-curved shell modal frequency ratios for 3 acoustic archetypes:
    // Slot 0 = aligned 1.0 fundamental/prime;
    // Slot 1 = Cathedral Bell sub-octave Hum (0.500 * hz, ONLY active for Bell shape > 0.5;
    //          Handpan uses decoupled fixed-frequency Helmholtz Gu resonator instead!)
    static constexpr double kBowlRatios[kPairs]    = { 1.000, 0.500, 2.756,  5.245,  8.380, 12.10,  16.40  };
    static constexpr double kHandpanRatios[kPairs] = { 1.000, 0.500, 2.000,  2.998,  4.160,  5.580,  7.220 };
    static constexpr double kBellRatios[kPairs]    = { 1.000, 0.500, 1.1892, 1.4983, 2.000,  2.9966, 4.000 };

    // Modal amplitude weights for each archetype:
    // - Bowl: fundamental (2,0) strongly dominant + warm (3,0) singing overtone, tamed upper alarm modes
    // - Handpan: Slot 1 = 0.00 (NO pitch-tracking 0.5*hz!), tuned 1:2:3 tone field + crisp steel partials
    // - Bell: classic minor-third tierce + strong sub-octave Hum (0.58)
    static constexpr double kBowlAmps[kPairs]      = { 1.00, 0.00, 0.42, 0.16, 0.065, 0.028, 0.012 };
    static constexpr double kHandpanAmps[kPairs]   = { 1.00, 0.00, 0.66, 0.44, 0.145, 0.072, 0.035 };
    static constexpr double kBellAmps[kPairs]      = { 0.92, 0.58, 0.72, 0.44, 0.850, 0.380, 0.200 };

    // Proportional fractional rotational doublet detuning eps_i (wall-thickness / oval-dimple asymmetry df/f)
    // - Hand-hammered Tibetan Singing Bowl: non-uniform irrational splitting ratios across (2,0)/(3,0)/(4,0)...
    //   so beating modulation feels hypnotic & living rather than LFO-regular!
    // - Handpan / Bell: oval-dimple & cast-bronze doublet splitting
    static constexpr double kBowlDoubletEps[kPairs] = { 0.0029, 0.0024, 0.0073, 0.0041, 0.0089, 0.0053, 0.0097 };
    static constexpr double kDoubletEps[kPairs]     = { 0.0038, 0.0028, 0.0054, 0.0048, 0.0058, 0.0064, 0.0070 };
    // Per-mode principal-axis azimuthal offsets (rad) for hammered bronze wall-thickness irregularity
    static constexpr double kAxisOffsetRad[kPairs]  = { 0.00, 0.73, 1.19, 2.08, 0.41, 1.67, 2.54 };

    // Circumferential nodal diameter orders m_i for rotating rim stick-slip cos(m*theta)/sin(m*theta)
    static constexpr int kNodalOrder[kPairs]       = { 2, 2, 3, 4, 5, 6, 7 };

    // Fixed nitrided-steel Handpan dome shell ratios relative to domeRootHz (293.7 Hz D4 -> 294, 440, 885 Hz)
    static constexpr double kDomeRatios[kDomeModes] = { 1.000, 1.4983, 3.014 };
    static constexpr double kDomeT60s[kDomeModes]   = { 0.52,  0.38,   0.14  };
    static constexpr double kDomeAmps[kDomeModes]   = { 0.16,  0.13,   0.14  };

    // Optional Phase 2 tuning, ToneField strike position & shared-shell coupling API (100% backward-compatible!)
    void setGuFrequencyHz(double hz) noexcept {
        guFreqHz = finiteClamp(hz, 65.0, 145.0, 98.0);
        coeffCountdown = 0;
    }

    void setHandpanShellTuning(double guHz, double shellRootHz) noexcept {
        guFreqHz = finiteClamp(guHz, 65.0, 145.0, 98.0);
        domeRootHz = finiteClamp(shellRootHz, 180.0, 480.0, 293.6648);
        coeffCountdown = 0;
    }

    // Explicit Handpan ToneField strike position: <0 = auto, 0.0 = center dimple, 1.0 = shoulder/rim
    void setToneFieldStrikePosition(double pos01) noexcept {
        if (!std::isfinite(pos01) || pos01 < 0.0) {
            strikePosOverride = -1.0;
        } else {
            strikePosOverride = std::clamp(pos01, 0.0, 1.0);
        }
        coeffCountdown = 0;
    }

    [[nodiscard]] ToneField getActiveToneField() const noexcept { return activeToneField; }
    [[nodiscard]] ToneFieldTelemetry getToneFieldTelemetry() const noexcept { return toneFieldTelemetry; }
    [[nodiscard]] BowlMotionTelemetry getBowlMotionTelemetry() const noexcept { return bowlTelemetry; }

    void injectSharedShellEnergy(double guFeed, double domeFeed) noexcept {
        sharedGuFeed = finiteClamp(guFeed, -2.0, 2.0, 0.0);
        sharedDomeFeed = finiteClamp(domeFeed, -2.0, 2.0, 0.0);
    }

    [[nodiscard]] double getGuExcitationTap() const noexcept { return lastGuTap; }
    [[nodiscard]] double getDomeExcitationTap() const noexcept { return lastDomeTap; }

    void prepare(double maxSr) {
        sampleRate = finiteClamp(maxSr, 8000.0, 384000.0, 48000.0);
        for (int i = 0; i < kPairs; ++i) {
            cosPhiM[i] = std::cos(kAxisOffsetRad[i]);
            sinPhiM[i] = std::sin(kAxisOffsetRad[i]);
        }
        setOperatingRate(sampleRate);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = finiteClamp(sr, 8000.0, 384000.0, 48000.0);
        rubVelSlow.prepare(sampleRate, 0.22);
        rubVelMed.prepare(sampleRate, 0.85);
        rubPressDrift.prepare(sampleRate, 0.35);
        strikeEdgeDecay = std::exp(-1.0 / (0.015 * sampleRate));
        padNoiseGain = std::sqrt(sampleRate / 48000.0);
        shellTap[0].setParams(695.0, 26.0, sampleRate);
        shellTap[1].setParams(1197.0, 21.0, sampleRate);
        shellTap[2].setParams(2052.0, 25.0, sampleRate);
        padDecay = std::exp(-1.0 / (0.0015 * sampleRate));
        skinDecay = std::exp(-1.0 / (0.0038 * sampleRate));
        coeffCountdown = 0;
    }

    void reset() noexcept {
        for (int i = 0; i < kPairs; ++i) {
            reA[i] = imA[i] = reB[i] = imB[i] = 0.0;
            cReA[i] = 1.0; cImA[i] = 0.0;
            cReB[i] = 1.0; cImB[i] = 0.0;
            modeR[i] = 0.999;
            gainM[i] = 0.0;
            rubAmpM[i] = 0.0;
            rubSelM[i] = 0.0;
            panM[i] = (i % 2 == 0) ? -1.0 : 1.0;
            cosPhiM[i] = std::cos(kAxisOffsetRad[i]);
            sinPhiM[i] = std::sin(kAxisOffsetRad[i]);
        }
        for (int k = 0; k < kBloomModes; ++k) {
            dimpleARe[k] = dimpleAIm[k] = 0.0;
            dimpleBRe[k] = dimpleBIm[k] = 0.0;
            bloomPhaseRem[k] = 0.0;
            bloomStepFrac[k] = 0.0;
            directFracM[k] = 1.0;
            bloomFracM[k] = 0.0;
        }
        strikeEdgeEnv = 0.0;
        activeToneField = ToneField{};
        toneFieldTelemetry = ToneFieldTelemetry{};
        bowlTelemetry = BowlMotionTelemetry{};
        rubRng.seed(0xB071C0FFEE1953ULL);
        rubVelSlow.reset(0.0);
        rubVelMed.reset(0.0);
        rubPressDrift.reset(0.0);
        guRe = guIm = 0.0;
        guCRe = 1.0; guCIm = 0.0;
        guGain = 0.0;
        for (int j = 0; j < kDomeModes; ++j) {
            domeRe[j] = domeIm[j] = 0.0;
            domeCRe[j] = 1.0; domeCIm[j] = 0.0;
            domeGain[j] = 0.0;
        }
        malletLpState = 0.0;
        slapLpState = 0.0;
        skinContact.reset();
        resetPad();
        skinLoad = 0.0;
        rubNoiseLpState = 0.0;
        bowlBodyLpState = 0.0;
        outSatL.reset();
        outSatR.reset();
        prevSumL = 0.0;
        prevSumR = 0.0;
        sharedGuFeed = 0.0;
        sharedDomeFeed = 0.0;
        lastGuTap = 0.0;
        lastDomeTap = 0.0;
        rubPhase = 0.0;
        lastOut = 0.0;
        coeffCountdown = 0;
    }

    void resetPad() noexcept {
        padKnock.reset();
        for (auto& mode : shellTap) mode.reset();
        padActive = false;
        pointOffset = 0.0;
    }

    inline void process(double activeHz, double strikeExcite, double rubEnv,
                        double force, double tone, double damping, double releaseDamp,
                        double pinkNoise, double sympSignal,
                        const ExpertParams& ex,
                        double& outL, double& outR) noexcept {
        // Strict finite input sanitization (prevents NaN/Inf state poisoning!)
        const double shape = finiteClamp(ex.shellShape, 0.0, 1.0, 0.5);
        const double hz = finiteClamp(activeHz, 35.0, 0.38 * sampleRate, 220.0);
        const double safeStrike = finiteClamp(strikeExcite, -16.0, 16.0, 0.0);
        const double safeRub = finiteClamp(rubEnv, 0.0, 1.0, 0.0);
        const double safeForce = finiteClamp(force, 0.0, 1.0, 0.5);
        const double safeTone = finiteClamp(tone, 0.0, 1.0, 0.5);
        const double safeDamp = finiteClamp(damping, 0.0, 1.0, 0.2);
        const double safeRelDamp = finiteClamp(releaseDamp, 0.0, 1.0, 0.0);
        const double safePink = finiteClamp(pinkNoise, -4.0, 4.0, 0.0);
        const double safeSymp = finiteClamp(sympSignal, -4.0, 4.0, 0.0);
        const double safeRelScale = finiteClamp(ex.releaseScale, 0.25, 2.5, 1.0);
        const double safeSpread = finiteClamp(ex.modalSpread, 0.0, 0.90, 0.24);
        const double safeSlope = finiteClamp(ex.modalDecaySlope, 0.2, 2.0, 1.0);
        const double safePluckPos = finiteClamp(ex.pluckPos, 0.05, 0.50, 0.22);
        const double safeHum = finiteClamp(ex.humanize, 0.0, 1.0, 0.0);

        // Smooth tri-archetype blend weights (bowlW + handpanW + bellW == 1.0 everywhere)
        const double bowlW    = std::clamp(1.0 - 2.0 * shape, 0.0, 1.0);
        const double handpanW = std::clamp(1.0 - 2.0 * std::abs(shape - 0.5), 0.0, 1.0);
        const double bellW    = std::clamp(2.0 * shape - 1.0, 0.0, 1.0);

        const bool rubActive = (safeRub > 1.0e-9);
        // Smooth physical contact presence (linear in rubEnv near 0 so tiny rubEnv=1e-5..1e-3
        // never triggers a discontinuity or artificial onset jump, saturating cleanly by rubEnv >= 0.125!)
        const double contactPresence = std::clamp(safeRub * 8.0, 0.0, 1.0);
        const double effHandpanW = handpanW * (1.0 - std::clamp(safeRub * 12.0, 0.0, 1.0));

        // Restrict fingertip voicing to the Handpan side of each morph.
        const double u = std::max(0.0, 2.0 * effHandpanW - 1.0);
        const double pad = u * u * (3.0 - 2.0 * u);

        // Sample the existing excitation noise once per touch. Explicit
        // dimple/shoulder placement always takes priority.
        if (pad > 0.0 && strikeEdgeEnv < 1.0e-5 && std::abs(safeStrike) > 1.0e-5) {
            pointOffset = std::clamp(1.45 * safePink, -0.46, 0.46);
            coeffCountdown = 0;
        }

        if (coeffCountdown <= 0) {
            coeffCountdown = 16;
            const double sr = sampleRate;
            const double nyqLim = 0.44 * sr;
            const double srNorm = 48000.0 / sr;
            const double bright = std::clamp(0.32 + 1.05 * safeTone, 0.15, 1.45);
            const double baseT60 = std::clamp((4.8 - 4.1 * safeDamp) * safeRelScale,
                                              0.18, 9.0) * (1.0 - 0.82 * safeRelDamp);
            const double beatScale = 0.65 + 0.90 * (1.0 - std::abs(shape - 0.18));
            const double spread = beatScale * (0.75 + 0.65 * safeSpread);

            // Handpan ToneField geometry & center-dimple vs shoulder strike position:
            //   fieldScale: 0 = large low Ding/D3 dimple (147 Hz), 1 = small high A4+ dimple (440+ Hz)
            const double fieldScale = std::clamp(std::log2(std::max(hz, 110.0) / 146.83) * 0.5, 0.0, 1.0);
            const double autoStrikePos = std::clamp(0.55 * safeTone + 0.28 * safeForce + 0.55 * (safePluckPos - 0.24), 0.0, 1.0);
            const double strikePos = (strikePosOverride >= 0.0) ? strikePosOverride
                : std::clamp(autoStrikePos + pad * (safeHum * pointOffset + 0.15 * fieldScale - 0.08), 0.0, 1.0);

            activeToneField.fundamentalRatio      = kHandpanRatios[0];
            activeToneField.octaveRatio           = kHandpanRatios[2];
            activeToneField.twelfthRatio          = kHandpanRatios[3];
            activeToneField.fundamentalDecayScale = 0.50 - 0.06 * fieldScale;
            activeToneField.octaveDecayScale      = 0.42 - 0.05 * fieldScale;
            activeToneField.twelfthDecayScale     = 0.30 - 0.04 * fieldScale;
            activeToneField.fundamentalBloomSec   = std::clamp(0.0135 - 0.0040 * fieldScale - 0.0025 * strikePos, 0.0060, 0.0160);
            activeToneField.octaveBloomSec        = 0.025 - 0.006 * fieldScale - 0.008 * strikePos;
            activeToneField.twelfthBloomSec       = 0.034 - 0.009 * fieldScale - 0.011 * strikePos;
            // Feed almost all the strike through the passive dimple rotation.
            // Smaller fields bloom sooner, with the twelfth leading the octave.
            if (pad > 0.0) {
                auto& field = activeToneField;
                const double size = 1.0 - 0.24 * fieldScale - 0.14 * strikePos;
                field.fundamentalDecayScale += pad * 0.13;
                field.octaveDecayScale      += pad * 0.09;
                field.twelfthDecayScale     += pad * 0.05;
                field.fundamentalBloomSec += pad * (0.0071 * size - field.fundamentalBloomSec);
                field.octaveBloomSec      += pad * (0.0068 * size - field.octaveBloomSec);
                field.twelfthBloomSec     += pad * (0.0053 * size - field.twelfthBloomSec);
            }
            activeToneField.strikePosition        = strikePos;
            activeToneField.guCoupling            = (1.24 - 0.52 * strikePos) * (1.12 - 0.36 * fieldScale);
            activeToneField.domeCoupling          = (0.62 + 0.78 * strikePos) * (0.85 + 0.34 * fieldScale);

            // Physical mallet/fingertip contact compliance lowpass cutoff (strictly SR-invariant)
            // Bare fingertip flesh on nitrided Handpan steel is softer/rounder than a hard EP hammer!
            const double bowlMalletFc = 560.0 + 820.0 * safeTone + 360.0 * safeForce;
            const double fingerFc     = 480.0 + 780.0 * safeTone + 380.0 * safeForce + 340.0 * strikePos;
            const double bellClapFc   = 4600.0 + 3200.0 * safeTone;
            double contactFc = bowlMalletFc * bowlW + fingerFc * handpanW + bellClapFc * bellW;
            if (rubActive) {
                // Soft suede puja stick rounds off harsh attack clicks proportionally to contact presence
                const double suedeFc = 380.0 + 480.0 * safeTone + 220.0 * safeForce;
                contactFc = contactFc + (suedeFc - contactFc) * contactPresence;
            }
            malletLpAlpha = std::exp(-kTwoPi * std::clamp(contactFc, 260.0, 0.40 * sr) / sr);
            slapLpAlpha = std::exp(-kTwoPi * std::clamp(1850.0 + 1350.0 * strikePos, 650.0, 0.40 * sr) / sr);
            skinContact.setParams(1050.0 + 1550.0 * strikePos, 1.35, sr);
            if (pad > 0.0) {
                padActive = true;
                padKnock.setParams(620.0 + 220.0 * fieldScale + 530.0 * strikePos, 2.0, sr);
            } else if (padActive) {
                resetPad();
            }
            rubNoiseLpAlpha = std::exp(-kTwoPi * std::clamp(700.0 + 900.0 * safeTone, 350.0, 0.35 * sr) / sr);
            bowlBodyLpAlpha = std::exp(-kTwoPi * std::clamp(680.0 + 520.0 * safeTone, 300.0, 0.30 * sr) / sr);

            // Archetype-specific high-frequency warmth rolloff
            const double rolloffHz = 3000.0 * bowlW + 3400.0 * handpanW + 6800.0 * bellW;
            const double tiltExp = (bright - 0.72) * (0.30 * bowlW + 0.40 * handpanW + 0.55 * bellW);
            const double slope = safeSlope;
            // Small strain-dependent pitch lift relaxes with the contact.
            // Keep it off the fixed air and dome resonators.
            const double strain = pad * std::min(1.0, strikeEdgeEnv * 0.30);

            for (int i = 0; i < kPairs; ++i) {
                double ratio = 1.0;
                double amp = 0.0;
                if (shape < 0.5) {
                    const double t = shape * 2.0;
                    ratio = kBowlRatios[i] + (kHandpanRatios[i] - kBowlRatios[i]) * t;
                    amp   = kBowlAmps[i]   + (kHandpanAmps[i]   - kBowlAmps[i])   * t;
                } else {
                    const double t = (shape - 0.5) * 2.0;
                    ratio = kHandpanRatios[i] + (kBellRatios[i] - kHandpanRatios[i]) * t;
                    amp   = kHandpanAmps[i]   + (kBellAmps[i]   - kHandpanAmps[i])   * t;
                }

                // Handpan ToneField center-dimple vs shoulder nodal excitation contrast:
                // - Center dimple (strikePos=0): strong warm fundamental (1.0) & Gu air puff, suppressed octave/12th!
                // - Shoulder/rim  (strikePos=1): blooming octave (2.0), compound fifth (3.0) & crisp steel knock!
                if (effHandpanW > 1.0e-4) {
                    double hpScale = 1.0;
                    // A finite contact patch attenuates the small fields more strongly.
                    // Restore some upper-mode excitation there, keeping the Ding round.
                    if (i == 0) {
                        hpScale = (1.32 - 0.42 * strikePos) * (0.96 + 0.10 * fieldScale)
                                * (1.0 + pad * (0.06 + 0.28 * fieldScale));
                    } else if (i == 2) {
                        hpScale = (0.34 + 1.18 * strikePos) * (1.0 + pad * (-0.54 + 0.60 * fieldScale));
                    } else if (i == 3) {
                        hpScale = (0.18 + 1.38 * strikePos) * (1.0 + pad * (-0.60 + 0.62 * fieldScale));
                    } else if (i >= 4) {
                        hpScale = (0.34 + 1.24 * strikePos) * (1.0 - pad * 0.77);
                    }
                    amp *= (1.0 + effHandpanW * (hpScale - 1.0));
                }

                // The two faint upper partials approach 4.08x and 5.40x.
                if (i == 4) ratio -= 0.080 * pad;
                if (i == 5) ratio -= 0.180 * pad;
                const double fA = hz * ratio * (1.0 + strain * (i == 0 ? 0.026 : 0.013));
                const double epsMode = kBowlDoubletEps[i] * bowlW + kDoubletEps[i] * (1.0 - bowlW);
                // Keep the tuned field pair close and soften the increase in
                // fundamental beat rate on small, high bowls.
                const double split = fA * epsMode * spread * (1.0 - 0.64 * effHandpanW + 0.14 * pad);
                const double rimSplit = (i == 0) ? split / std::sqrt(1.0 + split * split * 0.22) : split;
                double fB = fA + split + bowlW * (rimSplit - split);
                // Put the octave's weaker axis on the flat side of the tuned mode.
                if (i == 2) fB -= pad * 2.10 * split;
                if (i == 0) bowlTelemetry.fundamentalBeatHz = std::abs(fB - fA);
                if (i == 2) bowlTelemetry.overtoneBeatHz    = std::abs(fB - fA);

                const int bIdxCfg = (i == 0) ? 0 : ((i == 2) ? 1 : ((i == 3) ? 2 : -1));
                if (fA > nyqLim || fA < 22.0 || amp <= 1.0e-6) {
                    reA[i] = imA[i] = reB[i] = imB[i] = 0.0;
                    cReA[i] = cImA[i] = cReB[i] = cImB[i] = 0.0;
                    modeR[i] = 0.0;
                    gainM[i] = 0.0;
                    rubAmpM[i] = 0.0;
                    rubSelM[i] = 0.0;
                    if (bIdxCfg >= 0) {
                        dimpleARe[bIdxCfg] = dimpleAIm[bIdxCfg] = 0.0;
                        dimpleBRe[bIdxCfg] = dimpleBIm[bIdxCfg] = 0.0;
                        bloomPhaseRem[bIdxCfg] = 0.0;
                        bloomStepFrac[bIdxCfg] = 0.0;
                        directFracM[bIdxCfg] = 1.0;
                        bloomFracM[bIdxCfg] = 0.0;
                    }
                    continue;
                }

                // Higher partials decay faster; Handpan ToneField has distinct independent 1:2:3 decay
                // hierarchy. Preset 21 targets roughly 4 / 2.3 / 1.3 s before release.
                double modeT60 = std::max(0.035, baseT60 / std::pow(std::max(0.6, ratio), 0.58 * slope));
                if (effHandpanW > 1.0e-4) {
                    double hpDecayMul = 1.0;
                    if (i == 0)      hpDecayMul = activeToneField.fundamentalDecayScale;
                    else if (i == 2) hpDecayMul = activeToneField.octaveDecayScale;
                    else if (i == 3) hpDecayMul = activeToneField.twelfthDecayScale;
                    else if (i >= 4) hpDecayMul = (0.16 + 0.14 * pad) - (0.03 + 0.055 * pad) * static_cast<double>(i - 4);
                    const double blendedMul = 1.0 + effHandpanW * (hpDecayMul - 1.0);
                    modeT60 = std::max(0.028, modeT60 * std::clamp(blendedMul, 0.08, 1.0));
                }
                const double r = std::exp(-6.907755278982137 / (modeT60 * sr));
                modeR[i] = r;

                const double wA = kTwoPi * fA / sr;
                const double wB = kTwoPi * std::min(fB, nyqLim) / sr;
                cReA[i] = r * std::cos(wA);
                cImA[i] = r * std::sin(wA);
                cReB[i] = r * std::cos(wB);
                cImB[i] = r * std::sin(wB);

                // Configure exact orthogonal Givens-coupled dimple bloom for Handpan 1:2:3 ToneField modes:
                //   bloomStepFrac = 1 - exp(-1 / (tau_bloom * sr)) guarantees total integrated rotation == pi/2
                //   across ALL sample rates with exact Euclidean passivity E[n] <= r^2 * E[n-1] < E[n-1]!
                if (bIdxCfg >= 0) {
                    const double tauBloom = (bIdxCfg == 0) ? activeToneField.fundamentalBloomSec
                                          : (bIdxCfg == 1) ? activeToneField.octaveBloomSec
                                                           : activeToneField.twelfthBloomSec;
                    bloomStepFrac[bIdxCfg] = -std::expm1(-1.0 / (std::max(0.002, tauBloom) * sr));
                    const double hpDirect = (bIdxCfg == 0) ? (0.14 + 0.10 * strikePos)
                                          : (bIdxCfg == 1) ? (0.12 + 0.16 * strikePos)
                                                           : (0.16 + 0.20 * strikePos);
                    // Unit-norm energy split: direct^2 + bloom^2 == 1.0 when effHandpanW == 1.0
                    const double dFrac = 1.0 + effHandpanW * (hpDirect * (1.0 - 0.94 * pad) - 1.0);
                    const double bFrac = std::sqrt(std::max(0.0, 1.0 - dFrac * dFrac));
                    directFracM[bIdxCfg] = dFrac;
                    bloomFracM[bIdxCfg]  = bFrac * effHandpanW;
                }

                const double hiTilt = std::pow(std::max(0.6, ratio), tiltExp);
                const double rolloff = 1.0 / (1.0 + std::pow(fA / rolloffHz, 2.0));
                const double modeWeight = amp * hiTilt * rolloff;

                // Sample-rate-invariant impulsive modal gain (rub attenuation applied live per-sample below!)
                // Match the integrated fingertip impulse to the local modal mass.
                // Leave headroom for coherent addition of both axes and the air port.
                const double fieldDrive = (i == 0) ? 0.17 : (i == 2) ? 0.23 : (i == 3) ? 0.33 : 0.65;
                gainM[i] = modeWeight * 0.056 * srNorm * (1.0 + effHandpanW * (fieldDrive - 1.0));
                rubAmpM[i] = modeWeight;

                // Finite suede-mallet spatial aperture selectivity:
                // Strongly pumps fundamental (2,0) doublet, gently brings in singing (3,0) overtone with force/tone,
                // and NEVER self-oscillates high alarm modes (m >= 4)!
                if (i == 0) {
                    rubSelM[i] = 1.00;
                } else if (i == 1) {
                    rubSelM[i] = 0.22;
                } else if (i == 2) {
                    rubSelM[i] = 0.24 + (0.34 + 0.27 * bowlW) * safeTone * (0.45 + 0.55 * safeForce);
                } else {
                    rubSelM[i] = 0.0;
                }

                panM[i] = ((i & 1) == 0 ? -1.0 : 1.0) * (0.30 + 0.52 * safeSpread);
            }

            // Decoupled FIXED-FREQUENCY Handpan Helmholtz Gu air cavity (independent of activeHz!)
            const double fGu = std::clamp(guFreqHz, 65.0, std::min(145.0, nyqLim));
            const double guT60 = std::clamp((0.34 - 0.15 * safeDamp) * std::clamp(safeRelScale, 0.4, 1.6),
                                            0.11, 0.52) * (1.0 - 0.55 * safeRelDamp);
            const double rGu = std::exp(-6.907755278982137 / (guT60 * sr));
            const double wGu = kTwoPi * fGu / sr;
            guCRe = rGu * std::cos(wGu);
            guCIm = rGu * std::sin(wGu);
            // Field- & position-dependent Gu cavity coupling (strongest on low Ding & center dimple hits,
            // calibrated so the fixed 98 Hz Gu air puff NEVER overpowers low-register F#3/G3 fundamentals!)
            guGain = effHandpanW * 0.0046 * activeToneField.guCoupling * srNorm * (1.0 - pad * (0.12 + 0.20 * fieldScale));

            // Fixed nitrided-steel Handpan dome shell body resonances (shared-shell acoustic signature!)
            // Preserve state & decay coeffs when effHandpanW <= 1e-4 (zeroing drive gain only) so ringing
            // dome tails decay naturally across live morph / rub transitions!
            for (int j = 0; j < kDomeModes; ++j) {
                const double fD = domeRootHz * kDomeRatios[j];
                if (fD > nyqLim || fD < 40.0) {
                    domeRe[j] = domeIm[j] = 0.0;
                    domeCRe[j] = domeCIm[j] = 0.0;
                    domeGain[j] = 0.0;
                    continue;
                }
                // Extend only the upper dome wash. A long shell root can mask the Gu.
                const double wash = j == 0 ? 1.0 : 1.0 + 1.45 * pad;
                const double dT60 = std::max(0.035, kDomeT60s[j] * wash
                                           * (1.10 - 0.62 * safeDamp) * (1.0 - 0.70 * safeRelDamp));
                const double rD = std::exp(-6.907755278982137 / (dT60 * sr));
                const double wD = kTwoPi * fD / sr;
                domeCRe[j] = rD * std::cos(wD);
                domeCIm[j] = rD * std::sin(wD);
                const double domeDrive = (j == 2 ? 0.048 : 0.021) * (1.0 - (j == 0 ? 0.54 : 0.45) * pad);
                domeGain[j] = (effHandpanW > 1.0e-4)
                    ? (effHandpanW * kDomeAmps[j] * activeToneField.domeCoupling * domeDrive * srNorm)
                    : 0.0;
            }
        }
        --coeffCountdown;

        // 1. Physical contact compliance filter (bare fingertip / soft suede mallet / bronze clapper)
        const double rawStrike = safeStrike * (0.82 + 0.45 * safeForce) + safeSymp * 0.05;
        malletLpState = flushDenormal(malletLpAlpha * malletLpState + (1.0 - malletLpAlpha) * rawStrike);
        slapLpState   = flushDenormal(slapLpAlpha * slapLpState + (1.0 - slapLpAlpha) * rawStrike);

        // Soft flesh contact for Bowl/Handpan, crisp clapper for Cathedral Bell.
        // When rubbing a bowl (rubActive), physical suede-mallet compliance stays 100% linear for small
        // signals (preserving exact small-impulse threshold physics) while softly compressing huge spikes!
        double shapedStrike = malletLpState * (bowlW + handpanW) + rawStrike * bellW;
        if (rubActive) {
            constexpr double kSuedeKnee = 0.065;
            const double absS = std::abs(shapedStrike);
            if (absS > kSuedeKnee) {
                const double excess = absS - kSuedeKnee;
                const double comp = kSuedeKnee + 0.045 * std::tanh(excess / 0.12);
                const double sgn = (shapedStrike >= 0.0) ? 1.0 : -1.0;
                const double kneeWeight = std::clamp(safeRub * 1500.0, 0.0, 1.0);
                shapedStrike = shapedStrike + (sgn * comp - shapedStrike) * kneeWeight;
            }
        }
        // Brief tactile skin-on-steel percussive slap transient for Handpan (high-passed difference)
        const double fingerSlap = effHandpanW * (slapLpState - malletLpState) * (0.75 + 0.65 * safeForce);

        // 2. Shared Single-Contact Rotating Rim-Rub Stribeck Friction Junction (Tibetan Singing Bowl!)
        double cosM[8]{};
        double sinM[8]{};
        double fRimShared = 0.0;
        double rimGrain = 0.0;
        const double srInv = 1.0 / sampleRate;
        if (rubActive) {
            const double baseRevPerSec = 0.32 + 0.36 * safeForce;
            double velMod = 1.0;
            double pressMod = 1.0;
            if (safeHum > 1.0e-6) {
                const double dSlow = rubVelSlow.next(rubRng.nextBipolar());
                const double dMed  = rubVelMed.next(rubRng.nextBipolar());
                const double dPrs  = rubPressDrift.next(rubRng.nextBipolar());
                // Subtle natural wrist-circle gravity/angle undulation + 2-timescale OU velocity wander
                const double wristCycle = 0.09 * std::sin(kTwoPi * rubPhase + 0.65);
                velMod = std::clamp(1.0 + safeHum * (0.24 * dSlow + 0.14 * dMed + wristCycle), 0.52, 1.58);
                pressMod = std::clamp(1.0 + safeHum * (0.11 * dPrs), 0.82, 1.18);
            }
            const double effRevPerSec = baseRevPerSec * velMod;
            const double normalForce = safeRub * safeForce * pressMod;
            bowlTelemetry.rubVelocityRevPerSec = effRevPerSec;
            bowlTelemetry.effectivePressure = normalForce;

            // Physical suede-on-bronze rim rotation phase (organically varying speed when humanize > 0!)
            rubPhase += effRevPerSec * srInv;
            if (rubPhase >= 1.0) rubPhase -= 1.0;
            const double theta = kTwoPi * rubPhase;
            const double c1 = std::cos(theta);
            const double s1 = std::sin(theta);
            cosM[1] = c1;
            sinM[1] = s1;
            for (int m = 2; m <= 7; ++m) {
                cosM[m] = cosM[m - 1] * c1 - sinM[m - 1] * s1;
                sinM[m] = sinM[m - 1] * c1 + cosM[m - 1] * s1;
            }

            // (B1) Summed local rim contact velocity across all contributing shell modes at contact azimuth theta
            //      with per-mode hammered-bronze principal-axis azimuthal offset phi_i!
            double vRimTotal = 0.0;
            for (int i = 0; i < kPairs; ++i) {
                const double phi = rubSelM[i] * rubAmpM[i];
                if (phi <= 1.0e-5) continue;
                const int m = kNodalOrder[i];
                const double cRot = cosM[m] * cosPhiM[i] - sinM[m] * sinPhiM[i];
                const double sRot = sinM[m] * cosPhiM[i] + cosM[m] * sinPhiM[i];
                vRimTotal += phi * (cRot * reA[i] + sRot * reB[i]);
            }

            // (A) Separated energy-injection gain `pump` vs saturation velocity `vScale`
            rubNoiseLpState = flushDenormal(rubNoiseLpAlpha * rubNoiseLpState + (1.0 - rubNoiseLpAlpha) * safePink);
            rimGrain = 0.085 * rubNoiseLpState * normalForce;
            const double excessPress = std::max(0.0, normalForce - 0.80) * 5.0; // 0..1 above 0.80 normalForce
            const double chatterMod = 1.0 + 0.22 * excessPress * rubNoiseLpState;
            const double vScale = (0.30 + 0.36 * safeForce) * std::clamp(chatterMod, 0.65, 1.35);

            const double pump = (146.0 * normalForce) * srInv;
            const double frictionLoss = (1.6 * contactPresence + 46.0 * normalForce) * srInv;
            const double fStickSlip = pump * vScale * std::tanh(vRimTotal / vScale) - frictionLoss * vRimTotal;

            // Warm low-passed suede friction grain (proportional to normalForce so zero rubEnv = zero noise)
            const double rubNoise = rubNoiseLpState * (0.048 + 0.052 * excessPress) * normalForce
                                  * std::sqrt(sampleRate / 48000.0) * (48000.0 * srInv);

            // Strictly bounded shared contact force for unconditional passivity & stability
            fRimShared = std::clamp(fStickSlip, -0.40 * vScale, 0.40 * vScale) + rubNoise;
        } else {
            bowlTelemetry.rubVelocityRevPerSec = 0.0;
            bowlTelemetry.effectivePressure = 0.0;
        }

        // 3. Update 7 rotational doublet pairs (14 modes) with projected shared rim friction force
        //    and EXACT ORTHOGONAL GIVENS-COUPLED Handpan ToneField bloom (strictly passive E[n] <= E[n-1]!)
        double sumL = 0.0, sumR = 0.0;
        double dimpleStoredE = 0.0;
        double bloomTransferE = 0.0;
        // Arm exact single pi/2 Givens bloom ONLY on a fresh rising strike onset edge
        // (never re-arming during the ~20ms exponential exciter tail, preventing over-rotation past pi/2!)
        const double absRawStrike = std::abs(safeStrike);
        const bool strikeOnsetEdge = (effHandpanW > 1.0e-4) && (absRawStrike > 1.0e-5)
                                  && ((strikeEdgeEnv < 1.0e-5) || (absRawStrike > strikeEdgeEnv * 2.5 + 0.02));
        // Compressive leading edge of finger contact. Integrate changes in
        // peak load, with rate compensation for the modal impulse gain.
        const double loadRise = std::max(0.0, absRawStrike - strikeEdgeEnv);
        const double compression = std::copysign(loadRise, safeStrike) * (0.001 * sampleRate);
        strikeEdgeEnv = std::max(absRawStrike, flushDenormal(strikeEdgeEnv * strikeEdgeDecay));
        const double hardness = std::min(1.0, strikeEdgeEnv * 0.40);

        for (int i = 0; i < kPairs; ++i) {
            const double g = gainM[i];
            const int bIdx = (i == 0) ? 0 : ((i == 2) ? 1 : ((i == 3) ? 2 : -1));
            const bool hasDimple = (bIdx >= 0) && (std::abs(dimpleARe[bIdx]) > 1.0e-12 || std::abs(dimpleAIm[bIdx]) > 1.0e-12
                                                || std::abs(dimpleBRe[bIdx]) > 1.0e-12 || std::abs(dimpleBIm[bIdx]) > 1.0e-12);
            if (g <= 1.0e-9 && rubSelM[i] <= 1.0e-6 && !hasDimple
                && std::abs(reA[i]) < 1.0e-9 && std::abs(reB[i]) < 1.0e-9) {
                continue;
            }

            double rubInA = 0.0;
            double rubInB = 0.0;
            if (rubActive && rubSelM[i] > 1.0e-5 && rubAmpM[i] > 1.0e-5) {
                const int m = kNodalOrder[i];
                const double phi = rubSelM[i] * rubAmpM[i];
                const double cRot = cosM[m] * cosPhiM[i] - sinM[m] * sinPhiM[i];
                const double sRot = sinM[m] * cosPhiM[i] + cosM[m] * sinPhiM[i];
                rubInA = fRimShared * phi * cRot;
                rubInB = fRimShared * phi * sRot;
            }

            const double modeRubAtten = rubActive
                ? (1.0 - ((i == 0) ? 0.84 : ((i == 2) ? 0.92 : 0.985)) * contactPresence)
                : 1.0;
            const double gEff = g * modeRubAtten;

            // Tactile Handpan fingertip slap emphasizes rapid upper steel dome knock (i >= 4)
            double modeStrike = shapedStrike + ((i >= 4) ? (fingerSlap * 2.8)
                                                   : ((i >= 2) ? (fingerSlap * 1.65) : (fingerSlap * 0.08)));

            if (i >= 2 && pad > 0.0) {
                const double edge = i == 2 ? 0.60 : (i == 3 ? 0.74 : 0.40);
                modeStrike += pad * edge * ((0.48 + 0.37 * hardness) * compression - modeStrike);
            }

            const double bReMix = ((effHandpanW > 0.1 && (i == 2 || i == 3)) ? 0.68 : 0.78)
                                - pad * (i == 0 ? 0.28 : 0.12);
            const double bImMix = (effHandpanW > 0.1 && (i == 2 || i == 3)) ? 0.36 : 0.24;

            double directEx = modeStrike * gEff;
            double dimpleEx = 0.0;
            double givensC = 1.0;
            double givensS = 0.0;
            const bool useBloom = (bIdx >= 0) && (bloomFracM[bIdx] > 1.0e-5 || hasDimple);
            if (useBloom) {
                if (strikeOnsetEdge && bloomFracM[bIdx] > 1.0e-5) {
                    // Fresh fingertip impact arms an exact single pi/2 orthogonal dimple->mode energy transfer!
                    bloomPhaseRem[bIdx] = kPi * 0.5;
                }
                const double stepTheta = bloomPhaseRem[bIdx] * bloomStepFrac[bIdx];
                bloomPhaseRem[bIdx] = flushDenormal(std::max(0.0, bloomPhaseRem[bIdx] - stepTheta));
                givensC = std::cos(stepTheta);
                givensS = std::sin(stepTheta);
                dimpleEx = directEx * bloomFracM[bIdx];
                directEx *= directFracM[bIdx];
            }

            // Exact orthogonal Givens coupling BEFORE dissipative pole rotation (cRe/cIm with |c| = r < 1):
            //   ||G(theta)||_2 == 1.0 identically -> E[n] = r^2 * E[n-1] < E[n-1] for ALL states!
            double preARe = reA[i];
            double preAIm = imA[i];
            double preBRe = reB[i];
            double preBIm = imB[i];
            if (useBloom) {
                const double dARe = dimpleARe[bIdx];
                const double dAIm = dimpleAIm[bIdx];
                const double dBRe = dimpleBRe[bIdx];
                const double dBIm = dimpleBIm[bIdx];
                const double mARe = preARe;
                const double mAIm = preAIm;
                const double mBRe = preBRe;
                const double mBIm = preBIm;

                const double rotDARe = givensC * dARe - givensS * mARe;
                const double rotDAIm = givensC * dAIm - givensS * mAIm;
                preARe               = givensS * dARe + givensC * mARe;
                preAIm               = givensS * dAIm + givensC * mAIm;

                const double rotDBRe = givensC * dBRe - givensS * mBRe;
                const double rotDBIm = givensC * dBIm - givensS * mBIm;
                preBRe               = givensS * dBRe + givensC * mBRe;
                preBIm               = givensS * dBIm + givensC * mBIm;

                // Rotate local dimple state with the exact same dissipative pole (cRe/cIm, r < 1)
                dimpleARe[bIdx] = flushDenormal(rotDARe * cReA[i] - rotDAIm * cImA[i] + dimpleEx);
                dimpleAIm[bIdx] = flushDenormal(rotDARe * cImA[i] + rotDAIm * cReA[i]);
                dimpleBRe[bIdx] = flushDenormal(rotDBRe * cReB[i] - rotDBIm * cImB[i] + dimpleEx * bReMix);
                dimpleBIm[bIdx] = flushDenormal(rotDBRe * cImB[i] + rotDBIm * cReB[i] + dimpleEx * bImMix);

                const double eDimAfter = dimpleARe[bIdx] * dimpleARe[bIdx] + dimpleAIm[bIdx] * dimpleAIm[bIdx]
                                       + dimpleBRe[bIdx] * dimpleBRe[bIdx] + dimpleBIm[bIdx] * dimpleBIm[bIdx];
                dimpleStoredE += eDimAfter;
                // Exact signed pre-damping Givens modal energy change: |M'|^2 - |M|^2 = s^2*(E_D - E_M) + 2*s*c*(D . M)
                const double eDBef = dARe * dARe + dAIm * dAIm + dBRe * dBRe + dBIm * dBIm;
                const double eMBef = mARe * mARe + mAIm * mAIm + mBRe * mBRe + mBIm * mBIm;
                const double dotDM = dARe * mARe + dAIm * mAIm + dBRe * mBRe + dBIm * mBIm;
                bloomTransferE += (givensS * givensS) * (eDBef - eMBef) + 2.0 * givensS * givensC * dotDM;
            }

            // Mode A: inject rubInA BEFORE modal rotation so det(A) = r^2 * (1 + k) is strictly SR-invariant
            const double drivenReA = preARe + rubInA;
            reA[i] = flushDenormal(drivenReA * cReA[i] - preAIm * cImA[i] + directEx);
            imA[i] = flushDenormal(drivenReA * cImA[i] + preAIm * cReA[i]);

            // Rotational doublet Mode B
            const double drivenReB = preBRe + rubInB;
            reB[i] = flushDenormal(drivenReB * cReB[i] - preBIm * cImB[i] + directEx * bReMix);
            imB[i] = flushDenormal(drivenReB * cImB[i] + preBIm * cReB[i] + directEx * bImMix);

            // Gentle modal amplitude governor when rubbing BEFORE stereo output projection (P1-3c!)
            if (rubActive) {
                const double e2A = reA[i] * reA[i] + imA[i] * imA[i];
                const double e2B = reB[i] * reB[i] + imB[i] * imB[i];
                const double maxR2 = 5.29; // |z| <= 2.3 (full-bodied singing sustain without square-wave clip!)
                if (e2A > maxR2) {
                    const double sc = std::sqrt(maxR2 / e2A);
                    reA[i] *= sc;
                    imA[i] *= sc;
                }
                if (e2B > maxR2) {
                    const double sc = std::sqrt(maxR2 / e2B);
                    reB[i] *= sc;
                    imB[i] *= sc;
                }
            }

            // Stereo spatial split using post-governor reA/reB creates authentic 3D rotating singing-bowl shimmer
            const double p = panM[i];
            sumL += reA[i] * (0.62 - 0.28 * p) + reB[i] * (0.38 + 0.28 * p);
            sumR += reA[i] * (0.38 + 0.28 * p) + reB[i] * (0.62 - 0.28 * p);
        }

        // 4. Decoupled Fixed-Frequency Handpan Helmholtz Gu Air Cavity + Shared Nitrided-Steel Dome Modes
        //    Each subsystem gated independently by its own residual energy (P1-3b!)
        double domeResidualE = 0.0;
        for (int j = 0; j < kDomeModes; ++j) {
            domeResidualE += domeRe[j] * domeRe[j] + domeIm[j] * domeIm[j];
        }
        const bool runGu   = (effHandpanW > 1.0e-4) || (guRe * guRe + guIm * guIm > 1.0e-18);
        const bool runDome = (effHandpanW > 1.0e-4) || (domeResidualE > 1.0e-18);

        if (runGu) {
            const double guExcite = malletLpState * 1.15 + fingerSlap * 0.25 + sharedGuFeed * 0.35;
            lastGuTap = (effHandpanW > 1.0e-4) ? guExcite : 0.0;
            const double gg = (effHandpanW > 1.0e-4) ? guGain : 0.0;
            const double nGuRe = flushDenormal(guRe * guCRe - guIm * guCIm + guExcite * gg);
            const double nGuIm = flushDenormal(guRe * guCIm + guIm * guCRe);
            guRe = nGuRe;
            guIm = nGuIm;

            // Subtle hollow air-port warmth (slight even-order cavity bloom on hard hits)
            const double guOut = nGuRe + 0.04 * (nGuRe * nGuRe) * safeForce;
            sumL += guOut * 0.96;
            sumR += guOut * 1.04;
        } else {
            guRe = guIm = 0.0;
            lastGuTap = 0.0;
        }

        if (runDome) {
            // Fixed-frequency nitrided-steel dome shell crosstalk modes (gate drive gain per sample!)
            const double domeExcite = malletLpState * 0.65 + fingerSlap * 1.15 + sharedDomeFeed * 0.30;
            lastDomeTap = (effHandpanW > 1.0e-4) ? domeExcite : 0.0;
            double domeL = 0.0, domeR = 0.0;
            for (int j = 0; j < kDomeModes; ++j) {
                const double dg = (effHandpanW > 1.0e-4) ? domeGain[j] : 0.0;
                if (dg <= 1.0e-9 && std::abs(domeRe[j]) < 1.0e-9 && std::abs(domeIm[j]) < 1.0e-9) continue;
                const double nDRe = flushDenormal(domeRe[j] * domeCRe[j] - domeIm[j] * domeCIm[j] + domeExcite * dg);
                const double nDIm = flushDenormal(domeRe[j] * domeCIm[j] + domeIm[j] * domeCRe[j]);
                domeRe[j] = nDRe;
                domeIm[j] = nDIm;
                const double pan = (j == 1) ? 0.22 : -0.18;
                domeL += nDRe * (1.0 - pan);
                domeR += nDRe * (1.0 + pan);
            }
            // Brief acoustic bare-fingertip-on-steel percussive body knock (0..10 ms tactile onset!)
            // Friction at the finger pad excites a short, broad shell response.
            // Only the external strike can load the pad, never a shared-body return.
            const double decay = skinDecay + pad * (padDecay - skinDecay);
            skinLoad = flushDenormal(decay * skinLoad + (1.0 - decay) * absRawStrike * effHandpanW);
            // Gentle touches slip less. Scale friction with rebound speed and
            // bound the load for hard accents.
            const double rebound = 0.18 + 0.82 * std::min(1.0, strikeEdgeEnv * 0.30);
            const double slip = skinLoad * skinLoad / (0.14 + skinLoad * skinLoad)
                              * (1.0 + pad * (rebound - 1.0));
            const double noiseGain = 1.0 + pad * (padNoiseGain - 1.0);
            const double skin = skinContact.processBandpass(slip * safePink * noiseGain);
            const double point = activeToneField.strikePosition;
            double tapHalo = (fingerSlap + 5.2 * skin) * (0.42 + 0.54 * point);
            if (padActive && pad > 0.0) {
                const double knock = padKnock.processBandpass(safeStrike);
                const double shellInput = 0.18 * compression * (0.35 + rebound) + 1.95 * skin;
                const double shell = 0.14 * shellTap[0].processBandpass(shellInput)
                                   + 0.14 * shellTap[1].processBandpass(shellInput)
                                   + 0.26 * shellTap[2].processBandpass(shellInput);
                tapHalo += pad * ((0.37 * knock + 3.05 * skin + shell) * (0.68 + 0.48 * point) - tapHalo);
            }
            sumL += domeL + tapHalo;
            sumR += domeR + tapHalo;
        } else {
            skinLoad = 0.0;
            skinContact.reset();
            for (int j = 0; j < kDomeModes; ++j) {
                domeRe[j] = domeIm[j] = 0.0;
            }
            lastDomeTap = 0.0;
        }
        sharedGuFeed = 0.0;
        sharedDomeFeed = 0.0;

        // Update read-only ToneFieldTelemetry (never affects audio path!)
        toneFieldTelemetry.strikePosition      = activeToneField.strikePosition;
        toneFieldTelemetry.fundamentalEnergy   = reA[0] * reA[0] + imA[0] * imA[0] + reB[0] * reB[0] + imB[0] * imB[0];
        toneFieldTelemetry.octaveEnergy        = reA[2] * reA[2] + imA[2] * imA[2] + reB[2] * reB[2] + imB[2] * imB[2];
        toneFieldTelemetry.twelfthEnergy       = reA[3] * reA[3] + imA[3] * imA[3] + reB[3] * reB[3] + imB[3] * imB[3];
        toneFieldTelemetry.guCavityEnergy      = guRe * guRe + guIm * guIm;
        double dShellE = 0.0;
        for (int j = 0; j < kDomeModes; ++j) dShellE += domeRe[j] * domeRe[j] + domeIm[j] * domeIm[j];
        toneFieldTelemetry.domeShellEnergy     = dShellE;
        toneFieldTelemetry.dimpleStoredEnergy  = dimpleStoredE;
        toneFieldTelemetry.bloomTransferEnergy = bloomTransferE;

        // 5. Warm interior air-body resonance lift for bowed/struck singing bowls
        const double bowlWarmAmt = std::max(bowlW, contactPresence * 0.65);
        if (bowlWarmAmt > 1.0e-4) {
            const double mono = 0.5 * (sumL + sumR);
            bowlBodyLpState = flushDenormal(bowlBodyLpAlpha * bowlBodyLpState + (1.0 - bowlBodyLpAlpha) * mono);
            // The interior couples most strongly to the low modes. Reduce the
            // direct rim contribution under the stick to avoid clipping the beats.
            const double rubLoad = bowlW * contactPresence;
            const double warmLift = bowlBodyLpState * (0.34 * bowlWarmAmt + 0.14 * rubLoad);
            sumL = sumL * (1.0 - 0.46 * rubLoad) + warmLift + rubLoad * rimGrain;
            sumR = sumR * (1.0 - 0.46 * rubLoad) + warmLift + rubLoad * rimGrain;
        } else if (std::abs(bowlBodyLpState) > 1.0e-12) {
            bowlBodyLpState = flushDenormal(bowlBodyLpState * bowlBodyLpAlpha);
        } else {
            bowlBodyLpState = 0.0;
        }

        // Calibrate the radiated level separately from the passive field states.
        // Give coincident harmonics headroom in the waveshaper, then restore
        // small-signal gain so that the overtone balance survives loud strikes.
        const double drive = 1.0 - 0.45 * pad;
        const double radiation = (0.70 + 0.26 * effHandpanW) * (1.0 - 0.05 * pad) / drive;
        sumL *= (1.0 + 0.40 * effHandpanW) * drive;
        sumR *= (1.0 + 0.40 * effHandpanW) * drive;
        // Anti-aliased soft saturation (ADAA1 + 2x midpoint at low rates).
        if (sampleRate < 88200.0) {
            const double midL = 0.5 * (prevSumL + sumL);
            const double midR = 0.5 * (prevSumR + sumR);
            outL = 0.5 * (outSatL.process(midL * 0.56) + outSatL.process(sumL * 0.56)) * radiation;
            outR = 0.5 * (outSatR.process(midR * 0.56) + outSatR.process(sumR * 0.56)) * radiation;
        } else {
            outL = outSatL.process(sumL * 0.56) * radiation;
            outR = outSatR.process(sumR * 0.56) * radiation;
        }
        if (!std::isfinite(outL) || !std::isfinite(outR)) {
            reset();
            outL = 0.0;
            outR = 0.0;
            return;
        }
        prevSumL = sumL;
        prevSumR = sumR;
        lastOut = 0.5 * (outL + outR);
    }
};

} // namespace chimerax::dsp
