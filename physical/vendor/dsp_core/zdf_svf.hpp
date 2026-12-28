#pragma once
#include "dsp_utils.hpp"
#include <algorithm>
#include <cmath>

namespace chimerax::dsp {

// Double-precision Cytomic / Zavalishin TPT Zero-Delay Feedback State Variable Filter
// Unconditionally stable for all static fc in (5 Hz, 0.49 * fs) and Q >= 0.05.
struct ZdfSvf {
    double s1 = 0.0;
    double s2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
    double a3 = 0.0;
    double k = 1.0;
    double m0 = 1.0;
    double m1 = 0.0;
    double m2 = 0.0;

    void reset() noexcept {
        s1 = 0.0;
        s2 = 0.0;
    }

    void copyCoeffsFrom(const ZdfSvf& other) noexcept {
        a1 = other.a1;
        a2 = other.a2;
        a3 = other.a3;
        k  = other.k;
        m0 = other.m0;
        m1 = other.m1;
        m2 = other.m2;
    }

    void setParams(double cutoffHz, double q, double sampleRate) noexcept {
        const double safeSr = std::max(sampleRate, 8000.0);
        const double fc = std::clamp(cutoffHz, 5.0, 0.49 * safeSr);
        const double g = std::tan(kPi * fc / safeSr);
        k = 1.0 / std::max(q, 0.05);
        a1 = 1.0 / (1.0 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        m0 = 1.0;
        m1 = 0.0;
        m2 = 0.0;
    }

    // Cytomic TPT monotonic High-Shelf (Q = 0.70710678 gives strictly monotonic Butterworth shelf, zero dip)
    // linearGain = HF linear amplitude gain (> 0), DC gain = 1.0, midpoint gain at cutoffHz = sqrt(linearGain).
    void setHighShelf(double cutoffHz, double q, double linearGain, double sampleRate) noexcept {
        const double safeSr = std::max(sampleRate, 8000.0);
        const double fc = std::clamp(cutoffHz, 5.0, 0.49 * safeSr);
        const double gain = std::clamp(linearGain, 1.0e-3, 16.0);
        const double A = std::sqrt(gain);
        const double g = std::tan(kPi * fc / safeSr) * std::sqrt(A);
        k = 1.0 / std::max(q, 0.05);
        a1 = 1.0 / (1.0 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        m0 = gain;
        m1 = k * A * (1.0 - A);
        m2 = 1.0 - gain;
    }

    struct Outputs {
        double lp;
        double bp;
        double hp;
    };

    [[nodiscard]] Outputs processAll(double v0) noexcept {
        const double v3 = v0 - s2;
        const double v1 = a1 * s1 + a2 * v3;
        const double v2 = s2 + a2 * s1 + a3 * v3;
        const double vhp = v0 - k * v1 - v2;
        s1 = flushDenormal(2.0 * v1 - s1);
        s2 = flushDenormal(2.0 * v2 - s2);
        return { v2, v1, vhp };
    }

    [[nodiscard]] double processLowpass(double v0) noexcept {
        return processAll(v0).lp;
    }

    [[nodiscard]] double processBandpass(double v0) noexcept {
        return processAll(v0).bp;
    }

    [[nodiscard]] double processHighpass(double v0) noexcept {
        return processAll(v0).hp;
    }

    [[nodiscard]] double processHighShelf(double v0) noexcept {
        const double v3 = v0 - s2;
        const double v1 = a1 * s1 + a2 * v3;
        const double v2 = s2 + a2 * s1 + a3 * v3;
        s1 = flushDenormal(2.0 * v1 - s1);
        s2 = flushDenormal(2.0 * v2 - s2);
        return m0 * v0 + m1 * v1 + m2 * v2;
    }
};

} // namespace chimerax::dsp
