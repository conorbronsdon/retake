#pragma once

#include <array>
#include <cstddef>

namespace chimera::perf {

// Sounding MIDI pitches and ordinary first-choice positions. Octave
// folding outside the chart is a display fallback only. See Yamaha's
// Musical Instrument Guide, tenor slide and four-valved Bb tuba charts.
struct LowBrassFingering {
    static constexpr int fold(int note, int first, int last) noexcept {
        if (note < first) return first + ((note % 12 - first % 12 + 24) % 12);
        if (note > last) return last - ((last % 12 - note % 12 + 12) % 12);
        return note;
    }

    // Non-compensating BBb. Bit zero denotes piston 1. Use 1+3 for C2
    // and 4 for F1. The bottom of the range assumes slide correction.
    static constexpr int tuba(int note) noexcept {
        constexpr std::array<int, 37> chart {
             0, 15, 15, 13, 14, 11, 10, 8, 6, 3, 1, 2,  // Bb0 .. A1
             0, 10,  5,  6,  3,  1,  2, 0, 6, 3, 1, 2,  // Bb1 .. A2
             0,  3,  1,  2,  0,  1,  2, 0, 6, 3, 1, 2,  // Bb2 .. A3
             0                                          // Bb3
        };
        return chart[static_cast<std::size_t>(fold(note, 22, 58) - 22)];
    }

    static constexpr int valveDrop(int valves) noexcept {
        return ((valves & 1) ? 2 : 0) + ((valves & 2) ? 1 : 0)
             + ((valves & 4) ? 3 : 0) + ((valves & 8) ? 5 : 0);
    }

    static constexpr int tubaTubeMidi(int note) noexcept {
        // With the fourth valve down, correct the low combinations with
        // the tuning slide. The lowest open pedal is the first partial.
        if (note > 22 && note <= 29) return note - 12;
        return 22 - valveDrop(tuba(note));
    }

    // One playable double-horn route in concert pitch. Use the long F
    // side up to A3 and change to the shorter Bb side at Bb3. The next
    // open partial determines the amount of additional tubing.
    static constexpr bool hornThumb(int note) noexcept { return note >= 58; }

    static constexpr int hornValves(int note) noexcept {
        constexpr std::array<int, 7> valves{0, 2, 1, 3, 6, 5, 7};
        constexpr std::array<int, 11> open{41, 48, 53, 57, 58, 62, 65, 70, 72, 74, 77};
        const int pitch = fold(note, 35, 77);
        for (const int key : open)
            if (pitch <= key) return valves[static_cast<std::size_t>(key - pitch)];
        return 0;
    }

    static constexpr int hornTubeMidi(int note) noexcept {
        return (hornThumb(note) ? 34 : 29) - valveDrop(hornValves(note));
    }

    static constexpr int slide(int note) noexcept {
        // F attachment for the few notes just below the straight slide.
        if (note >= 35 && note < 40) return 42 - note;
        constexpr std::array<int, 35> chart {
            7, 6, 5, 4, 3, 2, 1,   // E2  .. Bb2
            7, 6, 5, 4, 3, 2, 1,   // B2  .. F3
            5, 4, 3, 2, 1,         // F#3 .. Bb3
            4, 3, 2, 1,            // B3  .. D4
            3, 2, 1,               // Eb4 .. F4
            3, 2, 3, 2, 1,         // F#4 .. Bb4
            2, 1, 2, 1             // B4  .. D5
        };
        return chart[static_cast<std::size_t>(fold(note, 40, 74) - 40)];
    }

    static constexpr int slideTubeMidi(int note) noexcept {
        return (note >= 35 && note < 40 ? 30 : 35) - slide(note);
    }
};

} // namespace chimera::perf
