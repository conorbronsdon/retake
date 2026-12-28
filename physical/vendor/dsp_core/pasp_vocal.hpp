#pragma once

#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "oversampler.hpp"
#include "pasp_junctions.hpp"
#include "performance/vocal_performer.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace chimerax::dsp {

// ============================================================================
// 5. PASP ARTICULATED VOCAL TRACT (Multi-Singer LF Glottis + Dual 8-Section
//    Kelly-Lochbaum Oral Tracts + Gated 3-Section Nasal Side-Branch)
//    - Selective internal 2x oversampling when sampleRate < 88.2 kHz
//      (klSampleRate >= 88.2 kHz) running the ENTIRE Fant LF glottis + tilt +
//      dual 8-section KL vocal tract + lip radiation + output stage at >=88.2 kHz
//      and decimating via 12-stage exact elliptic HIIR HalfBandDecimator2x
//      (-93.4 dB stopband, 0.000 dB passband):
//      * Zero LF high-pitch aliasing & zero KL tract-length clamping up to shift=1.65!
//      * 100% SR/OS-invariant formant anatomy across 44.1 / 48 / 96 / 192 kHz!
//    - 4 persistent independent singer identities (zero-mean pitch detune,
//      independent vibrato rates 4.7..6.3 Hz & phases, staggered onsets 4..56 ms,
//      independent effort/breath/tilt, cycle-level micro-jitter & shimmer,
//      and organic slow subglottal pressure breathing).
//    - Dual 8-section power-normalized Kelly-Lochbaum oral vocal tracts
//      (±3.8% tract-length diversity + slow organic jaw/tongue/lip vowel drift,
//      strictly passive c^2 + k^2 = 1) + gated 3-section Householder nasal branch.
// ============================================================================
namespace detail {

struct LfLutEntry {
    double te;      // Glottal closure instant t_e in (0, 1)
    double tp;      // Peak glottal flow instant t_p in (0, t_e)
    double ta;      // Return-phase effective duration t_a (R_ap)
    double alpha;   // Open-phase exponential growth rate
    double eps;     // Return-phase exponential decay rate
    double e0;      // RMS-normalized open-phase amplitude E_0
    double retNorm; // RMS-normalized return-phase scale ampScale / (1 - retEnd)
    double retEnd;  // exp(-eps * (1 - te)) for exact C^0 zero at phase == 1.0
};

inline constexpr int kLfLutSize = 64;
inline constexpr double kLfRdMin = 0.30;
inline constexpr double kLfRdMax = 2.70;

[[nodiscard]] constexpr double cxExp(double x) noexcept {
    constexpr double kInvLn2 = 1.44269504088896340736;
    if (x > 500.0) x = 500.0;
    if (x < -500.0) x = -500.0;
    const double kf = x * kInvLn2;
    const int k = static_cast<int>(kf >= 0.0 ? (kf + 0.5) : (kf - 0.5));
    const double r = x - static_cast<double>(k) * kLn2;
    double sum = 1.0;
    double term = 1.0;
    for (int n = 1; n <= 16; ++n) {
        term *= r / static_cast<double>(n);
        sum += term;
    }
    double scale = 1.0;
    double base = (k >= 0) ? 2.0 : 0.5;
    int e = (k >= 0) ? k : -k;
    while (e > 0) {
        if ((e & 1) != 0) scale *= base;
        base *= base;
        e >>= 1;
    }
    return sum * scale;
}

constexpr void cxSinCos(double x, double& outSin, double& outCos) noexcept {
    constexpr double kHalfPi = 0.5 * kPi;
    constexpr double kInvHalfPi = 2.0 / kPi;
    const double qf = x * kInvHalfPi;
    const int q = static_cast<int>(qf >= 0.0 ? (qf + 0.5) : (qf - 0.5));
    const double r = x - static_cast<double>(q) * kHalfPi;
    const double r2 = r * r;
    double s = r;
    double sTerm = r;
    for (int n = 1; n <= 8; ++n) {
        sTerm *= -r2 / static_cast<double>((2 * n) * (2 * n + 1));
        s += sTerm;
    }
    double c = 1.0;
    double cTerm = 1.0;
    for (int n = 1; n <= 8; ++n) {
        cTerm *= -r2 / static_cast<double>((2 * n - 1) * (2 * n));
        c += cTerm;
    }
    const int quad = ((q % 4) + 4) % 4;
    if (quad == 0)      { outSin =  s; outCos =  c; }
    else if (quad == 1) { outSin =  c; outCos = -s; }
    else if (quad == 2) { outSin = -s; outCos = -c; }
    else                { outSin = -c; outCos =  s; }
}

[[nodiscard]] constexpr double cxSqrt(double x) noexcept {
    if (x <= 0.0) return 0.0;
    double y = (x > 1.0) ? (0.5 * x) : 1.0;
    for (int i = 0; i < 24; ++i) {
        y = 0.5 * (y + x / y);
    }
    return y;
}

[[nodiscard]] constexpr std::array<LfLutEntry, kLfLutSize> buildLfLut() noexcept {
    std::array<LfLutEntry, kLfLutSize> lut{};
    for (int i = 0; i < kLfLutSize; ++i) {
        const double rd = kLfRdMin + (kLfRdMax - kLfRdMin)
                        * (static_cast<double>(i) / static_cast<double>(kLfLutSize - 1));
        double rap = (-1.0 + 4.8 * rd) * 0.01;
        if (rap < 0.005) rap = 0.005;
        const double rkp = (22.4 + 11.8 * rd) * 0.01;
        const double denom = (0.11 * rd) / (0.5 + 1.2 * rkp) - rap;
        const double rgp = rkp / (4.0 * denom);
        const double tp = 0.5 / rgp;
        const double te = tp * (1.0 + rkp);
        const double ta = rap;
        const double tr = 1.0 - te;

        double eps = 1.0 / ta;
        for (int it = 0; it < 32; ++it) {
            const double e = cxExp(-eps * tr);
            const double f = 1.0 - e - eps * ta;
            const double df = tr * e - ta;
            eps -= f / df;
        }
        const double retEnd = cxExp(-eps * tr);
        const double retNormRaw = 1.0 / (1.0 - retEnd);
        const double aRet = -(1.0 / eps) * (1.0 - (tr * retEnd) / ta);

        const double wg = kPi / tp;
        double sTe = 0.0, cTe = 0.0;
        cxSinCos(wg * te, sTe, cTe);
        const double wgCot = wg * (cTe / sTe);
        const double wgInvSin = wg / sTe;

        double lo = -20.0;
        double hi = 40.0;
        for (int it = 0; it < 72; ++it) {
            const double mid = 0.5 * (lo + hi);
            const double aOpen = (1.0 / (mid * mid + wg * wg))
                               * (-mid + wgCot - wgInvSin * cxExp(-mid * te));
            if (aOpen + aRet > 0.0) lo = mid;
            else hi = mid;
        }
        const double alpha = 0.5 * (lo + hi);
        const double e0Raw = -1.0 / (cxExp(alpha * te) * sTe);

        const double a2 = 2.0 * alpha;
        const double e2a = cxExp(a2 * te);
        const double w2 = 2.0 * wg;
        double s2 = 0.0, c2 = 0.0;
        cxSinCos(w2 * te, s2, c2);
        const double absA2 = (a2 < 0.0) ? -a2 : a2;
        const double intE2a = (absA2 > 1.0e-6) ? ((e2a - 1.0) / a2) : te;
        const double intCos = (e2a * (a2 * c2 + w2 * s2) - a2) / (a2 * a2 + w2 * w2);
        const double eOpen = (e0Raw * e0Raw) * 0.5 * (intE2a - intCos);
        const double eRet = (retNormRaw * retNormRaw)
                          * ((1.0 - retEnd * retEnd) / (2.0 * eps)
                             - 2.0 * retEnd * (1.0 - retEnd) / eps
                             + tr * retEnd * retEnd);
        const double rms = cxSqrt(eOpen + eRet);
        const double ampScale = (rms > 1.0e-6) ? (0.34 / rms) : 1.0;

        lut[static_cast<size_t>(i)] = {
            te, tp, ta, alpha, eps, e0Raw * ampScale, retNormRaw * ampScale, retEnd
        };
    }
    return lut;
}

// Exact dual 12-stage elliptic polyphase HIIR Half-Band 2x Interpolator
// Pairs identically with HalfBandDecimator2x: 0.000 dB passband flatness, -93.4 dB image rejection.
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
        // Branch A (smaller c) has 1 extra 2x-sample delay -> earlier chronological sample y0!
        y0 = a;
        y1 = b;
    }
};

} // namespace detail

struct PaspVocalTract {
    static constexpr int kSections = 8;
    static constexpr int kNasalSections = 3;
    static constexpr int kVpJunction = 3;          // Between section 3 & section 4 (~8.6 cm from glottis)
    static constexpr int kNumSingers = 4;          // 4 persistent independent choir singer identities
    static constexpr int kNumTracts = 2;           // Dual physical 8-section KL vocal tracts (longer/shorter)
    static constexpr double kMaxNasalArea = 3.2;   // cm^2 max velopharyngeal port opening
    static constexpr double kNasalMidArea = 4.5;   // cm^2 nasal turbinate chamber
    static constexpr double kNasalTipArea = 1.7;   // cm^2 anterior vestibule / nostrils
    static constexpr int kLfLutSize = detail::kLfLutSize;
    static constexpr double kRdMin = detail::kLfRdMin;
    static constexpr double kRdMax = detail::kLfRdMax;
    using LfLutEntry = detail::LfLutEntry;

    static constexpr std::array<LfLutEntry, kLfLutSize> kLfLut = detail::buildLfLut();
    static_assert(kLfLut[0].te > 0.25 && kLfLut[0].te < 0.45, "LF pressed R_d=0.3 t_e out of range");
    static_assert(kLfLut[kLfLutSize - 1].te > 0.70 && kLfLut[kLfLutSize - 1].te < 0.90, "LF breathy R_d=2.7 t_e out of range");
    static_assert(kLfLut[0].ta >= 0.005 && kLfLut[kLfLutSize - 1].ta > 0.10, "LF return-phase t_a out of range");

    // Persistent multi-singer identity table (zero-mean detune -> exact ensemble concert pitch!)
    struct SingerProfile {
        double detuneCents;
        double vibRateHz;
        double vibDepthScale;
        double vibInitPhase;
        double vibDelaySec;
        double onsetDelaySec;
        double onsetTauSec;
        double effortScale;
        double rdOffset;
        double breathScale;
        double tiltScale;
        double driftRateA;
        double driftRateB;
        uint64_t rngSeed;
        int tractIdx;
    };

    static constexpr std::array<SingerProfile, kNumSingers> kSingerProfiles = {{
        // Singer 0: Warm Baritone/Alto anchor (longer tract 0, early entrance)
        { -4.8, 4.72, 0.88, 0.11, 0.17, 0.004, 0.034, 0.94, +0.10, 1.15, 0.90, 0.21, 0.43, 0x564F43305F414C54ULL, 0 },
        // Singer 1: Core Lyric Lead (shorter tract 1, second entrance)
        { +1.8, 5.31, 1.04, 0.37, 0.23, 0.019, 0.044, 1.07, -0.08, 0.88, 1.06, 0.29, 0.61, 0x564F43315F4C5952ULL, 1 },
        // Singer 2: Bright Lyric Tenor/Soprano (shorter tract 1, third entrance)
        { +5.6, 5.89, 1.12, 0.64, 0.29, 0.037, 0.056, 1.04, -0.04, 0.98, 1.12, 0.37, 0.53, 0x564F43325F534F50ULL, 1 },
        // Singer 3: Airy Soft Blend (longer tract 0, late blooming entrance)
        { -2.6, 6.34, 0.96, 0.89, 0.34, 0.056, 0.068, 0.91, +0.20, 1.38, 0.86, 0.17, 0.71, 0x564F43335F414952ULL, 0 }
    }};

    struct TractProfile {
        double lengthShift;
        double vowelBias;
        double driftRateV;
        double driftRateJaw;
        double driftRateTong;
        double initPhase;
    };

    static constexpr std::array<TractProfile, kNumTracts> kTractProfiles = {{
        { 0.962, -0.040, 0.19, 0.31, 0.47, 0.17 }, // Tract 0: ~17.9 cm warm/chest vocal tract
        { 1.038, +0.040, 0.27, 0.41, 0.59, 0.63 }  // Tract 1: ~16.6 cm lyric/bright vocal tract
    }};

    static constexpr double kVowelAreas[5][kSections] = {
        { 0.85, 1.80, 1.05, 1.28, 3.80, 7.20, 8.50, 7.20 }, // 0: /a/ with narrow epilarynx
        { 3.20, 4.80, 5.20, 3.20, 2.05, 2.40, 3.90, 4.70 }, // 1: /e/
        { 3.80, 6.40, 7.20, 4.90, 1.35, 0.72, 1.10, 2.60 }, // 2: /i/
        { 2.50, 2.15, 1.55, 1.25, 2.75, 5.60, 4.80, 1.50 }, // 3: /o/
        { 3.40, 5.10, 3.20, 1.00, 1.95, 6.20, 5.40, 0.78 }  // 4: /u/
    };

    static constexpr double kVowelFormants[5][3] = {
        { 710.0, 1100.0, 2500.0 },
        { 520.0, 1820.0, 2520.0 },
        { 280.0, 2260.0, 2980.0 },
        { 540.0,  860.0, 2450.0 },
        { 310.0,  880.0, 2280.0 }
    };

    struct SingerState {
        double glottalPhase = 0.0;
        bool lfInitialized = false;
        bool inReturnPhase = false;
        double lfTe = 0.65;
        double lfTp = 0.48;
        double lfOmegaG = kPi / 0.48;
        double lfOmegaAsp = kPi / 0.65;
        double lfAlpha = 3.0;
        double lfEps = 30.0;
        double lfE0 = 0.16;
        double lfRetNorm = 1.0;
        double lfRetEnd = 0.0;
        double openExp = 1.0;
        double openCos = 1.0;
        double openSin = 0.0;
        double aspCos = 1.0;
        double aspSin = 0.0;
        double retExp = 1.0;
        double cachedDt = -1.0;
        double openExpStep = 1.0;
        double openRotC = 1.0;
        double openRotS = 0.0;
        double aspRotC = 1.0;
        double aspRotS = 0.0;
        double retExpStep = 1.0;

        double tiltLpState = 0.0;
        double tiltLpAlpha = 0.85;
        double vibPhase = 0.0;
        double driftPhaseA = 0.0;
        double driftPhaseB = 0.0;
        double cDt = 0.0025; // dt at klSampleRate!
        double cRdEff = 1.1;
        double cSubglottal = 0.0;
        double cVibAmpMod = 1.0;
        double cAspGain = 0.04;
        double cPreBreath = 0.0;
        double cAmpGateTarget = 0.0;
        double cBreathAmpTarget = 0.0;
        double ampGateSmooth = 0.0;
        double breathAmpSmooth = 0.0;
        double ampSmoothCoeff = 0.995;
        double onsetEnv = 0.0;
        double onsetCoeff = 0.999;
        double cyclePitchMult = 1.0;
        double cycleAmpMult = 1.0;
        XorShift64 cycleRng{};
        XorShift64 airRng{};

        void updateLfStep(double dt) noexcept {
            cachedDt = dt;
            openExpStep = std::exp(lfAlpha * dt);
            const double dThetaG = lfOmegaG * dt;
            openRotC = std::cos(dThetaG);
            openRotS = std::sin(dThetaG);
            const double dThetaAsp = lfOmegaAsp * dt;
            aspRotC = std::cos(dThetaAsp);
            aspRotS = std::sin(dThetaAsp);
            retExpStep = std::exp(-lfEps * dt);
        }

        void latchLfCycle(double rdEff, double dt, double jitterScale, double shimmerScale) noexcept {
            const double gJit = cycleRng.nextGaussian();
            const double gShm = cycleRng.nextGaussian();
            cyclePitchMult = std::clamp(1.0 + jitterScale * gJit, 0.985, 1.015);
            cycleAmpMult   = std::clamp(1.0 + shimmerScale * gShm, 0.90, 1.10);

            const double norm = std::clamp((rdEff - kRdMin) / (kRdMax - kRdMin), 0.0, 1.0)
                              * static_cast<double>(kLfLutSize - 1);
            const int idx = std::min(static_cast<int>(norm), kLfLutSize - 2);
            const double frac = norm - static_cast<double>(idx);
            const auto& a = kLfLut[static_cast<size_t>(idx)];
            const auto& b = kLfLut[static_cast<size_t>(idx + 1)];

            lfTe = a.te + (b.te - a.te) * frac;
            lfTp = a.tp + (b.tp - a.tp) * frac;
            lfAlpha = a.alpha + (b.alpha - a.alpha) * frac;
            lfEps = a.eps + (b.eps - a.eps) * frac;
            lfOmegaG = kPi / lfTp;
            lfOmegaAsp = kPi / lfTe;

            const double scaleA = a.retNorm * (1.0 - a.retEnd);
            const double scaleB = b.retNorm * (1.0 - b.retEnd);
            const double ampScale = scaleA + (scaleB - scaleA) * frac;
            lfRetEnd = std::exp(-lfEps * (1.0 - lfTe));
            lfRetNorm = ampScale / std::max(1.0e-6, 1.0 - lfRetEnd);
            const double openDenom = std::exp(lfAlpha * lfTe) * std::sin(lfOmegaG * lfTe);
            lfE0 = (std::abs(openDenom) > 1.0e-9) ? (-ampScale / openDenom) : 0.0;

            updateLfStep(dt * cyclePitchMult);

            if (glottalPhase < lfTe) {
                inReturnPhase = false;
                openExp = std::exp(lfAlpha * glottalPhase);
                const double thG = lfOmegaG * glottalPhase;
                openCos = std::cos(thG);
                openSin = std::sin(thG);
                const double thA = lfOmegaAsp * glottalPhase;
                aspCos = std::cos(thA);
                aspSin = std::sin(thA);
                retExp = 1.0;
            } else {
                inReturnPhase = true;
                retExp = std::exp(-lfEps * (glottalPhase - lfTe));
                openExp = 1.0;
                openCos = 1.0;
                openSin = 0.0;
                aspCos = 1.0;
                aspSin = 0.0;
            }
            lfInitialized = true;
        }

        void reset(const SingerProfile& prof, double klSr) noexcept {
            glottalPhase = 0.0;
            lfInitialized = false;
            inReturnPhase = false;
            lfTe = 0.65;
            lfTp = 0.48;
            lfOmegaG = kPi / 0.48;
            lfOmegaAsp = kPi / 0.65;
            lfAlpha = 3.0;
            lfEps = 30.0;
            lfE0 = 0.16;
            lfRetNorm = 1.0;
            lfRetEnd = 0.0;
            openExp = 1.0;
            openCos = 1.0;
            openSin = 0.0;
            aspCos = 1.0;
            aspSin = 0.0;
            retExp = 1.0;
            cachedDt = -1.0;
            openExpStep = 1.0;
            openRotC = 1.0;
            openRotS = 0.0;
            aspRotC = 1.0;
            aspRotS = 0.0;
            retExpStep = 1.0;
            tiltLpState = 0.0;
            tiltLpAlpha = std::exp(-kTwoPi * 600.0 / std::max(klSr, 8000.0));
            vibPhase = prof.vibInitPhase;
            driftPhaseA = prof.vibInitPhase * 0.73;
            driftPhaseB = std::fmod(prof.vibInitPhase * 1.41 + 0.23, 1.0);
            cDt = 261.63 / std::max(klSr, 8000.0);
            cRdEff = 1.1;
            cSubglottal = 0.0;
            cVibAmpMod = 1.0;
            cAspGain = 0.04;
            cPreBreath = 0.0;
            cAmpGateTarget = 0.0;
            cBreathAmpTarget = 0.0;
            ampGateSmooth = 0.0;
            breathAmpSmooth = 0.0;
            ampSmoothCoeff = std::exp(-1.0 / (0.0022 * std::max(klSr, 8000.0)));
            onsetEnv = 0.0;
            onsetCoeff = std::exp(-1.0 / (prof.onsetTauSec * std::max(klSr, 8000.0)));
            cyclePitchMult = 1.0;
            cycleAmpMult = 1.0;
            cycleRng.seed(prof.rngSeed);
            airRng.seed(prof.rngSeed ^ 0xD1B54A32D192ED03ULL);
        }
    };

    struct KlTract {
        std::array<CubicDelayLine, kSections> fwdDelay{};
        std::array<CubicDelayLine, kSections> bwdDelay{};
        std::array<double, kSections - 1> kRefl{};
        std::array<double, kSections - 1> cTrans{};

        std::array<CubicDelayLine, kNasalSections> nasalFwdDelay{};
        std::array<CubicDelayLine, kNasalSections> nasalBwdDelay{};
        std::array<double, kNasalSections - 1> nasalKRefl{};
        std::array<double, kNasalSections - 1> nasalCTrans{};
        double vpU0 = 0.7071067811865475;
        double vpU1 = 0.7071067811865475;
        double vpU2 = 0.0;
        double nasalSegDelaySamples = 4.0;
        double nasalSegLoss = 0.972;
        double nostrilReflAlpha = 0.72;
        double nostrilReflLpState = 0.0;
        bool nasalActive = false;

        double segDelaySamples = 2.0;
        double segLoss = 0.992;
        double lipReflAlpha = 0.64;
        double lipReflLpState = 0.0;
        double lipAreaScale = 1.0;

        double driftPhaseV = 0.0;
        double driftPhaseJaw = 0.0;
        double driftPhaseTong = 0.0;

        void prepare(uint32_t maxSegLen) {
            for (int i = 0; i < kSections; ++i) {
                fwdDelay[static_cast<size_t>(i)].prepare(maxSegLen);
                bwdDelay[static_cast<size_t>(i)].prepare(maxSegLen);
            }
            for (int i = 0; i < kNasalSections; ++i) {
                nasalFwdDelay[static_cast<size_t>(i)].prepare(maxSegLen);
                nasalBwdDelay[static_cast<size_t>(i)].prepare(maxSegLen);
            }
        }

        void reset(const TractProfile& prof) noexcept {
            for (int i = 0; i < kSections; ++i) {
                fwdDelay[static_cast<size_t>(i)].reset();
                bwdDelay[static_cast<size_t>(i)].reset();
            }
            for (int i = 0; i < kNasalSections; ++i) {
                nasalFwdDelay[static_cast<size_t>(i)].reset();
                nasalBwdDelay[static_cast<size_t>(i)].reset();
            }
            kRefl.fill(0.0);
            cTrans.fill(1.0);
            nasalKRefl.fill(0.0);
            nasalCTrans.fill(1.0);
            vpU0 = 0.7071067811865475;
            vpU1 = 0.7071067811865475;
            vpU2 = 0.0;
            nostrilReflLpState = 0.0;
            nasalActive = false;
            lipReflLpState = 0.0;
            driftPhaseV = prof.initPhase;
            driftPhaseJaw = std::fmod(prof.initPhase * 1.618 + 0.19, 1.0);
            driftPhaseTong = std::fmod(prof.initPhase * 2.236 + 0.41, 1.0);
        }

        void updateGeometry(double baseVowel01, double shiftBase, double damping, double nasalAmt,
                            double klSr, const TractProfile& prof, double bloom,
                            double perfVowelOff = 0.0, double perfJawMod = 1.0,
                            double perfTongMod = 1.0, double perfNasalBump = 0.0) noexcept {
            const double vDrift = (0.036 * std::sin(kTwoPi * driftPhaseV)
                                 + 0.018 * std::sin(kTwoPi * driftPhaseTong)) * bloom;
            // Articulation stays local to the selected vowel. Preserve all five
            // anchors, with a slower tongue advance out of the open /a/.
            const double effVowel01 = std::clamp(baseVowel01 + 0.48 * (perfVowelOff + vDrift), 0.0, 1.0);
            const double vowelPos = effVowel01 * 4.0;
            const int v0 = std::clamp(static_cast<int>(vowelPos), 0, 3);
            const int v1 = v0 + 1;
            const double u = vowelPos - static_cast<double>(v0);
            const double vt = v0 == 0 ? u * u * (2.0 - u) : u;

            const double jawMod  = std::clamp((1.0 + 0.07 * std::sin(kTwoPi * driftPhaseJaw) * bloom) * perfJawMod, 0.72, 1.32);
            const double tongMod = std::clamp((1.0 + 0.05 * std::sin(kTwoPi * driftPhaseTong) * bloom) * perfTongMod, 0.74, 1.28);

            double area[kSections];
            for (int i = 0; i < kSections; ++i) {
                const double a0 = kVowelAreas[v0][i];
                const double a1 = kVowelAreas[v1][i];
                double a = a0 * std::pow(a1 / a0, vt);
                if (i >= 2 && i <= 4) a *= tongMod;
                if (i >= 5)           a *= jawMod;
                if (i == 7)           a *= jawMod; // additional lip rounding with jaw closure
                area[i] = std::max(0.35, a);
            }
            // Lowering the velum also constricts the oropharynx. Account
            // for that displaced area in BOTH junctions of the oral section.
            const double effNasalAmt = std::clamp(nasalAmt + perfNasalBump, 0.0, 1.0);
            double& oral = area[kVpJunction + 1];
            oral = std::max(0.35, oral - std::min(0.72 * oral, 0.60 * kMaxNasalArea) * effNasalAmt);
            for (int i = 0; i < kSections - 1; ++i) {
                const double k = std::clamp((area[i] - area[i + 1]) / (area[i] + area[i + 1]), -0.84, 0.84);
                kRefl[static_cast<size_t>(i)] = k;
                cTrans[static_cast<size_t>(i)] = std::sqrt(std::max(0.01, 1.0 - k * k));
            }

            const double shift = std::clamp(shiftBase * prof.lengthShift, 0.55, 1.75);
            const double tractLenM = 0.172 / shift;
            const double segTime = tractLenM / (static_cast<double>(kSections) * 343.0);
            segDelaySamples = std::clamp(segTime * klSr - 1.0, 1.0, static_cast<double>(fwdDelay[0].mask - 4u));
            segLoss = std::clamp(0.9922 - 0.006 * damping, 0.985, 0.9930);

            if (effNasalAmt <= 1.0e-4) {
                if (nasalActive) {
                    for (int i = 0; i < kNasalSections; ++i) {
                        nasalFwdDelay[static_cast<size_t>(i)].reset();
                        nasalBwdDelay[static_cast<size_t>(i)].reset();
                    }
                    nostrilReflLpState = 0.0;
                    nasalActive = false;
                }
                vpU2 = 0.0;
            } else {
                nasalActive = true;
                const double aIn = area[kVpJunction];
                const double aOral = area[kVpJunction + 1];
                const double aNasal = kMaxNasalArea * effNasalAmt;
                const double invSqrtSum = 1.0 / std::sqrt(aIn + aOral + aNasal);
                vpU0 = std::sqrt(aIn) * invSqrtSum;
                vpU1 = std::sqrt(aOral) * invSqrtSum;
                vpU2 = std::sqrt(aNasal) * invSqrtSum;

                const double nasalLenM = 0.125 / shift;
                const double nasalSegTime = nasalLenM / (static_cast<double>(kNasalSections) * 343.0);
                nasalSegDelaySamples = std::clamp(nasalSegTime * klSr - 1.0,
                                                  1.0, static_cast<double>(nasalFwdDelay[0].mask - 4u));
                nasalSegLoss = std::clamp(0.974 - 0.012 * damping, 0.955, 0.980);

                const double nArea[kNasalSections] = { aNasal, kNasalMidArea, kNasalTipArea };
                for (int i = 0; i < kNasalSections - 1; ++i) {
                    const double kn = std::clamp((nArea[i] - nArea[i + 1]) / (nArea[i] + nArea[i + 1]), -0.86, 0.86);
                    nasalKRefl[static_cast<size_t>(i)] = kn;
                    nasalCTrans[static_cast<size_t>(i)] = std::sqrt(std::max(0.01, 1.0 - kn * kn));
                }

                const double nostrilFc = std::clamp(2200.0 * shift, 1200.0, 0.40 * klSr);
                nostrilReflAlpha = std::exp(-kTwoPi * nostrilFc / klSr);
            }

            // For power waves, volume velocity scales with sqrt(area).
            // The radiation corner falls as the aperture radius increases.
            lipAreaScale = std::sqrt(area[kSections - 1] / 6.0);
            const double lipFc = std::clamp(3100.0 * shift / lipAreaScale, 1600.0, 0.40 * klSr);
            lipReflAlpha = std::exp(-kTwoPi * lipFc / klSr);
        }

        [[nodiscard]] inline double processSample(double glotIn, double rGlottis) noexcept {
            double fWave[kSections];
            double bWave[kSections];
            for (int i = 0; i < kSections; ++i) {
                fWave[i] = fwdDelay[static_cast<size_t>(i)].read(segDelaySamples) * segLoss;
                bWave[i] = bwdDelay[static_cast<size_t>(i)].read(segDelaySamples) * segLoss;
            }

            double nFwd[kNasalSections]{};
            double nBwd[kNasalSections]{};
            if (nasalActive) {
                for (int i = 0; i < kNasalSections; ++i) {
                    nFwd[i] = nasalFwdDelay[static_cast<size_t>(i)].read(nasalSegDelaySamples) * nasalSegLoss;
                    nBwd[i] = nasalBwdDelay[static_cast<size_t>(i)].read(nasalSegDelaySamples) * nasalSegLoss;
                }
            }

            const double in0 = glotIn + rGlottis * bWave[0];
            fwdDelay[0].write(paspSoftClamp(in0, 2.0, 1.2));

            for (int i = 0; i < kSections - 1; ++i) {
                const double fp = fWave[i];
                const double bm = bWave[i + 1];
                if (nasalActive && i == kVpJunction) {
                    const double nb0 = nBwd[0];
                    const double pJ = 2.0 * (vpU0 * fp + vpU1 * bm + vpU2 * nb0);
                    const double bPrev = vpU0 * pJ - fp;
                    const double fNext = vpU1 * pJ - bm;
                    const double nFwd0 = vpU2 * pJ - nb0;
                    fwdDelay[static_cast<size_t>(i + 1)].write(std::clamp(fNext, -3.5, 3.5));
                    bwdDelay[static_cast<size_t>(i)].write(std::clamp(bPrev, -3.5, 3.5));
                    nasalFwdDelay[0].write(std::clamp(nFwd0, -3.5, 3.5));
                } else {
                    const double k = kRefl[static_cast<size_t>(i)];
                    const double c = cTrans[static_cast<size_t>(i)];
                    const double fNext = c * fp - k * bm;
                    const double bPrev = k * fp + c * bm;
                    fwdDelay[static_cast<size_t>(i + 1)].write(std::clamp(fNext, -3.5, 3.5));
                    bwdDelay[static_cast<size_t>(i)].write(std::clamp(bPrev, -3.5, 3.5));
                }
            }

            double nasalRad = 0.0;
            if (nasalActive) {
                for (int i = 0; i < kNasalSections - 1; ++i) {
                    const double kn = nasalKRefl[static_cast<size_t>(i)];
                    const double cn = nasalCTrans[static_cast<size_t>(i)];
                    const double fp = nFwd[i];
                    const double bm = nBwd[i + 1];
                    const double fNext = cn * fp - kn * bm;
                    const double bPrev = kn * fp + cn * bm;
                    nasalFwdDelay[static_cast<size_t>(i + 1)].write(std::clamp(fNext, -3.5, 3.5));
                    nasalBwdDelay[static_cast<size_t>(i)].write(std::clamp(bPrev, -3.5, 3.5));
                }
                const double nostrilIn = nFwd[kNasalSections - 1];
                nostrilReflLpState = flushDenormal(nostrilReflAlpha * nostrilReflLpState + (1.0 - nostrilReflAlpha) * nostrilIn);
                const double nostrilRefl = -0.92 * nostrilReflLpState;
                nasalBwdDelay[kNasalSections - 1].write(paspSoftClamp(nostrilRefl, 2.0, 1.2));
                nasalRad = nostrilIn - nostrilRefl;
            }

            const double lipIn = fWave[kSections - 1];
            lipReflLpState = flushDenormal(lipReflAlpha * lipReflLpState + (1.0 - lipReflAlpha) * lipIn);
            const double lipRefl = -0.955 * lipReflLpState;
            bwdDelay[kSections - 1].write(paspSoftClamp(lipRefl, 2.0, 1.2));
            // LF supplies dU/dt already. Take the outgoing flow difference,
            // avoiding a second differentiator at the nearly open boundary.
            return 0.095 * (lipAreaScale * (lipIn - lipRefl) + 0.53 * nasalRad);
        }
    };

    double sampleRate = 48000.0;
    // Selective internal 2x oversampling when sampleRate < 88.2 kHz (klSampleRate >= 88.2 kHz):
    // runs Fant LF + tilt + dual 8-section KL + output stage at >=88.2 kHz with exact HIIR halfband decimation!
    int klOversample = 2;
    double klSampleRate = 96000.0;
    double srNoiseScale = 1.0;
    double airNoiseScale = 1.0;

    [[nodiscard]] double effectiveTractLengthM(int tractIdx = 0) const noexcept {
        const size_t idx = static_cast<size_t>(std::clamp(tractIdx, 0, kNumTracts - 1));
        return (tracts[idx].segDelaySamples + 1.0) * static_cast<double>(kSections) * 343.0 / std::max(klSampleRate, 8000.0);
    }

    std::array<SingerState, kNumSingers> singers{};
    std::array<KlTract, kNumTracts> tracts{};
    chimera::perf::VocalPerformer vocalPerformer{};

    // Optional v2 PerformanceEngine wiring hooks (100% backward-compatible with process())
    void setPerformerProfile(chimera::perf::PerformerProfile profile) noexcept {
        vocalPerformer.setProfile(profile);
    }
    void setPerformerIdentity(const chimera::perf::PerformerIdentity& id) noexcept {
        vocalPerformer.setIdentity(id);
    }
    void setMusicianControls(const chimera::perf::MusicianControls& ctrl) noexcept {
        vocalPerformer.setControls(ctrl);
    }
    void noteOnPerformer(double midiPitch, double velocity,
                         chimera::perf::ArticulationIntent artic = chimera::perf::ArticulationIntent::Default) noexcept {
        vocalPerformer.onNoteOn(midiPitch, velocity, artic);
        coeffCountdown = 0;
    }
    void noteOffPerformer() noexcept {
        vocalPerformer.onNoteOff();
        coeffCountdown = 0;
    }
    [[nodiscard]] const chimera::perf::VocalPerformer& getPerformer() const noexcept {
        return vocalPerformer;
    }

    // Filters run at klSampleRate; HIIR polyphase interpolator/decimator bridge 1x <-> 2x cleanly (-93.4 dB stopband!)
    ZdfSvf aspBp;
    ZdfSvf lipHp;
    ZdfSvf chestF1;
    ZdfSvf nasalCut;
    ZdfSvf singerFormant;
    ZdfSvf warmthLp;
    DcBlocker dcOut;
    detail::PolyphaseInterp2x extInterp;
    detail::PolyphaseInterp2x sympInterp;
    HalfBandDecimator2x outDecim;

    double cRdTarget = 1.1;
    double cDriveNorm = 0.5;
    double cChestGain = 1.0;
    double cNasalCutGain = 1.0;
    double cSingerGain = 1.0;
    double cDirectEdgeMix = 0.08;

    bool noteActive = false;
    double noteTimeSec = 0.0;
    double meanHz = 0.0;
    double meanHzAlpha = 0.999;
    double activityEnv = 0.0;
    double activityDecay = 0.999;
    double lastOut = 0.0;
    int coeffCountdown = 0;
    int ctrlStride = 32;

    void prepare(double maxSr) {
        sampleRate = std::max(maxSr, 8000.0);
        const double maxKlSr = std::max(sampleRate, 176400.0);
        const uint32_t maxSegLen = static_cast<uint32_t>(std::ceil(maxKlSr * 0.00055)) + 32u;
        for (int t = 0; t < kNumTracts; ++t) {
            tracts[static_cast<size_t>(t)].prepare(maxSegLen);
        }
        setOperatingRate(sampleRate);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = std::max(sr, 8000.0);
        klOversample = (sampleRate < 88200.0) ? 2 : 1;
        klSampleRate = sampleRate * static_cast<double>(klOversample);
        // pinkNoise is supplied at base sampleRate (held across 2x substeps -> PSD matches base rate!)
        srNoiseScale = std::sqrt(sampleRate / 48000.0);
        airNoiseScale = std::sqrt(klSampleRate / 96000.0);

        dcOut.prepare(klSampleRate, 18.0);
        aspBp.setParams(std::clamp(1120.0, 500.0, 0.36 * klSampleRate), 0.85, klSampleRate);
        lipHp.setParams(68.0, 0.707, klSampleRate);
        chestF1.setParams(260.0, 1.25, klSampleRate);
        nasalCut.setParams(1820.0, 0.95, klSampleRate);
        singerFormant.setParams(2850.0, 2.5, klSampleRate);
        warmthLp.setParams(std::clamp(3800.0, 1400.0, 0.42 * klSampleRate), 0.65, klSampleRate);
        extInterp.reset();
        sympInterp.reset();
        outDecim.reset();

        activityDecay = std::exp(-1.0 / (0.095 * sampleRate));
        meanHzAlpha = std::exp(-1.0 / (0.110 * sampleRate));
        for (int s = 0; s < kNumSingers; ++s) {
            singers[static_cast<size_t>(s)].cachedDt = -1.0;
            singers[static_cast<size_t>(s)].onsetCoeff =
                std::exp(-1.0 / (kSingerProfiles[static_cast<size_t>(s)].onsetTauSec * klSampleRate));
            singers[static_cast<size_t>(s)].ampSmoothCoeff =
                std::exp(-1.0 / (0.0022 * klSampleRate));
        }
        // ~1.5 kHz sample-counted control stride (block-size invariant, exact SR-scaled, lean 12-voice RT CPU!)
        ctrlStride = std::max(8, static_cast<int>(std::llround(sampleRate / 1500.0)));
        coeffCountdown = 0;
    }

    void reset() noexcept {
        for (int t = 0; t < kNumTracts; ++t) {
            tracts[static_cast<size_t>(t)].reset(kTractProfiles[static_cast<size_t>(t)]);
        }
        for (int s = 0; s < kNumSingers; ++s) {
            singers[static_cast<size_t>(s)].reset(kSingerProfiles[static_cast<size_t>(s)], klSampleRate);
        }
        {
            const auto savedId = vocalPerformer.performerState.performerIdentity;
            const auto savedCtrl = vocalPerformer.controls;
            vocalPerformer.reset();
            vocalPerformer.setIdentity(savedId);
            vocalPerformer.setControls(savedCtrl);
        }
        aspBp.reset();
        lipHp.reset();
        chestF1.reset();
        nasalCut.reset();
        singerFormant.reset();
        warmthLp.reset();
        dcOut.reset();
        extInterp.reset();
        sympInterp.reset();
        outDecim.reset();
        cRdTarget = 1.1;
        cDriveNorm = 0.5;
        cChestGain = 1.0;
        cNasalCutGain = 1.0;
        cSingerGain = 1.0;
        cDirectEdgeMix = 0.08;
        noteActive = false;
        noteTimeSec = 0.0;
        meanHz = 0.0;
        activityEnv = 0.0;
        lastOut = 0.0;
        coeffCountdown = 0;
    }

    // Executes one full vocal synthesis step at klSampleRate (>= 88.2 kHz):
    // Fant LF glottis + tilt + breath + dual 8-section KL + lip radiation + warmth/output stage!
    [[nodiscard]] inline double processSubstep(double voiceEnv, double force, double drift,
                                               double pinkNoise, double extSub, double sympSub,
                                               double substepTimeSec) noexcept {
        const double shapedBreathNoise = aspBp.processBandpass(pinkNoise * srNoiseScale) * aspBp.k * 1.15;

        double tractGlotIn[kNumTracts] = { 0.0, 0.0 };
        double tractRdSum[kNumTracts]  = { 0.0, 0.0 };
        int    tractCount[kNumTracts]  = { 0, 0 };

        const bool anyDrive = (voiceEnv > 1.0e-5) || vocalPerformer.isAnySingerActive();
        if (anyDrive) {
            const double forceScale = 0.62 + 0.42 * force;

            for (int s = 0; s < kNumSingers; ++s) {
                const auto& prof = kSingerProfiles[static_cast<size_t>(s)];
                auto& st = singers[static_cast<size_t>(s)];

                st.ampGateSmooth = flushDenormal(
                    st.ampSmoothCoeff * st.ampGateSmooth + (1.0 - st.ampSmoothCoeff) * st.cAmpGateTarget);
                st.breathAmpSmooth = flushDenormal(
                    st.ampSmoothCoeff * st.breathAmpSmooth + (1.0 - st.ampSmoothCoeff) * st.cBreathAmpTarget);

                if (st.ampGateSmooth <= 1.0e-6 && st.breathAmpSmooth <= 1.0e-6) {
                    st.glottalPhase = 0.0;
                    st.lfInitialized = false;
                    st.inReturnPhase = false;
                    continue;
                }

                const double effDt = st.cDt * st.cyclePitchMult;
                st.glottalPhase += effDt;
                bool wrapped = false;
                if (st.glottalPhase >= 1.0) {
                    st.glottalPhase -= std::floor(st.glottalPhase);
                    wrapped = true;
                }

                if (!st.lfInitialized || wrapped) {
                    const double breathyFactor = std::clamp((st.cRdEff - 0.70) / 2.0, 0.0, 1.0);
                    const double jitterScale = 0.0022 + 0.0024 * breathyFactor;
                    const double shimmerScale = 0.022 + 0.024 * breathyFactor;
                    st.latchLfCycle(st.cRdEff, st.cDt, jitterScale, shimmerScale);
                } else {
                    if (std::abs(effDt - st.cachedDt) > 1.0e-7 * std::max(1.0e-6, st.cachedDt)) {
                        st.updateLfStep(effDt);
                    }
                    if (!st.inReturnPhase) {
                        if (st.glottalPhase >= st.lfTe) {
                            st.inReturnPhase = true;
                            st.retExp = std::exp(-st.lfEps * (st.glottalPhase - st.lfTe));
                            st.aspSin = 0.0;
                        } else {
                            st.openExp *= st.openExpStep;
                            const double nc = st.openCos * st.openRotC - st.openSin * st.openRotS;
                            const double ns = st.openSin * st.openRotC + st.openCos * st.openRotS;
                            st.openCos = nc;
                            st.openSin = ns;
                            const double ac = st.aspCos * st.aspRotC - st.aspSin * st.aspRotS;
                            const double as = st.aspSin * st.aspRotC + st.aspCos * st.aspRotS;
                            st.aspCos = ac;
                            st.aspSin = as;
                        }
                    } else {
                        st.retExp *= st.retExpStep;
                    }
                }

                double rawPulse = 0.0;
                double klattWindow = 0.0;
                if (!st.inReturnPhase) {
                    rawPulse = st.lfE0 * st.openExp * st.openSin;
                    klattWindow = std::max(0.0, st.aspSin);
                } else {
                    rawPulse = -st.lfRetNorm * (st.retExp - st.lfRetEnd);
                    klattWindow = 0.0;
                }

                st.tiltLpState = flushDenormal(st.tiltLpAlpha * st.tiltLpState + (1.0 - st.tiltLpAlpha) * rawPulse);
                const double glotFlow = st.tiltLpState * (1.60 - cDirectEdgeMix) + rawPulse * cDirectEdgeMix;

                // Independent turbulent leakage through each glottis, including
                // unvoiced flow before adduction and as the folds separate.
                const double air = 0.19 * shapedBreathNoise
                                 + 0.44 * airNoiseScale * st.airRng.nextBipolar();
                const double singerBreath = air * (klattWindow * st.cAspGain + st.cPreBreath);
                const double sAmp = st.ampGateSmooth * st.cycleAmpMult
                                  * (1.0 + st.cSubglottal) * st.cVibAmpMod * drift;

                const double singerSig = glotFlow * forceScale * sAmp
                                       + singerBreath * st.breathAmpSmooth;

                const int ti = prof.tractIdx;
                tractGlotIn[ti] += singerSig;
                tractRdSum[ti]  += st.cRdEff;
                ++tractCount[ti];
            }
        } else {
            for (int s = 0; s < kNumSingers; ++s) {
                auto& st = singers[static_cast<size_t>(s)];
                st.glottalPhase = 0.0;
                st.lfInitialized = false;
                st.inReturnPhase = false;
                st.onsetEnv = 0.0;
                st.ampGateSmooth = 0.0;
                st.breathAmpSmooth = 0.0;
            }
        }
        (void)substepTimeSec;

        double radSum = 0.0;
        constexpr double kPerTractNorm = 0.56;
        for (int t = 0; t < kNumTracts; ++t) {
            auto& tr = tracts[static_cast<size_t>(t)];
            const double meanRd = (tractCount[t] > 0) ? (tractRdSum[t] / static_cast<double>(tractCount[t])) : cRdTarget;
            const double rdNorm = std::clamp((meanRd - kRdMin) / (kRdMax - kRdMin), 0.0, 1.0);
            const double rGlottis = 0.87 - 0.21 * rdNorm;
            const double in0 = tractGlotIn[t] * (0.76 * kPerTractNorm)
                             + extSub * (0.62 * (t == 0 ? 1.0 : 0.88))
                             + sympSub * 0.04;
            radSum += tr.processSample(in0, rGlottis);
        }

        double sig = dcOut.process(lipHp.processHighpass(radSum * 4.4));
        sig += chestF1.processBandpass(sig) * chestF1.k * (cChestGain - 1.0);
        sig += nasalCut.processBandpass(sig) * nasalCut.k * (cNasalCutGain - 1.0);
        sig += singerFormant.processBandpass(sig) * singerFormant.k * (cSingerGain - 1.0);
        sig = warmthLp.processLowpass(sig);
        return std::tanh(sig * 0.78) * 1.04;
    }

    [[nodiscard]] double process(double activeHz, double voiceEnv, double force, double tone,
                                 double damping, double clickEnv, double drift,
                                 double pinkNoise, double sympSignal,
                                 const ExpertParams& ex,
                                 double extExcite = 0.0) noexcept {
        if (!std::isfinite(activeHz))   activeHz   = 261.63;
        if (!std::isfinite(voiceEnv))   voiceEnv   = 0.0;
        if (!std::isfinite(force))      force      = 0.5;
        if (!std::isfinite(tone))       tone       = 0.5;
        if (!std::isfinite(damping))    damping    = 0.2;
        if (!std::isfinite(clickEnv))   clickEnv   = 0.0;
        if (!std::isfinite(drift))      drift      = 1.0;
        if (!std::isfinite(pinkNoise))  pinkNoise  = 0.0;
        if (!std::isfinite(sympSignal)) sympSignal = 0.0;
        if (!std::isfinite(extExcite))  extExcite  = 0.0;

        if (voiceEnv < 1.0e-5 && !vocalPerformer.isAnySingerActive()
            && std::abs(extExcite) < 1.0e-5
            && std::abs(sympSignal) < 1.0e-5 && activityEnv < 1.0e-6) {
            noteActive = false;
            noteTimeSec = 0.0;
            meanHz = 0.0;
            lastOut = 0.0;
            return 0.0;
        }

        const double hz = std::clamp(activeHz, 35.0, 0.30 * sampleRate);
        const double invSr = 1.0 / sampleRate;
        const double invKlSr = 1.0 / klSampleRate;

        if (voiceEnv > 1.0e-5) {
            if (!noteActive) {
                noteActive = true;
                noteTimeSec = 0.0;
                meanHz = hz;
                const int midiApprox = static_cast<int>(std::lround(69.0 + 12.0 * std::log2(hz / 440.0)));
                const double chordPhase = std::fmod(std::abs(static_cast<double>(midiApprox) * 0.61803398875), 1.0);
                for (int s = 0; s < kNumSingers; ++s) {
                    const auto& prof = kSingerProfiles[static_cast<size_t>(s)];
                    auto& st = singers[static_cast<size_t>(s)];
                    st.vibPhase = std::fmod(prof.vibInitPhase + chordPhase * 0.77, 1.0);
                    st.driftPhaseA = std::fmod(prof.vibInitPhase * 0.73 + chordPhase * 0.53, 1.0);
                    st.driftPhaseB = std::fmod(prof.vibInitPhase * 1.41 + chordPhase * 0.89, 1.0);
                    // Chord voices start from identical profiles. Split their
                    // turbulence and cycle streams without consuming motor RNG.
                    const auto salt = static_cast<uint64_t>(midiApprox) * 0x9E3779B97F4A7C15ULL;
                    st.airRng.seed((prof.rngSeed ^ 0xD1B54A32D192ED03ULL) + salt);
                    st.cycleRng.seed(prof.rngSeed + salt);
                    st.onsetEnv = 0.0;
                    st.glottalPhase = std::fmod(0.23 * static_cast<double>(s) + chordPhase * 0.31, 1.0);
                    st.lfInitialized = false;
                    st.inReturnPhase = false;
                }
                for (int t = 0; t < kNumTracts; ++t) {
                    const auto& tp = kTractProfiles[static_cast<size_t>(t)];
                    auto& tr = tracts[static_cast<size_t>(t)];
                    tr.driftPhaseV    = std::fmod(tp.initPhase + chordPhase * 0.67, 1.0);
                    tr.driftPhaseJaw  = std::fmod(tp.initPhase * 1.618 + chordPhase * 0.43, 1.0);
                    tr.driftPhaseTong = std::fmod(tp.initPhase * 2.236 + chordPhase * 0.83, 1.0);
                }
                coeffCountdown = 0;
            }
            noteTimeSec += invSr;
            if (meanHz <= 1.0 || std::abs(hz - meanHz) > 0.03 * meanHz) {
                meanHz = hz;
            } else {
                meanHz = meanHzAlpha * meanHz + (1.0 - meanHzAlpha) * hz;
            }
        } else {
            noteActive = false;
            noteTimeSec = 0.0;
        }

        // Control-rate update (~1.5 kHz sample-counted stride): VocalPerformer, KL geometry, vibrato & glottal coupling
        if (coeffCountdown <= 0) {
            coeffCountdown = ctrlStride;
            const double ctrlDtSec = static_cast<double>(ctrlStride) * invSr;

            auto finClamp = [](double x, double lo, double hi, double fb) noexcept {
                return std::isfinite(x) ? std::clamp(x, lo, hi) : fb;
            };
            const double shift = finClamp(ex.vocalShift, 0.60, 1.65, 1.0);
            const double nasalAmt = finClamp(ex.vocalNasal, 0.0, 1.0, 0.0);
            const double baseVowel01 = finClamp(ex.vocalVowel, 0.0, 1.0, 0.0);
            const double artBloom = std::clamp((noteTimeSec - 0.06) / 0.42, 0.0, 1.0);

            const double envEff = std::clamp(voiceEnv, 0.0, 1.0);
            const double drive = std::clamp(0.56 * force + 0.44 * tone, 0.0, 1.0);
            cDriveNorm = drive;
            const double envDrive = drive * (0.45 + 0.55 * envEff);
            const double pitchNorm = std::clamp(std::log2(hz / 220.0), -1.0, 1.8);
            const double pitchRdShift = 0.22 * std::max(0.0, pitchNorm) - 0.05 * std::max(0.0, -pitchNorm);
            cRdTarget = std::clamp(2.60 * std::exp(-1.90 * envDrive) + pitchRdShift, kRdMin, kRdMax);

            const double baseTiltFc = std::clamp(
                hz * (0.42 + 1.35 * drive) + 210.0 + 2250.0 * drive * drive,
                160.0, std::min(3000.0, 0.36 * klSampleRate));
            cDirectEdgeMix = 0.08 + 0.85 * drive * drive;

            const double baseAnchorHz = (meanHz > 1.0) ? (0.24 * hz + 0.76 * meanHz) : hz;
            const double reedNoiseClamped = finClamp(ex.reedNoise, 0.0, 0.55, 0.0);
            const double safeVibDepth = finClamp(ex.vibDepthCents, 0.0, 100.0, 6.57);
            const double safeHumanize = finClamp(ex.humanize, 0.0, 1.0, 0.0);

            // Step 4-singer independent choral performer (staggered onset & release, breathing, vowel arcs, consonants)
            const auto& perf = vocalPerformer.update(
                ctrlDtSec, baseAnchorHz, voiceEnv, force, clickEnv,
                reedNoiseClamped, safeVibDepth, safeHumanize);

            for (int t = 0; t < kNumTracts; ++t) {
                const auto& tp = kTractProfiles[static_cast<size_t>(t)];
                auto& tr = tracts[static_cast<size_t>(t)];
                tr.driftPhaseV += tp.driftRateV * ctrlDtSec;
                if (tr.driftPhaseV >= 1.0) tr.driftPhaseV -= 1.0;
                tr.driftPhaseJaw += tp.driftRateJaw * ctrlDtSec;
                if (tr.driftPhaseJaw >= 1.0) tr.driftPhaseJaw -= 1.0;
                tr.driftPhaseTong += tp.driftRateTong * ctrlDtSec;
                if (tr.driftPhaseTong >= 1.0) tr.driftPhaseTong -= 1.0;
                tr.updateGeometry(baseVowel01, shift, damping, nasalAmt, klSampleRate, tp, artBloom,
                                  perf.tractVowelOffset[static_cast<size_t>(t)],
                                  perf.tractJawMod[static_cast<size_t>(t)],
                                  perf.tractTongueMod[static_cast<size_t>(t)],
                                  perf.tractNasalBump[static_cast<size_t>(t)]);
            }

            const double voiceAmp = std::sqrt(envEff);
            for (int s = 0; s < kNumSingers; ++s) {
                const auto& prof = kSingerProfiles[static_cast<size_t>(s)];
                auto& st = singers[static_cast<size_t>(s)];
                const auto& sp = perf.singers[static_cast<size_t>(s)];
                const auto& pst = vocalPerformer.singers[static_cast<size_t>(s)];

                const double sFc = std::clamp(baseTiltFc * prof.tiltScale, 160.0, 0.38 * klSampleRate);
                st.tiltLpAlpha = std::exp(-kTwoPi * sFc / klSampleRate);

                st.cSubglottal = sp.subglottalFluct;
                st.cVibAmpMod = sp.vibAmpMod;
                st.onsetEnv = pst.onsetEnv;

                const double singerHz = std::clamp(baseAnchorHz * (1.0 + sp.pitchOffsetCents * 0.00057762265),
                                                   35.0, 0.30 * klSampleRate);
                st.cDt = singerHz * invKlSr;

                const double sRdRaw = cRdTarget + sp.rdOffset;
                // Anti-aliasing R_ap floor evaluated at klSampleRate (>= 88.2 kHz)!
                const double rApMin = std::max(0.005, 0.8 * st.cDt);
                const double rdMinAA = std::clamp((100.0 * rApMin + 1.0) / 4.8, kRdMin, kRdMax);
                st.cRdEff = std::clamp(sRdRaw, rdMinAA, kRdMax);

                const double breathyAmt = std::clamp((st.cRdEff - 0.80) / 1.90, 0.0, 1.0);
                st.cAspGain = sp.aspGain + 0.068 * breathyAmt * prof.breathScale
                                         * pst.onsetEnv * pst.breathDuckEnv;
                st.cPreBreath = sp.preBreath;
                st.cAmpGateTarget = sp.ampGate;
                // During an intake, only phonation ducks. Air continues to flow.
                st.cBreathAmpTarget = sp.releasing ? sp.ampGate
                    : (vocalPerformer.gateActive ? voiceAmp : 0.0);
            }

            lipHp.setParams(std::clamp(44.0 + 20.0 * shift, 38.0, 100.0), 0.707, klSampleRate);

            const double fChest = std::clamp(hz * 1.05, 130.0, std::min(620.0, 0.35 * klSampleRate));
            chestF1.setParams(fChest, 1.25, klSampleRate);
            cChestGain = dbToLinear(1.2 * (1.0 - 0.50 * nasalAmt));

            const double honkHz = std::clamp(1820.0 * shift, 1200.0, 0.38 * klSampleRate);
            nasalCut.setParams(honkHz, 0.95, klSampleRate);
            const double cutDb = -1.6 * (1.0 - 1.15 * nasalAmt) * (1.0 - 0.30 * drive);
            cNasalCutGain = dbToLinear(std::clamp(cutDb, -4.0, 1.5));

            const double sfHz = std::clamp(2850.0 * std::sqrt(shift), 2200.0, 0.40 * klSampleRate);
            singerFormant.setParams(sfHz, 2.4, klSampleRate);
            const double sfDb = std::clamp((drive - 0.20) * 7.0, 0.0, 4.0) * (1.0 - 0.55 * nasalAmt);
            cSingerGain = dbToLinear(sfDb);

            const double warmFc = std::clamp(2100.0 + 4800.0 * drive * drive + 500.0 * std::max(0.0, pitchNorm),
                                             1300.0, 0.42 * klSampleRate);
            warmthLp.setParams(warmFc, 0.62, klSampleRate);
        }
        --coeffCountdown;

        double out = 0.0;
        if (klOversample == 2) {
            double ext0 = 0.0, ext1 = 0.0;
            double symp0 = 0.0, symp1 = 0.0;
            extInterp.process(extExcite, ext0, ext1);
            sympInterp.process(sympSignal, symp0, symp1);
            const double t0 = std::max(0.0, noteTimeSec - invKlSr);
            const double y0 = processSubstep(voiceEnv, force, drift, pinkNoise, ext0, symp0, t0);
            const double y1 = processSubstep(voiceEnv, force, drift, pinkNoise, ext1, symp1, noteTimeSec);
            out = outDecim.process(y0, y1);
        } else {
            out = processSubstep(voiceEnv, force, drift, pinkNoise, extExcite, sympSignal, noteTimeSec);
        }

        const double inEnergy = std::abs(extExcite) + std::abs(sympSignal) + voiceEnv;
        activityEnv = std::max({ std::abs(out), inEnergy, flushDenormal(activityEnv * activityDecay) });
        lastOut = out;
        return out;
    }
};

} // namespace chimerax::dsp
