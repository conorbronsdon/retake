#pragma once
#include "dsp_utils.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace chimerax::dsp {

// A normalized pressure port shared by the brass models. The mode shapes
// and reference length belong to the instrument, never to the played note.
struct BrassMode { double hz, q, peak; };

template<std::size_t N>
struct BrassImpedance {
    struct Section {
        double g{}, a{}, b{}, c{}, x{}, y{};
        double pressure{}; // Mid-step pressure, available to the bell after push().

        [[nodiscard]] double history() const noexcept { return a * (x - g * y); }
        [[nodiscard]] double energy() const noexcept { return .25 * (x * x + y * y); }
    };
    std::array<Section, N> sections{};
    double direct{};

    // A valve switch changes the effective length. Keep the wave in the
    // common length measured from the lips. Approximate the mode shapes
    // there by energy-normalized cosines (pressure) and sines (velocity).
    // Their overlap integrals reduce to a sum and difference of two sincs.
    // Shortening discards the distal segment. Lengthening uses the transpose,
    // equivalent to extending by silence. Both are contractions.
    void moveValve(double oldHz, double newHz) noexcept {
        if (oldHz == newHz || oldHz <= 0. || newHz <= 0.) return;
        const bool shorter = oldHz < newHz;
        const double ratio = std::min(oldHz, newHz) / std::max(oldHz, newHz);
        const double scale = std::sqrt(ratio);
        std::array<double, N> pressure{}, velocity{};
        for (std::size_t m = 0; m < N; ++m) {
            const double z = (m + 1) * ratio;
            // sin(pi * (z ± n)) = (-1)^n sin(pi * z), for integer n.
            const double sine = std::sin(kPi * z) / kPi;
            for (std::size_t n = 0; n < N; ++n) {
                const double k = n + 1;
                const double s = n % 2 ? sine : -sine;
                const double a = std::abs(z - k) < 1.e-10 ? 1. : s / (z - k);
                const double b = s / (z + k);
                const auto& from = sections[shorter ? m : n];
                const auto j = shorter ? n : m;
                pressure[j] += (a + b) * from.x;
                velocity[j] += (a - b) * from.y;
            }
        }
        for (std::size_t i = 0; i < N; ++i) {
            sections[i].x = flushDenormal(scale * pressure[i]);
            sections[i].y = flushDenormal(scale * velocity[i]);
        }
    }

    // Each positive-real section has normalized impedance peak*k*s/(s*s+k*s+1).
    // Trapezoidal integration with individual prewarping. Updating the
    // coefficients leaves the normalized energy coordinates untouched.
    void tuneModes(double rate, double scale, const std::array<BrassMode, N>& modes) noexcept {
        direct = 0.;
        for (std::size_t i = 0; i < N; ++i) {
            auto& s = sections[i];
            const auto& m = modes[i];
            const double k = 1. / m.q;
            s.g = std::tan(kPi * std::min(m.hz * scale, .49 * rate) / rate);
            s.a = 1. / (1. + s.g * (s.g + k));
            s.c = std::sqrt(m.peak * k * s.g);
            s.b = s.c * s.a;
            direct += s.b * s.c;
        }
    }

    // Instantaneous mouthpiece pressure = history() + direct * flow.
    [[nodiscard]] double history() const noexcept {
        double p = 0.;
        for (const auto& s : sections) p += s.c * s.history();
        return p;
    }

    // Change in total energy = pressure * flow - sum(g * k * v^2).
    void push(double flow) noexcept {
        for (auto& s : sections) {
            const double v = s.history() + s.b * flow;
            s.pressure = s.c * v;
            s.x = flushDenormal(2. * v - s.x);
            s.y = flushDenormal(s.y + 2. * s.g * v);
        }
    }
};

} // namespace chimerax::dsp
