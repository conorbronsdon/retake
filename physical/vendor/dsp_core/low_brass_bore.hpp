#pragma once
#include "brass_drive.hpp"
#include "brass_valve.hpp"

namespace chimerax::dsp {

// Effective open-tube impedances. The first column is in Hz at 1 Hz
// nominal mode spacing. These are model parameters, not measurements of
// the players. All fourteen modes are present even on the lowest notes.
struct LowBrassBore : BrassImpedance<14> {
    using Type = BrassEmbouchureDrive::Type;
    using Modes = std::array<BrassMode, 14>;
    // Cylindrical slide. Its first peak lies well below the pedal pitch.
    static constexpr Modes trombone{{
        {.652, 15, 44}, {1.957, 27, 38}, {2.928, 32, 46}, {3.91, 36, 53},
        {4.92, 40, 58}, {5.849, 43, 61}, {7.004, 45, 59}, {7.85, 46, 52},
        {8.81, 45, 45}, {9.90, 43, 35}, {10.77, 39, 24}, {11.7, 33, 14},
        {12.60, 25, 7}, {13.55, 2.4, 2}
    }};
    // BBb tuba. Wider, more conical bore, with a usable first resonance.
    static constexpr Modes tuba{{
        {.966, 15, 32}, {1.947, 23, 36}, {2.913, 28, 44}, {3.893, 31, 48},
        {4.935, 34, 50}, {5.829, 35, 51}, {6.91, 36, 49}, {7.818, 35, 43},
        {8.75, 33, 35}, {9.81, 31, 27}, {10.72, 26, 19}, {11.62, 22, 12},
        {12.60, 18, 5}, {13.5, 2, 1.8}
    }};
    // Double horn. Narrow, closely spaced upper slots remain strong.
    static constexpr Modes horn{{
        {.812, 14, 33}, {1.957, 27, 37}, {2.933, 34, 42}, {3.92, 39, 47},
        {4.947, 44, 51}, {5.88, 48, 54}, {6.85, 52, 56}, {7.871, 55, 57},
        {8.832, 57, 55}, {9.917, 57, 52}, {10.90, 45, 28}, {11.76, 52, 40},
        {12.75, 45, 28}, {13.76, 20, 12}
    }};

    static constexpr const Modes& modes(Type type) noexcept {
        return type == Type::Tuba ? tuba : type == Type::Trombone ? trombone : horn;
    }
    void tune(Type type, double rate, double spacing) noexcept {
        tuneModes(rate, spacing, modes(type));
    }

    // Resting lip resonance relative to the sounding pitch, normalized
    // opening conductance and air inertance in cycles of the long tube.
    struct Placement { double ratio, area, inertia; };
    static constexpr std::array<Placement, 12> playing{{
        {.756, .140, .065}, {.798, .107, .077}, {.828, .077, .081}, {.838, .060, .092},
        {.853, .062, .170}, {.865, .053, .225}, {.867, .043, .377}, {.890, .042, .408},
        {.901, .041, .401}, {.909, .042, .399}, {.882, .033, .325}, {.917, .041, .311}
    }};
};

using LowBrassValve = BrassValve<LowBrassBore>;

} // namespace chimerax::dsp
