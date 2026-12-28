#pragma once
#include "brass_lip_motion.hpp"
#include "trumpet_bell.hpp"
#include "trumpet_valve.hpp"
#include <cstdint>

namespace chimerax::dsp {

// Self-oscillating B-flat trumpet. The player supplies tongue motion,
// lip tension and air. The bore determines which oscillations can grow.
struct CoupledTrumpet {
    // Lip resonance / target, normalized jet conductance, and relative
    // opening effort for slots 2..8. These are embouchure settings. The
    // same set of twelve bore modes remains active in every register.
    struct Placement { double ratio, area, effort; };
    static constexpr std::array<Placement, 7> playing{{
        {.815, .084, 1.}, {.850, .057, 1.}, {.842, .044, 1.}, {.870, .052, .25},
        {.873, .045, .15}, {.890, .045, .18}, {.931, .050, .10}
    }};
    static constexpr double tubeScale = .962; // Tune the coupled system under load.

    TrumpetValve valve;
    TrumpetBell bell;
    ZdfSvf turbulenceBand, turbulenceLow;
    double rate = 48000., tuning = 1.;
    double strainRate{}, loadRate{}, motionRate{}, noiseScale{}, sqrtInertance{};
    double fingeredHz{}, tubeHz{}, mouth{}, naturalHz{};
    double inletState{}, strain{}, load{};
    BrassLipMotion motion;
    // Smoothed measurements for the study host. No meter is used in the solve.
    struct Meters {
        double pressurePower{}, aperture{}, contact{}, jetPower{}, sweptPower{};
        std::array<double, TrumpetImpedance::modes.size()> modeEnergy{};
        void observe(const TrumpetValve& v, double k) noexcept {
            pressurePower += k * (v.pressure * v.pressure - pressurePower);
            aperture += k * (v.aperture - aperture);
            contact += k * (v.contact - contact);
            jetPower += k * (v.jetFlow * v.jetFlow - jetPower);
            sweptPower += k * (v.sweptFlow * v.sweptFlow - sweptPower);
            for (std::size_t i = 0; i < modeEnergy.size(); ++i)
                modeEnergy[i] += k * (v.tube.sections[i].energy() - modeEnergy[i]);
        }
    } meters;
    double meterRate{};
    bool metering = false;
    int clock{}, slot{};
    bool resting = true;
    std::uint32_t seed = 12345678;

    void reset() noexcept {
        valve = {};
        bell.reset();
        turbulenceBand.reset();
        turbulenceLow.reset();
        fingeredHz = tubeHz = mouth = naturalHz = 0.;
        inletState = strain = load = 0.;
        motion = {};
        meters = {};
        clock = slot = 0;
        resting = true;
        seed = 12345678;
    }

    void prepare(double sr) noexcept {
        rate = sr;
        strainRate = 1. - std::exp(-1. / (.061 * rate));
        loadRate = 1. - std::exp(-1. / (.085 * rate));
        motionRate = 1. - std::exp(-1. / (.009 * rate));
        meterRate = 1. - std::exp(-1. / (.004 * rate));
        noiseScale = std::sqrt(rate / 48000.);
        turbulenceBand.setParams(830., 1.05, rate);
        turbulenceLow.setParams(2200., .707, rate);
        bell.prepare(rate);
        reset();
    }

    // Global tuning slide, in cents. Set before playing. This scales the
    // whole instrument. Ordinary pitch motion changes the lip alone.
    void setTuning(double cents) noexcept {
        tuning = std::exp2(std::clamp(cents, -50., 50.) / 1200.);
        fingeredHz = 0.;
    }

    static bool supports(const BrassEmbouchureDrive& d) noexcept {
        return d.active && d.instrument == BrassEmbouchureDrive::Type::Trumpet && d.tubeFundamentalHz >= 75. && d.tubeFundamentalHz <= 125.
            && d.targetHz >= 160. && d.targetHz <= 950.;
    }

    // Inputs have already been range-checked in PaspBrassHorn.
    double process(const BrassEmbouchureDrive& d, double breath, double force, double touch,
                   double otherFlow, CubicDelayLine& path, CubicDelayLine& jetPath) noexcept {
        const bool changed = fingeredHz != d.tubeFundamentalHz;
        if (changed) {
            valve.tube.moveValve(fingeredHz, d.tubeFundamentalHz);
            fingeredHz = d.tubeFundamentalHz;
            tubeHz = fingeredHz * tubeScale * tuning;
            valve.tube.tune(rate, tubeHz);
        }
        const int next = std::clamp(int(d.targetHz / fingeredHz + .5), 2, 8);
        const auto& placement = playing[next - 2];
        const double lower = std::clamp((5. - next) / 2., 0., 1.);
        const double upper = std::clamp((next - 4.) / 2., 0., 1.);
        if (changed || next != slot) {
            slot = next;
            clock = 0;
            // Effective air inertance in normalized units. Scale the time
            // constant with tube length so the load seen at a given slot
            // stays similar across fingerings, including the tuning slide.
            const double length = (TrumpetImpedance::openHz * tubeScale) / tubeHz;
            sqrtInertance = std::sqrt((.0006 + .0022 * upper) * rate * length);
        }
        const double stroke = d.tonguedOnset;
        const double opening = std::clamp((d.tongueOpen - .12) / .38, 0., 1.);
        const double inlet = opening * opening * (3. - 2. * opening);
        const double release = stroke * (1. - inletState);
        const double pulse = std::min(d.tongueBurstBoost, 1.5);
        const double effort = placement.effort * stroke * stroke;
        const double emphasis = 1. + 1.25 * lower - .74 * upper;
        inletState = flushDenormal(inletState + 8. * strainRate * (inlet - inletState));
        strain = flushDenormal(strain + strainRate * (stroke - strain));

        // The motor supplies bends, vibrato and landing motion. A change of
        // slot retargets the lip on the very next sample, including slurs.
        motion.advance(d, force, inlet, motionRate, strainRate, loadRate);
        if (--clock <= 0) {
            clock = 8;
            naturalHz = placement.ratio * d.targetHz * (tuning + motion.bend)
                      * (1. - .045 * stroke * placement.effort - .006 * strain);
            // The lower slots start with a more mobile lip and a wider jet.
            const double q = 8.25 * d.lipQScale * (1. + .30 * lower * stroke);
            valve.tuneLip(naturalHz, q, rate);
        }

        // Separate stored pressure released by the tongue from the slower
        // breath. The tongue can stop the jet without emptying the tube.
        const double support = .75 * (.70 + .32 * touch + .22 * force) * (.70 + .30 * d.mouthPressureScale);
        const double gesture = std::min(1., breath * 1.35) * inlet;
        mouth = support * gesture * (1. + .375 * (force - .5)
                                     + (.32 * effort + pulse * (1. - .29 * lower)) * emphasis
                                     + .49 * lower * stroke * stroke);
        // The large initial flow in the low register briefly reduces the
        // available head. Use the same relaxation as the opening bias.
        mouth *= (1. - .20 * upper * (1. - inletState)) * (1. - .32 * stroke * lower)
               * std::max(.50, 1. - lower * strain * stroke);

        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        const double noise = noiseScale * (double(seed) / 2147483648. - 1.);
        const double flutter = turbulenceLow.processLowpass(turbulenceBand.processBandpass(noise));
        // Tissue yields under the measured pressure drop. This state keeps
        // evolving after the tongue burst and recovers across short gaps.
        load = flushDenormal(load + loadRate * (valve.pressureDrop - load));
        const double bias = -.237 + .226 * (load - .64 * gesture) + .30 * d.equilibriumBias
                          + .087 * mouth * flutter * (.22 + stroke + strain) - .37 * strain
                          - .07 * stroke * lower + .18 * upper * gesture;
        if (resting) {
            valve.setRestPosition(bias);
            if (mouth == 0. && otherFlow == 0.) return 0.;
            resting = false;
        }
        // The narrow channel at tongue release has a smaller conducting
        // area and a larger effective inertance, especially in the low slots.
        const double conductance = placement.area * (1. - .12 * release * lower
                                                     + .15 * effort * emphasis + .20 * lower * stroke);
        const double loadedSqrtInertance = sqrtInertance * (1. + (5. * lower + .5) * release);
        const double sealAdmittance = .032 * (1. - inlet) * (1. - inlet);
        const double squeeze = .00185 * gesture * (1. + 1.1 * lower) * (1. - .72 * upper);
        // Small fluctuations enter the tube through the same flow port.
        // Their spectrum is colored by the bore before radiation.
        const double flutterGain = .0015 + .022 * strain * (1. - .78 * lower) * (1. + .65 * upper);
        const double disturbed = flutterGain * flutter * mouth * (.2 + 1.4 * strain + .8 * stroke);
        valve.step({mouth, bias, conductance, .05 + .03 * std::clamp(load, 0., 1.),
                    squeeze, otherFlow + disturbed, loadedSqrtInertance, sealAdmittance});
        if (metering) meters.observe(valve, meterRate);
        return bell.process(path, jetPath, {tubeHz, valve.pressure, valve.flow,
                                           valve.jetFlow + valve.sweptFlow, d.targetHz,
                                           stroke, touch, noise, d.tongueOpen, strain,
                                           motion.brightness}, valve.tube);
    }
};

} // namespace chimerax::dsp
