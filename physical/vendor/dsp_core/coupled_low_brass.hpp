#pragma once
#include "brass_lip_motion.hpp"
#include "low_brass_bore.hpp"

namespace chimerax::dsp {

// The air column is determined by the valves or the slide. Only lip
// placement and the player change on a fixed-length slur.
struct CoupledLowBrass {
    using Type = BrassEmbouchureDrive::Type;
    struct Slur {
        double tension, pressure, area, inertia, loss, periods;
    };
    Slur slur{};
    LowBrassValve valve;
    Type instrument = Type::Trumpet;
    BrassLipMotion motion;
    ZdfSvf turbulence, rolloff;
    double rate{}, strainRate{}, loadRate{}, motionRate{}, noiseScale{};
    double fingeredHz{}, tubeHz{}, mouth{}, naturalHz{}, sqrtInertance{};
    double inletState{}, strain{}, load{}, noise{}, crossing{}, shift{}, recovery{};
    int clock{}, slot{};
    bool resting = true;
    std::uint32_t seed{};

    void reset() noexcept {
        valve = {};
        instrument = Type::Trumpet;
        motion = {};
        slur = {};
        turbulence.reset();
        rolloff.reset();
        fingeredHz = tubeHz = mouth = naturalHz = sqrtInertance = 0.;
        inletState = strain = load = noise = crossing = shift = recovery = 0.;
        clock = slot = 0;
        resting = true;
        seed = 0x37a5db21u;
    }

    void prepare(double sr) noexcept {
        rate = sr;
        strainRate = -std::expm1(-1. / (.077 * rate));
        loadRate = -std::expm1(-1. / (.102 * rate));
        motionRate = -std::expm1(-1. / (.009 * rate));
        noiseScale = std::sqrt(rate / 48000.);
        turbulence.setParams(532., 1.05, rate);
        rolloff.setParams(1570., .707, rate);
        reset();
    }

    static bool supports(const BrassEmbouchureDrive& d) noexcept {
        if (!d.active || !(d.tubeFundamentalHz > 0.)) return false;
        // Keep the delayed pressure front inside the 50 ms line, including
        // bends. Leave unusual lengths and uncharted partials to the guide.
        const double spacing = d.tubeFundamentalHz * d.slideRatio * d.tuning;
        if (!(spacing >= 11. && spacing <= 260.) || d.targetHz * d.lipSetting > 12.5 * d.tubeFundamentalHz)
            return false;
        const double f = d.targetHz;
        switch (d.instrument) {
            case Type::Tuba: return f >= 29. && f <= 234.;
            case Type::Trombone: return f >= 61. && f <= 588.;
            case Type::FrenchHorn: return f >= 61. && f <= 700.;
            default: return false;
        }
    }

    // Relative changes during the tongue stroke. More air inertia and
    // less lip damping let the first few cycles settle on a single mode.
    // The tongue presents a small, dissipative port while it withdraws.
    struct Attack {
        double tension, pressure, area, inertia, loss, aperture, mobility, narrowing;
    };
    static constexpr Attack attack(Type type, int slot) noexcept {
        if (type == Type::FrenchHorn)
            return {.016, -.32, .25, .86, .022, .024, .99, 2.};
        if (type == Type::Trombone)
            return slot <= 4 ? Attack{.085, .50, -.40, 1.32, .028, .027, 1., 1.77}
                             : Attack{.016, -.40, -.19, .87, .013, .048, .89, 1.74};
        return slot <= 3 ? Attack{.085, .75, -.64, 2.08, .034, -.248, 1.08, .96}
                         : Attack{0., -.16, .10, 1.24, .019, .077, 1.06, 1.55};
    }

    // On a descending slur the lip relaxes while the old standing
    // wave does work on it. Going up needs extra support. A fixed
    // tube on tuba keeps the old mode longer than a valve change.
    static Slur adjustment(Type type, bool down, bool fixed, double low) noexcept {
        if (type == Type::Tuba && fixed) {
            if (down) return {-.090, .43, .59, .34, .147, 2.};
            return {.196, .53, .74, .84, .097, 1.70};
        }
        if (down) return {-.094, 0., 0., 0., .085, .96};
        if (type == Type::Tuba)
            return {.006 - .016 * low, .44, .34 + .12 * low, 0., .018 + .071 * low, .96};
        const bool horn = type == Type::FrenchHorn;
        return {.08 + (horn ? .09 : 0.) * low, .44, .34 + (horn ? .27 : .12) * low,
                0., .018 + .042 * low, .96};
    }

    // Follow this sample's control state. A continuous slide changes the
    // mode frequencies without projecting the state at every time step.
    void advance(const BrassEmbouchureDrive& d, double breath, double force, double touch,
                 double otherFlow) noexcept {
        instrument = d.instrument;
        const bool tuba = d.instrument == Type::Tuba;
        const bool horn = d.instrument == Type::FrenchHorn;
        const bool changed = d.tubeFundamentalHz != fingeredHz;
        if (changed) {
            if (!d.continuousSlide) valve.tube.moveValve(fingeredHz, d.tubeFundamentalHz);
            fingeredHz = d.tubeFundamentalHz;
        }
        // The player motor accounts for fine bends. Beyond its range
        // the manual tension control can overblow a fixed length.
        const double coarse = d.lipSetting / std::clamp(d.lipSetting, .964, 1.025);
        const int next = std::clamp(int(d.targetHz * coarse / fingeredHz + .5), 1, 12);
        auto placement = LowBrassBore::playing[next - 1];
        if (tuba && next == 5) placement = {.831, .054, .209};
        const auto onset = attack(d.instrument, next);
        const double low = std::clamp((5. - next) / 2., 0., 1.);
        const double high = std::clamp((next - 4.) / 3., 0., 1.);
        if (d.targetHz != motion.key) {
            slur = adjustment(instrument, motion.key > d.targetHz, d.holdBoreLength, 1. - high);
            const bool connected = motion.key > 0. && !d.continuousSlide;
            shift = connected ? std::min(1., 1.37 * std::abs(motion.key - d.targetHz) / fingeredHz) : 0.;
            crossing = 1.;
            recovery = fingeredHz / (slur.periods * rate);
        }
        const double move = shift * crossing * crossing;
        crossing = std::max(0., crossing - recovery);
        const double stroke = d.tonguedOnset;
        const double opening = std::clamp((d.tongueOpen - .18) / .42, 0., 1.);
        const double inlet = opening * opening * (3. - 2. * opening);
        const double release = stroke * (1. - inletState);
        inletState = flushDenormal(inletState + 8. * strainRate * (inlet - inletState));
        strain = flushDenormal(strain + strainRate * (stroke - strain));

        motion.advance(d, force, inlet, motionRate, strainRate, loadRate);
        if (--clock <= 0 || changed || next != slot) {
            clock = 8;
            const double spacing = d.tubeFundamentalHz * d.slideRatio * d.tuning;
            if (spacing != tubeHz || next != slot) {
                slot = next;
                tubeHz = spacing;
                valve.tube.tune(d.instrument, rate, tubeHz);
                sqrtInertance = std::sqrt(placement.inertia * rate / tubeHz);
            }
            const double settling = (.027 * low + .015 * (1. - high)) * stroke + .005 * strain;
            naturalHz = placement.ratio * d.targetHz * coarse * d.tuning * d.slideRatio
                        * (1. + slur.tension * move + .55 * motion.bend - settling + onset.tension * stroke);
            const double q = (1. + onset.mobility * stroke) * 8.25 * (1. + .40 * (d.lipQScale - 1.)) * (1. + .23 * low * stroke);
            valve.tuneLip(std::min(naturalHz, .27 * rate), q, rate);
        }

        // A tongued note releases stored air against the lips. The jet
        // accelerates more slowly on the larger aperture of the tuba.
        const double effort = (.78 + .19 * touch + .15 * force) * (.79 + .21 * d.mouthPressureScale);
        const double gesture = std::min(1., breath * 1.4) * inlet;
        const double pulse = std::min(d.tongueBurstBoost, 1.5);
        const double head = .74 * effort * (1. + .19 * (force - .5));
        const double surge = (tuba ? 1.35 : horn ? 1.12 : .74) * (1. - .82 * high);
        mouth = head * gesture * (1. + slur.pressure * move + (.4 + .54 * low) * surge * (1. + onset.pressure) * stroke * stroke
                                      + (.48 + 1.05 * low) * pulse + .48 * release * surge);
        mouth *= (1. - .18 * high * (1. - inletState)) * (1. - .13 * stroke * low);

        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        noise = noiseScale * (double(seed) / 2147483648. - 1.);
        const double flutter = rolloff.processLowpass(turbulence.processBandpass(noise));
        load = flushDenormal(load + loadRate * (valve.pressureDrop - load));
        const double bias = onset.aperture * stroke - .237 + .22 * (load - .64 * gesture) + .25 * d.equilibriumBias
                          + .070 * mouth * flutter * (.22 + stroke + strain) - .31 * strain
                          - .045 * stroke * low + .16 * high * gesture;
        if (resting) {
            valve.setRestPosition(bias);
            if (mouth == 0. && otherFlow == 0.) return;
            resting = false;
        }
        const double area = (1. + slur.area * move + onset.area * stroke) * placement.area * (1. + (tuba ? .12 : horn ? .03 : 0.)
                                            + (.13 + .25 * low) * stroke - .08 * low * release);
        const double inertia = sqrtInertance * (1. + slur.inertia * move + onset.inertia * stroke)
                             * (1. + (3. * low + .45) * onset.narrowing * release);
        const double seal = slur.loss * move + onset.loss * stroke * inlet
                          + (tuba ? .074 : .093) * (1. - inlet) * (1. - inlet);
        const double squeeze = .0018 * gesture * (1. + 1.2 * low) * (1. - .70 * high);
        const double disturbed = (.0015 + .01 * strain) * flutter * mouth * (.25 + stroke + strain);
        valve.step({mouth, bias, area, .05 + .03 * std::clamp(load, 0., 1.), squeeze,
                    otherFlow + disturbed, inertia, seal});
    }
};

} // namespace chimerax::dsp
