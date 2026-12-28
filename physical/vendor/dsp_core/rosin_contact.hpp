#pragma once
#include "dsp_utils.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace chimerax::dsp {

// Reduced thermal contact. Woodhouse, Acta Acustica 89 (2003), Eq. 1,
// Fig. 3 and Table I. Parameters describe a representative rosin interface,
// not a direct measurement of the player's bow. All inputs in SI units.
struct RosinContact {
    double rise = 0.0; // K above ambient
    struct Pole { double decay = 0.0, conductance = 0.0, state = 0.0; };
    std::array<Pole, 4> diffusion{};
    double heatCapacityRate = 0.0;
    static constexpr double arealCapacity = 1010.0 * 250.0 * 1.0e-6; // J/(m² K)

    void prepare(double rate) noexcept {
        heatCapacityRate = arealCapacity * rate;
        // Passive approximation to (e_string + e_bow) sqrt(s) per unit area.
        // Log-spaced quadrature of 2/pi * integral s/(s+x²) dx.
        double x = 5.0;
        for (auto& p : diffusion) {
            p.decay = rate / (rate + x*x);
            p.conductance = (2050.0 + 450.0) * (2.0 / kPi) * std::log(5.0) * x * p.decay;
            x *= 5.0;
        }
    }

    void reset() noexcept {
        rise = 0.0;
        for (auto& p : diffusion) p.state = 0.0;
    }

    [[nodiscard]] double coefficient() const noexcept {
        // Piecewise linear approximation to the inferred softening curve.
        return rise < 30.0 ? 1.20 - 0.017 * rise : std::max(0.35, 0.69 - 0.024 * (rise - 30.0));
    }

    void advance(double normal, double force, double slip) noexcept {
        // Constant mean pressure, 250 um radius at 1 N. Retain a small
        // cooling area during lift. Backward Euler for all thermal losses.
        const double radius = 0.00025 * std::sqrt(std::max(0.01, normal));
        const double area = kPi * radius * radius;
        const double flux = std::max(0.0, force * slip) / area;
        double rhs = heatCapacityRate * rise + flux;
        // Fitted effective loss to replenished bow hair (W/m²/K).
        // Diffusion alone keeps a stationary patch hot throughout the stroke.
        constexpr double renewal = 18000.0;
        double lhs = heatCapacityRate + renewal + arealCapacity * std::abs(slip) * radius / area;
        for (const auto& p : diffusion) {
            lhs += p.conductance;
            rhs += p.conductance * p.state;
        }
        rise = flushDenormal(std::clamp(rhs / lhs, 0.0, 160.0));
        for (auto& p : diffusion)
            p.state = flushDenormal(p.decay * p.state + (1.0 - p.decay) * rise);
    }
};
} // namespace chimerax::dsp
