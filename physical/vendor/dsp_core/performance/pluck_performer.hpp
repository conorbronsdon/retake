#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "../dsp_utils.hpp"
#include "expressive_trajectory.hpp"
#include "motor_noise.hpp"
#include "performer_state.hpp"

namespace chimera::perf {

// ============================================================================
// PluckPerformer — Physical Plectrum-String Interaction & 6-String Guitar Model
//
// Solves:
//   1. Physical PlectrumState ODE (per-string independent slots, 6 total):
//        m_p * x'' + c_p * x' + k_p * x = F_hand - F_string
//      with exact analytical 2nd-order stepping (unconditionally stable &
//      SR-invariant across 44.1..192 kHz), bounded sub-sample bisection for
//      exact slip-off threshold crossing, flexural deflection preload, and 5
//      authentic material profiles (SoftFinger, Fingernail, NylonPick,
//      HeavyPick, MetalFingerpick).
//   2. 6 Persistent GuitarString Ownership (E2, A2, D3, G3, B3, E4):
//      - Physical openFrequency, scaleLength, linearDensity, tension,
//        bendingStiffness, fretPosition, fingerPressure, wound, muted
//      - Biomechanical string + fret assignment with hand-position memory,
//        strict legato direction/predecessor validation, and overflow-safe MIDI
//      - Same-string interruption/finger-damping vs cross-string polyphony
//      - Fret-adjusted pluck ratio beta_eff & bass-to-melody physical balance
//   3. Zero audio-thread allocs/locks/syscalls, NaN/Inf hardened on every
//      entrypoint, strictly deterministic when controls.movement == 0.
// ============================================================================

namespace pluck_detail {
[[nodiscard]] inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
    return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
}

[[nodiscard]] inline bool isValidPositiveDt(double dt) noexcept {
    return std::isfinite(dt) && (dt > 0.0) && (dt <= 1.0);
}
} // namespace pluck_detail

enum class PlectrumMaterial : uint8_t {
    SoftFinger = 0,       // Bare fingertip pad (warm, wide contact, slow roll-off)
    Fingernail = 1,       // Classical flesh-then-nail (warm core + crystalline snap)
    NylonPick = 2,        // 0.60 mm flexible nylon flatpick (balanced flex & crispness)
    HeavyPick = 3,        // 1.14 mm stiff tortoiseshell/Delrin pick (fast punchy attack)
    MetalFingerpick = 4,  // Rigid brass/steel fingerpick or sitar mizrab (bright snap)
    Count
};

// Physical 2nd-order plectrum / fingertip contact-deflection-release state:
//   m_p * x'' + c_p * x' + k_p * x = F_hand - F_string
struct PlectrumState {
    // Physical material parameters (SI-inspired normalized units)
    double mass = 0.0012;            // m_p (effective tip + finger coupling mass, kg)
    double stiffness = 620.0;        // k_p (flexural stiffness, N/m)
    double damping = 0.48;           // c_p (internal viscoelastic damping, N*s/m)
    double thickness = 0.0014;       // Contact edge width / fingertip pad radius (m)
    double angle = 0.15;             // Attack angle in [-1, +1] (0 = flat, + = bright bevel/downstroke)

    // Dynamic contact kinematics
    double position = 0.0;           // x (plectrum tip displacement along pluck axis, m)
    double velocity = 0.0;           // x' (plectrum tip velocity, m/s)
    double deflection = 0.0;         // Flexural bend F_string / k_p (m)
    bool inContact = false;          // True while plectrum deflects string before slip-off

    // Internal release / transient synthesis state
    double handDriveForce = 0.0;     // F_hand (N)
    double stringForce = 0.0;        // F_string (N)
    double stringDisp = 0.0;         // Local transverse string displacement y_s (m)
    double stringVel = 0.0;          // Local string velocity y_s' (m/s)
    double releaseThreshold = 1.0;   // Slip-off force threshold (N)
    double releaseDecayTau = 0.0012; // Physical slip-off duration thickness / v_rel (s)
    double releaseImpulse = 0.0;     // Decaying continuous-time post-release excitation (peak ~1.0)
    double contactScrape = 0.0;      // Pre-release winding/flesh micro-friction signal
    double elapsedContactSec = 0.0;
    double lastContactDurationSec = 0.0;
    double lastPeakForce = 0.0;
    bool releasedThisNote = false;
    bool pluckActive = false;

    PlectrumMaterial material = PlectrumMaterial::Fingernail;

    [[nodiscard]] static constexpr PlectrumState fromMaterial(PlectrumMaterial mat) noexcept {
        PlectrumState p;
        p.material = mat;
        switch (mat) {
            case PlectrumMaterial::SoftFinger:
                p.mass      = 0.0038;  // Soft fleshy fingerpad mass
                p.stiffness = 190.0;   // Compliant pad
                p.damping   = 1.15;    // High flesh viscoelastic damping
                p.thickness = 0.0068;  // Wide ~6.8 mm contact footprint
                p.angle     = -0.25;   // Rounded flesh roll-off
                break;
            case PlectrumMaterial::Fingernail:
                p.mass      = 0.0018;  // Finger + keratin nail tip
                p.stiffness = 680.0;   // Firm nail bevel backed by flesh
                p.damping   = 0.56;    // Moderate flesh damping
                p.thickness = 0.0018;  // ~1.8 mm flesh-to-nail contact zone
                p.angle     = 0.18;    // Classical slight ramp angle
                break;
            case PlectrumMaterial::NylonPick:
                p.mass      = 0.00075; // Lightweight flexible 0.60 mm nylon pick
                p.stiffness = 520.0;   // Audible flex before release
                p.damping   = 0.28;    // Low polymer damping
                p.thickness = 0.00095; // ~0.95 mm effective contact width
                p.angle     = 0.25;
                break;
            case PlectrumMaterial::HeavyPick:
                p.mass      = 0.0011;  // Rigid 1.14 mm tortoiseshell/Delrin pick
                p.stiffness = 1550.0;  // Stiff — minimal flex, punchy snap
                p.damping   = 0.22;    // Crisp release
                p.thickness = 0.00065; // Crisp beveled edge
                p.angle     = 0.38;
                break;
            case PlectrumMaterial::MetalFingerpick:
                p.mass      = 0.0009;  // Thin brass/steel fingerpick or sitar mizrab
                p.stiffness = 2800.0;  // Nearly rigid metal contact
                p.damping   = 0.14;    // Very low damping -> rapid bright slip
                p.thickness = 0.00040; // Sharp metallic edge
                p.angle     = 0.52;
                break;
            case PlectrumMaterial::Count:
            default:
                break;
        }
        return p;
    }

    void reset() noexcept {
        position = 0.0;
        velocity = 0.0;
        deflection = 0.0;
        inContact = false;
        handDriveForce = 0.0;
        stringForce = 0.0;
        stringDisp = 0.0;
        stringVel = 0.0;
        releaseImpulse = 0.0;
        contactScrape = 0.0;
        elapsedContactSec = 0.0;
        lastContactDurationSec = 0.0;
        lastPeakForce = 0.0;
        releasedThisNote = false;
        pluckActive = false;
    }

    // Begin a physical plectrum-string pluck interaction with normalized strike intensity [0..1],
    // string transverse stiffness kString (N/m), and pick bevel angle offset.
    void triggerPluck(double intensity01,
                      double kStringNm,
                      double angleOffset = 0.0,
                      double strokeSign = 1.0) noexcept {
        const double inten = pluck_detail::finiteClamp(intensity01, 0.05, 1.0, 0.70);
        const double kStr = pluck_detail::finiteClamp(kStringNm, 80.0, 6000.0, 750.0);
        const double safeAngleOff = pluck_detail::finiteClamp(angleOffset, -1.0, 1.0, 0.0);
        const double safeSign = (std::isfinite(strokeSign) && strokeSign < 0.0) ? -1.0 : 1.0;
        const double effAngle = pluck_detail::finiteClamp(angle + safeAngleOff, -1.0, 1.0, 0.0);
        angle = effAngle;

        position = 0.0;
        velocity = 0.0;
        deflection = 0.0;
        stringDisp = 0.0;
        stringVel = 0.0;
        stringForce = 0.0;
        releaseImpulse = 0.0;
        contactScrape = 0.0;
        elapsedContactSec = 0.0;
        lastPeakForce = 0.0;
        releasedThisNote = false;
        inContact = true;
        pluckActive = true;

        const double angleGrip = 1.0 - 0.18 * std::abs(effAngle);
        const double matHold = (material == PlectrumMaterial::SoftFinger) ? 1.18
                             : (material == PlectrumMaterial::MetalFingerpick) ? 0.88
                             : 1.0;
        const double baseForce = (0.85 + 3.40 * inten * inten) * (0.65 + 0.35 * std::sqrt(kStr / 500.0));
        releaseThreshold = std::max(0.25, baseForce * 0.56 * angleGrip * matHold);
        const double kP = pluck_detail::finiteClamp(stiffness, 10.0, 20000.0, 620.0);
        const double requiredHandForce = releaseThreshold * (1.0 + kP / kStr) * 1.42;
        handDriveForce = std::copysign(requiredHandForce, safeSign);
    }

    // Evaluates the analytical contact ODE at sub-interval h >= 0 without mutating *this
    inline void evalContactAt(double h,
                                            double kStr,
                                            double zStr,
                                            double& xOut,
                                            double& vOut,
                                            double& fStrOut) const noexcept {
        const double mP = pluck_detail::finiteClamp(mass, 1.0e-5, 1.0, 0.0012);
        const double cP = pluck_detail::finiteClamp(damping, 1.0e-4, 50.0, 0.48);
        const double kP = pluck_detail::finiteClamp(stiffness, 10.0, 20000.0, 620.0);
        const double kTot = kP + kStr;
        const double cTot = cP + zStr;
        const double wn = std::sqrt(kTot / mP);
        const double zeta = cTot / (2.0 * std::sqrt(kTot * mP));
        const double xEq = handDriveForce / kTot;

        MotorState ode;
        ode.position = position;
        ode.velocity = velocity;
        ode.target = xEq;
        ode.naturalFrequency = wn;
        ode.dampingRatio = zeta;
        if (h > 0.0) {
            (void)ode.step(h, 0.0);
        }
        xOut = ode.position;
        vOut = ode.velocity;
        fStrOut = kStr * xOut + zStr * vOut;
    }

    // Advances the physical plectrum-string ODE by exact time step dt (seconds):
    //   m_p * x'' + c_p * x' + k_p * x = F_hand - F_string
    // Uses bounded sub-sample bisection (10 iterations) when slip-off occurs mid-step so
    // release timing and peak force are SR-invariant with zero coarse-step overshoot across 44.1..192 kHz!
    // Returns normalized instantaneous unilateral string excitation force (peak ~1.0, exponentially decaying after slip).
    [[nodiscard]] double step(double dt, double kStringNm, double stringImpedance = 0.35) noexcept {
        if (!pluck_detail::isValidPositiveDt(dt) || !pluckActive) {
            contactScrape = 0.0;
            return 0.0;
        }

        const double mP = pluck_detail::finiteClamp(mass, 1.0e-5, 1.0, 0.0012);
        const double cP = pluck_detail::finiteClamp(damping, 1.0e-4, 50.0, 0.48);
        const double kP = pluck_detail::finiteClamp(stiffness, 10.0, 20000.0, 620.0);
        const double kStr = pluck_detail::finiteClamp(kStringNm, 80.0, 6000.0, 750.0);
        const double zStr = pluck_detail::finiteClamp(stringImpedance, 0.05, 4.0, 0.35);

        if (inContact) {
            const double maxDwellSec = 0.004 + 2.0 * pluck_detail::finiteClamp(thickness, 0.0002, 0.02, 0.0014);
            const double prevAbsF = std::abs(stringForce);
            const double dwellRem = std::max(0.0, maxDwellSec - elapsedContactSec);
            const double searchMax = std::min(dt, dwellRem);
            const bool dwellCrossed = (elapsedContactSec + dt >= maxDwellSec);

            // Bracket the earliest crossing across [0, searchMax] with phase-resolved interior probes
            // (<= 0.4 rad/probe) so stiff underdamped plectra (e.g. MetalFingerpick @ large dt) can NEVER
            // step past an interior force peak without detecting slip-off!
            const double wnContact = std::sqrt((kP + kStr) / mP);
            const int nProbes = std::clamp(static_cast<int>(std::ceil(searchMax * wnContact / 0.4)), 4, 32);
            bool forceCrossed = (prevAbsF >= releaseThreshold);
            double bracketLo = 0.0;
            double bracketHi = 0.0;
            double xEnd = 0.0, vEnd = 0.0, fEnd = 0.0;

            if (!forceCrossed) {
                double tPrev = 0.0;
                for (int p = 1; p <= nProbes; ++p) {
                    const double tCur = searchMax * (static_cast<double>(p) / static_cast<double>(nProbes));
                    double xp = 0.0, vp = 0.0, fp = 0.0;
                    evalContactAt(tCur, kStr, zStr, xp, vp, fp);
                    if (std::abs(fp) >= releaseThreshold) {
                        forceCrossed = true;
                        bracketLo = tPrev;
                        bracketHi = tCur;
                        break;
                    }
                    tPrev = tCur;
                    xEnd = xp; vEnd = vp; fEnd = fp;
                }
            }

            if (!forceCrossed && !dwellCrossed) {
                elapsedContactSec += dt;
                position = xEnd;
                velocity = vEnd;
                stringDisp = xEnd;
                stringVel = vEnd;
                stringForce = fEnd;
                deflection = fEnd / kP;
                const double absFEnd = std::abs(fEnd);
                if (absFEnd > lastPeakForce) lastPeakForce = absFEnd;

                contactScrape = chimerax::dsp::flushDenormal(
                    std::clamp(velocity * 0.12 * (1.0 + 0.6 * std::abs(angle)), -0.35, 0.35));
                return chimerax::dsp::flushDenormal(0.08 * (stringForce / std::max(0.6, releaseThreshold)));
            }

            // Sub-sample crossing time dtCross inside [bracketLo, bracketHi] via bounded 10-step bisection
            double dtCross = searchMax;
            if (forceCrossed) {
                if (prevAbsF >= releaseThreshold) {
                    dtCross = 0.0;
                } else {
                    double lo = bracketLo;
                    double hi = bracketHi;
                    for (int iter = 0; iter < 10; ++iter) {
                        const double mid = 0.5 * (lo + hi);
                        double xm = 0.0, vm = 0.0, fm = 0.0;
                        evalContactAt(mid, kStr, zStr, xm, vm, fm);
                        if (std::abs(fm) >= releaseThreshold) {
                            hi = mid;
                        } else {
                            lo = mid;
                        }
                    }
                    dtCross = hi;
                }
            }

            double xRel = 0.0, vRelState = 0.0, fRel = 0.0;
            evalContactAt(dtCross, kStr, zStr, xRel, vRelState, fRel);

            elapsedContactSec += dtCross;
            lastContactDurationSec = elapsedContactSec;
            position = xRel;
            velocity = vRelState;
            stringDisp = xRel;
            stringVel = vRelState;
            stringForce = fRel;
            deflection = fRel / kP;
            const double absFRel = std::abs(fRel);
            if (absFRel > lastPeakForce) lastPeakForce = absFRel;

            // Transition to free post-release flight cleanly at exact threshold crossing
            inContact = false;
            releasedThisNote = true;
            handDriveForce = 0.0;
            contactScrape = 0.0;

            const double vEff = std::max(0.45, std::abs(velocity) + std::sqrt(kP / mP) * std::abs(deflection));
            const double rawTau = (pluck_detail::finiteClamp(thickness, 0.0002, 0.02, 0.0014) * 1.15) / vEff;
            const double matTauFloor = (material == PlectrumMaterial::SoftFinger) ? 0.0028
                                     : (material == PlectrumMaterial::Fingernail) ? 0.00085
                                     : (material == PlectrumMaterial::NylonPick)  ? 0.00065
                                     : (material == PlectrumMaterial::HeavyPick)  ? 0.00038
                                                                                  : 0.00022;
            releaseDecayTau = std::clamp(rawTau, matTauFloor, 0.0085);

            // Normalized continuous-time release amplitude (strictly bounded at exact slip-off)
            releaseImpulse = std::clamp(fRel / std::max(0.6, releaseThreshold), -1.0, 1.0);

            // Advance remaining post-release sub-step dtRem = dt - dtCross cleanly
            const double dtRem = std::max(0.0, dt - dtCross);
            if (dtRem > 0.0) {
                const double wnFree = std::sqrt(kP / mP);
                const double zetaFree = cP / (2.0 * std::sqrt(kP * mP));
                MotorState freeOde;
                freeOde.position = position;
                freeOde.velocity = velocity;
                freeOde.target = 0.0;
                freeOde.naturalFrequency = wnFree;
                freeOde.dampingRatio = zetaFree;
                (void)freeOde.step(dtRem, 0.0);
                position = freeOde.position;
                velocity = freeOde.velocity;
                deflection = position;
                releaseImpulse = chimerax::dsp::flushDenormal(
                    releaseImpulse * std::exp(-dtRem / std::max(releaseDecayTau, 1.0e-4)));
            }
            stringForce = 0.0;
            return chimerax::dsp::flushDenormal(releaseImpulse);
        }

        // Post-release phase: plectrum unloads freely & continuous-time release force decays with tau
        contactScrape = 0.0;
        const double wn = std::sqrt(kP / mP);
        const double zeta = cP / (2.0 * std::sqrt(kP * mP));
        MotorState freeOde;
        freeOde.position = position;
        freeOde.velocity = velocity;
        freeOde.target = 0.0;
        freeOde.naturalFrequency = wn;
        freeOde.dampingRatio = zeta;
        (void)freeOde.step(dt, 0.0);
        position = freeOde.position;
        velocity = freeOde.velocity;
        deflection = position;
        stringForce = 0.0;

        // Exact SR-invariant midpoint exponential evaluation over [0, dt]
        const double safeTau = std::max(releaseDecayTau, 1.0e-4);
        const double decayHalf = std::exp(-0.5 * dt / safeTau);
        const double midOut = releaseImpulse * decayHalf;
        releaseImpulse = chimerax::dsp::flushDenormal(midOut * decayHalf);

        if (!std::isfinite(position) || !std::isfinite(velocity) || !std::isfinite(releaseImpulse)) {
            reset();
            return 0.0;
        }
        if (std::abs(releaseImpulse) < 1.0e-6 && std::abs(position) < 1.0e-7 && std::abs(velocity) < 1.0e-6) {
            releaseImpulse = 0.0;
            position = 0.0;
            velocity = 0.0;
            deflection = 0.0;
            pluckActive = false;
        }
        return chimerax::dsp::flushDenormal(midOut);
    }

    // Derived normalized brightness/stiffness descriptor [0..1] for MorphExciter::setPluckArticulation
    [[nodiscard]] double normalizedStiffness() const noexcept {
        const double kSafe = pluck_detail::finiteClamp(stiffness, 100.0, 4000.0, 620.0);
        const double s = (std::log(kSafe) - std::log(170.0)) / (std::log(3000.0) - std::log(170.0));
        return std::clamp(s, 0.04, 0.98);
    }

    // Derived normalized release speed [0.45..2.40] for MorphExciter::setPluckArticulation
    [[nodiscard]] double normalizedReleaseSpeed() const noexcept {
        const double speed = 0.0014 / pluck_detail::finiteClamp(thickness, 0.00035, 0.0075, 0.0014);
        return std::clamp(0.45 + 0.65 * std::sqrt(speed), 0.45, 2.40);
    }
};

// Persistent physical guitar string model (6 strings: E2, A2, D3, G3, B3, E4)
struct GuitarString {
    int stringIndex = 0;              // 0..5 (E2..E4)
    int openMidi = 40;                // Standard guitar tuning {40, 45, 50, 55, 59, 64}
    double openFrequency = 82.4069;   // Hz
    double scaleLength = 0.650;       // Meters
    double linearDensity = 0.0068;    // kg/m (mu)
    double tension = 70.0;            // Newtons (T = 4 * L^2 * f0^2 * mu)
    double bendingStiffness = 0.00015;// Inharmonicity coefficient B
    int fretPosition = 0;             // Current fretted position (0..20)
    double fingerPressure = 1.0;      // 0..1 left-hand fretting pressure
    bool wound = true;                // True for wound bass strings
    bool muted = false;               // True if finger-muted / deadened

    // Live persistent ownership & acoustic balance state
    int activeMidi = -1;
    int assignedVoice = -1;
    bool sounding = false;
    double energyEstimate = 0.0;
    double timeSincePluck = 0.0;
    double palmMuteAmount = 0.0;
    double dampingScale = 1.0;        // Relative decay rate (wound vs plain)
    double bassToMelodyGain = 1.0;    // Physical acoustic radiation balance across 6 strings

    [[nodiscard]] double effectiveLengthMeters() const noexcept {
        const double L = pluck_detail::finiteClamp(scaleLength, 0.30, 1.20, 0.650);
        return L * std::pow(2.0, -static_cast<double>(std::clamp(fretPosition, 0, 24)) / 12.0);
    }

    // Physical transverse stiffness at normalized pluck ratio beta in (0, 1):
    //   k_string = T * (1 / (beta * L_eff) + 1 / ((1 - beta) * L_eff))
    [[nodiscard]] double transverseStiffnessNm(double beta) const noexcept {
        const double b = pluck_detail::finiteClamp(beta, 0.05, 0.50, 0.22);
        const double lEff = std::max(0.12, effectiveLengthMeters());
        const double T = pluck_detail::finiteClamp(tension, 10.0, 400.0, 70.0);
        return T * (1.0 / (b * lEff) + 1.0 / ((1.0 - b) * lEff));
    }

    // Characteristic wave impedance Z_0 = 2 * sqrt(T * mu) (kg/s)
    [[nodiscard]] double waveImpedance() const noexcept {
        const double T = pluck_detail::finiteClamp(tension, 10.0, 400.0, 70.0);
        const double mu = pluck_detail::finiteClamp(linearDensity, 1.0e-5, 0.1, 0.003);
        return 2.0 * std::sqrt(T * mu);
    }

    void resetLiveState() noexcept {
        fretPosition = 0;
        fingerPressure = 1.0;
        muted = false;
        activeMidi = -1;
        assignedVoice = -1;
        sounding = false;
        energyEstimate = 0.0;
        timeSincePluck = 0.0;
        palmMuteAmount = 0.0;
    }
};

// Output bundle returned on each note-on assignment for chimera_engine.hpp integration
struct PluckAssignment {
    int stringIndex = 0;                // Assigned physical string (0=E2 .. 5=E4)
    int fretPosition = 0;               // Assigned fret (0=open .. 20)
    int previousVoiceOnString = -1;     // Prior voice on this exact string (-1 if none)
    bool interruptedSameString = false; // True -> damp previous voice on same string (finger/pick prep)
    bool crossStringResonance = false;  // True -> other strings remain ringing sympathetically
    bool isHammerOn = false;
    bool isPullOff = false;
    bool isPalmMuted = false;
    bool isHarmonic = false;
    bool woundString = false;

    // Physical bridge/exciter parameters for MorphExciter & MorphResonator
    double effectivePluckBeta = 0.22;   // Fret-adjusted pluck position along vibrating length
    double pickStiffness = 0.55;        // Normalized [0..1] for MorphExciter::setPluckArticulation
    double pickAngle = 0.15;            // [-1..+1] plectrum bevel / stroke angle
    double releaseSpeed = 1.0;          // [0.45..2.40] contact release speed multiplier
    double woundBias = 0.0;             // [0..1] wound-coil scrape weight
    double gaugeBrightness = 0.5;       // Plain treble vs wound bass brightness
    double gaugeInharmonicity = 0.0001; // Physical bending stiffness B
    double gaugeDampingScale = 1.0;     // Per-string decay multiplier
    double bassToMelodyGain = 1.0;      // Acoustic bass-to-melody balance gain
    double prePluckDampMs = 0.0;        // Brief same-string damping time before new attack (ms)
};

// Continuous per-sample / control-rate output from PluckPerformer
struct PluckPerformerOutput {
    double plectrumForce = 0.0;             // Sum of active physical plectrum forces across all 6 strings
    double contactScrape = 0.0;             // Sum of pre-release winding/flesh micro-scrape across all 6 strings
    std::array<double, 6> stringForces{};   // Per-string instantaneous plectrum excitation forces
    double pluckBeta = 0.22;                // Live smoothed right-hand pluck position
    double fingerPressure = 1.0;            // Live left-hand fretting pressure
    double palmMuteDamping = 0.0;           // Live bridge palm-mute damping [0..1]
    double activeStringEnergy = 0.0;        // Sum of all 6 strings' decaying energy estimates
    int soundingStringCount = 0;            // Number of simultaneously ringing strings (0..6)
    bool plectrumInContact = false;         // True if ANY string's plectrum is currently in contact
};

struct PluckPerformer {
    static constexpr int kNumStrings = 6;
    static constexpr int kMaxFret = 20;

    enum class GuitarType : uint8_t {
        NylonClassical = 0,
        SteelDreadnought = 1
    };

    double sampleRate = 48000.0;
    GuitarType guitarType = GuitarType::NylonClassical;
    PlectrumMaterial configuredMaterial = PlectrumMaterial::Fingernail;
    std::array<GuitarString, kNumStrings> strings{};
    // 6 independent per-string plectrum contact slots (supports simultaneous fingerstyle chords!)
    std::array<PlectrumState, kNumStrings> stringPlectra{};
    // Active-string mirror kept in sync for backward-compatible inspection
    PlectrumState plectrum = PlectrumState::fromMaterial(PlectrumMaterial::Fingernail);

    // Biomechanical motor trajectories & correlated hand/finger/angle motor noise
    MotorState handPositionMotor = MotorState::fingerPlacement(28.0, 2.0); // Left-hand fret position
    MotorState pluckPosMotor     = MotorState::fingerPlacement(22.0, 0.22);// Right-hand bridge-to-neck beta
    MotorState fingerPressMotor  = MotorState::fingerPlacement(14.0, 1.0); // Left-hand fretting pressure
    MotorState palmMuteMotor     = MotorState::fingerRelease(12.0, 0.0);   // Right-hand bridge palm mute
    PluckMotorNoise motorNoise;

    int activeStringIdx = 0;
    uint32_t strokeCounter = 0;
    double nominalPluckPosMeters = 0.145; // Physical pluck spot distance from bridge (~14.5 cm over rosette)
    double handFretAnchor = 2.0;          // Preferred current left-hand position (frets)
    double lastNoiseBeta = 0.0;
    double lastNoiseForce = 0.0;
    double lastNoiseAngle = 0.0;

    PluckPerformer() noexcept {
        configureNylonGuitar();
    }

    [[nodiscard]] const PlectrumState& getStringPlectrum(int sIdx) const noexcept {
        return stringPlectra[static_cast<size_t>(std::clamp(sIdx, 0, kNumStrings - 1))];
    }

    void configureNylonGuitar() noexcept {
        guitarType = GuitarType::NylonClassical;
        configuredMaterial = PlectrumMaterial::Fingernail;
        plectrum = PlectrumState::fromMaterial(configuredMaterial);
        for (auto& sp : stringPlectra) sp = PlectrumState::fromMaterial(configuredMaterial);
        nominalPluckPosMeters = 0.155; // Over rosette (warm classical tone)

        static constexpr int kOpenMidis[kNumStrings]      = { 40, 45, 50, 55, 59, 64 };
        static constexpr double kOpenHz[kNumStrings]      = { 82.4069, 110.0000, 146.8324, 195.9977, 246.9417, 329.6276 };
        static constexpr double kMuKgM[kNumStrings]       = { 0.00615, 0.00368, 0.00215, 0.00112, 0.00074, 0.00044 };
        static constexpr double kBStiff[kNumStrings]      = { 0.00014, 0.00011, 0.00009, 0.00007, 0.00006, 0.00005 };
        static constexpr bool kWound[kNumStrings]         = { true, true, true, false, false, false };
        static constexpr double kDampScale[kNumStrings]   = { 0.96, 0.98, 1.00, 1.06, 1.04, 1.02 };
        static constexpr double kBalance[kNumStrings]     = { 0.84, 0.89, 0.94, 1.00, 1.05, 1.10 };

        for (int i = 0; i < kNumStrings; ++i) {
            auto& s = strings[static_cast<size_t>(i)];
            s.stringIndex      = i;
            s.openMidi         = kOpenMidis[i];
            s.openFrequency    = kOpenHz[i];
            s.scaleLength      = 0.650;
            s.linearDensity    = kMuKgM[i];
            s.tension          = 4.0 * s.scaleLength * s.scaleLength * s.openFrequency * s.openFrequency * s.linearDensity;
            s.bendingStiffness = kBStiff[i];
            s.wound            = kWound[i];
            s.dampingScale     = kDampScale[i];
            s.bassToMelodyGain = kBalance[i];
            s.resetLiveState();
        }
    }

    void configureSteelGuitar() noexcept {
        guitarType = GuitarType::SteelDreadnought;
        configuredMaterial = PlectrumMaterial::NylonPick;
        plectrum = PlectrumState::fromMaterial(configuredMaterial);
        for (auto& sp : stringPlectra) sp = PlectrumState::fromMaterial(configuredMaterial);
        nominalPluckPosMeters = 0.130; // Closer to bridge for crisp dreadnought clarity

        static constexpr int kOpenMidis[kNumStrings]      = { 40, 45, 50, 55, 59, 64 };
        static constexpr double kOpenHz[kNumStrings]      = { 82.4069, 110.0000, 146.8324, 195.9977, 246.9417, 329.6276 };
        static constexpr double kMuKgM[kNumStrings]       = { 0.00985, 0.00610, 0.00362, 0.00208, 0.00108, 0.00062 };
        static constexpr double kBStiff[kNumStrings]      = { 0.00032, 0.00026, 0.00021, 0.00018, 0.00012, 0.00010 };
        static constexpr bool kWound[kNumStrings]         = { true, true, true, true, false, false };
        static constexpr double kDampScale[kNumStrings]   = { 0.88, 0.90, 0.92, 0.95, 0.94, 0.92 };
        static constexpr double kBalance[kNumStrings]     = { 0.72, 0.76, 0.85, 0.94, 1.17, 1.32 };

        for (int i = 0; i < kNumStrings; ++i) {
            auto& s = strings[static_cast<size_t>(i)];
            s.stringIndex      = i;
            s.openMidi         = kOpenMidis[i];
            s.openFrequency    = kOpenHz[i];
            s.scaleLength      = 0.648;
            s.linearDensity    = kMuKgM[i];
            s.tension          = 4.0 * s.scaleLength * s.scaleLength * s.openFrequency * s.openFrequency * s.linearDensity;
            s.bendingStiffness = kBStiff[i];
            s.wound            = kWound[i];
            s.dampingScale     = kDampScale[i];
            s.bassToMelodyGain = kBalance[i];
            s.resetLiveState();
        }
    }

    void setPlectrumMaterial(PlectrumMaterial mat) noexcept {
        configuredMaterial = mat;
        plectrum = PlectrumState::fromMaterial(mat);
        for (auto& sp : stringPlectra) sp = PlectrumState::fromMaterial(mat);
    }

    void prepare(double sr, uint64_t seed = 0x51607A120064ULL) noexcept {
        sampleRate = pluck_detail::finiteClamp(sr, 8000.0, 384000.0, 48000.0);
        reset(seed);
    }

    void reset(uint64_t seed = 0x51607A120064ULL) noexcept {
        for (auto& s : strings) {
            s.resetLiveState();
        }
        for (auto& sp : stringPlectra) {
            sp = PlectrumState::fromMaterial(configuredMaterial);
            sp.reset();
        }
        plectrum = PlectrumState::fromMaterial(configuredMaterial);
        plectrum.reset();
        handPositionMotor.snap(2.0);
        pluckPosMotor.snap(nominalPluckPosMeters / std::max(0.5, strings[0].scaleLength));
        fingerPressMotor.snap(1.0);
        palmMuteMotor.snap(0.0);
        motorNoise.reset(seed);
        activeStringIdx = 0;
        strokeCounter = 0;
        handFretAnchor = 2.0;
        lastNoiseBeta = 0.0;
        lastNoiseForce = 0.0;
        lastNoiseAngle = 0.0;
    }

    // Require a regular cross-string pulse and a third recently sounding
    // string. A two-note slur or a chord struck all at once is not a roll.
    [[nodiscard]] bool rollingNylonPluck() const noexcept {
        if (guitarType != GuitarType::NylonClassical) return false;
        const double interval = strings[static_cast<size_t>(activeStringIdx)].timeSincePluck;
        if (interval < 0.055 || interval > 0.45) return false;
        bool onPulse = false, thirdString = false;
        for (const auto& s : strings) {
            if (!s.sounding || s.muted) continue;
            if (std::abs(s.timeSincePluck - 2.0 * interval) < 0.25 * interval) onPulse = true;
            if (s.timeSincePluck > 2.5 * interval && s.timeSincePluck < 4.5 * interval) thirdString = true;
        }
        return onPulse && thirdString;
    }

    // Check whether HammerOn / PullOff is physically valid on the currently active string:
    // requires unmuted sounding predecessor whose activeMidi is in playable range [openMidi, openMidi + kMaxFret],
    // playable target fret 0..kMaxFret, and strict ascending/descending direction!
    [[nodiscard]] bool canPlaySameStringLegato(int midiNote, ArticulationIntent articulation) const noexcept {
        if (articulation != ArticulationIntent::HammerOn && articulation != ArticulationIntent::PullOff) {
            return false;
        }
        const auto& cur = strings[static_cast<size_t>(activeStringIdx)];
        if (!cur.sounding || cur.muted || cur.activeMidi < cur.openMidi || cur.activeMidi > cur.openMidi + kMaxFret) {
            return false;
        }
        const int64_t m64 = static_cast<int64_t>(midiNote);
        const int64_t f64 = m64 - static_cast<int64_t>(cur.openMidi);
        if (f64 < 0 || f64 > kMaxFret) {
            return false;
        }
        const int fret = static_cast<int>(f64);
        if (articulation == ArticulationIntent::HammerOn) {
            return (m64 > static_cast<int64_t>(cur.activeMidi)) && (fret - cur.fretPosition <= 5);
        }
        // PullOff: strictly descending within reach (0..5 frets down, including to open string fret 0!)
        return (m64 < static_cast<int64_t>(cur.activeMidi)) && (cur.fretPosition - fret <= 5);
    }

    // Engine overlap inference. Keep a ringing melody if the normal fingering
    // would put the next stroke on another string in an established arpeggio.
    [[nodiscard]] bool isValidSameStringLegato(int midiNote, ArticulationIntent articulation) const noexcept {
        return canPlaySameStringLegato(midiNote, articulation)
            && (!rollingNylonPluck() || selectBestString(midiNote, ArticulationIntent::Default) == activeStringIdx);
    }

    // Choose the most biomechanically plausible physical string & fret for midiNote (overflow-safe!).
    [[nodiscard]] int selectBestString(int midiNote, ArticulationIntent articulation) const noexcept {
        if (canPlaySameStringLegato(midiNote, articulation)) return activeStringIdx;
        const int64_t m64 = static_cast<int64_t>(midiNote);
        int bestStr = -1;
        double bestCost = 1.0e12;
        const double curHand = pluck_detail::finiteClamp(handPositionMotor.position, 0.0, static_cast<double>(kMaxFret), 2.0);
        const bool rolling = rollingNylonPluck();

        for (int i = 0; i < kNumStrings; ++i) {
            const auto& s = strings[static_cast<size_t>(i)];
            const int64_t f64 = m64 - static_cast<int64_t>(s.openMidi);
            if (f64 < 0 || f64 > kMaxFret) {
                continue;
            }
            const int fret = static_cast<int>(f64);

            double cost = 0.0;
            if (fret == 0) {
                cost += 0.45;
            } else {
                const double reach = std::abs(static_cast<double>(fret) - curHand);
                cost += reach * 0.95 + std::max(0.0, reach - 3.5) * 1.40;
                cost += static_cast<double>(fret) * 0.16;
                if (s.wound && fret > 9) {
                    cost += static_cast<double>(fret - 9) * 1.15;
                }
            }

            // Cross-string polyphony preservation: strongly avoid interrupting an already-ringing string!
            if (s.sounding && guitarType == GuitarType::SteelDreadnought) {
                // A released string can still have high estimated energy. Reuse
                // it in position before reaching up the neck or stealing a note.
                if (s.fingerPressure > 0.0 && !s.muted && s.activeMidi != m64)
                    cost += 12.0 + 4.5 * s.energyEstimate;
                else if (s.activeMidi != m64)
                    cost += 0.75 * s.energyEstimate;
            } else if (s.sounding && rolling) {
                // A released fret can retain substantial estimated energy. Prefer
                // reusing it to stopping a finger that is still holding the chord.
                if (i == activeStringIdx) cost += 18.0 + 4.5 * s.energyEstimate;
                else if (s.fingerPressure > 0.0 && !s.muted && s.activeMidi != m64)
                    cost += 6.5 + 4.5 * s.energyEstimate;
            } else if (s.sounding) {
                cost += (static_cast<int64_t>(s.activeMidi) == m64) ? 1.2 : (6.5 + 4.5 * s.energyEstimate);
            }

            if (cost < bestCost) {
                bestCost = cost;
                bestStr = i;
            }
        }

        if (bestStr < 0) {
            bestStr = (m64 < static_cast<int64_t>(strings[0].openMidi)) ? 0 : (kNumStrings - 1);
        }
        return bestStr;
    }

    // Trigger a note on the 6-string guitar + independent per-string physical plectrum model.
    // Returns full physical assignment & voice-damping instructions for chimera_engine.hpp!
    [[nodiscard]] PluckAssignment noteOn(int midiNote,
                                         double velocity,
                                         int voiceSlot,
                                         ArticulationIntent articulation = ArticulationIntent::Default,
                                         const MusicianControls& controls = MusicianControls{},
                                         const PerformerIdentity& identity = PerformerIdentity::ClassicalSoloist()) noexcept {
        const double vel = pluck_detail::finiteClamp(velocity, 0.05, 1.0, 0.70);
        const double safeTouch = pluck_detail::finiteClamp(controls.touch, 0.0, 1.0, 0.5);
        const double safePos = pluck_detail::finiteClamp(controls.position, 0.0, 1.0, 0.5);
        const double safePrec = pluck_detail::finiteClamp(controls.precision, 0.0, 1.0, 0.5);
        const double safeMove = pluck_detail::finiteClamp(controls.movement, 0.0, 1.0, 0.5);
        const double safeNoiseScale = pluck_detail::finiteClamp(identity.motorNoiseScale(), 0.0, 3.0, 0.4);

        const int64_t m64 = std::clamp<int64_t>(static_cast<int64_t>(midiNote), 0, 127);
        const int safeMidi = static_cast<int>(m64);

        const bool validLegato = canPlaySameStringLegato(safeMidi, articulation);
        const int sIdx = selectBestString(safeMidi, articulation);
        auto& str = strings[static_cast<size_t>(sIdx)];
        auto& strPlec = stringPlectra[static_cast<size_t>(sIdx)];

        PluckAssignment out{};
        out.stringIndex = sIdx;
        out.fretPosition = static_cast<int>(std::clamp<int64_t>(m64 - static_cast<int64_t>(str.openMidi), 0, kMaxFret));
        out.previousVoiceOnString = str.assignedVoice;
        out.isHammerOn = validLegato && (articulation == ArticulationIntent::HammerOn);
        out.isPullOff  = validLegato && (articulation == ArticulationIntent::PullOff);
        out.isPalmMuted = (articulation == ArticulationIntent::PalmMute);
        out.isHarmonic = (articulation == ArticulationIntent::Harmonic);
        out.woundString = str.wound;

        // Same-string interruption vs cross-string ringing check
        const bool wasSounding = str.sounding && (str.energyEstimate > 0.015);
        out.interruptedSameString = wasSounding && !out.isHammerOn && !out.isPullOff;
        out.prePluckDampMs = out.interruptedSameString ? (4.5 + 5.5 * (1.0 - safeTouch)) : 0.0;

        for (int i = 0; i < kNumStrings; ++i) {
            if (i != sIdx && strings[static_cast<size_t>(i)].sounding
                && strings[static_cast<size_t>(i)].energyEstimate > 0.02) {
                out.crossStringResonance = true;
                break;
            }
        }

        // Update persistent string state
        str.fretPosition = out.fretPosition;
        str.activeMidi = safeMidi;
        str.assignedVoice = voiceSlot;
        str.sounding = true;
        str.muted = false;
        str.energyEstimate = std::clamp(0.35 + 0.65 * vel, 0.15, 1.0);
        str.timeSincePluck = 0.0;
        str.palmMuteAmount = out.isPalmMuted ? 0.72 : 0.0;

        // Left-hand finger pressure & position targets
        if (out.fretPosition > 0) {
            handFretAnchor = 0.65 * handFretAnchor + 0.35 * static_cast<double>(out.fretPosition);
            handPositionMotor.setTarget(handFretAnchor);
        }
        const double targetPress = out.isHarmonic ? 0.16 : (out.fretPosition == 0 ? 1.0 : std::clamp(0.82 + 0.18 * safePrec, 0.65, 1.0));
        str.fingerPressure = targetPress;
        fingerPressMotor.setTarget(targetPress);
        palmMuteMotor.setTarget(str.palmMuteAmount);

        // Right-hand physical pluck coordinate
        const double posShift = (0.5 - safePos) * 0.14;
        const double artPosOff = (articulation == ArticulationIntent::SulPonticello) ? -0.055
                               : (articulation == ArticulationIntent::SulTasto)      ? +0.065
                                                                                     : 0.0;
        const double pluckMetersFromBridge = std::clamp(nominalPluckPosMeters + posShift + artPosOff, 0.045, 0.28);
        const double lEff = str.effectiveLengthMeters();

        // Correlated motor noise perturbation (strictly 0 when controls.movement == 0!)
        const double noiseAmt = safeMove * safeNoiseScale;
        const double noiseBeta  = (noiseAmt > 0.0) ? (lastNoiseBeta  * 0.022 * noiseAmt) : 0.0;
        const double noiseForce = (noiseAmt > 0.0) ? (lastNoiseForce * 0.08  * noiseAmt) : 0.0;
        const double noiseAngle = (noiseAmt > 0.0) ? (lastNoiseAngle * 0.12  * noiseAmt) : 0.0;

        const double effBeta = std::clamp((pluckMetersFromBridge / lEff) + noiseBeta, 0.06, 0.48);
        pluckPosMotor.setTarget(effBeta);

        // Alternating downstroke/upstroke or classical i-m finger alternation (deterministic!)
        const double strokeSign = ((strokeCounter & 1u) == 0u) ? 1.0 : -1.0;
        ++strokeCounter;

        const double angleBias = (safeTouch - 0.5) * 0.45 + 0.10 * strokeSign + noiseAngle;

        // Trigger this string's OWN physical plectrum-string contact ODE (never clobbers other chord strings!)
        const double effVel = std::clamp(vel * (1.0 + noiseForce) * (out.isHammerOn ? 0.52 : (out.isPullOff ? 0.65 : 1.0)),
                                         0.08, 1.0);
        const double kStr = str.transverseStiffnessNm(effBeta);
        if (out.isHammerOn) {
            strPlec = PlectrumState::fromMaterial(PlectrumMaterial::SoftFinger);
            strPlec.triggerPluck(effVel, kStr, -0.25, 1.0);
        } else {
            strPlec = PlectrumState::fromMaterial(configuredMaterial);
            strPlec.stiffness *= (0.65 + 0.75 * safeTouch);
            strPlec.triggerPluck(effVel, kStr, angleBias, strokeSign);
        }

        activeStringIdx = sIdx;
        plectrum = strPlec;

        // Populate physical string & exciter descriptors
        out.effectivePluckBeta = effBeta;
        out.pickStiffness = std::clamp(strPlec.normalizedStiffness() * (out.isHammerOn ? 0.45 : 1.0), 0.04, 0.98);
        out.pickAngle = strPlec.angle;
        out.releaseSpeed = strPlec.normalizedReleaseSpeed() * (out.isPullOff ? 1.25 : 1.0);
        out.woundBias = str.wound ? (guitarType == GuitarType::SteelDreadnought ? 0.85 : 0.65) : 0.0;
        out.gaugeBrightness = str.wound ? (0.36 + 0.08 * static_cast<double>(sIdx))
                                        : (0.62 + 0.08 * static_cast<double>(sIdx - 3));
        out.gaugeInharmonicity = str.bendingStiffness * (1.0 + 0.04 * static_cast<double>(out.fretPosition));
        out.gaugeDampingScale = str.dampingScale * (1.0 + 0.015 * static_cast<double>(out.fretPosition))
                              * (out.isPalmMuted ? 2.6 : 1.0);
        out.bassToMelodyGain = str.bassToMelodyGain;

        return out;
    }

    // Release a MIDI note (marks string released; hardMute immediately silences string & cancels plectrum)
    void noteOff(int midiNote, bool hardMute = false) noexcept {
        const int64_t m64 = std::clamp<int64_t>(static_cast<int64_t>(midiNote), 0, 127);
        const int safeMidi = static_cast<int>(m64);
        for (int i = 0; i < kNumStrings; ++i) {
            auto& s = strings[static_cast<size_t>(i)];
            if (s.activeMidi == safeMidi && s.sounding) {
                if (hardMute) {
                    s.muted = true;
                    s.sounding = false;
                    s.energyEstimate = 0.0;
                    s.activeMidi = -1;
                    s.assignedVoice = -1;
                    stringPlectra[static_cast<size_t>(i)].reset();
                    if (i == activeStringIdx) {
                        plectrum.reset();
                    }
                } else if (s.fretPosition > 0 || guitarType == GuitarType::SteelDreadnought) {
                    s.fingerPressure = 0.0;
                }
            }
        }
    }

    // Explicitly mute a single string (e.g. finger damp or palm stop)
    void muteString(int stringIndex) noexcept {
        if (stringIndex < 0 || stringIndex >= kNumStrings) return;
        auto& s = strings[static_cast<size_t>(stringIndex)];
        s.muted = true;
        s.sounding = false;
        s.energyEstimate = 0.0;
        s.activeMidi = -1;
        s.assignedVoice = -1;
        stringPlectra[static_cast<size_t>(stringIndex)].reset();
        if (stringIndex == activeStringIdx) {
            plectrum.reset();
        }
    }

    // Advance all 6 physical plectrum ODEs, biomechanical motors, correlated motor noise,
    // and persistent 6-string energy decay by exact step dt (seconds).
    [[nodiscard]] PluckPerformerOutput processStep(double dt,
                                                   const MusicianControls& controls = MusicianControls{},
                                                   const PerformerIdentity& identity = PerformerIdentity::ClassicalSoloist()) noexcept {
        PluckPerformerOutput out{};
        if (!pluck_detail::isValidPositiveDt(dt)) {
            return out;
        }

        const double safeMove = pluck_detail::finiteClamp(controls.movement, 0.0, 1.0, 0.0);
        const double safeNoiseScale = pluck_detail::finiteClamp(identity.motorNoiseScale(), 0.0, 3.0, 0.4);

        // 1. Update correlated PluckMotorNoise (strictly 0 when movement == 0!)
        const double noiseAmt = safeMove * safeNoiseScale;
        if (noiseAmt > 0.0) {
            const auto n = motorNoise.step(dt, 1.0);
            lastNoiseBeta  = pluck_detail::finiteClamp(n.strikePosition, -6.0, 6.0, 0.0);
            lastNoiseForce = pluck_detail::finiteClamp(n.pluckForce, -6.0, 6.0, 0.0);
            lastNoiseAngle = pluck_detail::finiteClamp(n.plectrumAngle, -6.0, 6.0, 0.0);
        } else {
            lastNoiseBeta  = 0.0;
            lastNoiseForce = 0.0;
            lastNoiseAngle = 0.0;
        }

        // 2. Advance biomechanical left/right-hand motors
        (void)handPositionMotor.step(dt);
        const double liveBeta  = pluck_detail::finiteClamp(pluckPosMotor.step(dt), 0.06, 0.48, 0.22);
        const double livePress = pluck_detail::finiteClamp(fingerPressMotor.step(dt), 0.0, 1.0, 1.0);
        const double liveMute  = pluck_detail::finiteClamp(palmMuteMotor.step(dt), 0.0, 1.0, 0.0);

        // 3. Advance all 6 independent per-string plectrum ODEs + decaying energy estimates
        double totalForce = 0.0;
        double totalScrape = 0.0;
        double totalE = 0.0;
        int nSound = 0;
        bool anyInContact = false;

        for (int i = 0; i < kNumStrings; ++i) {
            auto& s = strings[static_cast<size_t>(i)];
            auto& sp = stringPlectra[static_cast<size_t>(i)];

            if (sp.pluckActive) {
                const double kStr = s.transverseStiffnessNm(liveBeta);
                const double zStr = s.waveImpedance();
                const double fS = sp.step(dt, kStr, zStr);
                out.stringForces[static_cast<size_t>(i)] = fS;
                totalForce += fS;
                totalScrape += sp.contactScrape;
                if (sp.inContact) anyInContact = true;
            }

            if (!s.sounding) continue;
            s.timeSincePluck += dt;
            const double baseTau = (guitarType == GuitarType::SteelDreadnought ? 1.85 : 1.35)
                                 * std::pow(82.4 / std::max(60.0, s.openFrequency), 0.35)
                                 / std::max(0.5, s.dampingScale);
            const double tau = s.muted ? 0.035 : (baseTau / (1.0 + 3.5 * s.palmMuteAmount));
            s.energyEstimate = chimerax::dsp::flushDenormal(s.energyEstimate * std::exp(-dt / std::max(0.01, tau)));
            if (!std::isfinite(s.energyEstimate) || s.energyEstimate < 1.0e-4) {
                s.energyEstimate = 0.0;
                s.sounding = false;
                s.activeMidi = -1;
                s.assignedVoice = -1;
            } else {
                totalE += s.energyEstimate;
                ++nSound;
            }
        }

        // Keep active-string mirror in sync
        plectrum = stringPlectra[static_cast<size_t>(activeStringIdx)];

        out.plectrumForce = chimerax::dsp::flushDenormal(totalForce);
        out.contactScrape = chimerax::dsp::flushDenormal(totalScrape);
        out.pluckBeta = liveBeta;
        out.fingerPressure = livePress;
        out.palmMuteDamping = liveMute;
        out.activeStringEnergy = totalE;
        out.soundingStringCount = nSound;
        out.plectrumInContact = anyInContact;
        return out;
    }

    // Convenience audio-sample wrapper
    [[nodiscard]] PluckPerformerOutput processSample(const MusicianControls& controls = MusicianControls{},
                                                     const PerformerIdentity& identity = PerformerIdentity::ClassicalSoloist()) noexcept {
        return processStep(1.0 / sampleRate, controls, identity);
    }
};

} // namespace chimera::perf
