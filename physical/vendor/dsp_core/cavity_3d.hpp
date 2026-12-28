#pragma once
#include "cubic_delay.hpp"
#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "zdf_svf.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace chimerax::dsp {

// ============================================================================
// Lightweight Power-of-Two Linear-Interpolation Delay Ring (float storage)
//   - Pre-allocated once in prepare(); O(1) logical reset() (audio-thread safe)
//   - Strictly passive (|H(e^jw)| <= 1.0 for all fractional delays t in [0, 1])
//   - Ultra-lean cache footprint for the 30-link 6-Node SDN inter-wall mesh
// ============================================================================
struct LinearDelayLine {
    std::vector<float> buffer;
    uint32_t mask = 0;
    uint32_t writeIdx = 0;
    uint32_t validSamples = 0;

    void prepare(uint32_t maxDelaySamples) {
        uint32_t size = 16;
        const uint32_t needed = maxDelaySamples + 4u;
        while (size < needed) {
            size <<= 1;
        }
        buffer.assign(size, 0.0f);
        mask = size - 1u;
        writeIdx = 0;
        validSamples = 0;
    }

    void reset() noexcept {
        writeIdx = 0;
        validSamples = 0;
    }

    inline void write(double x) noexcept {
        if (validSamples <= mask) ++validSamples;
        buffer[writeIdx] = static_cast<float>(flushDenormal(x));
        writeIdx = (writeIdx + 1u) & mask;
    }

    [[nodiscard]] inline double read(double delaySamples) const noexcept {
        const double maxD = static_cast<double>(mask - 2u);
        const double clamped = std::clamp(delaySamples, 1.0, maxD);
        const uint32_t dInt = static_cast<uint32_t>(clamped);
        const double frac = clamped - static_cast<double>(dInt);
        if (dInt >= validSamples) return 0.0;

        const uint32_t idx0 = (writeIdx - 1u - dInt) & mask;
        const uint32_t idx1 = (idx0 - 1u) & mask;
        const double y0 = static_cast<double>(buffer[idx0]);
        const double y1 = (dInt + 1u < validSamples) ? static_cast<double>(buffer[idx1]) : 0.0;
        return y0 + frac * (y1 - y0);
    }

    [[nodiscard]] inline double readPrecomputed(uint32_t dInt, double frac) const noexcept {
        if (dInt >= validSamples) return 0.0;
        const uint32_t idx0 = (writeIdx - 1u - dInt) & mask;
        const uint32_t idx1 = (idx0 - 1u) & mask;
        const double y0 = static_cast<double>(buffer[idx0]);
        const double y1 = (dInt + 1u < validSamples) ? static_cast<double>(buffer[idx1]) : 0.0;
        return y0 + frac * (y1 - y0);
    }

    [[nodiscard]] inline double readInt(uint32_t dInt) const noexcept {
        if (dInt >= validSamples) return 0.0;
        return static_cast<double>(buffer[(writeIdx - 1u - dInt) & mask]);
    }
};

// ============================================================================
// 2-DOF Coupled A0 (Helmholtz Air) + T(1,1) (Top-Plate) State-Space Oscillator
//   - Exact Cytomic/Zavalishin TPT trapezoidal integration: unconditionally
//     A-stable and strictly passive for all sr, frequencies, Q > 0, |kappa| < 1
//   - Wood mode (kappa > 0): authentic A0/T(1,1) eigenmode split, bridge
//     anti-resonance notch, and 180-deg phase inversion across Helmholtz freq
//   - Glass/Stone mode (kappa = 0, airDrive = 1): reduces identically to two
//     independent ZdfSvf bandpass modes with zero discontinuity across morphs
// ============================================================================
struct CoupledBody2Dof {
    double sPp = 0.0, sQp = 0.0; // Top-plate velocity & normalized displacement
    double sPa = 0.0, sQa = 0.0; // Helmholtz air velocity & normalized displacement

    double gp = 0.01, ga = 0.01;
    double kp = 0.40, ka = 0.40;
    double kappa = 0.0;
    double dp = 1.0, da = 1.0;
    double cCross = 0.0, invDet = 1.0;

    void reset() noexcept {
        sPp = sQp = sPa = sQa = 0.0;
    }

    void setParams(double fAirHz, double qAir, double fPlateHz, double qPlate,
                   double couplingKappa, double sr) noexcept {
        const double safeSr = std::max(sr, 8000.0);
        const double fa = std::clamp(fAirHz, 40.0, 0.42 * safeSr);
        const double fp = std::clamp(fPlateHz, 40.0, 0.42 * safeSr);
        ga = std::tan(kPi * fa / safeSr);
        gp = std::tan(kPi * fp / safeSr);
        ka = 1.0 / std::max(qAir, 0.25);
        kp = 1.0 / std::max(qPlate, 0.25);
        kappa = std::clamp(couplingKappa, 0.0, 0.72);
        dp = 1.0 + gp * (gp + kp);
        da = 1.0 + ga * (ga + ka);
        cCross = kappa * gp * ga;
        invDet = 1.0 / std::max(1.0e-12, dp * da - cCross * cCross);
    }

    inline void process(double fPlate, double fAir, double& yAir, double& yPlate) noexcept {
        const double rp = sPp + gp * (fPlate - sQp - kappa * sQa);
        const double ra = sPa + ga * (fAir   - sQa - kappa * sQp);
        const double pp = (da * rp - cCross * ra) * invDet;
        const double pa = (dp * ra - cCross * rp) * invDet;
        const double qp = sQp + gp * pp;
        const double qa = sQa + ga * pa;

        sPp = flushDenormal(2.0 * pp - sPp);
        sQp = flushDenormal(2.0 * qp - sQp);
        sPa = flushDenormal(2.0 * pa - sPa);
        sQa = flushDenormal(2.0 * qa - sQa);

        yAir   = pa * ka;
        yPlate = pp * kp;
    }
};

// ============================================================================
// Unified Global Stereo 48-Tap Filtered Velvet-Noise SFIR (VN-SFIR)
//   - Deterministic sparse +/-1 tap sequences (0 multiplies in convolution!)
//   - Partitioned into 3 spectral bands (16 taps/band, exact zero DC sum)
//   - SR-invariant tap positions precomputed from ms times in setOperatingRate()
//   - Dual role:
//       (1) >700 Hz Torres/Strad/Steinway diffuse soundboard radiation
//       (2) Lush velvet input diffuser feeding the 6-Node SDN wall nodes
// ============================================================================
struct VelvetBodyDiffuser {
    static constexpr int kTaps = 48;
    static constexpr int kBandTaps = 16;

    // Deterministic Optimal Velvet-Noise (OVN) tap times in ms (3 bands x 16 taps)
    // Band 0: 0.4..6.4 ms (early specular), Band 1: 2.2..13.4 ms (mid diffuse), Band 2: 5.8..21.8 ms (late diffuse)
    static constexpr std::array<double, kTaps> kTapMsL = {
        // Band 0 (16 taps)
         0.43,  0.81,  1.19,  1.62,  1.97,  2.36,  2.78,  3.14,
         3.55,  3.91,  4.33,  4.72,  5.09,  5.51,  5.88,  6.29,
        // Band 1 (16 taps)
         2.24,  2.98,  3.67,  4.41,  5.13,  5.82,  6.56,  7.21,
         7.96,  8.63,  9.37, 10.04, 10.79, 11.48, 12.19, 12.94,
        // Band 2 (16 taps)
         5.87,  6.91,  7.83,  8.92,  9.88, 10.95, 11.89, 12.97,
        13.91, 14.96, 15.88, 16.93, 17.95, 18.89, 19.94, 21.08
    };
    static constexpr std::array<double, kTaps> kTapMsR = {
        // Band 0 (16 taps, decorrelated R timing)
         0.51,  0.89,  1.28,  1.69,  2.08,  2.47,  2.85,  3.26,
         3.63,  4.04,  4.45,  4.84,  5.23,  5.62,  6.01,  6.38,
        // Band 1 (16 taps)
         2.41,  3.12,  3.83,  4.58,  5.29,  5.99,  6.72,  7.43,
         8.11,  8.84,  9.52, 10.26, 10.97, 11.69, 12.41, 13.16,
        // Band 2 (16 taps)
         6.12,  7.18,  8.15,  9.21, 10.19, 11.24, 12.22, 13.28,
        14.25, 15.31, 16.24, 17.32, 18.29, 19.34, 20.38, 21.47
    };

    // Exact zero-sum +/-1 polarities per 16-tap band (8 pos, 8 neg -> zero DC offset)
    static constexpr std::array<int8_t, kTaps> kSignL = {
        +1, -1, +1, +1, -1, -1, +1, -1, -1, +1, -1, +1, +1, -1, -1, +1,
        -1, +1, +1, -1, +1, -1, -1, +1, +1, -1, +1, -1, -1, +1, +1, -1,
        +1, +1, -1, -1, +1, -1, +1, -1, -1, +1, +1, -1, -1, +1, -1, +1
    };
    static constexpr std::array<int8_t, kTaps> kSignR = {
        -1, +1, -1, +1, +1, -1, -1, +1, +1, -1, +1, -1, -1, +1, +1, -1,
        +1, -1, +1, +1, -1, +1, -1, -1, -1, +1, -1, +1, +1, -1, -1, +1,
        -1, +1, +1, -1, -1, +1, -1, +1, +1, -1, -1, +1, +1, -1, +1, -1
    };

    LinearDelayLine bufL, bufR;
    std::array<uint32_t, kTaps> offL{};
    std::array<uint32_t, kTaps> offR{};

    // Gentle 1-pole band-coloring states (SR-invariant coefficients)
    double hp700A = 0.1, lp3500A = 0.4, lp1800A = 0.25;
    double hpB0L = 0.0, hpB0R = 0.0;
    double lpB1L = 0.0, lpB1R = 0.0;
    double lpB2L = 0.0, lpB2R = 0.0;
    double radHpL = 0.0, radHpR = 0.0;

    void prepare(double maxSr) {
        const uint32_t maxSamples = static_cast<uint32_t>(std::ceil(0.026 * std::max(maxSr, 8000.0))) + 16u;
        bufL.prepare(maxSamples);
        bufR.prepare(maxSamples);
        setOperatingRate(maxSr);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        const double safeSr = std::max(sr, 8000.0);
        const uint32_t maxOff = (bufL.mask > 2u) ? (bufL.mask - 2u) : 1u;
        for (int i = 0; i < kTaps; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const uint32_t sL = static_cast<uint32_t>(std::lround(kTapMsL[idx] * 0.001 * safeSr));
            const uint32_t sR = static_cast<uint32_t>(std::lround(kTapMsR[idx] * 0.001 * safeSr));
            offL[idx] = std::clamp(sL, 1u, maxOff);
            offR[idx] = std::clamp(sR, 1u, maxOff);
        }
        hp700A  = 1.0 - std::exp(-kTwoPi * std::min(700.0,  0.42 * safeSr) / safeSr);
        lp3500A = 1.0 - std::exp(-kTwoPi * std::min(3500.0, 0.42 * safeSr) / safeSr);
        lp1800A = 1.0 - std::exp(-kTwoPi * std::min(1800.0, 0.42 * safeSr) / safeSr);
    }

    void reset() noexcept {
        std::fill(bufL.buffer.begin(), bufL.buffer.end(), 0.0f);
        std::fill(bufR.buffer.begin(), bufR.buffer.end(), 0.0f);
        bufL.reset();
        bufR.reset();
        hpB0L = hpB0R = 0.0;
        lpB1L = lpB1R = 0.0;
        lpB2L = lpB2R = 0.0;
        radHpL = radHpR = 0.0;
    }

    // Single pass: computes BOTH full-band velvet diffuser (diffL/R) and >700 Hz wood radiation (woodL/R)
    inline void process(double inL, double inR,
                        double& diffL, double& diffR,
                        double& woodL, double& woodR) noexcept {
        bufL.write(inL);
        bufR.write(inR);

        // 0-multiply sparse +/-1 convolution across the 3 spectral bands (16 taps each)
        float b0Lf = 0.0f, b0Rf = 0.0f;
        float b1Lf = 0.0f, b1Rf = 0.0f;
        float b2Lf = 0.0f, b2Rf = 0.0f;
        const uint32_t wBaseL = bufL.writeIdx - 1u;
        const uint32_t wBaseR = bufR.writeIdx - 1u;
        const uint32_t mL = bufL.mask;
        const uint32_t mR = bufR.mask;
        const float* pL = bufL.buffer.data();
        const float* pR = bufR.buffer.data();

        for (int i = 0; i < 16; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const float xL = pL[(wBaseL - offL[idx]) & mL];
            const float xR = pR[(wBaseR - offR[idx]) & mR];
            b0Lf += (kSignL[idx] > 0) ? xL : -xL;
            b0Rf += (kSignR[idx] > 0) ? xR : -xR;
        }
        for (int i = 16; i < 32; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const float xL = pL[(wBaseL - offL[idx]) & mL];
            const float xR = pR[(wBaseR - offR[idx]) & mR];
            b1Lf += (kSignL[idx] > 0) ? xL : -xL;
            b1Rf += (kSignR[idx] > 0) ? xR : -xR;
        }
        for (int i = 32; i < 48; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const float xL = pL[(wBaseL - offL[idx]) & mL];
            const float xR = pR[(wBaseR - offR[idx]) & mR];
            b2Lf += (kSignL[idx] > 0) ? xL : -xL;
            b2Rf += (kSignR[idx] > 0) ? xR : -xR;
        }

        // Normalize each 16-tap band by 1/sqrt(16) = 0.25 (unit RMS gain)
        const double b0L = static_cast<double>(b0Lf) * 0.25;
        const double b0R = static_cast<double>(b0Rf) * 0.25;
        const double b1L = static_cast<double>(b1Lf) * 0.25;
        const double b1R = static_cast<double>(b1Rf) * 0.25;
        const double b2L = static_cast<double>(b2Lf) * 0.25;
        const double b2R = static_cast<double>(b2Rf) * 0.25;

        // Gentle 1-pole band spectral coloring (early bright, mid warm, late soft tail)
        hpB0L = flushDenormal(hpB0L + hp700A * (b0L - hpB0L));
        hpB0R = flushDenormal(hpB0R + hp700A * (b0R - hpB0R));
        const double col0L = b0L - 0.55 * hpB0L;
        const double col0R = b0R - 0.55 * hpB0R;

        lpB1L = flushDenormal(lpB1L + lp3500A * (b1L - lpB1L));
        lpB1R = flushDenormal(lpB1R + lp3500A * (b1R - lpB1R));

        lpB2L = flushDenormal(lpB2L + lp1800A * (b2L - lpB2L));
        lpB2R = flushDenormal(lpB2R + lp1800A * (b2R - lpB2R));

        // Full-band velvet diffuser output for SDN wall injection
        diffL = 0.42 * col0L + 0.36 * lpB1L + 0.24 * lpB2L;
        diffR = 0.42 * col0R + 0.36 * lpB1R + 0.24 * lpB2R;

        // >700 Hz Torres/Strad/Steinway diffuse soundboard radiation
        const double rawRadL = 0.38 * col0L + 0.44 * lpB1L + 0.26 * lpB2L;
        const double rawRadR = 0.38 * col0R + 0.44 * lpB1R + 0.26 * lpB2R;
        radHpL = flushDenormal(radHpL + hp700A * (rawRadL - radHpL));
        radHpR = flushDenormal(radHpR + hp700A * (rawRadR - radHpR));
        woodL = rawRadL - radHpL;
        woodR = rawRadR - radHpR;
    }
};

// ============================================================================
// Microphone Perspective & Instrument-Level Passive 24-Mode Body Architecture
//   - Separates collocated mechanical bridge admittance (v_bridge = sum b_i * q_i')
//     from non-collocated mic-position-dependent acoustic radiation (p_mic = sum c_i(pos) * q_i')
//   - Exact bilinear-prewarped TPT state-space modal oscillators:
//       * Strictly passive discrete Lyapunov energy E_i[n] = 0.5*w_i*(sV^2 + sX^2)
//         with E_i[n] - E_i[n-1] = -2*w_i*g_i*k_i*v_i^2 <= 0 at zero input
//       * Exact discrete pole radius r_i = exp(-pi*f_i/(Q_i*sr)) < 1 across 44.1..192 kHz
//       * Zero FLOPs & zero stale state when inactive (InstrumentBodyType::None)
// ============================================================================
enum class MicPosition : int {
    Bridge   = 0, // Close bridge/piezo-adjacent: strong bridge-hill & direct transient, minimal room
    Body     = 1, // Default close studio body/soundhole (~35 cm): neutral transparent baseline
    Player   = 2, // Player ear position (~50 cm above): near-field warmth, gentler forward HF beam
    Audience = 3, // Concert audience seat (~4 m): forward-radiated modes, air absorption, richer ER/SDN
    Room     = 4  // Far-field room stereo pair (~9 m): diffuse ambient room dominance, soft HF air
};

enum class InstrumentBodyType : int {
    None           = 0, // Inactive: 0 FLOPs, bit-exact backward compatibility
    Violin         = 1, // 24-mode Cremonese violin (A0, CBR, B1-, A1, B1+, mid corpus, Bridge Hill)
    Cello          = 2, // 24-mode Cremonese cello (A0 ~66 Hz, CBR, B1-/+, warm cello bridge hill)
    AcousticGuitar = 3, // 24-mode Torres/dreadnought guitar (A0 ~98 Hz, T(1,1), Back, T(2,1), bracing)
    Harp           = 4, // 24-mode concert harp soundbox + tapered spruce soundboard
    DrumShell      = 5  // 24-mode wooden drum shell & interior cavity modes
};

struct PassiveModalBody24 {
    static constexpr int kModes = 24;

    struct ModeSpec {
        double freqHz;      // Eigenfrequency f_i (Hz)
        double qFactor;     // Modal Q_i = 1 / (2 * zeta_i)
        double bBridge;     // Collocated mechanical bridge coupling b_i (> 0, MicPosition-invariant!)
        double cOmni;       // Omnidirectional monopole/body radiation coupling
        double cBridgeRad;  // Near-bridge / directional radiation coupling
        double stereoPan;   // Natural modal stereo azimuth in [-0.65, +0.65]
        int8_t radSign;     // Non-collocated radiation phase polarity (+1 / -1)
    };

    // 1. Violin (Stradivarius/Guarneri acoustics: A0=275, non-radiating CBR=405, B1-=465, A1=490, B1+=535, Bridge Hill 2.1-3.3 kHz)
    static constexpr std::array<ModeSpec, kModes> kViolinModes = {{
        {  275.0, 14.0, 0.44, 1.08, 0.14,  0.00, +1 }, // A0 Helmholtz air (strong omni rad)
        {  405.0, 24.0, 0.72, 0.08, 0.14, -0.12, -1 }, // CBR C-bout (strong bridge Y, weak rad!)
        {  465.0, 22.0, 0.78, 0.86, 0.34, +0.16, +1 }, // B1- corpus bending
        {  492.0, 18.0, 0.38, 0.56, 0.18, -0.08, -1 }, // A1 internal air
        {  538.0, 20.0, 0.88, 1.12, 0.46, +0.10, +1 }, // B1+ main breathing mode
        {  685.0, 22.0, 0.52, 0.48, 0.36, -0.24, -1 },
        {  795.0, 24.0, 0.46, 0.42, 0.40, +0.26, +1 },
        {  920.0, 25.0, 0.54, 0.45, 0.48, -0.28, +1 },
        { 1060.0, 24.0, 0.48, 0.38, 0.52, +0.30, -1 },
        { 1190.0, 26.0, 0.44, 0.34, 0.56, -0.32, +1 },
        { 1340.0, 24.0, 0.50, 0.36, 0.62, +0.34, -1 },
        { 1510.0, 22.0, 0.46, 0.30, 0.64, -0.36, +1 },
        { 1680.0, 22.0, 0.52, 0.28, 0.70, +0.35, -1 },
        { 1840.0, 20.0, 0.56, 0.26, 0.76, -0.38, +1 },
        { 2120.0, 18.0, 0.74, 0.22, 0.94, +0.40, +1 }, // Bridge Hill band
        { 2360.0, 17.0, 0.82, 0.20, 1.04, -0.42, -1 },
        { 2580.0, 16.0, 0.86, 0.18, 1.08, +0.44, +1 },
        { 2810.0, 16.0, 0.80, 0.16, 1.02, -0.40, -1 },
        { 3050.0, 17.0, 0.72, 0.14, 0.92, +0.46, +1 },
        { 3320.0, 18.0, 0.64, 0.12, 0.84, -0.44, -1 },
        { 3750.0, 19.0, 0.48, 0.10, 0.72, +0.48, +1 }, // Upper soundpost / wood air
        { 4280.0, 20.0, 0.42, 0.08, 0.64, -0.50, -1 },
        { 4920.0, 20.0, 0.34, 0.06, 0.54, +0.45, +1 },
        { 5650.0, 22.0, 0.28, 0.05, 0.44, -0.42, -1 }
    }};

    // 2. Cello (A0=66, CBR=118, B1-=142, A1=162, B1+=176, warm wooden bridge hill 980-1740 Hz)
    static constexpr std::array<ModeSpec, kModes> kCelloModes = {{
        {   66.0, 13.0, 0.46, 1.12, 0.12,  0.00, +1 }, // A0
        {  118.0, 22.0, 0.70, 0.10, 0.14, -0.10, -1 }, // CBR (weak rad, strong bridge Y)
        {  142.0, 20.0, 0.76, 0.88, 0.32, +0.14, +1 }, // B1-
        {  162.0, 17.0, 0.40, 0.58, 0.18, -0.08, -1 }, // A1
        {  176.0, 19.0, 0.90, 1.15, 0.44, +0.12, +1 }, // B1+
        {  235.0, 21.0, 0.56, 0.58, 0.34, -0.20, -1 },
        {  290.0, 22.0, 0.52, 0.52, 0.38, +0.22, +1 },
        {  352.0, 23.0, 0.54, 0.48, 0.42, -0.26, +1 },
        {  418.0, 22.0, 0.50, 0.44, 0.46, +0.28, -1 },
        {  495.0, 24.0, 0.46, 0.40, 0.50, -0.30, +1 },
        {  575.0, 23.0, 0.48, 0.36, 0.54, +0.32, -1 },
        {  665.0, 22.0, 0.52, 0.34, 0.58, -0.34, +1 },
        {  760.0, 21.0, 0.54, 0.30, 0.62, +0.36, -1 },
        {  865.0, 20.0, 0.58, 0.28, 0.68, -0.36, +1 },
        {  985.0, 18.0, 0.72, 0.24, 0.82, +0.38, +1 }, // Cello Bridge Hill
        { 1120.0, 17.0, 0.78, 0.22, 0.90, -0.40, -1 },
        { 1265.0, 16.0, 0.80, 0.20, 0.92, +0.42, +1 },
        { 1410.0, 17.0, 0.72, 0.18, 0.84, -0.40, -1 },
        { 1570.0, 18.0, 0.62, 0.15, 0.74, +0.44, +1 },
        { 1740.0, 19.0, 0.54, 0.13, 0.66, -0.42, -1 },
        { 2050.0, 20.0, 0.42, 0.10, 0.52, +0.45, +1 },
        { 2480.0, 21.0, 0.34, 0.08, 0.42, -0.46, -1 },
        { 2980.0, 22.0, 0.26, 0.06, 0.34, +0.44, +1 },
        { 3580.0, 22.0, 0.20, 0.05, 0.26, -0.40, -1 }
    }};

    // 3. Acoustic Guitar (Torres/Martin: A0=98, T(1,1)=196, Back=248, T(2,1)=345, T(1,2)=428, soundboard bracing)
    static constexpr std::array<ModeSpec, kModes> kGuitarModes = {{
        {   98.0, 15.0, 0.52, 1.15, 0.16,  0.00, +1 }, // A0 soundhole Helmholtz
        {  196.0, 18.0, 0.92, 1.18, 0.48, +0.08, +1 }, // T(1,1) main top monopole
        {  248.0, 20.0, 0.58, 0.62, 0.24, -0.14, -1 }, // Back plate coupling
        {  345.0, 24.0, 0.68, 0.32, 0.56, +0.26, -1 }, // T(2,1) cross-dipole
        {  428.0, 22.0, 0.62, 0.46, 0.52, -0.22, +1 }, // T(1,2) longitudinal dipole
        {  515.0, 24.0, 0.54, 0.48, 0.48, +0.28, +1 },
        {  612.0, 25.0, 0.48, 0.42, 0.52, -0.30, -1 },
        {  725.0, 24.0, 0.52, 0.40, 0.56, +0.32, +1 },
        {  845.0, 24.0, 0.46, 0.36, 0.60, -0.34, -1 },
        {  980.0, 23.0, 0.50, 0.34, 0.64, +0.35, +1 },
        { 1120.0, 22.0, 0.48, 0.30, 0.66, -0.36, -1 },
        { 1275.0, 22.0, 0.46, 0.28, 0.68, +0.38, +1 },
        { 1430.0, 21.0, 0.44, 0.25, 0.70, -0.38, -1 },
        { 1560.0, 21.0, 0.48, 0.24, 0.72, +0.40, +1 },
        { 1690.0, 20.0, 0.52, 0.22, 0.76, -0.40, -1 },
        { 1920.0, 20.0, 0.50, 0.20, 0.78, +0.42, +1 },
        { 2180.0, 19.0, 0.48, 0.18, 0.80, -0.42, -1 },
        { 2480.0, 19.0, 0.46, 0.16, 0.78, +0.44, +1 },
        { 2820.0, 19.0, 0.42, 0.14, 0.74, -0.44, -1 },
        { 3190.0, 20.0, 0.38, 0.12, 0.68, +0.46, +1 },
        { 3580.0, 20.0, 0.34, 0.10, 0.62, -0.46, -1 },
        { 3980.0, 21.0, 0.30, 0.08, 0.56, +0.44, +1 },
        { 4350.0, 21.0, 0.26, 0.07, 0.48, -0.42, -1 },
        { 4720.0, 22.0, 0.22, 0.06, 0.42, +0.40, -1 }
    }};

    // 4. Concert Harp (deep tapered spruce soundboard + warm soundbox air cavities)
    static constexpr std::array<ModeSpec, kModes> kHarpModes = {{
        {   74.0, 16.0, 0.56, 1.14, 0.14,  0.00, +1 }, // A0 soundbox air
        {  138.0, 18.0, 0.62, 1.02, 0.24, -0.10, +1 }, // A1 air / lower board
        {  164.0, 20.0, 0.84, 1.08, 0.38, +0.12, -1 }, // Main board fundamental
        {  212.0, 19.0, 0.68, 0.88, 0.34, -0.16, +1 }, // A2 soundbox
        {  248.0, 22.0, 0.72, 0.82, 0.42, +0.18, -1 },
        {  318.0, 24.0, 0.64, 0.72, 0.46, -0.22, +1 },
        {  392.0, 25.0, 0.60, 0.64, 0.48, +0.24, -1 },
        {  475.0, 26.0, 0.56, 0.58, 0.50, -0.26, +1 },
        {  568.0, 26.0, 0.52, 0.52, 0.52, +0.28, -1 },
        {  672.0, 25.0, 0.50, 0.46, 0.54, -0.30, +1 },
        {  790.0, 25.0, 0.48, 0.42, 0.56, +0.32, -1 },
        {  920.0, 24.0, 0.46, 0.38, 0.58, -0.34, +1 },
        { 1065.0, 24.0, 0.44, 0.34, 0.60, +0.34, -1 },
        { 1230.0, 23.0, 0.42, 0.30, 0.60, -0.36, +1 },
        { 1410.0, 23.0, 0.40, 0.28, 0.62, +0.38, -1 },
        { 1610.0, 22.0, 0.38, 0.24, 0.62, -0.38, +1 },
        { 1840.0, 22.0, 0.36, 0.22, 0.60, +0.40, -1 },
        { 2110.0, 21.0, 0.34, 0.19, 0.58, -0.40, +1 },
        { 2420.0, 21.0, 0.32, 0.17, 0.56, +0.42, -1 },
        { 2790.0, 21.0, 0.30, 0.15, 0.52, -0.42, +1 },
        { 3210.0, 22.0, 0.26, 0.12, 0.48, +0.44, -1 },
        { 3690.0, 22.0, 0.24, 0.10, 0.44, -0.44, +1 },
        { 4240.0, 22.0, 0.20, 0.08, 0.38, +0.42, -1 },
        { 4880.0, 23.0, 0.18, 0.07, 0.34, -0.40, +1 }
    }};

    // 5. Drum Shell (wooden Conga/Timpani/Taiko cavity air + shell ovaling/hoop modes)
    static constexpr std::array<ModeSpec, kModes> kDrumShellModes = {{
        {  112.0, 11.0, 0.64, 1.12, 0.22,  0.00, +1 }, // Primary shell air cavity
        {  185.0, 13.0, 0.72, 0.88, 0.34, -0.10, -1 }, // Shell n=2 ovaling
        {  238.0, 12.0, 0.58, 0.94, 0.28, +0.12, +1 }, // 2nd air column mode
        {  298.0, 14.0, 0.62, 0.66, 0.42, -0.18, -1 },
        {  372.0, 13.0, 0.54, 0.72, 0.38, +0.20, +1 },
        {  435.0, 15.0, 0.56, 0.54, 0.48, -0.24, -1 },
        {  515.0, 14.0, 0.52, 0.58, 0.46, +0.26, +1 },
        {  585.0, 16.0, 0.50, 0.46, 0.52, -0.28, -1 },
        {  745.0, 16.0, 0.48, 0.40, 0.56, +0.30, +1 },
        {  915.0, 16.0, 0.46, 0.36, 0.58, -0.32, -1 },
        { 1110.0, 17.0, 0.44, 0.32, 0.60, +0.34, +1 },
        { 1320.0, 17.0, 0.42, 0.28, 0.62, -0.34, -1 },
        { 1560.0, 17.0, 0.40, 0.24, 0.64, +0.36, +1 },
        { 1820.0, 18.0, 0.38, 0.22, 0.64, -0.36, -1 },
        { 2110.0, 18.0, 0.36, 0.19, 0.62, +0.38, +1 },
        { 2430.0, 18.0, 0.34, 0.17, 0.60, -0.38, -1 },
        { 2780.0, 19.0, 0.32, 0.15, 0.58, +0.40, +1 },
        { 3160.0, 19.0, 0.30, 0.13, 0.54, -0.40, -1 },
        { 3580.0, 19.0, 0.28, 0.11, 0.50, +0.42, +1 },
        { 4040.0, 20.0, 0.25, 0.10, 0.46, -0.42, -1 },
        { 4520.0, 20.0, 0.22, 0.08, 0.42, +0.40, +1 },
        { 5050.0, 20.0, 0.20, 0.07, 0.38, -0.40, -1 },
        { 5620.0, 21.0, 0.18, 0.06, 0.34, +0.38, +1 },
        { 6240.0, 21.0, 0.16, 0.05, 0.30, -0.36, -1 }
    }};

    // Contiguous cache-friendly SoA modal states & precomputed coefficients (3 cache lines each)
    std::array<double, kModes> sV{};      // TPT velocity integrator state
    std::array<double, kModes> sX{};      // TPT displacement integrator state
    std::array<double, kModes> cG{};      // tan(pi * f_i / sr)
    std::array<double, kModes> cInvDen{}; // 1 / (1 + g * (g + k))
    std::array<double, kModes> cBDrive{}; // Collocated bridge drive gain (strictly positive!)
    std::array<double, kModes> cBRead{};  // Collocated bridge admittance readout b_i (MicPosition-invariant!)
    std::array<double, kModes> cRadL{};   // Mic-position-dependent left acoustic radiation gain c_{i,L}
    std::array<double, kModes> cRadR{};   // Mic-position-dependent right acoustic radiation gain c_{i,R}
    std::array<double, kModes> cPoleR{};  // Exact discrete pole radius r_i < 1
    std::array<double, kModes> cFreqHz{}; // Active modal eigenfrequency f_i

    InstrumentBodyType cachedType = InstrumentBodyType::None;
    double cachedSr = -1.0;
    double cachedSizeScale = -1.0;
    double cachedQScale = -1.0;
    double cachedPersp = -1.0;
    double cachedStereo = -1.0;

    [[nodiscard]] static const std::array<ModeSpec, kModes>& getTable(InstrumentBodyType type) noexcept {
        switch (type) {
            case InstrumentBodyType::Violin:         return kViolinModes;
            case InstrumentBodyType::Cello:          return kCelloModes;
            case InstrumentBodyType::AcousticGuitar: return kGuitarModes;
            case InstrumentBodyType::Harp:           return kHarpModes;
            case InstrumentBodyType::DrumShell:      return kDrumShellModes;
            case InstrumentBodyType::None:
            default:                                 return kViolinModes;
        }
    }

    static void evalRadWeights(double persp01, double& wOmni, double& wBridgeRad,
                               double& hfAirCutHz, double& panScale, double& panBias) noexcept {
        // 5 physical anchors: 0.00=Bridge, 0.25=Body, 0.50=Player, 0.75=Audience, 1.00=Room
        static constexpr double kOmni[5]   = { 0.36, 1.00, 1.28, 1.12, 0.90 };
        static constexpr double kBridge[5] = { 1.58, 0.85, 0.52, 0.68, 0.40 };
        static constexpr double kAirHz[5]  = { 18000.0, 10500.0, 4800.0, 3500.0, 2300.0 };
        static constexpr double kPanSc[5]  = { 0.42, 1.00, 0.82, 1.18, 1.32 };
        static constexpr double kPanBi[5]  = { 0.00, 0.00, -0.14, 0.00, 0.00 };

        const double u = std::clamp(persp01, 0.0, 1.0) * 4.0;
        const int idx = std::min(static_cast<int>(u), 3);
        const double frac = u - static_cast<double>(idx);
        wOmni      = kOmni[idx]   + (kOmni[idx + 1]   - kOmni[idx])   * frac;
        wBridgeRad = kBridge[idx] + (kBridge[idx + 1] - kBridge[idx]) * frac;
        hfAirCutHz = kAirHz[idx]  * std::pow(kAirHz[idx + 1] / kAirHz[idx], frac);
        panScale   = kPanSc[idx]  + (kPanSc[idx + 1]  - kPanSc[idx])  * frac;
        panBias    = kPanBi[idx]  + (kPanBi[idx + 1]  - kPanBi[idx])  * frac;
    }

    void resetStates() noexcept {
        sV.fill(0.0);
        sX.fill(0.0);
    }

    void invalidateCoeffs() noexcept {
        cachedSr = -1.0;
        cachedPersp = -1.0;
    }

    void updateRadiationOnly(InstrumentBodyType type, double persp01, double stereo) noexcept {
        if (type == InstrumentBodyType::None) return;
        const auto& tbl = getTable(type);
        double wOmni = 1.0, wBridgeRad = 0.85, hfAirCutHz = 10500.0, panScale = 1.0, panBias = 0.0;
        evalRadWeights(persp01, wOmni, wBridgeRad, hfAirCutHz, panScale, panBias);
        const double invAir = 1.0 / std::max(500.0, hfAirCutHz);
        const double st = std::clamp(stereo, 0.0, 1.0);

        for (int i = 0; i < kModes; ++i) {
            const size_t idx = static_cast<size_t>(i);
            if (cPoleR[idx] <= 0.0) {
                cRadL[idx] = 0.0;
                cRadR[idx] = 0.0;
                continue;
            }
            const auto& sp = tbl[idx];
            const double fRatio = cFreqHz[idx] * invAir;
            const double hfAtten = 1.0 / std::sqrt(1.0 + fRatio * fRatio);
            const double cMag = (wOmni * sp.cOmni + wBridgeRad * sp.cBridgeRad * hfAtten)
                              * static_cast<double>(sp.radSign);
            const double pan = std::clamp((sp.stereoPan * panScale + panBias) * st, -0.88, 0.88);
            const double ang = (pan + 1.0) * 0.25 * kPi;
            cRadL[idx] = cMag * std::cos(ang) * 1.4142135623730951;
            cRadR[idx] = cMag * std::sin(ang) * 1.4142135623730951;
        }
        cachedPersp = persp01;
        cachedStereo = stereo;
    }

    void updateCoeffs(InstrumentBodyType type, double sr, double sizeScale,
                      double qScale, double persp01, double stereo) noexcept {
        if (type == InstrumentBodyType::None) return;
        const bool mechDirty = (type != cachedType)
                            || (std::abs(sr - cachedSr) > 1.0)
                            || (std::abs(sizeScale - cachedSizeScale) > 1.0e-5)
                            || (std::abs(qScale - cachedQScale) > 1.0e-5);
        const bool radDirty = mechDirty
                           || (std::abs(persp01 - cachedPersp) > 1.0e-5)
                           || (std::abs(stereo - cachedStereo) > 1.0e-5);
        if (!radDirty) return;

        if (mechDirty) {
            const bool sameType = (type == cachedType && cachedSr > 0.0);
            if (!sameType) {
                resetStates();
            }
            const double safeSr = std::max(sr, 8000.0);
            const double safeSize = std::clamp(sizeScale, 0.60, 1.50);
            const double safeQ = std::clamp(qScale, 0.25, 3.5);
            const auto& tbl = getTable(type);
            constexpr double kModalNorm = 0.26;

            for (int i = 0; i < kModes; ++i) {
                const size_t idx = static_cast<size_t>(i);
                const double oldW = (sameType && cG[idx] > 1.0e-12 && cBDrive[idx] > 1.0e-12)
                                  ? (cBRead[idx] / (2.0 * cG[idx] * cBDrive[idx])) : 0.0;
                const auto& sp = tbl[idx];
                const double f = sp.freqHz * safeSize;
                if (f >= 0.44 * safeSr || f < 25.0) {
                    cG[idx] = 0.0;
                    cInvDen[idx] = 0.0;
                    cBDrive[idx] = 0.0;
                    cBRead[idx] = 0.0;
                    cPoleR[idx] = 0.0;
                    cFreqHz[idx] = 0.0;
                    sV[idx] = 0.0;
                    sX[idx] = 0.0;
                    continue;
                }
                const double q = std::clamp(sp.qFactor * safeQ, 2.0, 120.0);
                const double g = std::tan(kPi * f / safeSr);
                // Exact SR-invariant discrete pole radius r < 1 matching continuous decay exp(-pi*f/(Q*sr))
                const double r = std::exp(-kPi * f / (q * safeSr));
                const double r2 = r * r;
                const double k = ((1.0 + g * g) / std::max(1.0e-9, g)) * ((1.0 - r2) / (1.0 + r2));
                const double invDen = 1.0 / (1.0 + g * (g + k));

                const double newBDrive = k * sp.bBridge * kModalNorm; // Strictly positive, SR-invariant peak velocity
                const double newBRead  = sp.bBridge;                  // Collocated b_i (> 0), MicPosition-invariant!
                const double newW = (g > 1.0e-12 && newBDrive > 1.0e-12)
                                  ? (newBRead / (2.0 * g * newBDrive)) : 0.0;

                // Energy-conserving modal state transport: preserves Lyapunov energy E_i = 0.5*W_i*(sV^2 + sX^2)
                // identically across live Q / size / SR updates -> strictly passive port work sum(F*v_bridge) >= 0!
                if (sameType && oldW > 0.0 && newW > 0.0) {
                    const double scale = std::sqrt(oldW / newW);
                    sV[idx] = flushDenormal(sV[idx] * scale);
                    sX[idx] = flushDenormal(sX[idx] * scale);
                } else {
                    sV[idx] = 0.0;
                    sX[idx] = 0.0;
                }

                cG[idx] = g;
                cInvDen[idx] = invDen;
                cBDrive[idx] = newBDrive;
                cBRead[idx] = newBRead;
                cPoleR[idx] = r;
                cFreqHz[idx] = f;
            }
            cachedType = type;
            cachedSr = sr;
            cachedSizeScale = sizeScale;
            cachedQScale = qScale;
        }
        updateRadiationOnly(type, persp01, stereo);
    }

    // Single-pass passive 24-mode update: returns BOTH collocated bridge velocity vBridge
    // (MicPosition-invariant!) AND non-collocated mic-position-dependent stereo radiation radL/radR.
    inline void process(double fBridge, double& outVBridge, double& outRadL, double& outRadR) noexcept {
        const double safeF = std::isfinite(fBridge) ? fBridge : 0.0;
        double vSum = 0.0;
        double rL = 0.0;
        double rR = 0.0;
        for (int i = 0; i < kModes; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const double g = cG[idx];
            const double u = safeF * cBDrive[idx];
            const double v = (sV[idx] + g * (u - sX[idx])) * cInvDen[idx];
            const double x = sX[idx] + g * v;
            sV[idx] = flushDenormal(2.0 * v - sV[idx]);
            sX[idx] = flushDenormal(2.0 * x - sX[idx]);
            vSum += cBRead[idx] * v;
            rL   += cRadL[idx]  * v;
            rR   += cRadR[idx]  * v;
        }
        outVBridge = vSum;
        outRadL = rL;
        outRadR = rR;
    }

    // Exact passive quadratic Lyapunov energy (strictly non-increasing at zero input!)
    [[nodiscard]] double computeLyapunovEnergy() const noexcept {
        double e = 0.0;
        for (int i = 0; i < kModes; ++i) {
            const size_t idx = static_cast<size_t>(i);
            if (cG[idx] > 1.0e-12 && cBDrive[idx] > 1.0e-12) {
                const double w = cBRead[idx] / (2.0 * cG[idx] * cBDrive[idx]);
                e += 0.5 * w * (sV[idx] * sV[idx] + sX[idx] * sX[idx]);
            }
        }
        return e;
    }
};

// ============================================================================
// Pure 3D Physical Acoustic BODY & 6-Node Scattering Delay Network (SDN)
//   - True 6-Node SDN (De Sena et al., IEEE TASLP 2015):
//       Left, Right, Floor, Ceiling, Front, Back walls of 3D box (W, H, D)
//       Exact 1st-order ISM geometry + 30 linear-interp inter-wall links
//       Exact O(K) Householder scattering S = (2/5)*1*1^T - I + +/-3% jitter
//       Jot-calibrated per-link HF absorption shelf + 18 Hz passive DC blocker
//   - Unified Global Stereo 48-Tap Filtered Velvet-Noise SFIR (0 multiplies)
//   - 2-DOF Coupled A0/T(1,1) Top-Plate + Helmholtz Oscillator in Wood range
//     (smoothly uncouples to independent modes across Glass / Stone / Vocal)
//   - Movable 3D Binaural Virtual Mic (ITD + ILD + Proximity)
// ============================================================================
struct Cavity3D {
    using MicPosition = chimerax::dsp::MicPosition;
    using InstrumentBodyType = chimerax::dsp::InstrumentBodyType;

    static constexpr int kNumWalls = 6;
    static constexpr int kNumLinks = 30; // 6 * 5 directional inter-wall paths
    static constexpr int kModalBodyModes = 8; // Pitch-independent acoustic wood IIR modal bank (long-lived narrow resonances!)
    static constexpr int kInstBodyModes = PassiveModalBody24::kModes; // 24-mode passive instrument body (bridge Y vs radiation)
    static constexpr int kSympModes = 24;     // 12 pitch classes x 2 octaves (C3..B4) passive sympathetic string bank
    static constexpr double kSpeedOfSound = 343.0;

    double sampleRate = 48000.0;

    // Direct-mic & 1st-order ISM Early-Reflection source buffers (exact fractional cubic read)
    CubicDelayLine erDelayL, erDelayR;
    ZdfSvf erAirLpL, erAirLpR;
    ZdfSvf erMudHpL, erMudHpR;

    // Unified 48-tap stereo Filtered Velvet-Noise SFIR (luthier radiation + SDN input diffuser)
    VelvetBodyDiffuser velvet;

    // True 6-Node SDN buffers (lightweight float delay rings + lossless 1st-order Thiran allpass inter-wall frac delay!)
    LinearDelayLine sdnSrcL, sdnSrcR;                       // Velvet-diffused source -> 6 walls
    std::array<LinearDelayLine, kNumWalls> wallToMic{};     // 6 wall nodes -> stereo binaural mic
    std::array<LinearDelayLine, kNumLinks> interWall{};     // 30 directional inter-wall propagation links
    std::array<double, kNumLinks> linkApState{};            // Per-link lossless 1st-order Thiran allpass state
    std::array<double, kNumLinks> linkLpState{};            // Per-link 1st-order TPT HF shelf state
    std::array<double, kNumLinks> linkDcX{};                // Per-link passive 18 Hz DC blocker xPrev
    std::array<double, kNumLinks> linkDcY{};                // Per-link passive 18 Hz DC blocker yPrev

    // Slew-limited per-sample active delays (|dD/dn| <= 0.25 -> strictly positive read velocity, zero reversal!)
    double sDirectDelayL = 24.0, sDirectDelayR = 24.0;
    std::array<double, kNumWalls> tSrcWallDelay{};
    std::array<double, kNumWalls> tWallMicDelayL{};
    std::array<double, kNumWalls> tWallMicDelayR{};
    std::array<double, kNumWalls> tErDelayL{};
    std::array<double, kNumWalls> tErDelayR{};
    std::array<double, kNumLinks> tLinkDelaySamp{};

    // Cached 8-sample stride SDN geometry, binaural panning & Jot per-link absorption (0.000e+00 invariance!)
    std::array<double, kNumWalls> cSrcWallDelay{};
    std::array<double, kNumWalls> cSrcWallGain{};
    std::array<double, kNumWalls> cWallMicDelayL{};
    std::array<double, kNumWalls> cWallMicDelayR{};
    std::array<double, kNumWalls> cErDelayL{};
    std::array<double, kNumWalls> cErDelayR{};
    std::array<double, kNumWalls> cErAtten{};
    std::array<double, kNumWalls> cWallPanCos{};
    std::array<double, kNumWalls> cWallPanSin{};
    std::array<double, kNumWalls> cWallSrcWL{};
    std::array<double, kNumWalls> cWallSrcWR{};

    std::array<double, kNumLinks> cLinkDelaySamp{};
    std::array<uint32_t, kNumLinks> cLinkDelayInt{};
    std::array<double, kNumLinks> cLinkDelayFrac{};
    std::array<uint32_t, kNumLinks> cLinkApInt{};
    std::array<double, kNumLinks> cLinkApCoeff{};
    std::array<double, kNumLinks> cLinkGdc{};
    std::array<double, kNumLinks> cLinkHfRatio{};
    double cWallShelfA = 0.5;
    double cDcPoleR = 0.998;
    double cDcGain = 0.999;
    int coeffCountdown = 0;
    int sdnGeomCountdown = 0;

    // Active-branch state trackers (reset frozen branch state cleanly on disable transitions!)
    bool delaysInitialized = false;
    bool prevBypassed = false;
    bool prevDirectEnabled = true;
    bool prevBodyEnabled = true;
    bool prevWoodModalActive = false;
    bool prevChoirActive = false;
    bool prevErEnabled = true;
    bool prevMeshEnabled = true;
    bool prevSympActive = false;
    bool prevClarityEqEnabled = true;
    bool prevInstBodyActive = false;
    bool prevProxActive = false;

    static inline double slewDelay(double cur, double target, double maxStep = 0.25) noexcept {
        const double diff = target - cur;
        if (diff > maxStep) return cur + maxStep;
        if (diff < -maxStep) return cur - maxStep;
        return target;
    }

    inline void updateLinkDelayCoeffs(size_t li, double dSamp) noexcept {
        cLinkDelaySamp[li] = dSamp;
        // Inter-wall links read before writing (1-sample implicit delay), so subtract 1 from the
        // read offset so actual propagation delay matches dSamp and its Jot absorption.
        const double readOffset = std::max(1.5, dSamp - 1.0);
        const uint32_t dInt = static_cast<uint32_t>(readOffset);
        cLinkDelayInt[li] = dInt;
        cLinkDelayFrac[li] = readOffset - static_cast<double>(dInt);
        // Strictly lossless 1st-order Thiran allpass fractional delay: mu in [0.5, 1.5) -> a in (-0.20, +0.3333]
        // Zero HF linear-interpolation attenuation across all frequencies and sample rates!
        const uint32_t apInt = static_cast<uint32_t>(std::max(0.0, std::floor(readOffset - 0.5)));
        const double mu = std::clamp(readOffset - static_cast<double>(apInt), 0.5, 1.5);
        cLinkApInt[li] = apInt;
        cLinkApCoeff[li] = (1.0 - mu) / (1.0 + mu);
    }

    // Precomputed incoming link index table: kInLink[k][p] = linkIdx(j, k) for peer slot p of wall k
    static constexpr std::array<std::array<uint8_t, 5>, kNumWalls> kInLink = {{
        {  5, 10, 15, 20, 25 }, // k = 0 (from j = 1, 2, 3, 4, 5)
        {  0, 11, 16, 21, 26 }, // k = 1 (from j = 0, 2, 3, 4, 5)
        {  1,  6, 17, 22, 27 }, // k = 2 (from j = 0, 1, 3, 4, 5)
        {  2,  7, 12, 23, 28 }, // k = 3 (from j = 0, 1, 2, 4, 5)
        {  3,  8, 13, 18, 29 }, // k = 4 (from j = 0, 1, 2, 3, 5)
        {  4,  9, 14, 19, 24 }  // k = 5 (from j = 0, 1, 2, 3, 4)
    }};
    bool erCoeffsValid = false;
    bool bodyCoeffsValid = false;
    bool choirCoeffsValid = false;
    bool eqCoeffsValid = false;
    bool modalBankValid = false;
    bool sympBankValid = false;

    // 8-mode pitch-independent acoustic wood modal IIR bank (complements 10.7 ms 512-tap FIR with long narrow modes!)
    static constexpr std::array<double, kModalBodyModes> kWoodModalBaseHz = {
        96.0, 188.0, 274.0, 402.0, 615.0, 1085.0, 2340.0, 3960.0
    };
    static constexpr std::array<double, kModalBodyModes> kWoodModalBaseT60 = {
        0.135, 0.105, 0.088, 0.072, 0.056, 0.042, 0.028, 0.020
    };
    static constexpr std::array<double, kModalBodyModes> kWoodModalWeight = {
        0.58, 0.62, 0.44, 0.40, 0.34, 0.30, 0.36, 0.28
    };
    static constexpr std::array<double, kModalBodyModes> kWoodModalPan = {
        0.00, -0.14, +0.18, -0.24, +0.28, -0.32, +0.34, -0.30
    };
    std::array<double, kModalBodyModes> modalRe{};
    std::array<double, kModalBodyModes> modalIm{};
    std::array<double, kModalBodyModes> cModalCos{};
    std::array<double, kModalBodyModes> cModalSin{};
    std::array<double, kModalBodyModes> cModalRad{};
    std::array<double, kModalBodyModes> cModalDrive{};
    double cModalKeySize = -1.0, cModalKeyQ = -1.0, cModalKeyW = -1.0, cModalKeyH = -1.0;

    // 24-mode passive sympathetic string resonator bank (12 pitch classes C3..B3 & C4..B4)
    // Narrow high-Q modes reject off-pitch energy and accumulate lush harmonic sympathetic resonance on arpeggios/chords!
    static constexpr std::array<double, kSympModes> kSympHz = {
        130.8128, 138.5913, 146.8324, 155.5635, 164.8138, 174.6141,
        184.9972, 195.9977, 207.6523, 220.0000, 233.0819, 246.9417,
        261.6256, 277.1826, 293.6648, 311.1270, 329.6276, 349.2282,
        369.9944, 391.9954, 415.3047, 440.0000, 466.1638, 493.8833
    };
    std::array<double, kSympModes> sympRe{};
    std::array<double, kSympModes> sympIm{};
    std::array<double, kSympModes> cSympCos{};
    std::array<double, kSympModes> cSympSin{};
    std::array<double, kSympModes> cSympRad{};
    std::array<double, kSympModes> cSympDrive{};
    std::array<double, kSympModes> cSympPanL{};
    std::array<double, kSympModes> cSympPanR{};
    double cSympKeyDecay = -1.0;
    double cSympKeyStereo = -1.0;
    bool cSympKeyDamped = false;

    // Optional Phase 2 sympathetic bank hooks (backward-compatible; default inactive)
    double sympBankOverrideMix = -1.0; // <0 = auto from woodAmt/commutedBodyMix, 0..1 explicit override
    bool sympBankDamped = false;       // true = deliberate harpist hand-damping / palm mute

    void setSympatheticBankMix(double mixOverride) noexcept {
        sympBankOverrideMix = std::clamp(mixOverride, 0.0, 1.0);
    }
    void clearSympatheticBankMix() noexcept {
        sympBankOverrideMix = -1.0;
    }
    void setSympatheticDamp(bool damped) noexcept {
        if (sympBankDamped != damped) {
            sympBankDamped = damped;
            sympBankValid = false;
        }
    }

    // Project 4: Mechanical Bridge Impedance vs Acoustic Radiation + MicPosition
    PassiveModalBody24 instBody{};
    InstrumentBodyType instrumentBodyType = InstrumentBodyType::None;
    double instBodyMix = 0.65;
    MicPosition micPosition = MicPosition::Body;
    double targetMicPersp = 0.25; // 0.00=Bridge, 0.25=Body (neutral), 0.50=Player, 0.75=Audience, 1.00=Room
    OnePoleSmoother smMicPersp;

    // Near-field proximity 1-pole TPT low-shelf (~180 Hz, bypassed at neutral Body=0.25!)
    double proxShelfA = 0.02;
    double proxLpL = 0.0;
    double proxLpR = 0.0;

    // Separated mechanical bridge velocity vs acoustic radiation telemetry/feedback readouts
    double lastBridgeMobility = 0.0;
    double lastInstRadL = 0.0;
    double lastInstRadR = 0.0;

    void setMicPosition(MicPosition pos) noexcept {
        micPosition = pos;
        const int idx = std::clamp(static_cast<int>(pos), 0, 4);
        targetMicPersp = static_cast<double>(idx) * 0.25;
        if (!delaysInitialized) {
            smMicPersp.snap(targetMicPersp);
        } else {
            smMicPersp.setTarget(targetMicPersp);
        }
    }

    void setMicPerspective(double perspective01) noexcept {
        const double safePersp = std::isfinite(perspective01) ? perspective01 : 0.25;
        targetMicPersp = std::clamp(safePersp, 0.0, 1.0);
        const int nearest = std::clamp(static_cast<int>(std::lround(targetMicPersp * 4.0)), 0, 4);
        micPosition = static_cast<MicPosition>(nearest);
        if (!delaysInitialized) {
            smMicPersp.snap(targetMicPersp);
        } else {
            smMicPersp.setTarget(targetMicPersp);
        }
    }

    [[nodiscard]] MicPosition getMicPosition() const noexcept { return micPosition; }
    [[nodiscard]] double getMicPerspective() const noexcept { return targetMicPersp; }

    void setInstrumentBodyType(InstrumentBodyType type, double mix = 0.65) noexcept {
        if (instrumentBodyType != type) {
            instrumentBodyType = type;
            instBody.resetStates();
            instBody.invalidateCoeffs();
            if (type == InstrumentBodyType::None) {
                lastBridgeMobility = 0.0;
                lastInstRadL = 0.0;
                lastInstRadR = 0.0;
                prevInstBodyActive = false;
            }
        }
        const double safeMix = std::isfinite(mix) ? mix : 0.65;
        instBodyMix = std::clamp(safeMix, 0.0, 1.5);
    }

    void clearInstrumentBodyType() noexcept {
        setInstrumentBodyType(InstrumentBodyType::None, 0.65);
    }

    [[nodiscard]] InstrumentBodyType getInstrumentBodyType() const noexcept { return instrumentBodyType; }

    // Mechanical bridge admittance velocity feedback v_bridge = sum(b_i * q_i') — strictly passive & MicPosition-invariant!
    [[nodiscard]] double getBridgeMobilityFeedback() const noexcept { return lastBridgeMobility; }
    [[nodiscard]] double getLastBodyRadiationL() const noexcept { return lastInstRadL; }
    [[nodiscard]] double getLastBodyRadiationR() const noexcept { return lastInstRadR; }

    // Helper: evaluate continuous MicPosition perspective modifiers (exact 1.0 / 0.0 dB neutral at Body=0.25!)
    static void evalPerspectiveProfile(double persp01, double& dirMult, double& erMult,
                                       double& sdnMult, double& airCutMult,
                                       double& proxDb, double& bodyRadMult) noexcept {
        static constexpr double kDir[5]  = { 1.18, 1.00, 0.92, 0.66, 0.40 };
        static constexpr double kEr[5]   = { 0.30, 1.00, 1.16, 1.58, 1.95 };
        static constexpr double kSdn[5]  = { 0.22, 1.00, 0.95, 1.70, 2.40 };
        static constexpr double kAir[5]  = { 1.32, 1.00, 0.78, 0.60, 0.45 };
        static constexpr double kProx[5] = { -1.6, 0.00, +2.2, -1.8, -3.0 };
        static constexpr double kBRad[5] = { 0.88, 1.00, 1.08, 0.96, 0.80 };

        const double u = std::clamp(persp01, 0.0, 1.0) * 4.0;
        const int idx = std::min(static_cast<int>(u), 3);
        const double frac = u - static_cast<double>(idx);
        dirMult     = kDir[idx]  + (kDir[idx + 1]  - kDir[idx])  * frac;
        erMult      = kEr[idx]   + (kEr[idx + 1]   - kEr[idx])   * frac;
        sdnMult     = kSdn[idx]  + (kSdn[idx + 1]  - kSdn[idx])  * frac;
        airCutMult  = kAir[idx]  + (kAir[idx + 1]  - kAir[idx])  * frac;
        proxDb      = kProx[idx] + (kProx[idx + 1] - kProx[idx]) * frac;
        bodyRadMult = kBRad[idx] + (kBRad[idx + 1] - kBRad[idx]) * frac;
    }

    // Coupled 2-DOF A0/T(1,1) oscillator (replaces modes 0 & 1) + upper body modes 2 & 3
    CoupledBody2Dof coupledBodyL{};
    CoupledBody2Dof coupledBodyR{};
    std::array<ZdfSvf, 2> upperModesL{};
    std::array<ZdfSvf, 2> upperModesR{};

    // Singing 3-formant Vocal Tract cavity (active when wallMaterial -> Vocal)
    std::array<ZdfSvf, 3> choirL{}, choirR{};

    // Studio clarity polish (gentle low-mid de-mud + true monotonic Cytomic TPT high-shelf)
    ZdfSvf airShelfL, airShelfR;
    ZdfSvf lowMidCutL, lowMidCutR;

    // Direct-path proximity & air filters
    ZdfSvf directAirLpL, directAirLpR;
    ZdfSvf directMudHpL, directMudHpR;

    OnePoleSmoother smSize, smW, smH, smD, smMaterial, smFeedback, smMicX, smMicY, smStereo;
    OnePoleSmoother smDirectMix, smErMix;
    OnePoleSmoother smSpace, smPitchHz;

    // Deterministic +/-3% node tangent jitter & inter-wall path jitter (prevents opposite-wall flutter echoes!)
    static constexpr std::array<double, kNumWalls> kNodeJitterU = {
        +0.027, -0.023, +0.019, -0.029, +0.021, -0.026
    };
    static constexpr std::array<double, kNumWalls> kNodeJitterV = {
        -0.021, +0.028, -0.025, +0.017, -0.029, +0.024
    };
    static constexpr std::array<double, kNumLinks> kLinkJitter = {
        +0.028, -0.019, +0.014, -0.027, +0.009,
        -0.024, +0.029, -0.013, +0.022, -0.017,
        +0.018, -0.026, +0.025, -0.011, +0.021,
        -0.029, +0.016, -0.022, +0.027, -0.008,
        +0.023, -0.015, +0.026, -0.028, +0.012,
        -0.018, +0.024, -0.025, +0.015, -0.021
    };

    bool modeInitialized = false;
    bool pitchInitialized = false;

    void prepare(double sr) {
        sampleRate = std::max(sr, 8000.0);
        const uint32_t maxEr = static_cast<uint32_t>(std::ceil(0.24 * sampleRate)) + 64u;
        erDelayL.prepare(maxEr);
        erDelayR.prepare(maxEr);

        velvet.prepare(sampleRate);

        const uint32_t maxWallSamp = static_cast<uint32_t>(std::ceil(0.12 * sampleRate)) + 32u;
        sdnSrcL.prepare(maxWallSamp);
        sdnSrcR.prepare(maxWallSamp);
        for (int k = 0; k < kNumWalls; ++k) {
            wallToMic[static_cast<size_t>(k)].prepare(maxWallSamp);
        }

        const uint32_t maxLinkSamp = static_cast<uint32_t>(std::ceil(0.14 * sampleRate)) + 32u;
        for (int i = 0; i < kNumLinks; ++i) {
            const size_t idx = static_cast<size_t>(i);
            interWall[idx].prepare(maxLinkSamp);
        }
        cDcPoleR = std::exp(-kTwoPi * std::clamp(18.0, 0.05, 0.25 * sampleRate) / sampleRate);
        cDcGain = 0.5 * (1.0 + cDcPoleR);

        airShelfL.setHighShelf(3800.0, 0.7071067811865476, 1.24, sampleRate);
        airShelfR.copyCoeffsFrom(airShelfL);
        lowMidCutL.setParams(280.0, 0.90, sampleRate);
        lowMidCutR.copyCoeffsFrom(lowMidCutL);

        smSpace.prepare(sampleRate, 0.025);
        smPitchHz.prepare(sampleRate, 0.055, 220.0);
        smSize.prepare(sampleRate, 0.025, 0.45);
        smW.prepare(sampleRate, 0.025, 0.60);
        smH.prepare(sampleRate, 0.025, 0.45);
        smD.prepare(sampleRate, 0.025, 0.55);
        smMaterial.prepare(sampleRate, 0.020, 0.25);
        smFeedback.prepare(sampleRate, 0.020, 0.45);
        smMicX.prepare(sampleRate, 0.012, 0.50);
        smMicY.prepare(sampleRate, 0.012, 0.60);
        smStereo.prepare(sampleRate, 0.015, 0.75);
        smDirectMix.prepare(sampleRate, 0.012, 1.0);
        smErMix.prepare(sampleRate, 0.012, 0.55);
        smMicPersp.prepare(sampleRate, 0.015, targetMicPersp);
        const double gProx = std::tan(kPi * std::min(180.0, 0.40 * sampleRate) / sampleRate);
        proxShelfA = gProx / (1.0 + gProx);
        instBody.invalidateCoeffs();
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = std::max(sr, 8000.0);
        velvet.setOperatingRate(sampleRate);
        cDcPoleR = std::exp(-kTwoPi * std::clamp(18.0, 0.05, 0.25 * sampleRate) / sampleRate);
        cDcGain = 0.5 * (1.0 + cDcPoleR);
        airShelfL.setHighShelf(3800.0, 0.7071067811865476, 1.24, sampleRate);
        airShelfR.copyCoeffsFrom(airShelfL);
        lowMidCutL.setParams(280.0, 0.90, sampleRate);
        lowMidCutR.copyCoeffsFrom(lowMidCutL);
        smSpace.setTimeConstant(sampleRate, 0.025);
        smPitchHz.setTimeConstant(sampleRate, 0.055);
        smSize.setTimeConstant(sampleRate, 0.025);
        smW.setTimeConstant(sampleRate, 0.025);
        smH.setTimeConstant(sampleRate, 0.025);
        smD.setTimeConstant(sampleRate, 0.025);
        smMaterial.setTimeConstant(sampleRate, 0.020);
        smFeedback.setTimeConstant(sampleRate, 0.020);
        smMicX.setTimeConstant(sampleRate, 0.012);
        smMicY.setTimeConstant(sampleRate, 0.012);
        smStereo.setTimeConstant(sampleRate, 0.015);
        smDirectMix.setTimeConstant(sampleRate, 0.012);
        smErMix.setTimeConstant(sampleRate, 0.012);
        smMicPersp.setTimeConstant(sampleRate, 0.015);
        const double gProx = std::tan(kPi * std::min(180.0, 0.40 * sampleRate) / sampleRate);
        proxShelfA = gProx / (1.0 + gProx);
        instBody.invalidateCoeffs();
        coeffCountdown = 0;
        sdnGeomCountdown = 0;
        erCoeffsValid = false;
        bodyCoeffsValid = false;
        choirCoeffsValid = false;
        eqCoeffsValid = false;
        modalBankValid = false;
        sympBankValid = false;
        cModalKeySize = -1.0;
        cSympKeyDecay = -1.0;
        cSympKeyStereo = -1.0;
        cSympKeyDamped = false;
        delaysInitialized = false;
    }

    void snapSmoothers(double size, double w, double h, double d,
                       double mat, double fb, double micX, double micY, double stereo) noexcept {
        smSize.snap(size);
        smW.snap(w);
        smH.snap(h);
        smD.snap(d);
        smMaterial.snap(mat);
        smFeedback.snap(fb);
        smMicX.snap(micX);
        smMicY.snap(micY);
        smStereo.snap(stereo);
    }

    // Clears all delay lines and filter states (used on live OS switch without resetting smoothers)
    void clearDelayState() noexcept {
        erDelayL.reset(); erDelayR.reset();
        erAirLpL.reset(); erAirLpR.reset();
        erMudHpL.reset(); erMudHpR.reset();
        directAirLpL.reset(); directAirLpR.reset();
        directMudHpL.reset(); directMudHpR.reset();
        airShelfL.reset(); airShelfR.reset();
        lowMidCutL.reset(); lowMidCutR.reset();
        velvet.reset();
        sdnSrcL.reset(); sdnSrcR.reset();
        for (int k = 0; k < kNumWalls; ++k) {
            wallToMic[static_cast<size_t>(k)].reset();
        }
        for (int i = 0; i < kNumLinks; ++i) {
            const size_t idx = static_cast<size_t>(i);
            interWall[idx].reset();
            linkApState[idx] = 0.0;
            linkLpState[idx] = 0.0;
            linkDcX[idx] = 0.0;
            linkDcY[idx] = 0.0;
        }
        coupledBodyL.reset();
        coupledBodyR.reset();
        for (int i = 0; i < 2; ++i) {
            upperModesL[static_cast<size_t>(i)].reset();
            upperModesR[static_cast<size_t>(i)].reset();
        }
        for (int i = 0; i < 3; ++i) {
            choirL[static_cast<size_t>(i)].reset();
            choirR[static_cast<size_t>(i)].reset();
        }
        modalRe.fill(0.0);
        modalIm.fill(0.0);
        cModalCos.fill(1.0);
        cModalSin.fill(0.0);
        cModalRad.fill(0.95);
        cModalDrive.fill(0.0);
        sympRe.fill(0.0);
        sympIm.fill(0.0);
        cSympCos.fill(1.0);
        cSympSin.fill(0.0);
        cSympRad.fill(0.99);
        cSympDrive.fill(0.0);
        cSympPanL.fill(0.70710678);
        cSympPanR.fill(0.70710678);
        cModalKeySize = -1.0;
        cSympKeyDecay = -1.0;
        cSympKeyStereo = -1.0;
        cSympKeyDamped = false;
        sDirectDelayL = 24.0;
        sDirectDelayR = 24.0;
        tSrcWallDelay.fill(8.0);
        tWallMicDelayL.fill(8.0);
        tWallMicDelayR.fill(8.0);
        tErDelayL.fill(16.0);
        tErDelayR.fill(16.0);
        tLinkDelaySamp.fill(16.0);
        cSrcWallDelay.fill(8.0);
        cSrcWallGain.fill(0.5);
        cWallMicDelayL.fill(8.0);
        cWallMicDelayR.fill(8.0);
        cErDelayL.fill(16.0);
        cErDelayR.fill(16.0);
        cErAtten.fill(0.35);
        cWallPanCos.fill(0.7071067811865476);
        cWallPanSin.fill(0.7071067811865476);
        cWallSrcWL.fill(0.5);
        cWallSrcWR.fill(0.5);
        for (int i = 0; i < kNumLinks; ++i) {
            updateLinkDelayCoeffs(static_cast<size_t>(i), 16.0);
        }
        cLinkGdc.fill(0.0);
        cLinkHfRatio.fill(1.0);
        cWallShelfA = 0.5;
        coeffCountdown = 0;
        sdnGeomCountdown = 0;
        erCoeffsValid = false;
        bodyCoeffsValid = false;
        choirCoeffsValid = false;
        eqCoeffsValid = false;
        modalBankValid = false;
        sympBankValid = false;
        delaysInitialized = false;
        prevBypassed = false;
        prevDirectEnabled = true;
        prevBodyEnabled = true;
        prevWoodModalActive = false;
        prevChoirActive = false;
        prevErEnabled = true;
        prevMeshEnabled = true;
        prevSympActive = false;
        prevClarityEqEnabled = true;
        instBody.resetStates();
        instBody.invalidateCoeffs();
        proxLpL = 0.0;
        proxLpR = 0.0;
        lastBridgeMobility = 0.0;
        lastInstRadL = 0.0;
        lastInstRadR = 0.0;
        prevInstBodyActive = false;
        prevProxActive = false;
    }

    void reset() noexcept {
        modeInitialized = false;
        pitchInitialized = false;
        smPitchHz.snap(220.0);
        smSize.snap(0.45);
        smW.snap(0.60);
        smH.snap(0.45);
        smD.snap(0.55);
        smMaterial.snap(0.25);
        smFeedback.snap(0.45);
        smMicX.snap(0.50);
        smMicY.snap(0.60);
        smStereo.snap(0.75);
        smDirectMix.snap(1.0);
        smErMix.snap(0.55);
        smMicPersp.snap(targetMicPersp);
        clearDelayState();
    }

    struct CavityOut {
        double left;
        double right;
        double couplingReturn;
        double effectiveMicX;
        double effectiveMicY;
        double erEnergy;
        double bodyEnergy;
    };

    // Pure 3D Acoustic BODY + True 6-Node SDN Processing
    [[nodiscard]] CavityOut process(double inL, double inR, bool spaceMode, double pitchHz,
                                    double targetSize, double targetW, double targetH, double targetD,
                                    double targetMaterial, double targetFeedback,
                                    double targetMicX, double targetMicY, double targetStereo,
                                    double coupling,
                                    double modSize = 0.0, double modMaterial = 0.0,
                                    double modMicX = 0.0, double modMicY = 0.0,
                                    const ExpertParams& ex = ExpertParams{}) noexcept {
        if (!modeInitialized) {
            smSpace.snap(spaceMode ? 1.0 : 0.0);
            modeInitialized = true;
        }
        const double safePitch = std::clamp(pitchHz, 20.0, 20000.0);
        if (!pitchInitialized) {
            smPitchHz.snap(safePitch);
            pitchInitialized = true;
        }
        smSpace.setTarget(spaceMode ? 1.0 : 0.0);
        smPitchHz.setTarget(safePitch);
        const double space = smSpace.next();
        const double smoothPitchHz = smPitchHz.next();

        smSize.setTarget(targetSize);
        smW.setTarget(targetW);
        smH.setTarget(targetH);
        smD.setTarget(targetD);
        smMaterial.setTarget(targetMaterial);
        smFeedback.setTarget(targetFeedback);
        smMicX.setTarget(targetMicX);
        smMicY.setTarget(targetMicY);
        smStereo.setTarget(targetStereo);
        smDirectMix.setTarget(std::clamp(ex.directMicMix, 0.0, 1.5));
        smErMix.setTarget(std::clamp(ex.erMix, 0.0, 1.5));
        smMicPersp.setTarget(targetMicPersp);

        // Smooth base UI/automation params first, then add continuous audio-rate ModMatrix offsets!
        const double size   = std::clamp(smSize.next() + modSize, 0.0, 1.0);
        const double wDim   = 0.5 + 1.0 * smW.next();
        const double hDim   = 0.5 + 1.0 * smH.next();
        const double dDim   = 0.5 + 1.0 * smD.next();
        const double mat    = std::clamp(smMaterial.next() + modMaterial, 0.0, 1.0);
        const double fb     = std::clamp(smFeedback.next(), 0.0, 0.96);
        const double micX   = std::clamp(smMicX.next() + modMicX, 0.0, 1.0); // 0 = Bridge, 0.5 = Soundhole, 1 = Neck
        const double micY   = std::clamp(smMicY.next() + modMicY, 0.0, 1.0); // 1 = Close-miked, 0 = Distant ambient body
        const double stereo = smStereo.next();
        const double dirMix = smDirectMix.next();
        const double erMix  = smErMix.next();
        const double micPersp = smMicPersp.next();
        const bool perspModified = (std::abs(micPersp - 0.25) > 1.0e-5);
        double perspDirMult = 1.0, perspErMult = 1.0, perspSdnMult = 1.0;
        double perspAirMult = 1.0, perspProxDb = 0.0, perspBodyRadMult = 1.0;
        if (perspModified) {
            evalPerspectiveProfile(micPersp, perspDirMult, perspErMult, perspSdnMult,
                                   perspAirMult, perspProxDb, perspBodyRadMult);
        }

        // Bypass entire 3D Body when patched to Bypass topology (clear stored state once on disable!)
        if (ex.bodyTopology == 2) {
            if (!prevBypassed) {
                clearDelayState();
                prevBypassed = true;
            }
            return { inL, inR, 0.0, micX, micY, 0.0, 0.0 };
        }
        prevBypassed = false;

        erDelayL.write(inL);
        erDelayR.write(inR);

        // Unified 48-Tap Filtered Velvet-Noise SFIR (0 multiplies):
        // produces BOTH full-band SDN input diffusion AND >700 Hz luthier wood radiation!
        double velDiffL = 0.0, velDiffR = 0.0;
        double velWoodL = 0.0, velWoodR = 0.0;
        velvet.process(inL, inR, velDiffL, velDiffR, velWoodL, velWoodR);

        // ====================================================================
        // 1. 3D VIRTUAL STUDIO MIC (Binaural ITD, Stereo Pan & Proximity)
        // ====================================================================
        const double dx = micX - 0.5;
        const double dy = (1.0 - micY); // 0 = close, 1 = far
        const double micDistNorm = std::clamp(std::sqrt(dx * dx * 1.3 + dy * dy), 0.0, 1.25);

        const double bodyScaleM   = 0.34 + 0.96 * size;   // Tight acoustic body box (0.34..1.30 m)
        const double spaceMeters  = 0.40 + 22.0 * size;   // Concert room/hall box (0.40..22.4 m)
        // Audience/Room mic perspectives (micPersp > 0.50) naturally step back into a recital room
        // even in Body mode (zero effect at neutral Body=0.25 or Bridge/Player!).
        const double perspRoomAmt = perspModified ? std::clamp((micPersp - 0.50) * 2.0, 0.0, 1.0) : 0.0;
        const double effRoomBlend = std::max(space, perspRoomAmt * 0.55);
        const double cavityMeters = bodyScaleM + effRoomBlend * (spaceMeters - bodyScaleM);
        const double roomW = cavityMeters * wDim;
        const double roomH = cavityMeters * hDim;
        const double roomD = cavityMeters * dDim;

        // SR-invariant direct delay (>= 0.40 ms + distance delay) so ITD (<= 0.275 ms) NEVER clamps in close Body mode.
        const double baseDirectDelay = (0.00040 + micDistNorm * roomD * 0.40 / kSpeedOfSound) * sampleRate;
        const double itdSamples = dx * stereo * 0.00055 * sampleRate;
        const double dLTarget = std::clamp(baseDirectDelay - itdSamples, 2.0, static_cast<double>(erDelayL.mask - 4u));
        const double dRTarget = std::clamp(baseDirectDelay + itdSamples, 2.0, static_cast<double>(erDelayR.mask - 4u));
        if (!delaysInitialized) {
            sDirectDelayL = dLTarget;
            sDirectDelayR = dRTarget;
        } else {
            sDirectDelayL = slewDelay(sDirectDelayL, dLTarget, 0.25);
            sDirectDelayR = slewDelay(sDirectDelayR, dRTarget, 0.25);
        }

        const double panAngle = std::clamp(0.5 - dx * 0.68 * stereo, 0.10, 0.90) * 0.5 * kPi;
        const double dirRawL = erDelayL.read(sDirectDelayL) * std::cos(panAngle) * 1.38;
        const double dirRawR = erDelayR.read(sDirectDelayR) * std::sin(panAngle) * 1.38;

        // Material wall spectral profiles (Wood -> Glass -> Stone -> Vocal)
        double wallLpHz = 6200.0;
        double wallHpHz = 250.0;
        double hfT60Ratio = 0.36;
        double formantMix = 0.0;
        const double woodAmt = (mat < 0.333) ? (1.0 - mat / 0.333) : 0.0;
        if (mat < 0.333) {
            const double t = mat / 0.333;
            wallLpHz   = 6200.0 + t * (16500.0 - 6200.0);
            wallHpHz   = 240.0 + t * (360.0 - 240.0);
            hfT60Ratio = 0.36 + t * (0.78 - 0.36);
        } else if (mat < 0.666) {
            const double t = (mat - 0.333) / 0.333;
            wallLpHz   = 16500.0 + t * (7200.0 - 16500.0);
            wallHpHz   = 360.0 + t * (240.0 - 360.0);
            hfT60Ratio = 0.78 + t * (0.48 - 0.78);
        } else {
            const double t = (mat - 0.666) / 0.334;
            wallLpHz   = 7200.0 + t * (10500.0 - 7200.0);
            wallHpHz   = 240.0 + t * (320.0 - 240.0);
            hfT60Ratio = 0.48 + t * (0.54 - 0.48);
            formantMix = t;
        }

        // ====================================================================
        // FIXED 8-SAMPLE INTERNAL STRIDE COEFFICIENT & SDN GEOMETRY REFRESH
        // Hoists std::tan()/std::pow()/std::sqrt() across all 6 walls & 30 links.
        // 100% independent of host block boundaries -> 0.000e+00 invariance!
        // ====================================================================
        const bool updateCoeffs = (coeffCountdown <= 0);
        if (updateCoeffs) {
            coeffCountdown = 8;

            // 1. Direct Mic filters (computed ONCE, copied L -> R)
            const double dirAirCutoff = std::clamp(17500.0 * std::pow(0.24, micDistNorm * 0.75) * perspAirMult,
                                                   1800.0, 0.46 * sampleRate);
            directAirLpL.setParams(dirAirCutoff, 0.7071067811865476, sampleRate);
            directAirLpR.copyCoeffsFrom(directAirLpL);
            const double dHpHz = std::clamp(ex.directHpfHz, 20.0, 0.42 * sampleRate);
            directMudHpL.setParams(dHpHz, 0.7071067811865476, sampleRate);
            directMudHpR.copyCoeffsFrom(directMudHpL);

            // 2. Exact 6-Node SDN 3D Box Geometry (De Sena et al., IEEE TASLP 2015)
            //    Refreshed on fixed 16-sample stride (2x coeff stride = 6 kHz @ 96 kHz, 0.000e+00 block-invariant!)
            if (sdnGeomCountdown <= 0) {
            sdnGeomCountdown = 2;
            //    Source s inside [0,W] x [0,H] x [0,D], Binaural mic mL/mR driven by (micX, micY, stereo)
            const double sx = 0.47 * roomW;
            const double sy = 0.44 * roomH;
            const double sz = 0.24 * roomD;

            const double mx = (0.18 + 0.64 * micX) * roomW;
            const double my = (0.42 + 0.22 * micY) * roomH;
            const double mz = (0.32 + 0.54 * dy) * roomD;

            // Physical binaural ear spacing (0.18 m adult head width scaled by stereo, clamped inside box)
            const double earHalf = std::min(0.09 * stereo, 0.14 * roomW);
            const double mLx = mx - earHalf;
            const double mRx = mx + earHalf;

            // Compute exact 1st-order image-source reflection points n[k] on the 6 walls + +/-3% deterministic jitter
            // Walls: 0=Left(x=0), 1=Right(x=W), 2=Floor(y=0), 3=Ceiling(y=H), 4=Front(z=0), 5=Back(z=D)
            double nx[kNumWalls], ny[kNumWalls], nz[kNumWalls];

            // Wall 0: Left (x = 0), image source (-sx, sy, sz)
            {
                const double t = sx / std::max(1.0e-6, mx + sx);
                nx[0] = 0.0;
                ny[0] = std::clamp(sy + t * (my - sy) + kNodeJitterU[0] * roomH, 0.04 * roomH, 0.96 * roomH);
                nz[0] = std::clamp(sz + t * (mz - sz) + kNodeJitterV[0] * roomD, 0.04 * roomD, 0.96 * roomD);
            }
            // Wall 1: Right (x = W), image source (2W - sx, sy, sz)
            {
                const double t = (roomW - sx) / std::max(1.0e-6, (2.0 * roomW - sx) - mx);
                nx[1] = roomW;
                ny[1] = std::clamp(sy + t * (my - sy) + kNodeJitterU[1] * roomH, 0.04 * roomH, 0.96 * roomH);
                nz[1] = std::clamp(sz + t * (mz - sz) + kNodeJitterV[1] * roomD, 0.04 * roomD, 0.96 * roomD);
            }
            // Wall 2: Floor (y = 0), image source (sx, -sy, sz)
            {
                const double t = sy / std::max(1.0e-6, my + sy);
                nx[2] = std::clamp(sx + t * (mx - sx) + kNodeJitterU[2] * roomW, 0.04 * roomW, 0.96 * roomW);
                ny[2] = 0.0;
                nz[2] = std::clamp(sz + t * (mz - sz) + kNodeJitterV[2] * roomD, 0.04 * roomD, 0.96 * roomD);
            }
            // Wall 3: Ceiling (y = H), image source (sx, 2H - sy, sz)
            {
                const double t = (roomH - sy) / std::max(1.0e-6, (2.0 * roomH - sy) - my);
                nx[3] = std::clamp(sx + t * (mx - sx) + kNodeJitterU[3] * roomW, 0.04 * roomW, 0.96 * roomW);
                ny[3] = roomH;
                nz[3] = std::clamp(sz + t * (mz - sz) + kNodeJitterV[3] * roomD, 0.04 * roomD, 0.96 * roomD);
            }
            // Wall 4: Front (z = 0), image source (sx, sy, -sz)
            {
                const double t = sz / std::max(1.0e-6, mz + sz);
                nx[4] = std::clamp(sx + t * (mx - sx) + kNodeJitterU[4] * roomW, 0.04 * roomW, 0.96 * roomW);
                ny[4] = std::clamp(sy + t * (my - sy) + kNodeJitterV[4] * roomH, 0.04 * roomH, 0.96 * roomH);
                nz[4] = 0.0;
            }
            // Wall 5: Back (z = D), image source (sx, sy, 2D - sz)
            {
                const double t = (roomD - sz) / std::max(1.0e-6, (2.0 * roomD - sz) - mz);
                nx[5] = std::clamp(sx + t * (mx - sx) + kNodeJitterU[5] * roomW, 0.04 * roomW, 0.96 * roomW);
                ny[5] = std::clamp(sy + t * (my - sy) + kNodeJitterV[5] * roomH, 0.04 * roomH, 0.96 * roomH);
                nz[5] = roomD;
            }

            const double mToSamp = sampleRate / kSpeedOfSound;
            const double maxSrcSamp = static_cast<double>(sdnSrcL.mask - 3u);
            const double maxErSamp  = static_cast<double>(erDelayL.mask - 4u);

            // Body mode scales acoustic propagation delay slightly for lush warm internal chamber spacing
            const double sdnTimeScale = (1.0 - space) * 1.45 + space * 1.0;

            for (int k = 0; k < kNumWalls; ++k) {
                const size_t ku = static_cast<size_t>(k);
                const double dsx = nx[k] - sx, dsy = ny[k] - sy, dsz = nz[k] - sz;
                const double distSW = std::sqrt(dsx * dsx + dsy * dsy + dsz * dsz);

                const double dmx = nx[k] - mx, dmy = ny[k] - my, dmz = nz[k] - mz;
                const double distWM = std::max(0.05, std::sqrt(dmx * dmx + dmy * dmy + dmz * dmz));

                const double dmLx = nx[k] - mLx;
                const double dmRx = nx[k] - mRx;
                const double distWML = std::sqrt(dmLx * dmLx + dmy * dmy + dmz * dmz);
                const double distWMR = std::sqrt(dmRx * dmRx + dmy * dmy + dmz * dmz);

                tSrcWallDelay[ku] = std::clamp(distSW * sdnTimeScale * mToSamp, 2.0, maxSrcSamp);
                cSrcWallGain[ku]  = 1.0 / (1.0 + 0.22 * distSW);

                const double maxMicSamp = static_cast<double>(wallToMic[ku].mask - 3u);
                tWallMicDelayL[ku] = std::clamp(distWML * sdnTimeScale * mToSamp, 2.0, maxMicSamp);
                tWallMicDelayR[ku] = std::clamp(distWMR * sdnTimeScale * mToSamp, 2.0, maxMicSamp);

                // Exact 1st-order ISM total delay Source -> Wall k -> Ear L/R
                tErDelayL[ku] = std::clamp((distSW + distWML) * mToSamp, 2.0, maxErSamp);
                tErDelayR[ku] = std::clamp((distSW + distWMR) * mToSamp, 2.0, maxErSamp);
                cErAtten[ku]  = 0.36 / (1.0 + 0.30 * (distSW + distWM));

                // Physical binaural ILD panning from unit arrival direction vector u_x = (n_x - m_x) / distWM
                // Left wall (u_x < 0) pans Left (angle -> 0, cos -> 1); Right wall (u_x > 0) pans Right (sin -> 1)
                const double azimuth = std::clamp((dmx / distWM) * stereo, -0.92, 0.92);
                const double wAngle = (azimuth + 1.0) * 0.25 * kPi;
                cWallPanCos[ku] = std::cos(wAngle);
                cWallPanSin[ku] = std::sin(wAngle);

                // Stereo source projection onto each wall (preserves stereo input image across Left/Right walls)
                const double srcAz = std::clamp((dsx / std::max(0.05, distSW)) * stereo, -1.0, 1.0);
                cWallSrcWL[ku] = 0.5 * (1.0 - 0.65 * srcAz);
                cWallSrcWR[ku] = 0.5 * (1.0 + 0.65 * srcAz);
            }

            // 30 Inter-wall propagation delays + deterministic +/-3% path jitter
            double meanLinkSamp = 0.0;
            for (int j = 0; j < kNumWalls; ++j) {
                for (int p = 0; p < 5; ++p) {
                    const int k = (p < j) ? p : (p + 1);
                    const size_t li = static_cast<size_t>(j * 5 + p);
                    const double dxw = nx[k] - nx[j];
                    const double dyw = ny[k] - ny[j];
                    const double dzw = nz[k] - nz[j];
                    const double distJK = std::sqrt(dxw * dxw + dyw * dyw + dzw * dzw);
                    const double dSamp = std::clamp(distJK * sdnTimeScale * (1.0 + kLinkJitter[li]) * mToSamp,
                                                    4.0, static_cast<double>(interWall[li].mask - 3u));
                    tLinkDelaySamp[li] = dSamp;
                    meanLinkSamp += dSamp;
                }
            }
            meanLinkSamp *= (1.0 / static_cast<double>(kNumLinks));

            // Shared 1st-order TPT wall absorption shelf coefficient (ONE tan() for all 30 links!)
            const double wallShelfHz = std::clamp(wallLpHz * 0.48, 800.0, 0.42 * sampleRate);
            const double gShelf = std::tan(kPi * wallShelfHz / sampleRate);
            cWallShelfA = gShelf / (1.0 + gShelf);

            // Exact Jot PASP Ch. 3 per-link attenuation calibrated to wall propagation delay:
            //   g_dc(j,k) = 10^(-3 * d_{j,k} / (sr * T60_dc)) <= 0.985 (strictly passive!)
            const double effFbPersp = std::clamp(fb + perspRoomAmt * 0.24 * (1.0 - fb), 0.0, 0.96);
            const double effFb = 0.80 * std::pow(effFbPersp, 0.75);
            if (effFb <= 1.0e-5) {
                cLinkGdc.fill(0.0);
                cLinkHfRatio.fill(1.0);
            } else {
                const double t60Dc = std::max(0.008, (-3.0 * (meanLinkSamp / sampleRate)) / std::log10(effFb));
                const double t60Hf = std::max(0.004, t60Dc * hfT60Ratio);
                constexpr double kNeg3Ln10 = -6.90775527898213705205; // -3 * ln(10)
                const double invSrT60Dc = kNeg3Ln10 / (sampleRate * t60Dc);
                const double invSrT60Hf = kNeg3Ln10 / (sampleRate * t60Hf);
                for (int i = 0; i < kNumLinks; ++i) {
                    const size_t li = static_cast<size_t>(i);
                    const double gDc = std::clamp(std::exp(invSrT60Dc * tLinkDelaySamp[li]), 0.0, 0.985);
                    const double gHf = std::clamp(std::exp(invSrT60Hf * tLinkDelaySamp[li]), 0.0, gDc);
                    cLinkGdc[li] = gDc;
                    cLinkHfRatio[li] = (gDc > 1.0e-9) ? (gHf / gDc) : 1.0;
                }
            }
            } // end sdnGeomCountdown
            --sdnGeomCountdown;
        }
        --coeffCountdown;

        // Per-sample slew-limiting of all propagation delays (|dD/dn| <= 0.25 samp/samp -> zero time reversal or 16-sample jumps!)
        if (!delaysInitialized) {
            for (int k = 0; k < kNumWalls; ++k) {
                const size_t ku = static_cast<size_t>(k);
                cSrcWallDelay[ku]  = tSrcWallDelay[ku];
                cWallMicDelayL[ku] = tWallMicDelayL[ku];
                cWallMicDelayR[ku] = tWallMicDelayR[ku];
                cErDelayL[ku]      = tErDelayL[ku];
                cErDelayR[ku]      = tErDelayR[ku];
            }
            for (int i = 0; i < kNumLinks; ++i) {
                const size_t li = static_cast<size_t>(i);
                updateLinkDelayCoeffs(li, tLinkDelaySamp[li]);
            }
            delaysInitialized = true;
        } else {
            for (int k = 0; k < kNumWalls; ++k) {
                const size_t ku = static_cast<size_t>(k);
                cSrcWallDelay[ku]  = slewDelay(cSrcWallDelay[ku],  tSrcWallDelay[ku],  0.25);
                cWallMicDelayL[ku] = slewDelay(cWallMicDelayL[ku], tWallMicDelayL[ku], 0.25);
                cWallMicDelayR[ku] = slewDelay(cWallMicDelayR[ku], tWallMicDelayR[ku], 0.25);
                cErDelayL[ku]      = slewDelay(cErDelayL[ku],      tErDelayL[ku],      0.25);
                cErDelayR[ku]      = slewDelay(cErDelayR[ku],      tErDelayR[ku],      0.25);
            }
            for (int i = 0; i < kNumLinks; ++i) {
                const size_t li = static_cast<size_t>(i);
                const double prevD = cLinkDelaySamp[li];
                const double nextD = slewDelay(prevD, tLinkDelaySamp[li], 0.25);
                if (nextD != prevD) {
                    updateLinkDelayCoeffs(li, nextD);
                }
            }
        }

        double directL = 0.0, directR = 0.0;
        if (ex.enableDirectMic) {
            directL = directMudHpL.processHighpass(directAirLpL.processLowpass(dirRawL)) * dirMix;
            directR = directMudHpR.processHighpass(directAirLpR.processLowpass(dirRawR)) * dirMix;
            if (perspModified) {
                directL *= perspDirMult;
                directR *= perspDirMult;
                if (std::abs(perspProxDb) > 1.0e-3) {
                    const double shelfDelta = dbToLinear(perspProxDb) - 1.0;
                    const double vL = (directL - proxLpL) * proxShelfA;
                    const double lpL = vL + proxLpL;
                    proxLpL = flushDenormal(lpL + vL);
                    const double vR = (directR - proxLpR) * proxShelfA;
                    const double lpR = vR + proxLpR;
                    proxLpR = flushDenormal(lpR + vR);
                    directL += lpL * shelfDelta;
                    directR += lpR * shelfDelta;
                    prevProxActive = true;
                } else if (prevProxActive) {
                    proxLpL = proxLpR = 0.0;
                    prevProxActive = false;
                }
            } else if (prevProxActive) {
                proxLpL = proxLpR = 0.0;
                prevProxActive = false;
            }
            prevDirectEnabled = true;
        } else if (prevDirectEnabled) {
            directAirLpL.reset(); directAirLpR.reset();
            directMudHpL.reset(); directMudHpR.reset();
            proxLpL = proxLpR = 0.0;
            prevProxActive = false;
            prevDirectEnabled = false;
        }

        // Helper: 2-DOF Coupled A0/T(1,1) + 2 Upper Modes + >700 Hz Velvet Wood Radiation + 3-Formant Vocal Tract
        auto computeBodyModes = [&](double srcL, double srcR, double& bOutL, double& bOutR) noexcept {
            bOutL = 0.0;
            bOutR = 0.0;
            if (!ex.enableBodyModes) {
                if (prevBodyEnabled) {
                    coupledBodyL.reset(); coupledBodyR.reset();
                    for (int u = 0; u < 2; ++u) {
                        upperModesL[static_cast<size_t>(u)].reset();
                        upperModesR[static_cast<size_t>(u)].reset();
                    }
                    for (int f = 0; f < 3; ++f) {
                        choirL[static_cast<size_t>(f)].reset();
                        choirR[static_cast<size_t>(f)].reset();
                    }
                    modalRe.fill(0.0); modalIm.fill(0.0);
                    if (prevInstBodyActive) {
                        instBody.resetStates();
                        lastBridgeMobility = 0.0;
                        lastInstRadL = 0.0;
                        lastInstRadR = 0.0;
                        prevInstBodyActive = false;
                    }
                    prevWoodModalActive = false;
                    prevChoirActive = false;
                    prevBodyEnabled = false;
                }
                return;
            }
            prevBodyEnabled = true;

            if (updateCoeffs || !bodyCoeffsValid) {
                bodyCoeffsValid = true;
                const double bodyScale = 1.75 * std::pow(0.32, size);
                const double pitchPull = std::clamp(smoothPitchHz / 220.0, 0.68, 1.55);
                const double bScale = bodyScale * (1.0 + (1.0 - space) * 0.24 * (pitchPull - 1.0));

                // Uncoupled Wood A0/T(1,1) (134 / 198 Hz -> split by kappa=0.36 to ~115 / 212 Hz!) + upper modes
                static constexpr std::array<double, 4> kWoodHz  = { 134.0, 198.0,  540.0, 1950.0 };
                static constexpr std::array<double, 4> kGlassHz = { 620.0, 1550.0, 3400.0, 7200.0 };
                static constexpr std::array<double, 4> kStoneHz = { 210.0, 580.0,  1550.0, 3400.0 };

                const double qScale = std::clamp(ex.bodyModeQScale, 0.25, 3.5);
                const std::array<double, 4> bQ = {
                    std::clamp(2.6 * qScale, 0.5, 16.0),
                    std::clamp(2.8 * qScale, 0.5, 16.0),
                    std::clamp(2.2 * qScale, 0.5, 16.0),
                    std::clamp(1.8 * qScale, 0.5, 16.0)
                };

                std::array<double, 4> modeHz{};
                for (int b = 0; b < 4; ++b) {
                    const size_t bi = static_cast<size_t>(b);
                    double baseF = kWoodHz[bi];
                    if (mat < 0.333) {
                        const double t = mat / 0.333;
                        baseF = kWoodHz[bi] + t * (kGlassHz[bi] - kWoodHz[bi]);
                    } else if (mat < 0.666) {
                        const double t = (mat - 0.333) / 0.333;
                        baseF = kGlassHz[bi] + t * (kStoneHz[bi] - kGlassHz[bi]);
                    } else {
                        baseF = kStoneHz[bi];
                    }
                    modeHz[bi] = std::clamp(baseF * bScale, 80.0, 0.42 * sampleRate);
                }

                // 2-DOF Coupled A0 (mode 0) + T(1,1) (mode 1): strongly coupled in Wood, uncouples cleanly to 0 for Glass/Stone!
                const double kappa = 0.36 * woodAmt;
                coupledBodyL.setParams(modeHz[0], bQ[0], modeHz[1], bQ[1], kappa, sampleRate);
                coupledBodyR.setParams(std::clamp(modeHz[0] * 1.022, 80.0, 0.42 * sampleRate), bQ[0],
                                       std::clamp(modeHz[1] * 1.022, 80.0, 0.42 * sampleRate), bQ[1],
                                       kappa, sampleRate);

                // Upper body modes (2 & 3)
                for (int u = 0; u < 2; ++u) {
                    const size_t ui = static_cast<size_t>(u);
                    const size_t bi = static_cast<size_t>(u + 2);
                    upperModesL[ui].setParams(modeHz[bi], bQ[bi], sampleRate);
                    upperModesR[ui].setParams(std::clamp(modeHz[bi] * 1.022, 80.0, 0.42 * sampleRate), bQ[bi], sampleRate);
                }
            }

            const double bridgeW = std::clamp(1.0 - micX * 1.5, 0.25, 1.0);
            const double holeW   = std::clamp(1.0 - std::abs(micX - 0.5) * 2.0, 0.30, 1.0);
            const double neckW   = std::clamp(micX * 1.4, 0.25, 1.0);

            // In pure Wood (woodAmt = 1), bridge drives ONLY top-plate (fAir = 0) so Helmholtz cavity
            // responds purely via physical coupling -> true A0/T(1,1) anti-resonance & phase inversion!
            // As wallMaterial moves toward Glass/Stone (woodAmt -> 0), airDrive ramps 0 -> 1 to restore independent modes.
            const double airDrive = 1.0 - woodAmt;
            double yAirL = 0.0, yPlateL = 0.0;
            double yAirR = 0.0, yPlateR = 0.0;
            coupledBodyL.process(srcL, srcL * airDrive, yAirL, yPlateL);
            coupledBodyR.process(srcR, srcR * airDrive, yAirR, yPlateR);

            const double gAir   = (0.36 + 0.02 * airDrive) * holeW;
            const double gPlate = (0.52 * (0.35 * bridgeW + 0.65 * neckW)) * woodAmt + (0.56 * neckW) * airDrive;

            bOutL += yAirL * gAir + yPlateL * gPlate;
            bOutR += yAirR * gAir + yPlateR * gPlate;

            bOutL += upperModesL[0].processBandpass(srcL) * upperModesL[0].k * (0.85 * bridgeW);
            bOutR += upperModesR[0].processBandpass(srcR) * upperModesR[0].k * (0.85 * bridgeW);
            bOutL += upperModesL[1].processBandpass(srcL) * upperModesL[1].k * (0.72 * bridgeW);
            bOutR += upperModesR[1].processBandpass(srcR) * upperModesR[1].k * (0.72 * bridgeW);

            // >700 Hz Torres/Strad/Steinway Filtered Velvet-Noise diffuse soundboard radiation
            const double velRadGain = (0.10 + 0.14 * woodAmt) * (0.60 + 0.40 * bridgeW);
            bOutL += velWoodL * velRadGain;
            bOutR += velWoodR * velRadGain;

            // Pitch-Independent 8-Mode Acoustic Wood Modal IIR Bank (complements short 10.7 ms 512-tap FIR!)
            // Strictly pitch-independent (depends only on cavity box geometry, NOT smoothPitchHz), strictly passive (r < 1),
            // and zero-weighted in SPACE mode so SPACE impulse remains 100% pitch-independent!
            const double woodBodyActive = (1.0 - space) * woodAmt;
            if (woodBodyActive > 1.0e-4) {
                if ((updateCoeffs || !modalBankValid)
                    && (std::abs(size - cModalKeySize) > 1.0e-5
                        || std::abs(ex.bodyModeQScale - cModalKeyQ) > 1.0e-5
                        || std::abs(wDim - cModalKeyW) > 1.0e-5
                        || std::abs(hDim - cModalKeyH) > 1.0e-5
                        || !modalBankValid)) {
                    modalBankValid = true;
                    cModalKeySize = size;
                    cModalKeyQ = ex.bodyModeQScale;
                    cModalKeyW = wDim;
                    cModalKeyH = hDim;
                    constexpr double kLn1000 = 6.907755278982137;
                    const double geomScale = 1.36 * std::pow(0.42, size)
                                           * std::clamp(1.0 / std::sqrt(std::max(0.4, wDim * hDim)), 0.72, 1.38);
                    const double qT60Scale = std::clamp(0.55 + 0.45 * std::clamp(ex.bodyModeQScale, 0.25, 3.0), 0.45, 2.10);
                    for (int m = 0; m < kModalBodyModes; ++m) {
                        const size_t mi = static_cast<size_t>(m);
                        const double fHz = std::clamp(kWoodModalBaseHz[mi] * geomScale, 52.0, 0.42 * sampleRate);
                        const double w = kTwoPi * fHz / sampleRate;
                        cModalCos[mi] = std::cos(w);
                        cModalSin[mi] = std::sin(w);
                        const double t60 = std::clamp(kWoodModalBaseT60[mi] * qT60Scale, 0.014, 0.34);
                        const double r = std::exp(-kLn1000 / (t60 * sampleRate));
                        cModalRad[mi] = r;
                        // Exact SR-invariant unity-peak normalization: (1 - r) gives |H(w_m)| == 1 across all SRs/OS!
                        // Large wooden bodies (e.g. Concert Harp size > 0.54) strongly reinforce deep low chest modes (m=0,1)!
                        const double largeChest = (m <= 1) ? (1.0 + 1.85 * std::clamp((size - 0.50) / 0.16, 0.0, 1.0)) : 1.0;
                        cModalDrive[mi] = (1.0 - r) * kWoodModalWeight[mi] * largeChest;
                    }
                }
                // Drive from pre-HPF bridge/body input (inL/inR) so low-register harp/guitar chest modes bloom
                // even when directHpfHz is high (e.g. Concert Harp directHpfHz=165.9 Hz)!
                const double mDriveMono = std::tanh(0.5 * (inL + inR) * 0.85);
                double modSumL = 0.0, modSumR = 0.0;
                for (int m = 0; m < kModalBodyModes; ++m) {
                    const size_t mi = static_cast<size_t>(m);
                    const double re = modalRe[mi], im = modalIm[mi], r = cModalRad[mi];
                    const double nRe = flushDenormal(r * (cModalCos[mi] * re - cModalSin[mi] * im) + mDriveMono * cModalDrive[mi]);
                    const double nIm = flushDenormal(r * (cModalSin[mi] * re + cModalCos[mi] * im));
                    modalRe[mi] = nRe;
                    modalIm[mi] = nIm;
                    const double p = kWoodModalPan[mi] * stereo;
                    modSumL += nRe * (1.0 - p);
                    modSumR += nRe * (1.0 + p);
                }
                const double modalBankGain = woodBodyActive * (0.32 + 0.22 * std::clamp((ex.commutedBodyMix - 0.45) / 0.25, 0.0, 1.0));
                bOutL += modSumL * modalBankGain;
                bOutR += modSumR * modalBankGain;
                prevWoodModalActive = true;
            } else if (prevWoodModalActive) {
                modalRe.fill(0.0);
                modalIm.fill(0.0);
                prevWoodModalActive = false;
            }

            // Instrument-Level 24-Mode Passive Modal Body (Project 4: Bridge Mechanical Admittance vs Acoustic Radiation)
            // Zero FLOPs & zero stale state when InstrumentBodyType::None or in SPACE mode!
            const double instBodyActive = (instrumentBodyType != InstrumentBodyType::None) ? (1.0 - space) : 0.0;
            if (instBodyActive > 1.0e-4) {
                if (updateCoeffs || !prevInstBodyActive) {
                    const double instSizeScale = std::clamp(1.22 - 0.44 * size, 0.72, 1.32);
                    instBody.updateCoeffs(instrumentBodyType, sampleRate, instSizeScale,
                                          ex.bodyModeQScale, micPersp, stereo);
                }
                const double fBridge = 0.5 * (inL + inR);
                double vBridge = 0.0, iRadL = 0.0, iRadR = 0.0;
                instBody.process(fBridge, vBridge, iRadL, iRadR);
                lastBridgeMobility = vBridge;
                lastInstRadL = iRadL;
                lastInstRadR = iRadR;
                const double radGain = instBodyActive * instBodyMix;
                bOutL += iRadL * radGain;
                bOutR += iRadR * radGain;
                prevInstBodyActive = true;
            } else if (prevInstBodyActive) {
                instBody.resetStates();
                lastBridgeMobility = 0.0;
                lastInstRadL = 0.0;
                lastInstRadR = 0.0;
                prevInstBodyActive = false;
            }

            if (formantMix > 0.01) {
                if (updateCoeffs || !choirCoeffsValid) {
                    choirCoeffsValid = true;
                    const double vPos = 1.0 - micY;
                    const double vShift = std::clamp(ex.vocalShift, 0.5, 2.0);
                    const double vQ = std::clamp(ex.vocalFormantQ, 1.5, 16.0);
                    const double f1 = ((vPos < 0.5) ? (320.0 + (vPos * 2.0) * (730.0 - 320.0))
                                                    : (730.0 + ((vPos - 0.5) * 2.0) * (290.0 - 730.0))) * vShift;
                    const double f2 = ((vPos < 0.5) ? (760.0 + (vPos * 2.0) * (1180.0 - 760.0))
                                                    : (1180.0 + ((vPos - 0.5) * 2.0) * (2300.0 - 1180.0))) * vShift;
                    const double f3 = (2700.0 + 380.0 * vPos) * vShift;
                    const std::array<double, 3> fHz = {
                        std::clamp(f1, 100.0, 0.42 * sampleRate),
                        std::clamp(f2, 180.0, 0.42 * sampleRate),
                        std::clamp(f3, 400.0, 0.42 * sampleRate)
                    };
                    for (int f = 0; f < 3; ++f) {
                        const size_t fi = static_cast<size_t>(f);
                        choirL[fi].setParams(fHz[fi], vQ, sampleRate);
                        choirR[fi].setParams(std::clamp(fHz[fi] * 1.018, 100.0, 0.42 * sampleRate), vQ, sampleRate);
                    }
                }
                static constexpr std::array<double, 3> fGain = { 0.90, 0.95, 0.60 };

                double vL = 0.0, vR = 0.0;
                for (int f = 0; f < 3; ++f) {
                    const size_t fi = static_cast<size_t>(f);
                    vL += choirL[fi].processBandpass(srcL) * choirL[fi].k * fGain[fi];
                    vR += choirR[fi].processBandpass(srcR) * choirR[fi].k * fGain[fi];
                }
                bOutL = bOutL * (1.0 - formantMix * 0.60) + vL * (formantMix * 1.15);
                bOutR = bOutR * (1.0 - formantMix * 0.60) + vR * (formantMix * 1.15);
                prevChoirActive = true;
            } else if (prevChoirActive) {
                for (int f = 0; f < 3; ++f) {
                    choirL[static_cast<size_t>(f)].reset();
                    choirR[static_cast<size_t>(f)].reset();
                }
                prevChoirActive = false;
            }

            const double bg = std::clamp(ex.bodyModeGain, 0.0, 2.5);
            bOutL *= bg;
            bOutR *= bg;
        };

        // ====================================================================
        // 2. EXACT 1ST-ORDER 6-WALL IMAGE-SOURCE EARLY REFLECTIONS (Binaural ITD + ILD)
        // ====================================================================
        double erL = 0.0, erR = 0.0;
        if (ex.enableEarlyRefl) {
            double erRawL = 0.0, erRawR = 0.0;
            for (int k = 0; k < kNumWalls; ++k) {
                const size_t ku = static_cast<size_t>(k);
                // Even walls (Left/Floor/Front) tap L source, odd walls (Right/Ceiling/Back) tap R source,
                // arriving at Left ear at exact ITD delay cErDelayL[k] and Right ear at cErDelayR[k]!
                const auto& srcDl = (k & 1) ? erDelayR : erDelayL;
                const double atEarL = srcDl.read(cErDelayL[ku]);
                const double atEarR = srcDl.read(cErDelayR[ku]);
                erRawL += atEarL * cErAtten[ku] * cWallPanCos[ku] * 1.41421356;
                erRawR += atEarR * cErAtten[ku] * cWallPanSin[ku] * 1.41421356;
            }

            if (updateCoeffs || !erCoeffsValid) {
                erCoeffsValid = true;
                erAirLpL.setParams(wallLpHz, 0.7071067811865476, sampleRate);
                erAirLpR.copyCoeffsFrom(erAirLpL);
                erMudHpL.setParams(wallHpHz * 0.9, 0.7071067811865476, sampleRate);
                erMudHpR.copyCoeffsFrom(erMudHpL);
            }
            erL = erMudHpL.processHighpass(erAirLpL.processLowpass(erRawL));
            erR = erMudHpR.processHighpass(erAirLpR.processLowpass(erRawR));
            prevErEnabled = true;
        } else if (prevErEnabled) {
            erAirLpL.reset(); erAirLpR.reset();
            erMudHpL.reset(); erMudHpR.reset();
            prevErEnabled = false;
        }

        const double bodyTailPresence = std::clamp(std::pow(fb, 0.55), 0.0, 1.0);

        double bodyL = 0.0, bodyR = 0.0;
        double meshInL = inL, meshInR = inR;
        if (ex.bodyTopology == 1) {
            // SERIES topology: Input -> Coupled Body/Vocal -> feeds 6-Node SDN!
            computeBodyModes(inL, inR, bodyL, bodyR);
            meshInL = bodyL * 0.85 + inL * 0.25;
            meshInR = bodyR * 0.85 + inR * 0.25;
        }

        // ====================================================================
        // 3. TRUE 6-NODE SCATTERING DELAY NETWORK (De Sena et al. IEEE TASLP 2015)
        //    - Velvet-diffused source -> 6 wall nodes
        //    - 30 linear-interp inter-wall propagation links
        //    - Exact O(K) Householder scattering S = (2/5)*1*1^T - I at each wall
        //    - Per-link Jot absorption (HF shelf + passive 18 Hz DC blocker)
        //    - 6 wall nodes -> stereo L/R mic with exact binaural ITD & ILD
        // ====================================================================
        double meshL = 0.0, meshR = 0.0, couplingSum = 0.0;
        if (ex.enableMesh8Ch) {
            // Gentle velvet-noise input diffusion into the 6 SDN wall nodes
            sdnSrcL.write(0.78 * meshInL + 0.22 * velDiffL);
            sdnSrcR.write(0.78 * meshInR + 0.22 * velDiffR);

            double incoming[kNumWalls][5];
            double nodePressure[kNumWalls];

            // Step A: Gather & filter all 5 incoming inter-wall pressure waves at each wall node k
            const double shelfA = cWallShelfA;
            const double dcR = cDcPoleR;
            const double dcG = cDcGain;
            for (int k = 0; k < kNumWalls; ++k) {
                const size_t ku = static_cast<size_t>(k);
                double sumIn = 0.0;
                for (int p = 0; p < 5; ++p) {
                    const size_t li = static_cast<size_t>(kInLink[ku][static_cast<size_t>(p)]);
                    // Strictly lossless 1st-order Thiran allpass fractional delay (0.000 dB HF loss across all SRs!)
                    const double rawTap = interWall[li].readInt(cLinkApInt[li]);
                    const double apA = cLinkApCoeff[li];
                    const double apS = linkApState[li];
                    const double apV = rawTap - apA * apS;
                    const double tap = apA * apV + apS;
                    linkApState[li] = flushDenormal(apV);
                    const double v = (tap - linkLpState[li]) * shelfA;
                    const double lp = v + linkLpState[li];
                    linkLpState[li] = flushDenormal(lp + v);
                    const double shelfOut = cLinkHfRatio[li] * tap + (1.0 - cLinkHfRatio[li]) * lp;
                    const double dcY = flushDenormal(dcG * (shelfOut - linkDcX[li]) + dcR * linkDcY[li]);
                    linkDcX[li] = shelfOut;
                    linkDcY[li] = dcY;
                    const double cleaned = dcY * cLinkGdc[li];

                    incoming[k][p] = cleaned;
                    sumIn += cleaned;
                }
                nodePressure[k] = 0.4 * sumIn; // (2/5) * sum_{j != k} v_{j -> k}
            }

            // Step B: Isotropic Householder scattering + source injection + wall->mic binaural tap
            for (int k = 0; k < kNumWalls; ++k) {
                const size_t ku = static_cast<size_t>(k);
                const double sL = sdnSrcL.read(cSrcWallDelay[ku]);
                const double sR = sdnSrcR.read(cSrcWallDelay[ku]);
                const double srcAtWall = (sL * cWallSrcWL[ku] + sR * cWallSrcWR[ku]) * cSrcWallGain[ku];
                const double inj = srcAtWall * 0.24;

                const double pNode = nodePressure[k];
                for (int p = 0; p < 5; ++p) {
                    const size_t outLi = static_cast<size_t>(k * 5 + p);
                    // Strictly lossless Householder S = (2/5)*1*1^T - I + wall source injection
                    interWall[outLi].write(pNode - incoming[k][p] + inj);
                }

                // Propagate wall node pressure to stereo binaural ears with exact ITD + ILD
                wallToMic[ku].write(pNode);
                const double tapMicL = wallToMic[ku].read(cWallMicDelayL[ku]);
                const double tapMicR = wallToMic[ku].read(cWallMicDelayR[ku]);
                meshL += tapMicL * cWallPanCos[ku];
                meshR += tapMicR * cWallPanSin[ku];
                couplingSum += pNode;
            }
            meshL *= 0.46;
            meshR *= 0.46;
            prevMeshEnabled = true;
        } else if (prevMeshEnabled) {
            sdnSrcL.reset(); sdnSrcR.reset();
            for (int k = 0; k < kNumWalls; ++k) wallToMic[static_cast<size_t>(k)].reset();
            for (int i = 0; i < kNumLinks; ++i) {
                const size_t li = static_cast<size_t>(i);
                interWall[li].reset();
                linkApState[li] = 0.0;
                linkLpState[li] = 0.0;
                linkDcX[li] = 0.0;
                linkDcY[li] = 0.0;
            }
            prevMeshEnabled = false;
        }

        const double erPresence = erMix * (0.45 + 0.55 * bodyTailPresence);

        if (ex.bodyTopology == 0) {
            // PARALLEL topology (default): Coupled Body processes Direct + ER + SDN Mesh
            const double bodySrcL = directL + erL * (0.55 * erPresence) + meshL * (0.35 * bodyTailPresence);
            const double bodySrcR = directR + erR * (0.55 * erPresence) + meshR * (0.35 * bodyTailPresence);
            computeBodyModes(bodySrcL, bodySrcR, bodyL, bodyR);
        }

        const double bodyActivity = std::clamp(0.12 + 0.50 * coupling + 0.38 * bodyTailPresence, 0.0, 1.0);
        const double bodyMix = std::clamp((0.25 + 0.45 * dy + 0.25 * coupling) * bodyActivity, 0.0, 0.92);
        const double dryKeep = std::clamp(0.96 - 0.56 * dy * bodyActivity, 0.24, 0.98);

        // Shared 24-Mode Passive Sympathetic String Resonator Bank (active on wooden acoustic plucked strings!)
        // Driven by bridge/body input with frequency-dependent coupling & independently decaying narrow-Q modes
        // so harp arpeggios and guitar chords build genuine living sympathetic resonance.
        double sympBankL = 0.0, sympBankR = 0.0;
        const double autoSympGate = (ex.resonatorFamily == 0)
            ? std::clamp((ex.commutedBodyMix - 0.50) / 0.14, 0.0, 1.0)
            : 0.0;
        const double sympGate = (sympBankOverrideMix >= 0.0) ? sympBankOverrideMix : autoSympGate;
        const double sympActive = (ex.enableBodyModes && ex.enableSympBridge)
            ? ((1.0 - space) * woodAmt * sympGate * std::clamp(coupling * 1.15 + fb * 0.45, 0.0, 1.0))
            : 0.0;
        if (sympActive > 1.0e-4) {
            const double undampedDecayCtrl = std::clamp(0.55 + 0.75 * coupling + 0.55 * fb, 0.45, 1.85);
            if ((updateCoeffs || !sympBankValid)
                && (std::abs(undampedDecayCtrl - cSympKeyDecay) > 1.0e-4
                    || std::abs(stereo - cSympKeyStereo) > 1.0e-4
                    || sympBankDamped != cSympKeyDamped
                    || !sympBankValid)) {
                sympBankValid = true;
                cSympKeyDecay = undampedDecayCtrl;
                cSympKeyStereo = stereo;
                cSympKeyDamped = sympBankDamped;
                constexpr double kLn1000 = 6.907755278982137;
                for (int m = 0; m < kSympModes; ++m) {
                    const size_t mi = static_cast<size_t>(m);
                    const double fHz = kSympHz[mi];
                    const double w = kTwoPi * fHz / sampleRate;
                    cSympCos[mi] = std::cos(w);
                    cSympSin[mi] = std::sin(w);
                    // Lower strings ring longer; upper octave strings decay naturally faster
                    const double pitchT60 = std::pow(220.0 / fHz, 0.48);
                    const double t60Undamped = std::clamp(1.15 * undampedDecayCtrl * pitchT60, 0.045, 2.80);
                    const double rUndamped = std::exp(-kLn1000 / (t60Undamped * sampleRate));
                    // Damping shortens recurrence radius ONLY — never boosts (1 - r) excitation drive!
                    if (sympBankDamped) {
                        const double t60Damped = std::clamp(1.15 * 0.08 * pitchT60, 0.045, 0.14);
                        cSympRad[mi] = std::exp(-kLn1000 / (t60Damped * sampleRate));
                    } else {
                        cSympRad[mi] = rUndamped;
                    }
                    // Frequency-dependent bridge coupling: peaks in warm low-mid (130..350 Hz), gentler in upper octave
                    const double freqCoup = (m < 12) ? 1.0 : 0.78;
                    // SR-invariant narrow-Q normalization computed strictly from undamped radius
                    cSympDrive[mi] = (1.0 - rUndamped) * 1.95 * freqCoup;
                    const double pan = (((m & 1) ? 1.0 : -1.0) * (0.22 + 0.35 * (static_cast<double>(m % 6) / 5.0))) * stereo;
                    const double ang = (pan + 1.0) * 0.25 * kPi;
                    cSympPanL[mi] = std::cos(ang);
                    cSympPanR[mi] = std::sin(ang);
                }
            }
            const double sympIn = std::tanh((0.5 * (inL + inR) * 0.78 + 0.5 * (bodyL + bodyR) * 0.35) * 0.95);
            double sL = 0.0, sR = 0.0;
            for (int m = 0; m < kSympModes; ++m) {
                const size_t mi = static_cast<size_t>(m);
                const double re = sympRe[mi], im = sympIm[mi], r = cSympRad[mi];
                const double nRe = flushDenormal(r * (cSympCos[mi] * re - cSympSin[mi] * im) + sympIn * cSympDrive[mi]);
                const double nIm = flushDenormal(r * (cSympSin[mi] * re + cSympCos[mi] * im));
                sympRe[mi] = nRe;
                sympIm[mi] = nIm;
                sL += nRe * cSympPanL[mi];
                sR += nRe * cSympPanR[mi];
            }
            // Scale cleanly by coupling & harp/guitar body energy (lush on harp arpeggios, intimate on guitar chords)
            const double sympOutGain = sympActive * (0.68 + 0.12 * coupling);
            sympBankL = sL * sympOutGain;
            sympBankR = sR * sympOutGain;
            prevSympActive = true;
        } else if (prevSympActive) {
            sympRe.fill(0.0);
            sympIm.fill(0.0);
            prevSympActive = false;
        }

        // Explicit user mix of Direct Mic and 6-Wall Early Reflections (ER) alongside resonant 3D Body & SDN!
        const double erOutGain = erPresence * (0.50 + 0.50 * bodyMix) * perspErMult;
        const double sdnPerspFloor = perspModified ? (0.24 * std::max(0.0, (micPersp - 0.50) * 2.0)) : 0.0;
        const double sdnTailGain = (0.45 * std::max(bodyTailPresence, sdnPerspFloor)) * perspSdnMult;
        double outL = directL * dryKeep + erL * erOutGain + (bodyL * perspBodyRadMult + meshL * sdnTailGain) * bodyMix + sympBankL;
        double outR = directR * dryKeep + erR * erOutGain + (bodyR * perspBodyRadMult + meshR * sdnTailGain) * bodyMix + sympBankR;

        // Studio Clarity EQ (Low-mid scoop + true monotonic Cytomic TPT High-Shelf)
        if (ex.enableClarityEq) {
            if (updateCoeffs || !eqCoeffsValid) {
                eqCoeffsValid = true;
                lowMidCutL.setParams(std::clamp(ex.eqScoopHz, 80.0, 1200.0), 0.90, sampleRate);
                lowMidCutR.copyCoeffsFrom(lowMidCutL);
                const double airGain = 1.0 + std::clamp(ex.eqAirBoost, 0.0, 1.2);
                airShelfL.setHighShelf(std::clamp(ex.eqAirHz, 1400.0, 0.44 * sampleRate), 0.7071067811865476, airGain, sampleRate);
                airShelfR.copyCoeffsFrom(airShelfL);
            }

            const double scoopAmt = std::clamp(ex.eqScoopDepth, 0.0, 0.95);
            outL -= lowMidCutL.processBandpass(outL) * lowMidCutL.k * scoopAmt;
            outR -= lowMidCutR.processBandpass(outR) * lowMidCutR.k * scoopAmt;
            outL = airShelfL.processHighShelf(outL);
            outR = airShelfR.processHighShelf(outR);
            prevClarityEqEnabled = true;
        } else if (prevClarityEqEnabled) {
            lowMidCutL.reset(); lowMidCutR.reset();
            airShelfL.reset(); airShelfR.reset();
            prevClarityEqEnabled = false;
        }

        // Patched Sympathetic Coupling Return source (ALL 3 modes smoothly tanh-bounded for stability!)
        double sympRet = 0.0;
        if (ex.sympSource == 1) {
            sympRet = std::tanh(0.5 * (bodyL + bodyR)) * (0.28 * std::max(0.25, bodyTailPresence));
        } else if (ex.sympSource == 2) {
            sympRet = std::tanh(0.5 * (outL + outR)) * (0.22 * std::max(0.25, bodyTailPresence));
        } else {
            sympRet = std::tanh(couplingSum * 0.44 + 0.5 * (sympBankL + sympBankR) * 0.65) * (0.36 * bodyTailPresence);
        }

        return {
            outL,
            outR,
            sympRet,
            micX,
            micY,
            0.5 * (std::abs(erL) + std::abs(erR)),
            0.5 * (std::abs(bodyL) + std::abs(bodyR))
        };
    }
};

} // namespace chimerax::dsp
