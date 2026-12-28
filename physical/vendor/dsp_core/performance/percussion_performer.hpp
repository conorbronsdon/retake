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
// Percussion, Mallets, Gong & Rhodes Performer Model (Chimera v2)
// ============================================================================
// Models physical percussion human gestures without heuristic hacks:
//  1. Coupled Multi-Mass HandContact (palm, finger bases, fingertips, thumb):
//     4 anatomical hand zones coupled via spring-damper skeletal links above a
//     circular drumhead. Posture (handCurvature, wristVelocity, fingerExtension)
//     physically determines staggered zone arrival times (e.g. Slap: palm heel
//     lands at 0 ms & damps center, finger bases catch at ~1.2 ms, fingertips
//     whip into the rim at ~2.5 ms) and sustained local viscous damping
//     (F_damp = -c_hand * v_local projected back into Bessel membrane modes).
//  2. Mallet & Stick Gesture Profiles:
//     Hunt-Crossley contact mechanics (alpha, mass, contactMs, strikeRadius)
//     for Marimba (soft yarn / medium yarn / hard rubber), Glockenspiel (brass),
//     Timpani (felt), Taiko (wooden bachi), Gong (fleece beater), and Rhodes
//     (neoprene hammer), plus strictly humanize-gated microscopic strike jitter.
//
// Zero heap allocations, zero locks/syscalls, SR/OS-invariant, deterministic
// when humanize == 0 / controls.movement == 0.
// ============================================================================

enum class CongaStroke : uint8_t {
    Bass  = 0,  // Broad flat-palm central impact -> axisymmetric low modes
    Open  = 1,  // Clean edge/rim finger rebound -> singing upper modes, free ring
    Muted = 2,  // Continued palm+finger contact -> strong local -c_hand * v_local damping
    Slap  = 3,  // Cupped palm mute + staggered fingertip rim whip -> crisp skin crack + high modes
    Count = 4
};

enum class MalletType : uint8_t {
    MarimbaSoftYarn   = 0,
    MarimbaMediumYarn = 1,
    MarimbaHardRubber = 2,
    GlockenspielBrass = 3,
    TimpaniFelt       = 4,
    TaikoBachi        = 5,
    GongFleece        = 6,
    RhodesNeoprene    = 7,
    Count             = 8
};

enum class DrumBodyType : uint8_t {
    Timpani = 0, // Kettle air-loaded pitched membrane + felt mallet
    Taiko   = 1, // Twin coupled membranes + wooden barrel shell + hard wooden bachi
    Conga   = 2, // Open-bottom conical stave shell + thick rawhide + multi-mass hand
    Count   = 3
};

struct HandPosture {
    double handCurvature   = 0.35; // 0 = flat palm (Bass), 0.5 = relaxed open, 1.0 = cupped arch (Slap)
    double wristVelocity   = 0.85; // 0.1..1.5 normalized downward wrist strike speed
    double fingerExtension = 0.55; // 0 = curled/muted, 0.6 = open rebound, 1.0 = whipping fingertips
    double holdDampScale   = 0.0;  // 0 = free rebound (Open), 1 = sustained press (Muted)
    double palmMuteBias    = 0.0;  // 0..1 selective heel/palm center damping during Slap/Bass
};

// Audio-rate output of the 4-zone coupled HandContact solver for MorphResonator.
struct HandContactFrame {
    static constexpr int kNumZones = 4; // 0=Palm, 1=FingerBase, 2=Fingertips, 3=Thumb

    std::array<double, kNumZones> zoneForce{};   // Instantaneous unilateral impact force >= 0
    std::array<double, kNumZones> zoneDamp{};    // Instantaneous local hand damping c_hand >= 0 (1/s units)
    std::array<double, kNumZones> zoneRadius{};  // Normalized radius r_j / R in [0, 0.95]
    std::array<double, kNumZones> zoneAngle{};   // Azimuth theta_j in radians
    double skinCrackDrive = 0.0;                 // Broadband fingertip/rim skin-crack transient
    double totalImpactForce = 0.0;               // Sum of zone forces
    bool anyContact = false;
};

struct MalletGestureParams {
    static double feltContactMs(double velocity) noexcept {
        return 3.65 - 1.10 * velocity;
    }

    // Shared by the performer and the no-humanization strike path.
    static double mediumYarnContactMs(double midiPitch, double velocity) noexcept {
        // Short bars present less effective mass. A harder blow compresses
        // the wool wrap further, exposing more of the stiff core.
        return std::clamp((1.30 - 0.33 * velocity) * std::exp2((60.0 - midiPitch) / 23.0), 0.54, 1.85);
    }

    MalletType type     = MalletType::MarimbaMediumYarn;
    double alpha        = 2.55;  // Hunt-Crossley nonlinear stiffness exponent
    double mass         = 1.00;  // Relative effective mallet/stick mass
    double contactMs    = 1.65;  // Nominal contact time at v0 = 1 (ms)
    double strikeRadius = 0.48;  // Normalized strike position (bar: 0.06..0.50; drum: r/R 0.08..0.88)
    double strikeAngle  = 0.0;   // -1..+1 subtle strike tilt / hardness modulation
    double velScale     = 1.0;   // Micro-velocity scale around 1.0 (exactly 1.0 at humanize=0)
    double hardnessBias = 0.0;   // -0.2..+0.2 subtle timbre offset (0.0 at humanize=0)
};

// ============================================================================
// Coupled Multi-Mass HandContact Model (4 Anatomical Zones)
// ============================================================================
// Zones:
//   0 = Palm / Heel  (r ~ 0.14..0.24, theta =  0.00 rad, heaviest mass)
//   1 = Finger Base  (r ~ 0.46..0.58, theta =  0.28 rad, medium mass)
//   2 = Fingertips   (r ~ 0.76..0.88, theta =  0.58 rad, lightest, whips down on Slap)
//   3 = Thumb        (r ~ 0.56..0.68, theta = -0.82 rad, stabilizing side contact)
//
// Each zone evolves via coupled 2nd-order contact kinematics with sub-stepped
// semi-implicit symplectic integration (dt_sub <= 1/48000 s) so staggered
// arrival times and contact pulses are invariant across 44.1 / 48 / 96 / 192 kHz!
struct HandContact {
    static constexpr int kNumZones = HandContactFrame::kNumZones;

    struct ZoneState {
        double z = 0.015;        // Height above drumhead (m); z < 0 => penetrating membrane
        double vz = 0.0;         // Vertical velocity (m/s); negative = moving toward drumhead
        double mass = 0.12;      // Effective modal mass (kg)
        double stiffness = 6000.0; // Local Hunt-Crossley skin/flesh contact stiffness
        double contactDamp = 18.0; // Viscoelastic impact damping
        double holdDamp = 0.0;   // Sustained local membrane damping c_hand (1/s) while pressed
        double radius = 0.20;    // Normalized radial contact position r/R
        double angle = 0.0;      // Azimuth angle theta (rad)
        double restHeight = 0.0; // Target resting height for hold vs rebound
        bool hasContacted = false;
        double firstContactTimeMs = -1.0; // Telemetry: emergent physical impact time (ms)
    };

    std::array<ZoneState, kNumZones> zones{};
    HandPosture posture{};
    CongaStroke activeStroke = CongaStroke::Open;
    double sampleRate = 48000.0;
    double elapsedSec = 0.0;
    double strikeVelocity = 0.8;
    double holdReleaseSec = 0.16; // Duration palm/fingers remain pressed on Muted/Slap heel
    double prevTipForce = 0.0;    // Previous fingertip force for exact SR-invariant dF/dt skin-crack edge
    bool active = false;

    // Anatomical skeletal coupling stiffnesses (N/m) and damping (N*s/m)
    static constexpr double kPalmFingerK = 220.0;
    static constexpr double kFingerTipK  = 160.0;
    static constexpr double kPalmThumbK  = 180.0;
    static constexpr double kLinkDamp    = 3.2;

    [[nodiscard]] static inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    void prepare(double sr) noexcept {
        sampleRate = finiteClamp(sr, 8000.0, 384000.0, 48000.0);
        reset();
    }

    void reset() noexcept {
        active = false;
        elapsedSec = 0.0;
        prevTipForce = 0.0;
        posture = HandPosture{};
        activeStroke = CongaStroke::Open;
        strikeVelocity = 0.8;
        holdReleaseSec = 0.16;
        static constexpr double kDefR[kNumZones]    = { 0.18, 0.52, 0.79, 0.62 };
        static constexpr double kDefA[kNumZones]    = { 0.00, 0.26, 0.54, -0.78 };
        static constexpr double kDefM[kNumZones]    = { 0.22, 0.085, 0.032, 0.070 };
        static constexpr double kDefK[kNumZones]    = { 4200.0, 9500.0, 14000.0, 7800.0 };
        static constexpr double kDefDamp[kNumZones] = { 26.0, 16.0, 10.0, 18.0 };
        for (int j = 0; j < kNumZones; ++j) {
            auto& z = zones[static_cast<size_t>(j)];
            z.z = 0.020;
            z.vz = 0.0;
            z.mass = kDefM[j];
            z.stiffness = kDefK[j];
            z.contactDamp = kDefDamp[j];
            z.holdDamp = 0.0;
            z.radius = kDefR[j];
            z.angle = kDefA[j];
            z.restHeight = 0.015;
            z.hasContacted = false;
            z.firstContactTimeMs = -1.0;
        }
    }

    // Build idiomatic physical HandPosture for each of the 4 Conga strokes.
    [[nodiscard]] static HandPosture postureForStroke(CongaStroke stroke, double vel) noexcept {
        const double v = finiteClamp(vel, 0.05, 1.0, 0.8);
        HandPosture p;
        switch (stroke) {
            case CongaStroke::Bass:
                p.handCurvature   = 0.06;              // Flat relaxed palm
                p.wristVelocity   = 0.45 + 0.65 * v;   // Heavy low-speed central thud
                p.fingerExtension = 0.25;
                p.holdDampScale   = 0.22;              // Slight fleshy palm weight
                p.palmMuteBias    = 0.18;
                break;
            case CongaStroke::Open:
                p.handCurvature   = 0.28;              // Slightly arched hand clearing center
                p.wristVelocity   = 0.55 + 0.85 * v;   // Crisp elastic bounce off edge
                p.fingerExtension = 0.72;
                p.holdDampScale   = 0.0;               // Immediate clean rebound (full open ring!)
                p.palmMuteBias    = 0.0;
                break;
            case CongaStroke::Muted:
                p.handCurvature   = 0.22;              // Closed pressing palm + fingers
                p.wristVelocity   = 0.42 + 0.68 * v;
                p.fingerExtension = 0.35;
                p.holdDampScale   = 1.0;               // Hand stays pressed -> strong -c_hand * v_local!
                p.palmMuteBias    = 0.85;
                break;
            case CongaStroke::Slap:
                p.handCurvature   = 0.94;              // Deeply cupped slap posture!
                p.wristVelocity   = 0.72 + 0.92 * v;   // High-speed wrist snap
                p.fingerExtension = 0.95;              // Whipping fingertips catch rim ~2.5 ms after palm!
                p.holdDampScale   = 0.55;              // Heel stays planted to choke low modes
                p.palmMuteBias    = 0.95;
                break;
            case CongaStroke::Count:
            default:
                break;
        }
        return p;
    }

    // Trigger a physical multi-mass hand strike. Staggered contact times emerge
    // directly from initial heights z_j(handCurvature, fingerExtension) and downward
    // velocities vz_j(wristVelocity, fingerExtension).
    void trigger(CongaStroke stroke, double velocity,
                 double posOffset = 0.0, double curvatureOffset = 0.0) noexcept {
        activeStroke = stroke;
        strikeVelocity = finiteClamp(velocity, 0.05, 1.0, 0.8);
        posture = postureForStroke(stroke, strikeVelocity);
        posture.handCurvature = std::clamp(posture.handCurvature + finiteClamp(curvatureOffset, -0.5, 0.5, 0.0), 0.0, 1.0);
        elapsedSec = 0.0;
        prevTipForce = 0.0;
        active = true;

        const double curv = posture.handCurvature;
        const double ext  = posture.fingerExtension;
        const double vW   = 1.2 + 2.8 * posture.wristVelocity; // m/s downward wrist speed (~1.8..5.2 m/s)

        // Radii & angles of the 4 anatomical contact zones on the drumhead
        const double rShift = finiteClamp(posOffset, -0.10, 0.10, 0.0);
        if (stroke == CongaStroke::Bass) {
            zones[0].radius = std::clamp(0.12 + rShift * 0.5, 0.04, 0.32); // Dead-center palm
            zones[1].radius = std::clamp(0.32 + rShift * 0.5, 0.18, 0.52); // Lower fingers near center
            zones[2].radius = std::clamp(0.48 + rShift * 0.5, 0.30, 0.68); // Tips relaxed
            zones[3].radius = std::clamp(0.28 + rShift * 0.5, 0.14, 0.48); // Thumb near center
        } else if (stroke == CongaStroke::Open) {
            zones[0].radius = std::clamp(0.42 + rShift, 0.28, 0.62); // Heel clears center (minimal hit)
            zones[1].radius = std::clamp(0.64 + rShift, 0.48, 0.80); // Primary finger-base strike zone
            zones[2].radius = std::clamp(0.79 + rShift, 0.62, 0.90); // Fingertips near rim
            zones[3].radius = std::clamp(0.68 + rShift, 0.50, 0.84); // Thumb edge support
        } else if (stroke == CongaStroke::Muted) {
            zones[0].radius = std::clamp(0.22 + rShift, 0.10, 0.42); // Palm presses center
            zones[1].radius = std::clamp(0.50 + rShift, 0.35, 0.68); // Fingers press mid-head
            zones[2].radius = std::clamp(0.72 + rShift, 0.55, 0.86); // Fingertips press outer head
            zones[3].radius = std::clamp(0.56 + rShift, 0.40, 0.72); // Thumb damp
        } else { // Slap
            zones[0].radius = std::clamp(0.18 + rShift * 0.6, 0.08, 0.36); // Palm heel anchors & mutes center!
            zones[1].radius = std::clamp(0.58 + rShift * 0.6, 0.44, 0.74); // Cupped knuckles bridge
            zones[2].radius = std::clamp(0.84 + rShift * 0.4, 0.72, 0.93); // Whipping fingertips snap rim!
            zones[3].radius = std::clamp(0.64 + rShift * 0.5, 0.48, 0.80); // Thumb rim anchor
        }

        zones[0].angle = 0.0;
        zones[1].angle = 0.26;
        zones[2].angle = 0.54;
        zones[3].angle = -0.78;

        // Effective modal masses (kg) & skin/flesh contact stiffnesses (calibrated so vel=1.0 Slap stays well below ceiling!)
        zones[0].mass = 0.22;  zones[0].stiffness = 4200.0;  zones[0].contactDamp = 26.0;
        zones[1].mass = 0.085; zones[1].stiffness = 9500.0;  zones[1].contactDamp = 16.0;
        zones[2].mass = 0.032; zones[2].contactDamp = 10.0;
        // A curved finger presents a smaller, stiffer patch on the whip stroke.
        zones[2].stiffness = stroke == CongaStroke::Slap ? 22500.0
                           : stroke == CongaStroke::Open ? 16800.0 : 14000.0;
        zones[3].mass = 0.070; zones[3].stiffness = 7800.0;  zones[3].contactDamp = 18.0;

        // Emergent staggered arrival heights z_j (meters) derived from posture geometry:
        // On Slap (curv ~ 0.94, ext ~ 0.95):
        //   Palm starts at z=0.0001 m -> impacts ~0.0 ms
        //   FingerBase starts elevated by curv * 0.0048 m -> impacts ~1.1-1.3 ms
        //   Fingertips start elevated by (curv*0.0078 + ext*0.0046) m with extra whip speed -> impacts ~2.3-2.7 ms!
        // On Open: finger bases & tips strike cleanly together (~0.1-0.6 ms), palm stays elevated above head.
        // On Bass: palm lands solidly at 0 ms, fingers trail gently.
        // On Muted: palm & fingers land nearly together (~0.0-0.8 ms) and stay pressed!
        if (stroke == CongaStroke::Slap) {
            // Real conga slap biomechanics: palm heel drops gently to anchor/mute center
            // while rotational wrist-whip snaps the cupped fingertips into the rim ~2.5 ms later!
            const double vPalm = vW * 0.30;
            const double vBase = vW * 0.78;
            const double vTip  = vW * (1.75 + 0.45 * ext); // High-speed rotational wrist-whip!
            zones[0].z = 0.00005;                               zones[0].vz = -vPalm;
            zones[1].z = 0.0012 * vBase * (0.65 + 0.40 * curv); zones[1].vz = -vBase;
            zones[2].z = 0.0025 * vTip  * (0.58 + 0.45 * curv); zones[2].vz = -vTip;
            zones[3].z = 0.0018 * vBase;                        zones[3].vz = -vBase * 0.55;
            holdReleaseSec = 0.16;
        } else if (stroke == CongaStroke::Bass) {
            zones[0].z = 0.0001;            zones[0].vz = -vW * 1.15;
            zones[1].z = 0.0028;            zones[1].vz = -vW * 0.55;
            zones[2].z = 0.0085;            zones[2].vz = -vW * 0.25; // Tips don't slap on Bass
            zones[3].z = 0.0035;            zones[3].vz = -vW * 0.40;
            holdReleaseSec = 0.055;
        } else if (stroke == CongaStroke::Muted) {
            zones[0].z = 0.0002;            zones[0].vz = -vW * 0.85;
            zones[1].z = 0.0006 * vW;       zones[1].vz = -vW * 0.95;
            zones[2].z = 0.0011 * vW;       zones[2].vz = -vW * 0.88;
            zones[3].z = 0.0009 * vW;       zones[3].vz = -vW * 0.70;
            holdReleaseSec = 0.28;          // Sustained hand contact damping!
        } else { // Open
            zones[0].z = 0.014;             zones[0].vz = -vW * 0.18; // Palm clears rim
            zones[1].z = 0.0001;            zones[1].vz = -vW * 1.18; // Finger bases strike rim/edge cleanly
            zones[2].z = 0.00075 * vW;      zones[2].vz = -vW * 1.24; // Tips follow ~0.6 ms later
            zones[3].z = 0.0020;            zones[3].vz = -vW * 0.45;
            holdReleaseSec = 0.0;           // Pure rebound, zero hold damping
        }

        // Per-zone sustained local membrane damping coefficients c_hand (1/s units)
        for (int j = 0; j < kNumZones; ++j) {
            auto& z = zones[static_cast<size_t>(j)];
            z.hasContacted = false;
            z.firstContactTimeMs = -1.0;
            z.restHeight = (stroke == CongaStroke::Muted) ? -0.0008
                         : (stroke == CongaStroke::Slap && j == 0) ? -0.0005
                         : 0.015;
            if (stroke == CongaStroke::Muted) {
                static constexpr double kMuteDamp[kNumZones] = { 110.0, 145.0, 95.0, 65.0 };
                z.holdDamp = kMuteDamp[j] * (0.75 + 0.50 * posture.holdDampScale);
            } else if (stroke == CongaStroke::Slap) {
                // Palm heel chokes center low modes while fingertips rebound cleanly so high modes & crack scream!
                static constexpr double kSlapDamp[kNumZones] = { 210.0, 22.0, 0.0, 14.0 };
                z.holdDamp = kSlapDamp[j] * posture.palmMuteBias;
            } else if (stroke == CongaStroke::Bass) {
                static constexpr double kBassDamp[kNumZones] = { 26.0, 8.0, 0.0, 4.0 };
                z.holdDamp = kBassDamp[j] * posture.palmMuteBias;
            } else {
                z.holdDamp = 0.0;
            }
        }
    }

    // Advance coupled 4-mass hand dynamics by one audio sample (dt = 1 / sampleRate).
    // Uses exact continuous-time sub-stepping (max sub-dt ~ 1/48000 s) for SR invariance.
    [[nodiscard]] HandContactFrame processSample() noexcept {
        HandContactFrame out{};
        for (int j = 0; j < kNumZones; ++j) {
            const size_t ji = static_cast<size_t>(j);
            out.zoneRadius[ji] = zones[ji].radius;
            out.zoneAngle[ji]  = zones[ji].angle;
        }
        if (!active) {
            return out;
        }

        const double dt = 1.0 / sampleRate;
        const int nSub = std::clamp(static_cast<int>(std::ceil(48000.0 / sampleRate)), 1, 8);
        const double subDt = dt / static_cast<double>(nSub);

        double accForce[kNumZones] = {};
        double accDamp[kNumZones]  = {};
        double accCrack = 0.0;

        for (int s = 0; s < nSub; ++s) {
            // 1. Skeletal inter-segment spring-damper coupling forces (strictly reciprocal!)
            double fLink[kNumZones] = {};
            auto addLink = [&](int a, int b, double kSpring, double restDiff) noexcept {
                const auto& za = zones[static_cast<size_t>(a)];
                const auto& zb = zones[static_cast<size_t>(b)];
                const double dz = (zb.z - za.z) - restDiff;
                const double dv = zb.vz - za.vz;
                const double f = kSpring * dz + kLinkDamp * dv;
                fLink[a] += f;
                fLink[b] -= f;
            };
            const double archOffset = 0.004 * posture.handCurvature;
            addLink(0, 1, kPalmFingerK, archOffset);
            addLink(1, 2, kFingerTipK,  archOffset * 0.65);
            addLink(0, 3, kPalmThumbK,  archOffset * 0.50);

            const bool holding = (elapsedSec < holdReleaseSec);

            for (int j = 0; j < kNumZones; ++j) {
                const size_t ji = static_cast<size_t>(j);
                auto& z = zones[ji];

                // Unilateral Hunt-Crossley skin/flesh contact force (only when z < 0)
                double fContact = 0.0;
                double cDampNow = 0.0;
                if (z.z < 0.0) {
                    if (!z.hasContacted) {
                        z.hasContacted = true;
                        z.firstContactTimeMs = elapsedSec * 1000.0;
                    }
                    const double pen = -z.z; // penetration > 0
                    const double penPow = pen * std::sqrt(pen); // pen^1.5 Hertzian contact
                    // Per-zone viscoelastic Hunt-Crossley damping factor (palm 0.26, fingerBase 0.16, tips 0.10, thumb 0.18)
                    const double velTerm = std::max(0.0, 1.0 - (0.010 * z.contactDamp) * z.vz);
                    fContact = std::min(1200.0, z.stiffness * penPow * 28.0 * velTerm);
                    // Active local hand-on-skin damping during contact
                    if (holding && z.holdDamp > 0.0) {
                        cDampNow = z.holdDamp;
                    } else if (z.holdDamp > 0.0) {
                        cDampNow = z.holdDamp * 0.35;
                    }
                } else if (holding && z.hasContacted && z.holdDamp > 0.0 && z.z < 0.0025) {
                    // Hand still resting gently on drumhead during Muted/Slap-heel hold
                    const double holdFade = std::clamp(1.0 - elapsedSec / std::max(0.01, holdReleaseSec), 0.0, 1.0);
                    cDampNow = z.holdDamp * holdFade;
                }

                // Muscular downward hold force (Muted / Slap palm heel) vs elastic wrist rebound (Open)
                double fMuscle = 0.0;
                if (holding && z.restHeight < 0.0) {
                    fMuscle = 32.0 * (z.restHeight - z.z) - 2.2 * z.vz;
                } else if (z.hasContacted && z.vz > 0.0) {
                    // Natural wrist lift after impact
                    fMuscle = 2.5;
                }

                const double accel = (fContact + fLink[j] + fMuscle - 1.2 * z.vz) / z.mass;
                z.vz = chimerax::dsp::flushDenormal(std::clamp(z.vz + accel * subDt, -15.0, 15.0));
                z.z  = chimerax::dsp::flushDenormal(std::clamp(z.z + z.vz * subDt, -0.012, 0.050));

                // Normalize contact force to audio-ready impulse scale [0..~2.5]
                const double normF = fContact * 0.022;
                accForce[j] += normF;
                accDamp[j]  += cDampNow;

                // High-velocity rim fingertip impact generates physical broadband skin-crack wave (dF/dt edge)!
                if (j == 2) {
                    const double dfDt = (normF - prevTipForce) / (subDt * 24000.0);
                    prevTipForce = normF;
                    if (fContact > 0.0) {
                        // The fast compression front drives the skin crack. Sustained
                        // pressure and unloading already act through the zone forces.
                        const double slapBoost = (activeStroke == CongaStroke::Slap) ? 3.80
                                               : (activeStroke == CongaStroke::Open) ? 1.15 : 0.28;
                        accCrack += std::max(0.0, dfDt) * 9.0 * slapBoost * (0.45 + 0.55 * strikeVelocity);
                    }
                }
            }
            elapsedSec += subDt;
        }

        const double invSub = 1.0 / static_cast<double>(nSub);
        double fSum = 0.0;
        bool anyC = false;
        for (int j = 0; j < kNumZones; ++j) {
            const size_t ji = static_cast<size_t>(j);
            out.zoneForce[ji] = accForce[j] * invSub;
            out.zoneDamp[ji]  = accDamp[j]  * invSub;
            fSum += out.zoneForce[ji];
            if (out.zoneForce[ji] > 1.0e-7 || out.zoneDamp[ji] > 1.0e-4) anyC = true;
        }
        out.totalImpactForce = fSum;
        out.skinCrackDrive   = accCrack * invSub;
        out.anyContact       = anyC;

        // Sleep at 0 FLOPs once hand has lifted and hold window elapsed
        if (elapsedSec > std::max(0.06, holdReleaseSec + 0.04) && !anyC) {
            active = false;
        }
        return out;
    }
};

// ============================================================================
// PercussionPerformer: Unified Performer Controller for Percussion, Mallets,
// Gong & Vintage Tine (Chimera v2)
// ============================================================================
struct PercussionPerformer {
    double sampleRate = 48000.0;
    PerformerState state{};
    MusicianControls controls{};
    PluckMotorNoise motorNoise{};
    HandContact handContact{};
    MalletGestureParams lastMallet{};
    CongaStroke lastCongaStroke = CongaStroke::Open;
    DrumBodyType drumBodyType = DrumBodyType::Timpani;
    uint32_t strokeCounter = 0;

    void prepare(double sr, uint64_t seed = 0x9E3779B97F4A7C15ULL) noexcept {
        sampleRate = HandContact::finiteClamp(sr, 8000.0, 384000.0, 48000.0);
        handContact.prepare(sampleRate);
        reset(seed);
    }

    void reset(uint64_t seed = 0x9E3779B97F4A7C15ULL) noexcept {
        state.reset(seed);
        motorNoise.reset(seed ^ 0xA5A55A5A12345678ULL);
        handContact.reset();
        lastMallet = MalletGestureParams{};
        drumBodyType = DrumBodyType::Timpani;
        strokeCounter = 0;
        lastCongaStroke = CongaStroke::Open;
    }

    void setIdentity(const PerformerIdentity& id) noexcept {
        state.setIdentity(id);
    }

    void setControls(const MusicianControls& ctrl) noexcept {
        controls.effort      = HandContact::finiteClamp(ctrl.effort, 0.0, 1.0, 0.5);
        controls.touch       = HandContact::finiteClamp(ctrl.touch, 0.0, 1.0, 0.5);
        controls.position    = HandContact::finiteClamp(ctrl.position, 0.0, 1.0, 0.5);
        controls.movement    = HandContact::finiteClamp(ctrl.movement, 0.0, 1.0, 0.5);
        controls.expression  = HandContact::finiteClamp(ctrl.expression, 0.0, 1.0, 0.5);
        controls.precision   = HandContact::finiteClamp(ctrl.precision, 0.0, 1.0, 0.5);
        controls.resonance   = HandContact::finiteClamp(ctrl.resonance, 0.0, 1.0, 0.5);
        controls.perspective = HandContact::finiteClamp(ctrl.perspective, 0.0, 1.0, 0.5);
    }

    void setDrumBodyType(DrumBodyType type) noexcept {
        drumBodyType = type;
    }

    // Resolve explicit ArticulationIntent or auto velocity -> CongaStroke
    [[nodiscard]] static CongaStroke resolveCongaStroke(ArticulationIntent intent,
                                                        double velocity,
                                                        bool damperDown = false) noexcept {
        switch (intent) {
            case ArticulationIntent::CongaBass:  return CongaStroke::Bass;
            case ArticulationIntent::CongaOpen:  return CongaStroke::Open;
            case ArticulationIntent::CongaMuted: return CongaStroke::Muted;
            case ArticulationIntent::CongaSlap:  return CongaStroke::Slap;
            case ArticulationIntent::Accent:
            case ArticulationIntent::Marcato:    return CongaStroke::Slap;
            case ArticulationIntent::Staccato:
            case ArticulationIntent::PalmMute:   return CongaStroke::Muted;
            default:
                break;
        }
        if (damperDown) return CongaStroke::Muted;
        const double v = std::clamp(velocity, 0.0, 1.0);
        if (v < 0.34) return CongaStroke::Bass;
        if (v > 0.84) return CongaStroke::Slap;
        return CongaStroke::Open;
    }

    // Build physical mallet/stick contact parameters for Mallets, Timpani, Taiko, Gong & Rhodes.
    // Strictly deterministic when humanize <= 0 or controls.movement <= 0!
    [[nodiscard]] MalletGestureParams triggerMalletStrike(MalletType type,
                                                          double midiPitch,
                                                          double velocity,
                                                          ArticulationIntent intent = ArticulationIntent::Default,
                                                          double humanize = 0.0) noexcept {
        const double vel = HandContact::finiteClamp(velocity, 0.05, 1.0, 0.8);
        const double safePitch = HandContact::finiteClamp(midiPitch, 0.0, 127.0, 60.0);
        state.onNoteOn(safePitch, vel, intent, controls);

        // Effective stochastic amount: strictly 0 when humanize == 0 OR movement == 0!
        const double h = HandContact::finiteClamp(humanize, 0.0, 1.0, 0.0);
        const double effNoise = (h > 1.0e-5 && controls.movement > 1.0e-5)
            ? (h * controls.movement * state.performerIdentity.motorNoiseScale()
               * (1.35 - 0.70 * controls.precision))
            : 0.0;

        // Step motor noise at note onset (use nominal 25 ms pre-strike gesture dt -> SR-invariant!)
        const PluckNoiseOutput mn = (effNoise > 0.0)
            ? motorNoise.step(0.025, effNoise)
            : PluckNoiseOutput{};
        // Natural left/right mallet alternation parity (strictly 0 at humanize == 0!)
        const double lrParity = (effNoise > 0.0)
            ? (((strokeCounter & 1u) ? 1.0 : -1.0) * 0.25 * effNoise)
            : 0.0;
        ++strokeCounter;

        MalletGestureParams g{};
        g.type = type;

        const double touchShift = (controls.touch - 0.5) * 0.8;
        const double posShift   = (controls.position - 0.5) * 0.20;
        const double accentBoost = (intent == ArticulationIntent::Accent || intent == ArticulationIntent::Marcato) ? 0.20
                                 : (intent == ArticulationIntent::Legato || intent == ArticulationIntent::Tenuto)  ? -0.15
                                 : 0.0;

        switch (type) {
            case MalletType::MarimbaSoftYarn:
                g.alpha = 3.15; g.mass = 1.18; g.contactMs = 2.55; g.strikeRadius = 0.49;
                break;
            case MalletType::MarimbaMediumYarn:
                g.alpha = 2.50; g.mass = 1.00; g.strikeRadius = 0.46;
                g.contactMs = MalletGestureParams::mediumYarnContactMs(safePitch, vel);
                break;
            case MalletType::MarimbaHardRubber:
                g.alpha = 1.85; g.mass = 0.82; g.contactMs = 0.82; g.strikeRadius = 0.42;
                break;
            case MalletType::GlockenspielBrass:
                g.alpha = 1.55; g.mass = 0.65; g.contactMs = 0.44; g.strikeRadius = 0.47;
                break;
            case MalletType::TimpaniFelt:
                g.alpha = 2.85; g.mass = 1.42; g.contactMs = MalletGestureParams::feltContactMs(vel);
                g.strikeRadius = 0.68;
                break;
            case MalletType::TaikoBachi:
                g.alpha = 1.65; g.mass = 1.25; g.contactMs = 1.30 - 0.32 * vel; g.strikeRadius = 0.36;
                break;
            case MalletType::GongFleece:
                g.alpha = 3.30; g.mass = 2.15; g.contactMs = 4.65 - 1.35 * vel; g.strikeRadius = 0.30;
                break;
            case MalletType::RhodesNeoprene:
                g.alpha = 2.35; g.mass = 0.96; g.contactMs = 1.42; g.strikeRadius = 0.18;
                break;
            case MalletType::Count:
            default:
                break;
        }

        // Apply expressive touch/accent & strictly-bounded microscopic motor variation
        const double hardMod = touchShift + accentBoost + 0.12 * mn.plectrumAngle;
        g.alpha = std::clamp(g.alpha - 0.55 * hardMod, 1.35, 3.70);
        g.contactMs = std::clamp(g.contactMs * std::pow(0.75, hardMod) * (1.0 + 0.06 * mn.pluckForce), 0.30, 7.50);

        // Subtle microscopic strike-position variation (especially lifelike on Glockenspiel & Marimba repeats!)
        const double posJitterScale = (type == MalletType::GlockenspielBrass) ? 0.028
                                    : (type == MalletType::MarimbaSoftYarn || type == MalletType::MarimbaMediumYarn || type == MalletType::MarimbaHardRubber) ? 0.036
                                    : 0.048;
        const double maxR = (type == MalletType::TimpaniFelt || type == MalletType::TaikoBachi || type == MalletType::GongFleece) ? 0.88 : 0.49;
        g.strikeRadius = std::clamp(g.strikeRadius + posShift + posJitterScale * (mn.strikePosition + lrParity), 0.06, maxR);
        g.strikeAngle  = std::clamp(0.32 * mn.plectrumAngle + 0.20 * lrParity, -1.0, 1.0);
        g.velScale     = std::clamp(1.0 + 0.045 * mn.pluckForce + 0.015 * lrParity, 0.85, 1.15);
        g.hardnessBias = std::clamp(0.06 * mn.plectrumAngle + 0.025 * lrParity, -0.18, 0.18);

        lastMallet = g;
        return g;
    }

    // Trigger a physical Conga hand stroke with coupled 4-zone HandContact dynamics.
    CongaStroke triggerCongaStroke(double midiPitch,
                                   double velocity,
                                   ArticulationIntent intent = ArticulationIntent::Default,
                                   bool damperDown = false,
                                   double humanize = 0.0) noexcept {
        const double vel = HandContact::finiteClamp(velocity, 0.05, 1.0, 0.8);
        const double safePitch = HandContact::finiteClamp(midiPitch, 0.0, 127.0, 43.0);
        state.onNoteOn(safePitch, vel, intent, controls);
        drumBodyType = DrumBodyType::Conga;

        const CongaStroke stroke = resolveCongaStroke(intent, vel, damperDown);
        lastCongaStroke = stroke;

        const double h = HandContact::finiteClamp(humanize, 0.0, 1.0, 0.0);
        const double effNoise = (h > 1.0e-5 && controls.movement > 1.0e-5)
            ? (h * controls.movement * state.performerIdentity.motorNoiseScale()
               * (1.35 - 0.70 * controls.precision))
            : 0.0;
        const PluckNoiseOutput mn = (effNoise > 0.0)
            ? motorNoise.step(0.025, effNoise)
            : PluckNoiseOutput{};
        const double lrParity = (effNoise > 0.0)
            ? (((strokeCounter & 1u) ? 1.0 : -1.0) * 0.30 * effNoise)
            : 0.0;
        ++strokeCounter;

        const double posOff = (controls.position - 0.5) * 0.14 + 0.045 * (mn.strikePosition + lrParity);
        const double curvOff = (controls.touch - 0.5) * 0.20 + 0.08 * mn.plectrumAngle;
        const double effVel = std::clamp(vel * (1.0 + 0.05 * mn.pluckForce), 0.05, 1.0);

        handContact.trigger(stroke, effVel, posOff, curvOff);
        return stroke;
    }

    // Advance one sample of HandContact and update continuous phrase state.
    [[nodiscard]] HandContactFrame processHandSample(bool noteActive = true, double rmsFeedback = 0.0) noexcept {
        state.updatePhraseContext(1.0 / sampleRate, noteActive, HandContact::finiteClamp(rmsFeedback, 0.0, 2.0, 0.0));
        return handContact.processSample();
    }

    // Convenience: map CongaStroke to MorphResonator::setMembraneArticulation(int) code (0..3).
    [[nodiscard]] static constexpr int toResonatorArticCode(CongaStroke stroke) noexcept {
        return static_cast<int>(stroke);
    }

    [[nodiscard]] static constexpr int toResonatorDrumType(DrumBodyType type) noexcept {
        return static_cast<int>(type);
    }
};

} // namespace chimera::perf
