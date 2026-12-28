#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "../dsp_utils.hpp"

namespace chimera::perf {

#ifndef CHIMERA_PERF_FINITE_HELPERS
#define CHIMERA_PERF_FINITE_HELPERS
namespace detail {

[[nodiscard]] inline double finiteOr(double x, double fallback) noexcept {
    return std::isfinite(x) ? x : fallback;
}

[[nodiscard]] inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
    return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
}

[[nodiscard]] inline bool isPositiveFinite(double x) noexcept {
    return std::isfinite(x) && (x > 0.0);
}

} // namespace detail
#endif

// Exact analytical 2nd-order biomechanical motor ODE:
//   x''(t) = wn^2 * (target - x(t)) - 2 * zeta * wn * x'(t) + u(t)
// with optional physical velocity and acceleration saturation bounds.
//
// - Unconstrained (maxVelocity <= 0 && maxAcceleration <= 0): closed-form exact
//   analytical solution, unconditionally stable for all finite dt > 0 and
//   mathematically invariant to sample rate and control rate.
// - Constrained (maxVelocity > 0 || maxAcceleration > 0): adaptive semi-analytical
//   substep integrator strictly enforcing |a| <= maxAcceleration, |v| <= maxVelocity,
//   and |dx| <= maxVelocity * h on every substep.
struct MotorState {
    double position = 0.0;
    double velocity = 0.0;
    double target = 0.0;
    double naturalFrequency = 60.0;  // wn (rad/s)
    double dampingRatio = 0.90;      // zeta (>= 0; 1.0 = critically damped)
    double maxVelocity = 0.0;        // <= 0 means unbounded
    double maxAcceleration = 0.0;    // <= 0 means unbounded

    void snap(double value) noexcept {
        position = chimerax::dsp::flushDenormal(detail::finiteOr(value, 0.0));
        target = position;
        velocity = 0.0;
    }

    void reset(double initialValue = 0.0) noexcept {
        snap(initialValue);
    }

    void setTarget(double newTarget) noexcept {
        if (std::isfinite(newTarget)) {
            target = newTarget;
        }
    }

    // Configure natural frequency from nominal settling response time in ms.
    // wn = 4.0 / responseSec gives ~91-96% settling at responseMs for zeta in [0.7, 1.0].
    void setResponseTimeMs(double responseMs, double zeta = 0.90) noexcept {
        const double safeMs = detail::finiteClamp(responseMs, 0.1, 1.0e6, 20.0);
        naturalFrequency = 4.0 / (safeMs * 1.0e-3);
        dampingRatio = detail::finiteClamp(zeta, 0.0, 100.0, 0.90);
    }

    void setBounds(double maxVel, double maxAccel = 0.0) noexcept {
        maxVelocity = detail::finiteClamp(maxVel, 0.0, 1.0e12, 0.0);
        maxAcceleration = detail::finiteClamp(maxAccel, 0.0, 1.0e12, 0.0);
    }

    // Advances the motor ODE over exact step duration dt (seconds) with optional
    // external forcing u(t) (in acceleration units). Nonfinite inputs are ignored.
    double step(double dt, double externalForce = 0.0) noexcept {
        if (!detail::isPositiveFinite(dt)) {
            return detail::finiteOr(position, 0.0);
        }

        const double safeDt = std::min(dt, 1.0e6);
        const double wn = detail::finiteClamp(naturalFrequency, 0.0, 1.0e7, 60.0);
        const double zeta = detail::finiteClamp(dampingRatio, 0.0, 1.0e4, 0.90);
        const double safeTarget = detail::finiteOr(target, 0.0);
        const double safeForce = detail::finiteOr(externalForce, 0.0);
        const double x0 = detail::finiteOr(position, safeTarget);
        const double v0 = detail::finiteOr(velocity, 0.0);
        const double vMax = detail::finiteClamp(maxVelocity, 0.0, 1.0e12, 0.0);
        const double aMax = detail::finiteClamp(maxAcceleration, 0.0, 1.0e12, 0.0);

        const double xEq = (wn > 1.0e-9)
            ? detail::finiteOr(safeTarget + safeForce / (wn * wn), safeTarget)
            : safeTarget;

        double xNew = x0;
        double vNew = v0;

        if (vMax <= 0.0 && aMax <= 0.0) {
            stepAnalytical(x0, v0, xEq, wn, zeta, safeForce, safeDt, xNew, vNew);
        } else {
            stepBounded(x0, v0, xEq, wn, zeta, safeForce, vMax, aMax, safeDt, xNew, vNew);
        }

        if (!std::isfinite(xNew) || !std::isfinite(vNew)) {
            xNew = x0;
            vNew = 0.0;
        }

        // Denormal flushing & exact equilibrium settling
        vNew = chimerax::dsp::flushDenormal(vNew);
        if (std::abs(xNew - xEq) < 1.0e-24 && std::abs(vNew) < 1.0e-24) {
            xNew = xEq;
            vNew = 0.0;
        }
        position = chimerax::dsp::flushDenormal(xNew);
        velocity = vNew;
        return position;
    }

    // -------------------------------------------------------------------------
    // Biomechanical response-time factory presets
    // -------------------------------------------------------------------------
    [[nodiscard]] static MotorState fromResponseTimeMs(double responseMs,
                                                       double zeta = 0.90,
                                                       double maxVel = 0.0,
                                                       double maxAccel = 0.0,
                                                       double initialPos = 0.0) noexcept {
        MotorState m;
        m.setResponseTimeMs(responseMs, zeta);
        m.setBounds(maxVel, maxAccel);
        m.snap(initialPos);
        return m;
    }

    // Tongue release (2-15 ms)
    [[nodiscard]] static MotorState tongueRelease(double ms = 6.0, double initialPos = 0.0) noexcept {
        return fromResponseTimeMs(detail::finiteClamp(ms, 2.0, 15.0, 6.0), 0.80, 0.0, 0.0, initialPos);
    }

    // Finger release (3-20 ms)
    [[nodiscard]] static MotorState fingerRelease(double ms = 8.0, double initialPos = 0.0) noexcept {
        return fromResponseTimeMs(detail::finiteClamp(ms, 3.0, 20.0, 8.0), 0.82, 0.0, 0.0, initialPos);
    }

    // Finger placement (10-40 ms)
    [[nodiscard]] static MotorState fingerPlacement(double ms = 20.0, double initialPos = 0.0) noexcept {
        return fromResponseTimeMs(detail::finiteClamp(ms, 10.0, 40.0, 20.0), 0.88, 0.0, 0.0, initialPos);
    }

    // Lip tension (15-60 ms)
    [[nodiscard]] static MotorState lipTension(double ms = 30.0, double initialPos = 0.0) noexcept {
        return fromResponseTimeMs(detail::finiteClamp(ms, 15.0, 60.0, 30.0), 0.85, 0.0, 0.0, initialPos);
    }

    // Bow pressure (20-80 ms)
    [[nodiscard]] static MotorState bowPressure(double ms = 40.0, double initialPos = 0.0) noexcept {
        return fromResponseTimeMs(detail::finiteClamp(ms, 20.0, 80.0, 40.0), 0.90, 0.0, 0.0, initialPos);
    }

    // Bow velocity (30-120 ms)
    [[nodiscard]] static MotorState bowVelocity(double ms = 60.0, double initialPos = 0.0) noexcept {
        return fromResponseTimeMs(detail::finiteClamp(ms, 30.0, 120.0, 60.0), 0.92, 0.0, 0.0, initialPos);
    }

    // Lung pressure (50-250 ms)
    [[nodiscard]] static MotorState lungPressure(double ms = 110.0, double initialPos = 0.0) noexcept {
        return fromResponseTimeMs(detail::finiteClamp(ms, 50.0, 250.0, 110.0), 0.95, 0.0, 0.0, initialPos);
    }

    // Vocal tract adjustment (30-150 ms)
    [[nodiscard]] static MotorState vocalTract(double ms = 70.0, double initialPos = 0.0) noexcept {
        return fromResponseTimeMs(detail::finiteClamp(ms, 30.0, 150.0, 70.0), 0.90, 0.0, 0.0, initialPos);
    }

    // Phrase expression (200-2000 ms)
    [[nodiscard]] static MotorState phraseExpression(double ms = 600.0, double initialPos = 0.0) noexcept {
        return fromResponseTimeMs(detail::finiteClamp(ms, 200.0, 2000.0, 600.0), 1.00, 0.0, 0.0, initialPos);
    }

private:
    static inline void stepAnalytical(double x0,
                                      double v0,
                                      double xEq,
                                      double wn,
                                      double zeta,
                                      double force,
                                      double dt,
                                      double& xOut,
                                      double& vOut) noexcept {
        if (wn <= 1.0e-9) {
            vOut = v0 + force * dt;
            xOut = x0 + v0 * dt + 0.5 * force * dt * dt;
            return;
        }

        const double wn2 = wn * wn;
        const double e0 = x0 - xEq;
        constexpr double kCritEps = 1.0e-6;

        if (zeta < 1.0 - kCritEps) {
            // Underdamped exact analytical solution
            const double sigma = zeta * wn;
            if (sigma * dt > 750.0) {
                xOut = xEq;
                vOut = 0.0;
                return;
            }
            const double wd = wn * std::sqrt(std::max(0.0, 1.0 - zeta * zeta));
            const double decay = std::exp(-sigma * dt);
            const double period = chimerax::dsp::kTwoPi / wd;
            const double phase = wd * std::fmod(dt, period);
            const double c = std::cos(phase);
            const double s = std::sin(phase);
            const double invWd = 1.0 / wd;

            const double eNew = decay * (e0 * c + (v0 + sigma * e0) * invWd * s);
            vOut = decay * (v0 * c - (sigma * v0 + wn2 * e0) * invWd * s);
            xOut = xEq + eNew;
        } else if (zeta <= 1.0 + kCritEps) {
            // Critically damped exact analytical solution
            const double decay = std::exp(-wn * dt);
            const double c2 = v0 + wn * e0;
            const double eNew = decay * (e0 + c2 * dt);
            vOut = decay * (v0 - wn * c2 * dt);
            xOut = xEq + eNew;
        } else {
            // Overdamped exact analytical solution using cancellation-free Vieta roots
            const double disc = std::sqrt(std::max(0.0, zeta * zeta - 1.0));
            const double r2 = -wn * (zeta + disc);  // strictly negative, larger magnitude
            const double r1 = wn2 / r2;             // strictly negative, zero cancellation
            const double invDiff = 1.0 / (r1 - r2);
            const double aCoeff = (v0 - r2 * e0) * invDiff;
            const double bCoeff = (r1 * e0 - v0) * invDiff;

            const double exp1 = std::exp(r1 * dt);
            const double exp2 = std::exp(r2 * dt);
            const double eNew = aCoeff * exp1 + bCoeff * exp2;
            vOut = aCoeff * r1 * exp1 + bCoeff * r2 * exp2;
            xOut = xEq + eNew;
        }
    }

    static inline void stepBounded(double x0,
                                   double v0,
                                   double xEq,
                                   double wn,
                                   double zeta,
                                   double force,
                                   double vMax,
                                   double aMax,
                                   double dt,
                                   double& xOut,
                                   double& vOut) noexcept {
        const bool hasVelBound = (vMax > 0.0);
        const bool hasAccelBound = (aMax > 0.0);

        // Adaptive substep count: resolve natural frequency (wn * h <= 0.25) and <= 0.5 ms steps
        const double dynSteps = (wn > 0.0) ? std::ceil(wn * dt * 4.0) : 1.0;
        const double timeSteps = std::ceil(dt / 0.0005);
        const int substeps = static_cast<int>(std::clamp(std::max(dynSteps, timeSteps), 1.0, 512.0));
        const double h = dt / static_cast<double>(substeps);

        double x = x0;
        double v = hasVelBound ? std::clamp(v0, -vMax, vMax) : v0;
        const bool stiffSubstep = (wn * h > 0.5);

        auto integrateConstAccel = [&](double aClamped) noexcept {
            if (hasVelBound) {
                const double vCand = v + aClamped * h;
                if (std::abs(vCand) > vMax && std::abs(aClamped) > 1.0e-18) {
                    const double vLim = (vCand > 0.0) ? vMax : -vMax;
                    const double tSat = std::clamp((vLim - v) / aClamped, 0.0, h);
                    const double tRem = h - tSat;
                    x = x + v * tSat + 0.5 * aClamped * tSat * tSat + vLim * tRem;
                    v = vLim;
                    return;
                }
            }
            x = x + v * h + 0.5 * aClamped * h * h;
            v = v + aClamped * h;
            if (hasVelBound) {
                v = std::clamp(v, -vMax, vMax);
            }
        };

        for (int i = 0; i < substeps; ++i) {
            if (stiffSubstep) {
                // Over-stiff regime (wn * h > 0.5): never infer acceleration sign from a
                // phase-aliased analytical endpoint; compute bounded restoring acceleration
                // directly from instantaneous ODE state (or bounded motion toward xEq).
                const double err = xEq - x;
                const bool withinCapture =
                    (!hasAccelBound || (std::abs(err) <= 0.5 * aMax * h * h && std::abs(v) <= aMax * h)) &&
                    (!hasVelBound || (std::abs(err) <= vMax * h));
                if (withinCapture) {
                    if (zeta > 1.0e-6) {
                        x = xEq;
                        v = 0.0;
                    } else {
                        stepAnalytical(x, v, xEq, wn, zeta, force, h, x, v);
                    }
                    continue;
                }

                if (hasAccelBound) {
                    // Use exact instantaneous ODE restoring force without wn^2 overflow
                    const double wn2 = wn * wn;
                    const double aSpring = err * wn2;
                    const double aDamp = -2.0 * zeta * wn * v;
                    const double aRaw = std::isfinite(aSpring + aDamp)
                        ? (aSpring + aDamp)
                        : ((err >= 0.0) ? aMax : -aMax);
                    const double aClamped = std::clamp(aRaw, -aMax, aMax);
                    integrateConstAccel(aClamped);
                } else if (hasVelBound) {
                    const double maxStep = vMax * h;
                    if (std::abs(err) <= maxStep) {
                        x = xEq;
                        v = 0.0;
                    } else {
                        const double vLim = (err > 0.0) ? vMax : -vMax;
                        x = x + vLim * h;
                        v = vLim;
                    }
                }
                continue;
            }

            double xU = x;
            double vU = v;
            stepAnalytical(x, v, xEq, wn, zeta, force, h, xU, vU);

            const double dvU = vU - v;
            const double dxU = xU - x;
            const double dxDrift = dxU - v * h;

            constexpr double kTol = 1.0 + 1.0e-12;
            const bool accelViolated = hasAccelBound &&
                ((std::abs(dvU) > aMax * h * kTol) ||
                 (std::abs(dxDrift) > 0.5 * aMax * h * h * kTol));

            if (accelViolated) {
                const double aAvg = dvU / h;
                const double aDisp = (2.0 * dxDrift) / (h * h);
                const double aRef = (std::abs(aAvg) >= std::abs(aDisp)) ? aAvg : aDisp;
                const double aClamped = std::clamp(aRef, -aMax, aMax);
                integrateConstAccel(aClamped);
            } else if (hasVelBound &&
                       ((std::abs(vU) > vMax) || (std::abs(dxU) > vMax * h * kTol))) {
                if (std::abs(vU) > vMax) {
                    const double vLim = (vU > 0.0) ? vMax : -vMax;
                    const double dv = vU - v;
                    const double tSat = (std::abs(dv) > 1.0e-12)
                        ? std::clamp(h * (vLim - v) / dv, 0.0, h)
                        : 0.0;
                    const double tRem = h - tSat;
                    const double dx = 0.5 * (v + vLim) * tSat + vLim * tRem;
                    x = x + std::clamp(dx, -vMax * h, vMax * h);
                    v = vLim;
                } else {
                    const double vLim = (dxU > 0.0) ? vMax : -vMax;
                    x = x + vLim * h;
                    v = vLim;
                }
            } else {
                x = xU;
                v = vU;
            }
        }

        xOut = x;
        vOut = v;
    }
};

// Control-rate motor wrapper (500-1000 Hz sample-counted ticks) with C1-continuous
// cubic Hermite interpolation into audio-rate physical junctions.
// Supports sample-accurate mid-interval retargeting via retargetNow() without
// resetting the master control clock (strictly block-size invariant).
struct ControlRateMotor {
    MotorState motor;
    double sampleRate = 48000.0;
    double sampleDt = 1.0 / 48000.0;
    double controlDt = 1.0 / 1000.0;
    int samplesPerControlStep = 48;
    int sampleCounter = 0;

    // Active Hermite sub-segment within [0, samplesPerControlStep]
    int segStartSample = 0;
    int segLenSamples = 48;
    double segDt = 1.0 / 1000.0;
    double invSegLenSamples = 1.0 / 48.0;
    double segX0 = 0.0;
    double segV0 = 0.0;
    double segX1 = 0.0;
    double segV1 = 0.0;
    bool segmentDirty = true;
    bool lastUsedLinear = false;

    void prepare(double sr, double controlRateHz = 1000.0) noexcept {
        sampleRate = detail::finiteClamp(sr, 8000.0, 1536000.0, 48000.0);
        sampleDt = 1.0 / sampleRate;
        const double safeCtrl = detail::finiteClamp(controlRateHz, 100.0, sampleRate, 1000.0);
        samplesPerControlStep = std::max(1, static_cast<int>(std::llround(sampleRate / safeCtrl)));
        controlDt = static_cast<double>(samplesPerControlStep) * sampleDt;
        sampleCounter = 0;
        segStartSample = 0;
        segLenSamples = samplesPerControlStep;
        segDt = controlDt;
        invSegLenSamples = 1.0 / static_cast<double>(segLenSamples);
        segX0 = motor.position;
        segV0 = motor.velocity;
        segX1 = motor.position;
        segV1 = motor.velocity;
        segmentDirty = true;
        lastUsedLinear = false;
    }

    void configure(const MotorState& preset, double sr, double controlRateHz = 1000.0) noexcept {
        motor = preset;
        prepare(sr, controlRateHz);
    }

    void snap(double value) noexcept {
        motor.snap(value);
        segX0 = motor.position;
        segV0 = 0.0;
        segX1 = motor.position;
        segV1 = 0.0;
        sampleCounter = 0;
        segStartSample = 0;
        segLenSamples = samplesPerControlStep;
        segDt = controlDt;
        invSegLenSamples = 1.0 / static_cast<double>(segLenSamples);
        segmentDirty = true;
        lastUsedLinear = false;
    }

    void setTarget(double newTarget) noexcept {
        motor.setTarget(newTarget);
    }

    // Sample-accurate mid-interval retargeting: evaluates current state (matching
    // whether caller used nextSample() Hermite or nextSampleLinear()), commits the
    // motor ODE to that instantaneous (position, velocity), updates target, and
    // schedules the remaining sub-segment up to the next master control tick.
    void retargetNow(double newTarget) noexcept {
        if (!std::isfinite(newTarget)) {
            return;
        }
        if (!segmentDirty && sampleCounter > segStartSample && segLenSamples > 0) {
            const double uCur = std::clamp(
                static_cast<double>(sampleCounter - segStartSample) * invSegLenSamples, 0.0, 1.0);
            double xCur = motor.position;
            double vCur = motor.velocity;
            if (lastUsedLinear) {
                xCur = segX0 + uCur * (segX1 - segX0);
                vCur = detail::isPositiveFinite(segDt) ? ((segX1 - segX0) / segDt) : 0.0;
            } else {
                xCur = evalHermite(segX0, segV0, segX1, segV1, segDt, uCur);
                vCur = evalHermiteDeriv(segX0, segV0, segX1, segV1, segDt, uCur);
            }
            if (motor.maxVelocity > 0.0 && std::isfinite(motor.maxVelocity)) {
                vCur = std::clamp(vCur, -motor.maxVelocity, motor.maxVelocity);
            }
            motor.position = chimerax::dsp::flushDenormal(detail::finiteOr(xCur, motor.position));
            motor.velocity = chimerax::dsp::flushDenormal(detail::finiteOr(vCur, 0.0));
        }
        motor.setTarget(newTarget);
        segmentDirty = true;
    }

    // Evaluates C1-continuous cubic Hermite position on u in [0, 1]
    [[nodiscard]] static inline double evalHermite(double x0,
                                                   double v0,
                                                   double x1,
                                                   double v1,
                                                   double dt,
                                                   double u) noexcept {
        const double u2 = u * u;
        const double u3 = u2 * u;
        const double h00 = 2.0 * u3 - 3.0 * u2 + 1.0;
        const double h10 = u3 - 2.0 * u2 + u;
        const double h01 = -2.0 * u3 + 3.0 * u2;
        const double h11 = u3 - u2;
        return h00 * x0 + h10 * (v0 * dt) + h01 * x1 + h11 * (v1 * dt);
    }

    // Evaluates exact C1 time derivative dx/dt of the cubic Hermite polynomial on u in [0, 1]
    [[nodiscard]] static inline double evalHermiteDeriv(double x0,
                                                        double v0,
                                                        double x1,
                                                        double v1,
                                                        double dt,
                                                        double u) noexcept {
        if (!detail::isPositiveFinite(dt)) {
            return v0;
        }
        const double u2 = u * u;
        const double dh00 = 6.0 * u2 - 6.0 * u;
        const double dh10 = 3.0 * u2 - 4.0 * u + 1.0;
        const double dh01 = -6.0 * u2 + 6.0 * u;
        const double dh11 = 3.0 * u2 - 2.0 * u;
        return (dh00 * x0 + dh01 * x1) / dt + dh10 * v0 + dh11 * v1;
    }

    // Advances one audio sample, stepping the underlying 2nd-order ODE at control rate
    // (or remaining sub-interval after retargetNow) and interpolating with cubic Hermite.
    [[nodiscard]] double nextSample(double externalForce = 0.0) noexcept {
        lastUsedLinear = false;
        const double safeForce = detail::finiteOr(externalForce, 0.0);
        if (segmentDirty || sampleCounter == 0) {
            beginSegment(safeForce);
        }

        ++sampleCounter;
        const double u = static_cast<double>(sampleCounter - segStartSample) * invSegLenSamples;
        const double y = evalHermite(segX0, segV0, segX1, segV1, segDt, u);

        if (sampleCounter >= samplesPerControlStep) {
            sampleCounter = 0;
            segmentDirty = true;
        }
        return chimerax::dsp::flushDenormal(detail::finiteOr(y, motor.position));
    }

    // Direct linear interpolation alternative (lower cost when C0 is sufficient)
    [[nodiscard]] double nextSampleLinear(double externalForce = 0.0) noexcept {
        lastUsedLinear = true;
        const double safeForce = detail::finiteOr(externalForce, 0.0);
        if (segmentDirty || sampleCounter == 0) {
            beginSegment(safeForce);
        }

        ++sampleCounter;
        const double u = static_cast<double>(sampleCounter - segStartSample) * invSegLenSamples;
        const double y = segX0 + u * (segX1 - segX0);

        if (sampleCounter >= samplesPerControlStep) {
            sampleCounter = 0;
            segmentDirty = true;
        }
        return chimerax::dsp::flushDenormal(detail::finiteOr(y, motor.position));
    }

private:
    // Exact quadratic-bound tangent scaling for bounded motors: blends Hermite tangents
    // toward the segment secant s = (x1 - x0) / dt by the largest alpha in [0, 1] such
    // that |v(u)| <= maxVelocity and |a(u)| <= maxAcceleration for ALL u in [0, 1].
    inline void clampSegmentTangents() noexcept {
        const double vMax = detail::finiteClamp(motor.maxVelocity, 0.0, 1.0e12, 0.0);
        const double aMax = detail::finiteClamp(motor.maxAcceleration, 0.0, 1.0e12, 0.0);
        if ((vMax <= 0.0 && aMax <= 0.0) || !detail::isPositiveFinite(segDt)) {
            return;
        }

        const double s = (segX1 - segX0) / segDt;
        const double dv0 = segV0 - s;
        const double dv1 = segV1 - s;
        const double A = 3.0 * (dv0 + dv1);
        const double B = -4.0 * dv0 - 2.0 * dv1;
        const double C = dv0;

        double pMin = std::min(dv0, dv1);
        double pMax = std::max(dv0, dv1);
        if (std::abs(A) > 1.0e-15) {
            const double uStar = -B / (2.0 * A);
            if (uStar > 0.0 && uStar < 1.0) {
                const double pStar = (A * uStar + B) * uStar + C;
                pMin = std::min(pMin, pStar);
                pMax = std::max(pMax, pStar);
            }
        }

        double alpha = 1.0;
        if (vMax > 0.0) {
            if (pMax > 1.0e-15 && s + alpha * pMax > vMax) {
                alpha = std::min(alpha, std::max(0.0, (vMax - s) / pMax));
            }
            if (pMin < -1.0e-15 && s + alpha * pMin < -vMax) {
                alpha = std::min(alpha, std::max(0.0, (-vMax - s) / pMin));
            }
        }
        if (aMax > 0.0) {
            // Derivative of q(u) is linear in u, so max |q'(u)| occurs at u=0 or u=1
            const double maxQPrime = std::max(std::abs(B), std::abs(2.0 * A + B)) / segDt;
            if (maxQPrime > aMax) {
                alpha = std::min(alpha, aMax / maxQPrime);
            }
        }

        alpha = std::clamp(alpha, 0.0, 1.0);
        if (alpha < 1.0) {
            segV0 = s + alpha * dv0;
            segV1 = s + alpha * dv1;
        }
    }

    inline void beginSegment(double safeForce) noexcept {
        const int remaining = std::max(1, samplesPerControlStep - sampleCounter);
        segStartSample = sampleCounter;
        segLenSamples = remaining;
        segDt = static_cast<double>(remaining) * sampleDt;
        invSegLenSamples = 1.0 / static_cast<double>(remaining);

        segX0 = motor.position;
        segV0 = motor.velocity;
        (void)motor.step(segDt, safeForce);
        segX1 = motor.position;
        segV1 = motor.velocity;
        clampSegmentTangents();
        segmentDirty = false;
    }
};

} // namespace chimera::perf
