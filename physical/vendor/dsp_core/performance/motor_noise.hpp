#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "../dsp_utils.hpp"

namespace chimera::perf {

#ifndef CHIMERA_PERF_FINITE_HELPERS
#define CHIMERA_PERF_FINITE_HELPERS
namespace detail {

[[nodiscard]] inline double finiteOr(double x, double fallback) noexcept {
    return std::isfinite(x) ? x : fallback;
}

[[nodiscard]] inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
    return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
}

[[nodiscard]] inline bool isPositiveFinite(double x) noexcept {
    return std::isfinite(x) && (x > 0.0);
}

} // namespace detail
#endif

// Deterministic unit-variance standard normal N(0, 1) generator using Box-Muller
// backed by chimerax::dsp::XorShift64 (zero global state, bit-exact replay).
struct GaussianRng {
    chimerax::dsp::XorShift64 rng;
    bool hasSpare = false;
    double spare = 0.0;

    void seed(uint64_t s) noexcept {
        rng.seed(s);
        hasSpare = false;
        spare = 0.0;
    }

    // Exact N(0, 1) sample (clamped only at +-6 sigma to guarantee finite bounds).
    [[nodiscard]] double nextNormal() noexcept {
        if (hasSpare) {
            hasSpare = false;
            return spare;
        }

        // 53-bit uniform strictly inside (0, 1) so log(u1) is always finite.
        constexpr double kInv2Pow53 = 1.0 / 9007199254740992.0;
        const double u1 = (static_cast<double>(rng.nextU64() >> 11) + 0.5) * kInv2Pow53;
        const double u2 = static_cast<double>(rng.nextU64() >> 11) * kInv2Pow53;

        const double mag = std::sqrt(-2.0 * std::log(u1));
        const double angle = chimerax::dsp::kTwoPi * u2;
        const double z0 = std::clamp(mag * std::cos(angle), -6.0, 6.0);
        const double z1 = std::clamp(mag * std::sin(angle), -6.0, 6.0);

        spare = z1;
        hasSpare = true;
        return z0;
    }
};

// Exact discrete Ornstein-Uhlenbeck process:
//   a = exp(-dt / tau)
//   x_{n+1} = a * x_n + sigma * sqrt(1 - a^2) * eps_n,   eps_n ~ N(0, 1)
//
// Stationary mean = 0, stationary variance = sigma^2 identically for ANY dt > 0
// (exact invariance across 44.1 / 48 / 96 / 192 kHz and control rates).
struct OrnsteinUhlenbeck {
    double state = 0.0;
    double tau = 0.1;     // correlation time constant in seconds
    double sigma = 1.0;   // stationary standard deviation

    void configure(double tauSeconds, double stationarySigma = 1.0) noexcept {
        tau = detail::finiteClamp(tauSeconds, 1.0e-5, 1.0e6, 0.1);
        sigma = detail::finiteClamp(stationarySigma, 0.0, 1.0e6, 0.0);
    }

    void reset(double initialValue = 0.0) noexcept {
        state = chimerax::dsp::flushDenormal(detail::finiteOr(initialValue, 0.0));
    }

    // Advance one step with explicit dt and standard normal eps ~ N(0, 1).
    [[nodiscard]] double step(double dt, double eps) noexcept {
        if (!detail::isPositiveFinite(dt)) {
            return state;
        }
        if (!std::isfinite(sigma) || sigma <= 0.0) {
            state = 0.0;
            return 0.0;
        }
        const double safeTau = detail::finiteClamp(tau, 1.0e-5, 1.0e6, 0.1);
        const double safeEps = detail::finiteClamp(eps, -6.0, 6.0, 0.0);
        const double a = std::exp(-dt / safeTau);
        // -expm1(-2*dt/tau) = 1 - a^2 without catastrophic cancellation when dt << tau
        const double oneMinusA2 = std::max(0.0, -std::expm1(-2.0 * dt / safeTau));
        const double innovation = sigma * std::sqrt(oneMinusA2);
        const double nextState = a * state + innovation * safeEps;
        state = chimerax::dsp::flushDenormal(detail::finiteOr(nextState, 0.0));
        return state;
    }

    // Convenience overload drawing eps from a GaussianRng.
    [[nodiscard]] double step(double dt, GaussianRng& rng) noexcept {
        if (!detail::isPositiveFinite(dt)) {
            return state;
        }
        if (!std::isfinite(sigma) || sigma <= 0.0) {
            state = 0.0;
            return 0.0;
        }
        return step(dt, rng.nextNormal());
    }
};

// 3-timescale hierarchical human motor noise:
//   Fast   (1 - 30 ms):    neuromuscular micro-tremor / contact jitter
//   Medium (30 - 500 ms):  wrist / embouchure / finger corrections
//   Slow   (0.5 - 8.0 s):  arm / breath / posture drift
// Strictly returns 0.0 when amount <= 0.0.
struct HierarchicalMotorNoise {
    GaussianRng rng;
    OrnsteinUhlenbeck fast;
    OrnsteinUhlenbeck medium;
    OrnsteinUhlenbeck slow;

    // Weights normalized so wFast^2 + wMedium^2 + wSlow^2 = 1.0 (unit stationary variance)
    double wFast = 0.30;
    double wMedium = 0.55;
    double wSlow = 0.7794228634059948;  // sqrt(1 - 0.30^2 - 0.55^2)
    double lastValue = 0.0;

    HierarchicalMotorNoise() noexcept {
        configure(0.010, 0.160, 2.50, 0.30, 0.55, 0.78);
    }

    void configure(double fastTauSec,
                   double mediumTauSec,
                   double slowTauSec,
                   double weightFast = 0.30,
                   double weightMedium = 0.55,
                   double weightSlow = 0.78) noexcept {
        fast.configure(detail::finiteClamp(fastTauSec, 0.001, 0.030, 0.010), 1.0);
        medium.configure(detail::finiteClamp(mediumTauSec, 0.030, 0.500, 0.160), 1.0);
        slow.configure(detail::finiteClamp(slowTauSec, 0.500, 8.000, 2.500), 1.0);

        const double wf = detail::finiteClamp(weightFast, 0.0, 1.0e6, 0.0);
        const double wm = detail::finiteClamp(weightMedium, 0.0, 1.0e6, 0.0);
        const double ws = detail::finiteClamp(weightSlow, 0.0, 1.0e6, 0.0);
        const double norm = std::sqrt(wf * wf + wm * wm + ws * ws);
        if (norm > 1.0e-12) {
            wFast = wf / norm;
            wMedium = wm / norm;
            wSlow = ws / norm;
        } else {
            wFast = 0.0;
            wMedium = 0.0;
            wSlow = 0.0;
        }
    }

    void reset(uint64_t seed = 0xA0761D6478BD642FULL) noexcept {
        rng.seed(seed);
        fast.reset(0.0);
        medium.reset(0.0);
        slow.reset(0.0);
        lastValue = 0.0;
    }

    // Advances all 3 timescales by dt and returns combined noise scaled by amount.
    // Strictly 0.0 when amount <= 0.0 or nonfinite.
    [[nodiscard]] double step(double dt, double amount = 1.0) noexcept {
        if (!detail::isPositiveFinite(dt) || !detail::isPositiveFinite(amount)) {
            lastValue = 0.0;
            return 0.0;
        }
        const double f = fast.step(dt, rng);
        const double m = medium.step(dt, rng);
        const double s = slow.step(dt, rng);
        lastValue = chimerax::dsp::flushDenormal(
            detail::finiteOr(amount * (wFast * f + wMedium * m + wSlow * s), 0.0));
        return lastValue;
    }
};

// -----------------------------------------------------------------------------
// Correlated Biomechanical Motor Noise Projections
// Each family projects underlying physiological noise axes through a fixed
// row-normalized correlation matrix so coupled physical gestures move together.
// All strictly return zeros when amount <= 0.0.
// -----------------------------------------------------------------------------

struct BowNoiseOutput {
    double velocity = 0.0;  // bow speed perturbation
    double pressure = 0.0;  // bow force perturbation
    double beta = 0.0;      // bridge-to-fingerboard contact position perturbation
};

// Correlated bow-arm motor noise:
//   4 biomechanical axes: arm (slow), wrist (medium), finger (medium-fast), contact (fast)
//   -> 3 physical bow controls: (velocity, pressure, beta)
struct BowMotorNoise {
    GaussianRng rng;
    OrnsteinUhlenbeck arm;      // slow (~2.2 s)
    OrnsteinUhlenbeck wrist;    // medium (~0.22 s)
    OrnsteinUhlenbeck finger;   // medium-fast (~0.055 s)
    OrnsteinUhlenbeck contact;  // fast (~0.008 s)

    BowMotorNoise() noexcept {
        arm.configure(2.20, 1.0);
        wrist.configure(0.22, 1.0);
        finger.configure(0.055, 1.0);
        contact.configure(0.008, 1.0);
    }

    void reset(uint64_t seed = 0xB071C0DE12345678ULL) noexcept {
        rng.seed(seed);
        arm.reset(0.0);
        wrist.reset(0.0);
        finger.reset(0.0);
        contact.reset(0.0);
    }

    [[nodiscard]] BowNoiseOutput step(double dt, double amount = 1.0) noexcept {
        if (!detail::isPositiveFinite(dt) || !detail::isPositiveFinite(amount)) {
            return BowNoiseOutput{};
        }

        const double a = arm.step(dt, rng);
        const double w = wrist.step(dt, rng);
        const double f = finger.step(dt, rng);
        const double c = contact.step(dt, rng);

        // Row-normalized 3x4 projection matrix (each row has L2 norm = 1.0)
        // Velocity: strongly arm + wrist, slight finger opposing, light contact
        constexpr double kVelNorm = 0.7599342076785332;   // sqrt(0.65^2 + 0.35^2 + 0.10^2 + 0.15^2)
        constexpr double kPrsNorm = 0.7314369419163897;   // sqrt(0.45^2 + 0.30^2 + 0.45^2 + 0.20^2)
        constexpr double kBetNorm = 0.7664854858377946;   // sqrt(0.20^2 + 0.35^2 + 0.35^2 + 0.55^2)

        BowNoiseOutput out;
        out.velocity = chimerax::dsp::flushDenormal(
            amount * (0.65 * a + 0.35 * w - 0.10 * f + 0.15 * c) / kVelNorm);
        out.pressure = chimerax::dsp::flushDenormal(
            amount * (0.45 * a + 0.30 * w + 0.45 * f + 0.20 * c) / kPrsNorm);
        out.beta = chimerax::dsp::flushDenormal(
            amount * (0.20 * a - 0.35 * w + 0.35 * f + 0.55 * c) / kBetNorm);
        return out;
    }
};

struct WindNoiseOutput {
    double breathPressure = 0.0;
    double embouchure = 0.0;
    double tongueAperture = 0.0;
};

// Correlated wind/brass motor noise:
//   3 biomechanical axes: diaphragm (slow), embouchure (medium), tongue (fast)
//   -> (breathPressure, embouchure, tongueAperture)
struct WindMotorNoise {
    GaussianRng rng;
    OrnsteinUhlenbeck diaphragm;   // slow (~2.4 s)
    OrnsteinUhlenbeck embouchure;  // medium (~0.18 s)
    OrnsteinUhlenbeck tongue;      // fast (~0.012 s)

    WindMotorNoise() noexcept {
        diaphragm.configure(2.40, 1.0);
        embouchure.configure(0.18, 1.0);
        tongue.configure(0.012, 1.0);
    }

    void reset(uint64_t seed = 0xC1D2E3F405162738ULL) noexcept {
        rng.seed(seed);
        diaphragm.reset(0.0);
        embouchure.reset(0.0);
        tongue.reset(0.0);
    }

    [[nodiscard]] WindNoiseOutput step(double dt, double amount = 1.0) noexcept {
        if (!detail::isPositiveFinite(dt) || !detail::isPositiveFinite(amount)) {
            return WindNoiseOutput{};
        }

        const double d = diaphragm.step(dt, rng);
        const double e = embouchure.step(dt, rng);
        const double t = tongue.step(dt, rng);

        // Row-normalized 3x3 projection matrix (L2 norm = 1.0 per row)
        constexpr double kPrsNorm = 0.8860022573334675;  // sqrt(0.85^2 + 0.20^2 + 0.15^2)
        constexpr double kEmbNorm = 0.8746427842267951;  // sqrt(0.25^2 + 0.80^2 + 0.25^2)
        constexpr double kTngNorm = 0.8139410298049853;  // sqrt(0.10^2 + 0.30^2 + 0.75^2)

        WindNoiseOutput out;
        out.breathPressure = chimerax::dsp::flushDenormal(
            amount * (0.85 * d + 0.20 * e + 0.15 * t) / kPrsNorm);
        out.embouchure = chimerax::dsp::flushDenormal(
            amount * (0.25 * d + 0.80 * e + 0.25 * t) / kEmbNorm);
        out.tongueAperture = chimerax::dsp::flushDenormal(
            amount * (0.10 * d + 0.30 * e + 0.75 * t) / kTngNorm);
        return out;
    }
};

struct PluckNoiseOutput {
    double strikePosition = 0.0;
    double pluckForce = 0.0;
    double plectrumAngle = 0.0;
};

// Correlated pluck/percussion hand motor noise:
//   3 biomechanical axes: hand (slow), finger (medium), angle (fast)
//   -> (strikePosition, pluckForce, plectrumAngle)
struct PluckMotorNoise {
    GaussianRng rng;
    OrnsteinUhlenbeck hand;    // slow (~1.6 s)
    OrnsteinUhlenbeck finger;  // medium (~0.14 s)
    OrnsteinUhlenbeck angle;   // fast (~0.015 s)

    PluckMotorNoise() noexcept {
        hand.configure(1.60, 1.0);
        finger.configure(0.14, 1.0);
        angle.configure(0.015, 1.0);
    }

    void reset(uint64_t seed = 0xD4E5F60718293A4BULL) noexcept {
        rng.seed(seed);
        hand.reset(0.0);
        finger.reset(0.0);
        angle.reset(0.0);
    }

    [[nodiscard]] PluckNoiseOutput step(double dt, double amount = 1.0) noexcept {
        if (!detail::isPositiveFinite(dt) || !detail::isPositiveFinite(amount)) {
            return PluckNoiseOutput{};
        }

        const double h = hand.step(dt, rng);
        const double f = finger.step(dt, rng);
        const double a = angle.step(dt, rng);

        // Row-normalized 3x3 projection matrix (L2 norm = 1.0 per row)
        constexpr double kPosNorm = 0.8774964387392122;  // sqrt(0.80^2 + 0.30^2 + 0.20^2)
        constexpr double kFrcNorm = 0.8645808232895291;  // sqrt(0.35^2 + 0.75^2 + 0.25^2)
        constexpr double kAngNorm = 0.8645808232895291;  // sqrt(0.25^2 + 0.35^2 + 0.75^2)

        PluckNoiseOutput out;
        out.strikePosition = chimerax::dsp::flushDenormal(
            amount * (0.80 * h + 0.30 * f + 0.20 * a) / kPosNorm);
        out.pluckForce = chimerax::dsp::flushDenormal(
            amount * (0.35 * h + 0.75 * f + 0.25 * a) / kFrcNorm);
        out.plectrumAngle = chimerax::dsp::flushDenormal(
            amount * (0.25 * h + 0.35 * f + 0.75 * a) / kAngNorm);
        return out;
    }
};

} // namespace chimera::perf
