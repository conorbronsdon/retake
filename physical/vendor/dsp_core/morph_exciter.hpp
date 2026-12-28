#pragma once
#include "cubic_delay.hpp"
#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "performance/percussion_performer.hpp"
#include "zdf_svf.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace chimerax::dsp {

// High-Fidelity 2D XY Morphing Physical Exciter:
//   (0,0) PLUCK  |  (1,0) BOW
//   (0,1) BREATH |  (1,1) REED
// Pure physical modeling exciters:
// - PLUCK : Zero-DC mechanical hammer/pick impulse + broadband snap
// - BOW   : PolyBLEP Helmholtz stick-slip saw/tri + rosin + 2x ADAA1 friction
// - BREATH: Silky pink-air chiff + twin pitch-tracked flute/choir air jet
// - REED  : Nonlinear pressure-coupled woodwind/brass/harmonium reed valve
//           (PolyBLEP asymmetric reed pulse + resonator pressure feedback + 2x ADAA1 valve + tonguing)
struct MorphExciter {
    double sampleRate = 48000.0;
    XorShift64 rng;
    ZdfSvf toneFilter;
    ZdfSvf exHpfFilter;
    ZdfSvf exMidEqFilter;
    ZdfSvf strikeToneFilter;
    ZdfSvf strikeHpfFilter;
    ZdfSvf strikeMidEqFilter;
    ZdfSvf bowHpFilter;
    ZdfSvf reedHpFilter;
    ZdfSvf breathFilter1;
    ZdfSvf breathFilter2;
    ZdfSvf pluckFilter;
    ZdfSvf commutedBody1; // Commuted soundboard A0 Helmholtz air mode (~102 Hz)
    ZdfSvf commutedBody2; // Commuted soundboard T(1,1) main top mode (~204 Hz)
    ZdfSvf commutedBody3; // Commuted soundboard B1 back/rib mode (~288 Hz)
    ZdfSvf commutedBody4; // Commuted soundboard T(2,1) cross-dipole (~412 Hz)
    ZdfSvf nailTapBp;     // Tactile classical fingernail / plectrum release click (~2450 Hz)
    ZdfSvf pickScrapeBp;  // Organic fingernail/plectrum winding-scrape transient bandpass
    ZdfSvf woundScrapeBp; // Dedicated wound bass string (E2..G3) coil-catch scrape bandpass
    ZdfSvf steelContactBp;
    double steelContact = 0.0;
    ZdfSvf steelPresBp;   // Crisp steel-string plectrum/spruce upper-mid presence bandpass (2.8..5.5 kHz)
    ZdfSvf nylonNailBp;   // Organic classical fingernail release click bandpass (~2.9 kHz)
    CubicDelayLine pickCombDelay; // PASP Pick-Position Feedforward Comb H_beta(z)

    // Optional Phase 2 articulation hook (backward-compatible; default inactive uses ExpertParams smoothly)
    struct PluckArticulationOverride {
        bool active = false;
        double pickStiffness = 0.5; // 0 = soft flesh/nylon, 1 = stiff flatpick/steel
        double pickAngle = 0.0;     // -1..+1 pick/nail edge angle
        double releaseSpeed = 1.0;  // 0.4..2.5 contact-to-release speed multiplier
        double woundBias = -1.0;    // <0 = auto from pitch, 0..1 explicit wound-string contact
        bool steelString = false;
        double stringGain = 1.0;
    } pluckArtic;

    [[nodiscard]] static inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    void setPluckArticulation(double pickStiffness, double pickAngle,
                              double releaseSpeed = 1.0, double woundBias = -1.0) noexcept {
        pluckArtic.active = true;
        pluckArtic.steelString = false;
        pluckArtic.pickStiffness = finiteClamp(pickStiffness, 0.0, 1.0, 0.5);
        pluckArtic.pickAngle = finiteClamp(pickAngle, -1.0, 1.0, 0.0);
        pluckArtic.releaseSpeed = finiteClamp(releaseSpeed, 0.4, 2.5, 1.0);
        pluckArtic.woundBias = std::isfinite(woundBias) ? std::clamp(woundBias, -1.0, 1.0) : -1.0;
    }

    void setSteelPluck(double stiffness, double angle, double speed, double winding, double gain) noexcept {
        setPluckArticulation(stiffness, angle, speed, winding);
        pluckArtic.steelString = true;
        steelContactBp.reset();
        pluckArtic.stringGain = finiteClamp(gain, 0.5, 1.5, 1.0);
        // Start on the zero of the contact ramp even on humanized low notes.
        pulsePhase = 0.0;
    }

    void clearPluckArticulation() noexcept {
        pluckArtic.active = false;
    }

    // Tier-1 #2: Gated 32-tap SR-invariant Commuted Velvet-Noise SFIR (replaces commutedBody5..6, 0 multiplies!)
    static constexpr int kCommVnTaps = 32;
    static constexpr std::array<double, kCommVnTaps> kCommVnTimesMs = {
        0.28, 0.54, 0.91, 1.24, 1.68, 2.03, 2.49, 2.88,
        3.34, 3.71, 4.19, 4.62, 5.05, 5.47, 5.93, 6.38,
        6.92, 7.48, 8.11, 8.69, 9.35, 9.97, 10.64, 11.28,
        11.96, 12.67, 13.41, 14.12, 14.88, 15.65, 16.49, 17.38
    };
    static constexpr std::array<int8_t, kCommVnTaps> kCommVnSigns = {
        +1, -1, +1, -1, -1, +1, -1, +1,
        +1, -1, -1, +1, +1, -1, +1, -1,
        -1, +1, +1, -1, +1, -1, -1, +1,
        -1, +1, -1, +1, +1, -1, -1, +1
    };
    std::vector<double> commVnBuf;
    uint32_t commVnMask = 0;
    uint32_t commVnWriteIdx = 0;
    uint32_t commVnValid = 0;
    int commVnRemaining = 0;
    int commVnMaxSamples = 1;
    std::array<uint32_t, kCommVnTaps> commVnOffsets{};
    double commVnLp = 0.0;
    double commVnHpLp = 0.0;
    double commVnLpAlpha = 0.5;
    double commVnHpAlpha = 0.95;

    // Optional Phase 2 mallet contact profile hook (backward-compatible; default inactive -> Audit 07 bit-exact!)
    struct MalletProfile {
        bool active = false;
        double alpha = 2.25;      // Hunt-Crossley exponent (3.2 soft yarn .. 1.5 hard steel/wood)
        double mass = 1.0;        // Relative mallet mass
        double contactMs = 1.5;   // Nominal contact duration at v0=1 (ms)
    } malletProfile;

    void setMalletProfile(double alpha, double mass, double contactMs) noexcept {
        malletProfile.active = true;
        malletProfile.alpha = finiteClamp(alpha, 1.3, 3.8, 2.25);
        malletProfile.mass = finiteClamp(mass, 0.35, 3.0, 1.0);
        malletProfile.contactMs = finiteClamp(contactMs, 0.30, 8.0, 1.5);
        hammerProfileDirty = true;
    }

    void clearMalletProfile() noexcept {
        malletProfile.active = false;
        hammerProfileDirty = true;
    }
    bool hammerActive = false;
    bool hammerContacted = false;
    bool hammerCoeffsInit = false;
    bool hammerProfileDirty = false;
    double hammerDelta = 0.0;
    double hammerVel = 0.0;
    double hammerV0 = 0.8;
    double hammerPsi = 0.0;
    double hammerTimeSec = 0.0;
    double cHammerAlpha = 2.25;
    double cHammerMH = 1.15;
    double cHammerK = 1.0e10;
    double cHammerSqrtHalfKAlpha1 = 1.0e5;
    double cHammerLambda = 0.25;
    double cYarnPeakSec = 0.00042;
    XorShift64 yarnRng;
    int yarnTick = 0;
    double yarnPrev = 0.0, yarnNext = 0.0;

    // Tier-1 #7: SR-Invariant Cook PhISEM Poisson Micro-Collisions
    double phisemContGrain = 0.0;
    double phisemContEnv = 0.0;
    double phisemPickGrain = 0.0;
    double phisemPickDecay = 0.95;
    double cPhisemContDecay = 0.98;
    AdaaTanh bowFriction;
    AdaaTanh reedValve;
    AdaaTanh pluckSat;

    double pk0 = 0.0, pk1 = 0.0, pk2 = 0.0;
    double pkA0 = 0.99, pkA1 = 0.95, pkA2 = 0.70;

    double prevSlip = 0.0;
    double prevReedP = 0.0;
    double bowWarmLp = 0.0;
    double bowCatchEnv = 0.0;
    double bowCatchCoeff = 0.999;
    double driftPhase2 = 0.0;
    double vibDriftPhase = 0.0;
    OuDrift ouSlow;        // ~0.95 Hz 1/f phrase breath/bow pressure & pitch wander
    OuDrift ouMed;         // ~4.4 Hz physiological hand/diaphragm motor micro-tremor
    OuDrift ouFast;        // ~26 Hz air-stream eddy turbulence & horsehair rosin grit
    double lastPitchDriftCents = 0.0;
    double lastTimbreDrift = 0.0;
    double lastAirGust = 1.0;
    double noteVibRateMult = 1.0;
    double noteVibDelayMult = 1.0;
    double pulsePhase = 1.0;
    double pluckBurstPhase = 1.0;  // Pitch- & time-bounded organic EKS pluck release phase
    double plectrumPhase = 1.0;    // Fast tactile pick/finger contact envelope
    double pluckBurstEnv = 0.0;    // Exponential organic pluck-release burst envelope (zero plastic step!)
    double pluckBurstDecay = 0.99;
    double scrapeEnv = 0.0;        // Short finger/plectrum winding-scrape envelope (~1.8 ms)
    double scrapeDecay = 0.99;
    double contactPhase = 1.0;     // Finite-duration finger/pick contact-and-release phase [0..1]
    double notePluckPosOff = 0.0;  // Per-note organic pluck position variation (0 when humanize=0)
    double notePickAngle = 0.0;    // Per-note pick/nail angle variation (0 when humanize=0)
    double noteReleaseSpeed = 1.0; // Per-note release speed variation (1 when humanize=0)
    double notePluckPolSign = 1.0; // Subtle organic finger-flesh/nail release asymmetry
    double noteMalletHardOff = 0.0;     // Per-strike mallet/hand hardness micro-variation (0 when humanize=0)
    double noteMalletContactMult = 1.0; // Per-strike mallet contact duration multiplier (1 when humanize=0)
    uint32_t noteStrokeCount = 0;  // Alternating stroke/finger parity for natural repeated notes

    [[nodiscard]] double getNoteStrikePosOffset() const noexcept { return notePluckPosOff; }
    [[nodiscard]] double getNoteStrikeAngle() const noexcept { return notePickAngle; }
    double lastVibRatio = 1.0;
    double lastPink = 0.0;
    double lastBowDrift = 1.0;
    double lastPluckSig = 0.0;
    double lastStrike = 0.0;       // Filtered strike/pluck bus (HPF -> Mid EQ -> Tone LP, unweighted by wPluck)
    double lastPickDirLp = 0.0;
    double lastDynLvlLp = 0.0;     // PASP Fig. 9.2 H_L(z) stage 1 dynamic-level lowpass
    double lastDynLvlLp2 = 0.0;    // Stage 2 dynamic-level smoothing (eliminates white-noise hiss!)
    double lastStringDcX = 0.0;
    double lastStringDcY = 0.0;

    double pluckEnv = 0.0;
    double clickEnv = 0.0;
    double sustainEnv = 0.0;
    double reedEnv = 0.0;
    double vibDelayEnv = 0.0;
    double pluckDecayCoeff = 0.99;
    double clickDecayCoeff = 0.99;
    double sustainAttCoeff = 0.99;
    double sustainRelCoeff = 0.99;
    double reedAttCoeff = 0.99;
    double reedRelCoeff = 0.99;
    double vibDelayCoeff = 0.999;

    bool gate = false;
    bool inAttack = false;
    bool prevPluckActive = false;
    double velocity = 1.0;
    double noteHz = 220.0;
    double oscPhase = 0.0;
    double vibPhase = 0.0;
    double driftPhase = 0.0;
    double lastEnvDisplay = 0.0;
    int envCoeffCountdown = 0;
    double curExHpfHz = 20.0;
    double curExMidHz = 1200.0;
    double curExMidGain = 1.0;

    // Bit-exact value-change caches (invalidated in reset() & updateRates() for 0.000e+00 determinism)
    double cSrNormNoise = 1.0;
    double cStringDcR = 0.995;
    double cBurstRiseStep = 1.0 / 48.0;
    double cFretEven = 1.0;
    double cVelPow15 = 1.0;
    double cachedAttackMs = -1.0;
    double cachedDecayMs = -1.0;
    double cachedReleaseMs = -1.0;
    double cachedExHpfHz = -1.0;
    double cachedExMidHz = -1.0;
    double cachedExMidDb = 1.0e9;
    double cachedPhisemTauSec = -1.0;
    double cachedVibDepthCents = -1.0;
    double cachedVibDepthRatio = 0.0;
    double cachedScrapeHz = -1.0;
    double cachedWoundScrapeHz = -1.0;
    double cachedSteelPresHz = -1.0;
    double cachedPickDir = 1.0e9;
    double cachedPickDirA = 0.0;
    double cachedDynTone = -1.0;
    double cachedDynRl = 0.0;
    double cachedBowWarmHz = -1.0;
    double cachedBowWarmA = 0.0;
    double cachedBowHpHz = -1.0;
    double cachedReedHpHz = -1.0;
    double cachedEffTone = -1.0;
    int eksCombDrain = 0;

    void prepare(double sr, uint64_t seedVal = 0x123456789ABCDEF0ULL) noexcept {
        sampleRate = finiteClamp(sr, 8000.0, 768000.0, 48000.0);
        rng.seed(seedVal);
        pickCombDelay.prepare(static_cast<uint32_t>(std::ceil(sampleRate / 25.0)) + 32u);
        uint32_t vnSize = 64u;
        const uint32_t vnNeeded = static_cast<uint32_t>(std::ceil(sampleRate * 0.022)) + 16u;
        while (vnSize < vnNeeded) vnSize <<= 1u;
        commVnBuf.assign(vnSize, 0.0);
        commVnMask = vnSize - 1u;
        updateRates();
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = finiteClamp(sr, 8000.0, 768000.0, 48000.0);
        updateRates();
        updatePitchFilters();
    }

    void invalidateCaches() noexcept {
        cachedAttackMs = -1.0;
        cachedDecayMs = -1.0;
        cachedReleaseMs = -1.0;
        cachedExHpfHz = -1.0;
        cachedExMidHz = -1.0;
        cachedExMidDb = 1.0e9;
        cachedPhisemTauSec = -1.0;
        cachedVibDepthCents = -1.0;
        cachedVibDepthRatio = 0.0;
        cachedScrapeHz = -1.0;
        cachedWoundScrapeHz = -1.0;
        cachedSteelPresHz = -1.0;
        cachedPickDir = 1.0e9;
        cachedPickDirA = 0.0;
        cachedDynTone = -1.0;
        cachedDynRl = 0.0;
        cachedBowWarmHz = -1.0;
        cachedBowWarmA = 0.0;
        cachedBowHpHz = -1.0;
        cachedReedHpHz = -1.0;
        cachedEffTone = -1.0;
    }

    void updatePitchFilters() noexcept {
        breathFilter1.setParams(std::clamp(noteHz, 80.0, 0.42 * sampleRate), 5.0, sampleRate);
        breathFilter2.setParams(std::clamp(noteHz * 2.0, 160.0, 0.42 * sampleRate), 4.0, sampleRate);
        pluckFilter.setParams(std::clamp(noteHz * (6.0 + 6.0 * velocity), 900.0, 0.44 * sampleRate), 0.707, sampleRate);
        const double initBowHp = std::clamp(noteHz * 1.15, 95.0, 0.40 * sampleRate);
        bowHpFilter.setParams(initBowHp, 0.707, sampleRate);
        cachedBowHpHz = initBowHp;
        const double initReedHp = std::clamp(noteHz * 0.92, 65.0, 0.40 * sampleRate);
        reedHpFilter.setParams(initReedHp, 0.707, sampleRate);
        cachedReedHpHz = initReedHp;
        cFretEven = std::clamp(std::pow(220.0 / std::max(noteHz, 65.0), 0.22), 0.78, 1.32);
    }

    void setNoteHz(double hz) noexcept {
        noteHz = finiteClamp(hz, 20.0, 0.45 * sampleRate, 220.0);
        updatePitchFilters();
    }

    void updateRates() noexcept {
        clickDecayCoeff = std::exp(-1.0 / (0.0016 * sampleRate));
        pluckDecayCoeff = std::exp(-1.0 / (0.0060 * sampleRate));
        sustainAttCoeff = std::exp(-1.0 / (0.140 * sampleRate));
        sustainRelCoeff = std::exp(-1.0 / (0.095 * sampleRate));
        reedAttCoeff    = std::exp(-1.0 / (0.022 * sampleRate));
        reedRelCoeff    = std::exp(-1.0 / (0.055 * sampleRate));
        vibDelayCoeff   = std::exp(-1.0 / (0.340 * sampleRate));
        bowCatchCoeff   = std::exp(-1.0 / (0.048 * sampleRate));

        pkA0 = std::exp(-kTwoPi * 70.0   / sampleRate);
        pkA1 = std::exp(-kTwoPi * 520.0  / sampleRate);
        pkA2 = std::exp(-kTwoPi * 3200.0 / sampleRate);
        // Luthier acoustic guitar soundboard modes (PASP §8.7 Commuted Synthesis, alternating polarity)
        commutedBody1.setParams(102.0, 7.5, sampleRate); // + A0 Helmholtz soundhole air
        commutedBody2.setParams(204.0, 8.5, sampleRate); // - T(1,1) main spruce top plate
        commutedBody3.setParams(288.0, 9.0, sampleRate); // + B1 back/side coupled resonance
        commutedBody4.setParams(412.0, 9.5, sampleRate); // - T(2,1) cross-grain dipole
        // Precompute SR-invariant 32-tap commuted Velvet-Noise SFIR ring indices
        if (commVnMask > 4u) {
            const uint32_t maxOff = commVnMask - 2u;
            for (int i = 0; i < kCommVnTaps; ++i) {
                const size_t idx = static_cast<size_t>(i);
                const uint32_t off = static_cast<uint32_t>(std::llround(kCommVnTimesMs[idx] * 0.001 * sampleRate));
                commVnOffsets[idx] = std::clamp(off, 1u, maxOff);
            }
            commVnMaxSamples = static_cast<int>(commVnOffsets[kCommVnTaps - 1] + 8u);
        } else {
            commVnOffsets.fill(1u);
            commVnMaxSamples = 1;
        }
        commVnLpAlpha = std::exp(-kTwoPi * std::min(6800.0, 0.42 * sampleRate) / sampleRate);
        commVnHpAlpha = std::exp(-kTwoPi * 460.0 / sampleRate);
        phisemPickDecay = std::exp(-1.0 / (0.00028 * sampleRate));
        cPhisemContDecay = std::exp(-1.0 / (0.00075 * sampleRate));
        nailTapBp.setParams(3800.0, 2.4, sampleRate);     // Crisp <1ms nail/plectrum contact click (3.8 kHz)
        pickScrapeBp.setParams(3200.0, 1.8, sampleRate);
        woundScrapeBp.setParams(2600.0, 1.6, sampleRate);
        steelPresBp.setParams(3900.0, 1.15, sampleRate);
        steelContactBp.setParams(3150.0, 0.92, sampleRate);
        nylonNailBp.setParams(2850.0, 1.7, sampleRate);
        scrapeDecay = std::exp(-1.0 / (0.00115 * sampleRate));
        pluckBurstDecay = std::exp(-1.0 / (0.0032 * sampleRate));
        ouSlow.prepare(sampleRate, 0.95);
        ouMed.prepare(sampleRate, 4.4);
        ouFast.prepare(sampleRate, 26.0);
        cSrNormNoise = std::sqrt(sampleRate / 48000.0);
        cStringDcR = std::exp(-kTwoPi * 35.0 / sampleRate);
        cBurstRiseStep = 1.0 / (0.0010 * sampleRate);
        invalidateCaches();
    }

    void reset() noexcept {
        toneFilter.reset();
        exHpfFilter.reset();
        exMidEqFilter.reset();
        strikeToneFilter.reset();
        strikeHpfFilter.reset();
        strikeMidEqFilter.reset();
        bowHpFilter.reset();
        reedHpFilter.reset();
        breathFilter1.reset();
        breathFilter2.reset();
        pluckFilter.reset();
        commutedBody1.reset();
        commutedBody2.reset();
        commutedBody3.reset();
        commutedBody4.reset();
        commVnWriteIdx = 0;
        commVnValid = 0;
        commVnRemaining = 0;
        commVnLp = 0.0;
        commVnHpLp = 0.0;
        hammerActive = false;
        hammerContacted = false;
        hammerCoeffsInit = false;
        hammerProfileDirty = false;
        hammerDelta = 0.0;
        hammerVel = 0.0;
        hammerV0 = 0.8;
        hammerPsi = 0.0;
        hammerTimeSec = 0.0;
        phisemContGrain = 0.0;
        phisemContEnv = 0.0;
        phisemPickGrain = 0.0;
        nailTapBp.reset();
        pickScrapeBp.reset();
        woundScrapeBp.reset();
        steelPresBp.reset();
        steelContactBp.reset();
        steelContact = 0.0;
        nylonNailBp.reset();
        pickCombDelay.reset();
        eksCombDrain = 0;
        bowFriction.reset();
        reedValve.reset();
        pluckSat.reset();
        pk0 = pk1 = pk2 = 0.0;
        prevSlip = 0.0;
        prevReedP = 0.0;
        bowWarmLp = 0.0;
        bowCatchEnv = 0.0;
        driftPhase2 = 0.0;
        vibDriftPhase = 0.0;
        ouSlow.reset(0.0);
        ouMed.reset(0.0);
        ouFast.reset(0.0);
        lastPitchDriftCents = 0.0;
        lastTimbreDrift = 0.0;
        lastAirGust = 1.0;
        noteVibRateMult = 1.0;
        noteVibDelayMult = 1.0;
        pulsePhase = 1.0;
        pluckBurstPhase = 1.0;
        plectrumPhase = 1.0;
        pluckBurstEnv = 0.0;
        scrapeEnv = 0.0;
        contactPhase = 1.0;
        notePluckPosOff = 0.0;
        notePickAngle = 0.0;
        noteReleaseSpeed = 1.0;
        notePluckPolSign = 1.0;
        noteMalletHardOff = 0.0;
        noteMalletContactMult = 1.0;
        noteStrokeCount = 0;
        lastVibRatio = 1.0;
        lastPink = 0.0;
        lastBowDrift = 1.0;
        lastPluckSig = 0.0;
        lastStrike = 0.0;
        lastPickDirLp = 0.0;
        lastDynLvlLp = 0.0;
        lastDynLvlLp2 = 0.0;
        lastStringDcX = 0.0;
        lastStringDcY = 0.0;
        pluckEnv = 0.0;
        clickEnv = 0.0;
        sustainEnv = 0.0;
        reedEnv = 0.0;
        vibDelayEnv = 0.0;
        gate = false;
        inAttack = false;
        prevPluckActive = false;
        oscPhase = 0.0;
        vibPhase = 0.0;
        driftPhase = 0.0;
        lastEnvDisplay = 0.0;
        envCoeffCountdown = 0;
        cVelPow15 = velocity * std::sqrt(velocity);
        eksCombDrain = 0;
        invalidateCaches();
    }

    void noteOn(double freqHz, double vel, double stochVibPhase = 0.0,
                double stochVibRateMult = 1.0, double stochVibDelayMult = 1.0,
                double humanize = 0.0) noexcept {
        const double safeFreq = finiteClamp(freqHz, 20.0, 0.45 * sampleRate, 220.0);
        velocity = finiteClamp(vel, 0.05, 1.0, 0.8);
        cVelPow15 = velocity * std::sqrt(velocity);
        gate = true;
        inAttack = true;
        pluckEnv = 1.0;
        clickEnv = 1.0;
        bowCatchEnv = 1.0;
        vibDelayEnv = 0.0;
        envCoeffCountdown = 0;
        noteVibRateMult = finiteClamp(stochVibRateMult, 0.75, 1.25, 1.0);
        noteVibDelayMult = finiteClamp(stochVibDelayMult, 0.55, 1.55, 1.0);
        const double safeHumanize = finiteClamp(humanize, 0.0, 1.0, 0.0);
        if (safeHumanize > 1.0e-4) {
            vibPhase = finiteClamp(stochVibPhase, 0.0, 0.9999, 0.0);
            // Seed each note's continuous OU walks at a gentle fresh starting offset
            ouSlow.reset(rng.nextGaussian() * 0.35 * safeHumanize);
            ouMed.reset(rng.nextGaussian() * 0.25 * safeHumanize);
            ouFast.reset(rng.nextGaussian() * 0.20 * safeHumanize);
            // Per-note organic pluck/finger alternation (i/m fingers or down/up flatpicking)
            const double altSign = (noteStrokeCount & 1u) ? 1.0 : -1.0;
            ++noteStrokeCount;
            notePluckPosOff = std::clamp((0.072 * rng.nextGaussian() + 0.032 * altSign) * safeHumanize, -0.14, 0.14);
            notePickAngle = std::clamp((0.36 * rng.nextGaussian() + 0.20 * altSign) * safeHumanize, -0.76, 0.76);
            noteReleaseSpeed = std::clamp(1.0 + (0.26 * rng.nextGaussian() + 0.10 * altSign) * safeHumanize, 0.56, 1.56);
            notePluckPolSign = 1.0 + std::clamp(0.18 * rng.nextGaussian() * safeHumanize, -0.22, 0.22);
            noteMalletHardOff = std::clamp((0.11 * rng.nextGaussian() + 0.045 * altSign) * safeHumanize, -0.16, 0.16);
            noteMalletContactMult = std::clamp(1.0 + (0.10 * rng.nextGaussian() + 0.04 * altSign) * safeHumanize, 0.82, 1.20);
        } else {
            ouSlow.reset(0.0);
            ouMed.reset(0.0);
            ouFast.reset(0.0);
            notePluckPosOff = 0.0;
            notePickAngle = 0.0;
            noteReleaseSpeed = 1.0;
            notePluckPolSign = 1.0;
            noteMalletHardOff = 0.0;
            noteMalletContactMult = 1.0;
        }

        pulsePhase = (safeHumanize > 1.0e-4) ? std::clamp(0.045 * safeHumanize * rng.nextUnipolar(), 0.0, 0.06) : 0.0;
        pluckBurstPhase = 0.0;
        plectrumPhase = 0.0;
        contactPhase = 0.0;
        pluckBurstEnv = 1.0;
        scrapeEnv = 1.0;
        // Initialize 1-DOF SAV Hunt-Crossley hammer contact state (v_0 scales with MIDI velocity)
        hammerActive = true;
        hammerContacted = false;
        hammerCoeffsInit = false;
        hammerProfileDirty = false;
        hammerDelta = 0.0;
        hammerV0 = 0.08 + 0.97 * velocity;
        hammerVel = hammerV0;
        hammerPsi = 0.0;
        hammerTimeSec = 0.0;
        // O(1) reset of commuted Velvet-Noise ring & PhISEM pick ratchet
        commVnWriteIdx = 0;
        commVnValid = 0;
        commVnRemaining = 0;
        commVnLp = 0.0;
        commVnHpLp = 0.0;
        phisemPickGrain = 0.0;
        // Tight, realistic pluck release time (<= 4.8 ms even on low E2 -> snappy, never hissy or static!)
        const double burstSec = std::clamp(0.65 / std::max(safeFreq, 65.0), 0.0018, 0.0048);
        pluckBurstDecay = std::exp(-1.0 / (burstSec * sampleRate));
        pickCombDelay.reset();
        eksCombDrain = 0;
        lastDynLvlLp = 0.0;
        lastDynLvlLp2 = 0.0;
        lastPickDirLp = 0.0;
        lastStringDcX = 0.0;
        lastStringDcY = 0.0;

        setNoteHz(safeFreq);
    }

    // Warm string-crossing entry (bow already moving from adjacent string -> immediate warm Helmholtz catch!)
    void noteOnSoftCross(double freqHz, double vel, double stochVibPhase = 0.0,
                         double stochVibRateMult = 1.0, double stochVibDelayMult = 1.0,
                         double humanize = 0.0) noexcept {
        noteOn(freqHz, vel, stochVibPhase, stochVibRateMult, stochVibDelayMult, humanize);
        inAttack = true;
        sustainEnv = 0.85;
        bowCatchEnv = 0.22;
        clickEnv = 0.12;
    }

    // True physical waveguide legato / bow-reversal / connected tonguing (preserves live bow/breath & vibrato!)
    void legatoTo(double freqHz, double vel, double softArtic = 0.0) noexcept {
        const double newVel = finiteClamp(vel, 0.05, 1.0, 0.8);
        velocity = 0.35 * velocity + 0.65 * newVel;
        cVelPow15 = velocity * std::sqrt(velocity);
        gate = true;
        inAttack = false;
        const double a = finiteClamp(softArtic, 0.0, 1.0, 0.0);
        if (a <= 1.0e-4) {
            // Pure overlapping slur: steady continuous bow/air stream, zero scratch/click
            bowCatchEnv = 0.0;
            clickEnv = 0.0;
            sustainEnv = std::max(0.86, sustainEnv);
            reedEnv    = std::max(0.88, reedEnv);
        } else {
            // Connected bow-reversal or Pamies-Vila portato tonguing: lung/bow momentum stays alive!
            bowCatchEnv = std::max(bowCatchEnv, a * 0.22);
            clickEnv    = std::max(clickEnv, a * 0.45);
            sustainEnv  = std::max(0.84, sustainEnv);
            reedEnv     = std::max(0.86, reedEnv);
        }
        setNoteHz(freqHz);
    }

    void noteOff() noexcept {
        gate = false;
        inAttack = false;
        prevPluckActive = false;
    }

    [[nodiscard]] double getEnvLevel() const noexcept {
        return lastEnvDisplay;
    }

    [[nodiscard]] static inline double polyBlep(double t, double dt) noexcept {
        if (t < dt) {
            const double u = t / dt;
            return u + u - u * u - 1.0;
        }
        if (t > 1.0 - dt) {
            const double u = (t - 1.0) / dt;
            return u * u + u + u + 1.0;
        }
        return 0.0;
    }

    [[nodiscard]] inline double nextPinkNoise(double white) noexcept {
        pk0 = flushDenormal(pkA0 * pk0 + (1.0 - pkA0) * white);
        pk1 = flushDenormal(pkA1 * pk1 + (1.0 - pkA1) * white);
        pk2 = flushDenormal(pkA2 * pk2 + (1.0 - pkA2) * white);
        return (pk0 * 0.32 + pk1 * 0.42 + pk2 * 0.42 + white * 0.24);
    }

    [[nodiscard]] double process(double exX, double exY, double force, double tone,
                                 double resonatorVelFeedback,
                                 const ExpertParams& ex = ExpertParams{},
                                 double harmonicPluckWeight = 1.0,
                                 bool computeAuxMixed = true) noexcept {
        exX = finiteClamp(exX, 0.0, 1.0, 0.0);
        exY = finiteClamp(exY, 0.0, 1.0, 0.0);
        force = finiteClamp(force, 0.0, 1.0, 0.5);
        tone = finiteClamp(tone, 0.0, 1.0, 0.5);
        resonatorVelFeedback = finiteClamp(resonatorVelFeedback, -2.5, 2.5, 0.0);
        harmonicPluckWeight = finiteClamp(harmonicPluckWeight, 0.0, 1.0, 1.0);
        const double exBowRosin   = finiteClamp(ex.bowRosinScale,  0.0,  2.5, 1.0);
        const double exBowVelFb   = finiteClamp(ex.bowVelFeedback, 0.0,  1.0, 0.18);
        const double exBowHpfRat  = finiteClamp(ex.bowHpfRatio,    0.4,  4.0, 1.15);
        const double exGrainRate  = finiteClamp(ex.grainRateScale, 0.25, 3.0, 1.0);
        const double exPluckPos   = finiteClamp(ex.pluckPos,       0.05, 0.50, 0.22);
        const double exPluckComb  = finiteClamp(ex.pluckCombDepth, 0.0,  0.95, 0.45);
        const double exPickDir    = finiteClamp(ex.pickDir,       -1.0,  1.0, 0.0);
        const double exCommMix    = finiteClamp(ex.commutedBodyMix, 0.0, 1.0, 0.22);
        const double exPolCoup    = finiteClamp(ex.strPolCoupling, 0.0,  1.0, 0.10);
        const double exPolDamp    = finiteClamp(ex.strPolDampRatio, 0.20, 2.0, 0.68);
        // Refresh extended Exciter ADSR & Exciter EQ coefficients every 8 internal samples (block-invariant!)
        if (envCoeffCountdown <= 0) {
            envCoeffCountdown = 8;
            const double attMs = finiteClamp(ex.exEnvAttackMs,  1.0,  2000.0, 140.0);
            const double decMs = finiteClamp(ex.exEnvDecayMs,   5.0,  3000.0, 6.0);
            const double relMs = finiteClamp(ex.exEnvReleaseMs, 10.0, 3000.0, 95.0);
            if (attMs != cachedAttackMs) {
                cachedAttackMs = attMs;
                const double attSec = attMs * 0.001;
                sustainAttCoeff = std::exp(-1.0 / (attSec * sampleRate));
                reedAttCoeff    = std::exp(-1.0 / (std::max(0.002, attSec * 0.157) * sampleRate));
            }
            if (decMs != cachedDecayMs) {
                cachedDecayMs = decMs;
                const double decSec   = decMs * 0.001;
                const double clickSec = std::clamp(decSec * 0.266, 0.0016, 0.140);
                clickDecayCoeff = std::exp(-1.0 / (clickSec * sampleRate));
                pluckDecayCoeff = std::exp(-1.0 / (decSec * sampleRate));
            }
            if (relMs != cachedReleaseMs) {
                cachedReleaseMs = relMs;
                const double relSec = relMs * 0.001;
                sustainRelCoeff = std::exp(-1.0 / (relSec * sampleRate));
                reedRelCoeff    = std::exp(-1.0 / (std::max(0.008, relSec * 0.58) * sampleRate));
            }

            curExHpfHz = finiteClamp(ex.exHpfHz, 20.0, 0.40 * sampleRate, 20.0);
            if (curExHpfHz > 21.0 && curExHpfHz != cachedExHpfHz) {
                cachedExHpfHz = curExHpfHz;
                exHpfFilter.setParams(curExHpfHz, 0.707, sampleRate);
                strikeHpfFilter.copyCoeffsFrom(exHpfFilter);
            }
            curExMidHz = finiteClamp(ex.exEqMidHz, 120.0, 0.42 * sampleRate, 1200.0);
            const double midDbClamped = finiteClamp(ex.exEqMidDb, -15.0, 15.0, 0.0);
            if (midDbClamped != cachedExMidDb) {
                cachedExMidDb = midDbClamped;
                curExMidGain = dbToLinear(midDbClamped);
            }
            if (std::abs(curExMidGain - 1.0) > 0.005 && curExMidHz != cachedExMidHz) {
                cachedExMidHz = curExMidHz;
                exMidEqFilter.setParams(curExMidHz, 1.15, sampleRate);
                strikeMidEqFilter.copyCoeffsFrom(exMidEqFilter);
            }

            // Update PhISEM micro-grain decay time constant (tau = 0.45 ms rosin .. 1.25 ms breath eddy .. 0.85 ms brush)
            const double wP = (1.0 - exX) * (1.0 - exY);
            const double wBo = exX * (1.0 - exY);
            const double wBr = (1.0 - exX) * exY;
            const double wRe = exX * exY;
            const double phisemTauSec = std::clamp(0.00045 * wBo + 0.00125 * (wBr + wRe) + 0.00085 * wP, 0.00025, 0.00150);
            if (phisemTauSec != cachedPhisemTauSec) {
                cachedPhisemTauSec = phisemTauSec;
                cPhisemContDecay = std::exp(-1.0 / (phisemTauSec * sampleRate));
            }
        }
        --envCoeffCountdown;

        const double susLevel = finiteClamp(ex.exEnvSustain, 0.0, 1.0, 1.0);
        clickEnv = flushDenormal(clickEnv * clickDecayCoeff);
        pluckEnv = flushDenormal(pluckEnv * pluckDecayCoeff);

        if (gate) {
            if (inAttack) {
                sustainEnv = flushDenormal(sustainAttCoeff * sustainEnv + (1.0 - sustainAttCoeff) * 1.02);
                if (sustainEnv >= 0.995) {
                    sustainEnv = 1.0;
                    inAttack = false;
                }
            } else {
                sustainEnv = flushDenormal(pluckDecayCoeff * sustainEnv + (1.0 - pluckDecayCoeff) * susLevel);
            }
            const double rTarget = inAttack ? 1.0 : susLevel;
            const double rC = inAttack ? reedAttCoeff : pluckDecayCoeff;
            reedEnv = flushDenormal(rC * reedEnv + (1.0 - rC) * rTarget);
        } else {
            sustainEnv = flushDenormal(sustainRelCoeff * sustainEnv);
            reedEnv    = flushDenormal(reedRelCoeff * reedEnv);
        }

        vibDelayEnv = flushDenormal(gate ? (vibDelayCoeff * vibDelayEnv + (1.0 - vibDelayCoeff) * 1.0)
                                         : (sustainRelCoeff * vibDelayEnv));
        bowCatchEnv = flushDenormal(bowCatchEnv * bowCatchCoeff);

        const double wPluck  = (1.0 - exX) * (1.0 - exY);
        const double wBow    = exX * (1.0 - exY);
        const double wBreath = (1.0 - exX) * exY;
        const double wReed   = exX * exY;

        lastEnvDisplay = std::clamp(wPluck * pluckEnv + (wBow + wBreath) * sustainEnv + wReed * reedEnv, 0.0, 1.0);

        const double h = finiteClamp(ex.humanize, 0.0, 1.0, 0.30);
        const double white = rng.nextBipolar();
        const double wSlow = rng.nextBipolar();
        const double wMed  = rng.nextBipolar();
        const double wFast = rng.nextBipolar();
        const double sSlow = (h > 1.0e-4) ? ouSlow.next(wSlow) : 0.0;
        const double sMed  = (h > 1.0e-4) ? ouMed.next(wMed)   : 0.0;
        const double sFast = (h > 1.0e-4) ? ouFast.next(wFast) : 0.0;

        // Organic air-stream eddy gusts + Tier-1 #7 SR-invariant Cook PhISEM Poisson micro-collisions
        // (rosin micro-fractures, flow-scaled breath eddy bursts, and brushed clouds; p_ev = min(0.45, lambda / fs))
        const double gust = 1.0 + 0.34 * h * sFast;
        lastAirGust = std::clamp(gust, 0.45, 1.75);
        const double srNormNoise = cSrNormNoise;
        const double phisemFlow = std::clamp(wBow * sustainEnv * (0.40 + 0.60 * exBowRosin)
                                           + (wBreath * sustainEnv + wReed * reedEnv) * lastAirGust
                                           + (1.0 - std::clamp(harmonicPluckWeight, 0.0, 1.0)) * wPluck * pluckEnv * (0.35 + 0.65 * force),
                                             0.0, 2.0);
        const double phisemLambda = (140.0 + 520.0 * std::clamp(force, 0.0, 1.0))
                                  * (0.15 + 0.85 * h) * phisemFlow;
        const double phisemPEv = std::min(0.45, phisemLambda / sampleRate);
        const double phisemU = rng.nextUnipolar();
        phisemContGrain = flushDenormal(phisemContGrain * cPhisemContDecay);
        phisemContEnv   = flushDenormal(phisemContEnv   * cPhisemContDecay);
        if (phisemU < phisemPEv) {
            phisemContGrain = std::clamp(phisemContGrain + wFast * 0.65, -2.0, 2.0);
            phisemContEnv   = std::min(1.6, phisemContEnv + 0.55);
        }
        const double phisemMicro = phisemContGrain * 0.60 + phisemContEnv * white * srNormNoise * 0.14;
        // Divide already-SR-invariant phisemMicro by srNormNoise when folded into un-normalized pink so consumers
        // multiplying (pink * srNormNoise) never double-scale PhISEM grains at 96/192 kHz!
        const double invSrNormNoise = 1.0 / std::max(0.5, srNormNoise);
        const double pink = nextPinkNoise(white) * (1.0 + 0.26 * h * sFast) + phisemMicro * invSrNormNoise * (0.14 + 0.16 * h);
        lastPink = pink;

        // Continuous 1/f intonation wander & timbral embouchure/bow-pressure bloom
        lastPitchDriftCents = h * (3.6 * sSlow + 1.15 * sMed);
        lastTimbreDrift     = h * (0.036 * sSlow + 0.016 * sMed);

        vibDriftPhase += 0.61 / sampleRate;
        if (vibDriftPhase >= 1.0) vibDriftPhase -= 1.0;
        const double vibDepthClamped = finiteClamp(ex.vibDepthCents, 0.0, 100.0, 6.57);
        if (vibDepthClamped != cachedVibDepthCents) {
            cachedVibDepthCents = vibDepthClamped;
            cachedVibDepthRatio = (vibDepthClamped > 0.0) ? (std::pow(2.0, vibDepthClamped / 1200.0) - 1.0) : 0.0;
        }
        driftPhase += 0.37 / sampleRate;
        if (driftPhase >= 1.0) driftPhase -= 1.0;
        driftPhase2 += 1.13 / sampleRate;
        if (driftPhase2 >= 1.0) driftPhase2 -= 1.0;

        // Organic human vibrato: smooth S-curve onset delay (vibDelayEnv^2) + stochastic 1/f rate/depth wander!
        double vibRatio = 1.0;
        if (cachedVibDepthRatio > 0.0) {
            const double humanRateMod = (1.0 + 0.065 * std::sin(kTwoPi * vibDriftPhase) + 0.085 * h * sSlow) * noteVibRateMult;
            vibPhase += (finiteClamp(ex.vibRateHz, 0.5, 20.0, 5.4) * humanRateMod) / sampleRate;
            if (vibPhase >= 1.0) vibPhase -= 1.0;
            const double vibOnset = std::clamp(vibDelayEnv * vibDelayEnv * noteVibDelayMult, 0.0, 1.0);
            if (vibOnset > 0.0) {
                const double humanDepthMod = std::clamp(0.88 + 0.12 * std::cos(kTwoPi * driftPhase2) + 0.16 * h * sMed, 0.50, 1.45);
                vibRatio = 1.0 + cachedVibDepthRatio * std::sin(kTwoPi * vibPhase) * vibOnset * humanDepthMod;
            }
        }
        lastVibRatio = vibRatio;
        // True 1/f stochastic breath/bow pressure drift blended over subtle baseline
        const double baseDrift = 0.94 + 0.04 * std::sin(kTwoPi * driftPhase) + 0.02 * std::sin(kTwoPi * driftPhase2);
        const double stochDrift = 0.97 + h * (0.058 * sSlow + 0.028 * sMed + 0.014 * sFast);
        const double bowDrift = std::clamp(baseDrift * (1.0 - 0.75 * h) + stochDrift * (0.75 * h), 0.78, 1.18);
        lastBowDrift = bowDrift;

        const double dt = std::clamp((noteHz * vibRatio) / sampleRate, 1.0e-5, 0.45);
        oscPhase += dt;
        if (oscPhase >= 1.0) oscPhase -= 1.0;

        // 1. TRUE PASP EXTENDED KARPLUS-STRONG (EKS) + COMMUTED WOODEN BODY PLUCK (ZERO OSCILLATOR ON STRINGS!)
        //    Following Julius O. Smith III, PASP Fig. 9.2 & §8.7 (Commuted Synthesis):
        //    - Exact 1-period zero-mean broadband string displacement burst (sample-rate invariant!)
        //    - H_p(z) Pick-Direction lowpass/tilt filter
        //    - H_L(z) Dynamic-Level lowpass filter (bandwidth scales with velocity, force & tone)
        //    - H_beta(z) = 1 - g_c * z^(-beta*N) Pick-Position feedforward comb filter
        //    - 5-mode Commuted Acoustic Guitar Soundboard Impulse (A0, T11, B1, T21, T12)
        //    - Pure mallet/strike impulse preserved for non-string percussion/bars (1 - hW)!
        const double hW = std::clamp(harmonicPluckWeight, 0.0, 1.0);
        const double snap = finiteClamp(ex.pickSnapScale, 0.0, 2.5, 1.0);

        // --- A. Authentic Physical Valimaki / PASP Plucked String + Commuted Body (active for hW > 0) ---
        //    - Continuous physical material characterization (nylon flesh/nail vs stiff steel flatpick vs concert harp)
        //    - Finite-duration finger/pick contact & release (2..8 ms nylon flesh/nail, 0.7..2.4 ms stiff pick)
        //    - Separate wound-string bass coil-catch scrape (E2..G3 steel, E2..D3 nylon)
        //    - Organic pitch/velocity/per-note pluck-position modulation + widened steel-string HF bandwidth
        //    - PASP Fig. 9.2 H_p(z) / H_L(z) / H_beta(z) + Commuted Spruce Soundboard Body!
        const double commAcoustic = std::clamp((exCommMix - 0.35) / 0.25, 0.0, 1.0);
        const double harpChar = std::clamp((exPluckPos - 0.34) / 0.12, 0.0, 1.0)
                              * std::clamp((exPolCoup - 0.20) / 0.12, 0.0, 1.0)
                              * commAcoustic;
        const double plectrumSharp = std::clamp((exPluckComb - 0.52) / 0.08, 0.0, 1.0) * 0.50
                                   + std::clamp((0.72 - exPolDamp) / 0.08, 0.0, 1.0) * 0.30
                                   + std::clamp((snap - 0.64) / 0.16, 0.0, 1.0) * 0.20;
        double steelChar = std::clamp((plectrumSharp - 0.15) / 0.70, 0.0, 1.0)
                         * commAcoustic * (1.0 - harpChar);
        double nylonChar = commAcoustic * (1.0 - harpChar) * (1.0 - steelChar);
        const bool steelPick = pluckArtic.active && pluckArtic.steelString;
        if (pluckArtic.active && !steelPick) {
            steelChar = pluckArtic.pickStiffness * (1.0 - harpChar);
            nylonChar = (1.0 - pluckArtic.pickStiffness) * (1.0 - harpChar);
        }
        const double guitarChar = std::clamp(steelChar + nylonChar, 0.0, 1.0);
        const double harpHiReg = harpChar * std::clamp((noteHz - 360.0) / 560.0, 0.0, 1.0);
        const double nylonHiReg = nylonChar * std::clamp((noteHz - 270.0) / 360.0, 0.0, 1.0);

        // Wound bass string index: steel E2..G3 (82..210 Hz), nylon E2..D3 (82..165 Hz)
        const double steelWoundW = std::clamp((220.0 - noteHz) / 95.0, 0.0, 1.0);
        const double nylonWoundW = std::clamp((170.0 - noteHz) / 58.0, 0.0, 1.0);
        const double woundW = (pluckArtic.active && pluckArtic.woundBias >= 0.0)
            ? std::clamp(pluckArtic.woundBias, 0.0, 1.0)
            : (steelChar * steelWoundW + nylonChar * nylonWoundW);

        const double effRelSpeed = pluckArtic.active
            ? std::clamp(noteReleaseSpeed * pluckArtic.releaseSpeed, 0.4, 2.5)
            : noteReleaseSpeed;
        const double effAngleMod = pluckArtic.active
            ? std::clamp(notePickAngle + pluckArtic.pickAngle, -1.0, 1.0)
            : notePickAngle;

        steelContact = 0.0;
        double eksStringSig = 0.0;
        if (hW > 1.0e-4) {
            // Organic pluck-position variation with pitch/string, velocity, and per-note finger/pick shift
            const double pitchPosShift = guitarChar * std::clamp((200.0 - noteHz) / 140.0, -1.0, 1.0) * 0.022;
            const double velPosShift = guitarChar * (0.5 - velocity) * 0.024;
            const double pPos = finiteClamp(exPluckPos + pitchPosShift + velPosShift + guitarChar * notePluckPosOff, 0.06, 0.48, 0.22);
            pluckBurstEnv = flushDenormal(pluckBurstEnv * pluckBurstDecay);
            scrapeEnv     = flushDenormal(scrapeEnv * scrapeDecay);

            // Finite-duration finger/plectrum contact-and-release phase [0..1]
            // Nylon: 2.0..7.8 ms velocity-dependent flesh-to-nail contact; Steel: 0.7..2.3 ms stiff flatpick catch
            double contactEnv = 0.0;
            if (contactPhase < 1.0) {
                const double baseContactSec = nylonChar * (0.0074 - 0.0048 * velocity)
                                            + steelChar * (0.0022 - 0.0012 * velocity)
                                            + harpChar  * (0.0056 - 0.0030 * velocity)
                                            + (1.0 - commAcoustic) * 0.0016;
                const double durSec = std::clamp(baseContactSec / effRelSpeed, 0.00065, 0.0082);
                const double s = std::sin(kPi * contactPhase);
                contactEnv = s * s;
                contactPhase = std::min(1.0, contactPhase + 1.0 / (durSec * sampleRate));
            }

            // 1. Deterministic 1-period zero-DC contact-width rounded pluck-release wave (SR-invariant!)
            //    - Steel flatpick: crisp corner (0.042..0.098 ms) + subtle pick-release edge slope for rich H2..H12
            //    - Nylon finger/nail: velocity-dependent flesh-to-nail corner (0.09..0.44 ms), softer on upper trebles
            //    - Concert harp: preserves center-pluck beauty while softening upper-register marimba/EP edge
            double detPluck = 0.0;
            if (pulsePhase < 1.0) {
                const double u = pulsePhase;
                const double cBright = std::clamp(tone * (0.58 + 0.48 * velocity) + 0.09 * steelChar + 0.10 * effAngleMod * guitarChar, 0.0, 1.0);
                double contactSec = std::max(0.000055, 0.00034 * std::pow(0.16, cBright));
                if (steelChar > 1.0e-4) {
                    const double stlContact = std::max(0.000042, (0.000105 - 0.000048 * velocity) / effRelSpeed);
                    contactSec = contactSec * (1.0 - steelChar) + stlContact * steelChar;
                    if (steelPick) {
                        // Allow the tip to flex before it clears the string.
                        const double flex = 1.0 - pluckArtic.pickStiffness;
                        contactSec = (0.000080 + 0.00025 * (1.0 - velocity) + 0.00006 * flex)
                                   / effRelSpeed;
                    }
                }
                if (nylonChar > 1.0e-4) {
                    // Soft velocity = warm rounded flesh (0.44ms); hard velocity = crisp nail edge (0.095ms)
                    // Upper nylon trebles slightly softer to avoid glassy/keyboard timbre
                    const double nylContact = std::clamp((0.00044 - 0.00032 * velocity) * (1.0 + 0.40 * nylonHiReg) / effRelSpeed, 0.000088, 0.00058);
                    contactSec = contactSec * (1.0 - nylonChar) + nylContact * nylonChar;
                }
                if (harpHiReg > 1.0e-4) {
                    contactSec *= (1.0 + 0.85 * harpHiReg);
                }
                const double wc = std::clamp(contactSec * noteHz, 0.010, 0.24);
                double taper = 1.0;
                if (u < wc) {
                    taper = 0.5 * (1.0 - std::cos(kPi * (u / wc)));
                } else if (u > 1.0 - wc) {
                    taper = 0.5 * (1.0 - std::cos(kPi * ((1.0 - u) / wc)));
                }
                // Strictly antisymmetric around u = 0.5 -> exact zero DC, C1 smooth at u = 0 and u = 1
                const double ramp = (1.0 - 2.0 * u) * taper;
                const double rampWeight = 1.0 - 0.04 * steelChar;
                double pickEdge = 0.0;
                if (steelChar > 1.0e-4 && !steelPick) {
                    const double edgeW = std::clamp(wc * 1.55, 0.014, 0.14);
                    if (u < edgeW) {
                        pickEdge = std::sin(kPi * (u / edgeW));
                    } else if (u > 1.0 - edgeW) {
                        pickEdge = -std::sin(kPi * ((1.0 - u) / edgeW));
                    }
                    pickEdge *= steelChar * (0.06 + 0.06 * velocity) * (1.0 + 0.22 * effAngleMod);
                }
                detPluck = (ramp * rampWeight + pickEdge) * (0.42 + 0.34 * force) * cFretEven * notePluckPolSign;
                // The long wound strings already drive the low soundboard modes
                // strongly. Bias finger displacement toward the shorter treble
                // strings, without scaling the independent nail and scrape noise.
                const double classical = nylonChar * commAcoustic
                    * std::clamp((exPolDamp - 0.68) / 0.06, 0.0, 1.0);
                const double treble = std::clamp((noteHz - 180.0) / 180.0, 0.0, 1.0);
                detPluck *= 1.0 + classical * (0.64 * treble - 0.42 * nylonWoundW);
                pulsePhase += dt;
            }

            // 2. Organic stochastic pluck burst (widened broadband string snap for steel strings!)
            double burst = 0.0;
            if (pluckBurstEnv > 1.0e-4) {
                const double rise = std::min(1.0, pluckBurstPhase * 4.0);
                pluckBurstPhase += cBurstRiseStep;

                const double wMix = std::clamp(0.32 + 0.38 * tone + 0.10 * steelChar + 0.12 * nylonChar - 0.16 * harpHiReg, 0.18, 0.82);
                const double pMix = std::clamp(0.72 - 0.16 * tone - 0.12 * steelChar + 0.08 * nylonChar, 0.20, 0.85);
                const double rawNoise = (white * wMix + pink * pMix) * srNormNoise;
                const double acNoise = rawNoise - lastStringDcX + cStringDcR * lastStringDcY;
                lastStringDcX = rawNoise;
                lastStringDcY = flushDenormal(acNoise);

                const double burstGain = (0.14 + 0.12 * force) * (1.0 + 0.22 * steelChar * (0.65 + 0.35 * velocity) + 0.34 * nylonChar * (0.45 + 0.55 * nylonWoundW));
                burst = acNoise * rise * pluckBurstEnv * burstGain * cFretEven;
                if (steelPick) {
                    // The brush against the winding radiates once. Feeding it
                    // back through the string would turn friction into a pitched buzz.
                    const double brush = steelContactBp.processBandpass(white * srNormNoise);
                    const double slip = rise * std::sqrt(pluckBurstEnv) * (1.0 - pluckBurstEnv);
                    steelContact = brush * slip * velocity * hW * snap
                                 * (0.52 + 0.36 * woundW) * (1.0 + 0.30 * effAngleMod);
                }
            }

            // 3. Organic finger flesh/nail + stiff flatpick + separate wound-string bass scrape transient
            double pickTransient = 0.0;
            if (scrapeEnv > 1.0e-4 || contactEnv > 1.0e-4 || std::abs(phisemPickGrain) > 1.0e-6) {
                const double pickLambda = (1600.0 + 3200.0 * std::clamp(tone + 0.12 * steelChar, 0.0, 1.0)
                                           + 2000.0 * woundW)
                                        * std::max(scrapeEnv, contactEnv * 0.72) * (0.45 + 0.55 * snap);
                const double pickPEv = std::min(0.45, pickLambda / sampleRate);
                phisemPickGrain = flushDenormal(phisemPickGrain * phisemPickDecay);
                if ((scrapeEnv > 1.0e-4 || contactEnv > 1.0e-4) && rng.nextUnipolar() < pickPEv) {
                    phisemPickGrain = std::clamp(phisemPickGrain + white * (0.75 + 0.30 * woundW), -2.2, 2.2);
                }
                const double scrapeHz = std::clamp(2200.0 + 3800.0 * tone * (0.62 + 0.38 * velocity)
                                                   + 650.0 * steelChar * (1.0 + 0.22 * effAngleMod)
                                                   - 1100.0 * harpHiReg, 1200.0, 0.42 * sampleRate);
                if (scrapeHz != cachedScrapeHz) {
                    cachedScrapeHz = scrapeHz;
                    pickScrapeBp.setParams(scrapeHz, 1.65, sampleRate);
                }
                const double scrapeSrc = (white * (0.38 + 0.10 * steelChar) + pink * (0.36 - 0.04 * steelChar)) * srNormNoise * scrapeEnv
                                       + phisemPickGrain * (0.55 + 0.40 * snap);
                const double scrapeNoise = pickScrapeBp.processBandpass(scrapeSrc);

                // Separate wound-string bass contact scrape (E2..G3 bronze windings / E2..D3 silver-wound nylon)
                double woundScrape = 0.0;
                if (woundW > 0.01 && contactEnv > 1.0e-4) {
                    const double wHz = std::clamp((1850.0 + 1150.0 * steelChar) * (0.78 + 0.44 * velocity)
                                                  * (1.0 + 0.16 * effAngleMod), 1100.0, 0.40 * sampleRate);
                    if (wHz != cachedWoundScrapeHz) {
                        cachedWoundScrapeHz = wHz;
                        woundScrapeBp.setParams(wHz, 1.55, sampleRate);
                    }
                    const double wSrc = (phisemPickGrain * 0.85 + white * srNormNoise * 0.42) * contactEnv;
                    woundScrape = woundScrapeBp.processBandpass(wSrc) * woundScrapeBp.k
                                * woundW * (0.68 * nylonChar + 0.48 * steelChar);
                }

                // Steel plectrum metallic edge click & 2.8..4.4 kHz presence attack (tapers gently on upper trebles!)
                double steelPres = 0.0;
                if (steelChar > 0.01 && (scrapeEnv > 1.0e-4 || contactEnv > 1.0e-4)) {
                    const double spHz = std::clamp(2750.0 + 1350.0 * velocity + 480.0 * effAngleMod, 2000.0, 0.42 * sampleRate);
                    if (spHz != cachedSteelPresHz) {
                        cachedSteelPresHz = spHz;
                        steelPresBp.setParams(spHz, 1.25, sampleRate);
                    }
                    const double stlHiTaper = 1.0 - 0.42 * std::clamp((noteHz - 220.0) / 220.0, 0.0, 1.0);
                    const double spSrc = (white * srNormNoise * scrapeEnv * 0.62 + phisemPickGrain * 0.48);
                    steelPres = steelPresBp.processBandpass(spSrc) * steelPresBp.k * steelChar * (0.16 + 0.14 * velocity) * stlHiTaper;
                }

                // Classical nylon finite-duration flesh contact thump + velocity-scaled fingernail release
                double nylonContact = 0.0;
                if (nylonChar > 0.01 && (contactEnv > 1.0e-4 || scrapeEnv > 1.0e-4)) {
                    const double fleshBrush = pink * srNormNoise * contactEnv * (0.38 + 0.24 * (1.0 - velocity)) * (1.0 - 0.38 * nylonHiReg);
                    // Keep SR-invariant phisemPickGrain outside srNormNoise so it is not double-scaled at 96/192 kHz!
                    const double nailEdge = nylonNailBp.processBandpass((white * 0.62 * srNormNoise + phisemPickGrain * 0.68) * scrapeEnv)
                                          * nylonNailBp.k * (0.36 + 0.78 * cVelPow15) * (1.0 - 0.40 * nylonHiReg) * (1.0 + 0.26 * effAngleMod);
                    nylonContact = (fleshBrush + nailEdge) * nylonChar;
                }

                // Subtle warm fingerpad thump into the bridge (decays in <1 ms; softened on upper harp)
                const double fingerThump = pink * srNormNoise * scrapeEnv * (0.34 + 0.44 * (1.0 - tone)) * (1.0 - 0.25 * steelChar);
                const double harpSoft = 1.0 - 0.55 * harpHiReg;
                pickTransient = ((scrapeNoise * (0.34 + 0.72 * snap) * (1.0 + 0.12 * steelChar)
                                + fingerThump * 0.32 * scrapeEnv) * harpSoft
                                + woundScrape + steelPres + nylonContact)
                                * (0.42 + 0.56 * force) * (0.55 + 0.55 * velocity);
            }

            // PASP Fig. 9.2: Dynamic-Level Lowpass Filter H_L(z) on string body
            // Steel/pick mode widens bandwidth cleanly so metallic partials enter the waveguide without harsh glare!
            if (steelPick) {
                detPluck *= pluckArtic.stringGain;
                burst *= 0.50 + 0.42 * velocity;
                pickTransient *= 0.18 + 0.32 * velocity + 0.12 * woundW;
            }
            double strBody = detPluck + burst;
            const double dynTone = std::clamp(tone * (0.52 + 0.58 * velocity) * (0.72 + 0.38 * force)
                                              + 0.09 * steelChar * (0.60 + 0.40 * velocity)
                                              + 0.14 * nylonChar * velocity
                                              - 0.14 * harpHiReg, 0.02, 1.0);
            if (dynTone != cachedDynTone) {
                cachedDynTone = dynTone;
                const double dynBwHz = std::clamp(1150.0 * std::pow(14.0, dynTone), 850.0, 0.44 * sampleRate);
                cachedDynRl = std::exp(-kTwoPi * dynBwHz / sampleRate);
            }
            const double rL = cachedDynRl;
            lastDynLvlLp  = flushDenormal(rL * lastDynLvlLp  + (1.0 - rL) * strBody);
            lastDynLvlLp2 = flushDenormal(rL * lastDynLvlLp2 + (1.0 - rL) * lastDynLvlLp);
            const double twoPoleW = std::clamp((0.45 - tone * 0.45) * (1.0 - 0.55 * steelChar) + 0.20 * harpHiReg, 0.0, 0.50);
            strBody = lastDynLvlLp * (1.0 - twoPoleW) + lastDynLvlLp2 * twoPoleW;

            double exStr = strBody + pickTransient * (0.85 + 0.10 * steelChar + 0.20 * nylonChar);

            // PASP Fig. 9.2: Pick-Direction filter H_p(z) (-1 = warm flesh downstroke LP, +1 = crisp pick upstroke tilt)
            // Modulated organically by pick angle on guitars, softened on high harp notes to prevent marimba edge!
            const double pDir = finiteClamp((exPickDir + 0.34 * effAngleMod * guitarChar) * (1.0 - 0.62 * harpHiReg), -1.0, 1.0, 0.0);
            if (std::abs(pDir) > 0.01) {
                if (pDir != cachedPickDir) {
                    cachedPickDir = pDir;
                    const double dirCut = (pDir < 0.0) ? (2400.0 + 1200.0 * pDir) : 2800.0;
                    cachedPickDirA = std::exp(-kTwoPi * std::clamp(dirCut, 700.0, 0.40 * sampleRate) / sampleRate);
                }
                const double dirA = cachedPickDirA;
                lastPickDirLp = flushDenormal(dirA * lastPickDirLp + (1.0 - dirA) * exStr);
                if (pDir < 0.0) {
                    exStr = exStr * (1.0 + pDir * 0.70) + lastPickDirLp * (-pDir * 0.70);
                } else {
                    exStr = exStr + pDir * (0.48 + 0.06 * steelChar) * (exStr - lastPickDirLp);
                }
            }

            // PASP Fig. 9.2: Pick-Position Feedforward Comb Filter H_beta(z) = 1 - g_c * z^(-beta * N)
            const double combDepth = exPluckComb;
            if (exStr != 0.0 || eksCombDrain > 0) {
                const double combD = finiteClamp((sampleRate / std::max(noteHz, 35.0)) * pPos,
                                                 1.5, static_cast<double>(pickCombDelay.mask - 4u), 1.5);
                if (exStr != 0.0) {
                    eksCombDrain = static_cast<int>(std::ceil(combD)) + 4;
                } else {
                    --eksCombDrain;
                }
                pickCombDelay.write(exStr);
                if (combDepth > 0.005) {
                    exStr = (exStr - combDepth * 0.82 * pickCombDelay.read(combD)) / (1.0 + combDepth * 0.10);
                }
            }

            // PASP §8.7 + Tier-1 #2: Commuted Soundboard Body (Constructive A0..T21 + Gated 32-Tap Velvet-Noise SFIR)
            const double commMix = exCommMix;
            if (commMix > 1.0e-5) {
                const double bodyDrive = exStr * 0.72 + pickTransient * 0.55;
                const bool bodySilent = (bodyDrive == 0.0) && (pickTransient == 0.0) && (burst == 0.0) && (detPluck == 0.0)
                                     && (commVnRemaining == 0)
                                     && (commutedBody1.s1 == 0.0 && commutedBody1.s2 == 0.0)
                                     && (commutedBody2.s1 == 0.0 && commutedBody2.s2 == 0.0)
                                     && (commutedBody3.s1 == 0.0 && commutedBody3.s2 == 0.0)
                                     && (commutedBody4.s1 == 0.0 && commutedBody4.s2 == 0.0)
                                     && (nailTapBp.s1 == 0.0 && nailTapBp.s2 == 0.0);
                if (!bodySilent) {
                    // Constructive soundboard modes (+A0, +T11, +B1, +T21)
                    // Trim excessive bass-mode bloat on steel strings (avoids electric-bass thud!) while reinforcing low harp chest
                    const double bassBodyTrim = 1.0 - 0.26 * steelChar + 0.18 * harpChar;
                    const double cbModes = (commutedBody1.processBandpass(bodyDrive) * commutedBody1.k * 0.44
                                          + commutedBody2.processBandpass(bodyDrive) * commutedBody2.k * 0.62
                                          + commutedBody3.processBandpass(bodyDrive) * commutedBody3.k * 0.38
                                          + commutedBody4.processBandpass(bodyDrive) * commutedBody4.k * 0.28) * bassBodyTrim;

                    // Gated 32-tap SR-invariant Velvet-Noise SFIR (0 multiplies in tap loop; sleeps at 0 FLOPs after ~23 ms!)
                    double cbVelvet = 0.0;
                    if (commVnMask > 4u) {
                        if (std::abs(bodyDrive) > 1.0e-6) {
                            commVnRemaining = commVnMaxSamples;
                        }
                        if (commVnRemaining > 0) {
                            if (commVnValid <= commVnMask) ++commVnValid;
                            commVnBuf[commVnWriteIdx] = bodyDrive;
                            commVnWriteIdx = (commVnWriteIdx + 1u) & commVnMask;

                            double vnEarly = 0.0;
                            for (int i = 0; i < 16; ++i) {
                                const size_t idx = static_cast<size_t>(i);
                                const uint32_t d = commVnOffsets[idx];
                                const double v = (d < commVnValid) ? commVnBuf[(commVnWriteIdx - 1u - d) & commVnMask] : 0.0;
                                vnEarly += (kCommVnSigns[idx] > 0) ? v : -v;
                            }
                            double vnLate = 0.0;
                            for (int i = 16; i < kCommVnTaps; ++i) {
                                const size_t idx = static_cast<size_t>(i);
                                const uint32_t d = commVnOffsets[idx];
                                const double v = (d < commVnValid) ? commVnBuf[(commVnWriteIdx - 1u - d) & commVnMask] : 0.0;
                                vnLate += (kCommVnSigns[idx] > 0) ? v : -v;
                            }
                            const double vnSum = vnEarly * 0.14 + vnLate * 0.068;
                            commVnLp   = flushDenormal(commVnLpAlpha * commVnLp   + (1.0 - commVnLpAlpha) * vnSum);
                            commVnHpLp = flushDenormal(commVnHpAlpha * commVnHpLp + (1.0 - commVnHpAlpha) * commVnLp);
                            cbVelvet = (commVnLp - commVnHpLp) * (0.55 + 0.55 * tone + 0.28 * steelChar);
                            --commVnRemaining;
                        }
                    }

                    const double cb = cbModes + (steelPick ? 0.62 : 1.0) * cbVelvet;
                    const double nailMix = std::clamp(commMix * 5.0, 0.0, 1.0);
                    const double nailClick = nailTapBp.processBandpass(pickTransient + burst * 0.25) * nailTapBp.k
                                             * (0.18 + 0.42 * snap) * (0.35 + 0.65 * velocity)
                                             * (1.0 + 0.20 * steelChar + 0.15 * nylonChar - 0.55 * harpHiReg);
                    exStr = exStr * (1.0 - commMix * 0.16) + cb * (commMix * 1.15) + nailClick * (0.55 * nailMix);
                }
            }

            eksStringSig = exStr * hW;
            prevPluckActive = true;
        } else {
            // Advance cheap pluck lifetime envelopes/phases while on Bar/Membrane/Plate so morphing back to String
            // mid-note never triggers a frozen phantom attack!
            pluckBurstEnv   = flushDenormal(pluckBurstEnv * pluckBurstDecay);
            scrapeEnv       = flushDenormal(scrapeEnv * scrapeDecay);
            phisemPickGrain = flushDenormal(phisemPickGrain * phisemPickDecay);
            if (pulsePhase < 1.0) pulsePhase = std::min(1.0, pulsePhase + dt);
            if (contactPhase < 1.0) contactPhase = std::min(1.0, contactPhase + 1.0 / (0.004 * sampleRate));
            if (eksCombDrain > 0) {
                pickCombDelay.reset();
                eksCombDrain = 0;
            }
            if (commVnRemaining > 0) {
                commVnRemaining = 0;
                commVnValid = 0;
                commVnLp = 0.0;
                commVnHpLp = 0.0;
            }
            if (prevPluckActive) {
                commutedBody1.reset(); commutedBody2.reset();
                commutedBody3.reset(); commutedBody4.reset();
                nailTapBp.reset(); pickScrapeBp.reset();
                woundScrapeBp.reset(); steelPresBp.reset(); nylonNailBp.reset();
                lastDynLvlLp = 0.0; lastDynLvlLp2 = 0.0;
                lastPickDirLp = 0.0; lastStringDcX = 0.0; lastStringDcY = 0.0;
                prevPluckActive = false;
            }
        }

        // --- B. Struck Mallet / Percussion / Bar Excitation (active for 1 - hW > 0) ---
        // Tier-1 #1: Non-Iterative 1-DOF SAV Hunt-Crossley / Chaigne-Askenfelt Nonlinear Hammer & Mallet Contact:
        //   F_c = K * [delta]_+^alpha * max(0, 1 + lambda * delta_dot)
        //   psi = sqrt(2*K/(alpha+1) * [delta]_+^(alpha+1)), g(delta) = sqrt(K*(alpha+1)/2) * [delta]_+^((alpha-1)/2)
        //   Strictly passive non-iterative 1x1 midpoint SAV coupled against resonatorVelFeedback;
        //   sleeps at 0 FLOPs once hammer detaches (delta <= 0 && v_h <= 0 after contact, ~0.4..6 ms)!
        double malletPulseSig = 0.0;
        double malletNoiseSig = 0.0;
        const double mW = 1.0 - hW;
        if (mW > 1.0e-4) {
            const double tClamped = std::clamp(tone + noteMalletHardOff, 0.0, 1.0);
            const double fClamped = std::clamp(force, 0.0, 1.0);
            double malletPulse = 0.0;
            auto refreshHammerCoeffs = [&]() noexcept {
                hammerCoeffsInit = true;
                hammerProfileDirty = false;
                cHammerAlpha = malletProfile.active
                    ? std::clamp(malletProfile.alpha - 0.85 * noteMalletHardOff, 1.30, 3.80)
                    : (3.2 - 1.7 * tClamped);
                cHammerMH    = malletProfile.active ? malletProfile.mass  : (0.70 + 0.90 * fClamped);
                double tNom = (malletProfile.active ? (malletProfile.contactMs * 0.001)
                                                    : (0.0048 * std::pow(0.095, tClamped)))
                            * noteMalletContactMult;
                // Match the felt profile when the performer is bypassed at zero humanization.
                if (ex.membraneCongaMix == 0.0 && ex.barGeometryMode < 0 && !malletProfile.active) {
                    cHammerAlpha = 2.85 - 0.85 * noteMalletHardOff;
                    cHammerMH = 1.42;
                    tNom = chimera::perf::MalletGestureParams::feltContactMs(velocity)
                         * 0.001 * noteMalletContactMult;
                }
                if (ex.barGeometryMode == 0) {
                    // The performer can be bypassed at humanize=0.
                    if (!malletProfile.active) {
                        const double midi = 69.0 + 12.0 * std::log2(noteHz / 440.0);
                        cHammerAlpha = 2.50 - 0.85 * noteMalletHardOff;
                        cHammerMH = 1.0;
                        tNom = chimera::perf::MalletGestureParams::mediumYarnContactMs(midi, velocity)
                             * 0.001 * noteMalletContactMult;
                    }
                    cYarnPeakSec = 0.43 * tNom;
                    // Independent contact texture. Do not advance the shared RNG.
                    yarnRng.seed(h > 1.0e-4 ? rng.state : 0ULL);
                    yarnTick = 0;
                    yarnPrev = yarnRng.nextBipolar();
                    yarnNext = yarnRng.nextBipolar();
                }
                if (ex.barGeometryMode == 2) {
                    // Graded neoprene tips. Shorter tines need a firmer, lighter
                    // tip so the force pulse still excites the first bending overtone.
                    const double grade = std::clamp(std::log2(noteHz / 98.0) / 3.0, 0.0, 1.0);
                    const double contact = malletProfile.active ? malletProfile.contactMs / 1.42 : 1.0;
                    const double alpha = malletProfile.active ? malletProfile.alpha : 2.35;
                    const double mass = malletProfile.active ? malletProfile.mass : 0.96;
                    cHammerAlpha = std::clamp(alpha + 0.33 - 0.68 * grade - 0.85 * noteMalletHardOff, 1.30, 3.80);
                    cHammerMH = std::clamp(mass + 0.22 - 0.28 * grade, 0.35, 3.0);
                    const double shortTine = std::clamp((noteHz - 500.0) / 700.0, 0.0, 1.0);
                    tNom = std::clamp((0.17 - 0.038 * shortTine) / noteHz, 0.00012, 0.00180)
                         * (1.09 - 0.24 * velocity) * contact * noteMalletContactMult;
                }
                cHammerK     = std::pow(3.2 / tNom, cHammerAlpha + 1.0);
                cHammerSqrtHalfKAlpha1 = std::sqrt(0.5 * cHammerK * (cHammerAlpha + 1.0));
                cHammerLambda = (0.34 - 0.14 * tClamped) * (1.15 - 0.35 * fClamped);
            };
            if (hammerActive) {
                const double kDt = 1.0 / sampleRate;
                // Latch SAV hammer mass/stiffness/exponent/damping for the entire active strike
                // (never mutated while hammerActive so kinetic + potential SAV energy stays strictly invariant!)
                if (!hammerCoeffsInit) {
                    refreshHammerCoeffs();
                }

                // Coupled resonator surface velocity (delayed, bounded surface feedback)
                const double vSurf = std::clamp(resonatorVelFeedback, -2.0, 2.0) * 0.35;
                const double vRel = hammerVel - vSurf;
                // 2nd-order predicted midpoint compression deltaMid eliminates 1st-order contact-time SR drift!
                const double deltaMid = std::max(0.0, hammerDelta + 0.5 * kDt * vRel);

                double gVal = 0.0;
                double rVal = 0.0;
                if (deltaMid > 1.0e-12) {
                    const double dPowHalf = std::pow(deltaMid, 0.5 * (cHammerAlpha - 1.0));
                    gVal = cHammerSqrtHalfKAlpha1 * dPowHalf;
                    // d^alpha = d^((alpha-1)/2)^2 * d
                    rVal = cHammerLambda * cHammerK * (dPowHalf * dPowHalf * deltaMid);
                }

                // Resolve unilateral non-sticking Hunt-Crossley contact (F_c >= 0) BEFORE committing velocity or force
                double dvH = 0.0;
                double fcRaw = 0.0;
                if (deltaMid > 1.0e-12) {
                    const double aCoeff = 0.5 * kDt * gVal * gVal + rVal;
                    const double denom = (cHammerMH / kDt) + 0.5 * aCoeff;
                    const double dvTrial = (-gVal * hammerPsi - aCoeff * vRel) / denom;
                    const double fcTrial = -(cHammerMH / kDt) * dvTrial;
                    if (fcTrial > 0.0) {
                        dvH = dvTrial;
                        fcRaw = fcTrial;
                        hammerContacted = true;
                    }
                }

                const double vHNext = hammerVel + dvH;
                const double deltaDotMid = 0.5 * (vHNext + hammerVel) - vSurf;

                if (fcRaw > 0.0) {
                    hammerPsi = flushDenormal(hammerPsi + kDt * gVal * deltaDotMid);
                    if (hammerPsi < 0.0) hammerPsi = 0.0;
                } else if (deltaMid > 1.0e-12) {
                    hammerPsi = flushDenormal(hammerPsi + kDt * gVal * std::min(0.0, deltaDotMid));
                    if (hammerPsi < 0.0) hammerPsi = 0.0;
                } else {
                    hammerPsi = 0.0;
                }
                hammerDelta = flushDenormal(hammerDelta + kDt * deltaDotMid);
                if (hammerDelta <= 0.0) {
                    if (!hammerContacted) hammerDelta = 0.0;
                    hammerPsi = 0.0;
                }
                hammerVel = flushDenormal(vHNext);
                hammerTimeSec += kDt;

                if (hammerDelta > 1.0e-12) {
                    hammerContacted = true;
                }

                // Detach and sleep at 0 FLOPs once contact completes (or safety timeout > 25 ms)
                if ((hammerContacted && hammerDelta <= 0.0 && hammerVel <= 0.0) || hammerTimeSec > 0.025) {
                    hammerActive = false;
                    hammerDelta = 0.0;
                    hammerPsi = 0.0;
                    hammerVel = 0.0;
                }

                // Normalize impulse area by v_0 (since mixed *= velocity at output) so fundamental scales cleanly
                // with MIDI velocity while nonlinear T_c(v_0) shortening drives authentic velocity-to-brightness!
                const double forceScale = 0.00105 * (0.85 + 0.55 * fClamped) / std::max(0.12, hammerV0);
                malletPulse = fcRaw * forceScale;
                if (ex.barGeometryMode == 2 && fcRaw > 0.0) {
                    // Maximum compression occurs as relative velocity crosses zero.
                    // Concentrate some radiated force there without modifying the
                    // unilateral solve. The shortest tips already have a fast edge.
                    const double v = deltaDotMid / hammerV0;
                    const double load = std::max(0.0, 1.0 - 6.0 * v * v);
                    const double core = (0.32 + 0.60 * cVelPow15) * std::clamp((590.0 - noteHz) / 300.0, 0.0, 1.0);
                    malletPulse *= 1.0 + core * (load * load - 0.23);
                }
            } else if (hammerProfileDirty) {
                refreshHammerCoeffs();
            }
            const double strikeBoost = 1.85;
            const double percScale   = (0.18 + 0.82 * snap) * strikeBoost;
            // Scale broadband tip-contact click by mallet hardness & velocity^1.5 so soft/pp stays warm & felt-like
            // while hard/ff strikes bloom with crisp metallic/wood attack!
            const double snapVelHard = (0.15 + 0.85 * tClamped) * cVelPow15;
            const double pickSnap    = (clickEnv > 0.0)
                ? ((white * 0.34 + pink * 0.44) * srNormNoise * clickEnv * (0.65 + 1.10 * fClamped)
                   * snapVelHard * snap * strikeBoost)
                : 0.0;
            const double brushCloud  = (pluckEnv > 0.0)
                ? (phisemMicro * pluckEnv * (0.22 + 0.35 * fClamped) * (0.25 + 0.75 * velocity) * percScale)
                : 0.0;
            const double bodyBurst   = (pluckEnv > 0.0)
                ? (pluckFilter.processLowpass(pink * 0.65 * srNormNoise) * pluckEnv
                   * (0.45 + 0.72 * fClamped) * (0.35 + 0.65 * velocity) * percScale)
                : 0.0;
            // With explicit hand contact the four masses already supply the
            // bulk of the impulse. Retain only the fast surface compression.
            const double hand = finiteClamp(ex.membraneCongaMix, 0.0, 1.0, 0.0);
            malletPulseSig = malletPulse * percScale * mW * (1.0 - 0.78 * hand);
            malletNoiseSig = (pickSnap + bodyBurst + brushCloud) * mW;
            if (ex.barGeometryMode == 2) {
                malletNoiseSig *= 0.16 + 0.46 * cVelPow15;
            }
            if (ex.membraneCongaMix >= 0.0 && ex.barGeometryMode < 0) {
                // The membrane radiates its own force-dependent contact noise.
                // Keep the tip excitation short and avoid a second broadband click.
                malletNoiseSig *= 0.14;
            }
            if (ex.barGeometryMode == 0) {
                // Discrete yarn fibres load the bar during compression. Tie
                // the roughness to the actual unilateral force so that the
                // upper bending modes receive a short, broadband impulse.
                malletNoiseSig *= 0.09;
                if (malletPulseSig > 0.0) {
                    // Evaluate the same yarn texture in physical time at every
                    // oversampling factor. One new fibre sample per 62.5 us.
                    const double t = hammerTimeSec - 0.5 / sampleRate;
                    const double phase = t * 16000.0;
                    if (static_cast<int>(phase) > yarnTick) {
                        yarnTick = static_cast<int>(phase);
                        yarnPrev = yarnNext;
                        yarnNext = yarnRng.nextBipolar();
                    }
                    const double fibre = std::lerp(yarnPrev, yarnNext, phase - yarnTick);
                    malletNoiseSig += malletPulseSig * fibre * (0.065 + 0.125 * cVelPow15);

                    // The core engages briefly near peak compression. Shape only
                    // the radiated force, leaving the unilateral solve intact.
                    const double x = (t - cYarnPeakSec) / 0.000125;
                    const double load = std::max(0.0, 1.0 - x * x);
                    malletPulseSig *= 0.86 + (0.35 + 0.19 * cVelPow15) * load * load;
                }
            }
        } else {
            hammerActive = false;
        }

        const double pluckIn = (eksStringSig + malletNoiseSig) * 0.24;
        const double pluckBase = (pluckIn == 0.0 && pluckSat.xPrev == 0.0) ? 0.0 : (pluckSat.process(pluckIn) * 4.0);
        const double malletSoft = (malletPulseSig > 0.0) ? (std::tanh(malletPulseSig * 0.055) * 18.0) : 0.0;
        const double pluckSig = pluckBase + malletSoft;
        lastPluckSig = pluckSig * velocity;

        // Per-Section Exciter Visual EQ: HPF + Mid Peaking Bell + Tone ZDF-SVF LP
        // Widen tone cutoff cleanly for stiff steel-string plectrum excitation so bright shimmer enters the waveguide!
        const double vTone = finiteClamp(ex.velToTone, 0.0, 1.0, 0.30);
        const double effTone = std::clamp(tone * ((1.0 - vTone * 0.7333333) + vTone * velocity)
                                          + 0.075 * steelChar * hW * (0.55 + 0.45 * velocity)
                                          + 0.065 * nylonChar * hW * velocity
                                          - 0.06 * harpHiReg * hW
                                          + (ex.barGeometryMode == 0 ? 0.15 * mW * velocity : 0.0)
                                          + (ex.barGeometryMode == 2 ? 0.21 * mW * std::clamp((noteHz - 400.0) / 750.0, 0.0, 1.0) : 0.0)
                                          + 0.09 * noteMalletHardOff * mW, 0.0, 1.0);
        if (effTone != cachedEffTone) {
            cachedEffTone = effTone;
            const double cutoffHz = 450.0 * std::pow(39.0, effTone);
            toneFilter.setParams(cutoffHz, 0.707, sampleRate);
            strikeToneFilter.copyCoeffsFrom(toneFilter);
        }

        // Soften overly sharp upper-register harp mid boost (+8 dB @ 4.9 kHz) & steel exciter mid cut (-2.4 dB @ 2.5 kHz)
        const double effExMidGain = (curExMidGain > 1.0)
            ? (1.0 + (curExMidGain - 1.0) * (1.0 - 0.58 * harpHiReg * hW))
            : (1.0 + (curExMidGain - 1.0) * (1.0 - 0.65 * steelChar * hW));

        double strike = pluckSig * velocity;
        if (strike == 0.0
            && strikeToneFilter.s1 == 0.0 && strikeToneFilter.s2 == 0.0
            && strikeHpfFilter.s1 == 0.0 && strikeHpfFilter.s2 == 0.0
            && strikeMidEqFilter.s1 == 0.0 && strikeMidEqFilter.s2 == 0.0) {
            lastStrike = 0.0;
        } else {
            if (curExHpfHz > 21.0) {
                strike = strikeHpfFilter.processHighpass(strike);
            }
            if (std::abs(effExMidGain - 1.0) > 0.005) {
                strike += strikeMidEqFilter.processBandpass(strike) * strikeMidEqFilter.k * (effExMidGain - 1.0);
            }
            lastStrike = strikeToneFilter.processLowpass(strike);
        }

        if (!computeAuxMixed) {
            return wPluck * lastStrike;
        }

        const double blSaw = (2.0 * oscPhase - 1.0) - polyBlep(oscPhase, dt);
        const double tri   = 1.0 - 4.0 * std::abs(oscPhase - 0.5);

        // 2. BOW: Warm rounded Helmholtz stick-slip + horsehair rosin catch transient + velocity-coupled friction
        double bowSig = 0.0;
        if (wBow > 1.0e-6) {
            // Slightly round the sharp sawtooth corner (finite slip time beta of real horsehair bow)
            const double warmHz = std::clamp(noteHz * (4.5 + 7.5 * force), 600.0, 0.42 * sampleRate);
            if (warmHz != cachedBowWarmHz) {
                cachedBowWarmHz = warmHz;
                cachedBowWarmA = std::exp(-kTwoPi * warmHz / sampleRate);
            }
            const double warmA = cachedBowWarmA;
            bowWarmLp = flushDenormal(warmA * bowWarmLp + (1.0 - warmA) * blSaw);
            const double helmholtz = bowWarmLp * (0.52 + 0.36 * force) + tri * (0.48 - 0.24 * force);
            const double rosinScale = exBowRosin;
            const double rosinSteady = pink * srNormNoise * (0.12 + 0.14 * force) * rosinScale;
            const double rosinCatch  = pink * srNormNoise * bowCatchEnv * (0.34 + 0.32 * force) * rosinScale;
            const double bowRaw = (helmholtz + rosinSteady) * bowDrift + rosinCatch;
            const double slip = (bowRaw * (0.58 + 0.62 * force) - resonatorVelFeedback * exBowVelFb)
                                * (1.05 + 1.15 * force);

            const double yMid = bowFriction.process(0.5 * (prevSlip + slip));
            const double yCur = bowFriction.process(slip);
            prevSlip = slip;
            const double bowNonlin = 0.5 * (yMid + yCur);

            const double bowHpHz = std::clamp(noteHz * exBowHpfRat, 40.0, 0.40 * sampleRate);
            if (bowHpHz != cachedBowHpHz) {
                cachedBowHpHz = bowHpHz;
                bowHpFilter.setParams(bowHpHz, 0.707, sampleRate);
            }
            bowSig = bowHpFilter.processHighpass(bowNonlin * sustainEnv + rosinCatch * 0.22 * (0.25 + 0.75 * sustainEnv)) * 0.088;
        }

        // 3. BREATH: Silky pink-air chiff + airy pitch-tracked flute/choir jet
        double breathSig = 0.0;
        if (wBreath > 1.0e-6) {
            const double chiff = pink * srNormNoise * clickEnv * 1.5;
            const double breathRaw = pink * srNormNoise * (0.95 + 1.15 * force) * sustainEnv;
            const double b1 = breathFilter1.processBandpass(breathRaw) * breathFilter1.k;
            const double b2 = breathFilter2.processBandpass(breathRaw) * breathFilter2.k;
            const double airTone = std::sin(kTwoPi * oscPhase) * 0.042 * sustainEnv * bowDrift * (0.4 + 0.6 * force);
            breathSig = (b1 * 0.32 + b2 * 0.30 + breathRaw * 0.14 + airTone + chiff * 0.45);
        }

        // 4. REED: Physical Pressure-Coupled Woodwind / Brass / Harmonium Reed Valve
        //    - PolyBLEP asymmetric reed pulse (clarinet/oboe/brass odd+even spectrum)
        //    - Coupled resonator pressure feedback -> 2x oversampled ADAA1 nonlinear reed valve
        //    - Crisp tonguing chiff + subtle air edge
        double reedSig = 0.0;
        if (wReed > 0.001 && (reedEnv > 1.0e-5 || clickEnv > 1.0e-4)) {
            const double reedBite = exGrainRate; // 1.0 default
            // Asymmetric pulse width: 0.48 (hollow clarinet odd harmonics) -> 0.22 (reedy oboe/brass bite)
            const double pw = std::clamp(0.49 - 0.18 * force - 0.06 * (reedBite - 1.0), 0.18, 0.50);
            double ph2 = oscPhase - pw;
            if (ph2 < 0.0) ph2 += 1.0;

            double blPulse = (oscPhase < pw) ? 1.0 : -1.0;
            blPulse += polyBlep(oscPhase, dt);
            blPulse -= polyBlep(ph2, dt);
            // Remove DC offset of asymmetric pulse (2*pw - 1)
            blPulse -= (2.0 * pw - 1.0);

            // Nonlinear pressure-flow coupling across the reed aperture
            const double reedDrive = (0.75 + 1.35 * force) * (0.65 + 0.35 * reedBite);
            const double airEdge = pink * srNormNoise * (0.05 + 0.06 * force);
            const double deltaP = (blPulse * 0.62 + blSaw * 0.22 + airEdge) * bowDrift * reedDrive
                                  - resonatorVelFeedback * exBowVelFb * 1.35;

            const double rMid = reedValve.process(0.5 * (prevReedP + deltaP));
            const double rCur = reedValve.process(deltaP);
            prevReedP = deltaP;
            const double reedFlow = 0.5 * (rMid + rCur);

            // Crisp tonguing transient at note start
            const double tongue = pink * srNormNoise * clickEnv * (0.55 + 0.65 * force);
            const double reedHpHz = std::clamp(noteHz * 0.92, 65.0, 0.40 * sampleRate);
            if (reedHpHz != cachedReedHpHz) {
                cachedReedHpHz = reedHpHz;
                reedHpFilter.setParams(reedHpHz, 0.707, sampleRate);
            }
            reedSig = reedHpFilter.processHighpass(reedFlow * 0.082 * reedEnv + tongue * 0.28);
        }

        double mixed = (wPluck * pluckSig + wBow * bowSig + wBreath * breathSig + wReed * reedSig) * velocity;
        if (curExHpfHz > 21.0) {
            mixed = exHpfFilter.processHighpass(mixed);
        }
        if (std::abs(effExMidGain - 1.0) > 0.005) {
            mixed += exMidEqFilter.processBandpass(mixed) * exMidEqFilter.k * (effExMidGain - 1.0);
        }
        return toneFilter.processLowpass(mixed);
    }
};

} // namespace chimerax::dsp
