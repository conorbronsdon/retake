#pragma once
#include "cubic_delay.hpp"
#include "trumpet_impedance.hpp"
#include "zdf_svf.hpp"

namespace chimerax::dsp {

// Forward propagation and bell radiation. Nothing from this stage is
// reflected to the lips. The two propagation buffers belong to the horn
// and are allocated once, in PaspBrassHorn::prepare.
struct TrumpetBell {
    double rate = 48000., center{}, delay{}, line{}, loss{}, speed{};
    double registerHz{}, air{};
    int clock{};
    bool wakeEnabled = true; // Listening control, outside the pressure loop.
    ZdfSvf high, ceiling, skirt, middle, body, breath, wake, weight;
    ZdfSvf jetHigh, jetBand, jetLow;

    void reset() noexcept {
        center = delay = line = registerHz = air = 0.;
        clock = 0;
        high.reset();
        ceiling.reset();
        skirt.reset();
        middle.reset();
        body.reset();
        breath.reset();
        wake.reset();
        weight.reset();
        jetHigh.reset();
        jetBand.reset();
        jetLow.reset();
    }

    void prepare(double sr) noexcept {
        rate = sr;
        skirt.setParams(3984., .707, rate);
        jetHigh.setParams(2422.5, .66, rate);
        jetBand.setParams(3800., .66, rate);
        jetLow.setParams(5900., .75, rate);
        middle.setParams(2560., 1.28, rate);
        body.setParams(450., 1.25, rate);
        weight.setParams(1450., 2.1, rate);
        breath.setParams(3250., 1.35, rate);
        wake.setParams(4650., .61, rate);
        speed = 1. - std::exp(-1. / (.004 * rate));
        loss = std::exp(-kTwoPi * 8500. / rate);
        reset();
    }

    struct Drive {
        double tubeHz, pressure, flow, lipFlow, pitchHz, tongue, touch;
        double turbulence, opening, strain, brightness;
    };

    double process(CubicDelayLine& path, CubicDelayLine& jetPath, const Drive& d,
                   const TrumpetImpedance& bore) noexcept {
        // The fingered bore determines transit time. A lip bend can change
        // brightness but cannot move the end of the tube.
        const double length = rate / (2. * d.tubeHz);
        if (!registerHz) {
            registerHz = d.pitchHz;
            delay = center = length;
        }
        center += speed * (length - center);
        registerHz += speed * (d.pitchHz - registerHz);
        const double upper = std::clamp((registerHz - 480.) / 230., 0., 1.);
        const double lower = std::clamp((490. - registerHz) / 200., 0., 1.);
        const double top = std::clamp((registerHz - 670.) / 180., 0., 1.);
        const double bass = std::clamp((370. - registerHz) / 95., 0., 1.);
        const double treble = std::clamp((registerHz - 490.) / 110., 0., 1.);
        const double highNote = std::clamp((registerHz - 650.) / 115., 0., 1.);
        if (--clock <= 0) {
            clock = 8;
            const double strength = std::clamp((d.touch - .5) * 3., 0., 1.);
            high.setParams(1020. + upper * 1060., .93, rate);
            const double color = (1. + d.brightness) * (1. + .08 * d.tongue - .23 * upper);
            ceiling.setParams(3100. * (1. + .08 * (strength - .4)) * (1. - .12 * treble)
                              * color, .73, rate);
        }

        // The tall impedance peaks at the input and the lower peaks near
        // cutoff do not transmit equally. These empirical corrections act
        // only on the output. They cannot change input impedance or Q.
        const auto& m = bore.sections;
        const double strong = m[4].pressure + m[5].pressure + m[6].pressure;
        const double skirtModes = m[7].pressure + m[8].pressure + m[9].pressure + m[10].pressure;
        const double forward = d.pressure - .15 * strong + .50 * skirtModes
                              + .10 * m[11].pressure + 2. * d.flow;
        line = flushDenormal(loss * line + (1. - loss) * forward);
        path.write(line);
        // Positive pressure shortens transit time. Use a midpoint predictor
        // and limit the change in read speed on a steep front.
        jetPath.write(d.lipFlow);
        const double slope = (.75 + .60 * bass + .45 * upper) * (1. + .62 * d.brightness);
        const double travel = rate * .275 * slope * (1. + .24 * d.tongue + .59 * upper)
                            * (1. + .75 * bass - .42 * treble + .55 * highNote) / (kTwoPi * 440.);
        const double mid = center - .5 * travel * std::tanh(path.read(center));
        const double requested = center - travel * std::tanh(path.read(mid));
        delay = std::clamp(requested, delay - .85, delay + .85);
        const double wave = std::tanh(.9 * path.read(delay)) / .9;

        // Below the bell cutoff, blend the first- and second-order terms
        // of a single radiation filter. The first-order contribution
        // preserves the low fundamental while still rejecting DC.
        const auto projected = high.processAll(wave);
        double direct = projected.hp + .65 * lower * projected.bp;
        direct += body.processBandpass(direct) * .46 * (1. + lower - 1.42 * upper);
        direct -= middle.processBandpass(direct) * middle.k * (.30 + .24 * (upper - bass))
                  * (1. - .64 * d.tongue) * (1. + .65 * upper - .62 * lower);
        direct += weight.processBandpass(direct) * weight.k * (.73 - .16 * lower + .69 * bass);
        const double gain = 1. - .22 * lower + .08 * upper;
        const double filtered = gain * skirt.processLowpass(ceiling.processLowpass(direct));

        // The direct jet and swept-flow path has less steepening than the
        // pressure path. Both travel the full length at zero amplitude.
        const double jet = jetLow.processLowpass(jetBand.processHighpass(
            jetHigh.processHighpass(jetPath.read(delay + .16 * (center - delay)))));
        const double midRegister = (1. - upper) * (1. - lower);
        const double transmission = .65 + 2.27 * lower - .18 * upper + 1.69 * midRegister;
        const double focus = .56 + .21 * bass + .61 * upper + .19 * d.tongue + .46 * d.brightness;
        const double passing = 1.62 * transmission * jet * focus * (1. + .12 * bass + .28 * highNote)
                             * (1. + (.38 * upper - .70 * lower) * d.tongue);

        // Diffuse radiation follows energy arriving at the bell. The
        // low-pass keeps the wake out of the upper harmonic ridges.
        const double puff = wake.processLowpass(breath.processBandpass(d.turbulence));
        const double target = d.opening * std::min(1., 2. * std::abs(wave));
        air = flushDenormal(air + speed * (target - air));
        const double wakeGain = (.0088 + .0057 * upper)
                              * (1. - .55 * lower + .24 * upper + .18 * midRegister);
        const double wakeShape = (1. - .60 * d.tongue + .54 * d.strain)
                               * (.13 + .10 * d.tongue + 1.85 * d.strain);
        const double diffuse = (1. - .27 * lower) * wakeGain * air * wakeShape * puff;
        const double projection = (1. + .32 * d.tongue * midRegister - .092 * lower + .03 * upper)
                                  * (1. - .24 * top * d.tongue);
        return 1.15 * (1. + .32 * upper + .16 * treble) * projection
             * (filtered + (wakeEnabled ? diffuse : 0.) + passing);
    }
};

} // namespace chimerax::dsp
