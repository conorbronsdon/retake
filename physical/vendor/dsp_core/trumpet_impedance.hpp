#pragma once
#include "brass_impedance.hpp"

namespace chimerax::dsp {

// Dimensionless input impedance. Measured open Yamaha YTR1335 modes from
// Silva et al., MoReeSC, Eq. 19 and Table 2, https://www.ibew.org.uk/dvarch/DV05630.pdf#page=11
// The extensions are a length approximation for the other valve positions.
struct TrumpetImpedance : BrassImpedance<12> {
    using Mode = BrassMode;
    static constexpr std::array<Mode, 12> modes{{
        {  88.16, 18.6, 58.12}, { 237.16, 29.0, 38.20}, { 353.89, 33.5, 48.22},
        { 473.80, 35.7, 59.72}, { 591.29, 38.0, 62.53}, { 706.70, 38.0, 61.88},
        { 820.30, 37.7, 45.12}, { 932.05, 36.9, 27.80}, {1054.77, 34.9, 14.12},
        {1173.35, 31.1,  6.54}, {1284.21, 32.3,  3.39}, {1397.63,  1.1,  1.46}
    }};
    static constexpr double openHz = 116.54094037952248; // B-flat 2
    void tune(double rate, double fundamental) noexcept {
        const double scale = std::clamp(fundamental / openHz, .5, 1.5);
        tuneModes(rate, scale, modes);
    }
};

} // namespace chimerax::dsp
