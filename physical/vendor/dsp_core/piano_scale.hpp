#pragma once

namespace chimerax::piano {

// Shared by the playing surface, the 3D action and the instrument.
constexpr unsigned soft = 1u, sostenuto = 2u, sustain = 4u;
constexpr int first = 21, last = 108;
constexpr int keys = last - first + 1, whiteKeys = 52;
constexpr bool inRange(int note) noexcept { return note >= first && note <= last; }
constexpr bool hasDamper(int note) noexcept { return note < 89; }
constexpr int wires(int note) noexcept { return note < 34 ? 1 : note < 46 ? 2 : 3; }
constexpr int struckWires(int note, bool shifted) noexcept {
    const int count = wires(note);
    return shifted && count > 1 ? count - 1 : count;
}
constexpr bool sharp(int note) noexcept {
    const int pc = note % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}
constexpr int whiteMidi(int index) noexcept {
    constexpr int offset[] = {0, 2, 3, 5, 7, 8, 10}; // A, B, C, D, E, F, G
    return first + index / 7 * 12 + offset[index % 7];
}

static_assert(whiteMidi(whiteKeys - 1) == last);

} // namespace chimerax::piano
