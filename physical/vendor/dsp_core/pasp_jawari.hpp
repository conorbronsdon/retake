#pragma once

#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "pasp_junctions.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace chimerax::dsp {

// ============================================================================
// 8. PASP DISPERSIVE HELICAL SPRING & SITAR JAWARI BRIDGE (Spring / Waterphone / Sitar)
//    - 8-stage cascaded STRETCHED allpass dispersion chain H_M(z) = (a + z^-M)/(1 + a*z^-M)
//      with M = round(sr / (2 * fc)) (SR-invariant 10-30 ms helical spring chirp!)
//      and exact unwrapped phase-delay compensation + dual-bank C1 smoothstep crossfade!
//    - Physical DISTRIBUTED UNILATERAL CURVED-BRIDGE JAWARI CONTACT (12 contact points
//      along parabolic bone bridge b(u_i) = -(b_0 + a*u_i^2)):
//        standing displacement y(x_i, t) = w_+(t - tau_i) + w_-(t - (T - tau_i)),
//        penetration delta_i = max(0, b(u_i) - y(x_i, t)),
//        strictly repulsive Hunt-Crossley force F_i = max(0, K*delta_i^1.5*(1 + alpha*delta_i_dot))
//      with strictly passive unilateral barrier scattering (|refl_after| <= |refl_before| guaranteed!)
//      + energy-preserving variable allpass for the moving reflection point
//      + amplitude-dependent detachment (high duty-cycle bloom -> mid vocal shimmer -> clean pure tail!)
//      + JawariTelemetry read-only physics telemetry.
//    - Lightweight 8-resonator sympathetic Taraf string bank (+ optional Phase 2 hooks
//      getBridgeForceTap, setTarafScaleHz, injectTarafSymp for engine-level 11-13 taraf strings).
// ============================================================================
struct JawariTelemetry {
    int activeContactPoints = 0;        // Active bridge points (0..12) with delta_i > 0
    double meanContactPosition = 0.0;   // Mean normalized bridge coordinate u in [0, 1] (0 when detached)
    double maximumContactForce = 0.0;   // Peak instantaneous single-point force max_i(F_i) (>= 0)
    double contactDutyCycle = 0.0;      // SR-invariant EMA fraction of time in contact [0, 1]
    double contactEnergyLoss = 0.0;     // Instantaneous passive wave energy lost at bridge (>= 0)
    double effectiveStringLength = 1.0; // Instantaneous effective vibrating length L_eff / L in (0, 1]
};

struct PaspDispersiveSpring {
    static constexpr int kApStages = 8;
    static constexpr int kJawariPoints = 12;   // Distributed unilateral curved-bridge contact points
    static constexpr int kTarafStrings = 8;    // Lightweight sympathetic taraf resonator bank
    static constexpr double kStretchFcHz = 48000.0 / 14.0; // ~3428.57 Hz (exact M=7/14/28 @ 48/96/192k; 1/8-stage fractional @ 44.1/88.2/176.4k)
    static constexpr double kBridgeLengthFrac = 0.064;     // Curved bone Jawari bridge span L_b / L (~5.5 cm / 86 cm)

    [[nodiscard]] static inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    struct ApBank {
        std::array<std::vector<double>, kApStages> ring{};
        uint32_t writeIdx = 0;
        uint32_t effM = 7;
        int extraStages = 0;
        int activeStages = kApStages;
        double phaseComp = 0.0; // totalApDelay + lpDelay - dcPhaseLead
        double loopD = 100.0;

        void allocate(uint32_t ringSize) {
            for (int i = 0; i < kApStages; ++i) {
                ring[static_cast<size_t>(i)].assign(ringSize, 0.0);
            }
            writeIdx = 0;
        }

        void clearRings() noexcept {
            for (int i = 0; i < kApStages; ++i) {
                std::fill(ring[static_cast<size_t>(i)].begin(), ring[static_cast<size_t>(i)].end(), 0.0);
            }
            writeIdx = 0;
        }

        void copyRingsFrom(const ApBank& src) noexcept {
            for (int i = 0; i < kApStages; ++i) {
                std::copy(src.ring[static_cast<size_t>(i)].begin(),
                          src.ring[static_cast<size_t>(i)].end(),
                          ring[static_cast<size_t>(i)].begin());
            }
            writeIdx = src.writeIdx;
        }

        // Power-normalized orthogonal rotation lattice for H_M(z) = (a + z^-M) / (1 + a z^-M):
        //   y^2 + w^2 == x^2 + delayed^2 identically -> 100% lossless even under live audio-rate modulation of `a`!
        [[nodiscard]] inline double process(double x, double a, double orthB, uint32_t mask) noexcept {
            const uint32_t readIdxBase = (writeIdx - effM) & mask;
            const uint32_t readIdxPlus = (writeIdx - (effM + 1u)) & mask;
            for (int i = 0; i < kApStages; ++i) {
                auto& r = ring[static_cast<size_t>(i)];
                if (i < activeStages) {
                    const uint32_t rIdx = (i < extraStages) ? readIdxPlus : readIdxBase;
                    const double delayed = r[rIdx];
                    const double y = flushDenormal(a * x + orthB * delayed);
                    r[writeIdx] = flushDenormal(orthB * x - a * delayed);
                    x = y;
                } else {
                    r[writeIdx] = 0.0;
                }
            }
            writeIdx = (writeIdx + 1u) & mask;
            return x;
        }
    };

    double sampleRate = 48000.0;
    CubicDelayLine loopDelay;
    std::array<ApBank, 2> apBanks{};
    int activeBank = 0;
    bool xfadeActive = false;
    bool configInitialized = false;
    double xfadePos = 0.0;
    double xfadeInc = 1.0 / 336.0; // ~7 ms C1 smoothstep crossfade (SR-invariant)
    uint32_t apMask = 0;
    uint32_t apStretchM = 7;
    int apStretchExtra = 0;
    uint32_t effStretchM = 7;
    int extraStretchStages = 0;
    int activeApStages = kApStages;

    // Full-period traveling-wave ring for physical 12-point standing displacement
    //   y(x_i, t) = w_+(t - tau_i) + w_-(t - (T - tau_i))
    std::vector<double> bridgeRing{};
    CubicDelayLine pluckDelay;
    uint32_t bridgeMask = 0;
    uint32_t bridgeWriteIdx = 0;
    std::array<double, kJawariPoints> prevDelta{};
    // Free (detached) bridge delay in samples and the normalized lattice memory.
    double stringMix = 0.0;
    double freeDelay = 0.0;
    double contactRate = 0.0;
    double contactMemory = 0.0, contactState = 0.0;
    double prevMixed = 0.0;
    double lastBridgeForce = 0.0;
    double dutyCycleAlpha = 0.999;
    JawariTelemetry jawariTelemetry{};
    double extTarafFeed = 0.0;
    bool isIdle = true;

    // Anti-aliased saturators for Jawari contact force and output stage
    AdaaTanh bridgeSat;
    AdaaTanh outSat;

    // Jawari bone-bridge acoustic brilliance filter (SR-invariant ZdfSvf)
    ZdfSvf jawariHp;
    ZdfSvf jawariFormant;
    ZdfSvf jawariAir;
    ZdfSvf mizrab, toomba, tabli;
    XorShift64 wireNoise;
    double slipEnv = 0.0, slipDecay = 0.0, slipGain = 0.0;

    // Exact unwrapped phase delay (in samples) of stretched allpass H_M(z) = (a + z^-M) / (1 + a z^-M) at w0:
    //   Phi(w0) = -M*w0 + 2 * atan2(a * sin(M*w0), 1 + a * cos(M*w0))
    //   tau_p(w0) = -Phi(w0) / w0 = M - (2 / w0) * atan2(a * sin(M*w0), 1 + a * cos(M*w0))
    // Strictly monotonically increasing in M for all M >= 1 and |a| < 1.
    [[nodiscard]] static inline double stretchedApPhaseDelay(uint32_t m, double a, double w0) noexcept {
        const double mD = static_cast<double>(m);
        if (w0 <= 1.0e-6) {
            return mD * (1.0 - a) / (1.0 + a);
        }
        const double theta = mD * w0;
        const double psi = std::atan2(a * std::sin(theta), 1.0 + a * std::cos(theta));
        return std::max(0.0, mD - (2.0 * psi) / w0);
    }

    // Exact group delay (in samples) of stretched allpass H_M(z) = (a + z^-M) / (1 + a z^-M) at w0
    [[nodiscard]] static inline double stretchedApGroupDelay(uint32_t m, double a, double w0) noexcept {
        const double mD = static_cast<double>(m);
        const double denom = std::max(1.0e-9, 1.0 + 2.0 * a * std::cos(mD * w0) + a * a);
        return mD * (1.0 - a * a) / denom;
    }

    [[nodiscard]] static inline double bankTotalApDelay(uint32_t effM, int extraStages, int activeStages,
                                                        double a, double w0) noexcept {
        if (activeStages <= 0) return 0.0;
        const double loDelay = stretchedApPhaseDelay(effM, a, w0);
        if (extraStages <= 0) {
            return static_cast<double>(activeStages) * loDelay;
        }
        const double hiDelay = stretchedApPhaseDelay(effM + 1u, a, w0);
        return static_cast<double>(extraStages) * hiDelay
             + static_cast<double>(activeStages - extraStages) * loDelay;
    }

    [[nodiscard]] static inline double bankTotalApGroupDelay(uint32_t effM, int extraStages, int activeStages,
                                                             double a, double w0) noexcept {
        if (activeStages <= 0) return 0.0;
        const double loG = stretchedApGroupDelay(effM, a, w0);
        if (extraStages <= 0) {
            return static_cast<double>(activeStages) * loG;
        }
        const double hiG = stretchedApGroupDelay(effM + 1u, a, w0);
        return static_cast<double>(extraStages) * hiG
             + static_cast<double>(activeStages - extraStages) * loG;
    }

    double apCoeff = 0.0;
    double apOrthB = 1.0;
    double lpState = 0.0;
    double cLpAlpha = 0.35;
    double cLoopD = 100.0;
    double cLoss = 0.985;

    // Strictly passive in-loop DC blocker H(z) = 0.5*(1+R) * (1 - z^-1)/(1 - R*z^-1)
    double loopDcR = 0.9995;
    double loopDcGain = 0.99975;
    double loopDcX = 0.0;
    double loopDcY = 0.0;

    // Lightweight 8-string sympathetic Taraf resonator bank (complex phasors, 4 muls/string!)
    // Retain the spring tuning for the stretched lattice. The steel string's
    // slightly sharp upper modes beat against the circulating harmonics.
    static constexpr double kStringRatios[kTarafStrings] = {
        1.000, 1.4983, 2.009, 3.016, 4.024, 5.034, 7.053, 9.076
    };
    static constexpr double kStringAmps[kTarafStrings] = {
        0.16, 0.20, 0.15, 0.18, 0.26, 0.34, 0.40, 0.38
    };
    static constexpr double kDefaultTarafRatios[kTarafStrings] = {
        1.0000, 1.4983, 2.0000, 2.0036, 2.9966, 3.9980, 4.9960, 6.0000
    };
    static constexpr double kDefaultTarafAmps[kTarafStrings] = {
        0.16, 0.24, 0.30, 0.22, 0.26, 0.22, 0.16, 0.12
    };
    double tarafRe[kTarafStrings]{}, tarafIm[kTarafStrings]{};
    double tarafCRe[kTarafStrings]{}, tarafCIm[kTarafStrings]{};
    double tarafGain[kTarafStrings]{};
    double customTarafHz[kTarafStrings]{};
    int customTarafCount = 0;

    ZdfSvf outHp;
    DcBlocker dcOut;

    double activityEnv = 0.0;
    double activityDecay = 0.999;
    double lastOut = 0.0;
    int coeffCountdown = 0;

    // Optional Phase 2 hooks for engine-level persistent 11-13 sympathetic Taraf strings
    [[nodiscard]] double getBridgeForceTap() const noexcept { return lastBridgeForce; }
    [[nodiscard]] JawariTelemetry getJawariTelemetry() const noexcept { return jawariTelemetry; }

    void injectTarafSymp(double extSymp) noexcept {
        extTarafFeed = finiteClamp(extSymp, -2.0, 2.0, 0.0);
    }

    void setTarafScaleHz(const double* freqs, int count) noexcept {
        if (!freqs || count <= 0) {
            customTarafCount = 0;
        } else {
            customTarafCount = std::min(count, kTarafStrings);
            for (int i = 0; i < customTarafCount; ++i) {
                customTarafHz[i] = finiteClamp(freqs[i], 55.0, 8000.0, 220.0);
            }
        }
        coeffCountdown = 0;
    }

    void prepare(double maxSr) {
        sampleRate = finiteClamp(maxSr, 8000.0, 384000.0, 48000.0);
        const uint32_t maxLen = static_cast<uint32_t>(std::ceil(sampleRate / 22.0)) + 48u;
        loopDelay.prepare(maxLen);

        // Pre-allocate small fixed power-of-two rings for both stretched allpass banks (zero audio-thread allocs!)
        const uint32_t maxM = static_cast<uint32_t>(std::ceil(sampleRate / (2.0 * 2400.0))) + 8u;
        uint32_t ringSize = 16u;
        while (ringSize < maxM) ringSize <<= 1;
        apBanks[0].allocate(ringSize);
        apBanks[1].allocate(ringSize);
        apMask = ringSize - 1u;
        activeBank = 0;
        xfadeActive = false;
        configInitialized = false;
        xfadePos = 0.0;

        // Pre-allocate full-period wave history ring for physical standing-wave bridge evaluation
        //   y(x_i, t) = w_+(t - tau_i) + w_-(t - (T - tau_i)) down to 35 Hz (zero audio-thread allocs!)
        const uint32_t maxBridgeTap = static_cast<uint32_t>(std::ceil(sampleRate / 35.0)) + 24u;
        uint32_t bSize = 64u;
        while (bSize < maxBridgeTap) bSize <<= 1;
        pluckDelay.prepare(maxBridgeTap / 2u);
        bridgeRing.assign(bSize, 0.0);
        bridgeMask = bSize - 1u;
        bridgeWriteIdx = 0;

        setOperatingRate(sampleRate);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = finiteClamp(sr, 8000.0, 384000.0, 48000.0);
        slipDecay = std::exp(-1.0 / (0.005 * sampleRate));
        slipGain = 0.105 * std::sqrt(sampleRate / 48000.0);
        contactRate = 1.0 - std::exp(-10800.0 / sampleRate);
        dcOut.prepare(sampleRate, 18.0);
        toomba.setParams(218.0, 5.2, sampleRate);
        tabli.setParams(378.0, 4.4, sampleRate);
        outHp.setParams(55.0, 0.707, sampleRate);
        jawariHp.setParams(980.0, 0.72, sampleRate);
        jawariFormant.setParams(2350.0, 1.45, sampleRate);
        jawariAir.setParams(4100.0, 1.25, sampleRate);
        loopDcR = std::exp(-kTwoPi * 3.5 / sampleRate);
        loopDcGain = 0.5 * (1.0 + loopDcR);
        activityDecay = std::exp(-1.0 / (0.080 * sampleRate));
        dutyCycleAlpha = std::exp(-1.0 / (0.045 * sampleRate));
        xfadeInc = 1.0 / std::max(16.0, std::round(0.007 * sampleRate));

        // Distribute total stretch across all 8 stages for 1/8-sample resolution across 44.1/48/88.2/96/176.4/192 kHz!
        const uint32_t maxBaseM = (apMask > 1u) ? (apMask - 1u) : 1u;
        const long totalStretchUnits = std::max(static_cast<long>(kApStages),
                                                std::lround((sampleRate / (2.0 * kStretchFcHz)) * static_cast<double>(kApStages)));
        const uint32_t rawM = static_cast<uint32_t>(totalStretchUnits / kApStages);
        const uint32_t clampedM = std::clamp(rawM, 1u, maxBaseM);
        const int clampedExtra = (rawM <= maxBaseM) ? static_cast<int>(totalStretchUnits % kApStages) : 0;
        if (clampedM != apStretchM || clampedExtra != apStretchExtra) {
            apStretchM = clampedM;
            apStretchExtra = clampedExtra;
            apBanks[0].clearRings();
            apBanks[1].clearRings();
            activeBank = 0;
            xfadeActive = false;
            configInitialized = false;
            xfadePos = 0.0;
        }
        for (auto& b : apBanks) {
            b.effM = apStretchM;
            b.extraStages = apStretchExtra;
            b.activeStages = kApStages;
        }
        effStretchM = apStretchM;
        extraStretchStages = apStretchExtra;
        activeApStages = kApStages;
        prevDelta.fill(0.0);
        coeffCountdown = 0;
    }

    void clearDynamicState() noexcept {
        loopDelay.reset();
        apBanks[0].clearRings();
        apBanks[1].clearRings();
        pluckDelay.reset();
        std::fill(bridgeRing.begin(), bridgeRing.end(), 0.0);
        bridgeWriteIdx = 0;
        prevDelta.fill(0.0);
        prevMixed = 0.0;
        contactMemory = contactState = 0.0;
        stringMix = freeDelay = 0.0;
        coeffCountdown = 0;
        lastBridgeForce = 0.0;
        jawariTelemetry = JawariTelemetry{};
        lpState = 0.0;
        loopDcX = 0.0;
        loopDcY = 0.0;
        for (int i = 0; i < kTarafStrings; ++i) {
            tarafRe[i] = tarafIm[i] = 0.0;
        }
        bridgeSat.reset();
        outSat.reset();
        jawariHp.reset();
        jawariFormant.reset();
        jawariAir.reset();
        slipEnv = 0.0;
        wireNoise = {};
        mizrab.reset();
        toomba.reset();
        tabli.reset();
        outHp.reset();
        dcOut.reset();
        activityEnv = 0.0;
        lastOut = 0.0;
    }

    void reset() noexcept {
        clearDynamicState();
        for (auto& b : apBanks) {
            b.effM = apStretchM;
            b.extraStages = apStretchExtra;
            b.activeStages = kApStages;
            b.phaseComp = 0.0;
            b.loopD = 100.0;
        }
        activeBank = 0;
        xfadeActive = false;
        configInitialized = false;
        xfadePos = 0.0;
        effStretchM = apStretchM;
        extraStretchStages = apStretchExtra;
        activeApStages = kApStages;
        extTarafFeed = 0.0;
        isIdle = true;
        for (int i = 0; i < kTarafStrings; ++i) {
            tarafCRe[i] = 1.0; tarafCIm[i] = 0.0;
            tarafGain[i] = 0.0;
        }
        coeffCountdown = 0;
    }

    [[nodiscard]] double process(double activeHz, double strikeExcite, double bowDrive,
                                 double force, double tone, double damping, double releaseDamp,
                                 double sympSignal, const ExpertParams& ex) noexcept {
        // Strict finite input sanitization (prevents NaN-to-uint32 UB & recursive NaN/Inf state poisoning!)
        const double extTarafIn = finiteClamp(extTarafFeed, -2.0, 2.0, 0.0);
        extTarafFeed = 0.0;
        const double safeStrike = finiteClamp(strikeExcite, -16.0, 16.0, 0.0);
        const double safeBow    = finiteClamp(bowDrive, -8.0, 8.0, 0.0);
        const double safeSymp   = finiteClamp(sympSignal, -4.0, 4.0, 0.0);
        const double safeForce  = finiteClamp(force, 0.0, 1.0, 0.5);
        const double safeTone   = finiteClamp(tone, 0.0, 1.0, 0.5);
        const double safeDamp   = finiteClamp(damping, 0.0, 1.0, 0.2);
        const double safeRelDamp = finiteClamp(releaseDamp, 0.0, 1.0, 0.0);
        const double safeRelScale = finiteClamp(ex.releaseScale, 0.25, 2.5, 1.0);
        const double disp = finiteClamp(ex.springDisp, 0.0, 1.0, 0.45);
        const double hz = finiteClamp(activeHz, 35.0, 0.30 * sampleRate, 220.0);

        const double inEnergy = std::abs(safeStrike) + std::abs(safeBow)
                              + std::abs(safeSymp) + std::abs(extTarafIn);
        if (inEnergy < 1.0e-5 && activityEnv < 1.0e-6) {
            if (!isIdle) {
                clearDynamicState();
                isIdle = true;
            }
            lastOut = 0.0;
            lastBridgeForce = 0.0;
            return 0.0;
        }
        isIdle = false;

        if (coeffCountdown <= 0) {
            coeffCountdown = 8;
            const double sr = sampleRate;
            const double w0 = kTwoPi * hz / sr;
            const double nyqLim = 0.43 * sr;

            // Fade to the compact spring as the available delay shrinks or
            // dispersion increases. Keep more high partials in the steel loop.
            const double stringWeight = std::clamp((850.0 - hz) / 300.0, 0.0, 1.0)
                                      * std::clamp((0.72 - disp) / 0.34, 0.0, 1.0);
            stringMix = stringWeight * stringWeight * (3.0 - 2.0 * stringWeight);

            // Loop lowpass damping with exact magnitude-matched 1-pole coefficient at w0:
            //   |H_disc(w0)|^2 == 1 / (1 + (hz / lpFc)^2) identically across 44.1/48/96/192 kHz
            //   -> eliminates discrete Nyquist warping & 2 kHz RT60 sample-rate drift!
            const double lpCeiling = std::min(18500.0, nyqLim);
            const double bandwidth = 10.0 + 34.0 * safeTone + stringMix * (12.0 + 41.0 * safeTone);
            const double lpFc = std::clamp(hz * bandwidth * (1.18 - 0.45 * safeDamp), 2200.0, lpCeiling);
            const double sinHalfW0 = std::sin(0.5 * w0);
            const double ratioFc = hz / lpFc;
            const double rho = (ratioFc * ratioFc) / std::max(1.0e-12, 4.0 * sinHalfW0 * sinHalfW0);
            cLpAlpha = std::clamp((2.0 * rho + 1.0 - std::sqrt(4.0 * rho + 1.0)) / std::max(1.0e-12, 2.0 * rho),
                                  0.0, 0.9995);
            const double lpDelay = onePolePhaseDelaySamples(cLpAlpha, w0);

            // Exact phase-lead compensation for the passive in-loop DC blocker (zero bass pitch pull!)
            const double dcPhase = 0.5 * (kPi - w0) - std::atan2(loopDcR * std::sin(w0), 1.0 - loopDcR * std::cos(w0));
            const double dcPhaseLead = (w0 > 1.0e-6) ? std::max(0.0, dcPhase / w0) : 0.0;

            constexpr double kLoopDelayFloor = 2.0;
            // Limit the moving reflection to 1.7% of a cycle on short
            // strings. Compensate its detached phase in BOTH delay banks.
            freeDelay = sr * std::min(0.000084, 0.017 / hz) * stringMix;
            const double pole = (1.0 - freeDelay) / (1.0 + freeDelay);
            const double filterDelay = lpDelay - dcPhaseLead + stretchedApPhaseDelay(1, pole, w0);
            const double rawLoopAvail = (sr / hz) - 1.0 - filterDelay;
            const double dispBudget = std::max(0.0, rawLoopAvail - kLoopDelayFloor);

            // A steel string needs only weak bending dispersion. The stretched
            // spring lattice otherwise sweeps a resonance through the jawari band.
            // Blend back to the compact spring delay as the full lattice starts
            // consuming the period, or when the player opens the spring control.
            const double stretch = static_cast<double>(kApStages * apStretchM + apStretchExtra);
            const double compact = std::clamp(stretch * hz / sr - 0.55, 0.0, 1.0);
            const double spring = std::clamp((disp - 0.38) / 0.42, 0.0, 1.0);
            const double blend = std::max(compact, spring);
            const double longString = std::clamp((330.0 - hz) / 170.0, 0.0, 1.0);
            const double stringPole = -std::lerp(0.032, 0.006 + 0.046 * longString, stringMix) * disp;
            apCoeff = stringPole + (0.22 + 0.66 * disp - stringPole) * blend * blend * (3.0 - 2.0 * blend);
            const double a = apCoeff;
            apOrthB = std::sqrt(std::max(1.0e-12, 1.0 - a * a));

            // Budget total dispersion phase delay strictly BEFORE kLoopDelayFloor so cLoopD never pins at the floor.
            uint32_t targetM = apStretchM;
            int targetExtra = apStretchExtra;
            int targetActive = kApStages;
            double totalApDelay = bankTotalApDelay(targetM, targetExtra, kApStages, a, w0);
            if (totalApDelay > dispBudget) {
                const double unitStageDelay = stretchedApPhaseDelay(1u, a, w0);
                if (static_cast<double>(kApStages) * unitStageDelay > dispBudget) {
                    targetM = 1u;
                    targetExtra = 0;
                    targetActive = (unitStageDelay > 1.0e-9)
                        ? std::clamp(static_cast<int>(std::floor(dispBudget / unitStageDelay)), 0, kApStages)
                        : kApStages;
                    totalApDelay = static_cast<double>(targetActive) * unitStageDelay;
                } else {
                    uint32_t lo = 1u;
                    uint32_t hi = apStretchM + ((apStretchExtra > 0) ? 1u : 0u);
                    while (lo + 1u < hi) {
                        const uint32_t mid = lo + ((hi - lo) >> 1u);
                        if (static_cast<double>(kApStages) * stretchedApPhaseDelay(mid, a, w0) <= dispBudget) {
                            lo = mid;
                        } else {
                            hi = mid;
                        }
                    }
                    targetM = lo;
                    targetActive = kApStages;
                    const double loDelay = stretchedApPhaseDelay(lo, a, w0);
                    const double hiDelay = stretchedApPhaseDelay(lo + 1u, a, w0);
                    const double stepDelay = hiDelay - loDelay;
                    const int maxExtra = (lo == apStretchM) ? apStretchExtra : (kApStages - 1);
                    targetExtra = (stepDelay > 1.0e-9)
                        ? std::clamp(static_cast<int>(std::floor((dispBudget - static_cast<double>(kApStages) * loDelay) / stepDelay)),
                                     0, maxExtra)
                        : 0;
                    totalApDelay = static_cast<double>(targetExtra) * hiDelay
                                 + static_cast<double>(kApStages - targetExtra) * loDelay;
                }
            }

            const double targetPhaseComp = totalApDelay + filterDelay;
            auto& cur = apBanks[static_cast<size_t>(activeBank)];
            const bool cfgChanged = (targetM != cur.effM)
                                 || (targetExtra != cur.extraStages)
                                 || (targetActive != cur.activeStages);

            if (!configInitialized || activityEnv < 1.0e-6) {
                cur.effM = targetM;
                cur.extraStages = targetExtra;
                cur.activeStages = targetActive;
                cur.phaseComp = targetPhaseComp;
                effStretchM = targetM;
                extraStretchStages = targetExtra;
                activeApStages = targetActive;
                xfadeActive = false;
                xfadePos = 0.0;
                configInitialized = true;
            } else if (!xfadeActive) {
                if (cfgChanged) {
                    auto& inc = apBanks[static_cast<size_t>(1 - activeBank)];
                    inc.copyRingsFrom(cur);
                    inc.effM = targetM;
                    inc.extraStages = targetExtra;
                    inc.activeStages = targetActive;
                    inc.phaseComp = targetPhaseComp;
                    cur.phaseComp = bankTotalApDelay(cur.effM, cur.extraStages, cur.activeStages, a, w0)
                                  + filterDelay;
                    xfadeActive = true;
                    xfadePos = 0.0;
                } else {
                    cur.phaseComp = targetPhaseComp;
                }
            } else {
                auto& inc = apBanks[static_cast<size_t>(1 - activeBank)];
                cur.phaseComp = bankTotalApDelay(cur.effM, cur.extraStages, cur.activeStages, a, w0)
                              + filterDelay;
                inc.phaseComp = bankTotalApDelay(inc.effM, inc.extraStages, inc.activeStages, a, w0)
                              + filterDelay;
            }

            // Exact RT60 per-trip loop loss using actual loop group delay & fundamental filter magnitude |H_LP * H_DC|
            // (strictly passive: cLoss <= 0.9995 and total loop gain < 1.0 at all frequencies & SRs!)
            const double t60 = std::clamp((4.4 - 3.6 * safeDamp) * safeRelScale,
                                          0.14, 8.8) * (1.0 - 0.84 * safeRelDamp);
            const double cosW0 = std::cos(w0);
            const double lpDen = std::max(1.0e-12, 1.0 - 2.0 * cLpAlpha * cosW0 + cLpAlpha * cLpAlpha);
            const double lpMag = (1.0 - cLpAlpha) / std::sqrt(lpDen);
            const double lpGroupDelay = cLpAlpha * (cosW0 - cLpAlpha) / lpDen;
            const double dcDen = std::max(1.0e-12, 1.0 - 2.0 * loopDcR * cosW0 + loopDcR * loopDcR);
            const double dcMag = loopDcGain * std::sqrt(std::max(0.0, 2.0 - 2.0 * cosW0) / dcDen);
            const double filtMag = std::clamp(lpMag * dcMag, 0.25, 1.0);
            const double apGroupDelay = bankTotalApGroupDelay(cur.effM, cur.extraStages, cur.activeStages, a, w0);
            const double effLoopD = std::clamp((sr / hz) - 1.0 - cur.phaseComp, kLoopDelayFloor,
                                               static_cast<double>(loopDelay.mask - 8u));
            const double tauGLoop = std::max(2.0, (effLoopD + 1.0) + apGroupDelay + lpGroupDelay
                                                  + stretchedApGroupDelay(1, pole, w0));
            const double gTarget = std::clamp(std::exp(-6.907755278982137 * tauGLoop / std::max(1.0, t60 * sr)),
                                              0.50, 0.9995);
            cLoss = std::clamp(gTarget / filtMag, 0.50, 0.9995);

            // Bone Jawari bridge acoustic radiation shaping (warm sitar tabli/gourd vocal formants)
            jawariHp.setParams(std::lerp(1000.0 + 540.0 * safeTone, 710.0 + 350.0 * safeTone, stringMix), 0.72, sr);
            jawariFormant.setParams(1580.0 + 820.0 * safeTone, 1.75, sr);
            jawariAir.setParams(3100.0 + 1350.0 * safeTone, 1.5, sr);
            mizrab.setParams(2200.0 + 2600.0 * safeTone, 1.2, sr);
            outHp.setParams(std::clamp(hz * 0.62, 42.0, 220.0), 0.707, sr);

            // Sympathetic Taraf resonator bank (either custom raga scale or harmonic shimmer intervals)
            const double tarafBaseT60 = std::clamp((2.8 - 1.9 * safeDamp) * std::clamp(safeRelScale, 0.3, 2.2),
                                                   0.20, 4.5) * (1.0 - 0.82 * safeRelDamp);
            const int nTaraf = (customTarafCount > 0) ? customTarafCount : kTarafStrings;
            for (int i = 0; i < kTarafStrings; ++i) {
                if (i >= nTaraf) {
                    tarafRe[i] = tarafIm[i] = 0.0;
                    tarafCRe[i] = tarafCIm[i] = 0.0;
                    tarafGain[i] = 0.0;
                    continue;
                }
                const double ratio = std::lerp(kDefaultTarafRatios[i], kStringRatios[i], stringMix);
                const double fT = (customTarafCount > 0) ? customTarafHz[i] : hz * ratio;
                if (fT > nyqLim || fT < 50.0) {
                    tarafRe[i] = tarafIm[i] = 0.0;
                    tarafCRe[i] = tarafCIm[i] = 0.0;
                    tarafGain[i] = 0.0;
                    continue;
                }
                const double modeT60 = std::max(0.08, tarafBaseT60 / std::pow(std::max(1.0, fT / std::max(80.0, hz)), 0.32));
                const double rT = std::exp(-6.907755278982137 / (modeT60 * sr));
                const double wT = kTwoPi * fT / sr;
                tarafCRe[i] = rT * std::cos(wT);
                tarafCIm[i] = rT * std::sin(wT);
                const double ampT = (customTarafCount > 0) ? 0.22 : std::lerp(kDefaultTarafAmps[i], kStringAmps[i], stringMix);
                // Normalize resonant gain by the pole bandwidth so a longer
                // release cannot make the sympathetic strings swamp the melody.
                tarafGain[i] = ampT * (3.0 + 6.0 * std::min(1.0, fT / (3.0 * hz))) * (1.0 - rT);
            }
        }
        --coeffCountdown;

        // 1. Per-sample waveguide read + power-normalized stretched allpass dispersion (dual-bank C1 crossfade!)
        constexpr double kLoopDelayFloor = 2.0;
        const double maxLoopD = static_cast<double>(loopDelay.mask - 8u);
        const double periodMinus1 = (sampleRate / hz) - 1.0;
        const double a = apCoeff;
        const double orthB = apOrthB;
        auto& curBank = apBanks[static_cast<size_t>(activeBank)];
        curBank.loopD = std::clamp(periodMinus1 - curBank.phaseComp, kLoopDelayFloor, maxLoopD);
        double x = curBank.process(loopDelay.read(curBank.loopD), a, orthB, apMask);
        if (!xfadeActive) {
            cLoopD = curBank.loopD;
        } else {
            auto& incBank = apBanks[static_cast<size_t>(1 - activeBank)];
            incBank.loopD = std::clamp(periodMinus1 - incBank.phaseComp, kLoopDelayFloor, maxLoopD);
            const double xIn = incBank.process(loopDelay.read(incBank.loopD), a, orthB, apMask);
            const double t = std::min(1.0, xfadePos);
            const double w = t * t * (3.0 - 2.0 * t);
            x = x + w * (xIn - x);
            cLoopD = curBank.loopD + w * (incBank.loopD - curBank.loopD);
            xfadePos += xfadeInc;
            if (xfadePos >= 1.0) {
                activeBank = 1 - activeBank;
                xfadeActive = false;
                xfadePos = 0.0;
                effStretchM = incBank.effM;
                extraStretchStages = incBank.extraStages;
                activeApStages = incBank.activeStages;
                cLoopD = incBank.loopD;
            }
        }

        // Loop lowpass & loss
        lpState = flushDenormal(cLpAlpha * lpState + (1.0 - cLpAlpha) * x);
        double refl = lpState * cLoss;

        // 2. Physical DISTRIBUTED UNILATERAL CURVED-BRIDGE JAWARI CONTACT (12 contact points!)
        //    - Evaluates true physical forward + backward standing displacement along bridge x_i,
        //      causally anchored to the last committed outgoing wave slot `lastIdx = (bridgeWriteIdx - 1) & bridgeMask`
        //      (NEVER reading unwritten `bridgeWriteIdx`!):
        //        y(x_i, t) = w_+(t - tau_i) + w_-(t - (T - tau_i)),  where w_- = -cLoss * w_+ (fret reflection!)
        //    - True C^1 Hunt-Crossley unilateral repulsion:
        //        F_i = K * delta_+^1.5 * max(0, 1 + alpha_HC * delta_dot)
        //      (continuous value F(0)=0 AND continuous derivative dF/ddelta(0)=0 -> zero contact-edge kink!)
        //    - Consistent 2-substep integration across both audio scattering and JawariTelemetry!
        const double jawariAmt = (0.24 + 0.76 * disp) * (0.45 + 0.55 * safeForce);
        double bridgeForceCapped = 0.0;
        int curActivePts = 0;
        double curMeanPos = 0.0;
        double curMaxPointForce = 0.0;
        double curEnergyLoss = 0.0;
        double curEffLen = 1.0;
        double inContactSample = 0.0;

        if (jawariAmt > 0.01 && !bridgeRing.empty()) {
            const double dispScale = std::clamp(std::sqrt((220.0 - 10.0 * stringMix) / hz),
                                                0.34 + 0.60 * stringMix, 1.35 - 0.10 * stringMix);
            const double maxRingD = static_cast<double>(bridgeMask - 4u);
            const double periodT = std::clamp(sampleRate / hz, 4.0, maxRingD);
            const double tauMax = std::clamp(kBridgeLengthFrac * 0.5 * periodT, 0.25, 0.22 * periodT);

            // Causal zero-lag wave reader: NEVER reads unwritten `bridgeRing[bridgeWriteIdx]`!
            // For d in [0, 1): interpolates between current arriving wave `refl` (t) and committed `wOut[n-1]` (t-1).
            // For d >= 1: reads strictly committed history `bridgeWriteIdx - k` (k >= 1), exact time-aligned across 1x/2x/4x OS!
            auto readWaveAt = [&](double d) noexcept -> double {
                const double dc = std::clamp(d, 0.0, maxRingD);
                if (dc < 1.0) {
                    const double sPrev = bridgeRing[(bridgeWriteIdx - 1u) & bridgeMask];
                    return refl + (sPrev - refl) * dc;
                }
                const uint32_t k = static_cast<uint32_t>(dc);
                const double frac = dc - static_cast<double>(k);
                const double s0 = bridgeRing[(bridgeWriteIdx - k) & bridgeMask];
                const double s1 = bridgeRing[(bridgeWriteIdx - (k + 1u)) & bridgeMask];
                return s0 + (s1 - s0) * frac;
            };

            // Parabolic curved bone bridge geometry b(u) = -(b_0 + a * u^2):
            const double b0 = 0.0030 - 0.0012 * disp;
            const double aCurv = 0.190 - 0.080 * disp;
            const double K = (22.0 + 34.0 * disp) * (0.55 + 0.65 * safeForce);
            constexpr double kAlphaHC = 0.0022; // Viscoelastic Hunt-Crossley damping factor (s/m)
            constexpr double kInvN = 1.0 / static_cast<double>(kJawariPoints);

            const int subSteps = (sampleRate < 88200.0) ? 2 : 1;
            const double subSr = sampleRate * static_cast<double>(subSteps);
            const double invSub = 1.0 / static_cast<double>(subSteps);
            double satForceAccum = 0.0;
            double weightedLoopForceAccum = 0.0;
            double contactWeightAccum = 0.0;
            double weightedUAccum = 0.0;
            double activePtsAccum = 0.0;
            double inContactSubAccum = 0.0;
            double maxContactU = 0.0;

            for (int sub = 0; sub < subSteps; ++sub) {
                const double subFracOff = (subSteps == 2 && sub == 0) ? 0.5 : 0.0;
                double subForce = 0.0;
                double subLoopForce = 0.0;
                double subWeight = 0.0;
                double subWeightedU = 0.0;
                int subActivePts = 0;
                double subMaxForce = 0.0;
                double subMaxU = 0.0;

                for (int i = 0; i < kJawariPoints; ++i) {
                    const double u = (static_cast<double>(i) + 0.5) * kInvN;
                    const double tauI = u * tauMax;

                    // Forward traveling wave w_+(t - tau_i) and backward traveling wave w_-(t - (T - tau_i))
                    const double wPlus  = readWaveAt(tauI + subFracOff);
                    const double wMinus = -cLoss * readWaveAt(periodT - tauI + subFracOff);

                    // True standing string displacement y(x_i, t) = w_+(t - tau_i) + w_-(t - (T - tau_i))
                    const double yLocal = dispScale * (wPlus + wMinus);
                    const double bLocal = -(b0 + aCurv * u * u);
                    const double delta = std::max(0.0, bLocal - yLocal);
                    const double dPrev = prevDelta[static_cast<size_t>(i)];
                    prevDelta[static_cast<size_t>(i)] = delta;

                    if (delta > 0.0) {
                        const double deltaPow15 = delta * std::sqrt(delta);
                        // Unclamped on the negative side so fast unloading cleanly reaches F = 0 (cap positive runaway only)
                        const double deltaDot = std::min((delta - dPrev) * subSr, 2000.0);
                        // True C^1 strictly repulsive Hunt-Crossley contact law: F = K * delta^1.5 * max(0, 1 + alpha * delta_dot)
                        const double hcFactor = std::max(0.0, 1.0 + kAlphaHC * deltaDot);
                        const double fI = K * deltaPow15 * hcFactor;
                        subForce += fI;
                        subLoopForce += fI * (0.50 + 1.10 * u);
                        ++subActivePts;
                        if (fI > subMaxForce) subMaxForce = fI;
                        if (u > subMaxU) subMaxU = u;
                        const double wC = delta / (delta + 0.0020);
                        subWeight += wC;
                        subWeightedU += u * wC;
                    }
                }
                subForce *= kInvN;
                // Keep grazing contacts audible without flattening a hard
                // strike into a long square pulse at the force limiter.
                const double contactDrive = std::lerp(4.2, 0.15 + 0.57 / (1.0 + subForce), stringMix);
                satForceAccum += bridgeSat.process(subForce * contactDrive) * 0.56;
                weightedLoopForceAccum += subLoopForce * kInvN;
                contactWeightAccum += subWeight;
                weightedUAccum += subWeightedU;
                activePtsAccum += static_cast<double>(subActivePts);
                if (subActivePts > 0) inContactSubAccum += 1.0;
                if (subMaxForce > curMaxPointForce) curMaxPointForce = subMaxForce;
                if (subMaxU > maxContactU) maxContactU = subMaxU;
            }
            bridgeForceCapped = satForceAccum * invSub;
            const double weightedLoopForce = weightedLoopForceAccum * invSub;
            inContactSample = inContactSubAccum * invSub;
            curActivePts = static_cast<int>(std::lround(activePtsAccum * invSub));
            if (curActivePts == 0 && inContactSubAccum > 0.0) curActivePts = 1;

            if (curActivePts > 0) {
                curMeanPos = (contactWeightAccum > 1.0e-9)
                    ? std::clamp(weightedUAccum / contactWeightAccum, 0.0, 1.0)
                    : maxContactU;
                curEffLen = std::clamp(1.0 - maxContactU * kBridgeLengthFrac, 0.90, 1.0);
            }

            // Strictly passive distributed unilateral barrier scattering (zero static comb/flanger tap!):
            if (weightedLoopForce > 1.0e-9 && refl < 0.0) {
                const double incident = refl;
                const double dW = std::min(weightedLoopForce * (0.009 - 0.0084 * stringMix) * jawariAmt, 0.14 * (-incident));
                refl = std::clamp(incident + dW, incident, 0.0);
                curEnergyLoss = std::max(0.0, incident * incident - refl * refl);
            }
        } else {
            prevDelta.fill(0.0);
            bridgeForceCapped = bridgeSat.process(0.0) * 0.56;
        }
        lastBridgeForce = std::max(0.0, bridgeForceCapped);

        // A loaded string reflects sooner. Smooth the load, then shorten a
        // first-order allpass instead of moving a delay-line read head.
        // The orthogonal rotation conserves refl^2 + contactState^2 even
        // when the reflection point moves within one round trip.
        if (freeDelay > 0.0) {
            contactMemory = flushDenormal(contactMemory + (lastBridgeForce - contactMemory) * contactRate);
            const double delay = freeDelay * (1.0 - 0.50 * contactMemory);
            const double ap = (1.0 - delay) / (1.0 + delay);
            const double norm = std::sqrt(1.0 - ap * ap);
            const double incident = refl;
            refl = flushDenormal(ap * incident + norm * contactState);
            contactState = flushDenormal(norm * incident - ap * contactState);
        } else {
            contactMemory = contactState = 0.0;
        }

        // Update read-only JawariTelemetry (never affects audio path!)
        jawariTelemetry.activeContactPoints = curActivePts;
        jawariTelemetry.meanContactPosition = curMeanPos;
        jawariTelemetry.maximumContactForce = curMaxPointForce;
        jawariTelemetry.contactDutyCycle = flushDenormal(dutyCycleAlpha * jawariTelemetry.contactDutyCycle
                                                         + (1.0 - dutyCycleAlpha) * inContactSample);
        jawariTelemetry.contactEnergyLoss = curEnergyLoss;
        jawariTelemetry.effectiveStringLength = curEffLen;

        // Inject pluck strike, continuous bow/waterphone drive, and sympathetic cavity return
        // Direct release and the weaker opposite-going wave reflected at
        // the end of the short segment between the mizrab and bridge.
        pluckDelay.write(safeStrike);
        const double tauP = finiteClamp(ex.pluckPos, 0.06, 0.46, 0.15) * sampleRate / hz;
        const double pluck = safeStrike - stringMix * 0.21 * pluckDelay.read(tauP);
        const double rawNext = refl - pluck * (0.075 + 0.06 * safeForce - 0.041 * stringMix)
                             + safeBow * 0.48 + safeSymp * 0.04;
        const double dcBlocked = flushDenormal(loopDcGain * (rawNext - loopDcX) + loopDcR * loopDcY);
        loopDcX = rawNext;
        loopDcY = dcBlocked;
        const double wOut = paspSoftClamp(dcBlocked, 1.35, 0.85);
        bridgeRing[bridgeWriteIdx] = wOut;
        bridgeWriteIdx = (bridgeWriteIdx + 1u) & bridgeMask;
        loopDelay.write(wOut);

        // 3. Bone-bridge Jawari HF acoustic buzz radiation (evolves dynamically from attack -> mid -> clean tail!)
        const double jHp = jawariHp.processHighpass(bridgeForceCapped - x * 0.62 * stringMix);
        const double jForm = jawariFormant.processBandpass(jHp) * jawariFormant.k * 1.35
                           + jawariAir.processBandpass(jHp) * jawariAir.k * 1.65;
        const double jawariRad = (jHp * (0.28 + 0.12 * stringMix) + jForm) * (0.55 + 0.85 * safeTone) * (0.48 + 0.52 * disp);
        // The wire pick radiates at release. Keep its brief scrape out of the
        // recirculating string and the sympathetic bridge drive.
        slipEnv = std::max(std::abs(safeStrike), flushDenormal(slipEnv * slipDecay));
        const double slip = slipEnv > 1.0e-9 ? slipEnv * wireNoise.nextBipolar() * slipGain * stringMix : 0.0;
        const double pickGain = std::lerp(0.15 + 0.30 * safeTone, 0.42 + 0.68 * safeTone, stringMix);
        const double pick = mizrab.processBandpass(safeStrike * (1.0 - 0.35 * stringMix) + slip) * pickGain;

        // 4. Lightweight 8-string sympathetic Taraf resonator bank (excited by main string + Jawari bridge force!)
        // The initial bridge impulse starts the sympathetic response before
        // the first round trip. Only the string and bridge sustain it.
        const double tarafIn = x * (0.62 - 0.10 * stringMix) + jawariRad * (1.15 - 0.41 * stringMix)
                             - safeStrike * 5.2 * stringMix + extTarafIn * 0.35;
        double sympTap = 0.0;
        for (int i = 0; i < kTarafStrings; ++i) {
            const double gT = tarafGain[i];
            if (gT <= 1.0e-9 && std::abs(tarafRe[i]) < 1.0e-9 && std::abs(tarafIm[i]) < 1.0e-9) continue;
            const double nRe = flushDenormal(tarafRe[i] * tarafCRe[i] - tarafIm[i] * tarafCIm[i] + tarafIn * gT);
            const double nIm = flushDenormal(tarafRe[i] * tarafCIm[i] + tarafIm[i] * tarafCRe[i]);
            tarafRe[i] = nRe;
            tarafIm[i] = nIm;
            sympTap += nRe;
        }

        const double bodyIn = x - 0.35 * bridgeForceCapped - 0.32 * safeStrike;
        const double wood = toomba.processBandpass(bodyIn) * 0.16 + tabli.processBandpass(bodyIn) * 0.12;
        const double sympGain = std::lerp(0.65 + 0.90 * safeTone, 0.73 + 0.65 * safeTone, stringMix);
        const double mixed = outHp.processHighpass(pick + wood * stringMix + x * (1.24 - 0.60 * stringMix)
                                                  + jawariRad * (1.14 + 0.30 * stringMix) + sympTap * sympGain);
        // Anti-aliased output saturation (ADAA1 + 2x midpoint when sr < 88.2 kHz!)
        double satOut = 0.0;
        if (sampleRate < 88200.0) {
            const double midM = 0.5 * (prevMixed + mixed);
            satOut = 0.5 * (outSat.process(midM * 0.96) + outSat.process(mixed * 0.96)) * 0.96;
        } else {
            satOut = outSat.process(mixed * 0.96) * 0.96;
        }
        prevMixed = mixed;
        const double out = dcOut.process(satOut);
        if (!std::isfinite(out)) {
            clearDynamicState();
            isIdle = true;
            return 0.0;
        }
        activityEnv = std::max({ std::abs(out), inEnergy, flushDenormal(activityEnv * activityDecay) });
        lastOut = out;
        return out;
    }
};

} // namespace chimerax::dsp
