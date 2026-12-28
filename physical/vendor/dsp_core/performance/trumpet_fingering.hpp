#pragma once

#include <array>

namespace chimera::perf {

// Usual three-piston fingerings, from written F#3 to high C. Bit 0 is
// the first valve. The stage and the player must agree on which changes
// are possible without moving the valves.
struct TrumpetFingering {
    static constexpr int lowest = 52;   // sounding E3
    static constexpr int highest = 82;  // sounding Bb5

    static constexpr int written(int note) noexcept {
        constexpr std::array<int, 31> chart {
            7, 5, 6, 3, 1, 2,      // F#3 .. B3
            0, 7, 5, 6, 3, 1, 2,   // C4 .. F#4
            0, 6, 3, 1, 2,         // G4 .. B4
            0, 3, 1, 2, 0, 1, 2,   // C5 .. F#5
            0, 6, 3, 1, 2, 0       // G5 .. C6
        };
        while (note < 54) note += 12;
        while (note > 84) note -= 12;
        return chart[static_cast<std::size_t>(note - 54)];
    }

    static constexpr int concert(int note) noexcept { return written(note + 2); }

    static constexpr int tubeMidi(int note) noexcept {
        const int valves = concert(note);
        return 46 - ((valves & 1) ? 2 : 0) - ((valves & 2) ? 1 : 0) - ((valves & 4) ? 3 : 0);
    }

    static constexpr bool lipSlur(int from, int to) noexcept {
        return from != to && from >= lowest && from <= highest && to >= lowest && to <= highest
            && concert(from) == concert(to);
    }
};

} // namespace chimera::perf
