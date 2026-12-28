#pragma once
#include "../expert_params.hpp"
#include <algorithm>
#include <cstddef>

namespace chimera::perf {

// An empty timing is a live event. Times are seconds relative to the note.
struct NoteTiming {
    float duration = 0.0f;
    float gapAfter = 0.0f;
};

// Run after sorting on the score preparation thread. Only isolated, unambiguous
// note pairs get an end prediction. Overlaps keep the live slur behaviour.
template<class Event, class Seconds>
void prepareNoteTiming(Event* events, std::size_t count, Seconds seconds, double end) noexcept {
    Event* start = nullptr;
    Event* released = nullptr;
    double stop = 0.0;
    std::size_t held = 0;
    for (std::size_t i = 0; i < count; ++i) {
        auto& e = events[i];
        e.timing = {};
        if (static_cast<int>(e.note) < 0) continue; // expression controls
        if (e.isNoteOn) {
            if (released) {
                const double gap = seconds(e) - stop;
                const bool slur = e.articulation == static_cast<int>(chimerax::dsp::ArticulationCode::Legato)
                               && gap < 0.095;
                released->timing.gapAfter = slur ? 0.0f : static_cast<float>(std::max(0.0, gap));
                released = nullptr;
            }
            start = held == 0 ? &e : nullptr;
            ++held;
        } else {
            if (held > 0) --held;
            if (start && start->note == e.note) {
                stop = seconds(e);
                start->timing.duration = static_cast<float>(std::max(0.0, stop - seconds(*start)));
                released = start;
            }
            start = nullptr;
        }
    }
    if (released)
        released->timing.gapAfter = static_cast<float>(std::max(0.0, end - stop));
}

} // namespace chimera::perf
