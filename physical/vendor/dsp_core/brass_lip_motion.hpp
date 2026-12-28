#pragma once
#include "brass_drive.hpp"
#include "dsp_utils.hpp"

namespace chimerax::dsp {

// The lip motor carries the pitch gesture, including vibrato. Its
// slow center must follow a new fingering before we amplify deviations.
struct BrassLipMotion {
    double key{}, settled{}, tension{}, center{}, focus{}, effort{};
    double bend{}, brightness{};

    void advance(const BrassEmbouchureDrive& d, double force, double inlet,
                 double fast, double medium, double slow) noexcept {
        if (key != d.targetHz) {
            key = d.targetHz;
            settled = tension = center = 0.;
            focus = d.brillianceBias;
            effort = force;
        }
        const double offset = d.actualLipHz / (key * d.slideRatio * d.tuning) - 1.;
        const double move = std::clamp(offset, -.021, .015);
        settled += medium * (1. - settled);
        tension = flushDenormal(tension + fast * (move - tension));
        center = flushDenormal(center + slow * (tension - center));
        focus = flushDenormal(focus + slow * (d.brillianceBias - focus));
        effort = flushDenormal(effort + slow * (force - effort));
        const double active = (1. - d.tonguedOnset) * std::clamp((settled - .45) * 2.8, 0., 1.) * inlet;
        const double lift = active * std::clamp(force - effort, -.060, .060);
        const double change = active * std::clamp(d.brillianceBias - focus, -.04, .04);
        bend = std::clamp(3. * move + active * std::clamp(13. * (tension - center), -.034, .034),
                          -.065, .046);
        // On a fixed-fingering slur the lip motor may still be a whole
        // slot away. That distance is already represented by changing
        // placement. Restore sensitivity to fine bends near the landing.
        if (d.holdBoreLength) {
            const double crossing = std::min(1., 9. * std::abs(offset));
            bend *= 1. - crossing * crossing * (3. - 2. * crossing);
        }
        // A jump in focus would modulate the propagation delay abruptly
        // and scatter energy between harmonics. Use the same 9 ms motor
        // response for the tone, including at a change of placement.
        const double target = std::clamp(24. * change + 8. * lift, -.44, .50);
        brightness = flushDenormal(brightness + fast * (target - brightness));
    }
};

} // namespace chimerax::dsp
