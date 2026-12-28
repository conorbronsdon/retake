#pragma once
#include "cubic_delay.hpp"
#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "oversampler.hpp"
#include "zdf_svf.hpp"
#include <array>
#include <cmath>

namespace chimerax::dsp {

// ============================================================================
// Pure-Waveguide True-Stereo 2D XY Morphing Resonator (ZERO Modal Blur!):
//   (0,0) STRING   : 1D Dual-Pickup Dispersive String Waveguide
//   (1,0) TINE     : Coupled Cantilever Bar / Rhodes Tine Waveguide (1.0 / 2.756 / 5.404 / 8.933)
//   (0,1) PLATE    : 4-Line Coupled 2D Householder Chladni Plate Mesh (1.0 / 1.414 / 1.732 / 2.236)
//   (1,1) MEMBRANE : Pitch-Dropping Circular Drumhead Waveguide Mesh (1.0 / 1.594 / 2.136 / 2.296)
// ============================================================================
struct MorphResonator {
    static constexpr int kSurfaceLines = 4;
    static constexpr int kDispStages = 4;
    static constexpr int kMetalModes = 6;
    static constexpr int kPlateModes = 24; // 4-tier reduced-order nonlinear FvK gong/plate modal bank (1x..38.4x!)
    static constexpr int kMembModes  = 16; // 16-mode spatial Bessel circular membrane (1.0x..14.8x!)
    static constexpr int kMembZones  = 4;  // 4 anatomical hand contact zones: 0=Palm, 1=FingerBase, 2=Fingertips, 3=Thumb

    // Exact Euler-Bernoulli Free-Free Steel Bar bending-mode eigenratios (Glockenspiel / Bells / Vibraphone)
    static constexpr std::array<double, kMetalModes> kBarMetalRatios = {
        1.0000, 2.7560, 5.4040, 8.9330, 13.345, 18.640
    };
    static constexpr std::array<double, kMetalModes> kBarMetalWeights = {
        1.00, 0.78, 0.48, 0.24, 0.11, 0.05
    };
    static constexpr std::array<double, kMetalModes> kBarMetalDecayScale = {
        1.00, 0.62, 0.36, 0.20, 0.11, 0.06
    };
    // True Arch-Undercut Free-Free Wooden Bar eigenratios (Concert Marimba 1 : 4 : 10 : 16, ZERO Rhodes pickup harmonics!)
    static constexpr std::array<double, kMetalModes> kMarimbaBarRatios = {
        1.0000, 1.0012, 3.9980, 9.9600, 16.050, 23.400
    };
    static constexpr std::array<double, kMetalModes> kMarimbaBarWeights = {
        1.00, 0.14, 0.85, 2.45, 0.65, 0.18
    };
    static constexpr std::array<double, kMetalModes> kMarimbaDecayScale = {
        1.00, 0.96, 0.49, 0.105, 0.050, 0.030
    };
    // Fully undercut bar: fundamental pair, 4x, 10x, 16x and short torsional response.
    static constexpr std::array<double, kMetalModes> kWoodWeights = {
        1.00, 0.14, 0.56, 2.16, 1.06, 0.79
    };
    static constexpr std::array<double, kMetalModes> kWoodDecayScale = {
        2.50, 1.50, 0.43, 0.140, 0.052, 0.032
    };
    // 24-mode 4-tier Hammered Bronze Chladni Plate / Tibetan Gong eigenratios (Low doublet -> Mid -> Shimmer -> Roar!)
    // Tier 0 (0..5): low bending (with 1.000/1.012 bronze doublet); Tier 1 (6..11): mid plate;
    // Tier 2 (12..17): upper shimmer (reaching >1.5 kHz @ A2); Tier 3 (18..23): high bronze crash/roar (>2 kHz @ A2)
    static constexpr std::array<double, kPlateModes> kPlateMetalRatios = {
        1.0000, 1.0120, 1.4380, 2.1540, 2.6320, 2.7160,
        3.0930, 3.1620, 3.5810, 3.7840, 4.3180, 4.8520,
        5.6300, 6.8700, 8.1800, 10.950, 14.820, 16.750,
        18.900, 21.450, 24.600, 28.300, 32.900, 38.400
    };
    // Very small direct drive on Tier 2/3 so soft strikes stay warm & clear while hard strikes bloom nonlinearly via FvK cascade!
    static constexpr std::array<double, kPlateModes> kPlateMetalWeights = {
        0.63, 0.48, 0.51, 0.76, 0.88, 0.74,
        0.80, 0.68, 0.61, 0.48, 0.43, 0.36,
        0.055, 0.045, 0.035, 0.025, 0.020, 0.016,
        0.012, 0.010, 0.008, 0.007, 0.006, 0.005
    };
    // Coupled 16-mode air-loaded circular kettledrum / Timpani / Taiko / Conga Bessel eigenmodes:
    //   0:(1,1) preferred pitch 1.000 | 1:(2,1) fifth 1.506 | 2:(0,1) axisymmetric kettle 0.855
    //   3:(3,1) octave 1.980          | 4:(4,1) 10th 2.440  | 5:(0,2) axisymmetric kettle 1.832
    //   6..15: (1,2),(5,1),(2,2),(0,3),(6,1),(3,2),(1,3),(4,2),(2,3),(3,3) upper circular membrane overtones!
    static constexpr std::array<double, kMembModes> kMembModalRatios = {
        1.0000, 1.5060, 0.8550, 1.9800, 2.4400, 1.8320,
        2.2900, 2.9100, 3.2400, 3.5100, 3.8200, 4.4600,
        5.2400, 6.1800, 7.3500, 8.8500
    };
    // Thick rawhide Conga head eigenratios (shell air + skin bending stiffness raises upper modes up to 14.8x!)
    static constexpr std::array<double, kMembModes> kCongaModalRatios = {
        1.0000, 1.5800, 0.8250, 2.1400, 2.6500, 1.8900,
        2.8800, 3.4600, 4.1200, 4.8200, 5.5800, 6.5200,
        7.7800, 9.4000, 11.650, 14.800
    };
    static constexpr std::array<double, kMembModes> kMembModalWeights = {
        1.00, 0.68, 0.56, 0.48, 0.40, 0.34,
        0.44, 0.38, 0.40, 0.30, 0.34, 0.36,
        0.34, 0.32, 0.30, 0.28
    };
    static constexpr std::array<int, kMembModes> kMembAzimuthM = {
        1, 2, 0, 3, 4, 0,
        1, 5, 2, 0, 6, 3,
        1, 4, 2, 3
    };
    static constexpr std::array<double, kMembModes> kMembBesselZero = {
        3.83170597, 5.13562230, 2.40482556, 6.38016190, 7.58834243, 5.52007811,
        7.01558667, 8.77148382, 8.41724414, 8.65372791, 9.93610952, 9.76102313,
        10.1734681, 11.0647095, 11.6198412, 13.0152007
    };
    static constexpr std::array<double, kMembModes> kMembBesselPeak = {
        0.581865, 0.486499, 1.000000, 0.434394, 0.399699, 1.000000,
        0.581865, 0.374693, 0.486499, 1.000000, 0.355479, 0.434394,
        0.581865, 0.399699, 0.486499, 0.434394
    };
    // Approximate spatial averaging over each finite contact patch. The
    // fingertip is narrowest, so it retains the most short-wavelength motion.
    static constexpr auto kHandProjection = [] {
        std::array<std::array<double, kMembModes>, kMembZones> weights{};
        constexpr double width[kMembZones] = { 0.24, 0.12, 0.045, 0.12 };
        for (size_t j = 0; j < kMembZones; ++j) {
            for (size_t m = 0; m < kMembModes; ++m) {
                const double ka = width[j] * kMembBesselZero[m];
                weights[j][m] = (j == 2 ? 1.65 : 1.0) / (1.0 + 0.5 * ka * ka);
            }
        }
        return weights;
    }();
    static constexpr std::array<double, kMembModes> kMembDecayScale = {
        1.00, 0.85, 0.42, 0.65, 0.50, 0.36,
        0.54, 0.46, 0.44, 0.34, 0.40, 0.36,
        0.34, 0.30, 0.26, 0.22
    };
    // Tine and tonebar share the fundamental. Slots 2/3 stay silent at
    // the cantilever endpoint so H2/H3 come from pickup motion alone.
    // The first two higher bending modes give the bell and the tip ping.
    static constexpr std::array<double, kMetalModes> kRhodesTineRatios = {
        1.0000, 1.0014, 2.0000, 3.0000, 6.2670, 17.548
    };
    static constexpr std::array<double, kMetalModes> kRhodesTineWeights = {
        0.59, 0.06, 0.0, 0.0, 0.125, 0.135
    };
    static constexpr std::array<double, kMetalModes> kRhodesDecayScale = {
        1.00, 1.08, 0.42, 0.18, 0.084, 0.022
    };

    // Physical period-divider ratios (1 / frequencyRatio) for crisp waveguide tuning:
    // - kMarimbaDiv: Arch-undercut concert marimba (1 : 4 : 10 : 16)
    // - kTineDiv   : Timoshenko steel bar (1 : 2.71 : 5.15 : 8.20)
    static constexpr std::array<double, kSurfaceLines> kStringDiv  = { 1.0,    0.5000, 0.3333, 0.2500 };
    static constexpr std::array<double, kSurfaceLines> kMarimbaDiv = { 1.0,    0.2500, 0.1000, 0.0625 };
    static constexpr std::array<double, kSurfaceLines> kTineDiv    = { 1.0,    0.3690, 0.1942, 0.1220 };
    static constexpr std::array<double, kSurfaceLines> kPlateDiv   = { 1.0,    0.7071, 0.5774, 0.4472 };
    static constexpr std::array<double, kSurfaceLines> kMembDiv    = { 1.0,    0.6274, 0.4682, 0.4355 };

    // Per-line relative drive weights (sharp transient clarity + musical harmonic balance)
    static constexpr std::array<double, kSurfaceLines> kTineWeights  = { 1.00, 0.62, 0.36, 0.22 };
    static constexpr std::array<double, kSurfaceLines> kPlateWeights = { 0.85, 0.92, 0.88, 0.80 };
    static constexpr std::array<double, kSurfaceLines> kMembWeights  = { 1.05, 0.82, 0.58, 0.44 };

    double sampleRate = 48000.0;
    double noteHz = 220.0;

    double strikePitchEnv = 0.0;
    double strikePitchDecay = 0.999;
    double wgEnergyEnv = 0.0;      // Energy-coupled LPF(y^2) for passive nonlinear string tension modulation
    double wgEnergyCoeff = 0.998;
    double tailHoldCoeff = 0.998;  // Zero-crossing-safe activity hold for waveguide tail-keep guards
    double effDampSmooth = 0.25;   // Smoothed key-off damper (~10 ms slew prevents cWgDelay click on noteOff)
    double effDampSlewCoeff = 0.998;
    bool effDampInitialized = false;
    bool wgDelayInit = false;
    double hammerThumpEnv = 0.0;
    double hammerThumpDecay = 0.99;
    ZdfSvf rhodesHammerThumpBp;
    ZdfSvf rhodesHammerClickBp;
    ZdfSvf rhodesAmpLpL, rhodesAmpLpR;

    // --- Engine A: Dual-Polarization Coupled Dispersive String Waveguide (PASP EKS!) ---
    CubicDelayLine wgDelay;       // Vertical polarization (primary soundboard-coupled plane)
    CubicDelayLine wgDelayH;      // Horizontal polarization (parallel plane -> two-stage guitar decay!)
    CubicDelayLine wgPickupDelay; // Post-loop stereo subtractive pickup comb delay line y[n - beta_p * N]
    double wgLossState = 0.0;
    double wgLossStateH = 0.0;
    ZdfSvf wgRadiationHpL, wgRadiationHpR;
    ZdfSvf wgPresMidL, wgPresMidR;     // Acoustic soundboard upper-mid presence (~2.15 kHz)
    ZdfSvf wgPresHiL, wgPresHiR;       // Steel-string bronze shimmer radiation (~4.65 kHz)
    ZdfSvf wgBassTrimLpL, wgBassTrimLpR; // Gentle low-fundamental trim to eliminate bass-heavy electric-bass thud
    // Air, top, back and higher plate modes radiate from a common bridge.
    // These are feed-forward only, outside both delay loops.
    struct SteelBodyMode { double hz, q, gain; };
    static constexpr std::array<SteelBodyMode, 6> steelBody {{
        { 101.0, 10.0, 0.38 }, { 188.0, 14.0, 0.46 }, { 298.0, 11.0, 0.85 },
        { 452.0, 12.0, 0.43 }, { 815.0,  8.0, 0.46 }, { 1550.0, 5.0, 0.37 }
    }};
    std::array<ZdfSvf, steelBody.size()> steelModes;
    DcBlocker wgDcBlocker;
    DcBlocker wgDcBlockerH;

    // Optional Phase 2 string profile & harp free-ring hook (backward-compatible; default inactive)
    struct PluckStringProfile {
        bool active = false;
        double steelAmount = 0.0;  // 0 = nylon/gut, 1 = phosphor-bronze steel
        bool freeRingOut = false;  // true = Concert Harp free ring-out on note-off (no damper)
        bool handDamp = false;     // true = deliberate harpist hand damping
    } stringProfile;

    [[nodiscard]] static inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    void setPluckStringProfile(double steelAmount, bool freeRingOut = false, bool handDamp = false) noexcept {
        stringProfile.active = true;
        stringProfile.steelAmount = finiteClamp(steelAmount, 0.0, 1.0, 0.0);
        stringProfile.freeRingOut = freeRingOut;
        stringProfile.handDamp = handDamp;
        wgCoeffValid = false;
        wgStaticValid = false;
    }

    void clearPluckStringProfile() noexcept {
        stringProfile.active = false;
        wgCoeffValid = false;
        wgStaticValid = false;
    }
    double dispX1 = 0.0, dispY1 = 0.0;
    double dispX2 = 0.0, dispY2 = 0.0;
    double dispX1H = 0.0, dispY1H = 0.0;
    double dispX2H = 0.0, dispY2H = 0.0;
    double wgLastOut = 0.0;

    // Tier-1 #3: Bank-Sujbert / Kirchhoff-Carrier Longitudinal Phantom Partials (2-mode resonator + AA squarer)
    double longAaV = 0.0, longAaH = 0.0;
    double longHpfLp = 0.0;
    std::array<double, 2> longRe{};
    std::array<double, 2> longIm{};
    double cLongAaAlpha = 0.35;
    double cLongHpfAlpha = 0.95;
    double cLongMix = 0.0;
    std::array<double, 2> cLongCos{ 1.0, 1.0 };
    std::array<double, 2> cLongSin{ 0.0, 0.0 };
    std::array<double, 2> cLongRad{ 0.99, 0.99 };
    std::array<double, 2> cLongGain{ 0.0, 0.0 };

    // --- Engine B: 4-Line Coupled 2D Physical Waveguide Surface + Solid-Metal Eigenmodes ---
    std::array<CubicDelayLine, kSurfaceLines> surfDelays{};
    std::array<double, kSurfaceLines> surfLoss{};
    std::array<std::array<double, kDispStages>, kSurfaceLines> surfDispX{};
    std::array<std::array<double, kDispStages>, kSurfaceLines> surfDispY{};
    std::array<double, kSurfaceLines> surfDisp1X{};
    std::array<double, kSurfaceLines> surfDisp1Y{};
    std::array<DcBlocker, kSurfaceLines> surfDc{};
    std::array<AdaaTanh, kSurfaceLines> surfSat{};
    // Explicit Physical Bar Decomposition (eliminates Rhodes pickup/cantilever leakage into acoustic bars!)
    struct BarPhysics {
        bool overrideActive = false;
        double freeFreeWeight = 0.0;        // Free-free bar bending modes (Marimba / Glockenspiel)
        double cantileverWeight = 0.0;      // Clamped-free Rhodes tine + tonebar
        double undercutDepth = 0.0;         // 0 = uniform steel (1:2.756:5.404:8.933), 1 = arch-undercut marimba (1:4:9.7)
        double youngModulus = 1.0;          // Relative E (rosewood ~0.35 vs steel ~1.0)
        double density = 1.0;               // Relative rho
        double internalFriction = 0.5;      // Internal material damping
        double acousticRadiation = 1.0;     // Direct acoustic bar radiation
        double magneticPickup = 0.0;        // 0 for ALL acoustic bars; >0 ONLY for electric Rhodes tine
        double resonatorTubeCoupling = 0.0; // Quarter-wave resonator tube below marimba bar
        double pickupDistance = 0.44;       // Rhodes dipole pickup gap distance d
        double pickupVertOffset = 0.24;     // Rhodes pickup vertical asymmetry offset x_0
    } barPhysics;

    void setBarPhysics(const BarPhysics& bp) noexcept {
        barPhysics.overrideActive        = true;
        barPhysics.freeFreeWeight        = finiteClamp(bp.freeFreeWeight, 0.0, 1.0, 0.0);
        barPhysics.cantileverWeight      = finiteClamp(bp.cantileverWeight, 0.0, 1.0, 0.0);
        barPhysics.undercutDepth         = finiteClamp(bp.undercutDepth, 0.0, 1.0, 0.0);
        barPhysics.youngModulus          = finiteClamp(bp.youngModulus, 0.05, 10.0, 1.0);
        barPhysics.density               = finiteClamp(bp.density, 0.05, 10.0, 1.0);
        barPhysics.internalFriction      = finiteClamp(bp.internalFriction, 0.0, 2.0, 0.5);
        barPhysics.acousticRadiation     = finiteClamp(bp.acousticRadiation, 0.0, 2.0, 1.0);
        barPhysics.magneticPickup        = finiteClamp(bp.magneticPickup, 0.0, 1.0, 0.0);
        barPhysics.resonatorTubeCoupling = finiteClamp(bp.resonatorTubeCoupling, 0.0, 1.0, 0.0);
        barPhysics.pickupDistance        = finiteClamp(bp.pickupDistance, 0.20, 1.20, 0.44);
        barPhysics.pickupVertOffset      = finiteClamp(bp.pickupVertOffset, 0.02, 0.65, 0.24);
        surfCoeffValid = false;
        surfStaticValid = false;
    }

    void clearBarPhysics() noexcept {
        barPhysics.overrideActive = false;
        surfCoeffValid = false;
        surfStaticValid = false;
    }

    // Explicit Membrane / Conga Articulation State (-1 = auto from velocity/pluckPos, 0=Bass, 1=Open, 2=Muted, 3=Slap)
    int membArticOverride = -1;
    int membDrumTypeOverride = -1; // -1=Auto (Timpani vs Conga), 0=Timpani, 1=Taiko (dual-head), 2=Conga
    double membCongaOverride = -1.0; // <0 = auto from ex.membraneDropSt, 0..1 explicit Phase 2 Timpani<->Conga family
    double lastStrikeVel = 0.8;
    double strikePosMicroOff = 0.0; // Subtle per-strike position micro-offset (0 when humanize=0!)
    bool plateNlCouplingEnabled = true; // Explicit toggle for Gong FvK 3-condition equal-initial-energy test

    // Optional external audio-rate 4-zone HandContact drive (from PercussionPerformer::HandContact)
    bool extHandContactActive = false;
    std::array<double, kMembZones> extZoneForce{};
    std::array<double, kMembZones> extZoneDamp{};
    std::array<double, kMembZones> extZoneRadius{ 0.16, 0.52, 0.80, 0.60 };
    std::array<double, kMembZones> extZoneAngle{ 0.0, 0.26, 0.54, -0.78 };
    double extSkinCrackDrive = 0.0;
    bool extZonePhiValid = false;

    void setMembraneArticulation(int articMode) noexcept {
        membArticOverride = std::clamp(articMode, -1, 3);
        surfCoeffValid = false;
    }

    void setMembraneDrumType(int drumType) noexcept {
        membDrumTypeOverride = std::clamp(drumType, -1, 2);
        surfCoeffValid = false;
        surfStaticValid = false;
    }

    void setMembraneFamily(double congaAmt) noexcept {
        membCongaOverride = std::isfinite(congaAmt) ? std::clamp(congaAmt, 0.0, 1.0) : 0.0;
        surfCoeffValid = false;
        surfStaticValid = false;
    }

    void clearMembraneFamily() noexcept {
        membCongaOverride = -1.0;
        surfCoeffValid = false;
        surfStaticValid = false;
    }

    void setStrikePositionMicroOffset(double offset) noexcept {
        strikePosMicroOff = std::isfinite(offset) ? std::clamp(offset, -0.15, 0.15) : 0.0;
        surfCoeffValid = false;
    }

    void setPlateNonlinearCoupling(bool enabled) noexcept {
        plateNlCouplingEnabled = enabled;
    }

    void setExternalHandContact(const double zoneForce[kMembZones],
                                const double zoneDamp[kMembZones],
                                const double zoneRadius[kMembZones],
                                const double zoneAngle[kMembZones],
                                double skinCrackDrive = 0.0) noexcept {
        if (!zoneForce || !zoneDamp || !zoneRadius || !zoneAngle) return;
        extHandContactActive = true;
        bool geomChanged = !extZonePhiValid;
        for (int j = 0; j < kMembZones; ++j) {
            const size_t ji = static_cast<size_t>(j);
            extZoneForce[ji] = std::isfinite(zoneForce[j]) ? std::clamp(zoneForce[j], 0.0, 20.0) : 0.0;
            extZoneDamp[ji]  = std::isfinite(zoneDamp[j])  ? std::clamp(zoneDamp[j],  0.0, 1000.0) : 0.0;
            const double r = std::isfinite(zoneRadius[j]) ? std::clamp(zoneRadius[j], 0.02, 0.95) : extZoneRadius[ji];
            const double a = std::isfinite(zoneAngle[j])  ? std::clamp(zoneAngle[j], -kTwoPi, kTwoPi) : extZoneAngle[ji];
            if (std::abs(r - extZoneRadius[ji]) > 1.0e-5 || std::abs(a - extZoneAngle[ji]) > 1.0e-5) {
                extZoneRadius[ji] = r;
                extZoneAngle[ji]  = a;
                geomChanged = true;
            }
        }
        extSkinCrackDrive = std::isfinite(skinCrackDrive) ? std::clamp(skinCrackDrive, 0.0, 20.0) : 0.0;
        if (geomChanged) {
            extZonePhiValid = false;
            surfCoeffValid = false;
        }
    }

    void clearExternalHandContact() noexcept {
        extHandContactActive = false;
        extZonePhiValid = false;
        extZoneForce.fill(0.0);
        extZoneDamp.fill(0.0);
        extSkinCrackDrive = 0.0;
        surfCoeffValid = false;
    }

    // Quarter-wave Marimba Resonator Tube & Rhodes Tonebar coupling (strictly passive orthogonal Cayley!)
    double tubeRe = 0.0, tubeIm = 0.0;
    double cTubeCos = 1.0, cTubeSin = 0.0, cTubeRad = 0.99, cTubeCoup = 0.0, cTubeHc = 0.0;
    double cRhodesTonebarHc = 0.0;
    ZdfSvf marimbaWoodBp, marimbaShearBp;
    double cWoodBlend = 0.0, cBarFundRad = 1.0, cTubeRadGain = 0.58;

    void resetWoodImpact() noexcept {
        marimbaWoodBp.reset();
        marimbaShearBp.reset();
    }
    double cBarFreeFree = 0.0, cBarUndercut = 0.0, cBarMagPickup = 0.0, cBarAcousticRad = 1.0;
    double cBarPickupDist = 0.42, cBarPickupOffset = 0.34;
    double cMembTensK = 0.0;
    double cMembCongaAmt = 0.0;
    int cMembDrumType = 0; // 0=Timpani, 1=Taiko, 2=Conga
    bool cMembIsConga = false;

    // Built-in 4-zone spatial Bessel shapes & exact rank-1 matrix exponential hand damping state
    std::array<std::array<double, kMembModes>, kMembZones> cMembZonePhi{};
    std::array<double, kMembZones> cMembZoneNorm2{};
    std::array<double, kMembZones> cMembBuiltInDamp{};
    double membStrikeElapsedSec = 10.0;
    double membBuiltInHoldSec = 0.0;
    double cMembSkinCrackGain = 0.0;
    double cMembImpactGain = 0.0;
    double cMembHiExGain = 0.0;
    double membDriveLp = 0.0;
    double skinScatter = 0.0;
    double cMembDriveLpAlpha = 0.95;
    double taikoRearRe = 0.0, taikoRearIm = 0.0;
    double cTaikoRearCos = 1.0, cTaikoRearSin = 0.0, cTaikoRearRad = 0.99, cTaikoRearHc = 0.0;
    ZdfSvf membSkinCrackBp;
    ZdfSvf membImpactBp;
    // Broad air and wall resonances radiate in parallel with the head.
    // These have no return path into the contact or kettle energy state.
    ZdfSvf drumAir, drumWall;
    struct DrumRadiation {
        double air, wall, roughness, impact, gain;
    };
    DrumRadiation drumRad{};
    double skinDecay = 0.0;
    // Interpolate an independent contact texture in physical time. Oversampling
    // must not change which fibres the hand encounters on the way down.
    XorShift64 skinRng;
    double skinPhase = 0.0, skinPrev = 0.0, skinNext = 0.0;

    // Uneven head tension splits the two orientations of each diametrical
    // mode. Track the quiet partner of the three most audible pairs.
    struct HeadPartner {
        double re = 0.0, im = 0.0;
        double c = 0.0, s = 0.0;
    };
    std::array<HeadPartner, 3> headPartners{};

    void resetDrumRadiation() noexcept {
        drumAir.reset();
        drumWall.reset();
        headPartners = {};
        skinRng.seed(0);
        skinPhase = skinPrev = skinNext = 0.0;
        membDriveLp = skinScatter = 0.0;
    }

    // Selective 2x anti-aliased Rhodes nonlinear dipole pickup (active when sampleRate < 88200 Hz)
    AdaaTanh rhodesSatL, rhodesSatR;
    HalfBandDecimator2x rhodesDecimL, rhodesDecimR;
    std::array<double, kMetalModes> cMetalHalfCos{ 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
    std::array<double, kMetalModes> cMetalHalfSin{};
    std::array<double, kPlateModes> cPlateOmega{};
    std::array<double, kMembModes>  cMembOmega{};

    // Active-branch state trackers (clear frozen inactive modal banks / H-pol / tube cleanly once on disable!)
    bool prevWgRun = false;
    bool prevDualPolActive = false;
    bool prevLongActive = false;
    bool prevSurfRun = false;
    bool prevTineActive = false;
    bool prevTubeActive = false;
    bool prevRhodesActive = false;
    bool prevPlateActive = false;
    bool prevMembActive = false;

    // Independent damped metallic eigenmode banks -> 100% smooth click-free TINE <-> PLATE morphing!
    std::array<double, kMetalModes> metalRe{};  // Tine / Bar bank (Rhodes Cantilever / Marimba Undercut / Steel Glockenspiel)
    std::array<double, kMetalModes> metalIm{};
    std::array<double, kPlateModes> plateRe{};  // 24-Mode 4-Tier Nonlinear Bronze Chladni Plate / Gong bank
    std::array<double, kPlateModes> plateIm{};
    std::array<double, kMembModes>  membRe{};   // Coupled 6-mode Air-Loaded Bessel Kettledrum / Timpani / Conga bank
    std::array<double, kMembModes>  membIm{};
    double kettlePressure = 0.0;                // Tier-2 #3: Lumped timpani kettle air cavity pressure p_k
    double cKettleVentAlpha = 0.999;
    double cKettleW01 = 0.01;
    ZdfSvf plateShimmerHp;
    ZdfSvf surfRadHpL, surfRadHpR;
    ZdfSvf surfTiltHpL, surfTiltHpR;
    ZdfSvf resMidEqL, resMidEqR;
    double surfLastOut = 0.0;

    // Sympathetic coupling bridge filter & independent saturators
    ZdfSvf bridgeHpFilter;
    AdaaTanh sympSat;
    AdaaTanh bridgeSat;
    AdaaTanh pickupSatL, pickupSatR;

    double lastResVel = 0.0;

    // Block-invariant coefficient cache (expensive filter/transcendental updates at 8-sample cadence;
    // delay lengths updated smoothly every sample to eliminate vibrato/glide zippering!)
    int coeffCountdown = 0;
    double cWgDelay = 100.0, cWgDelayH = 100.1;
    double cWgApC = 0.0, cWgApPhaseDelay = 0.0, cWgApPhaseDelayH = 0.0;
    bool cWgUseDisp = true;
    double cWgLossAlpha = 0.5, cWgLpPhaseDelay = 0.0, cWgGain = 0.99;
    double cWgLossAlphaH = 0.5, cWgLpPhaseDelayH = 0.0, cWgGainH = 0.992;
    double cPolR11 = 0.99, cPolR22 = 0.992, cPolR12 = 0.0, cPolDetRatio = 1.0;
    bool cDualPolActive = false;
    std::array<double, kSurfaceLines> cSurfPeriodScale{ 1.0, 0.7071, 0.5774, 0.4472 };
    std::array<double, kSurfaceLines> cSurfDelay1{ 100.0, 70.0, 55.0, 44.0 };
    std::array<double, kSurfaceLines> cSurfDelayN{ 100.0, 70.0, 55.0, 44.0 };
    std::array<double, kSurfaceLines> cSurfApC1{ 0.0, 0.0, 0.0, 0.0 };
    std::array<double, kSurfaceLines> cSurfApCN{ 0.0, 0.0, 0.0, 0.0 };
    std::array<double, kSurfaceLines> cSurfApPd1{ 0.0, 0.0, 0.0, 0.0 };
    std::array<double, kSurfaceLines> cSurfApPdN{ 0.0, 0.0, 0.0, 0.0 };
    std::array<double, kSurfaceLines> cSurfLpPd{ 0.0, 0.0, 0.0, 0.0 };
    std::array<double, kSurfaceLines> cSurfDispBlend{ 0.0, 0.0, 0.0, 0.0 };
    std::array<bool,   kSurfaceLines> cSurfUseDisp1{ false, false, false, false };
    std::array<double, kSurfaceLines> cSurfAlpha{ 0.5, 0.5, 0.5, 0.5 };
    std::array<double, kSurfaceLines> cSurfGain{ 0.99, 0.98, 0.97, 0.96 };
    std::array<double, kSurfaceLines> cSurfWeight{ 1.0, 0.8, 0.6, 0.5 };
    std::array<double, kMetalModes> cMetalCos{ 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
    std::array<double, kMetalModes> cMetalSin{ 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
    std::array<double, kMetalModes> cMetalRad{ 0.99, 0.99, 0.99, 0.99, 0.99, 0.99 };
    std::array<double, kMetalModes> cMetalGain{ 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
    std::array<double, kMetalModes> cMetalInvRatio{ 1.0, 1.0, 0.5, 0.33, 0.16, 0.06 };
    std::array<double, kPlateModes> cPlateCos{};
    std::array<double, kPlateModes> cPlateSin{};
    std::array<double, kPlateModes> cPlateRad{};
    std::array<double, kPlateModes> cPlateGain{};
    std::array<double, kMembModes>  cMembCos{};
    std::array<double, kMembModes>  cMembSin{};
    std::array<double, kMembModes>  cMembRad{};
    std::array<double, kMembModes>  cMembGain{};
    std::array<double, kMembModes>  cMembStrikeW{};
    double cMembModalMix = 0.0;
    double cMetalBarMix = 0.0;
    double cPlateNlMix = 0.0;
    double cRhodesTineMix = 0.0;
    double cTineBarBlend = 0.0; // 0 = Rhodes Cantilever, 1 = Free-Free Steel Bar (smooth morph!)
    int cDispStageCount = 1;
    double cSurfCos = 1.0, cSurfSin = 0.0;
    double cPickupDrive = 1.0, cPickupNorm = 1.0;
    double cResMidGain = 1.0;
    double cSrScale = 1.0;
    double cBowNoiseSrNorm = 1.0;
    double cMuteRad = 0.90;

    // Bit-exact value-change caches (invalidated in reset() & setOperatingRate())
    double cachedMembDropSt = -1.0;
    double cachedDropRatio = 0.0;
    double cachedBarkDrive = -1.0;
    double cachedBarkBiasOffset = 0.0;
    double cachedBarkNorm = 1.0;

    bool commonCoeffValid = false;
    double cKeyMembDropDecayMs = 0.0;
    double cKeySympHpfHz = 0.0;
    double cKeyResEqMidHz = 0.0;
    double cKeyResEqMidDb = 0.0;

    bool wgCoeffValid = false;
    double wKeyActiveHz = 0.0;
    double wKeyEffDamp = 0.0;
    double wKeyStiffness = 0.0;
    double wKeyModalDecaySlope = 0.0;
    double wKeyBridgeHpfHz = 0.0;
    double wKeyPolDetuneCt = 0.0;
    double wKeyPolCoupling = 0.0;
    double wKeyPolDampRatio = 0.0;
    double wKeyCommMix = 0.0;
    double wKeyPluckPos = 0.0;
    double wKeyPluckComb = 0.0;
    double wKeyPickSnap = 0.0;
    // Pitch-independent WG sub-cache (constant during vibrato/glide)
    bool wgStaticValid = false;
    double wStaticEffDamp = 0.0;
    double wStaticStiffness = 0.0;
    double wStaticSlope = 0.0;
    double wStaticPolDet = 0.0;
    double wStaticPolCoup = 0.0;
    double wStaticPolDamp = 0.0;
    double wStaticCommMix = 0.0;
    double wStaticPluckPos = 0.0;
    double wStaticPluckComb = 0.0;
    double wStaticPickSnap = 0.0;
    double cWgRt60Unit = 10.5;
    double cWgHfFactor = 0.5;
    double cWgTargetB = 0.0;
    double cWgRt60UnitH = 10.5;
    double cWgHfFactorH = 0.5;
    double cWgSteelChar = 0.0;
    double cWgSteelGuitar = 0.0;
    bool steelGuitarVoice = false;
    double cWgNylonChar = 0.0;
    double cWgNylonGuitar = 0.0;
    double cWgHarpChar = 0.0;
    double cWgCommAcoustic = 0.0;
    double cWgBassTrimAmt = 0.0;
    double cWgPresMidGain = 0.0;
    double cWgPresHiGain = 0.0;
    double cPolCp2 = 1.0, cPolSp2 = 0.0, cPolCpsp = 0.0;
    double cachedWgHpHz = -1.0;

    bool surfCoeffValid = false;
    double sKeyActiveHz = 0.0;
    double sKeyEffDamp = 0.0;
    double sKeyStiffness = 0.0;
    double sKeyResX = 0.0;
    double sKeyResY = 0.0;
    double sKeyModalDecaySlope = 0.0;
    double sKeyBridgeHpfHz = 0.0;
    double sKeyBarMetalMix = 0.0;
    double sKeyPickupDriveScale = 0.0;
    double sKeyPluckPos = 0.0;
    double sKeyPlateStrikeEnv = 0.0;
    double sKeyMembDropSt = -1.0;
    int sKeyPlateDispStages = 0;
    // Pitch-independent Surface sub-cache (constant during vibrato/glide)
    bool surfStaticValid = false;
    double sStaticEffDamp = 0.0;
    double sStaticStiffness = 0.0;
    double sStaticResX = 0.0;
    double sStaticResY = 0.0;
    double sStaticMembDropSt = -1.0;
    double sStaticSlope = 0.0;
    double sStaticBridgeHpf = 0.0;
    double sStaticBarMetalMix = 0.0;
    double sStaticPickupDrive = 0.0;
    int sStaticDispStages = 0;
    double cSurfBaseRt60Unit = 6.5;
    double cRhBaseRt60Unit = 8.8;
    double cSurfB = 0.0;
    double cSmoothPlateDisp = 0.0;
    std::array<double, kSurfaceLines> cSurfLineSlope{ 1.0, 1.0, 1.0, 1.0 };
    std::array<double, kSurfaceLines> cSurfLineHarmMult{ 10.0, 10.0, 10.0, 10.0 };
    double cachedMembPluckPos = -1.0;
    int cachedMembDrumType = -1;
    std::array<double, kMembModes> cMembBesselNorm{};

    struct StereoOut {
        double left;
        double right;
        double wgEnergy;
        double modalEnergy; // Carries 2D Surface energy for telemetry/patchbay
    };

    // Portable exact cylindrical Bessel function J_m(x) for m in [0..6], x in [0..14] (macOS libc++ safe)
    [[nodiscard]] static inline double besselJ(int m, double x) noexcept {
        const double halfX = 0.5 * x;
        const double negHalfX2 = -(halfX * halfX);
        double term = 1.0;
        for (int i = 1; i <= m; ++i) {
            term *= halfX / static_cast<double>(i);
        }
        double sum = term;
        for (int k = 1; k <= 42; ++k) {
            term *= negHalfX2 / (static_cast<double>(k) * static_cast<double>(m + k));
            sum += term;
            if (std::abs(term) < 1.0e-15 * std::max(1.0, std::abs(sum))) break;
        }
        return sum;
    }

    // Strictly linear (0.0 dB loss!) for all musical waveguide amplitudes |x| <= 1.2;
    // C1 smooth safety ceiling only if extreme feedback exceeds 1.2 (asymptote 2.2); NaN/Inf safe!
    [[nodiscard]] static inline double loopSafeClamp(double x) noexcept {
        if (!std::isfinite(x)) return 0.0;
        constexpr double kKnee = 1.2;
        constexpr double kHead = 1.0;
        const double ax = std::abs(x);
        if (ax <= kKnee) return x;
        const double over = (ax - kKnee) / kHead;
        const double y = kKnee + kHead * (over / (1.0 + over));
        return (x >= 0.0) ? y : -y;
    }

    // Exact phase delay (in samples) of 1st-order allpass H(z) = (c + z^-1) / (1 + c * z^-1)
    // at normalized angular frequency w in (0, pi). For sharp Euler-Bernoulli dispersion, c = -a <= 0.
    [[nodiscard]] static inline double allpassPhaseDelaySamples(double c, double w) noexcept {
        if (w < 1.0e-6) {
            return (1.0 - c) / std::max(1.0e-6, 1.0 + c);
        }
        const double sw2 = std::sin(0.5 * w);
        const double num = (1.0 - c * c) * std::sin(w);
        const double den = (1.0 + c) * (1.0 + c) - (1.0 + c * c) * (2.0 * sw2 * sw2);
        const double phi = std::atan2(num, den);
        const double posPhi = (phi < 0.0) ? (phi + kTwoPi) : phi;
        return posPhi / w;
    }

    // Solve SR-invariant 1st-order allpass positive real pole a in [0, 1) (c = -a <= 0)
    // for N cascaded stages targeting physical inharmonicity B > 0 at (f0, sr) (PASP Ch. 6).
    // Matches the exact w^3 phase-delay curvature y^3 - y = (3*B / (2*N*pi^2)) * (sr/f0)^3, y = (1+a)/(1-a).
    // Both stage DC phase-delay and pole bounds scale with sample rate so dispersion B stays OS-invariant.
    [[nodiscard]] static inline double solveDispersionPoleA(double B, double f0, double sr,
                                                            int numStages, double maxTotalDelaySamples) noexcept {
        if (B <= 1.0e-10 || numStages <= 0 || f0 <= 1.0 || sr <= 1.0) return 0.0;
        constexpr double kMaxStageDelaySec = 0.0025; // 2.5 ms/stage rate-invariant DC phase-delay cap
        const double maxStageY = std::max(1.0, kMaxStageDelaySec * sr);
        const double maxY = std::clamp(maxTotalDelaySamples / static_cast<double>(numStages), 1.0, maxStageY);
        if (maxY <= 1.0001) return 0.0;
        const double period = sr / f0;
        const double D = (3.0 * B / (2.0 * static_cast<double>(numStages) * kPi * kPi)) * (period * period * period);
        if (D <= 1.0e-12) return 0.0;
        double y = (D > 0.5) ? std::cbrt(D + 1.0) : (1.0 + 0.5 * D);
        for (int iter = 0; iter < 4; ++iter) {
            const double f  = y * y * y - y - D;
            const double df = 3.0 * y * y - 1.0;
            y -= f / std::max(1.0, df);
        }
        y = std::clamp(y, 1.0, maxY);
        return std::clamp((y - 1.0) / (y + 1.0), 0.0, 0.9999);
    }

    // Exact magnitude |H_lag3(e^jw, t)| of 3rd-order Lagrange fractional delay at normalized w, frac t in [0,1].
    // Strictly <= 1.0 everywhere; compensating it in loop filter ID keeps high-register (C8) RT60 SR-invariant!
    [[nodiscard]] static inline double lagrange3Mag(double w, double t) noexcept {
        constexpr double kOneSixth = 1.0 / 6.0;
        const double tm1 = t - 1.0, tm2 = t - 2.0, tp1 = t + 1.0;
        const double hm1 = -kOneSixth * t * tm1 * tm2;
        const double h0  =  0.5 * tp1 * tm1 * tm2;
        const double h1  = -0.5 * t * tp1 * tm2;
        const double h2  =  kOneSixth * t * tp1 * tm1;
        const double cw = std::cos(w), sw = std::sin(w);
        const double c2w = 2.0 * cw * cw - 1.0, s2w = 2.0 * sw * cw;
        const double re = (hm1 + h1) * cw + h0 + h2 * c2w;
        const double im = (hm1 - h1) * sw - h2 * s2w;
        return std::clamp(std::hypot(re, im), 0.5, 1.0);
    }

    // Exact PASP §6.11 discrete 1-pole loop filter identification:
    // H(z) = g * (1 - alpha) / (1 - alpha * z^-1), strictly passive (g <= gMax < 1, 0 <= alpha < 0.98).
    // Solves alpha directly from discrete |H(e^jw1)|/|H(e^jw0)| and enforces a passivity cap on alpha so
    // fundamental RT60 never collapses in high registers (C8) across 48k/96k/192k!
    static inline void solveDiscreteOnePoleLoop(double activeHz, double sr,
                                                double rt60F0, double rt60Hi,
                                                double gMax,
                                                double& outAlpha, double& outGain,
                                                double& outPhaseDelay,
                                                double interpMagF0 = 1.0) noexcept {
        const double safeF0 = std::max(activeHz, 20.0);
        const double rawG0 = std::pow(10.0, -3.0 / (std::max(rt60F0, 0.015) * safeF0));
        const double G0 = std::clamp(rawG0 / std::clamp(interpMagF0, 0.5, 1.0), 0.15, gMax);
        double fRef = std::clamp(std::max(3000.0, safeF0 * 2.0), 1800.0, 0.44 * sr);
        if (fRef <= safeF0 * 1.05) {
            fRef = std::min(0.46 * sr, safeF0 * 1.25);
        }
        const double G1 = std::clamp(std::pow(10.0, -3.0 / (std::max(rt60Hi, 0.012) * safeF0)), 0.05, G0 * 0.9998);
        const double M = std::clamp(G1 / std::max(G0, 0.10), 0.15, 0.9995);
        const double w0 = kTwoPi * safeF0 / sr;
        const double w1 = kTwoPi * fRef / sr;
        const double c0 = std::cos(w0);
        const double c1 = std::cos(w1);
        const double M2 = M * M;

        double alpha = 0.0;
        const double minM2 = (1.0 - c0) / std::max(1.0e-12, 1.0 - c1);
        if (M2 <= minM2 * 1.001) {
            alpha = 0.98;
        } else {
            const double B = (c0 - M2 * c1) / std::max(1.0e-12, 1.0 - M2);
            alpha = (B > 1.0) ? (1.0 / (B + std::sqrt(std::max(0.0, B * B - 1.0)))) : 0.98;
            alpha = std::clamp(alpha, 0.0, 0.98);
        }

        // Enforce |H_lp(e^jw0)| >= G0 / gMax so g = G0 / |H_lp(e^jw0)| never clips at gMax!
        const double mMin = G0 / gMax;
        if (mMin < 0.999999) {
            const double m2 = mMin * mMin;
            const double Bmax = (1.0 - m2 * c0) / std::max(1.0e-12, 1.0 - m2);
            const double alphaMax = (Bmax > 1.0) ? (1.0 / (Bmax + std::sqrt(std::max(0.0, Bmax * Bmax - 1.0)))) : 0.0;
            alpha = std::min(alpha, std::max(0.0, alphaMax));
        } else {
            alpha = 0.0;
        }

        const double magF0 = (1.0 - alpha) / std::sqrt(std::max(1.0e-12, 1.0 - 2.0 * alpha * c0 + alpha * alpha));
        outAlpha = alpha;
        outGain = std::clamp(G0 / std::max(magF0, 1.0e-6), 0.15, gMax);
        outPhaseDelay = (alpha > 1.0e-6)
            ? (std::atan2(alpha * std::sin(w0), 1.0 - alpha * c0) / std::max(w0, 1.0e-7))
            : 0.0;
    }

    void prepare(double maxSr) {
        sampleRate = finiteClamp(maxSr, 8000.0, 768000.0, 48000.0);
        const uint32_t maxWgSamples = static_cast<uint32_t>(std::ceil(sampleRate / 20.0)) + 32u;
        wgDelay.prepare(maxWgSamples);
        wgDelayH.prepare(maxWgSamples);
        wgPickupDelay.prepare(maxWgSamples / 2u + 32u);
        wgDcBlocker.prepare(sampleRate, 3.0);
        wgDcBlockerH.prepare(sampleRate, 3.0);
        for (int i = 0; i < kSurfaceLines; ++i) {
            const size_t idx = static_cast<size_t>(i);
            surfDelays[idx].prepare(maxWgSamples);
            surfDc[idx].prepare(sampleRate, 3.5);
        }
        setOperatingRate(sampleRate);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = finiteClamp(sr, 8000.0, 768000.0, 48000.0);
        wgDcBlocker.poleR = std::exp(-kTwoPi * 3.0 / sampleRate);
        wgDcBlockerH.poleR = wgDcBlocker.poleR;
        const double sDcR = std::exp(-kTwoPi * 3.5 / sampleRate);
        for (auto& dc : surfDc) dc.poleR = sDcR;

        strikePitchDecay = std::exp(-1.0 / (0.024 * sampleRate));
        wgEnergyCoeff    = std::exp(-1.0 / (0.008 * sampleRate));
        tailHoldCoeff    = std::exp(-1.0 / (0.012 * sampleRate));
        effDampSlewCoeff = std::exp(-1.0 / (0.010 * sampleRate));
        hammerThumpDecay = std::exp(-1.0 / (0.0085 * sampleRate));
        cKettleVentAlpha = std::exp(-1.0 / (0.045 * sampleRate));
        cLongAaAlpha     = std::exp(-kTwoPi * std::min(0.20 * sampleRate, 8500.0) / sampleRate);
        cSrScale         = 48000.0 / sampleRate;
        cBowNoiseSrNorm  = std::sqrt(sampleRate / 48000.0);
        cMuteRad         = std::exp(-6.907755278982137 / (0.002 * sampleRate));
        commonCoeffValid = false;
        wgCoeffValid     = false;
        wgStaticValid    = false;
        cachedWgHpHz     = -1.0;
        surfCoeffValid   = false;
        surfStaticValid  = false;
        coeffCountdown   = 0;
        rhodesHammerThumpBp.setParams(310.0, 2.2, sampleRate);
        rhodesHammerClickBp.setParams(2950.0, 1.9, sampleRate);
        rhodesAmpLpL.setParams(4600.0, 0.68, sampleRate);
        rhodesAmpLpR.setParams(4600.0, 0.68, sampleRate);
        bridgeHpFilter.setParams(380.0, 0.707, sampleRate);
        wgRadiationHpL.setParams(150.0, 0.707, sampleRate);
        wgRadiationHpR.setParams(150.0, 0.707, sampleRate);
        wgPresMidL.setParams(2050.0, 0.80, sampleRate);
        wgPresMidR.copyCoeffsFrom(wgPresMidL);
        wgPresHiL.setParams(3650.0, 0.90, sampleRate);
        wgPresHiR.copyCoeffsFrom(wgPresHiL);
        wgBassTrimLpL.setParams(220.0, 0.707, sampleRate);
        wgBassTrimLpR.copyCoeffsFrom(wgBassTrimLpL);
        for (size_t i = 0; i < steelModes.size(); ++i)
            steelModes[i].setParams(steelBody[i].hz, steelBody[i].q, sampleRate);
        surfRadHpL.setParams(130.0, 0.707, sampleRate);
        surfRadHpR.setParams(130.0, 0.707, sampleRate);
        surfTiltHpL.setParams(1100.0, 0.707, sampleRate);
        surfTiltHpR.setParams(1100.0, 0.707, sampleRate);
        plateShimmerHp.setParams(1450.0, 0.707, sampleRate);
        marimbaWoodBp.setParams(1680.0, 1.35, sampleRate);
        membSkinCrackBp.setParams(2450.0, 0.85, sampleRate);
        membImpactBp.setParams(680.0, 0.75, sampleRate);
        cMembDriveLpAlpha = std::exp(-kTwoPi * 380.0 / sampleRate);
    }

    void reset() noexcept {
        wgDelay.reset();
        wgDelayH.reset();
        wgPickupDelay.reset();
        wgLossState = 0.0;
        wgLossStateH = 0.0;
        wgRadiationHpL.reset();
        wgRadiationHpR.reset();
        wgPresMidL.reset();
        wgPresMidR.reset();
        wgPresHiL.reset();
        wgPresHiR.reset();
        wgBassTrimLpL.reset();
        wgBassTrimLpR.reset();
        for (auto& mode : steelModes) mode.reset();
        steelGuitarVoice = false;
        cWgSteelGuitar = 0.0;
        wgDcBlocker.reset();
        wgDcBlockerH.reset();
        dispX1 = dispY1 = dispX2 = dispY2 = 0.0;
        dispX1H = dispY1H = dispX2H = dispY2H = 0.0;
        wgLastOut = 0.0;
        wgEnergyEnv = 0.0;
        longAaV = longAaH = 0.0;
        longHpfLp = 0.0;
        longRe.fill(0.0);
        longIm.fill(0.0);
        effDampSmooth = 0.0;
        effDampInitialized = false;
        wgDelayInit = false;

        for (int i = 0; i < kSurfaceLines; ++i) {
            const size_t idx = static_cast<size_t>(i);
            surfDelays[idx].reset();
            surfLoss[idx] = 0.0;
            surfDispX[idx].fill(0.0);
            surfDispY[idx].fill(0.0);
            surfDisp1X[idx] = 0.0;
            surfDisp1Y[idx] = 0.0;
            surfDc[idx].reset();
            surfSat[idx].reset();
        }
        metalRe.fill(0.0);
        metalIm.fill(0.0);
        tubeRe = tubeIm = 0.0;
        plateRe.fill(0.0);
        plateIm.fill(0.0);
        cPlateCos.fill(1.0);
        cPlateSin.fill(0.0);
        cPlateRad.fill(0.99);
        cPlateGain.fill(0.0);
        membRe.fill(0.0);
        membIm.fill(0.0);
        cMembCos.fill(1.0);
        cMembSin.fill(0.0);
        cMembRad.fill(0.99);
        cMembGain.fill(0.0);
        cMembStrikeW.fill(0.0);
        for (int z = 0; z < kMembZones; ++z) cMembZonePhi[static_cast<size_t>(z)].fill(0.0);
        cMembZoneNorm2.fill(0.0);
        cMembBuiltInDamp.fill(0.0);
        extZoneForce.fill(0.0);
        extZoneDamp.fill(0.0);
        extSkinCrackDrive = 0.0;
        extHandContactActive = false;
        extZonePhiValid = false;
        membStrikeElapsedSec = 10.0;
        membBuiltInHoldSec = 0.0;
        cMembSkinCrackGain = 0.0;
        cMembImpactGain = 0.0;
        cMembHiExGain = 0.0;
        resetDrumRadiation();
        taikoRearRe = taikoRearIm = 0.0;
        cTaikoRearCos = 1.0; cTaikoRearSin = 0.0; cTaikoRearRad = 0.99; cTaikoRearHc = 0.0;
        cRhodesTonebarHc = 0.0;
        kettlePressure = 0.0;
        lastStrikeVel = 0.8;
        strikePosMicroOff = 0.0;
        resetWoodImpact();
        membSkinCrackBp.reset();
        membImpactBp.reset();
        plateShimmerHp.reset();
        surfRadHpL.reset();
        surfRadHpR.reset();
        surfTiltHpL.reset();
        surfTiltHpR.reset();
        resMidEqL.reset();
        resMidEqR.reset();
        surfLastOut = 0.0;

        bridgeHpFilter.reset();
        sympSat.reset();
        bridgeSat.reset();
        pickupSatL.reset();
        pickupSatR.reset();
        lastResVel = 0.0;
        strikePitchEnv = 0.0;
        hammerThumpEnv = 0.0;
        rhodesHammerThumpBp.reset();
        rhodesHammerClickBp.reset();
        rhodesAmpLpL.reset();
        rhodesAmpLpR.reset();
        rhodesSatL.reset();
        rhodesSatR.reset();
        rhodesDecimL.reset();
        rhodesDecimR.reset();
        cMetalHalfCos.fill(1.0);
        cMetalHalfSin.fill(0.0);
        cPlateOmega.fill(0.0);
        cMembOmega.fill(0.0);
        cTubeHc = 0.0;
        prevWgRun = false;
        prevDualPolActive = false;
        prevLongActive = false;
        prevSurfRun = false;
        prevTineActive = false;
        prevTubeActive = false;
        prevRhodesActive = false;
        prevPlateActive = false;
        prevMembActive = false;
        sKeyMembDropSt = -1.0;
        sStaticMembDropSt = -1.0;
        cachedMembDropSt = -1.0;
        cachedDropRatio = 0.0;
        cachedBarkDrive = -1.0;
        cachedBarkBiasOffset = 0.0;
        cachedBarkNorm = 1.0;
        commonCoeffValid = false;
        wgCoeffValid = false;
        wgStaticValid = false;
        cachedWgHpHz = -1.0;
        surfCoeffValid = false;
        surfStaticValid = false;
        cMembCongaAmt = 0.0;
        cMembDrumType = 0;
        cMembIsConga = false;
        for (auto& zPhi : cMembZonePhi) zPhi.fill(0.0);
        cMembZoneNorm2.fill(0.0);
        cachedMembPluckPos = -1.0;
        cachedMembDrumType = -1;
        coeffCountdown = 0;
    }

    void setNoteHz(double hz) noexcept {
        noteHz = finiteClamp(hz, 20.0, 0.42 * sampleRate, 220.0);
        coeffCountdown = 0;
    }

    void triggerStrike(double vel = 0.8) noexcept {
        const double v = finiteClamp(vel, 0.05, 1.0, 0.8);
        lastStrikeVel = v;
        // Physical circular-membrane strike tension pitch drop scales quadratically with velocity (Delta f / f ~ v^2)
        strikePitchEnv = v * v;
        hammerThumpEnv = v;
        membStrikeElapsedSec = 0.0;
        effDampInitialized = false;
        wgDelayInit = false;
        surfCoeffValid = false;
        coeffCountdown = 0;
    }

    [[nodiscard]] double getLastVelocity() const noexcept {
        return lastResVel;
    }

    [[nodiscard]] StereoOut process(double exciterIn, double cavityReturn,
                                    double resX, double resY,
                                    double stiffness, double damping,
                                    double couplingAmount, bool noteHeld,
                                    const ExpertParams& ex = ExpertParams{},
                                    double pitchMult = 1.0,
                                    double bowBandEnv = 0.0, double bowBandForce = 0.0,
                                    double bowBandPink = 0.0) noexcept {
        exciterIn      = std::isfinite(exciterIn)      ? std::clamp(exciterIn, -100.0, 100.0) : 0.0;
        cavityReturn   = std::isfinite(cavityReturn)   ? std::clamp(cavityReturn, -100.0, 100.0) : 0.0;
        resX           = finiteClamp(resX, 0.0, 1.0, 0.0);
        resY           = finiteClamp(resY, 0.0, 1.0, 0.0);
        stiffness      = finiteClamp(stiffness, 0.0, 1.0, 0.25);
        damping        = finiteClamp(damping, 0.0, 0.98, 0.15);
        couplingAmount = finiteClamp(couplingAmount, 0.0, 1.0, 0.0);
        pitchMult      = finiteClamp(pitchMult, 0.05, 16.0, 1.0);
        bowBandEnv     = finiteClamp(bowBandEnv, 0.0, 2.0, 0.0);
        bowBandForce   = finiteClamp(bowBandForce, 0.0, 2.0, 0.0);
        bowBandPink    = std::isfinite(bowBandPink)    ? std::clamp(bowBandPink, -10.0, 10.0) : 0.0;

        // Sanitize per-sample ExpertParams inputs once per sample (strictly NaN/Inf-proof, bit-exact for finite inputs;
        // 8-sample-cadence ExpertParams are sanitized inside the 8-sample refresh block to minimize per-sample CPU!)
        const double exReleaseScale     = finiteClamp(ex.releaseScale,     0.15, 3.0, 1.0);
        const double exMembDropSt       = finiteClamp(ex.membraneDropSt,   0.0, 12.0, 2.11);
        const double exSympDriveScale   = finiteClamp(ex.sympDriveScale,   0.0, 2.5, 1.0);
        const double exPlateShimmerAmt  = finiteClamp(ex.plateShimmerAmt,  0.0, 2.5, 1.0);
        const double exModalSpread      = finiteClamp(ex.modalSpread,      0.0, 0.95, 0.24);
        const double exRadiationTilt    = finiteClamp(ex.radiationTilt,    0.0, 1.5, 0.58);

        strikePitchEnv = flushDenormal(strikePitchEnv * strikePitchDecay);
        hammerThumpEnv = flushDenormal(hammerThumpEnv * hammerThumpDecay);

        const double wString   = (1.0 - resX) * (1.0 - resY);
        const double wTine     = resX * (1.0 - resY);
        const double wPlate    = (1.0 - resX) * resY;
        const double wMembrane = resX * resY;
        const double wSurface  = 1.0 - wString;

        // While held: pure natural string/bar damping; on key-off: smooth ~10 ms finger/felt damper slew
        // (supports Phase 2 harp free-ring-out vs deliberate hand-damping via stringProfile!).
        const bool effHeld = noteHeld || (stringProfile.active && stringProfile.freeRingOut && !stringProfile.handDamp);
        const double handBump = (stringProfile.active && stringProfile.handDamp) ? 0.42 : 0.0;
        // Normal key-up already closes the voice envelope. A lifted finger adds
        // less loss than a deliberate stop, which retains the full damper here.
        const double fingerLift = (wgStaticValid && handBump == 0.0) ? cWgNylonGuitar * wString : 0.0;
        const double relDampBump = std::clamp(0.28 / std::max(0.35, exReleaseScale), 0.04, 0.55)
                                 * (1.0 - 0.70 * fingerLift);
        const double targetDamp = effHeld ? std::clamp(damping + handBump, 0.0, 0.98)
                                          : std::clamp(damping + relDampBump + handBump, 0.0, 0.98);
        if (!effDampInitialized) {
            effDampSmooth = targetDamp;
            effDampInitialized = true;
        } else {
            effDampSmooth = flushDenormal(effDampSlewCoeff * effDampSmooth + (1.0 - effDampSlewCoeff) * targetDamp);
        }
        const double effDamp = effDampSmooth;

        // Resolve current membrane family BEFORE membranePitchMult so family switches take effect immediately on sample 0!
        const double curNMemb = (wSurface > 1.0e-4) ? (wMembrane / wSurface) : 0.0;
        int curMembDrumType = 0;
        double curMembCongaAmt = 0.0;
        if (membDrumTypeOverride >= 0) {
            curMembDrumType = membDrumTypeOverride;
            curMembCongaAmt = (curMembDrumType == 2) ? curNMemb : 0.0;
        } else {
            curMembCongaAmt = (membCongaOverride >= 0.0)
                ? (curNMemb * membCongaOverride)
                : (curNMemb * std::clamp((exMembDropSt - 2.30) / 0.25, 0.0, 1.0));
            curMembDrumType = (curMembCongaAmt > 0.35) ? 2 : 0;
        }
        const bool curIsConga = (curMembDrumType == 2)
            || (membDrumTypeOverride < 0 && (curMembCongaAmt > 0.05 || (membCongaOverride < 0.0 && membArticOverride >= 0)));

        // High-passed sympathetic coupling + physical strain-coupled membrane pitch drop (gentle envelope fallback for waveguide lines)
        double membranePitchMult = 1.0;
        if (wMembrane > 0.0 && strikePitchEnv > 0.0) {
            if (exMembDropSt != cachedMembDropSt) {
                cachedMembDropSt = exMembDropSt;
                cachedDropRatio = std::pow(2.0, std::clamp(cachedMembDropSt, 0.0, 12.0) / 12.0) - 1.0;
            }
            // Keep impact indentation pitch drop brief & physical (0..25ms) so sustain settles dead-on in tune (<10ct)!
            const double envDropWeight = (curMembCongaAmt > 0.3) ? 0.30 : 0.20;
            membranePitchMult = 1.0 + wMembrane * cachedDropRatio * strikePitchEnv * envDropWeight;
        }
        const double activeHz = std::clamp(noteHz * membranePitchMult * pitchMult, 20.0, 0.42 * sampleRate);

        const double srScale = cSrScale;

        const int topo = ex.resonatorTopology; // 0=Parallel, 1=WG->2D, 2=2D->WG
        const bool enWg = ex.enableWaveguide;
        const bool enSurf = ex.enableModal;
        const bool runWg = enWg && (topo != 0 || !enSurf || wString > 1.0e-4 || wgLastOut > 1.0e-6);
        const bool runSurf = enSurf && (topo != 0 || !enWg || wSurface > 1.0e-4 || surfLastOut > 1.0e-6);

        // Refresh expensive transcendental filter/dispersion/scatter coefficients on a fixed 8-sample cadence
        // (100% independent of host block boundaries -> exact 0.000e+00 prime block-size invariance!),
        // skipping unchanged sub-blocks via bit-exact value-change caching!
        const bool needInitialWg   = runWg && !wgCoeffValid;
        const bool needInitialSurf = runSurf && !surfCoeffValid;
        const bool refreshDue = (coeffCountdown <= 0);
        if (refreshDue) {
            coeffCountdown = 8;
        }
        if (refreshDue || !commonCoeffValid || needInitialWg || needInitialSurf) {
            constexpr double kLn1000 = 6.907755278982137;
            const double muteRad = cMuteRad;
            const double exMembDropDecayMs  = finiteClamp(ex.membDropDecayMs,  8.0, 200.0, 36.0);
            const double exSympHpfHz        = finiteClamp(ex.sympHpfHz,       40.0, 0.42 * sampleRate, 380.0);
            const double exResEqMidHz       = finiteClamp(ex.resEqMidHz,     120.0, 0.42 * sampleRate, 1400.0);
            const double exResEqMidDb       = finiteClamp(ex.resEqMidDb,     -15.0, 15.0, 0.0);
            const double exModalDecaySlope  = finiteClamp(ex.modalDecaySlope,  0.1, 2.5, 1.0);
            const double exBridgeHpfHz      = finiteClamp(ex.bridgeHpfHz,     30.0, 0.42 * sampleRate, 150.0);
            const double exStrPolDetuneCt   = finiteClamp(ex.strPolDetuneCt,   0.0, 20.0, 1.6);
            const double exStrPolCoupling   = finiteClamp(ex.strPolCoupling,   0.0, 1.0, 0.10);
            const double exStrPolDampRatio  = finiteClamp(ex.strPolDampRatio,  0.30, 1.05, 0.68);
            const double exCommutedBodyMix  = finiteClamp(ex.commutedBodyMix,  0.0, 1.0, 0.22);
            const double exPluckPos         = finiteClamp(ex.pluckPos,         0.05, 0.50, 0.22);
            const double exPluckCombDepth   = finiteClamp(ex.pluckCombDepth,   0.0, 0.95, 0.45);
            const double exPickSnapScale    = finiteClamp(ex.pickSnapScale,    0.0, 2.5, 1.0);
            const double exBarMetalMix      = std::isfinite(ex.barMetalMix) ? std::clamp(ex.barMetalMix, -1.0, 1.0) : -1.0;
            const double exPickupDriveScale = finiteClamp(ex.pickupDriveScale, 0.0, 2.5, 1.0);

            if (!commonCoeffValid
                || exMembDropDecayMs != cKeyMembDropDecayMs
                || exSympHpfHz       != cKeySympHpfHz
                || exResEqMidHz      != cKeyResEqMidHz
                || exResEqMidDb      != cKeyResEqMidDb) {
                commonCoeffValid    = true;
                cKeyMembDropDecayMs = exMembDropDecayMs;
                cKeySympHpfHz       = exSympHpfHz;
                cKeyResEqMidHz      = exResEqMidHz;
                cKeyResEqMidDb      = exResEqMidDb;

                // Physical impact indentation settles within <= 24 ms so Timpani/Conga chromatic pitch stays in tune!
                const double effDropTauMs = std::clamp(exMembDropDecayMs, 8.0, 24.0);
                strikePitchDecay = std::exp(-1.0 / (effDropTauMs * 0.001 * sampleRate));
                bridgeHpFilter.setParams(exSympHpfHz, 0.707, sampleRate);
                const double rMidHz = exResEqMidHz;
                cResMidGain = dbToLinear(exResEqMidDb);
                if (std::abs(cResMidGain - 1.0) > 0.005) {
                    resMidEqL.setParams(rMidHz, 1.15, sampleRate);
                    resMidEqR.copyCoeffsFrom(resMidEqL);
                }
            }

            const bool wgDirty = runWg && (!wgCoeffValid
                || activeHz           != wKeyActiveHz
                || effDamp            != wKeyEffDamp
                || stiffness          != wKeyStiffness
                || exModalDecaySlope  != wKeyModalDecaySlope
                || exBridgeHpfHz      != wKeyBridgeHpfHz
                || exStrPolDetuneCt   != wKeyPolDetuneCt
                || exStrPolCoupling   != wKeyPolCoupling
                || exStrPolDampRatio  != wKeyPolDampRatio
                || exCommutedBodyMix  != wKeyCommMix
                || exPluckPos         != wKeyPluckPos
                || exPluckCombDepth   != wKeyPluckComb
                || exPickSnapScale    != wKeyPickSnap);

            const double effPlateStrikeEnv = (wPlate > 0.0 || wSurface <= 1.0e-4) ? strikePitchEnv : 0.0;
            const bool surfDirty = runSurf && (!surfCoeffValid
                || activeHz            != sKeyActiveHz
                || effDamp             != sKeyEffDamp
                || stiffness           != sKeyStiffness
                || resX                != sKeyResX
                || resY                != sKeyResY
                || exModalDecaySlope   != sKeyModalDecaySlope
                || exBridgeHpfHz       != sKeyBridgeHpfHz
                || exBarMetalMix       != sKeyBarMetalMix
                || exPickupDriveScale  != sKeyPickupDriveScale
                || exPluckPos          != sKeyPluckPos
                || effPlateStrikeEnv   != sKeyPlateStrikeEnv
                || exMembDropSt        != sKeyMembDropSt
                || ex.plateDispStages  != sKeyPlateDispStages);

            if (wgDirty || surfDirty) {
                const double pitchDecayScale = std::clamp(std::pow(220.0 / std::max(activeHz, 45.0), 0.42), 0.35, 1.55);
                const double slopeScale = exModalDecaySlope;
                const double bHp = exBridgeHpfHz;
                const double rawPeriod = sampleRate / activeHz;

                if (wgDirty) {
                    wgCoeffValid        = true;
                    wKeyActiveHz        = activeHz;
                    wKeyEffDamp         = effDamp;
                    wKeyStiffness       = stiffness;
                    wKeyModalDecaySlope = exModalDecaySlope;
                    wKeyBridgeHpfHz     = exBridgeHpfHz;
                    wKeyPolDetuneCt     = exStrPolDetuneCt;
                    wKeyPolCoupling     = exStrPolCoupling;
                    wKeyPolDampRatio    = exStrPolDampRatio;
                    wKeyCommMix         = exCommutedBodyMix;
                    wKeyPluckPos        = exPluckPos;
                    wKeyPluckComb       = exPluckCombDepth;
                    wKeyPickSnap        = exPickSnapScale;

                    if (!wgStaticValid
                        || effDamp            != wStaticEffDamp
                        || stiffness          != wStaticStiffness
                        || exModalDecaySlope  != wStaticSlope
                        || exStrPolDetuneCt   != wStaticPolDet
                        || exStrPolCoupling   != wStaticPolCoup
                        || exStrPolDampRatio  != wStaticPolDamp
                        || exCommutedBodyMix  != wStaticCommMix
                        || exPluckPos         != wStaticPluckPos
                        || exPluckCombDepth   != wStaticPluckComb
                        || exPickSnapScale    != wStaticPickSnap) {
                        wgStaticValid    = true;
                        wStaticEffDamp   = effDamp;
                        wStaticStiffness = stiffness;
                        wStaticSlope     = exModalDecaySlope;
                        wStaticPolDet    = exStrPolDetuneCt;
                        wStaticPolCoup   = exStrPolCoupling;
                        wStaticPolDamp   = exStrPolDampRatio;
                        wStaticCommMix   = exCommutedBodyMix;
                        wStaticPluckPos  = exPluckPos;
                        wStaticPluckComb = exPluckCombDepth;
                        wStaticPickSnap  = exPickSnapScale;

                        // Smooth physical acoustic string classification (strictly 0 at default ExpertParams / Audits 04 & 09!)
                        const double commAc = std::clamp((exCommutedBodyMix - 0.35) / 0.25, 0.0, 1.0);
                        const double harpC  = std::clamp((exPluckPos - 0.34) / 0.12, 0.0, 1.0)
                                            * std::clamp((exStrPolCoupling - 0.20) / 0.12, 0.0, 1.0)
                                            * commAc;
                        const double pSharp = std::clamp((exPluckCombDepth - 0.52) / 0.08, 0.0, 1.0) * 0.50
                                            + std::clamp((0.72 - exStrPolDampRatio) / 0.08, 0.0, 1.0) * 0.30
                                            + std::clamp((exPickSnapScale - 0.64) / 0.16, 0.0, 1.0) * 0.20;
                        double steelC = std::clamp((pSharp - 0.15) / 0.70, 0.0, 1.0) * commAc * (1.0 - harpC);
                        double nylonC = commAc * (1.0 - harpC) * (1.0 - steelC);
                        if (stringProfile.active) {
                            steelC = stringProfile.steelAmount * (1.0 - harpC);
                            nylonC = (1.0 - stringProfile.steelAmount) * (1.0 - harpC);
                        }
                        cWgCommAcoustic = commAc;
                        cWgSteelChar    = steelC;
                        cWgNylonChar    = nylonC;
                        cWgHarpChar     = harpC;
                        // The sharpness estimate alone also responds to bowed strings
                        // and hand-damped nylon. Only the steel performer opts in.
                        const double previousSteel = cWgSteelGuitar;
                        cWgSteelGuitar = steelGuitarVoice ? cWgSteelChar * commAc : 0.0;
                        if (previousSteel > 0.0 && cWgSteelGuitar == 0.0)
                            for (auto& mode : steelModes) mode.reset();
                        // Relative material loss is stable across humanized pick
                        // angles and attacks, including on hand-damped steel notes.
                        cWgNylonGuitar = nylonC * commAc
                            * std::clamp((exStrPolDampRatio - 0.68) / 0.06, 0.0, 1.0);

                        const double guitarC = std::clamp(steelC + nylonC, 0.0, 1.0);
                        // Reduce the gap between the fast and slow losses on both guitars.
                        const double baseRtV = 10.5 * std::pow(0.0040, effDamp);
                        cWgRt60Unit = baseRtV * (1.0 - 0.64 * guitarC + 0.32 * cWgNylonGuitar + 0.50 * cWgSteelGuitar);
                        cWgHfFactor = std::clamp(0.08 + 0.56 * std::pow(0.18, std::clamp(effDamp * slopeScale * 1.45, 0.0, 1.5)),
                                                 0.04, 0.68);
                        const double wgStiff = std::tanh(stiffness * 1.4) * 0.72;
                        cWgTargetB = 0.0018 * (wgStiff * wgStiff) + 0.00015 * wgStiff;

                        const double polDetune = exStrPolDetuneCt;
                        const double polCoup   = std::clamp(exStrPolCoupling + 0.03 * guitarC, 0.0, 0.45);
                        cDualPolActive = (polCoup > 0.002 || polDetune > 0.05);
                        cPolDetRatio   = std::pow(2.0, -polDetune / 1200.0);

                        const double effDampH = effDamp * exStrPolDampRatio;
                        const double baseRtH = 10.5 * std::pow(0.0040, effDampH);
                        cWgRt60UnitH = baseRtH * (1.0 + 0.58 * guitarC - 0.38 * cWgNylonGuitar - 0.35 * cWgSteelGuitar);
                        cWgHfFactorH = std::clamp(0.08 + 0.56 * std::pow(0.18, std::clamp(effDampH * slopeScale * 1.45, 0.0, 1.5)),
                                                  0.04, 0.68);

                        // Tilt the bridge axes away from the pluck direction on both guitars.
                        // Otherwise both drive and pickup nearly null the slow eigenmode.
                        // Rotating the axes leaves the passive reflection gains intact.
                        const double polPhi = polCoup * (0.5 * kPi) * (1.0 - 2.0 * cWgNylonGuitar - 1.88 * cWgSteelGuitar);
                        const double cp = std::cos(polPhi);
                        const double sp = std::sin(polPhi);
                        cPolCp2  = cp * cp;
                        cPolSp2  = sp * sp;
                        cPolCpsp = cp * sp;

                        // Upper-midrange spruce soundboard presence (2.05 kHz) & bronze steel shimmer (3.65 kHz)
                        cWgPresMidGain = 0.44 * steelC + 0.18 * nylonC + 0.26 * cWgSteelGuitar;
                        cWgPresHiGain  = 0.24 * steelC;
                    }

                    // Pitch-safe bridge HPF on STRING: never let high Violin/Glockenspiel bridgeHpfHz kill low guitar notes!
                    const double wgHp = std::clamp(std::min(bHp, activeHz * 0.82), 30.0, 0.42 * sampleRate);
                    if (wgHp != cachedWgHpHz) {
                        cachedWgHpHz = wgHp;
                        wgRadiationHpL.setParams(wgHp, 0.707, sampleRate);
                        wgRadiationHpR.copyCoeffsFrom(wgRadiationHpL);
                    }

                    // Pitch-dependent bass-bloat trim for steel/nylon wound basses (eliminates electric-bass sub dominance
                    // on E2..D3 while keeping MIDI 63 / upper trebles 100% full-bodied!)
                    const double bassRegW = std::clamp((250.0 - activeHz) / 140.0, 0.0, 1.0);
                    cWgBassTrimAmt = bassRegW * (0.40 * cWgSteelChar + 0.20 * cWgNylonChar);
                    // Taper upper shimmer gently on high treble steel notes so E4/Eb4 stay sweet & balanced
                    const double stlHiTaper = 1.0 - 0.50 * std::clamp((activeHz - 210.0) / 200.0, 0.0, 1.0);
                    cWgPresHiGain = 0.28 * cWgSteelChar * stlHiTaper;

                    // Pitch- & material-dependent waveguide HF decay and physical string stiffness dispersion B
                    const double nylonWoundW = cWgNylonChar * std::clamp((170.0 - activeHz) / 58.0, 0.0, 1.0);
                    const double nylonPlainW = cWgNylonChar * (1.0 - nylonWoundW);
                    const double harpHiW     = cWgHarpChar  * std::clamp((activeHz - 420.0) / 520.0, 0.0, 1.0);
                    const double steelTrebW  = std::clamp((activeHz - 80.0) / 280.0, 0.0, 1.0);
                    const double guitarC_now = std::clamp(cWgSteelChar + cWgNylonChar, 0.0, 1.0);

                    // Progressive HF decay for steel strings: bright shimmer initially, decays smoothly over sustain;
                    // differentiate wound nylon basses (crisper) from plain nylon trebles (warmer, non-glassy)
                    const double hfLiftV = cWgSteelChar * (0.09 + 0.03 * steelTrebW - 0.23 * cWgSteelGuitar)
                                         + nylonWoundW * (0.14 - 0.16 * cWgNylonGuitar)
                                         - nylonPlainW * 0.04
                                         + harpHiW * 0.14;
                    const double hfLiftH = cWgSteelChar * (0.04 + 0.02 * steelTrebW)
                                         + nylonWoundW * 0.08
                                         - nylonPlainW * 0.04
                                         + harpHiW * 0.12;
                    const double effHfFactorV = std::clamp(cWgHfFactor  + hfLiftV, 0.04, 0.68);
                    const double effHfFactorH = std::clamp(cWgHfFactorH + hfLiftH, 0.04, 0.64);

                    // SR-invariant physical string stiffness dispersion B:
                    //   Dreadnought: ease dispersion from B=0.000050 on wound bass to 0.000079 on plain wire.
                    //   Nylon guitar: subtle wound bass (0.000026) / plain nylon (0.000012)
                    //   Concert harp: tame excessive stiffness on high notes (>420 Hz) to remove marimba/EP clang
                    double effTargetB = cWgTargetB;
                    if (cWgSteelChar > 1.0e-4) {
                        const double steelB = 0.000075 + 0.000165 * steelTrebW
                                            - cWgSteelGuitar * (0.000025 + 0.000136 * steelTrebW);
                        effTargetB = std::max(effTargetB, steelB * cWgSteelChar + effTargetB * (1.0 - cWgSteelChar));
                    }
                    if (cWgNylonChar > 1.0e-4) {
                        const double nylB = 0.000012 + 0.000016 * std::clamp((170.0 - activeHz) / 58.0, 0.0, 1.0);
                        effTargetB = std::max(effTargetB, nylB * cWgNylonChar + effTargetB * (1.0 - cWgNylonChar));
                    }
                    if (harpHiW > 1.0e-4) {
                        effTargetB *= (1.0 - 0.65 * harpHiW);
                    }

                    const double w0Wg = kTwoPi * activeHz / sampleRate;

                    // Exact PASP §6.11 Discrete 1-Pole Loop Filter Identification (Vertical Plane):
                    // Retain some extra vertical loss at the low soundboard modes.
                    const double bassVertCouple = 1.0 - (0.34 * guitarC_now - 0.19 * cWgNylonGuitar - 0.16 * cWgSteelGuitar) * bassRegW;
                    // Flatten the treble loss slope without extending the bass.
                    const double stringDecayScale = pitchDecayScale
                        + (0.72 * cWgNylonGuitar + 0.65 * cWgSteelGuitar) * std::max(0.0, 1.0 - pitchDecayScale);
                    const double wgRt60 = std::max(0.18, cWgRt60Unit * stringDecayScale * bassVertCouple);
                    const double wgRt60Hi = std::max(0.012, wgRt60 * effHfFactorV);
                    solveDiscreteOnePoleLoop(activeHz, sampleRate, wgRt60, wgRt60Hi, 0.9996,
                                             cWgLossAlpha, cWgGain, cWgLpPhaseDelay);

                    // SR-Invariant Stiff-String Dispersion Allpass (c = -a <= 0, positive real pole -> SHARP partials B > 0!)
                    cWgUseDisp = (rawPeriod >= 6.5);
                    if (cWgUseDisp) {
                        const double maxDispBudget = std::max(2.0, std::min(0.28 * rawPeriod, rawPeriod - 3.5 - cWgLpPhaseDelay));
                        const double apA = solveDispersionPoleA(effTargetB, activeHz, sampleRate, 2, maxDispBudget);
                        cWgApC = -apA;
                        cWgApPhaseDelay = 2.0 * allpassPhaseDelaySamples(cWgApC, w0Wg);
                    } else {
                        cWgApC = 0.0;
                        cWgApPhaseDelay = 0.0;
                    }

                    // Compensate high-register 3rd-order Lagrange fractional-delay attenuation at w0 (keeps C8 RT60 SR-invariant!)
                    if (w0Wg > 0.15) {
                        const double estDV = std::max(2.0, rawPeriod - 1.0 - cWgApPhaseDelay - cWgLpPhaseDelay);
                        const double fracV = estDV - std::floor(estDV);
                        const double lagMagV = lagrange3Mag(w0Wg, fracV);
                        if (lagMagV < 0.9999) {
                            solveDiscreteOnePoleLoop(activeHz, sampleRate, wgRt60, wgRt60Hi, 0.9996,
                                                     cWgLossAlpha, cWgGain, cWgLpPhaseDelay, lagMagV);
                        }
                    }

                    // Dual-Polarization Horizontal Plane: independent HF loss filter + matching dispersion +
                    // Reciprocal Symmetric Principal-Axis Bridge Scattering R_b = Q(phi) * diag(gV, gH) * Q(phi)^T
                    // Single consistent convention: period_H = period_V * q (q = 2^(-cents/1200)), so f_H = f_V / q.
                    const double activeHzH = std::min(activeHz / cPolDetRatio, 0.45 * sampleRate);
                    const double w0WgH     = kTwoPi * activeHzH / sampleRate;
                    cWgApPhaseDelayH = cWgUseDisp ? (2.0 * allpassPhaseDelaySamples(cWgApC, w0WgH)) : 0.0;

                    const double wgRt60H   = cWgRt60UnitH * stringDecayScale;
                    const double rawRt60HiH = wgRt60H * effHfFactorH;
                    // On acoustic guitars, internal wire/nylon & air friction damp HF on the horizontal plane
                    // progressively (never brighter in late tail than early sustain!), keeping Audit 09 bit-exact!
                    const double wgRt60HiH = std::max(0.012,
                        (guitarC_now > 1.0e-4) ? std::min(rawRt60HiH, wgRt60Hi * (1.0 - 0.18 * guitarC_now)) : rawRt60HiH);
                    solveDiscreteOnePoleLoop(activeHzH, sampleRate, wgRt60H, wgRt60HiH, 0.9997,
                                             cWgLossAlphaH, cWgGainH, cWgLpPhaseDelayH);
                    if (w0WgH > 0.15) {
                        const double estDH = std::max(2.0, rawPeriod * cPolDetRatio - 1.0 - cWgApPhaseDelayH - cWgLpPhaseDelayH);
                        const double fracH = estDH - std::floor(estDH);
                        const double lagMagH = lagrange3Mag(w0WgH, fracH);
                        if (lagMagH < 0.9999) {
                            solveDiscreteOnePoleLoop(activeHzH, sampleRate, wgRt60H, wgRt60HiH, 0.9997,
                                                     cWgLossAlphaH, cWgGainH, cWgLpPhaseDelayH, lagMagH);
                        }
                    }

                    cPolR11 = cWgGain * cPolCp2 + cWgGainH * cPolSp2;
                    cPolR22 = cWgGain * cPolSp2 + cWgGainH * cPolCp2;
                    cPolR12 = (cWgGain - cWgGainH) * cPolCpsp;

                    // Tier-1 #3: Bank-Sujbert / Kirchhoff-Carrier Longitudinal Phantom Partials (2-mode bass-weighted resonator)
                    const double longHpHz = std::clamp(std::max(350.0, 2.5 * activeHz), 350.0, 0.40 * sampleRate);
                    cLongHpfAlpha = std::exp(-kTwoPi * longHpHz / sampleRate);
                    const double f0Over280 = activeHz / 280.0;
                    const double bassWeight = 1.0 / (1.0 + f0Over280 * f0Over280);
                    cLongMix = bassWeight * (0.06 + 0.24 * std::clamp(stiffness, 0.0, 1.0));
                    const double alphaL = 9.2 + 4.5 * std::clamp(stiffness, 0.0, 1.0);
                    const double fL1 = alphaL * activeHz;
                    const double fLongModes[2] = { fL1, 2.0 * fL1 };
                    const double longRt60s[2]  = { std::clamp(0.24 * pitchDecayScale, 0.10, 0.45),
                                                   std::clamp(0.14 * pitchDecayScale, 0.06, 0.25) };
                    const double longW[2]      = { 6.5, 4.0 };
                    for (int lm = 0; lm < 2; ++lm) {
                        const size_t li = static_cast<size_t>(lm);
                        if (fLongModes[lm] < 0.43 * sampleRate && cLongMix > 1.0e-4) {
                            const double wL = kTwoPi * fLongModes[lm] / sampleRate;
                            cLongCos[li] = std::cos(wL);
                            cLongSin[li] = std::sin(wL);
                            const double longT60 = std::clamp(longRt60s[lm], 0.015, 1.45);
                            cLongRad[li] = std::exp(-kLn1000 / (longT60 * sampleRate));
                            // SR-invariant unity-normalized peak resonance gain when driven by eAC * srScale
                            cLongGain[li] = (kLn1000 / (longT60 * 48000.0)) * longW[lm];
                        } else {
                            cLongCos[li] = 1.0; cLongSin[li] = 0.0; cLongRad[li] = muteRad; cLongGain[li] = 0.0;
                        }
                    }
                }

                if (surfDirty) {
                    surfCoeffValid       = true;
                    sKeyActiveHz         = activeHz;
                    sKeyEffDamp          = effDamp;
                    sKeyStiffness        = stiffness;
                    sKeyResX             = resX;
                    sKeyResY             = resY;
                    sKeyModalDecaySlope  = exModalDecaySlope;
                    sKeyBridgeHpfHz      = exBridgeHpfHz;
                    sKeyBarMetalMix      = exBarMetalMix;
                    sKeyPickupDriveScale = exPickupDriveScale;
                    sKeyPluckPos         = exPluckPos;
                    sKeyPlateStrikeEnv   = effPlateStrikeEnv;
                    sKeyMembDropSt       = exMembDropSt;
                    sKeyPlateDispStages  = ex.plateDispStages;

                    if (!surfStaticValid
                        || effDamp             != sStaticEffDamp
                        || stiffness           != sStaticStiffness
                        || resX                != sStaticResX
                        || resY                != sStaticResY
                        || exModalDecaySlope   != sStaticSlope
                        || exBridgeHpfHz       != sStaticBridgeHpf
                        || exBarMetalMix       != sStaticBarMetalMix
                        || exPickupDriveScale  != sStaticPickupDrive
                        || exMembDropSt        != sStaticMembDropSt
                        || ex.plateDispStages  != sStaticDispStages) {
                        surfStaticValid    = true;
                        sStaticEffDamp     = effDamp;
                        sStaticStiffness   = stiffness;
                        sStaticResX        = resX;
                        sStaticResY        = resY;
                        sStaticSlope       = exModalDecaySlope;
                        sStaticBridgeHpf   = exBridgeHpfHz;
                        sStaticBarMetalMix = exBarMetalMix;
                        sStaticPickupDrive = exPickupDriveScale;
                        sStaticMembDropSt  = exMembDropSt;
                        sStaticDispStages  = ex.plateDispStages;

                        // Normalized surface-corner blend
                        double nTine = wTine, nPlate = wPlate, nMemb = wMembrane;
                        if (wSurface > 1.0e-4) {
                            const double inv = 1.0 / wSurface;
                            nTine *= inv; nPlate *= inv; nMemb *= inv;
                        } else {
                            nTine = 0.0; nPlate = 1.0; nMemb = 0.0;
                        }

                        const double scatterAmt = nTine * 0.10 + nPlate * 0.68 + nMemb * 0.48;
                        const double theta = scatterAmt * (0.25 * kPi);
                        cSurfCos = std::cos(theta);
                        cSurfSin = std::sin(theta);

                        cSurfBaseRt60Unit = (nTine * 6.5 + nPlate * 7.8 + nMemb * 2.6) * std::pow(0.0045, effDamp);
                        cRhBaseRt60Unit   = 8.8 * std::pow(0.005, effDamp);

                        // Explicit BarPhysics decomposition: ZERO magnetic pickup or cantilever leakage into acoustic bars!
                        cDispStageCount = std::clamp(ex.plateDispStages, 1, kDispStages);
                        double freeFreeW = 0.0, cantW = 0.0, undercutW = 0.0, magPickW = 0.0, tubeCoupW = 0.0, acRadW = 1.0;
                        if (barPhysics.overrideActive) {
                            freeFreeW = std::clamp(barPhysics.freeFreeWeight, 0.0, 1.0);
                            cantW     = std::clamp(barPhysics.cantileverWeight, 0.0, 1.0);
                            undercutW = std::clamp(barPhysics.undercutDepth, 0.0, 1.0);
                            magPickW  = std::clamp(barPhysics.magneticPickup, 0.0, 1.0);
                            tubeCoupW = std::clamp(barPhysics.resonatorTubeCoupling, 0.0, 1.0);
                            acRadW    = std::clamp(barPhysics.acousticRadiation, 0.0, 2.0);
                            cBarPickupDist   = std::clamp(barPhysics.pickupDistance, 0.20, 1.20);
                            cBarPickupOffset = std::clamp(barPhysics.pickupVertOffset, 0.02, 0.65);
                        } else {
                            // Physical auto-classification (100% continuous, zero hard jumps):
                            // - Cantilever Rhodes Tine ONLY at low bar stiffness (<0.20) & barMetalMix <= 0.02 & pickup > 0.15
                            // - Arch-undercut wooden Marimba bar at high stiffness & explicit low barMetalMix (0.02..0.28)
                            // - Uniform free-free steel Glockenspiel bar at high stiffness & barMetalMix >= 0.30 (or auto < 0)
                            const double lowStiff = std::clamp((0.20 - stiffness) / 0.12, 0.0, 1.0);
                            const double zeroBarHint = (exBarMetalMix >= 0.0)
                                ? std::clamp((0.04 - exBarMetalMix) / 0.04, 0.0, 1.0)
                                : 1.0;
                            const double pickupAmt = std::clamp((exPickupDriveScale - 0.15) / 0.45, 0.0, 1.0);
                            cantW     = lowStiff * zeroBarHint * pickupAmt;
                            magPickW  = cantW;
                            freeFreeW = 1.0 - cantW;
                            const double marimbaHint = (exBarMetalMix >= 0.0)
                                ? (std::clamp((0.28 - exBarMetalMix) / 0.18, 0.0, 1.0) * (1.0 - cantW))
                                : 0.0;
                            undercutW = marimbaHint;
                            tubeCoupW = marimbaHint * 0.85;
                            acRadW    = 1.0;
                            cBarPickupDist   = std::clamp(0.60 - 0.08 * std::clamp(exPickupDriveScale, 0.25, 2.0), 0.38, 0.72);
                            cBarPickupOffset = std::clamp(0.24 + 0.06 * std::clamp(exPickupDriveScale, 0.25, 2.0), 0.18, 0.44);
                        }
                        cBarFreeFree    = freeFreeW;
                        cBarUndercut    = undercutW;
                        cBarMagPickup   = magPickW;
                        cBarAcousticRad = acRadW;
                        // Normalized free-free vs cantilever modal ratio blend (cantW==0 -> pure free-free even if freeFreeW < 1!)
                        cTineBarBlend = (freeFreeW + cantW > 1.0e-9) ? (freeFreeW / (freeFreeW + cantW)) : 0.0;
                        cMetalBarMix  = nTine * freeFreeW;
                        cRhodesTineMix = nTine * cantW;
                        cPlateNlMix   = nPlate * std::clamp(0.32 + 0.68 * stiffness, 0.0, 1.0);
                        cMembModalMix = nMemb * 0.78;
                        cSmoothPlateDisp = std::clamp(nPlate * 2.5, 0.0, 1.0);
                        cSurfB           = stiffness * (0.0008 + 0.0045 * nPlate);

                        // Membrane sub-family: resolved consistently with curMembDrumType / curMembCongaAmt
                        cMembDrumType = curMembDrumType;
                        cMembCongaAmt = curMembCongaAmt;
                        cMembTensK    = std::clamp(exMembDropSt * 0.85, 0.0, 6.0);

                        for (int i = 0; i < kSurfaceLines; ++i) {
                            const size_t idx = static_cast<size_t>(i);
                            const double tineDiv = undercutW * kMarimbaDiv[idx] + (1.0 - undercutW) * kTineDiv[idx];
                            const double div = nTine * tineDiv + nPlate * kPlateDiv[idx] + nMemb * kMembDiv[idx];
                            const double stiffStretch = 1.0 / std::sqrt(1.0 + stiffness * (0.045 + 0.14 * nPlate) * static_cast<double>(i * i));
                            cSurfPeriodScale[idx] = div * stiffStretch;
                            const double lineSlope = (i == 0) ? 1.0
                                : (1.0 + static_cast<double>(i) * (nTine * 1.15 + nMemb * 1.45 - nPlate * 0.15) * slopeScale);
                            cSurfLineSlope[idx] = lineSlope;
                            cSurfLineHarmMult[idx] = (nPlate * 36.0 + nTine * 18.0 + nMemb * 10.0)
                                                   * std::pow(0.09, std::clamp(effDamp * lineSlope, 0.0, 1.45));
                            cSurfWeight[idx] = nTine * kTineWeights[idx] + nPlate * kPlateWeights[idx] + nMemb * kMembWeights[idx];
                        }

                        // ZERO pickup saturation on acoustic wooden/steel bars! Only on Rhodes or soft membrane warmth
                        cPickupDrive = 1.0 + (nTine * 0.55 * magPickW + nMemb * 0.30 * (1.0 - cMembCongaAmt))
                                             * exPickupDriveScale;
                        cPickupNorm  = (cPickupDrive > 1.01) ? (1.0 / std::tanh(cPickupDrive)) : 1.0;

                        cWoodBlend = std::clamp((undercutW - 0.05) / 0.95, 0.0, 1.0);
                        // Preserve the bass tube through the bridge high-pass.
                        const double surfHp = std::clamp(bHp * (1.0 - 0.56 * nMemb)
                            * (1.0 - 0.32 * nTine * cWoodBlend), 28.0, 0.40 * sampleRate);
                        surfRadHpL.setParams(surfHp, 0.707, sampleRate);
                        surfRadHpR.copyCoeffsFrom(surfRadHpL);
                        cTubeCoup = nTine * freeFreeW * tubeCoupW;
                        // Shift the fundamental into the slower tube path only
                        // when coupled. Radiation gains never enter hammer feedback.
                        cBarFundRad = 1.0 - 0.82 * cWoodBlend * cTubeCoup;
                        cTubeRadGain = 0.58 + 6.96 * cWoodBlend;
                    }

                    const double baseRt60 = cSurfBaseRt60Unit * pitchDecayScale;
                    const double smoothPlateDisp = cSmoothPlateDisp;
                    const double surfB = cSurfB;

                    for (int i = 0; i < kSurfaceLines; ++i) {
                        const size_t idx = static_cast<size_t>(i);
                        const double linePeriod = std::max(3.5, rawPeriod * cSurfPeriodScale[idx]);

                        const double lineHz = sampleRate / std::max(linePeriod, 3.0);
                        const double w0Line = kTwoPi * lineHz / sampleRate;
                        const double lineSlope = cSurfLineSlope[idx];
                        const double lineLpHz = std::clamp(lineHz * std::max(2.0, cSurfLineHarmMult[idx]), 1100.0, 0.46 * sampleRate);
                        double surfAlpha = std::exp(-kTwoPi * lineLpHz / sampleRate);

                        const double lineRt60 = std::max(0.014, baseRt60 / std::max(0.55, lineSlope));
                        const double rawLineGain = std::clamp(std::pow(10.0, -3.0 / (lineRt60 * lineHz)), 0.15, 0.9995);
                        const double c0L = std::cos(w0Line);
                        // Passivity cap on surfAlpha so high-frequency surface lines keep SR-invariant RT60
                        const double mMinL = rawLineGain / 0.9995;
                        if (mMinL < 0.999999) {
                            const double m2L = mMinL * mMinL;
                            const double bMaxL = (1.0 - m2L * c0L) / std::max(1.0e-12, 1.0 - m2L);
                            const double aMaxL = (bMaxL > 1.0) ? (1.0 / (bMaxL + std::sqrt(std::max(0.0, bMaxL * bMaxL - 1.0)))) : 0.0;
                            surfAlpha = std::min(surfAlpha, std::max(0.0, aMaxL));
                        } else {
                            surfAlpha = 0.0;
                        }
                        cSurfAlpha[idx] = surfAlpha;
                        const double lineMagF0 = (1.0 - surfAlpha)
                            / std::sqrt(std::max(1.0e-12, 1.0 - 2.0 * surfAlpha * c0L + surfAlpha * surfAlpha));
                        cSurfLpPd[idx] = (surfAlpha > 1.0e-6)
                            ? (std::atan2(surfAlpha * std::sin(w0Line), 1.0 - surfAlpha * c0L) / std::max(w0Line, 1.0e-7))
                            : 0.0;
                        cSurfGain[idx] = std::clamp(rawLineGain / std::max(lineMagF0, 1.0e-6), 0.35, 0.9995);

                        // SR-invariant negative-c stiff bar/plate dispersion + smooth 1 <-> cDispStageCount crossfade!
                        cSurfUseDisp1[idx] = (linePeriod >= 5.5);
                        if (cSurfUseDisp1[idx]) {
                            const double maxBud1 = std::max(1.0, std::min(0.24 * linePeriod, linePeriod - 3.5 - cSurfLpPd[idx]));
                            const double a1 = solveDispersionPoleA(surfB, lineHz, sampleRate, 1, maxBud1);
                            cSurfApC1[idx] = -a1;
                            cSurfApPd1[idx] = allpassPhaseDelaySamples(cSurfApC1[idx], w0Line);
                        } else {
                            cSurfApC1[idx] = 0.0;
                            cSurfApPd1[idx] = 0.0;
                        }

                        const bool canRunN = (cDispStageCount > 1)
                            && (linePeriod >= static_cast<double>(cDispStageCount) + 4.5 + cSurfLpPd[idx]);
                        cSurfDispBlend[idx] = canRunN ? smoothPlateDisp : 0.0;
                        if (canRunN && smoothPlateDisp > 1.0e-5) {
                            const double maxBudN = std::max(static_cast<double>(cDispStageCount),
                                                            std::min(0.32 * linePeriod, linePeriod - 3.5 - cSurfLpPd[idx]));
                            const double aN = solveDispersionPoleA(surfB * 1.4, lineHz, sampleRate, cDispStageCount, maxBudN);
                            cSurfApCN[idx] = -aN;
                            cSurfApPdN[idx] = static_cast<double>(cDispStageCount) * allpassPhaseDelaySamples(cSurfApCN[idx], w0Line);
                        } else {
                            cSurfApCN[idx] = cSurfApC1[idx];
                            cSurfApPdN[idx] = cSurfApPd1[idx];
                        }
                    }

                    // Update independent Tine/Bar eigenmode bank:
                    //   - Rhodes Cantilever Tine (cRhodesTineMix): 1.0 / 2.0 / 3.0 / 6.267 / 17.548
                    //   - Arch-Undercut Wooden Marimba Bar (cBarUndercut -> 1): 1.0 / 4.0 / 9.96 / 16.05 + Quarter-Wave Resonator Tube
                    //   - Euler-Bernoulli Free-Free Steel Bar (cBarUndercut -> 0): 1.0 / 2.756 / 5.404 / 8.933 / 13.345 / 18.640
                    const double tineActive = cRhodesTineMix + cMetalBarMix;
                    if (tineActive > 0.005) {
                        const double rhBaseRt60 = std::max(0.06, cRhBaseRt60Unit * pitchDecayScale);
                        const double bT = cTineBarBlend;
                        const double uD = cBarUndercut;
                        const double strikePos = std::clamp(exPluckPos + strikePosMicroOff * 0.35, 0.06, 0.49);
                        const double marVelScale = 0.58 + 0.72 * lastStrikeVel;
                        const double tonebarSplitHz = cRhodesTineMix > 0.005 ? std::min(0.0034 * activeHz, 1.28) : 0.0;
                        const double woodVel = 0.89 + 0.22 * lastStrikeVel;
                        const double woodTreble = std::clamp((activeHz - 125.0) / 180.0, 0.0, 1.0);
                        for (int m = 0; m < kMetalModes; ++m) {
                            const size_t mi = static_cast<size_t>(m);
                            // The last wood mode models torsion. Its frequency
                            // scales roughly as 1/length, versus 1/length² for bending.
                            double woodRatio = kMarimbaBarRatios[mi];
                            if (m == 5 && cWoodBlend > 0.0) {
                                woodRatio = std::lerp(woodRatio, std::max(1.35, 54.0 / std::sqrt(activeHz)), cWoodBlend);
                            }
                            const double freeRatio = (1.0 - uD) * kBarMetalRatios[mi] + uD * woodRatio;
                            const double tineRatio = (m == 1 && tonebarSplitHz > 0.0)
                                ? 1.0 + tonebarSplitHz / activeHz : kRhodesTineRatios[mi];
                            const double ratio = (1.0 - bT) * tineRatio + bT * freeRatio;
                            cMetalInvRatio[mi] = 1.0 / std::max(1.0, ratio);
                            const double fMode = activeHz * ratio;
                            if (fMode < 0.43 * sampleRate) {
                                const double w = kTwoPi * fMode / sampleRate;
                                cMetalCos[mi] = std::cos(w);
                                cMetalSin[mi] = std::sin(w);
                                cMetalHalfCos[mi] = std::cos(0.5 * w);
                                cMetalHalfSin[mi] = std::sin(0.5 * w);
                                double rhRt60 = std::max(0.025, rhBaseRt60 * kRhodesDecayScale[mi]
                                                          / std::clamp(0.65 + 0.35 * slopeScale, 0.5, 1.8));
                                if (cRhodesTineMix > 0.005) {
                                    // Let the treble fundamental outlast its short attack.
                                    if (m < 2) rhRt60 *= 1.0 + 0.28 * std::clamp((activeHz - 320.0) / 550.0, 0.0, 1.0);
                                    if (m == 4) rhRt60 = std::min(rhRt60, 0.080 * kLn1000);
                                }
                                // Preserve exact mode-0 T60 = 3.6000s for Audit 03 while giving realistic upper-mode decay!
                                const double barSlope = 1.0 + static_cast<double>(m) * 0.32 * slopeScale;
                                const double steelRt60 = (m == 0)
                                    ? std::max(0.04, baseRt60 * 1.20)
                                    : std::max(0.03, baseRt60 * 1.20 * kBarMetalDecayScale[mi] / std::max(0.7, barSlope * 0.72));
                                const double woodDecay = std::lerp(kMarimbaDecayScale[mi], kWoodDecayScale[mi], cWoodBlend);
                                const double marRt60 = std::max(0.022, baseRt60 * 0.89 * woodDecay);
                                const double freeRt60 = (1.0 - uD) * steelRt60 + uD * marRt60;
                                const double modeRt60 = std::clamp((1.0 - bT) * rhRt60 + bT * freeRt60, 0.018, 3.60);
                                cMetalRad[mi] = std::exp(-kLn1000 / (modeRt60 * sampleRate));

                                // Strike-position modal sensitivity on free-free bars (center emphasizes 1x, off-center brings out 4x/10x/16x)
                                const double posSens = (m == 0) ? 1.0
                                    : (0.52 + 0.48 * std::abs(std::sin(kPi * (static_cast<double>(m) + 0.5) * strikePos)));
                                double marWeight = (m >= 2) ? (kMarimbaBarWeights[mi] * marVelScale) : kMarimbaBarWeights[mi];
                                if (m >= 2 && cWoodBlend > 0.0) {
                                    // Long bars need less compensation for the yarn's low-pass response.
                                    double gain = kWoodWeights[mi] * woodVel;
                                    if (m == 2) gain *= 0.68 + 0.32 * woodTreble;
                                    if (m == 3) gain *= 0.23 + 0.77 * woodTreble;
                                    marWeight = std::lerp(marWeight, gain, cWoodBlend);
                                }
                                const double freeW = ((1.0 - uD) * kBarMetalWeights[mi] + uD * marWeight) * posSens;
                                double tineWeight = kRhodesTineWeights[mi];
                                if (cRhodesTineMix > 0.005 && m >= 4) {
                                    const double treble = std::clamp((activeHz - 240.0) / 490.0, 0.0, 2.2);
                                    // Fade the upper modes before the bank's Nyquist guard.
                                    const double rolloff = std::clamp((0.43 * sampleRate - fMode) / (0.09 * sampleRate), 0.0, 1.0);
                                    tineWeight *= (0.78 + 0.33 * lastStrikeVel) * (0.88 + 1.64 * treble) * rolloff;
                                }
                                cMetalGain[mi] = (1.0 - bT) * tineWeight + bT * freeW;
                            } else {
                                cMetalCos[mi] = 1.0; cMetalSin[mi] = 0.0;
                                cMetalHalfCos[mi] = 1.0; cMetalHalfSin[mi] = 0.0;
                                cMetalRad[mi] = muteRad; cMetalGain[mi] = 0.0;
                            }
                        }
                        if (cTubeCoup > 0.005 && activeHz < 0.42 * sampleRate) {
                            const double wT = kTwoPi * activeHz / sampleRate;
                            cTubeCos = std::cos(wT);
                            cTubeSin = std::sin(wT);
                            // Limit the exchange rate on short bars so the tube
                            // doesn't cancel the bar during its first decay.
                            const double exchange = 0.0016 + 0.0017 * cWoodBlend;
                            cTubeHc = std::tan(exchange * cTubeCoup * wT * std::min(1.0, 330.0 / activeHz));
                            // A lossy air column follows the bar over a few cycles.
                            // Fast air losses prevent a late exchange null in the tail.
                            const double tubeRt60 = std::lerp(std::clamp(baseRt60 * 0.72, 0.08, 1.85),
                                std::clamp(66.0 / activeHz, 0.185, 0.47), cWoodBlend);
                            cTubeRad = std::exp(-kLn1000 / (tubeRt60 * sampleRate));
                        } else {
                            cTubeCos = 1.0; cTubeSin = 0.0; cTubeRad = muteRad; cTubeHc = 0.0;
                        }
                        if (cRhodesTineMix > 0.005 && activeHz < 0.42 * sampleRate) {
                            // Exchange a fraction of the detuning, with a ceiling in Hz for short tines.
                            cRhodesTonebarHc = std::tan(kPi * 0.24 * tonebarSplitHz / sampleRate);
                            rhodesHammerThumpBp.setParams(std::clamp(240.0 + activeHz * 0.48, 220.0, 620.0), 2.1, sampleRate);
                            rhodesHammerClickBp.setParams(std::clamp(2200.0 + activeHz * 2.8, 2000.0, 5200.0), 1.8, sampleRate);
                        } else {
                            cRhodesTonebarHc = 0.0;
                        }
                        if (cBarUndercut > 0.05) {
                            // Short, untuned shear and contact resonances move more
                            // slowly with bar length than the tuned flexural modes.
                            marimbaWoodBp.setParams(std::min(1900.0, 710.0 + 1.38 * activeHz), 8.0, sampleRate);
                            marimbaShearBp.setParams(std::min(3500.0, 1710.0 + 2.45 * activeHz), 28.0, sampleRate);
                        }
                    }

                    // Update 24-mode 4-tier Bronze Plate / Gong eigenmode bank (100% smooth morphing with Tine & Membrane!)
                    if (cPlateNlMix > 0.005) {
                        for (int m = 0; m < kPlateModes; ++m) {
                            const size_t mi = static_cast<size_t>(m);
                            const double fMode = activeHz * kPlateMetalRatios[mi] * (1.0 + 0.012 * effPlateStrikeEnv * std::min(12.0, static_cast<double>(m)));
                            if (fMode < 0.44 * sampleRate) {
                                const double w = kTwoPi * fMode / sampleRate;
                                cPlateOmega[mi] = w;
                                cPlateCos[mi] = std::cos(w);
                                cPlateSin[mi] = std::sin(w);
                                // Keep mode 0 exact for Audit 03; give upper metallic bloom tiers (m >= 12) sustainable bronze shimmer T60!
                                const double mEff = (m < 12) ? static_cast<double>(m) : (4.2 + 0.16 * static_cast<double>(m - 12));
                                const double modeSlope = 1.0 + mEff * 0.085 * std::min(slopeScale, 1.45);
                                // The central bending cluster stores energy longer
                                // than the efficiently radiating rim waves.
                                const double limit = (m < 6) ? 2.40 : (m < 12) ? 5.20 : (m < 18) ? 3.20 : 1.90;
                                const double modeRt60 = std::clamp(baseRt60 * 1.35 / std::max(0.7, modeSlope), 0.060, limit);
                                cPlateRad[mi] = std::exp(-kLn1000 / (modeRt60 * sampleRate));
                                cPlateGain[mi] = kPlateMetalWeights[mi];
                            } else {
                                cPlateOmega[mi] = 0.0;
                                cPlateCos[mi] = 1.0; cPlateSin[mi] = 0.0; cPlateRad[mi] = muteRad; cPlateGain[mi] = 0.0;
                            }
                        }
                    }

                    // Tier-2 #3 + Chimera v2 Membrane: Coupled 16-Mode Spatial Bessel Circular Membrane
                    // Modes 0..5 preserve Audit 01/03 semantics: 0=(1,1), 1=(2,1), 2=(0,1)[kettle], 3=(3,1), 4=(4,1), 5=(0,2)[kettle]
                    // Modes 6..15: (1,2), (5,1), (2,2), (0,3), (6,1), (3,2), (1,3), (4,2), (2,3), (3,3)
                    if (cMembModalMix > 0.005) {
                        const bool useCongaHand = (cMembDrumType == 2)
                            || (membDrumTypeOverride < 0 && (cMembCongaAmt > 0.05 || (membCongaOverride < 0.0 && membArticOverride >= 0)));
                        const bool isTaiko = (cMembDrumType == 1 && !useCongaHand);
                        cMembIsConga = useCongaHand;
                        drumAir.setParams(useCongaHand ? 166.0 : isTaiko ? 118.0 : 103.0,
                                          useCongaHand ? 12.0 : 18.0, sampleRate);
                        drumWall.setParams(useCongaHand ? 543.0 : isTaiko ? 318.0 : 247.0,
                                           useCongaHand ? 11.0 : 18.0, sampleRate);
                        // Match radiation to contact area. A heel loads the air
                        // column, a stopped hand leaves mainly a short stave knock.
                        if (useCongaHand) {
                            switch (membArticOverride) {
                                case 0: drumRad = {1.30, 0.36, 0.65, 0.90, 1.0}; break;
                                case 2: drumRad = {0.30, 1.42, 2.25, 0.90, 1.0}; break;
                                case 3: drumRad = {0.10, 0.36, 1.36, 0.90, 1.0}; break;
                                default: drumRad = {0.33, 0.52, 1.45, 0.90, 1.0}; break;
                            }
                        } else {
                            // Leave headroom for coherent mode pairs, especially
                            // under continuous excitation during a surface morph.
                            drumRad = isTaiko ? DrumRadiation{0.49, 0.31, 3.75, 0.26, 0.48}
                                              : DrumRadiation{0.18, 0.10, 2.15, 0.42, 0.85};
                        }
                        const double scatterMs = useCongaHand ? 12.0 : isTaiko ? 42.0 : 34.0;
                        skinDecay = std::exp(-1000.0 / (scatterMs * sampleRate));

                        // Compute 4-zone spatial Bessel mode shapes phi_mn(r_j, theta_j) = J_m(alpha_mn * r_j / R) * cos(m * theta_j)
                        if (useCongaHand) {
                            double zR[kMembZones]     = { 0.18, 0.54, 0.80, 0.62 };
                            double zTheta[kMembZones] = { 0.00, 0.26, 0.54, -0.78 };
                            double zW[kMembZones]     = { 0.20, 0.56, 0.16, 0.08 };
                            double zDamp[kMembZones]  = { 0.0,  0.0,  0.0,  0.0 };
                            double holdSec = 0.0;
                            double upperBoost = 1.0;
                            double lowAtten = 1.0;
                            double crackG = 0.0;
                            double impactG = 0.18;
                            double hiExG = 0.0;

                            if (membArticOverride == 0) {
                                // CongaBass: Broad flat-palm center impact -> warm low axisymmetric/fundamental, zero crack!
                                zR[0] = 0.10; zR[1] = 0.26; zR[2] = 0.44; zR[3] = 0.24;
                                zW[0] = 0.90; zW[1] = 0.08; zW[2] = 0.00; zW[3] = 0.02;
                                zDamp[0] = 16.0; zDamp[1] = 5.0; zDamp[2] = 0.0; zDamp[3] = 3.0;
                                holdSec = 0.060;
                                upperBoost = 0.12; // Broad palm averages out short high-frequency wavelengths!
                                lowAtten = 1.35;
                                crackG = 0.0;
                                impactG = 0.22;
                                hiExG = 0.0;
                                membImpactBp.setParams(195.0, 0.95, sampleRate);
                                membSkinCrackBp.setParams(2150.0, 0.90, sampleRate);
                            } else if (membArticOverride == 1) {
                                // CongaOpen: Clean edge/rim finger rebound -> singing upper modes, ZERO post-impact damping!
                                zR[0] = 0.42; zR[1] = 0.64; zR[2] = 0.80; zR[3] = 0.68;
                                zW[0] = 0.06; zW[1] = 0.56; zW[2] = 0.30; zW[3] = 0.08;
                                holdSec = 0.0;
                                upperBoost = 2.05;
                                lowAtten = 0.96;
                                crackG = 0.44;
                                impactG = 0.52;
                                hiExG = 5.2;
                                membImpactBp.setParams(760.0, 0.78, sampleRate);
                                membSkinCrackBp.setParams(2350.0, 0.88, sampleRate);
                            } else if (membArticOverride == 2) {
                                // CongaMuted: Palm + fingers stay pressed -> strong local spatial damping F_damp = -c_hand * v_local!
                                zR[0] = 0.22; zR[1] = 0.50; zR[2] = 0.72; zR[3] = 0.56;
                                zW[0] = 0.42; zW[1] = 0.38; zW[2] = 0.12; zW[3] = 0.08;
                                zDamp[0] = 145.0; zDamp[1] = 190.0; zDamp[2] = 125.0; zDamp[3] = 95.0;
                                holdSec = 0.26;
                                upperBoost = 0.85;
                                lowAtten = 0.92;
                                crackG = 0.14;
                                impactG = 0.38;
                                hiExG = 3.2;
                                membImpactBp.setParams(460.0, 1.05, sampleRate);
                                membSkinCrackBp.setParams(2050.0, 0.95, sampleRate);
                            } else if (membArticOverride == 3) {
                                // CongaSlap: Palm heel chokes center low modes while cupped fingertips whip the rim -> explosive crack + high modes!
                                zR[0] = 0.16; zR[1] = 0.58; zR[2] = 0.85; zR[3] = 0.66;
                                zW[0] = 0.02; zW[1] = 0.16; zW[2] = 0.76; zW[3] = 0.06;
                                zDamp[0] = 165.0; zDamp[1] = 18.0; zDamp[2] = 0.0; zDamp[3] = 12.0;
                                holdSec = 0.13;
                                upperBoost = 4.20;
                                lowAtten = 0.38;
                                crackG = 1.85;
                                impactG = 0.82;
                                hiExG = 8.0;
                                membImpactBp.setParams(1320.0, 0.80, sampleRate);
                                membSkinCrackBp.setParams(2950.0, 1.45, sampleRate);
                            } else {
                                // Auto velocity-coupled multi-region hand articulation (pp=warm Bass/Open -> mf=Open -> ff=punchy Open-Slap!)
                                const double v = lastStrikeVel;
                                const double slapAmt = std::clamp((v - 0.68) / 0.30, 0.0, 1.0);
                                const double bassAmt = std::clamp((0.44 - v) / 0.30, 0.0, 1.0);
                                zR[0] = 0.16 + 0.16 * (1.0 - bassAmt);
                                zR[1] = 0.54 + 0.10 * (1.0 - bassAmt) + strikePosMicroOff * 0.25;
                                zR[2] = std::clamp(0.78 + 0.08 * slapAmt + strikePosMicroOff * 0.25, 0.60, 0.92);
                                zR[3] = 0.60;
                                zW[0] = 0.08 + 0.48 * bassAmt;
                                zW[2] = 0.20 + 0.46 * slapAmt - 0.14 * bassAmt;
                                zW[3] = 0.08;
                                zW[1] = std::max(0.18, 1.0 - zW[0] - zW[2] - zW[3]);
                                // Keep center mute light in auto velocity mode so ff RMS is always strongly louder than pp!
                                zDamp[0] = 20.0 * slapAmt + 8.0 * bassAmt;
                                zDamp[1] = 4.0 * slapAmt;
                                holdSec = (slapAmt > 0.05) ? (0.045 * slapAmt) : (0.03 * bassAmt);
                                upperBoost = 0.75 + 1.65 * v + 1.85 * slapAmt;
                                lowAtten = 1.02 - 0.10 * slapAmt;
                                crackG = 0.16 + 0.55 * v * v + 0.85 * slapAmt;
                                impactG = 0.30 + 0.45 * v;
                                hiExG = 1.4 + 6.5 * v + 8.5 * slapAmt;
                                membImpactBp.setParams(480.0 + 720.0 * v, 0.82, sampleRate);
                                membSkinCrackBp.setParams(2200.0 + 780.0 * slapAmt, 0.78, sampleRate);
                            }

                            // Apply external HandContact zone radii/angles AFTER articulation defaults so external geometry is honored!
                            if (extHandContactActive) {
                                for (int j = 0; j < kMembZones; ++j) {
                                    zR[j]     = extZoneRadius[static_cast<size_t>(j)];
                                    zTheta[j] = extZoneAngle[static_cast<size_t>(j)];
                                }
                                extZonePhiValid = true;
                            }

                            membBuiltInHoldSec = holdSec;
                            cMembSkinCrackGain = crackG;
                            cMembImpactGain = impactG;
                            cMembHiExGain = hiExG;
                            for (int j = 0; j < kMembZones; ++j) {
                                const size_t ji = static_cast<size_t>(j);
                                cMembBuiltInDamp[ji] = zDamp[j];
                                for (int m = 0; m < kMembModes; ++m) {
                                    const size_t mi = static_cast<size_t>(m);
                                    cMembZonePhi[ji][mi] = (besselJ(kMembAzimuthM[mi], kMembBesselZero[mi] * zR[j])
                                                            / kMembBesselPeak[mi])
                                                           * std::cos(static_cast<double>(kMembAzimuthM[mi]) * zTheta[j]);
                                }
                            }
                            for (int m = 0; m < kMembModes; ++m) {
                                const size_t mi = static_cast<size_t>(m);
                                double proj = 0.0;
                                for (int j = 0; j < kMembZones; ++j) {
                                    proj += zW[j] * cMembZonePhi[static_cast<size_t>(j)][mi];
                                }
                                // Keep (1,1) authoritative on Open/Slap; let (0,1) reinforce Bass thump
                                if (m == 2) proj *= (membArticOverride == 0) ? 0.95 : 0.35;
                                if (m == 0) proj *= lowAtten;
                                if (m >= 3) proj *= upperBoost;
                                cMembBesselNorm[mi] = proj;
                            }
                            cachedMembPluckPos = -1.0; // Force recompute if leaving conga mode
                            cachedMembDrumType = -1;
                        } else {
                            // Timpani (kettle air-loaded pitched membrane + felt mallet) vs Taiko (twin head + wooden bachi)
                            const double effPos = std::clamp(exPluckPos + strikePosMicroOff * 0.30, 0.05, 0.50);
                            if (effPos != cachedMembPluckPos || cMembDrumType != cachedMembDrumType || membBuiltInHoldSec != 0.0) {
                                cachedMembPluckPos = effPos;
                                cachedMembDrumType = cMembDrumType;
                                const double rNorm = std::clamp((effPos - 0.05) / 0.45, 0.0, 1.0);
                                // Timpani beating spot r/R ~ 0.65..0.72 excites singing (1,1),(2,1),(3,1) + upper skin modes!
                                const double strikeRadius = isTaiko
                                    ? std::clamp(0.16 + 0.48 * rNorm, 0.14, 0.78)
                                    : std::clamp(0.24 + 0.66 * std::pow(rNorm, 0.46), 0.12, 0.84);
                                for (int m = 0; m < kMembModes; ++m) {
                                    const size_t mi = static_cast<size_t>(m);
                                    cMembBesselNorm[mi] = besselJ(kMembAzimuthM[mi], kMembBesselZero[mi] * strikeRadius)
                                                          / kMembBesselPeak[mi];
                                }
                            }
                            membBuiltInHoldSec = 0.0;
                            cMembBuiltInDamp.fill(0.0);
                            // Broadband felt-mallet / wooden-bachi impact transient & upper-mode velocity pre-emphasis
                            const double v = lastStrikeVel;
                            cMembImpactGain    = isTaiko ? (0.68 + 0.62 * v) : (0.34 + 0.46 * v);
                            cMembSkinCrackGain = isTaiko ? (0.85 + 1.05 * v * v) : (0.10 + 0.36 * v * v);
                            cMembHiExGain      = isTaiko ? (0.30 + 0.65 * v) : (0.32 + 1.15 * v * v);
                            membImpactBp.setParams(isTaiko ? (390.0 + 480.0 * v) : (250.0 + 320.0 * v), 0.78, sampleRate);
                            membSkinCrackBp.setParams(isTaiko ? 1830.0 : 1260.0, 0.85, sampleRate);
                        }

                        cKettleW01 = std::clamp(kTwoPi * (activeHz * kMembModalRatios[2]) / sampleRate, 1.0e-4, 0.40);
                        // Rebounding fingers let the head ring. Held strokes
                        // also lose energy through the local pressure patches.
                        const double congaRtScale = useCongaHand
                            ? ((membArticOverride == 2) ? 0.55
                               : (membArticOverride == 3) ? 0.95
                               : (1.0 + (membArticOverride == 0 ? 1.65 : 2.75) * cMembCongaAmt))
                            : 1.0;
                        const double upperVelBoost = useCongaHand ? 1.0 : isTaiko ? 0.57 : (0.26 + 0.47 * lastStrikeVel);
                        for (int m = 0; m < kMembModes; ++m) {
                            const size_t mi = static_cast<size_t>(m);
                            const double baseRatio = useCongaHand
                                ? ((1.0 - cMembCongaAmt) * kMembModalRatios[mi] + cMembCongaAmt * kCongaModalRatios[mi])
                                : (isTaiko ? (kMembModalRatios[mi] * (1.0 + 0.035 * static_cast<double>(m))) : kMembModalRatios[mi]);
                            const double fMode = activeHz * baseRatio;
                            if (fMode < 0.42 * sampleRate) {
                                const double w = kTwoPi * fMode / sampleRate;
                                cMembOmega[mi] = w;
                                cMembCos[mi] = std::cos(w);
                                cMembSin[mi] = std::sin(w);
                                if (m == 0 || m == 1 || m == 3) {
                                    auto& pair = headPartners[m == 3 ? 2 : mi];
                                    const double split = (m == 0 ? 0.008 : m == 1 ? -0.015 : 0.019)
                                                       * (useCongaHand ? 2.4 : isTaiko ? 2.0 : 1.0);
                                    pair.c = std::cos(w * (1.0 + split));
                                    pair.s = std::sin(w * (1.0 + split));
                                }
                                // The preferred pitch and fifth lose little energy to
                                // kettle compression. Axisymmetric modes decay faster.
                                const double effSlope = useCongaHand ? std::min(slopeScale, 1.05) : slopeScale;
                                const double mSlope = (m < 6)
                                    ? (1.0 + static_cast<double>(m) * 0.28 * effSlope)
                                    : (1.0 + 1.40 * effSlope + static_cast<double>(m - 5) * 0.14 * std::min(effSlope, 1.25));
                                const bool singing = !useCongaHand && !isTaiko && (m == 0 || m == 1);
                                const bool openTone = useCongaHand && membArticOverride == 1 && (m == 1 || m == 3 || m == 4);
                                double sustain = 1.0;
                                if (singing) sustain = m == 0 ? 1.82 : 2.18;
                                else if (openTone) sustain = 1.56;
                                else if (!useCongaHand && (m < 2 || m == 3 || m == 4 || m == 7)) sustain = 1.65;
                                const double mRt60 = std::clamp(baseRt60 * 1.15 * congaRtScale * sustain * kMembDecayScale[mi]
                                                               / std::max(0.65, mSlope), 0.025, singing ? 3.65 : 2.06);
                                cMembRad[mi] = std::exp(-kLn1000 / (mRt60 * sampleRate));
                                // Acoustic radiation efficiency rises above dipole cutoff for upper drumhead modes (m >= 6)
                                const double loading = singing && m == 1 ? 0.60 : 1.0;
                                const double modeW = kMembModalWeights[mi] * (m >= 6 ? upperVelBoost : loading);
                                cMembGain[mi] = modeW;
                                cMembStrikeW[mi] = modeW * cMembBesselNorm[mi];
                            } else {
                                cMembOmega[mi] = 0.0;
                                cMembCos[mi] = 1.0; cMembSin[mi] = 0.0; cMembRad[mi] = muteRad;
                                cMembGain[mi] = 0.0; cMembStrikeW[mi] = 0.0;
                                membRe[mi] = 0.0; membIm[mi] = 0.0;
                            }
                        }
                        // Zero spatial zone shapes on inactive (above-Nyquist) modes and compute active-only norms!
                        if (useCongaHand) {
                            for (int j = 0; j < kMembZones; ++j) {
                                const size_t ji = static_cast<size_t>(j);
                                double n2 = 0.0;
                                for (int m = 0; m < kMembModes; ++m) {
                                    const size_t mi = static_cast<size_t>(m);
                                    if (cMembGain[mi] > 0.0) {
                                        n2 += cMembZonePhi[ji][mi] * cMembZonePhi[ji][mi];
                                    } else {
                                        cMembZonePhi[ji][mi] = 0.0;
                                    }
                                }
                                cMembZoneNorm2[ji] = n2;
                            }
                        } else {
                            for (auto& zPhi : cMembZonePhi) zPhi.fill(0.0);
                            cMembZoneNorm2.fill(0.0);
                        }

                        // Coupled rear sympathetic drumhead for Taiko (strictly passive Cayley coupling via barrel air cavity!)
                        if (isTaiko && activeHz * 0.94 < 0.42 * sampleRate) {
                            const double wRear = kTwoPi * (activeHz * 0.94) / sampleRate;
                            cTaikoRearCos = std::cos(wRear);
                            cTaikoRearSin = std::sin(wRear);
                            const double rearRt60 = std::clamp(baseRt60 * 1.05, 0.06, 1.85);
                            cTaikoRearRad = std::exp(-kLn1000 / (rearRt60 * sampleRate));
                            cTaikoRearHc  = std::tan(0.19 * wRear);
                        } else {
                            cTaikoRearCos = 1.0; cTaikoRearSin = 0.0; cTaikoRearRad = muteRad; cTaikoRearHc = 0.0;
                        }
                    }
                }
            }
        }
        --coeffCountdown;

        // Per-sample smooth delay length updates (eliminates 8-sample vibrato/glide/membrane-drop zippering!)
        // + Energy-coupled nonlinear string tension modulation (passive slew-limited delay shortening ~ LPF(y^2))
        const double rawPeriodNow = sampleRate / activeHz;
        const double tensFrac = std::min(0.012, wgEnergyEnv * (0.024 + 0.014 * stiffness));
        const double effWgPeriod = rawPeriodNow * (1.0 - tensFrac);
        if (runWg) {
            const double maxWgD = static_cast<double>(wgDelay.mask - 4u);
            const double targetWgD  = std::clamp(effWgPeriod - 1.0 - cWgApPhaseDelay - cWgLpPhaseDelay, 2.0, maxWgD);
            const double targetWgDH = std::clamp(effWgPeriod * cPolDetRatio - 1.0 - cWgApPhaseDelayH - cWgLpPhaseDelayH, 2.0, maxWgD);
            if (!wgDelayInit) {
                cWgDelay = targetWgD;
                cWgDelayH = targetWgDH;
                wgDelayInit = true;
            } else {
                constexpr double kMaxDelaySlew = 0.45; // Strictly passive |dD/dn| < 0.5 samp/samp
                cWgDelay  += std::clamp(targetWgD  - cWgDelay,  -kMaxDelaySlew, kMaxDelaySlew);
                cWgDelayH += std::clamp(targetWgDH - cWgDelayH, -kMaxDelaySlew, kMaxDelaySlew);
            }
        }
        if (runSurf) {
            for (int i = 0; i < kSurfaceLines; ++i) {
                const size_t idx = static_cast<size_t>(i);
                const double linePeriodNow = std::max(3.5, rawPeriodNow * cSurfPeriodScale[idx]);
                const double maxSD = static_cast<double>(surfDelays[idx].mask - 4u);
                // Exact causal offset (-1.0) + exact dispersion & 1-pole loop filter phase delay!
                cSurfDelay1[idx] = std::clamp(linePeriodNow - 1.0 - cSurfApPd1[idx] - cSurfLpPd[idx], 2.0, maxSD);
                cSurfDelayN[idx] = std::clamp(linePeriodNow - 1.0 - cSurfApPdN[idx] - cSurfLpPd[idx], 2.0, maxSD);
            }
        }

        const double cavHi = bridgeHpFilter.processHighpass(cavityReturn);
        const double sympSignal = ex.enableSympBridge
            ? (sympSat.process(cavHi * couplingAmount * 0.60 * exSympDriveScale) * 0.22)
            : 0.0;

        // --- Engine A: 1D Dual-Pickup Dispersive String Waveguide ---
        double wgLocalVel = 0.0;
        auto processStringWaveguide = [&](double wgExIn, bool activeDrive, double& outL, double& outR) noexcept {
            outL = 0.0;
            outR = 0.0;
            wgLocalVel = 0.0;
            if (!runWg) {
                if (prevWgRun) {
                    wgDelay.reset(); wgDelayH.reset(); wgPickupDelay.reset();
                    wgLossState = 0.0; wgLossStateH = 0.0;
                    dispX1 = dispY1 = dispX2 = dispY2 = 0.0;
                    dispX1H = dispY1H = dispX2H = dispY2H = 0.0;
                    wgDcBlocker.reset(); wgDcBlockerH.reset();
                    wgRadiationHpL.reset(); wgRadiationHpR.reset();
                    wgPresMidL.reset(); wgPresMidR.reset();
                    wgPresHiL.reset(); wgPresHiR.reset();
                    wgBassTrimLpL.reset(); wgBassTrimLpR.reset();
                    for (auto& mode : steelModes) mode.reset();
                    wgEnergyEnv = 0.0; wgLastOut = 0.0;
                    longAaV = longAaH = longHpfLp = 0.0;
                    longRe.fill(0.0); longIm.fill(0.0);
                    wgDelayInit = false;
                    prevDualPolActive = false;
                    prevLongActive = false;
                    prevWgRun = false;
                }
                return;
            }
            prevWgRun = true;

            const double pPosL = finiteClamp(ex.pickupPosL, 0.04, 0.48, 0.19);
            const double pPosR = finiteClamp(ex.pickupPosR, 0.04, 0.48, 0.29);
            const double wgRead = wgDelay.read(cWgDelay);

            double wgDispersed = wgRead;
            if (cWgUseDisp) {
                const double y1 = flushDenormal(cWgApC * wgRead + dispX1 - cWgApC * dispY1);
                dispX1 = wgRead; dispY1 = y1;
                const double y2 = flushDenormal(cWgApC * y1 + dispX2 - cWgApC * dispY2);
                dispX2 = y1; dispY2 = y2;
                wgDispersed = y2;
            }

            wgLossState = flushDenormal(cWgLossAlpha * wgLossState + (1.0 - cWgLossAlpha) * wgDispersed);

            // Pre-loop DC blocker AC-couples input drive without placing any phase lead inside the feedback loop!
            // Waveguide injection is inherently SR-invariant (no driveSrNorm!).
            const double wgDriveRaw = activeDrive ? (wgExIn * 0.68 + sympSignal * 0.12) : 0.0;
            const double wgDrive = flushDenormal(wgDcBlocker.process(wgDriveRaw));

            double outV = wgLossState;
            double outH = 0.0;
            if (cDualPolActive) {
                const double wgReadH = wgDelayH.read(cWgDelayH);
                double wgDispH = wgReadH;
                if (cWgUseDisp) {
                    const double y1H = flushDenormal(cWgApC * wgReadH + dispX1H - cWgApC * dispY1H);
                    dispX1H = wgReadH; dispY1H = y1H;
                    const double y2H = flushDenormal(cWgApC * y1H + dispX2H - cWgApC * dispY2H);
                    dispX2H = y1H; dispY2H = y2H;
                    wgDispH = y2H;
                }
                wgLossStateH = flushDenormal(cWgLossAlphaH * wgLossStateH + (1.0 - cWgLossAlphaH) * wgDispH);
                // Reciprocal symmetric principal-axis bridge scattering R_b = Q(phi)*diag(gV,gH)*Q(phi)^T
                const double cV = cPolR11 * wgLossState + cPolR12 * wgLossStateH;
                const double cH = cPolR12 * wgLossState + cPolR22 * wgLossStateH;
                const double gC = std::clamp(cWgSteelChar + cWgNylonChar, 0.0, 1.0);
                const double nextV = flushDenormal(cV + wgDrive * (0.88 + 0.08 * gC));
                const double nextH = flushDenormal(cH + wgDrive * (0.44 - 0.10 * gC));
                wgDelay.write(loopSafeClamp(nextV));
                wgDelayH.write(loopSafeClamp(nextH));
                const double instAmp = 0.5 * (std::abs(nextV) + std::abs(nextH));
                wgLastOut = flushDenormal(std::max(instAmp, wgLastOut * tailHoldCoeff));
                outV = cV;
                outH = cH;
                prevDualPolActive = true;
            } else {
                if (prevDualPolActive) {
                    wgDelayH.reset();
                    wgLossStateH = 0.0;
                    dispX1H = dispY1H = dispX2H = dispY2H = 0.0;
                    wgDcBlockerH.reset();
                    prevDualPolActive = false;
                }
                const double wgNext = flushDenormal(wgLossState * cWgGain + wgDrive);
                wgDelay.write(loopSafeClamp(wgNext));
                wgLastOut = flushDenormal(std::max(std::abs(wgNext), wgLastOut * tailHoldCoeff));
            }

            // Update passive energy tracker LPF(y^2) for nonlinear string tension modulation (DC tension glide intact!)
            const double ySq = std::min(outV * outV + outH * outH, 4.0);
            wgEnergyEnv = flushDenormal(wgEnergyCoeff * wgEnergyEnv + (1.0 - wgEnergyCoeff) * ySq);
            wgLocalVel = outV + outH * 0.25;

            // Tier-1 #3: Bank-Sujbert / Kirchhoff-Carrier Longitudinal Phantom Partials
            // Bandlimit outV/outH below <0.22*sr before squaring (alias-free at 1x OS!), HPF at max(350 Hz, 2.5*f0)
            // to extract AC longitudinal force e_AC, and drive 2-mode bass-weighted longitudinal resonator + gentle FF.
            double longOutL = 0.0, longOutR = 0.0;
            if (cLongMix > 1.0e-4) {
                longAaV = flushDenormal(cLongAaAlpha * longAaV + (1.0 - cLongAaAlpha) * outV);
                longAaH = flushDenormal(cLongAaAlpha * longAaH + (1.0 - cLongAaAlpha) * outH);
                const double ySqAa = std::min(longAaV * longAaV + longAaH * longAaH, 4.0);
                longHpfLp = flushDenormal(cLongHpfAlpha * longHpfLp + (1.0 - cLongHpfAlpha) * ySqAa);
                const double eAC = ySqAa - longHpfLp;
                const double lDrive = eAC * srScale;

                double m0 = 0.0, m1 = 0.0;
                for (int lm = 0; lm < 2; ++lm) {
                    const size_t li = static_cast<size_t>(lm);
                    const double re = longRe[li], im = longIm[li], r = cLongRad[li];
                    const double nRe = flushDenormal(loopSafeClamp(r * (cLongCos[li] * re - cLongSin[li] * im) + lDrive * cLongGain[li]));
                    const double nIm = flushDenormal(loopSafeClamp(r * (cLongSin[li] * re + cLongCos[li] * im)));
                    longRe[li] = nRe;
                    longIm[li] = nIm;
                    if (lm == 0) m0 = nRe; else m1 = nRe;
                }
                const double directFf = eAC * 0.22;
                longOutL = (m0 + m1 * 1.18 + directFf) * cLongMix;
                longOutR = (m0 + m1 * 0.82 + directFf) * cLongMix;
                prevLongActive = true;
            } else if (prevLongActive) {
                longAaV = longAaH = longHpfLp = 0.0;
                longRe.fill(0.0);
                longIm.fill(0.0);
                prevLongActive = false;
            }

            // Physical subtractive post-loop stereo pickup comb: y[n] - g_p * y[n - beta_p * N]
            // On acoustic guitars, bridge sensing avoids double-combing H3/H6/H9 (only subtle bridge-wing stereo comb!).
            wgPickupDelay.write(outV);
            const double pickMaxD = static_cast<double>(wgPickupDelay.mask - 4u);
            const double pickL = wgPickupDelay.read(finiteClamp(effWgPeriod * pPosL, 1.5, pickMaxD, 1.5));
            const double pickR = wgPickupDelay.read(finiteClamp(effWgPeriod * pPosR, 1.5, pickMaxD, 1.5));
            const double guitarC = std::clamp(cWgSteelChar + cWgNylonChar, 0.0, 1.0);
            const double effPickCombDepth = 0.62 * (1.0 - 0.50 * guitarC - 0.40 * cWgSteelGuitar);
            const double effPickCombNorm  = 0.94 / std::sqrt(1.0 + effPickCombDepth * effPickCombDepth);
            const double combV_L = (outV - effPickCombDepth * pickL) * effPickCombNorm;
            const double combV_R = (outV - effPickCombDepth * pickR) * effPickCombNorm;

            // Seamless direct bridge-arrival wave + resonant dual-polarization string body + phantom partials!
            // Constructive acoustic bridge coupling of horizontal polarization (avoids mono cancellation so the
            // two-stage decay tail sings warmly in both stereo and mono!).
            const double directBridge = wgDrive * 0.24;
            const double polL = (cWgCommAcoustic > 0.01) ? (outH * (0.28 + 0.16 * cWgCommAcoustic)) : (outH * 0.28);
            const double polR = (cWgCommAcoustic > 0.01) ? (outH * (-0.28 + 0.52 * cWgCommAcoustic)) : (-outH * 0.28);
            double sigL = wgRadiationHpL.processHighpass((combV_L + polL + directBridge + longOutL) * 1.80);
            double sigR = wgRadiationHpR.processHighpass((combV_R + polR + directBridge + longOutR) * 1.80);

            // Acoustic guitar soundboard upper-mid radiation (2..6 kHz) & bass-thud trim (steel dreadnought / nylon spruce)
            if (cWgBassTrimAmt > 1.0e-4) {
                sigL -= wgBassTrimLpL.processLowpass(sigL) * cWgBassTrimAmt;
                sigR -= wgBassTrimLpR.processLowpass(sigR) * cWgBassTrimAmt;
            }
            if (cWgSteelGuitar > 0.0) {
                const double bridge = 0.5 * (sigL + sigR) + 1.25 * wgDrive;
                double body = 0.0;
                for (size_t i = 0; i < steelModes.size(); ++i)
                    body += steelModes[i].processBandpass(bridge) * steelModes[i].k * steelBody[i].gain;
                sigL += cWgSteelGuitar * body;
                sigR += cWgSteelGuitar * body;
            }
            if (cWgPresMidGain > 1.0e-4) {
                sigL += wgPresMidL.processBandpass(sigL) * wgPresMidL.k * cWgPresMidGain;
                sigR += wgPresMidR.processBandpass(sigR) * wgPresMidR.k * cWgPresMidGain;
            }
            if (cWgPresHiGain > 1.0e-4) {
                sigL += wgPresHiL.processBandpass(sigL) * wgPresHiL.k * cWgPresHiGain;
                sigR += wgPresHiR.processBandpass(sigR) * wgPresHiR.k * cWgPresHiGain;
            }
            outL = sigL;
            outR = sigR;
        };

        // --- Engine B: 4-Line Coupled 2D Physical Waveguide Surface (Tine / Plate / Membrane) ---
        double surfLocalVel = 0.0;
        auto processSurfaceWaveguide = [&](double surfExIn, bool activeDrive, double& outL, double& outR) noexcept {
            outL = 0.0;
            outR = 0.0;
            surfLocalVel = 0.0;
            if (!runSurf) {
                if (prevSurfRun) {
                    for (int i = 0; i < kSurfaceLines; ++i) {
                        const size_t idx = static_cast<size_t>(i);
                        surfDelays[idx].reset();
                        surfLoss[idx] = 0.0;
                        surfDispX[idx].fill(0.0); surfDispY[idx].fill(0.0);
                        surfDisp1X[idx] = 0.0; surfDisp1Y[idx] = 0.0;
                        surfDc[idx].reset(); surfSat[idx].reset();
                    }
                    metalRe.fill(0.0); metalIm.fill(0.0);
                    tubeRe = tubeIm = 0.0;
                    plateRe.fill(0.0); plateIm.fill(0.0);
                    membRe.fill(0.0); membIm.fill(0.0);
                    kettlePressure = 0.0;
                    taikoRearRe = taikoRearIm = 0.0;
                    resetDrumRadiation();
                    membSkinCrackBp.reset(); membImpactBp.reset();
                    resetWoodImpact();
                    plateShimmerHp.reset();
                    surfRadHpL.reset(); surfRadHpR.reset();
                    surfTiltHpL.reset(); surfTiltHpR.reset();
                    pickupSatL.reset(); pickupSatR.reset();
                    rhodesHammerThumpBp.reset(); rhodesHammerClickBp.reset();
                    rhodesAmpLpL.reset(); rhodesAmpLpR.reset();
                    rhodesSatL.reset(); rhodesSatR.reset();
                    rhodesDecimL.reset(); rhodesDecimR.reset();
                    surfLastOut = 0.0;
                    prevTineActive = prevTubeActive = prevRhodesActive = prevPlateActive = prevMembActive = false;
                    prevSurfRun = false;
                }
                return;
            }
            prevSurfRun = true;

            std::array<double, kSurfaceLines> reads{};
            for (int i = 0; i < kSurfaceLines; ++i) {
                const size_t idx = static_cast<size_t>(i);
                const double blend = cSurfDispBlend[idx];
                double rVal = 0.0;

                if (blend <= 1.0e-5) {
                    // 1-stage branch only (Tine / Membrane)
                    rVal = surfDelays[idx].read(cSurfDelay1[idx]);
                    if (cSurfUseDisp1[idx]) {
                        const double c1 = cSurfApC1[idx];
                        const double y = flushDenormal(c1 * rVal + surfDisp1X[idx] - c1 * surfDisp1Y[idx]);
                        surfDisp1X[idx] = rVal;
                        surfDisp1Y[idx] = y;
                        rVal = y;
                    }
                } else if (blend >= 1.0 - 1.0e-5) {
                    // Multi-stage branch only (Bronze Plate)
                    rVal = surfDelays[idx].read(cSurfDelayN[idx]);
                    const double cN = cSurfApCN[idx];
                    for (int st = 0; st < cDispStageCount; ++st) {
                        const size_t si = static_cast<size_t>(st);
                        const double y = flushDenormal(cN * rVal + surfDispX[idx][si] - cN * surfDispY[idx][si]);
                        surfDispX[idx][si] = rVal;
                        surfDispY[idx][si] = y;
                        rVal = y;
                    }
                } else {
                    // Phase-aligned strictly passive crossfade between 1-stage and N-stage dispersion!
                    double r1 = surfDelays[idx].read(cSurfDelay1[idx]);
                    if (cSurfUseDisp1[idx]) {
                        const double c1 = cSurfApC1[idx];
                        const double y = flushDenormal(c1 * r1 + surfDisp1X[idx] - c1 * surfDisp1Y[idx]);
                        surfDisp1X[idx] = r1;
                        surfDisp1Y[idx] = y;
                        r1 = y;
                    }
                    double rN = surfDelays[idx].read(cSurfDelayN[idx]);
                    const double cN = cSurfApCN[idx];
                    for (int st = 0; st < cDispStageCount; ++st) {
                        const size_t si = static_cast<size_t>(st);
                        const double y = flushDenormal(cN * rN + surfDispX[idx][si] - cN * surfDispY[idx][si]);
                        surfDispX[idx][si] = rN;
                        surfDispY[idx][si] = y;
                        rN = y;
                    }
                    rVal = (1.0 - blend) * r1 + blend * rN;
                }

                const double a = cSurfAlpha[idx];
                surfLoss[idx] = flushDenormal(a * surfLoss[idx] + (1.0 - a) * rVal);
                reads[idx] = surfLoss[idx];
            }

            // Passive lossless energy-modulated 2-stage 4x4 Givens unitary scattering matrix!
            // von Karman bronze plate shimmer modulates theta(E) via exact unitary Cayley transform:
            // cos(dTheta) = (1-u^2)/(1+u^2), sin(dTheta) = 2u/(1+u^2) => |sc|_2 == |reads|_2 strictly (zero runaway!).
            double cosT = cSurfCos;
            double sinT = cSurfSin;
            double nlU = 0.0;
            const double shimmerScale = plateNlCouplingEnabled ? exPlateShimmerAmt : 0.0;
            if (cPlateNlMix > 0.01 && shimmerScale > 0.01) {
                const double instEnergy = reads[0] * reads[0] + reads[1] * reads[1]
                                        + reads[2] * reads[2] + reads[3] * reads[3];
                nlU = std::tanh(instEnergy * 0.85 * cPlateNlMix * shimmerScale) * 0.52;
                const double u2 = nlU * nlU;
                const double invDen = 1.0 / (1.0 + u2);
                const double dCos = (1.0 - u2) * invDen;
                const double dSin = (2.0 * nlU) * invDen;
                cosT = cSurfCos * dCos - cSurfSin * dSin;
                sinT = cSurfSin * dCos + cSurfCos * dSin;
            }

            const double a0 = cosT * reads[0] - sinT * reads[1];
            const double a1 = sinT * reads[0] + cosT * reads[1];
            const double a2 = cosT * reads[2] - sinT * reads[3];
            const double a3 = sinT * reads[2] + cosT * reads[3];

            const std::array<double, kSurfaceLines> sc = {
                cosT * a0 - sinT * a2,
                cosT * a1 - sinT * a3,
                sinT * a0 + cosT * a2,
                sinT * a1 + cosT * a3
            };

            // Pure feedforward high-passed shimmer tap for the 12-mode bronze plate bank (ZERO loop injection!)
            double plateShimmerTap = 0.0;
            if (nlU > 1.0e-5) {
                const double nlCross = (sc[1] - sc[2] + sc[3] - sc[0]) * (0.5 * nlU);
                plateShimmerTap = plateShimmerHp.processHighpass(nlCross);
            }

            const double spreadAmt = exModalSpread;
            double sL = 0.0, sR = 0.0;
            double energyAcc = 0.0;
            double wgSurfVel = 0.0;

            for (int i = 0; i < kSurfaceLines; ++i) {
                const size_t idx = static_cast<size_t>(i);
                // Pre-loop AC-coupled SR-invariant waveguide injection (no driveSrNorm OS drop, no in-loop DC phase lead!)
                const double rawDrive = activeDrive
                    ? ((surfExIn * 0.30 + sympSignal * 0.12) * cSurfWeight[idx])
                    : 0.0;
                const double lineDrive = flushDenormal(surfDc[idx].process(rawDrive));
                const double nextVal = flushDenormal(sc[idx] * cSurfGain[idx] + lineDrive);
                surfDelays[idx].write(loopSafeClamp(nextVal));
                energyAcc += std::abs(nextVal);
                wgSurfVel += reads[idx] * cSurfWeight[idx] * 0.35;

                const double tap = nextVal * (0.38 + 0.24 * cSurfWeight[idx]);
                if (i == 0) {
                    sL += tap;
                    sR += tap;
                } else {
                    const double sp = (i & 1) ? spreadAmt : -spreadAmt;
                    sL += tap * (1.0 + sp);
                    sR += tap * (1.0 - sp);
                }
            }

            // Helper: PASP Friedlander Bow Friction Coupling for banded metallic/membrane resonators
            // Senses resistive velocity (reArr, 0 deg in-phase with force) for true self-oscillation!
            // Keep intensive bow speed vBow above the Friedlander slip knee independent of bowBandEnv,
            // and scale the extensive coupling force by bowBandEnv so partial morph weights never brake!
            const double bowNoiseSrNorm = cBowNoiseSrNorm;
            auto computeBowInj = [&](const auto& velArr, const auto& gArr) noexcept -> double {
                if (bowBandEnv <= 0.001) return 0.0;
                double vBand = 0.0;
                for (size_t m = 0; m < velArr.size(); ++m) vBand += velArr[m] * gArr[m];
                const double pinkSr = bowBandPink * bowNoiseSrNorm;
                const double vBow = (0.09 + 0.22 * bowBandForce)
                                    * (1.0 + 0.06 * finiteClamp(ex.bowRosinScale, 0.0, 2.5, 1.0) * pinkSr);
                const double dv = vBow - vBand * 0.85;
                const double sl = finiteClamp(ex.bowSlope, 1.5, 14.0, 5.2);
                const double d  = std::abs(dv * sl + finiteClamp(ex.bowOffset, -0.5, 0.5, 0.0)) + 0.75;
                const double rho = std::clamp(1.0 / (d * d * d * d), 0.01, 0.96);
                return (dv * rho + pinkSr * 0.010) * (0.055 * bowBandEnv);
            };

            // Continuous, Gain-Matched 2D Surface Blending:
            //   1. Explicitly Decoupled Bar/Tine Physics (Rhodes Cantilever vs Arch-Undercut Marimba vs Steel Glockenspiel)
            //   2. 24-Mode 4-Tier Nonlinear FvK Bronze Plate / Gong Eigenmodes
            //   3. Air-Loaded Kettledrum / Timpani & Multi-Region Hand-Contact Conga Membrane
            const double tineTotalMix = cRhodesTineMix + cMetalBarMix;
            double tineOutL = 0.0, tineOutR = 0.0;
            double tineVel = 0.0;
            if (tineTotalMix > 0.005) {
                const double bowTineInj = computeBowInj(metalRe, cMetalGain) * (1.0 + 1.25 * (1.0 - cTineBarBlend));
                const double mDrive = activeDrive
                    ? ((surfExIn * 0.0085 + sympSignal * 0.004 + bowTineInj) * srScale)
                    : (bowTineInj * srScale);
                for (int m = 0; m < kMetalModes; ++m) {
                    const size_t mi = static_cast<size_t>(m);
                    const double re = metalRe[mi];
                    const double im = metalIm[mi];
                    const double r = cMetalRad[mi];
                    const double modeEx = (m >= 4 && cRhodesTineMix > 0.05) ? (mDrive * (1.0 + 0.55 * (1.0 - cTineBarBlend))) : mDrive;
                    metalRe[mi] = flushDenormal(loopSafeClamp(r * (cMetalCos[mi] * re - cMetalSin[mi] * im) + modeEx * cMetalGain[mi]));
                    metalIm[mi] = flushDenormal(loopSafeClamp(r * (cMetalSin[mi] * re + cMetalCos[mi] * im)));
                }

                // Acoustically coupled Quarter-Wave Marimba Resonator Tube (strictly passive orthogonal Cayley coupling
                // with frequency-dependent cTubeHc, updated before radiation/velocity readout)
                double tubeOut = 0.0;
                if (cTubeCoup > 0.005 && cTubeHc > 0.0) {
                    const double tRe = flushDenormal(cTubeRad * (cTubeCos * tubeRe - cTubeSin * tubeIm));
                    const double tIm = flushDenormal(cTubeRad * (cTubeSin * tubeRe + cTubeCos * tubeIm));
                    const double hC = cTubeHc;
                    const double h2 = hC * hC;
                    const double invD = 1.0 / (1.0 + h2);
                    const double b0 = metalRe[0];
                    const double bNext = ((1.0 - h2) * b0 - 2.0 * hC * tRe) * invD;
                    const double tNext = (2.0 * hC * b0 + (1.0 - h2) * tRe) * invD;
                    metalRe[0] = flushDenormal(loopSafeClamp(bNext));
                    tubeRe = flushDenormal(loopSafeClamp(tNext));
                    tubeIm = tIm;
                    tubeOut = tubeRe * (cTubeRadGain * cTubeCoup);
                    prevTubeActive = true;
                } else if (prevTubeActive) {
                    tubeRe = tubeIm = 0.0;
                    prevTubeActive = false;
                }

                // Vintage Tine mechanical Tine (mode 0) <-> Tone-Bar (mode 1) passive orthogonal Cayley coupling
                // Produces authentic two-stage Rhodes strike-to-sustain warmth & subtle mechanical beating!
                if (cRhodesTineMix > 0.005 && cRhodesTonebarHc > 0.0) {
                    const double hR = cRhodesTonebarHc;
                    const double h2 = hR * hR;
                    const double invD = 1.0 / (1.0 + h2);
                    // Reciprocal quadrature coupling. Both complex states
                    // rotate together and their total squared norm is preserved.
                    const double c = (1.0 - h2) * invD;
                    const double g = 2.0 * hR * invD;
                    const double v0 = metalRe[0], v1 = metalRe[1];
                    const double x0 = metalIm[0], x1 = metalIm[1];
                    metalRe[0] = flushDenormal(loopSafeClamp(c * v0 - g * x1));
                    metalRe[1] = flushDenormal(loopSafeClamp(c * v1 - g * x0));
                    metalIm[0] = flushDenormal(loopSafeClamp(c * x0 + g * v1));
                    metalIm[1] = flushDenormal(loopSafeClamp(c * x1 + g * v0));
                }

                double mL = 0.0, mR = 0.0;
                double rhLowL = 0.0, rhLowR = 0.0;
                double xDispL = 0.0, xDispR = 0.0;
                double bellVelL = 0.0, bellVelR = 0.0;
                const bool useRhodes2x = (cRhodesTineMix > 0.005 && sampleRate < 88200.0);
                double rhLowMidL = 0.0, rhLowMidR = 0.0;
                double xMidL = 0.0, xMidR = 0.0;
                double bellMidL = 0.0, bellMidR = 0.0;
                for (int m = 0; m < kMetalModes; ++m) {
                    const size_t mi = static_cast<size_t>(m);
                    // Above the tube passband short flexural waves radiate
                    // directly from the bar. Keep this out of hammer feedback.
                    const double rad = (m == 3) ? 1.0 + 1.60 * cBarUndercut : ((m < 2) ? cBarFundRad : 1.0);
                    const double nRe = metalRe[mi];
                    const double nIm = metalIm[mi];
                    const double sp = (m == 0) ? 0.0 : ((m & 1) ? spreadAmt : -spreadAmt);
                    mL += nRe * rad * (1.0 + sp);
                    mR += nRe * rad * (1.0 - sp);
                    // The coil primarily sees the tine. Sense the bar weakly,
                    // without changing the mechanical force feedback.
                    const double sense = (m == 1 && cRhodesTineMix > 0.005) ? 0.10 : 1.0;
                    if (m < 4) {
                        rhLowL += nRe * sense * (1.0 + sp);
                        rhLowR += nRe * sense * (1.0 - sp);
                        // Quadrature displacement x ~ im / ratio_m (keep 17.55x tip ping outside nonlinear dipole to prevent HF aliasing!)
                        const double disp = nIm * sense * cMetalInvRatio[mi];
                        xDispL += disp * (1.0 + sp);
                        xDispR += disp * (1.0 - sp);
                    } else {
                        bellVelL += nRe * (1.0 + sp);
                        bellVelR += nRe * (1.0 - sp);
                    }
                    if (useRhodes2x) {
                        // Exact continuous-time sinusoid evaluation at half-step t = n - 0.5 (zero linear-interp droop!)
                        const double hRe = nRe * cMetalHalfCos[mi] + nIm * cMetalHalfSin[mi];
                        const double hIm = nIm * cMetalHalfCos[mi] - nRe * cMetalHalfSin[mi];
                        if (m < 4) {
                            rhLowMidL += hRe * sense * (1.0 + sp);
                            rhLowMidR += hRe * sense * (1.0 - sp);
                            const double hDisp = hIm * sense * cMetalInvRatio[mi];
                            xMidL += hDisp * (1.0 + sp);
                            xMidR += hDisp * (1.0 - sp);
                        } else {
                            bellMidL += hRe * (1.0 + sp);
                            bellMidR += hRe * (1.0 - sp);
                        }
                    }
                    tineVel += nRe * cMetalGain[mi];
                    energyAcc += std::abs(nRe) * 0.35;
                }

                // Dipole coil voltage follows the time derivative of flux.
                // Evaluate the preamp at both phases before decimation at 1x.
                double rhL = 0.0, rhR = 0.0;
                if (cRhodesTineMix > 0.005) {
                    const double hammerSrc = activeDrive ? (surfExIn * 0.72) : 0.0;
                    const double rubberThump = rhodesHammerThumpBp.processBandpass(hammerSrc) * rhodesHammerThumpBp.k * 1.24;
                    const double tipClick    = rhodesHammerClickBp.processBandpass(hammerSrc) * rhodesHammerClickBp.k * (0.18 + 0.67 * lastStrikeVel);
                    const double hammerSound = (rubberThump + tipClick) * (0.35 + 0.65 * hammerThumpEnv);

                    const double d2 = cBarPickupDist * cBarPickupDist;
                    const double offset = 0.56 * cBarPickupOffset;
                    const double offset2 = offset * offset;
                    const double bass = std::clamp((240.0 - activeHz) / 152.0, 0.0, 1.0);
                    // A long bass tine has more travel, so give it a wider
                    // useful range before its motion crosses the pole.
                    const double excursion = (0.16 + 1.24 * lastStrikeVel * lastStrikeVel) * (1.0 - 0.31 * bass);
                    auto pickup = [&](AdaaTanh& amp, double x, double velocity, double bell) noexcept {
                        // q is the signed distance from the pole in units of resting
                        // offset. Differentiate 1/(d² + offset² q²), including the
                        // tanh derivative, then normalize by the at-rest gradient.
                        const double th = std::tanh(x * excursion);
                        const double q = 1.45 * th - 1.0;
                        const double flux = (d2 + offset2) / (d2 + offset2 * q * q);
                        const double grad = -q * flux * flux * (1.0 - th * th);
                        return amp.process((velocity * grad + bell * 0.56) * 0.72) * 2.10;
                    };
                    double tL = 0.0, tR = 0.0;
                    if (useRhodes2x) {
                        const double midL = pickup(rhodesSatL, xMidL, rhLowMidL, bellMidL);
                        const double midR = pickup(rhodesSatR, xMidR, rhLowMidR, bellMidR);
                        tL = rhodesDecimL.process(midL, pickup(rhodesSatL, xDispL, rhLowL, bellVelL));
                        tR = rhodesDecimR.process(midR, pickup(rhodesSatR, xDispR, rhLowR, bellVelR));
                    } else {
                        tL = pickup(rhodesSatL, xDispL, rhLowL, bellVelL);
                        tR = pickup(rhodesSatR, xDispR, rhLowR, bellVelR);
                    }

                    const double shortTine = std::clamp((activeHz - 560.0) / 720.0, 0.0, 1.0);
                    const double outputGain = 0.42 + 0.22 * lastStrikeVel * lastStrikeVel + 0.14 * shortTine;
                    rhL = rhodesAmpLpL.processLowpass(tL * outputGain + hammerSound * 0.25) * cBarMagPickup;
                    rhR = rhodesAmpLpR.processLowpass(tR * outputGain + hammerSound * 0.25) * cBarMagPickup;
                    prevRhodesActive = true;
                } else if (prevRhodesActive) {
                    rhodesHammerThumpBp.reset(); rhodesHammerClickBp.reset();
                    rhodesAmpLpL.reset(); rhodesAmpLpR.reset();
                    rhodesSatL.reset(); rhodesSatR.reset();
                    rhodesDecimL.reset(); rhodesDecimR.reset();
                    prevRhodesActive = false;
                }

                // Pure Acoustic Free-Free Bar path (Arch-Undercut Rosewood Marimba + Tube / Euler-Bernoulli Steel Glockenspiel)
                // ZERO magnetic pickup distortion; adds early rosewood bar impact radiation on Marimba!
                double woodTap = 0.0;
                const bool woodRinging = marimbaWoodBp.s1 != 0.0 || marimbaWoodBp.s2 != 0.0
                                      || marimbaShearBp.s1 != 0.0 || marimbaShearBp.s2 != 0.0;
                if (cBarUndercut > 0.05) {
                    if (activeDrive || woodRinging) {
                        const double woodSrc = activeDrive ? surfExIn * cBarUndercut : 0.0;
                        const double core = lastStrikeVel * lastStrikeVel;
                        woodTap = marimbaWoodBp.processBandpass(woodSrc) * (0.033 + 0.045 * core)
                                + marimbaShearBp.processBandpass(woodSrc) * (0.031 + 0.065 * core);
                    }
                } else if (woodRinging) {
                    resetWoodImpact();
                }
                const double barGain = (1.40 - 0.14 * cBarUndercut - 0.09 * cWoodBlend) * cBarAcousticRad;
                const double barL = mL * barGain + tubeOut * cBarAcousticRad + (surfExIn * 0.016 + woodTap) * cBarAcousticRad;
                const double barR = mR * barGain + tubeOut * cBarAcousticRad + (surfExIn * 0.016 + woodTap) * cBarAcousticRad;

                tineOutL = rhL * cRhodesTineMix + barL * cMetalBarMix;
                tineOutR = rhR * cRhodesTineMix + barR * cMetalBarMix;
                prevTineActive = true;
            } else if (prevTineActive) {
                metalRe.fill(0.0); metalIm.fill(0.0);
                tubeRe = tubeIm = 0.0;
                resetWoodImpact();
                rhodesHammerThumpBp.reset(); rhodesHammerClickBp.reset();
                rhodesAmpLpL.reset(); rhodesAmpLpR.reset();
                rhodesSatL.reset(); rhodesSatR.reset();
                rhodesDecimL.reset(); rhodesDecimR.reset();
                prevTineActive = prevTubeActive = prevRhodesActive = false;
            }

            // 24-Mode 4-Tier Hammered Bronze Plate / Gong Eigenmode bank + Foppl-von Karman Energy-Conserving Bloom Cascade
            // Tier 0 (0..5) -> Tier 1 (6..11) -> Tier 2 (12..17) -> Tier 3 (18..23):
            // Coupling OFF (shimmerScale == 0 || !plateNlCouplingEnabled): strictly linear uncoupled modal decay!
            // Coupling ON: genuine delayed low->high modal energy transfer (E_high grows while E_low drains, E_total[n] <= E_total[n-1])
            //              + strictly norm-preserving unitary Givens bronze shimmer modulation!
            double plateOutL = 0.0, plateOutR = 0.0;
            double plateVel = 0.0;
            if (cPlateNlMix > 0.005) {
                const double effShimmer = plateNlCouplingEnabled ? shimmerScale : 0.0;
                const double bowPlateInj = computeBowInj(plateRe, cPlateGain) * 1.35;
                // Keep plateShimmerTap strictly as feedforward output radiation (ZERO unreciprocated waveguide->modal injection!)
                const double pDrive = activeDrive
                    ? ((surfExIn * 0.0085 + sympSignal * 0.003 + bowPlateInj) * srScale)
                    : (bowPlateInj * srScale);

                // Compute total modal energy for strictly norm-preserving Berger Cayley nonlinear frequency shift
                double eTotPlate = 0.0;
                if (effShimmer > 1.0e-4) {
                    for (int m = 0; m < kPlateModes; ++m) {
                        const size_t mi = static_cast<size_t>(m);
                        eTotPlate += plateRe[mi] * plateRe[mi] + plateIm[mi] * plateIm[mi];
                    }
                }
                const double bergerFrac = (eTotPlate > 1.0e-7 && effShimmer > 1.0e-4)
                    ? std::min(0.028, 0.024 * effShimmer * eTotPlate) : 0.0;

                // Bending of the dished plate modulates local curvature. Sample
                // two independent low-mode projections before advancing any mode.
                // The bounded phase perturbation shares the Berger rotation and
                // therefore cannot add modal energy, even during a hard strike.
                const double flex = (effShimmer > 0.0 && eTotPlate > 1.0e-9)
                    ? effShimmer / std::sqrt(0.012 + eTotPlate) : 0.0;
                const double bendA = (plateIm[0] - plateIm[2] + plateIm[4]) * flex;
                const double bendB = (plateIm[1] + plateIm[3] - plateIm[5]) * flex;
                const double bend[4] = { -bendA - bendB, bendA - bendB, bendB - bendA, bendA + bendB };
                double eTier[4] = {};
                for (int m = 0; m < kPlateModes; ++m) {
                    const size_t mi = static_cast<size_t>(m);
                    double re = plateRe[mi];
                    double im = plateIm[mi];
                    if (flex > 0.0 && cPlateOmega[mi] > 0.0) {
                        const double depth = (m < 6) ? 0.0 : (m < 12) ? 0.045 : 0.32;
                        const double shift = bergerFrac * (1.0 + 0.03 * m) + depth * bend[m & 3];
                        const double margin = 0.44 * kTwoPi - cPlateOmega[mi];
                        const double u = 0.5 * std::clamp(shift * cPlateOmega[mi], -0.46, std::min(0.46, margin));
                        const double u2 = u * u;
                        const double invDen = 1.0 / (1.0 + u2);
                        const double cCay = (1.0 - u2) * invDen;
                        const double sCay = (2.0 * u) * invDen;
                        const double bRe = cCay * re - sCay * im;
                        const double bIm = sCay * re + cCay * im;
                        re = bRe;
                        im = bIm;
                    }
                    const double r = cPlateRad[mi];
                    plateRe[mi] = flushDenormal(loopSafeClamp(r * (cPlateCos[mi] * re - cPlateSin[mi] * im) + pDrive * cPlateGain[mi]));
                    plateIm[mi] = flushDenormal(loopSafeClamp(r * (cPlateSin[mi] * re + cPlateCos[mi] * im)));
                    eTier[m / 6] += plateRe[mi] * plateRe[mi] + plateIm[mi] * plateIm[mi];
                }

                // 4-Tier Strictly Energy-Conserving FvK Nonlinear Donor Cascade (0..5 -> 6..11 -> 12..17 -> 18..23)
                // Exact continuous-time SR-invariant transfer rates + unitary bronze cross-mode shimmer modulation!
                if (effShimmer > 1.0e-4 && eTotPlate > 1.0e-12) {
                    const double dt = 1.0 / sampleRate;
                    // Cubic/quadratic FvK amplitude thresholds: pp stays warm & clear, ff cascades slowly into blooming bronze roar!
                    static constexpr double kTierThresh[3]  = { 0.0065, 0.0022, 0.0007 };
                    static constexpr double kTierRateSec[3] = { 6.8, 2.1, 3.2 }; // transfer rates in 1/s

                    for (int t = 0; t < 3; ++t) {
                        // Ratios ascend and all weights are positive. If the
                        // first receiver is above cutoff, the tier is silent.
                        if (eTier[t] > kTierThresh[t] && cPlateGain[(t + 1) * 6] > 0.0) {
                            const double excess = eTier[t] - kTierThresh[t];
                            const double fracExcess = excess / (eTier[t] + 1.0e-12);
                            const double eta = std::min(0.012, -std::expm1(-kTierRateSec[t] * effShimmer * fracExcess * dt));
                            const double gDrain = std::sqrt(std::max(0.0, 1.0 - eta));
                            for (int m = t * 6; m < (t + 1) * 6; ++m) {
                                const size_t mi = static_cast<size_t>(m);
                                plateRe[mi] *= gDrain;
                                plateIm[mi] *= gDrain;
                            }
                            const double dE = 0.98 * eta * eTier[t]; // 0.98 strictly guarantees E_total[n] <= E_total[n-1]!
                            // Cross-mode donor-weighted distribution normalized so sum(perRecv) == dE identically
                            double wSum = 0.0;
                            double wMod[6] = {};
                            const double phaseWeight = 0.35 / (eTier[t] * 0.25 + 1.0e-9);
                            for (int k = 0; k < 6; ++k) {
                                const size_t ri = static_cast<size_t>((t + 1) * 6 + k);
                                if (cPlateGain[ri] <= 0.0) continue;
                                const size_t dA = static_cast<size_t>(t * 6 + k);
                                const size_t dB = static_cast<size_t>(t * 6 + ((k + 2) % 6));
                                const double w = 0.65 + phaseWeight * std::abs(plateRe[dA] * plateRe[dB] + plateIm[dA] * plateIm[dB]);
                                wMod[k] = w;
                                wSum += w;
                            }
                            const double invWSum = (wSum > 1.0e-12) ? (1.0 / wSum) : 0.0;
                            for (int k = 0; k < 6; ++k) {
                                const size_t mi = static_cast<size_t>((t + 1) * 6 + k);
                                if (cPlateGain[mi] <= 0.0 || wMod[k] <= 0.0) continue;
                                const double perRecv = dE * (wMod[k] * invWSum);
                                const double a2 = plateRe[mi] * plateRe[mi] + plateIm[mi] * plateIm[mi];
                                if (a2 > 1.0e-18) {
                                    const double scM = std::sqrt((a2 + perRecv) / a2);
                                    plateRe[mi] *= scM;
                                    plateIm[mi] *= scM;
                                } else {
                                    const double sgn = (plateRe[mi - 6u] >= 0.0) ? 1.0 : -1.0;
                                    plateRe[mi] = sgn * std::sqrt(a2 + perRecv);
                                    plateIm[mi] = 0.0;
                                }
                            }
                            eTier[t + 1] += dE;
                        }
                    }

                    // Strictly norm-preserving SR-invariant Givens bronze shimmer cross-modulation (Tiers 1..3)
                    // Modulated by live low-frequency bending waves -> rich swirling tam-tam shimmer instead of static synth chord!
                    // Scatter upper modes on the moving, asymmetric rim. The
                    // rotation rate scales with mode spacing and local motion.
                    for (int m = 6; m < kPlateModes; m += 2) {
                        const size_t iA = static_cast<size_t>(m);
                        const size_t iB = static_cast<size_t>(m + 1);
                        if (cPlateGain[iA] <= 0.0 || cPlateGain[iB] <= 0.0) continue;
                        const size_t lowIdx = static_cast<size_t>((m >> 1) % 6);
                        const double gap = cPlateOmega[iB] - cPlateOmega[iA];
                        const double motion = plateRe[lowIdx] + plateRe[lowIdx + 6];
                        const double theta = std::clamp(1.25 * gap * motion * flex, -0.10, 0.10);
                        if (std::abs(theta) > 1.0e-9) {
                            // Exact norm-preserving Cayley unitary rotation (cg^2 + sg^2 == 1 identically, 0 transcendentals!)
                            const double t = 0.5 * theta;
                            const double t2 = t * t;
                            const double invD = 1.0 / (1.0 + t2);
                            const double cg = (1.0 - t2) * invD;
                            const double sg = (2.0 * t) * invD;
                            const double rA = plateRe[iA], rB = plateRe[iB];
                            const double xA = plateIm[iA], xB = plateIm[iB];
                            plateRe[iA] = flushDenormal(cg * rA - sg * rB);
                            plateRe[iB] = flushDenormal(sg * rA + cg * rB);
                            plateIm[iA] = flushDenormal(cg * xA - sg * xB);
                            plateIm[iB] = flushDenormal(sg * xA + cg * xB);
                        }
                    }
                }

                double pL = 0.0, pR = 0.0;
                for (int m = 0; m < kPlateModes; ++m) {
                    const size_t mi = static_cast<size_t>(m);
                    // High-frequency bronze plate radiation weighting
                    const double radW = (m < 3) ? 0.48 : (m < 12) ? 1.38 : (m < 18) ? 1.20 : 0.68;
                    const double nRe = plateRe[mi] * radW;
                    const double sp = (m == 0) ? 0.0 : ((m & 1) ? spreadAmt : -spreadAmt);
                    pL += nRe * (1.0 + sp);
                    pR += nRe * (1.0 - sp);
                    plateVel += plateRe[mi] * cPlateGain[mi];
                    energyAcc += std::abs(plateRe[mi]) * 0.16;
                }
                plateOutL = (pL * 0.82 + plateShimmerTap * 0.28) * cPlateNlMix;
                plateOutR = (pR * 0.82 - plateShimmerTap * 0.28) * cPlateNlMix;
                prevPlateActive = true;
            } else if (prevPlateActive) {
                plateRe.fill(0.0);
                plateIm.fill(0.0);
                plateShimmerHp.reset();
                prevPlateActive = false;
            }

            // Tier-2 #3 + Chimera v2: Coupled 16-Mode Spatial Bessel Membrane (Timpani / Taiko / Conga)
            // Modes 0..5 preserve Audit 01/03 semantics: 0=(1,1), 1=(2,1), 2=(0,1)[kettle], 3=(3,1), 4=(4,1), 5=(0,2)[kettle]
            // Modes 6..15: upper circular membrane overtones up to 8.85x (Timpani) / 14.8x (Conga)!
            double membOutL = 0.0, membOutR = 0.0;
            double membVel = 0.0;
            if (cMembModalMix > 0.005) {
                const double dt = 1.0 / sampleRate;
                if (membStrikeElapsedSec == 0.0) {
                    const auto seed = ex.humanize > 1.0e-4
                        ? static_cast<uint64_t>((10.0 + bowBandPink) * 1.0e8) : 0ULL;
                    skinRng.seed(seed);
                    skinPhase = 0.0;
                    skinPrev = skinRng.nextBipolar();
                    skinNext = skinRng.nextBipolar();
                }
                membStrikeElapsedSec = std::min(10.0, membStrikeElapsedSec + dt);
                const double rawExNow = activeDrive ? surfExIn : 0.0;
                membDriveLp = flushDenormal(cMembDriveLpAlpha * membDriveLp + (1.0 - cMembDriveLpAlpha) * rawExNow);
                const double surfExHi = (rawExNow != 0.0) ? (rawExNow - membDriveLp) : 0.0;
                // Gate broadband skin impact pre-emphasis to the physical strike window (hammerThumpEnv, ~8.5 ms)
                // so struck drums get full rim/skin crack while sustained Bow/Reed+Membrane stays gain-balanced!
                const double impGate  = std::clamp(hammerThumpEnv * 1.45, 0.0, 1.0);
                const double mDrive   = activeDrive ? ((surfExIn * 0.0125 + sympSignal * 0.004) * srScale) : 0.0;
                const double mDriveHi = (activeDrive && rawExNow != 0.0 && impGate > 1.0e-4)
                    ? ((surfExHi * cMembHiExGain * impGate * 0.0125) * srScale) : 0.0;

                // Physical displacement/strain tension pitch shift: T(t) = T_0 * (1 + k_s * int |grad u|^2 dA)
                // Implemented via exact norm-preserving unitary Cayley rotation (c^2 + s^2 == 1 identically -> Audit 01 exact!)
                double eMembStrain = 0.0;
                if (cMembTensK > 1.0e-4) {
                    for (int m = 0; m < kMembModes; ++m) {
                        const size_t mi = static_cast<size_t>(m);
                        eMembStrain += membRe[mi] * membRe[mi] + membIm[mi] * membIm[mi];
                    }
                }
                // Properly calibrated to true modal energy scale (peak ~1..2, sustain ~0.1..0.4):
                // Timpani ff peaks +20..+35ct at 0..25ms and settles <+8ct by 50..80ms (fixes T5 44ct offset!);
                // Conga ff bends +40..+75ct on strike and settles <+12ct in sustain!
                const double tensCoeff = (cMembCongaAmt > 0.35) ? 0.014 : 0.0075;
                const double tensShiftFrac = (eMembStrain > 1.0e-9 && cMembTensK > 1.0e-4)
                    ? std::min(0.10, std::sqrt(1.0 + cMembTensK * tensCoeff * eMembStrain) - 1.0)
                    : 0.0;

                // Split step 1: unitary tension-shift rotation + strictly contractive damped free modal rotation + strike drive.
                // Gate external 4-zone HandContact drive strictly on Conga so external hand forces never leak into Timpani/Taiko!
                const bool useExtConga = extHandContactActive && cMembIsConga && curIsConga;
                const double effExtCrack = useExtConga ? extSkinCrackDrive : 0.0;
                for (int m = 0; m < kMembModes; ++m) {
                    const size_t mi = static_cast<size_t>(m);
                    double re = membRe[mi];
                    double im = membIm[mi];
                    if (tensShiftFrac > 1.0e-7 && cMembOmega[mi] > 0.0) {
                        const double u = std::tan(std::min(0.18, 0.5 * tensShiftFrac * cMembOmega[mi]));
                        const double u2 = u * u;
                        const double invDen = 1.0 / (1.0 + u2);
                        const double cCay = (1.0 - u2) * invDen;
                        const double sCay = (2.0 * u) * invDen;
                        const double rRe = cCay * re - sCay * im;
                        const double rIm = sCay * re + cCay * im;
                        re = rRe;
                        im = rIm;
                    }
                    double zoneInj = 0.0;
                    if (useExtConga && cMembGain[mi] > 0.0) {
                        for (int j = 0; j < kMembZones; ++j) {
                            const size_t ji = static_cast<size_t>(j);
                            zoneInj += extZoneForce[ji] * kHandProjection[ji][mi] * cMembZonePhi[ji][mi];
                        }
                        zoneInj *= cMembGain[mi] * (membArticOverride == 2 ? 0.017 : 0.009) * srScale;
                    }
                    // Keep Audit 01 axisymmetric kettle modes (2=(0,1), 5=(0,2)) & fundamental (0) on pure uncolored mDrive
                    const double baseDrive = (useExtConga && m == 0) ? (mDrive * 0.45) : mDrive;
                    const double modeDrive = (m == 0 || m == 2 || m == 5) ? baseDrive : (mDrive + mDriveHi);
                    const double r = cMembRad[mi];
                    const double nRe = flushDenormal(loopSafeClamp(r * (cMembCos[mi] * re - cMembSin[mi] * im)
                                                                   + modeDrive * cMembStrikeW[mi] + zoneInj));
                    const double nIm = flushDenormal(loopSafeClamp(r * (cMembSin[mi] * re + cMembCos[mi] * im)));
                    if (m == 0 || m == 1 || m == 3) {
                        auto& pair = headPartners[m == 3 ? 2 : mi];
                        if (cMembGain[mi] > 0.0) {
                            const double decay = r * r;
                            const double p = decay * (pair.c * pair.re - pair.s * pair.im);
                            pair.im = flushDenormal(decay * (pair.s * pair.re + pair.c * pair.im));
                            pair.re = flushDenormal(loopSafeClamp(p + modeDrive * cMembStrikeW[mi] + zoneInj));
                        } else {
                            pair.re = pair.im = 0.0;
                        }
                    }
                    membRe[mi] = nRe;
                    membIm[mi] = nIm;
                }

                // Split step 1b: Selective Spatial Hand Damping (F_damp = -c_hand * v_local projected back onto modes!)
                // Exact continuous-time rank-1 matrix exponential exp(-c_j * dt * phi_j phi_j^T):
                // Strictly passive (||v_next||_2 <= ||v||_2 unconditionally) and 100% SR-invariant!
                const bool applyBuiltInDamp = (!useExtConga && cMembIsConga && curIsConga && membBuiltInHoldSec > 0.0
                                               && membStrikeElapsedSec < membBuiltInHoldSec);
                if (useExtConga || applyBuiltInDamp) {
                    const double holdFade = applyBuiltInDamp
                        ? std::clamp(1.0 - 0.55 * (membStrikeElapsedSec / std::max(0.01, membBuiltInHoldSec)), 0.25, 1.0)
                        : 1.0;
                    for (int j = 0; j < kMembZones; ++j) {
                        const size_t ji = static_cast<size_t>(j);
                        const double cHand = useExtConga ? extZoneDamp[ji] : (cMembBuiltInDamp[ji] * holdFade);
                        const double n2 = cMembZoneNorm2[ji];
                        if (cHand <= 1.0e-5 || n2 <= 1.0e-9) continue;
                        double vLoc = 0.0;
                        for (int m = 0; m < kMembModes; ++m) {
                            const size_t mi = static_cast<size_t>(m);
                            if (cMembGain[mi] <= 0.0) continue;
                            vLoc += cMembZonePhi[ji][mi] * membRe[mi];
                        }
                        const double beta = -std::expm1(-cHand * dt * n2) / n2;
                        const double scale = beta * vLoc;
                        for (int m = 0; m < kMembModes; ++m) {
                            const size_t mi = static_cast<size_t>(m);
                            if (cMembGain[mi] <= 0.0) continue;
                            membRe[mi] = flushDenormal(membRe[mi] - scale * cMembZonePhi[ji][mi]);
                        }
                    }
                }

                // Split step 2: vent-damped kettle air pressure p_k followed by an exact orthogonal
                // Cayley transform coupling p_k with the axisymmetric (0,1) & (0,2) velocity subspace.
                // Since Q^T Q = I and ||D||_2 = max(r_m, cKettleVentAlpha) < 1, ||Q D||_2 < 1 unconditionally!
                const double pFree = cKettleVentAlpha * kettlePressure;
                const double kCoup = 0.48 * cKettleW01;
                const double h01 = (cMembGain[2] > 0.0) ? (0.5 * kCoup * 0.72) : 0.0;
                const double h02 = (cMembGain[5] > 0.0) ? (-0.5 * kCoup * 0.22) : 0.0;
                const double hSq = h01 * h01 + h02 * h02;
                if (hSq > 0.0) {
                    const double s = h01 * membRe[2] + h02 * membRe[5];
                    const double invDen = 1.0 / (1.0 + hSq);
                    const double pNext = ((1.0 - hSq) * pFree + 2.0 * s) * invDen;
                    const double pSum  = 2.0 * (pFree + s) * invDen;
                    membRe[2] = flushDenormal(loopSafeClamp(membRe[2] - h01 * pSum));
                    membRe[5] = flushDenormal(loopSafeClamp(membRe[5] - h02 * pSum));
                    kettlePressure = flushDenormal(loopSafeClamp(pNext));
                } else {
                    kettlePressure = flushDenormal(pFree);
                }

                // Split step 2b: Coupled rear sympathetic membrane for double-headed Taiko (strictly passive Cayley!)
                double taikoRearOut = 0.0;
                if (cTaikoRearHc > 0.0) {
                    const double rRe = flushDenormal(cTaikoRearRad * (cTaikoRearCos * taikoRearRe - cTaikoRearSin * taikoRearIm));
                    const double rIm = flushDenormal(cTaikoRearRad * (cTaikoRearSin * taikoRearRe + cTaikoRearCos * taikoRearIm));
                    const double hT = cTaikoRearHc;
                    const double h2 = hT * hT;
                    const double invD = 1.0 / (1.0 + h2);
                    const double pNow = kettlePressure;
                    kettlePressure = flushDenormal(loopSafeClamp(((1.0 - h2) * pNow - 2.0 * hT * rRe) * invD));
                    taikoRearRe    = flushDenormal(loopSafeClamp((2.0 * hT * pNow + (1.0 - h2) * rRe) * invD));
                    taikoRearIm    = rIm;
                    taikoRearOut   = taikoRearRe * 1.85;
                } else if (taikoRearRe != 0.0 || taikoRearIm != 0.0) {
                    taikoRearRe = taikoRearIm = 0.0;
                }

                double kL = 0.0, kR = 0.0;
                for (int m = 0; m < kMembModes; ++m) {
                    const size_t mi = static_cast<size_t>(m);
                    if (cMembGain[mi] <= 0.0) continue;
                    // Acoustic radiation efficiency grows above piston/dipole cutoff for upper drumhead modes
                    const double radW = (m < 6) ? 1.0 : (1.12 + 0.14 * static_cast<double>(m - 5));
                    double nRe = membRe[mi] * radW;
                    if (m == 0 || m == 1 || m == 3) {
                        const double other = headPartners[m == 3 ? 2 : mi].re;
                        nRe = 0.94 * nRe + (m == 0 ? 0.16 : 0.32) * other;
                        if (cMembDrumType == 1) nRe *= m == 0 ? 1.74 : 0.81;
                        if (cMembIsConga && membArticOverride == 3 && m == 0) nRe *= 0.35;
                    }
                    const double sp = (kMembAzimuthM[mi] == 0) ? 0.0 : ((m & 1) ? spreadAmt * 0.55 : -spreadAmt * 0.55);
                    kL += nRe * (1.0 + sp);
                    kR += nRe * (1.0 - sp);
                    membVel += membRe[mi] * cMembStrikeW[mi];
                    energyAcc += std::abs(membRe[mi]) * 0.22;
                }

                // Broadband skin impact & rim slap crack radiation (gated cleanly to strike transient!)
                double skinTransient = 0.0;
                double shellDrive = 0.0;
                const bool barrel = cMembDrumType == 1;
                if ((activeDrive && impGate > 1.0e-4) || effExtCrack > 1.0e-7 || skinScatter > 0.0
                    || membImpactBp.s1 != 0.0 || membImpactBp.s2 != 0.0
                    || membSkinCrackBp.s1 != 0.0 || membSkinCrackBp.s2 != 0.0) {
                    const double impSrc = activeDrive ? ((surfExIn * 0.45 + surfExHi * 1.45) * impGate) : 0.0;
                    // Radiated noise follows compression, including the delay
                    // between heel and tips. It never drives the modal bank.
                    const double contact = useExtConga
                        ? (0.28 * extZoneForce[0] + extZoneForce[1] + extZoneForce[2] + 1.55 * effExtCrack)
                        : (std::abs(rawExNow) * impGate * (0.19 + 0.40 * cMembSkinCrackGain));
                    // The unresolved short waves lose coherence over a few
                    // round trips. Their pressure dies away after separation.
                    skinScatter = std::max(contact, skinScatter * skinDecay);
                    if (skinScatter < 1.0e-8) skinScatter = 0.0;
                    // Coherent radiation saturates as the contact patch spreads.
                    skinPhase += std::min(1.0, 18000.0 * dt);
                    if (skinPhase >= 1.0) {
                        skinPhase -= 1.0;
                        skinPrev = skinNext;
                        skinNext = skinRng.nextBipolar();
                    }
                    const double grain = std::lerp(skinPrev, skinNext, skinPhase);
                    const double rough = 0.38 * grain * skinScatter / (1.0 + 0.48 * skinScatter);
                    const double scatter = drumRad.roughness;
                    const double impSig = membImpactBp.processBandpass(impSrc * cMembImpactGain + scatter * rough * 6.0)
                                        * membImpactBp.k * 0.32;
                    const double crackSrc = (activeDrive ? (surfExHi * impGate) : 0.0) * cMembSkinCrackGain * 1.25
                                          + effExtCrack * 1.5 + scatter * rough * (1.5 + 2.7 * cMembSkinCrackGain);
                    const double crackSig = membSkinCrackBp.processBandpass(crackSrc) * membSkinCrackBp.k * 0.46;
                    skinTransient = (impSig + crackSig) * drumRad.impact;
                    shellDrive = (useExtConga ? (extZoneForce[0] + extZoneForce[1] + extZoneForce[2])
                                              : rawExNow * impGate) + 2.0 * rough;
                    // Scatter a little head motion into the cavity while the
                    // high modes lose phase coherence after the mallet lifts.
                    if (!cMembIsConga && skinScatter > 0.0) {
                        const double diffuse = std::sqrt(skinScatter / (1.0 + skinScatter));
                        shellDrive += grain * diffuse * (kL + kR) * (barrel ? 1.65 : 0.78);
                    }
                }

                const double cavity = drumAir.processBandpass(shellDrive);
                const double wall = drumWall.processBandpass(shellDrive);
                skinTransient += drumRad.air * cavity + drumRad.wall * wall;
                // On an open stroke, approximate the first displacement-dependent
                // correction to radiated volume velocity (area times velocity).
                // Quadrature x*v produces an octave without DC or feedback into
                // the head. Bound its amplitude and fade it before Nyquist.
                if (cMembIsConga && membArticOverride == 1) {
                    const double v = membRe[0], x = membIm[0];
                    const double margin = std::clamp((0.20 - cMembOmega[0] / kTwoPi) * 20.0, 0.0, 1.0);
                    skinTransient += margin * 1.60 * x * v / (1.0 + 5.0 * (x * x + v * v));
                }
                const double kettleBody = kettlePressure * (0.16 + 0.10 * (1.0 - cMembCongaAmt)) + taikoRearOut;
                const double radiation = cMembModalMix * drumRad.gain;
                membOutL = (kL * 0.92 + kettleBody + skinTransient) * radiation;
                membOutR = (kR * 0.92 + kettleBody + skinTransient) * radiation;
                prevMembActive = true;
            } else if (prevMembActive) {
                membRe.fill(0.0);
                membIm.fill(0.0);
                kettlePressure = 0.0;
                taikoRearRe = taikoRearIm = 0.0;
                resetDrumRadiation();
                membSkinCrackBp.reset();
                membImpactBp.reset();
                prevMembActive = false;
            }

            // Smoothly combine 4-line waveguide surface + Tine/Bar + Bronze Plate + Kettledrum Membrane!
            const double wgSuppress = std::clamp(tineTotalMix * 0.96 + cPlateNlMix * 1.12 + cMembModalMix * 0.88, 0.0, 0.96);
            sL = sL * (1.0 - wgSuppress) + tineOutL + plateOutL + membOutL;
            sR = sR * (1.0 - wgSuppress) + tineOutR + plateOutR + membOutR;
            surfLocalVel = wgSurfVel * (1.0 - wgSuppress) + tineVel * tineTotalMix + plateVel * cPlateNlMix + membVel * cMembModalMix;
            surfLastOut = flushDenormal(std::max(energyAcc * 0.25, surfLastOut * tailHoldCoeff));

            // ZERO pickup saturation on acoustic bars (free-free marimba/glockenspiel) or hand conga!
            if (cPickupDrive > 1.01 && cRhodesTineMix < 0.08 && cBarFreeFree < 0.10) {
                sL = pickupSatL.process(sL * cPickupDrive) * cPickupNorm;
                sR = pickupSatR.process(sR * cPickupDrive) * cPickupNorm;
            }

            sL = surfRadHpL.processHighpass(sL);
            sR = surfRadHpR.processHighpass(sR);

            const double tiltAmt = std::clamp((exRadiationTilt - 0.35) * 0.65, -0.25, 0.65);
            if (std::abs(tiltAmt) > 1.0e-4) {
                sL += surfTiltHpL.processHighpass(sL) * tiltAmt;
                sR += surfTiltHpR.processHighpass(sR) * tiltAmt;
            }

            outL = sL * 0.82;
            outR = sR * 0.82;
        };

        double wgOutL = 0.0, wgOutR = 0.0;
        double surfOutL = 0.0, surfOutR = 0.0;
        double outL = 0.0, outR = 0.0;

        if (topo == 1 && enWg && enSurf) {
            // Series: String Waveguide -> 2D Surface Waveguide
            processStringWaveguide(exciterIn, true, wgOutL, wgOutR);
            const double wgMono = 0.5 * (wgOutL + wgOutR);
            processSurfaceWaveguide(wgMono * 1.45 + exciterIn * 0.12, true, surfOutL, surfOutR);
            outL = surfOutL * 0.95;
            outR = surfOutR * 0.95;
        } else if (topo == 2 && enWg && enSurf) {
            // Series: 2D Surface Waveguide -> String Waveguide
            processSurfaceWaveguide(exciterIn, true, surfOutL, surfOutR);
            const double sMono = 0.5 * (surfOutL + surfOutR);
            processStringWaveguide(sMono * 1.35 + exciterIn * 0.14, true, wgOutL, wgOutR);
            outL = wgOutL * 0.95;
            outR = wgOutR * 0.95;
        } else {
            // Parallel (default) or single-engine solo
            const bool driveWg   = enWg && (!enSurf || wString > 1.0e-4);
            const bool driveSurf = enSurf && (!enWg || wSurface > 1.0e-4);
            processStringWaveguide(exciterIn, driveWg, wgOutL, wgOutR);
            processSurfaceWaveguide(exciterIn, driveSurf, surfOutL, surfOutR);

            if (enWg && enSurf) {
                outL = wString * wgOutL + wSurface * surfOutL;
                outR = wString * wgOutR + wSurface * surfOutR;
            } else if (enWg) {
                outL = wgOutL;
                outR = wgOutR;
            } else if (enSurf) {
                outL = surfOutL;
                outR = surfOutR;
            }
        }

        const double effResMidGain = (cResMidGain < 1.0 && wString > 0.5 && cWgSteelChar > 1.0e-4)
            ? (1.0 + (cResMidGain - 1.0) * (1.0 - 0.72 * cWgSteelChar))
            : cResMidGain;
        if (std::abs(effResMidGain - 1.0) > 0.005) {
            outL += resMidEqL.processBandpass(outL) * resMidEqL.k * (effResMidGain - 1.0);
            outR += resMidEqR.processBandpass(outR) * resMidEqR.k * (effResMidGain - 1.0);
        }

        // Tier-1 #1: Clean local strike/bow surface velocity across String, Bar/Tine, Plate & Membrane modes
        double localVel = 0.0;
        if (topo == 1 && enWg && enSurf) {
            localVel = wgLocalVel;
        } else if (topo == 2 && enWg && enSurf) {
            localVel = surfLocalVel;
        } else if (enWg && enSurf) {
            localVel = wString * wgLocalVel + wSurface * surfLocalVel;
        } else if (enWg) {
            localVel = wgLocalVel;
        } else if (enSurf) {
            localVel = surfLocalVel;
        }
        lastResVel = std::clamp(localVel, -2.5, 2.5);
        return {
            outL,
            outR,
            0.5 * (std::abs(wgOutL) + std::abs(wgOutR)),
            0.5 * (std::abs(surfOutL) + std::abs(surfOutR))
        };
    }
};

} // namespace chimerax::dsp
