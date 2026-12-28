#pragma once
#include "tenor_modes.hpp"
#include "zdf_svf.hpp"
#include <array>

namespace chimerax::dsp {

// A small positive-real series correction to the delay-line bore. The resonances
// are fitted to the unloaded horn. Keep their physical frequencies fixed during
// jaw vibrato. The waveguide supplies the bulk load and the playable tuning.
struct TenorLoad {
    std::array<ZdfSvf, 4> mode{};
    std::array<double, 4> resistance{};
    int key = -1;
    double rate = 0.0, direct = 0.0;
    ZdfSvf portMode, portDamping;
    double portGain = 0.0, portCenter = 0.0, portWidth = 0.0;
    double radiationHz = 0.0;

    // Interpolate the radiated sound over pad travel. Keep this outside
    // the bore feedback loop so the new note speaks at the requested pitch.
    void updateRadiation(double hz, double center, double width, double gain, double alpha) noexcept {
        if (radiationHz == 0.0) alpha = 1.0;
        radiationHz += alpha * (hz - radiationHz);
        portCenter += alpha * (center - portCenter);
        portWidth += alpha * (width - portWidth);
        portGain += alpha * (gain - portGain);
        portMode.setParams(portCenter, portCenter / portWidth, rate);
        portDamping.setParams(portCenter, 1.55, rate);
    }

    void tune(int midi, double sr) noexcept {
        const int next = std::clamp(midi, 44, 76);
        if (key == next && std::abs(rate - sr) < 1.e-8) return;
        key = next;
        rate = sr;
        direct = 0.0;
        for (size_t i = 0; i < mode.size(); ++i) {
            auto& m = mode[i];
            const auto& fit = tenorModes[key - 44][i];
            // Normalize to a nominal mouthpiece wave impedance of 3 MPa s/m³.
            // Retain a small fraction since the delay loop already models the bore.
            const double r = fit.resistance * 0.003 / 3.0;
            const double old = resistance[i] * m.k * m.a1 / std::max(m.a2, 1.e-12);
            m.setParams(fit.hz, fit.hz / fit.bandwidth, sr);
            const double weight = r * m.k * m.a1 / m.a2;
            const double scale = std::sqrt(old / weight);
            m.s1 *= scale;
            m.s2 *= scale;
            resistance[i] = r;
            direct += r * m.k * m.a2;
        }
    }

    double history() const noexcept {
        double p = 0;
        for (size_t i = 0; i < mode.size(); ++i) {
            const auto& m = mode[i];
            p += resistance[i] * m.k * (m.a1 * m.s1 - m.a2 * m.s2);
        }
        return p;
    }

    double commit(double flow) noexcept {
        double p = 0;
        for (size_t i = 0; i < mode.size(); ++i)
            p += resistance[i] * mode[i].k * mode[i].processBandpass(flow);
        return p;
    }
};
} // namespace chimerax::dsp
