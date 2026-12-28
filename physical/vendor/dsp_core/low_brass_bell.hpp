#pragma once
#include "cubic_delay.hpp"
#include "low_brass_bore.hpp"

namespace chimerax::dsp {

// Forward wave only. None of the directivity, steepening, colour or air
// terms below change the load at the mouthpiece.
struct LowBrassBell {
    using Type = BrassEmbouchureDrive::Type;
    ZdfSvf high, body, middle, rim, ceiling, skirt, jetHigh, jetLow, edgeHigh, edgeLow, jetLoss, airBand, airLow;
    double rate{}, follow{}, loss{}, wave{}, pitch{}, effort{}, air{}, focus{}, level{};
    double targetLevel{}, waveImpedance{}, compression{}, jetGain{}, edgeGain{};
    double center{}, oldCenter{}, fade{}, offset{}, bodyGain{}, middleGain{}, rimGain{}, slope{}, blend{};
    int clock{};

    void prepare(double sr) noexcept {
        rate = sr;
        follow = -std::expm1(-1. / (.006 * rate));
        loss = std::exp(-kTwoPi * 6400. / rate);
        reset();
    }

    void reset() noexcept {
        high.reset();
        body.reset();
        middle.reset();
        rim.reset();
        ceiling.reset();
        skirt.reset();
        jetHigh.reset();
        jetLow.reset();
        jetLoss.reset();
        edgeHigh.reset();
        edgeLow.reset();
        airBand.reset();
        airLow.reset();
        targetLevel = wave = pitch = effort = air = focus = level = center = oldCenter = offset = 0.;
        fade = 1.;
        clock = 0;
    }

    struct Drive {
        double tubeHz, force, velocity, tone, damping, shock, flare, reedNoise;
        double noise, strain, brightness;
        bool switchLength;
    };

    void update(const BrassEmbouchureDrive& d, const Drive& v) noexcept {
        const double push = std::clamp((effort - .40) * 2.6, 0., 1.);
        const double open = std::clamp(1. + .52 * focus + .66 * (v.tone - .42) + .42 * (v.flare - .24)
                                       - .52 * (v.damping - .30), .45, 1.65);
        const double stroke = d.tonguedOnset;

        double cutoff, weight;
        if (d.instrument == Type::Tuba) {
            // The broad peak above the bass register carries the upper
            // partials. Taper over several semitones during a slur.
            const double bass = std::clamp((121. - pitch) / 46., 0., 1.);
            const double top = std::clamp((pitch - 116.) / 35., 0., 1.);
            // Below the normal bass register, the first two partials
            // carry most of the radiated sound. Let them through the
            // throat before the steepened front reaches full bandwidth.
            const double bottom = std::clamp((77. - pitch) / 20., 0., 1.);
            waveImpedance = 11. + 2. * bass - 7. * top;
            compression = 1.64 - 1.16 * top;
            jetGain = .56 + 2.3 * top;
            edgeGain = .16;
            high.setParams(124. + 48. * bass + 128. * top - 48. * bottom + 22. * push, .72, rate);
            blend = .70 - .45 * bass - .37 * top + .17*bottom;
            body.setParams(380. - 22. * bass, 3.2, rate);
            middle.setParams(112. - 16. * bass + 13. * bottom, 3.4, rate);
            rim.setParams(624., 2.1, rate);
            bodyGain = 1.25 - .4 * bass + 2.15 * top + .51 * push;
            middleGain = .82 - .19 * bass - .45 * top + 1.53 * bottom;
            rimGain = -.10 - .37 * bass + .40 * push + .49 * top;
            cutoff = (420. + 232. * bass + 308. * push) * (1. - .26 * bottom - .21 * stroke);
            slope = (.00084 + .00008 * bass + .00013 * top) * (1. - .43 * bottom - .32 * stroke);
            const double deep = std::clamp((101. - pitch) / 21., 0., 1.);
            weight = (.85 + .21 * bass + 1.06 * deep + .33 * top) * (1. - .16 * bottom);
        } else if (d.instrument == Type::Trombone) {
            // In the upper register the second partial carries much
            // more of the sound. Reduce transmission below the throat
            // band without altering the impedance at the playing end.
            const double low = std::clamp((185. - pitch) / 82., 0., 1.);
            const double highNote = std::clamp((pitch - 204.) / 39., 0., 1.);
            const double treble = std::clamp((pitch - 260.) / 70., 0., 1.);
            waveImpedance = 4.3 + 1.65 * low - 2.8 * highNote + 2.4 * treble;
            compression = .48 - .20 * low - .23 * treble;
            jetGain = 1.74 + .71 * low + .83 * highNote;
            edgeGain = 4.35 + 8.7 * std::clamp((128. - pitch) / 36., 0., 1.);
            high.setParams(617. + 435. * low + 455. * highNote, .72, rate);
            blend = .38 - .08 * low - .28 * highNote + .29 * treble;
            body.setParams(412. + 97. * low + 53. * highNote + 111. * treble, 2.8, rate);
            middle.setParams(408. - 201. * low + 46. * highNote - 128. * treble, 3.8, rate);
            rim.setParams(1120., 1.8, rate);
            bodyGain = .39 + 1.74 * low + 2.53 * highNote;
            middleGain = .68 + .82 * low + 1.04 * highNote - 2.17 * treble;
            rimGain = -.48 + .55 * push + .30 * low + .63 * highNote;
            cutoff = 860. + 514. * low + 622. * push + 310. * highNote - 485. * treble;
            slope = .00068 + .00093 * low - .00047 * highNote + .00047 * treble;
            weight = .92 + .34 * low - .17 * highNote;
        } else {
            // The hand-loaded throat carries the first two partials. The
            // high band opens late in a crescendo.
            waveImpedance = 3.8;
            compression = .33;
            jetGain = .05;
            edgeGain = 1.23;
            high.setParams(572. + 142. * push, .82, rate);
            blend = .58 - .38 * push;
            body.setParams(450., 1.55, rate);
            middle.setParams(900., 2.5, rate);
            rim.setParams(1670., 1.1, rate);
            bodyGain = .80;
            middleGain = .31;
            rimGain = -.30 + .35 * push;
            cutoff = 526. + 495. * push;
            slope = .00030;
            weight = 1.39 - .42 * std::clamp((pitch - 152.) / 148., 0., 1.);
        }
        slope *= (.27 + 1.16 * v.shock) * (.58 + .70 * push) * (1. + .56 * focus)
               * (1. + .14 * stroke + .48 * d.burgersBreathMod);
        ceiling.setParams(cutoff * open, .72, rate);
        skirt.setParams(cutoff * 1.45, .68, rate);
        targetLevel = weight;
        if (level == 0.) level = weight;
    }

    double process(const BrassEmbouchureDrive& d, const Drive& v, const LowBrassValve& lip,
                   CubicDelayLine& path, CubicDelayLine& jetPath) noexcept {
        const bool tuba = d.instrument == Type::Tuba;
        const bool horn = d.instrument == Type::FrenchHorn;
        const double length = rate / (2. * v.tubeHz);
        const double strength = .55 * v.force + .45 * v.velocity;
        if (!center) {
            if (!horn) jetLoss.setParams(tuba ? 1260. : 2250., .707, rate);
            pitch = d.targetHz;
            effort = strength;
            jetHigh.setParams(tuba ? 520. : horn ? 780. : 1080., .72, rate);
            jetLow.setParams(tuba ? 1420. : horn ? 1940. : 3360., .72, rate);
            edgeHigh.setParams(3250., .86, rate);
            edgeLow.setParams(6100., .72, rate);
            airBand.setParams(tuba ? 1160. : horn ? 1590. : 2250., .92, rate);
            airLow.setParams(tuba ? 2330. : horn ? 2730. : 3300., .65, rate);
        } else if (v.switchLength) {
            // Crossfade two stationary taps through the valve stroke.
            // A slide instead sweeps a single tap with the bore motor.
            oldCenter = center;
            fade = 0.;
        }
        center = length;
        pitch += follow * (d.targetHz * d.slideRatio - pitch);
        effort += follow * (strength - effort);
        focus += follow * (v.brightness - focus);
        if (--clock <= 0) {
            clock = 16;
            update(d, v);
        }

        // The control update runs every 16 samples. A step at the
        // output would print that clock onto a sounding note.
        level += follow * (targetLevel - level);
        // The lip port uses normalized units. Convert flow to pressure
        // using each instrument's effective characteristic impedance.
        const double forward = lip.pressure + waveImpedance * lip.flow;
        wave = flushDenormal(loss * wave + (1. - loss) * forward);
        path.write(wave);
        jetPath.write(lip.jetFlow + lip.sweptFlow);
        auto read = [&](const CubicDelayLine& line, double distance) {
            double sample = line.read(center + distance);
            if (fade < 1.) {
                const double previous = line.read(oldCenter + distance);
                sample = previous + fade * fade * (3. - 2. * fade) * (sample - previous);
            }
            return sample;
        };
        // Pressure fronts shorten the forward transit time. A predictor
        // samples the wave halfway to the requested point on the front.
        const double travel = rate * slope;
        const double mid = -.5 * travel * std::tanh(read(path, 0.));
        offset = std::clamp(-travel * std::tanh(read(path, mid)), offset - .85, offset + .85);
        const double front = std::tanh(compression * read(path, offset)) / compression;
        const double delayedJet = read(jetPath, .84 * offset);
        // A newly released jet is still gathering speed at the mouth.
        // Radiate the contact edge only as the column establishes itself.
        const double attack = horn ? 0. : std::min(1., 1.65 * d.tonguedOnset);
        const double lossMix = tuba ? .70 + .30 * attack : attack;
        const double filtered = horn ? delayedJet : jetLoss.processLowpass(delayedJet);
        const double direct = jetHigh.processHighpass(delayedJet + lossMix * (filtered - delayedJet));
        const double jet = jetLow.processLowpass(direct);
        // Keep the high partials tied to lip closure, even at the
        // brightest attacks. No boost is applied to the diffuse air.
        const double edge = edgeLow.processLowpass(edgeHigh.processHighpass(direct));
        fade = std::min(1., fade + (tuba ? 1./.014 : 1./.008) / rate);

        const auto band = high.processAll(front);
        double out = band.hp + blend * band.bp;
        out += bodyGain * body.k * body.processBandpass(out);
        out += middleGain * middle.k * middle.processBandpass(out);
        out += rimGain * rim.k * rim.processBandpass(out);
        out = skirt.processLowpass(ceiling.processLowpass(out));
        // Escaping air is shaped, follows the arriving wave and closes
        // with the tongue. There is no independent broadband attack.
        const double puff = airLow.processLowpass(airBand.processBandpass(v.noise));
        air = flushDenormal(air + follow * (d.tongueOpen * std::abs(front) - air));
        const double diffuse = .06 * v.reedNoise * air * (.13 + v.strain + .26 * d.tonguedOnset) * puff;
        const double bite = edgeGain * (.28 + effort + .4 * d.tonguedOnset) * (1. - .84 * attack);
        return level * (out + jetGain * jet + bite * edge + diffuse);
    }
};

} // namespace chimerax::dsp
