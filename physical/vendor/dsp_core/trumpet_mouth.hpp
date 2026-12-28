#pragma once
#include "zdf_svf.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace chimerax::dsp {

// Experimental onset controls. All times follow the actual tongue release,
// including a re-tongue on a bore that is already storing energy.
struct TrumpetMouth {
    double cup = 0., jet = 0., lips = 0., decayMs = 22.;
    double leak = 0., wake = 0., rise = 0., escapingAir = 0.;
    double plume = 0., flutter = 0., pressureTransient = 0.;
    double decay = 0., smooth = 0., noiseScale = 1.;
    double turbulence = 0., apertureOffset = 0.;
    uint32_t seed = 0x7ca19d35u;
    // A separate radiation filter and flow envelope for external air.
    // Zero cutoff preserves the original study for A/B comparisons.
    double airCutoffHz = 0., airDecayMs = 65., airDecay = 0., airFlow = 0.;
    ZdfSvf dental, airLow, airHigh;

    void prepare(double rate) noexcept {
        decay = std::exp(-1000. / (rate * std::clamp(decayMs, 6., 60.)));
        rise = 1. - std::exp(-1./(.012*rate));
        smooth = 1. - std::exp(-2.*3.141592653589793*420./rate);
        noiseScale = std::sqrt(rate/48000.);
        airDecay = std::exp(-1000. / (rate * std::clamp(airDecayMs, 10., 120.)));
        // Fourth-order Butterworth. These poles never enter the lip/bore loop.
        airLow.setParams(airCutoffHz, .5411961001, rate);
        airHigh.setParams(airCutoffHz, 1.306562965, rate);
        dental.setParams(std::min(2850., .22*rate), 1.12, rate);
    }

    void reset() noexcept {
        wake = escapingAir = 0.;
        plume = flutter = pressureTransient = turbulence = apertureOffset = 0.;
        seed = 0x7ca19d35u;
        airFlow = 0.;
        airLow.reset();
        airHigh.reset();
        dental.reset();
    }

    double noise() noexcept {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return double(seed) / 2147483648. - 1.;
    }

    void tick(double opening, double release, double pressure, double bore) noexcept {
        // Release velocity excites a short turbulent wake. Remaining bore
        // motion reduces the disturbance at an already vibrating lip.
        const double drive = std::min(1., 2.4*release) * opening;
        plume = std::max(drive, plume * decay);
        if (plume < 1.e-6) plume = 0.;
        pressureTransient = plume * std::clamp(pressure, .2, 1.35) * opening;
        const double flow = pressureTransient / (1. + 2.5*bore);
        const double hiss = dental.processBandpass(noise()*noiseScale) * dental.k;
        turbulence = jet * flow * hiss;
        // The small escaping jet builds during release and is cut off
        // by renewed tongue closure. It never feeds back into the bore.
        double escapingPressure = pressureTransient;
        double airSound = hiss;
        if (airCutoffHz > 0.) {
            airFlow = std::max(drive, airFlow * airDecay);
            if (airFlow < 1.e-6) airFlow = 0.;
            escapingPressure = airFlow * std::clamp(pressure, .2, 1.35) * opening;
            airSound = airHigh.processLowpass(airLow.processLowpass(hiss));
        }
        wake += rise * (escapingPressure - wake);
        if (wake < 1.e-10) wake = 0.;
        escapingAir = leak * wake * opening * airSound;
        flutter += smooth * (noise()*noiseScale - flutter);
        apertureOffset = lips * flow * std::clamp(flutter, -.5, .5);
    }
};
} // namespace chimerax::dsp
