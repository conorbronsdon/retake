#pragma once
#include "cubic_delay.hpp"
#include "dsp_utils.hpp"
#include "piano_envelopes.hpp"
#include "piano_scale.hpp"
#include "piano_voicing.hpp"
#include "zdf_svf.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace chimerax::dsp {

namespace piano_model {

// Effective geometry of one wire, in SI units. Wrapping adds mass but
// carries negligible axial stress in this approximation.
struct Wire {
    double mass, wrapFraction, axialHz;

    static Wire fromScale(double length, double fundamental, double tension,
                          double taper) noexcept {
        constexpr double steelDensity = 7860, young = 200.e9;
        const double speed = 2 * length * fundamental;
        const double mu = tension / (speed * speed);
        // The core diameter tapers from 1.21 mm at A0 to 1.09 mm.
        // On plain wire all of the inferred mass belongs to the core.
        const double diameter = .00109 + .00012 * taper;
        const double core = std::min(mu, .25 * std::numbers::pi * diameter * diameter * steelDensity);
        const double area = core / steelDensity;
        return {mu * length, (mu - core) / mu, std::sqrt(young * area / mu) / (2 * length)};
    }
};

// Log frequency offsets are fixed for the life of each key. The
// geometric mean of the strings retains the tuned frequency.
struct Unison {
    double left = 0, right = 0, bendLeft = 0, bendRight = 0;

    static Unison forKey(int note, double spread) noexcept {
        const int strings = piano::wires(note);
        if (strings < 2 || spread <= 0) return {};
        // A cent spans more Hz higher up. Keep the two beat rates
        // distinct and narrow the spread on short treble strings.
        const double high = std::clamp((note - 70.) / 26, 0., 1.);
        const double width = 3.85 + .62 * std::sin(2.4 * note) + .26 * std::sin(.83 * note);
        const double step = width * spread * (1 - .35 * high) * std::numbers::ln2 / 1200;
        const double drift = std::sin(1.33 * note);
        const double skew = strings == 3 ? std::copysign(.07, drift) + .04 * drift : 0.;
        return {-step * (1 + skew), strings == 3 ? step * (1 - skew) : 0.,
                spread * .046 * std::sin(.586 * note),
                strings == 3 ? spread * .046 * std::sin(1.85 * note) : 0.};
    }

    std::array<double, 3> ratios(double b, double n) const noexcept {
        // d log(f_n) / d log(B) from the stiff-string dispersion law,
        // zero on the fundamental. One stiffness error per wire.
        const double bend = .5 * b * (n * n - 1) / ((1 + b) * (1 + b * n * n));
        const double l = std::exp(left + bend * bendLeft);
        const double r = std::exp(right + bend * bendRight);
        return {1 / (l * r), l, r};
    }
};

} // namespace piano_model

namespace pianoVoice = piano_model::voicing;

// A course is one key's set of strings. See PIANO.md for the model,
// approximations and parameter map. All storage is reserved in prepare().
class GrandPiano {
    static constexpr double pi = std::numbers::pi;
#ifdef CHIMERAX_PIANO_HARNESS
    static constexpr size_t maxModes = 220;
#else
    static constexpr size_t maxModes = 88;
#endif
    static constexpr size_t splitModes = 10;
    static constexpr int maxCourses = 32;

    static constexpr double squared(double x) noexcept { return x * x; }

    static double smoothStep(double x) noexcept {
        x = std::clamp(x, 0., 1.);
        return x * x * (3 - 2 * x);
    }

    // Energy coordinates (omega * displacement, velocity). A rotation
    // remains well conditioned even at A0 with 4x oversampling.
    struct Mode {
        double x = 0, v = 0, c = 0, s = 0;

        void tune(double hz, double loss, double dt) noexcept {
            const double a = 2 * pi * hz * dt, r = std::exp(-loss * dt);
            c = r * std::cos(a);
            s = r * std::sin(a);
        }

        double freeX() const noexcept { return c * x + s * v; }

        void rotate(double attenuation) noexcept {
            const double next = c * x + s * v;
            v = (c * v - s * x) * attenuation;
            x = next * attenuation;
        }
    };

    // Adapted from Physix PianoHammer. Backward evaluation of compression
    // gives a scalar monotone equation with a root in [0, freeCompression].
    // Use fixed p = 5/2 so the inner solve only needs one square root.
    struct Hammer {
        double x = 0, speed = 0, mass = 0, stiffness = 0, compression = 0;
#ifdef CHIMERAX_PIANO_HARNESS
        double exponent = 2.5, hysteresisScale = 1;
#else
        static constexpr double exponent = 2.5, hysteresisScale = 1;
#endif
        double time = 0;
        bool active = false;

        double step(double freeString, double compliance, double dt) noexcept {
            const double freeX = x + dt * speed;
            const double gap = freeX - freeString;
            double force = 0;
            if (gap > 0) {
                const double a = dt * dt / mass + compliance;
                const double h = 0.085 * hysteresisScale / dt;
                double lo = 0, hi = gap, e = gap;
                for (int i = 0; i < 8; ++i) {
                    const double k = exponent == 2.5 ? stiffness * e * std::sqrt(e)
                                                   : stiffness * std::pow(e, exponent - 1);
                    const double hysteresis = std::max(0.0, 1 + h * (e - compression));
                    force = k * e * hysteresis;
                    const double error = e + a * force - gap;
                    if (std::abs(error) < 1.e-12) break;
                    if (error > 0) hi = e;
                    else lo = e;
                    const double next = e - error / (1 + a * k * (exponent * hysteresis + h * e));
                    e = (next > lo && next < hi) ? next : 0.5 * (hi + lo);
                }
                force = std::min({force, gap / a, 1800.0});
                compression = gap - a * force;
            } else {
                compression = 0;
                if (speed < 0 && gap < -0.0004) active = false;
            }
            speed -= dt * force / mass;
            x += speed * dt;
            time += dt;
            if (time > 0.016) active = false;
            return force;
        }
    };

public:
    static constexpr uint8_t demoSource = 1;
    struct Strike {
        double hardness, position, force, tone, spread, stiffness;
        bool soft;
        double panWidth = .28;
    };
    struct Output {
        double left = 0, right = 0, excitation = 0, envelope = 0;
    };

private:
    // Contiguous coordinates let the independent partials advance in
    // parallel. Only split unisons need a separate bridge coupling step.
    struct Modes {
        using Values = std::array<double, maxModes>;
        Values x{}, v{}, c{}, s{}, drive{}, sense{}, radiation{}, damperRelief{};
        std::array<double, splitModes> bridgeLoss{}, rocking{}, sideRadiation{};
#ifdef CHIMERAX_PIANO_HARNESS
        pianoVoice::PartialGains<maxModes> partials;
#endif

        double pressureGain(size_t i) const noexcept {
#ifdef CHIMERAX_PIANO_HARNESS
            return partials.gain[i];
#else
            (void)i;
            return 1.;
#endif
        }

        double freeX(size_t i) const noexcept {
            return c[i] * x[i] + s[i] * v[i];
        }

        void rotate(size_t i, double damp, double impulse) noexcept {
            const double speed = v[i] + impulse;
            const double next = c[i] * x[i] + s[i] * speed;
            v[i] = (c[i] * speed - s[i] * x[i]) * damp;
            x[i] = next * damp;
        }

        // Skip the hammer projection entirely once the felt lifts off.
        template<bool contact>
        double advance(size_t first, size_t count, double damp, double relief,
                       double force, double& predicted) noexcept {
            double pressure = 0, displacement = 0;
#if defined(__clang__)
#pragma clang loop vectorize(enable)
#endif
            for (size_t i = first; i < count; ++i) {
                const double attenuation = contact ? damp : damp + relief * damperRelief[i];
                rotate(i, attenuation, contact ? drive[i] * force : 0);
                pressure += x[i] * radiation[i] * pressureGain(i);
                if constexpr (contact) displacement += freeX(i) * sense[i];
            }
            if constexpr (contact) predicted += displacement;
            return pressure;
        }
    };

    struct LongitudinalMode : Mode {
        size_t first = 0, end = 0;
        double drive = 0;
    };

    static double stringFrequency(int note) noexcept {
        const double semis = note - 69;
        const double stretch = 0.000085 * semis * semis * semis;
        return 440 * std::exp2((semis + stretch / 100) / 12);
    }

    struct Course {
        static constexpr double strikeTime = .058;
        Modes modes;
        std::array<Mode, splitModes> second{}, third{};
        // On a restrike, track just the new impulse in the strongest
        // modes. This lets it build without fading the ringing note or
        // retriggering that note's entire soundboard response.
        static constexpr size_t strikeModes = 16;
        std::array<double, strikeModes> strikeX{}, strikeV{};
        double residual = 0, strikeGain = 0;
        Hammer hammer;
        int note = -1, strings = 1, struck = 1;
        size_t count = 0;
        uint8_t source = 0;
        unsigned held = 0;
        bool captured = false, forced = false;
        double pan = 0, loss = 0, damper = 0, returnStart = 0, age = 0, level = 0, last = 0;
        piano_model::Unison tuning;
        double fundamental = 0, b = 0, position = 0, invMass = 0, wireShare = 1;
        double compliance = 0, freeString = 0, key = 0, lastForce = 0, colour = 0;
        ZdfSvf bassBridge, bassBoard;
        std::array<LongitudinalMode, 5> axial{};
        double axialHz = 0, axialLead = 0, axialRate = 0;
        double axialGain = 0, winding = 0, longWire = 0, feltLoss = 0;
        size_t axialCount = 0;
        double bass = 0, bridgeGain = 1, attackRate = 0, early = 0;
        double wireContact = 0, upperContact = 0, boardContact = 0;
        double localDrive = 0, filteredWire = 1, directWire = 0;
        double shank = 0, keybed = 0, hammerDrive = 0, brilliance = 0;
        double onset = 0, action = 0, loading = 0, side = 0, prompt = 0, scale = 0;
        double promptDelta = 0, wireDelta = 0, transition = 1;

        // The shifted action misses the left wire. It still moves
        // through the bridge but cannot push back against the hammer.
        double contactMean(double a, double left, double right) const noexcept {
            return (a + (struck == strings ? left : 0) + right) / struck;
        }

        bool open() const noexcept {
            return !forced && (held || captured || !piano::hasDamper(note));
        }

        // Over this short interval the individual unisons move almost
        // together. Use the primary wire for the new contribution.
        // The full bank alone interacts with the hammer and dampers.
        double strikeSignal(double damp, double relief, double force) noexcept {
            double result = 0;
            const auto n = std::min(count, strikeModes);
            for (size_t i = 0; i < n; ++i) {
                const double speed = strikeV[i] + modes.drive[i] * force;
                const double next = modes.c[i] * strikeX[i] + modes.s[i] * speed;
                const double attenuation = damp + relief * modes.damperRelief[i];
                strikeV[i] = (modes.c[i] * speed - modes.s[i] * strikeX[i]) * attenuation;
                strikeX[i] = next * attenuation;
                result += strikeX[i] * modes.radiation[i] * modes.pressureGain(i);
            }
            return result * scale;
        }

        // Free motion at the contact point for the next hammer solve.
        // The bridge sees every wire, even when the action is shifted.
        double freeUnison(size_t i) const noexcept {
            const double x = modes.freeX(i), left = second[i].freeX(), right = third[i].freeX();
            const double bridge = (x + left + right) * wireShare;
            const double contact = struck == strings ? bridge : (x + right) / struck;
            return (contact - modes.bridgeLoss[i] * bridge) * modes.sense[i];
        }

        // A transverse pair separated by k mode numbers drives longitudinal
        // mode k through the change in tension. Keep six pairs whose sum
        // frequencies lie near its resonance (Bank & Sujbert, see PIANO.md).
        void tuneLongitudinal(double f, double dt, size_t parents) noexcept {
            const size_t previous = axialCount;
            axialCount = 0;
            // Pitch bend changes the driving partials. It does not
            // change the speaking length or the steel core.
            const double ratio = axialHz / f;
            for (size_t k = 1; k <= axial.size(); ++k) {
                const double order = static_cast<double>(k);
                const double hz = axialHz * order;
                if (hz >= 5300 || hz * dt >= .43 || parents <= k) break;
                // Invert the stiff string dispersion law at half the target
                // frequency, then straddle that partial with the two parents.
                const double half = ratio * order * .5;
                const double square = half * half * (1 + b);
                const double centre = std::sqrt(2 * square / (1 + std::sqrt(1 + 4 * b * square)));
                const size_t first = static_cast<size_t>(std::max(0., centre - order * .5 - 3));
                const size_t end = std::min(first + 6, parents - k);
                if (first >= end) break;
                auto& mode = axial[k - 1];
                if (k > previous) mode = {};
                mode.first = first;
                mode.end = end;
                mode.tune(hz, 39 + .026 * hz, dt);
                const double fade = std::min({1., (5300 - hz) / 800, (.43 - hz * dt) / .04});
                mode.drive = (k % 2 ? 1 : -1) * axialGain * dt * 2 * pi * hz * fade;
                axialCount = k;
            }
        }

        double longitudinal(double damp) noexcept {
            double pressure = 0;
            for (size_t j = 0; j < axialCount; ++j) {
                auto& mode = axial[j];
                double tension = 0;
                for (size_t i = mode.first; i < mode.end; ++i) {
                    const size_t k = i + j + 1;
                    double product = modes.x[i] * modes.x[k];
                    if (strings > 1 && i < splitModes) {
                        // Each wire stretches independently. Above the
                        // split, the upper parent is shared by the course.
                        product += second[i].x * (k < splitModes ? second[k].x : modes.x[k]);
                        if (strings == 3)
                            product += third[i].x * (k < splitModes ? third[k].x : modes.x[k]);
                        product *= wireShare;
                    }
                    tension += product;
                }
                mode.v += tension * mode.drive;
                mode.rotate(damp);
                pressure += mode.v;
            }
            return pressure;
        }

        void tune(double dt, double pitch) noexcept {
            const double f = fundamental * std::exp2(pitch / 12);
            const size_t previous = count;
            count = 0;
            compliance = freeString = 0;
            const double middle = std::exp(-squared((key - .535) / .16));
            const double upper = std::clamp((key - .48) * 6, 0., 1.);
            // The point of application moves along the bridge with each
            // course. Crossfade the radiation patterns over several keys.
            const double upperBass = bass * std::clamp((note - 39.) / 7, 0., 1.);
            const double tenor = std::exp(-squared((note - 56.) / 5));
            const double treble = std::exp(-squared((note - 71.) / 7));
            const double highBridge = smoothStep((note - 73.) / 12);
            const double shortWire = std::exp(-squared((note - 76.) / 6));
            const double plain = std::clamp((note - 50.) / 7, 0., 1.)
                               * std::clamp((82. - note) / 12, 0., 1.);
            // The bass bridge and plate radiate poorly below their first
            // resonances. Their phase response spreads the first reflected
            // pulses over time. Lower Q along the bass bridge, where
            // the two peaks could otherwise drown out the higher modes.
            // Keep both filter states through a restrike.
            if (bass > 0) {
                bassBridge.setParams(79 * bass, 2.2 - .84 * longWire, 1 / dt);
                bassBoard.setParams(124 * bass, 1.75 - .78 * longWire, 1 / dt);
            }
            size_t parents = 0;
            const double bandwidth = pianoVoice::mode_bandwidth(note);
            const size_t limit = std::min(maxModes, static_cast<size_t>(88 * bandwidth));
            for (size_t i = 0; i < limit; ++i) {
                const double n = static_cast<double>(i + 1);
                const double hz = f * n * std::sqrt((1 + b * n * n) / (1 + b));
                // Only the deepest keys need more than 64 modes to
                // reach the audible upper band of a wound string.
                if (hz * dt >= .45 || hz > 18000 || (i >= 64 && hz > 4200 * bandwidth)) break;
                if (i >= previous) {
                    modes.x[i] = modes.v[i] = 0;
                    if (i < splitModes) second[i] = third[i] = {};
                }
                // The quadratic drive must also fit below Nyquist.
                if (hz * dt < .22) parents = i + 1;
                Mode m;
                const double width = n * (0.008 + 0.019 * key)
                                   * (1 - .20 * upperBass) * pianoVoice::contact_width(note);
                const double phi = std::sin(pi * n * position) / (1 + width * width);
                // Low bridge mobility at some partials allows upper modes
                // to outlast the fundamental. Bulk and bridge loss are
                // applied separately in step().
                // On a long wound string even a midrange frequency can
                // have a high mode number. Let frequency dominate its loss.
                const double mobility = std::sin(.037 * hz + 11 * key) * pianoVoice::mobility(note);
                const double lossRate = (.004 - .00384 * bass) * n * n * pianoVoice::mode_loss(note)
                                      + (2.3 - .9 * middle) * (1 - .30 * bass) * 1.e-7 * hz * hz
                                      * pianoVoice::high_damping(note);
                const double sigma = lossRate * (1 - .12 * bass) * (1 + .62 * mobility);
                double bridgeLoss = dt * loading * (1 - (i == 0 ? 0 : .86 * middle));
                bridgeLoss += dt * bass * (i == 0 ? .98 : i < 4 ? .60 : .15);
                // The long courses retain their low partials as the
                // brighter common motion dies away.
                bridgeLoss *= 1 - .50 * longWire / (1 + squared(hz / 184));
                bridgeLoss *= (1 + .51 * mobility) * pianoVoice::bridge_loss(note);
                modes.drive[i] = dt * invMass * phi;
                modes.sense[i] = phi / (2 * pi * hz);
                // A pad near a node removes less energy from that mode.
                // Average cos² over a finite felt footprint. A second,
                // bounded term lets some high partials outlast the bass.
                const double pad = pi * n * (.124 + .018 * key);
                const double node = .5 + .5 * std::cos(2 * pad) / (1 + squared(.087 * n));
                modes.damperRelief[i] = (.15 + .12 * bass) * node
                    + .25 * bass * hz * hz / (hz * hz + 600 * 600);

                // Bridge slope alternates sign at the far end. Include
                // finite hammer width and high-frequency radiation rolloff.
                const double z = hz / ((2200 + colour * 5500) * pianoVoice::radiation_cutoff(note));
                auto& radiation = modes.radiation[i];
                radiation = (i % 2 ? -1 : 1) / (std::sqrt(1 + b * n * n) * (1 + z * z));
                // Broad radiation maxima of a ribbed soundboard.
                // The bridge sees a different mobility along its length.
                const double lowBand = (hz - 520) / 75;
                const double highBand = (hz - 2200) / 700;
                const double colouration = 1 + (.35 * middle) / (1 + lowBand*lowBand)
                    + (.12 + .43 * upper) / (1 + highBand*highBand);
                const double ripple = .105 + .15 * bass * hz / (hz + 300);
                radiation *= colouration * (1 + ripple * std::sin(.026 * hz + key * 22));
                if (bass > 0) {
                    const double lowMid = (hz - 175) / 28;
                    const double mid = (hz - 575) / 55;
                    const double shoulder = (hz - 850) / 460;
                    const double presence = (hz - 1680) / 800;
                    const double clarity = std::min(hz * hz / 4000000, 2.25);
                    radiation *= 1 + bass * (.42 / (1 + mid*mid) - (i ? .32 : 0) / (1 + lowMid*lowMid)
                                          + (.86 + .24 * winding - .34 * upperBass) / (1 + presence*presence)
                                          + (.35 + .25 * winding) * clarity);
                    radiation *= 1 - bass * (.11 + .33 * winding) / (1 + shoulder*shoulder);
                    radiation *= 1 - .23 * upperBass * hz * hz / (hz * hz + 480 * 480);
                    // Weight the low board modes more heavily along the
                    // bass bridge. Here even a third or fourth partial
                    // can lie close to the first soundboard resonances.
                    const double lowWeight = i < 2 ? .34 : .90;
                    radiation *= 1 + lowWeight * longWire / (1 + squared((hz - 108) / 64));
                    if (i > 0) radiation *= 1 + .25 * longWire / (1 + squared((hz - 440) / 305));
                    if (i == 0) radiation *= 1 - .12 * bass * (1 - winding) - .06 * upperBass;
#ifdef CHIMERAX_PIANO_HARNESS
                    // Output-only probes of the board's low-mid and upper bands.
                    // Neither changes the string's bridge losses or compliance.
                    radiation *= 1 + bass * (pianoVoice::bass_body(note) - 1) / (1 + squared((hz - 385) / 235));
                    radiation *= 1 + bass * (pianoVoice::bass_presence(note) - 1) / (1 + squared((hz - 3400) / 1220));
#endif
                }
                // Plain wire has a second radiation band above the main
                // board modes. Taper the change along the bridge.
                const double presence = std::min(hz * hz / 5000000, 1.) / (1 + squared((hz - 3950) / 1250));
                const double shoulder = 1 / (1 + squared((hz - 1640) / 800));
                radiation *= (1 - .22 * shortWire) * (1 + plain * (1.28 * presence - .27 * shoulder));
                if (i == 0) {
                    radiation *= pianoVoice::fundamental_radiation(note);
                    radiation *= (1 - .48 * tenor) / (1 + .54 / (1 + lowBand*lowBand));
                } else {
                    radiation *= 1 - .36 * treble * shoulder;
                    radiation *= 1 - .33 * upperBass / (1 + squared((hz - 810) / 290));
                    // Let the first overtones carry more of the colour as the
                    // separate high-pass path fades out on short courses.
                    if (i == 1) {
                        radiation *= 1 - .18 * treble + .22 * highBridge + 1.15 * smoothStep((note - 90.) / 6);
                    } else {
                        radiation *= 1 - .14 * middle + .48 * tenor * shoulder;
                        radiation *= 1 - .23 * (1 - bass) * smoothStep((hz - 1900) / 2300);
                        if (i == 2) radiation *= 1 + .38 * highBridge;
                    }
                }
                double response;
                const bool unison = i < splitModes && strings > 1;
                if (unison) {
                    modes.rocking[i] = .19 * mobility * pianoVoice::bridge_rocking(note);
                    // At long wavelengths the wires radiate together.
                    // Keep the unfiltered difference signal small even
                    // when the shifted hammer hits only one wire.
                    modes.sideRadiation[i] = radiation * (1 - bass / (1 + squared(hz / 400)));
                    const auto ratios = tuning.ratios(b, n);
                    m.tune(hz * ratios[0], sigma, dt);
                    second[i].tune(hz * ratios[1], sigma, dt);
                    if (strings == 3) third[i].tune(hz * ratios[2], sigma, dt);
                    const double share = static_cast<double>(strings) / struck;
                    response = contactMean(m.s, second[i].s, third[i].s) * (share - bridgeLoss);
                    modes.drive[i] *= share;
                    modes.bridgeLoss[i] = bridgeLoss;
                } else {
                    // A single oscillator loses energy at the bridge on
                    // every rotation. Fold that loss into the coefficients.
                    m.tune(hz, sigma, dt);
                    m.c *= 1 - bridgeLoss;
                    m.s *= 1 - bridgeLoss;
                    response = m.s;
                }
                modes.c[i] = m.c;
                modes.s[i] = m.s;
                compliance += dt * invMass * phi * response * modes.sense[i];
                // Pitch, sample rate or a new strike changed the projection.
                if (i < previous) freeString += unison ? freeUnison(i) : modes.freeX(i) * modes.sense[i];
                ++count;
            }
            tuneLongitudinal(f, dt, parents);
        }

        void strike(int midi, uint8_t src, double velocity, const Strike& p,
                    double dt, double pitch) noexcept {
            note = midi;
            source = src;
            ++held;
            forced = false;
            age = damper = returnStart = 0;
            key = static_cast<double>(note - piano::first) / (piano::keys - 1);
            // Crossfade from the wound-string response to the plain-wire
            // response over C3..C4, independently of the unison count.
            bass = smoothStep((60.0 - note) / 12);
            winding = std::max(0., 1 - (note - piano::first) / 20.);
            longWire = std::clamp((49. - note) / 7, 0., 1.);
            // The broad pads on wrapped strings reach their largest
            // loss near the break. The lighter treble felt loads a
            // group of three wires more gently.
            const double woundLoss = std::lerp(19 + 40 * key,
                12.5 + .010 * squared(note - piano::first), longWire);
            feltLoss = std::lerp(23 + 16 * key, woundLoss, bass) * pianoVoice::damper_loss(note);
            bridgeGain = 1 - bass * (.48 - .10 * winding * winding);
            pan = (key - 0.5) * 2 * p.panWidth;
            strings = piano::wires(note);
            wireShare = 1. / strings;
            struck = piano::struckWires(note, p.soft);
            fundamental = stringFrequency(note);
            const double length = std::min(2.02, 0.68 * std::exp2((60 - note) / 12.8));
            const double waveSpeed = 2 * length * fundamental;
            // Infer each wire at its nominal pitch. The winding loads
            // the axial modes and increases the transfer to the bridge.
            const auto wireScale = piano_model::Wire::fromScale(length, fundamental,
                                                                 850 - 200 * key, winding);
            axialHz = wireScale.axialHz;
            axialLead = .18 + .5 * wireScale.wrapFraction;
            axialGain = (12 + 30 * wireScale.wrapFraction) / waveSpeed * pianoVoice::axial_gain(note);
            invMass = 2 / (wireScale.mass * strings);
            // Copper winding adds mass with less bending stiffness than
            // a solid wire of the same linear density.
            b = (.00010 - .00005 * bass + (.00023 - .00005 * bass) * std::exp(-(8 + 4*bass) * key)
                 + .011 * std::pow(key, 5.15))
                * (0.12 + 2.2 * p.stiffness);
            // The wound scale reaches minimum dispersion near C2. Above
            // the break the plain cores get progressively stiffer. Keep
            // the endpoints of the scale outside the measured span.
            const double wound = smoothStep((note - 25.) / 7) * (1 - smoothStep((note - 34.) / 8));
            const double breakScale = smoothStep((note - 41.) / 7) * (1 - smoothStep((note - 49.) / 9));
            const double plainScale = smoothStep((note - 41.) / 9) * (1 - smoothStep((note - 88.) / 9));
            b *= 1 - .40 * wound + .185 * breakScale
                   + plainScale * (.18 + .16 * smoothStep((note - 78.) / 9));
            b *= pianoVoice::dispersion(note);
            tuning = piano_model::Unison::forKey(note, p.spread * pianoVoice::unison_spread(note));
            // The strike line bends toward the end of the string near
            // the scale break, shifting the weak partial near mode eight.
            const double shift = .014 * smoothStep((note - 32.) / 10) * (1 - smoothStep((note - 54.) / 7));
            position = (0.072 + 0.112 * (p.position - shift)) * (1 - 0.22 * key * key);
            position *= pianoVoice::strike_position(note);
            colour = p.tone;
            const double mid = std::exp(-squared((key - .525) / .14));
            const double sustain = 1 - .40 * std::exp(-squared((note - 76.) / 8));
            // The common motion loses energy to the bridge. Preserve
            // more of the relative motion at the bass/tenor break.
            const double tenor = std::exp(-squared((note - 54.) / 9));
            loss = (.15 + 2.85 * key * key + .58 * mid) * sustain * (1 - .42 * tenor);
            loading = (.11 + 1.42 * key * key + 1.02 * mid) * sustain * (1 - .16 * tenor);
            tune(dt, pitch);

            // Start at the current displacement, preserving both phases
            // of every mode on a restrike with the pedal held.
            hammer = {};
            for (size_t i = 0; i < count; ++i) {
                const double x = i < splitModes ? contactMean(modes.x[i], second[i].x, third[i].x) : modes.x[i];
                hammer.x += modes.sense[i] * x;
            }
            lastForce = 0;
            hammer.active = true;
            hammer.mass = (0.0115 - 0.007 * key) * pianoVoice::hammer_mass(note);
#ifdef CHIMERAX_PIANO_HARNESS
            hammer.exponent = 2.5 * pianoVoice::compression_exponent(note);
            hammer.hysteresisScale = pianoVoice::hysteresis(note);
#endif
            hammer.speed = (0.18 + 4.65 * std::pow(velocity, 1.42)) * (0.4 + p.force)
                         * (p.soft ? .68 - .045 * bass : 1.0) * pianoVoice::hammer_speed(note);
            // Treble contact must shorten with the speaking period or
            // the returning wave cancels the fundamental before lift-off.
            const double treble = std::max(0.0, (key - 0.55) / 0.45);
            // A fast hammer compresses the denser inner felt. The softer
            // bass hammers start hardening later than the smaller crowns
            // on plain wire. The transition overlaps the string break.
            const double speed = std::max(0., hammer.speed - .45 + .22 * bass);
            const double plain = std::clamp((note - 52.) / 7, 0., 1.);
            const double crown = plain * (.027 + .47 * hammer.speed / (hammer.speed + 1.28));
            const double hardening = (1 - plain * plain) * speed / (speed + .43);
            // Compression already stiffens the felt during the solve.
            // Limit the extra softening at slow hammer speeds, especially
            // when the shifted action is also using a softer patch of felt.
            const double response = pianoVoice::velocity_hardening(note);
            const double layer = (1 - (.40 + .085 * winding) * hardening * response)
                               * (1 - crown * response);
            const double range = smoothStep((note - 24.) / 12) * smoothStep((74. - note) / 16);
            const double contactScale = std::lerp(layer, std::min(layer, .65 - .02 * bass),
                                                  range * (p.soft ? .90 : .61));
            // A denser layer of felt comes into play on the longer courses
            // under a firm blow. Leave the una corda patch unchanged.
            const double compact = p.soft ? 0 : smoothStep((hammer.speed - .9) / 1.65)
                * smoothStep((note - 33.) / 10) * (1 - smoothStep((note - 53.) / 8));
            const double compressionScale = .00188 * (1 - .115 * compact) * (1 - .176 * bass - .23 * winding)
                                          * (contactScale + .04 * std::exp(-squared((note - 48.) / 5)))
                                          * std::pow(.127, key) * std::exp(-1.72 * treble);
            // The shifted action already excites fewer wires. Applying
            // another full unison reduction to the crown stiffness on a
            // two-wire bass course would smother the upper partials.
            const double feltScale = p.soft ? std::lerp(.5 * struck / strings, .85, bass) : 1;
            hammer.stiffness = (18 + 41 * key) * std::exp2(3.2 * (p.hardness - 0.5) + 2 * (p.tone - 0.5))
                             * feltScale / std::pow(compressionScale, hammer.exponent)
                             * pianoVoice::hammer_stiffness(note);
            // The first common motion of a unison radiates more strongly
            // than its aftersound. Leave an already ringing note intact.
            const double fast = std::clamp((key - .54) * 5.2, 0., 1.);
            residual = onset;
#ifdef CHIMERAX_PIANO_HARNESS
            modes.partials.strike(note, velocity, residual > .02);
#endif
            if (residual > .02) {
                strikeX.fill(0);
                strikeV.fill(0);
            }
            // Short courses radiate more of the first wave directly.
            // A strong copy through the rim's 3–13 ms paths can cancel
            // and then reinforce a treble note like a second strike.
            const double shortCourse = smoothStep((note - 65.) / 16);
            localDrive = 4.8 - 3.88 * bass - .74 * winding - 4 * shortCourse;
            strikeGain = .27 + .40 * bass + .56 * fast + .45 * shortCourse;
            scale = (.116 - .034 * key) * (1 - .24 * bass) * (1 - .32 * fast)
                  / (1 + .18 * key + 1.12 * fast);
            scale *= (1 - .12 * std::exp(-squared((note - 60.) / 5)))
                   * (1 + .14 * winding + .10 * std::exp(-squared((note - 69.) / 6)));

            // The mechanical path precedes the far-end wave by as much
            // as 16 ms at A0. Keep it below the string, even at pianissimo.
            const double bassAttack = bass * (2 - bass);
            action = hammer.speed * .024 * (1 - .84 * bassAttack) * (.4 + .6 * bassAttack);
            action *= pianoVoice::key_noise(note);
            shank = hammer.speed * .007 * (.52 + .48 * bass - .54 * winding);
            keybed = .068 - .033 * bass + std::min(.58, 1.30 * squared(key * key));
            hammerDrive = (.40 + 1.5 * key) * (.93 - .68 * bass) * (1 - .33 * fast);
            // A plain wire transmits a short pressure pulse to the bridge
            // ahead of the main transverse motion. The lighter hammers
            // excite less of the low keyframe sound and more local modes.
            const double crownHit = smoothStep((note - 70.) / 14);
            const double top = smoothStep((note - 88.) / 8);
            const double plainHit = 1 - bass;
            const double contact = 1 - .48 * top;
            // The very shortest contacts already have a steep force slope.
            const double tip = 1 - .67 * smoothStep((note - 96.) / 12);
            // The higher bridge modes carry more of the initial sound on
            // the longer, plain courses. Both groups meet in the treble.
            const double pulse = .001 * contact * tip;
            wireContact = pulse * (.25 * plainHit + .75 * crownHit);
            upperContact = pulse * (.70 * plainHit + .30 * crownHit);
            boardContact = .60 * crownHit * contact;
            keybed *= (1 - .62 * smoothStep((note - 58.) / 22)) * (1 - .42 * top);
            hammerDrive *= (1 - .36 * plainHit) * (1 - .34 * top);
            shank *= (1 - .32 * plainHit) * pianoVoice::shank_gain(note);
            // Do not let the short shank pulse dominate soft bass strikes.
            shank *= 1 - bass / (1 + squared(hammer.speed / 2.1));
            localDrive *= (1 - .24 * plainHit) * pianoVoice::early_gain(note);
#ifdef CHIMERAX_PIANO_HARNESS
            // Probe the fast force-transfer path on wound strings. The
            // pressure impulse uses the existing bridge modes and dF/dt.
            upperContact += pulse * bass * pianoVoice::bass_bridge_drive(note);
            wireContact += pulse * bass * pianoVoice::bass_bridge_mid(note);
#endif
            const double wire = std::min(6., .3 + .34 * squared(hammer.speed) + .85 * bass);
            // The cascaded high-pass filters invert the signal at their
            // 2.25 kHz cutoff. Fade out that path before it can cancel
            // the fundamental and expose the wire directly at the top.
            filteredWire = 1 - smoothStep((fundamental - 1300) / 700);
            directWire = .62 * smoothStep((fundamental - 1800) / 1700);

            // The higher partials and the bridge share the old string
            // motion. A step in either gain at a restrike turns that
            // motion into a broadband impulse, especially on bass notes.
            const double wireGain = (.68 + .22 * bass) * wire * (1 - .55 * plainHit * (1 - top))
                                  * pianoVoice::wire_gain(note);
            if (residual > .02) {
                transition = 0;
                promptDelta = (strikeGain - prompt) * (1 - residual);
                wireDelta = (wireGain - brilliance) * (1 - residual);
            } else {
                transition = 1;
                prompt = std::lerp(strikeGain, prompt, onset);
                brilliance = std::lerp(wireGain, brilliance, onset);
            }
            const double travel = (1 - position) / (2 * fundamental);
            const double build = .0075 + .012 / (.85 + hammer.speed) - .001 * fast - .0019 * shortCourse;
            const double buildScale = pianoVoice::attack_build(note);
            attackRate = (1 + .10 * plainHit + .74 * crownHit)
                       / std::lerp(build * buildScale, (.010 + .006 * winding) * buildScale + travel, bassAttack);
#ifdef CHIMERAX_PIANO_HARNESS
            // Even the deliberately slow audition must complete its rise
            // before the separate retrigger projection retires.
            attackRate = std::max(attackRate, 1 / strikeTime);
#endif
            axialRate = 2 * axialHz / attackRate;
        }

        void moveDamper(double dt, double lift) noexcept {
            // Strike resets the felt and travel. Held keys, sostenuto
            // and the undamped top remain clear of the strings.
            if (open()) return;
            double target = 1;
            if (!forced) {
                // A very short MIDI gate can end while the damper is
                // still moving up. Approximate the return by free fall
                // followed by compression of the pad. Broad bass pads
                // make partial contact sooner.
                if (returnStart <= 0) returnStart = std::max(.050, age - dt);
                const double fall = std::clamp((age - returnStart) / .030, 0., 1.);
                const double contact = std::lerp(squared(fall), 1., .78 * bass);
                const double tray = squared(1 - lift) * (1 - .5 * (1 - bass) * lift);
                target = contact * tray;
            }
            // The pedal can still catch a fading note. A transport
            // stop bypasses free fall, even under a held pedal.
            const double speed = forced || target < damper ? 350 : 34 - 10 * bass;
            damper += (target - damper) * dt * speed;
        }

        double step(double dt, double damping, double release, double lift) noexcept {
            age += dt;
#ifdef CHIMERAX_PIANO_HARNESS
            modes.partials.advance(age);
#endif
            moveDamper(dt, lift);
            // Strong early motion can lift the pad on successive cycles.
            // Approximate this intermittent contact with a gradual rise
            // in effective loss. A pad returning later meets a quieter
            // string and seats sooner. Long notes get the full load.
            const double seat = 1 - .70 * std::clamp((.350 - age - .5 * returnStart) / .170, 0., 1.);
            const double loadingRate = forced ? 19 + 40 * key : feltLoss * std::lerp(seat, 1., bass);
            const double rate = loss * (0.45 + 1.6 * damping);
            const double damperLoss = damper * loadingRate / release;
            const double damp = 1 - dt * (rate + damperLoss);
            // Project the unforced motion while updating each mode below.
            // Only this sample's damping and the hammer impulse are unknown.
            const bool striking = hammer.active;
            // During the implicit hammer solve the predicted displacement
            // and every mode must use the same attenuation. Apply the
            // mode-specific correction only after the hammer has lifted.
            const double relief = striking || forced ? 0. : dt * damperLoss;
            // One outer wire of a trichord takes less felt pressure.
            // Node and wire relief combined never exceed 52% of the
            // added loss. All three wires still share the same bridge.
            const double outerRelief = relief * .37 * (1 - bass);
            const double force = striking ? hammer.step(freeString * damp, compliance * damp, dt) : 0;
            lastForce = force;
            double out = 0, difference = 0, nextFree = 0;
            const size_t coupled = strings == 1 ? 0 : std::min(count, splitModes);
            for (size_t i = 0; i < coupled; ++i) {
                auto& b2 = second[i];
                auto& c3 = third[i];
                const double impulse = modes.drive[i] * force;
                if (struck == strings) b2.v += impulse;
                const double decay = damp + relief * modes.damperRelief[i];
                modes.rotate(i, decay, impulse);
                b2.rotate(decay);
                if (strings == 3) {
                    c3.v += impulse;
                    c3.rotate(decay + outerRelief);
                }
                // Dissipate only the in-phase component through the bridge.
                // The differential modes store energy for the aftersound.
                const double x = (modes.x[i] + b2.x + c3.x) * wireShare;
                const double v = (modes.v[i] + b2.v + c3.v) * wireShare;
#ifdef CHIMERAX_PIANO_HARNESS
                // Change only the differential loss, preserving the mean motion.
                const double diff = dt * rate * (pianoVoice::differential_loss(note) - 1);
                modes.x[i] -= diff * (modes.x[i] - x);
                modes.v[i] -= diff * (modes.v[i] - v);
                b2.x -= diff * (b2.x - x);
                b2.v -= diff * (b2.v - v);
                if (strings == 3) {
                    c3.x -= diff * (c3.x - x);
                    c3.v -= diff * (c3.v - v);
                }
#endif
                const double bridge = modes.bridgeLoss[i];
                modes.x[i] -= bridge * x; modes.v[i] -= bridge * v;
                b2.x -= bridge * x; b2.v -= bridge * v;
                if (strings == 3) { c3.x -= bridge * x; c3.v -= bridge * v; }
                if (hammer.active) nextFree += freeUnison(i);
                // A small rocking component of the bridge lets the
                // partials rise and fall as the wires slip out of phase.
                const double rocking = b2.v - (strings == 3 ? c3.v : modes.v[i]);
                const double weight = modes.pressureGain(i);
                out += (.30 * modes.x[i] + .70 * x + modes.rocking[i] * rocking) * modes.radiation[i] * weight;
                difference += (b2.x - (strings == 3 ? c3.x : modes.x[i])) * modes.sideRadiation[i] * weight;
            }
            out += striking ? modes.advance<true>(coupled, count, damp, relief, force, nextFree)
                            : modes.advance<false>(coupled, count, damp, relief, force, nextFree);
            freeString = nextFree;
            double axialPressure = longitudinal(damp);
            if (axialCount && onset < 1) {
                // Both bridge paths receive the first axial wave after
                // (1 - position) / (2 fL). Use the continuous string
                // onset so a restrike cannot restart a ringing mode.
                const double travel = axialRate * (onset + dt * attackRate);
                axialPressure *= smoothStep(.6 * (travel - (1 - position)));
            }
            out += axialPressure;
            // Distribute the change over 4 ms with zero slope at both
            // ends. Leave the existing waves and the hammer clock intact.
            if (transition < 1) {
                const double next = smoothStep(age * 250);
                prompt += (next - transition) * promptDelta;
                brilliance += (next - transition) * wireDelta;
                transition = next;
            }
            prompt *= 1 - dt * (17 - 10 * bass);
            const double gain = scale * (1 + prompt);
            const double pressure = out * gain;
            const double arrival = std::min(1., age * attackRate);
            // The first wave excites the board and rim while the direct
            // tone builds. Never send a second pulse as the damper falls.
            early = 0;
            if ((age - dt) * attackRate < 1) {
                onset = std::min(1.0, onset + dt * attackRate);
                early = pressure * localDrive * (1 - onset) * (1 - arrival) * transition;
            } else {
                // Re-arm the attack more slowly while the felt is
                // bouncing. The modes already lose energy on contact.
                const double rearm = forced ? .55 - .16 * bass : std::lerp(.33 * seat, .39, bass);
                onset *= 1 - dt * rearm * damper * damperLoss;
            }
            // Both curves have zero slope at full level. The damper
            // re-arms the rise, so a held pedal preserves vibrating wires.
            const double rise = squared(onset) * std::lerp(onset * (4 - 3 * onset), 3 - 2 * onset,
                                                          bass * (1 - winding));
            last = pressure * rise;
            if (axialCount && rise < 1)
                last += gain * (1 - rise) * axialLead * axialPressure;
            if (residual > .02 && age < strikeTime) {
                const double fresh = strikeSignal(damp, relief, force * struck / strings);
                const double attack = squared(arrival) * arrival * (4 - 3 * arrival);
                const double extra = 1.5 * strikeGain * squared(1 - age / strikeTime) * residual;
                last += fresh * (std::min(0., attack - rise) * (1 + prompt) + attack * extra);
                // Fade in the old wire only. The new hammer force starts at
                // zero and must reach the board at the normal rate.
                early += fresh * localDrive * (1 - arrival) *
                    (residual * (1 - arrival) + (1 - transition) * (1 + prompt) * (1 - onset));
            }
            if (bass > 0)
                last = bridgeGain * bassBoard.processHighpass(bassBridge.processHighpass(last));
            side = difference * gain * rise * .22;
            level = std::max(std::abs(last), level * (1 - 22 * dt));
            if (!held && age > 0.10 && level < 0.000001) note = -1;
            return last;
        }
    };

    // Short, diffuse cabinet response below the open lid. Orthogonal
    // Householder scattering and sub-unity wall filters make this
    // independent of both polyphony and the external Cavity3D feedback.
    struct Rim {
        CubicDelayLine line;
        double delay = 0, gain = 0, filtered = 0;
        void clear() noexcept { line.reset(); filtered = 0; }
    };
    std::array<Rim, 6> rim{};
    ZdfSvf rimReflection, wire1, wire2;
    double rimPole = 0;
    std::vector<Course> courses;
    struct BoardMode : Mode { double drive = 0, knock = 0, contact = 0, local = 0; };
    std::array<BoardMode, 14> board{};
    std::array<Mode, 10> bridgeModes{};
    struct OpenString : Mode {
        double ownSignal = 0, openness = 0;
    };
    std::array<OpenString, piano::keys> harp{};
    double dt_ = 1.0 / 48000, pitch_ = 0, lift_ = 0, demoLift_ = 0;
    double tailL = 0, tailR = 0, low = 0;
    XorShift64 actionNoise;
    double felt = 0, noiseGain = 0, rolloff = 0;
#ifdef CHIMERAX_PIANO_HARNESS
    // Audition a stochastic component of the radiated contact sound. Its
    // variance follows compressive load. These filters bound a listening
    // experiment, not the mechanical impedance seen by the hammer.
    struct ContactNoise {
        std::array<XorShift64, piano::keys> random{};
        ZdfSvf high;
        std::array<ZdfSvf, 3> low{};
        double input = 0;

        void reset() noexcept {
            for (size_t i = 0; i < random.size(); ++i)
                random[i].seed(0xc39611faULL + (i + 1) * 0x9e3779b97f4a7c15ULL);
            high.reset();
            for (auto& f : low) f.reset();
            input = 0;
        }
        void setRate(double sr) noexcept {
            high.setParams(1250, .70710678, sr);
            // Sixth-order Butterworth to avoid adding hiss above 4 kHz.
            constexpr double q[] = {.51763809, .70710678, 1.93185165};
            for (size_t i = 0; i < low.size(); ++i) low[i].setParams(2650, q[i], sr);
            reset();
        }
        void excite(int note, double bass, double force) noexcept {
            const double gain = bass * pianoVoice::bass_contact_noise(note);
            if (gain > 0 && force > 0) {
                auto& source = random[static_cast<size_t>(note - piano::first)];
                input += gain * std::sqrt(force) * source.nextBipolar();
            }
        }
        double process(double scale) noexcept {
            double y = high.processHighpass(.006 * scale * input);
            input = 0;
            for (auto& f : low) y = f.processLowpass(y);
            return y;
        }
    } contactNoise;
#endif
    int pitchClock = 0;
    bool sostenuto = false, demoSostenuto = false;

    void tuneHarp() noexcept {
        const double ratio = std::exp2(pitch_ / 12);
        for (size_t i = 0; i < harp.size(); ++i) {
            const double f = stringFrequency(piano::first + static_cast<int>(i)) * ratio;
            if (f * dt_ >= .45) harp[i] = {};
            else harp[i].tune(f, 4.6 + .0027 * f, dt_);
        }
    }

public:
    void prepare(double maxRate = 384000) {
        for (auto& path : rim) path.line.prepare(static_cast<uint32_t>(.013 * maxRate));
        courses.resize(maxCourses);
        reset();
    }

    void reset() noexcept {
        for (auto& k : courses) { k.note = -1; k.held = 0; k.captured = false; }
        for (auto& path : rim) path.clear();
        actionNoise.seed(0x301fbad679ULL);
#ifdef CHIMERAX_PIANO_HARNESS
        contactNoise.reset();
#endif
        felt = 0;
        rimReflection.reset();
        wire1.reset();
        wire2.reset();
        for (auto& m : board) m.x = m.v = 0;
        for (auto& m : bridgeModes) m.x = m.v = 0;
        for (auto& m : harp) m.x = m.v = m.ownSignal = m.openness = 0;
        pitchClock = 0;
        if (std::abs(pitch_) > 0) {
            pitch_ = 0;
            tuneHarp();
        }
        demoLift_ = lift_ = tailL = tailR = low = 0;
        demoSostenuto = sostenuto = false;
    }

    void setRate(double sr) noexcept {
        dt_ = 1 / sr;
        constexpr double seconds[] = {.00311, .00457, .00581, .00737, .00923, .01271};
        rimReflection.setParams(750, .73, sr);
        rimReflection.reset();
        wire1.setParams(2250, .84, sr);
        wire1.reset();
        wire2 = wire1;
        rimPole = -std::expm1(-2 * pi * 5000 * dt_);
        for (size_t i = 0; i < rim.size(); ++i) {
            rim[i].clear();
            rim[i].delay = seconds[i] * sr - 1;
            rim[i].gain = std::exp(-6.90776 * seconds[i] / .365);
        }
        noiseGain = std::sqrt(sr / 48000);
#ifdef CHIMERAX_PIANO_HARNESS
        contactNoise.setRate(sr);
#endif
        rolloff = -std::expm1(-2 * pi * 2100 * dt_);
        constexpr double hz[] = {93,121,164,213,288,337,443,519,645,908,1065,1473,2029,3150};
        // The keyframe excites a different combination of board modes
        // than the string bridge. The signed gains include radiation
        // direction at the microphone and the case's low-pass response.
        constexpr double knock[] = {5.1,-4.6,3,-1.8,-2.1,1.7,-.92,1.28,1.14,-1,.67,-.51,.31,-.22};
        constexpr double contact[] = {0,0,0,1.06,-1.32,.66,-1.02,-.66,.66,-2.48,.69,.43,-.56,-.30};
        constexpr double local[] = {0,0,0,1.92,-.52,1.12,-.98,-2.57,3.28,-1.46,2.62,-1.72,1.88,-1.30};
        for (size_t i = 0; i < board.size(); ++i) {
            // Let the board ring after a detached chord. Scaling
            // drive with the pole loss keeps the resonant gain bounded.
            const double sigma = (3.4 + hz[i] * .053) / pianoVoice::board_q();
            board[i].tune(hz[i] * pianoVoice::board_frequency(), sigma, dt_);
            board[i].drive = -1.25 * std::expm1(-sigma * dt_);
            board[i].knock = knock[i] * dt_;
            board[i].contact = contact[i] * dt_;
            board[i].local = local[i] * dt_;
        }
        constexpr double bridgeHz[] = {571,802,1393,1770,2329,2733,3491,4074,4677,5351};
        for (size_t i = 0; i < bridgeModes.size(); ++i)
            bridgeModes[i].tune(bridgeHz[i] * pianoVoice::bridge_frequency(),
                                (32 + .03 * bridgeHz[i]) / pianoVoice::bridge_q(), dt_);
        tuneHarp();
        for (auto& k : courses) if (k.note >= 0) k.tune(dt_, pitch_);
    }

    void noteOn(int note, uint8_t source, double velocity, const Strike& p) noexcept {
        if (!piano::inRange(note) || courses.empty()) return;
        Course* victim = nullptr;
        double best = 1.e9;
        for (auto& k : courses) {
            if (k.note == note && k.source == source) {
                k.strike(note, source, velocity, p, dt_, pitch_);
                return;
            }
            const double score = k.note < 0 ? -1 : (k.held ? 10 : k.open() ? 1 : 0)
                               + k.level + (k.age < 0.03 ? 5 : 0);
            if (score < best) { best = score; victim = &k; }
        }
        if (!victim) return;
        if (victim->note >= 0) {
            tailL += victim->last * (1 - victim->pan) + victim->side;
            tailR += victim->last * (1 + victim->pan) - victim->side;
        }
        *victim = {};
        victim->strike(note, source, velocity, p, dt_, pitch_);
    }

    void noteOff(int note, uint8_t source) noexcept {
        for (auto& k : courses)
            if (k.note == note && k.source == source && k.held) --k.held;
    }

    struct KeyState {
        std::array<uint64_t, 2> held{}, captured{};
    };

    KeyState keyState() const noexcept {
        KeyState keys;
        for (const auto& k : courses) if (k.note >= 0) {
            const size_t word = static_cast<size_t>(k.note / 64);
            const uint64_t bit = uint64_t{1} << (k.note % 64);
            if (k.held) keys.held[word] |= bit;
            if (k.captured) keys.captured[word] |= bit;
        }
        return keys;
    }

    // The local pedals apply to the whole keyboard. Pedals from the
    // score can only catch the score's own keys, including on a shared pitch.
    void setSostenuto(bool down, bool fromScore = false) noexcept {
        if (down == sostenuto && fromScore == demoSostenuto) return;
        for (auto& k : courses) {
            const bool before = sostenuto || (k.source == demoSource && demoSostenuto);
            const bool after = down || (k.source == demoSource && fromScore);
            if (before != after) k.captured = after && k.held;
        }
        sostenuto = down;
        demoSostenuto = fromScore;
    }

    void releaseAll(int source = -1) noexcept {
        for (auto& k : courses) if (source < 0 || k.source == source) {
            k.forced = true;
            k.held = 0;
            k.captured = false;
        }
        if (source < 0) demoSostenuto = sostenuto = false;
    }

    Output process(double semitones, double damping, double release, double boardMix,
                   double sympathetic, double pedal, double scorePedal = 0) noexcept {
        if (--pitchClock <= 0) {
            pitchClock = 32;
            if (std::abs(semitones - pitch_) > 0.0001) {
                pitch_ = semitones;
                tuneHarp();
                for (auto& k : courses) if (k.note >= 0) k.tune(dt_, pitch_);
            }
        }
        lift_ += (pedal - lift_) * (dt_ * 170);
        demoLift_ += (std::max(pedal, scorePedal) - demoLift_) * (dt_ * 170);
        Output out{tailL, tailR};
        tailL *= 1 - dt_ * 500;
        tailR *= 1 - dt_ * 500;
        double plateDrive = 0, initial = 0, wire = 0, treble = 0;
        double impulse = 0, upperImpulse = 0, boardContact = 0;
        double keybed = 0, rustle = 0, hammerForce = 0, impact = 0, shank = 0;
        for (auto& k : courses) if (k.note >= 0) {
            auto& string = harp[static_cast<size_t>(k.note - piano::first)];
            const double previousDamper = k.damper, previousForce = k.lastForce;
            const double sample = k.step(dt_, damping, release, k.source == demoSource ? demoLift_ : lift_);
            if (!k.forced) string.openness = std::max(string.openness, 1 - k.damper);
            string.ownSignal += sample;
            initial += k.early;
            plateDrive += (.34 + .62 * k.bass) * sample;
            if (k.age < .35) {
                k.brilliance *= 1 - dt_ * 31 * pianoVoice::wire_decay(k.note);
                const double prompt = k.brilliance * sample;
                wire += k.filteredWire * prompt;
                treble += k.directWire * prompt;
            }
            // Small felt impact as the damper returns to the string.
            hammerForce += std::max(0., k.damper - previousDamper) * .00042 / dt_;
            out.left += sample * (1 - k.pan) + k.side;
            out.right += sample * (1 + k.pan) - k.side;
            if (k.age < .035) {
                // Rapid flex of the shank has zero net displacement. The
                // broader key-bottom pulse excites the case a little later.
                hammerForce += k.lastForce * k.keybed;
                impact += k.lastForce * k.hammerDrive;
                const double change = k.lastForce - previousForce;
                impulse += change * k.wireContact;
                upperImpulse += change * k.upperContact;
                boardContact += k.lastForce * k.boardContact;
                const double tip = (k.age - .002) * (990 + 450 * k.key);
                if (tip > 0 && tip < 1)
                    shank += k.shank * std::sin(2 * pi * tip) * (1 - std::cos(2 * pi * tip));
                const double t = (k.age - .003 * (1 - k.bass)) * (145 + 85 * k.key);
                if (t > 0 && t < 1) {
                    keybed += k.action * .4 * (1 - std::cos(2 * pi * t));
                    impact += k.action * t * (1 - t) * 70;
                }
                rustle += k.action * (k.lastForce * .0015 + .16) * actionNoise.nextBipolar();
#ifdef CHIMERAX_PIANO_HARNESS
                contactNoise.excite(k.note, k.bass, k.lastForce);
#endif
                k.action *= 1 - dt_ * 95;
            }
            out.excitation = std::max(out.excitation, k.lastForce / 120);
            out.envelope = std::max(out.envelope, k.level);
        }
        felt += rolloff * (rustle * noiseGain - felt);
        // The brighter prompt component comes from the actual vibrating
        // wire. Filter the sum once, regardless of pedal depth/polyphony.
        const double bright = wire2.processHighpass(wire1.processHighpass(wire));
        const double input = (out.left + out.right) * 0.5;
        // One sympathetic mode per key. Subtract the key's own bridge
        // force so it cannot reinforce itself. Pedal, key and sostenuto
        // all expose the strings. The highest courses are always open.
        double ring = 0;
        for (size_t i = 0; i < harp.size(); ++i) {
            auto& m = harp[i];
            const bool damper = piano::hasDamper(piano::first + static_cast<int>(i));
            const double open = damper ? std::max(m.openness, demoLift_) : 1;
            // A seated pad still lets a little energy in from the
            // bridge. Dissipate it faster as contact increases.
            m.v += (input - m.ownSignal) * (3 + 15 * open) * dt_;
            m.rotate(1 - dt_ * 45 * (1 - open));
            ring += m.v;
            m.ownSignal = 0;
            m.openness = 0;
        }
        double direct = sympathetic * ring * pianoVoice::sympathetic_gain() + keybed + felt + shank + bright;
#ifdef CHIMERAX_PIANO_HARNESS
        direct += contactNoise.process(noiseGain);
#endif
        const double bridge = input + direct;
        double left = 0, right = 0;
        for (size_t i = 0; i < board.size(); ++i) {
            auto& m = board[i];
            m.v += (bridge + .15 * initial) * m.drive;
            m.x += hammerForce * m.knock + impact * m.contact + boardContact * m.local;
            m.rotate(1);
            left += m.v * (i % 2 ? 0.7 : 1.0) * pianoVoice::board_gain();
            right += m.v * (i % 2 ? 1.0 : 0.7) * pianoVoice::board_gain();
        }
        low += (bridge - low) * (dt_ * 280);
        double sum = 0;
        for (auto& path : rim) {
            path.filtered += rimPole * (path.gain * path.line.read(path.delay) - path.filtered);
            sum += path.filtered;
        }
        const double pressure = sum / 3;
        // The short wavelengths radiate from several parts of the
        // board. Feed the rim in a second pattern, keeping the lowest
        // frequencies in the direct bridge signal.
        const double edge = 1.54 * rimReflection.processHighpass(plateDrive + initial + .86 * bright + 1.5 * shank);
        constexpr double direction[] = {1, -1, 1, 1, -1, -1};
        for (size_t i = 0; i < rim.size(); ++i) {
            auto& path = rim[i];
            const double reflected = pressure - path.filtered;
            path.line.write(reflected + (i % 2 ? .56 : -.56) * (bridge - low) + direction[i] * edge);
            // More reflected energy reaches the sides than the centre.
            // A strong coherent return cancels individual treble notes.
            const double side = i < 3 ? .27 : -.27;
            left += reflected * (.15 + side) * pianoVoice::rim_gain();
            right += reflected * (.15 - side) * pianoVoice::rim_gain();
        }
        // Keep the prompt bridge response out of the rim delay lines.
        // Approximate the fast bridge drive by a force difference.
        // The modal step integrates dF/dt over dt, hence no sample-rate
        // factor. Share the resonators across all sounding courses.
        constexpr double coupling[] = {.83,-.70,1.28,-1.71,1.60,-1.73,1.,.82,-.71,-.41};
        for (size_t i = 0; i < bridgeModes.size(); ++i) {
            auto& m = bridgeModes[i];
            // The first four modes are below 2 kHz.
            m.x += (i < 4 ? impulse : upperImpulse) * coupling[i] * pianoVoice::bridge_gain();
            m.rotate(1);
            left += m.v * (i % 2 ? 1.42 : .58);
            right += m.v * (i % 2 ? .58 : 1.42);
        }
        const double centre = direct - low + treble;
#ifdef CHIMERAX_PIANO_HARNESS
        out.left *= pianoVoice::direct_gain();
        out.right *= pianoVoice::direct_gain();
#endif
        out.left += centre + boardMix * left;
        out.right += centre + boardMix * right;
        return out;
    }
};

} // namespace chimerax::dsp
