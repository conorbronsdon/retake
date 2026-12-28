#pragma once
#include "body_irs.hpp"
#include "cavity_3d.hpp"
#include "dsp_utils.hpp"
#include "expert_params.hpp"
#include "grand_piano.hpp"
#include "master_fx.hpp"
#include "modulators.hpp"
#include "morph_exciter.hpp"
#include "morph_resonator.hpp"
#include "oversampler.hpp"
#include "pasp_exotic.hpp"
#include "pasp_junctions.hpp"
#include "performance/bow_performer.hpp"
#include "performance/brass_embouchure.hpp"
#include "performance/breath_performer.hpp"
#include "performance/percussion_performer.hpp"
#include "performance/performance_engine.hpp"
#include "performance/pluck_performer.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace chimerax::dsp {

// Compile-time guarantee: ArticulationCode -1 & 0..20 match chimera::perf::ArticulationIntent 1-to-1!
static_assert(static_cast<int>(ArticulationCode::Auto)          == -1);
static_assert(static_cast<int>(ArticulationCode::Default)       == static_cast<int>(chimera::perf::ArticulationIntent::Default));
static_assert(static_cast<int>(ArticulationCode::Legato)        == static_cast<int>(chimera::perf::ArticulationIntent::Legato));
static_assert(static_cast<int>(ArticulationCode::Staccato)      == static_cast<int>(chimera::perf::ArticulationIntent::Staccato));
static_assert(static_cast<int>(ArticulationCode::Accent)        == static_cast<int>(chimera::perf::ArticulationIntent::Accent));
static_assert(static_cast<int>(ArticulationCode::Marcato)       == static_cast<int>(chimera::perf::ArticulationIntent::Marcato));
static_assert(static_cast<int>(ArticulationCode::Tenuto)        == static_cast<int>(chimera::perf::ArticulationIntent::Tenuto));
static_assert(static_cast<int>(ArticulationCode::Spiccato)      == static_cast<int>(chimera::perf::ArticulationIntent::Spiccato));
static_assert(static_cast<int>(ArticulationCode::SulPonticello) == static_cast<int>(chimera::perf::ArticulationIntent::SulPonticello));
static_assert(static_cast<int>(ArticulationCode::SulTasto)      == static_cast<int>(chimera::perf::ArticulationIntent::SulTasto));
static_assert(static_cast<int>(ArticulationCode::TonguedTa)     == static_cast<int>(chimera::perf::ArticulationIntent::TonguedTa));
static_assert(static_cast<int>(ArticulationCode::TonguedDa)     == static_cast<int>(chimera::perf::ArticulationIntent::TonguedDa));
static_assert(static_cast<int>(ArticulationCode::TonguedKa)     == static_cast<int>(chimera::perf::ArticulationIntent::TonguedKa));
static_assert(static_cast<int>(ArticulationCode::BreathHa)      == static_cast<int>(chimera::perf::ArticulationIntent::BreathHa));
static_assert(static_cast<int>(ArticulationCode::CongaBass)     == static_cast<int>(chimera::perf::ArticulationIntent::CongaBass));
static_assert(static_cast<int>(ArticulationCode::CongaOpen)     == static_cast<int>(chimera::perf::ArticulationIntent::CongaOpen));
static_assert(static_cast<int>(ArticulationCode::CongaMuted)    == static_cast<int>(chimera::perf::ArticulationIntent::CongaMuted));
static_assert(static_cast<int>(ArticulationCode::CongaSlap)     == static_cast<int>(chimera::perf::ArticulationIntent::CongaSlap));
static_assert(static_cast<int>(ArticulationCode::HammerOn)      == static_cast<int>(chimera::perf::ArticulationIntent::HammerOn));
static_assert(static_cast<int>(ArticulationCode::PullOff)       == static_cast<int>(chimera::perf::ArticulationIntent::PullOff));
static_assert(static_cast<int>(ArticulationCode::PalmMute)      == static_cast<int>(chimera::perf::ArticulationIntent::PalmMute));
static_assert(static_cast<int>(ArticulationCode::Harmonic)      == static_cast<int>(chimera::perf::ArticulationIntent::Harmonic));
static_assert(static_cast<int>(ArticulationCode::LipSlur)       == chimera::perf::kArticulationIntentCount);

[[nodiscard]] inline constexpr chimera::perf::ArticulationIntent toPerformerIntent(int articCode) noexcept {
    if (articCode >= 0 && articCode < chimera::perf::kArticulationIntentCount) {
        return chimera::perf::articulationFromInt(articCode);
    }
    switch (static_cast<ArticulationCode>(articCode)) {
        case ArticulationCode::LipSlur:
        case ArticulationCode::SlideLegato:
            return chimera::perf::ArticulationIntent::Legato;
        case ArticulationCode::BowReversal:
            return chimera::perf::ArticulationIntent::Tenuto;
        case ArticulationCode::FluteMuraiki:
            return chimera::perf::ArticulationIntent::Accent;
        default:
            return chimera::perf::ArticulationIntent::Default;
    }
}

[[nodiscard]] inline double perfMacroDelta(double v) noexcept {
    if (!std::isfinite(v) || v < 0.0) return 0.0;
    return std::clamp(v, 0.0, 1.0) - 0.5;
}

[[nodiscard]] inline chimera::perf::MusicianControls buildMusicianControls(const ExpertParams& ex) noexcept {
    auto resolve01 = [](double v, double fallback = 0.5) noexcept {
        return (!std::isfinite(v) || v < 0.0) ? fallback : std::clamp(v, 0.0, 1.0);
    };
    const double h = std::isfinite(ex.humanize) ? std::clamp(ex.humanize, 0.0, 1.0) : 0.0;
    chimera::perf::MusicianControls c{};
    c.effort      = resolve01(ex.perfEffort, 0.5);
    c.touch       = resolve01(ex.perfTouch, 0.5);
    c.position    = resolve01(ex.perfPosition, 0.5);
    // Guarantee movement == 0.0 whenever humanize == 0 (strict bit-exact determinism!)
    c.movement    = (h <= 1.0e-5)
        ? 0.0
        : std::clamp(h * ((std::isfinite(ex.perfMovement) && ex.perfMovement >= 0.0)
                          ? (2.0 * std::clamp(ex.perfMovement, 0.0, 1.0))
                          : 1.0),
                     0.0, 1.0);
    c.expression  = resolve01(ex.perfExpression, 0.5);
    c.precision   = resolve01(ex.perfPrecision, 0.5);
    c.resonance   = resolve01(ex.perfResonance, 0.5);
    c.perspective = resolve01(ex.perfPerspective, 0.5);
    c.clampAll();
    return c;
}

struct EngineParams {
    double exciterX = 0.25;
    double exciterY = 0.25;
    double exciterForce = 0.65;
    double exciterTone = 0.60;

    double resonatorX = 0.30;
    double resonatorY = 0.20;
    double resonatorStiffness = 0.25;
    double resonatorDamping = 0.35;

    double couplingBridge = 0.45;
    bool spaceMode = true;
    double cavitySize = 0.50;
    double cavityWidth = 0.60;
    double cavityHeight = 0.45;
    double cavityDepth = 0.55;
    double wallMaterial = 0.35;
    double cavityFeedback = 0.55;
    double stereoWidth = 0.75;
    double micX = 0.65;
    double micY = 0.35;
    double outputGainDb = 0.0;
    int oversamplingFactor = 2; // 1 = 1x, 2 = 2x (default), 4 = 4x HIIR polyphase oversampling
    int bodyIrId = 0;           // 0 = Off/Bypass, 1..10 = Acoustic Body IRs (see body_irs.hpp)
    float bodyIrMix = 0.0f;     // 0.0..1.0 wet/dry blend for stereo Body IR Convolver

    // Phase 2: Expressive Sustain, Delayed Human Vibrato & Bow Hair/Scratch Physics
    float vibDelayMs = 0.0f;    // 0..500 ms delayed vibrato onset (0 = legacy immediate)
    float exprSwell = 0.0f;     // 0..1 living messa-di-voce sustain swell & pressure physics
    float bowHairWidth = 0.0f;  // 0..1 finite bow-hair ribbon contact smoothing (5.5..10 kHz)
    float bowScratch = 0.0f;    // 0..1 pre-Helmholtz bow-acceleration rosin bite transient

    std::array<ModSlotParams, 4> mods{};
    ExpertParams expert{};
    MasterFxParams masterFx{};
};

struct TelemetryRing {
    // The audio thread owns the bow. Publish its state once per block so
    // the editor never needs to inspect a live voice or infer slurs.
    struct BowTracking {
        std::atomic<float> course{-1.f}, travel{.5f}, speed{0.f}, force{0.f}, beta{.12f};
        std::array<std::atomic<int>, 4> stops{};  // -1 clear, 0 open, otherwise semitones above the open string
    } bow;

    // One coherent snapshot per block. The low byte holds MIDI+1
    // (zero at rest), the next holds normalized mouth pressure. The
    // high word is the continuous tenor slide position in units of 1/256.
    std::atomic<uint32_t> brass{0};

    // Full MIDI range for the piano, including short strikes between UI frames.
    std::array<std::atomic<uint64_t>, 2> pianoHeld{}, pianoStruck{}, pianoCaptured{};
    std::atomic<float> pianoPedalDepth{0};
    std::atomic<unsigned> pianoPedals{0}, pianoLatched{0};

    static constexpr size_t kScopeSize = 256;
    static constexpr size_t kFftSize = 4096;

    std::array<std::atomic<float>, kScopeSize> scopeSamples{};
    std::atomic<uint32_t> writePos{ 0 };

    // Full-rate (un-decimated) lock-free ring buffer for UI-thread 2048-pt FFT spectrum analyzer
    std::array<std::atomic<float>, kFftSize> fftSamples{};
    std::atomic<uint32_t> fftWritePos{ 0 };
    std::atomic<float> sampleRateHz{ 48000.0f };

    std::atomic<float> peakL{ 0.0f };
    std::atomic<float> peakR{ 0.0f };
    std::atomic<float> cavityEnergy{ 0.0f };
    std::atomic<float> exEnergy{ 0.0f };
    std::atomic<float> wgEnergy{ 0.0f };
    std::atomic<float> modalEnergy{ 0.0f };
    std::atomic<float> erEnergy{ 0.0f };
    std::atomic<float> bodyEnergy{ 0.0f };
    std::atomic<float> exEnvVal{ 0.0f };
    std::atomic<float> resEnvVal{ 0.0f };
    std::atomic<float> pitchOffsetSt{ 0.0f };
    std::atomic<float> pitchEnvProgress{ 1.0f };

    std::atomic<float> modExX{ 0.5f };
    std::atomic<float> modExY{ 0.5f };
    std::atomic<float> modResX{ 0.5f };
    std::atomic<float> modResY{ 0.5f };
    std::atomic<float> modMicX{ 0.5f };
    std::atomic<float> modMicY{ 0.5f };
    std::array<std::atomic<float>, 4> modSourceVal{};

    static_assert(std::atomic<float>::is_always_lock_free);

    inline void pushFftSample(float monoOut) noexcept {
        const uint32_t fIdx = fftWritePos.fetch_add(1u, std::memory_order_relaxed) & (kFftSize - 1u);
        fftSamples[fIdx].store(monoOut, std::memory_order_relaxed);
    }

    void pushSample(float coreMono, float outL, float outR, float cavEnergy,
                    float mExE, float mWgE, float mModE, float mErE, float mBodyE,
                    float mExEnv, float mResEnv, float mPitchSt, float mPitchProg,
                    float mExX, float mExY, float mResX, float mResY,
                    float mMicX, float mMicY, const std::array<float, 4>& modVals) noexcept {
        const uint32_t idx = writePos.fetch_add(1u, std::memory_order_relaxed) & (kScopeSize - 1u);
        scopeSamples[idx].store(coreMono, std::memory_order_relaxed);

        float curL = peakL.load(std::memory_order_relaxed);
        const float absL = std::abs(outL);
        while (absL > curL && !peakL.compare_exchange_weak(curL, absL, std::memory_order_relaxed)) {}

        float curR = peakR.load(std::memory_order_relaxed);
        const float absR = std::abs(outR);
        while (absR > curR && !peakR.compare_exchange_weak(curR, absR, std::memory_order_relaxed)) {}

        cavityEnergy.store(cavEnergy, std::memory_order_relaxed);
        exEnergy.store(mExE, std::memory_order_relaxed);
        wgEnergy.store(mWgE, std::memory_order_relaxed);
        modalEnergy.store(mModE, std::memory_order_relaxed);
        erEnergy.store(mErE, std::memory_order_relaxed);
        bodyEnergy.store(mBodyE, std::memory_order_relaxed);
        exEnvVal.store(mExEnv, std::memory_order_relaxed);
        resEnvVal.store(mResEnv, std::memory_order_relaxed);
        pitchOffsetSt.store(mPitchSt, std::memory_order_relaxed);
        pitchEnvProgress.store(mPitchProg, std::memory_order_relaxed);
        modExX.store(mExX, std::memory_order_relaxed);
        modExY.store(mExY, std::memory_order_relaxed);
        modResX.store(mResX, std::memory_order_relaxed);
        modResY.store(mResY, std::memory_order_relaxed);
        modMicX.store(mMicX, std::memory_order_relaxed);
        modMicY.store(mMicY, std::memory_order_relaxed);
        for (size_t i = 0; i < 4; ++i) {
            modSourceVal[i].store(modVals[i], std::memory_order_relaxed);
        }
    }
};

// Unity slope at the +12 dBFS knee, with bounded output above it.
struct TransparentCeiling {
    static constexpr double kThresh = 3.9810717055349722;
    static constexpr double kHeadroom = 0.35;

    [[nodiscard]] static double process(double x, double thresh = kThresh, bool enabled = true) noexcept {
        if (!enabled) return std::clamp(x, -4.5, 4.5);
        const double th = std::clamp(thresh, 0.40, 4.0);
        const double excess = std::abs(x) - th;
        if (excess <= 0.0) return x;
        // For thresholds below 0 dBFS, keep asymptotic ceiling strictly under 0.99 (-0.09 dBFS)
        // so polyphonic fortissimo chords can never hard-clip the DAC.
        const double hr = (th < 0.99) ? std::min(kHeadroom, 0.99 - th) : kHeadroom;
        return std::copysign(th + hr * std::tanh(excess / hr), x);
    }
};

// ============================================================================
// Zero-Latency, Block-Size-Invariant Stereo Acoustic Body IR Convolver
//   - Direct 512-tap (48 kHz) SIMD-friendly duplicated-ring FIR (up to 2048 taps @ 192 kHz)
//   - Minimum-phase spectral resampling inside prepare() preserves exact physical
//     wood/bell formant frequencies (Hz) across 44.1k, 48k, 88.2k, 96k, 192k
//   - Per-sample mix smoothing + 12 ms smoothstep crossfade on live IR switching
//   - Zero audio-thread allocations; exact 0.000e+00 block-size & reset determinism
// ============================================================================
struct BodyIrConvolver {
    static constexpr int kNumIrs = chimerax::kBodyIrCount;
    static constexpr size_t kSrcLen = static_cast<size_t>(chimerax::kBodyIrLen);
    static constexpr size_t kMaxTaps = 2048;

    double sampleRate = chimerax::kBodyIrSampleRate;
    size_t activeLen = kSrcLen; // always a multiple of 4, <= kMaxTaps

    std::array<std::vector<float>, static_cast<size_t>(kNumIrs)> irs{};
    std::vector<float> ringL;
    std::vector<float> ringR;
    size_t writePos = 0;

    int activeIrId = 0;
    int prevIrId = 0;
    int xfadeSamples = 576;
    int xfadeRem = 0;
    OnePoleSmoother smMix;

    static void fftRadix2(std::vector<double>& re, std::vector<double>& im, bool inverse) noexcept {
        const size_t n = re.size();
        for (size_t i = 1, j = 0; i < n; ++i) {
            size_t bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) {
                std::swap(re[i], re[j]);
                std::swap(im[i], im[j]);
            }
        }
        for (size_t len = 2; len <= n; len <<= 1) {
            const double ang = (inverse ? 2.0 : -2.0) * kPi / static_cast<double>(len);
            const double wRe = std::cos(ang);
            const double wIm = std::sin(ang);
            for (size_t i = 0; i < n; i += len) {
                double curRe = 1.0, curIm = 0.0;
                const size_t half = len >> 1;
                for (size_t j = 0; j < half; ++j) {
                    const size_t uIdx = i + j;
                    const size_t vIdx = uIdx + half;
                    const double uRe = re[uIdx], uIm = im[uIdx];
                    const double vRe = re[vIdx] * curRe - im[vIdx] * curIm;
                    const double vIm = re[vIdx] * curIm + im[vIdx] * curRe;
                    re[uIdx] = uRe + vRe;
                    im[uIdx] = uIm + vIm;
                    re[vIdx] = uRe - vRe;
                    im[vIdx] = uIm - vIm;
                    const double nextRe = curRe * wRe - curIm * wIm;
                    curIm = curRe * wIm + curIm * wRe;
                    curRe = nextRe;
                }
            }
        }
        if (inverse) {
            const double invN = 1.0 / static_cast<double>(n);
            for (size_t i = 0; i < n; ++i) {
                re[i] *= invN;
                im[i] *= invN;
            }
        }
    }

    void resampleIrFrom48k(const std::array<float, kSrcLen>& src, std::vector<float>& dst) const {
        dst.assign(activeLen, 0.0f);
        if (std::abs(sampleRate - chimerax::kBodyIrSampleRate) < 1.0) {
            const size_t nCopy = std::min(kSrcLen, activeLen);
            for (size_t i = 0; i < nCopy; ++i) dst[i] = src[i];
            return;
        }

        // Exact unit-impulse fast path (e.g. slot 0 / Off)
        bool isUnitImpulse = (std::abs(src[0] - 1.0f) < 1.0e-6f);
        if (isUnitImpulse) {
            for (size_t i = 1; i < kSrcLen; ++i) {
                if (std::abs(src[i]) > 1.0e-7f) {
                    isUnitImpulse = false;
                    break;
                }
            }
        }
        if (isUnitImpulse) {
            dst[0] = 1.0f;
            return;
        }

        // Minimum-phase spectral resampling: evaluates log|H_48k(f)| at target SR bins
        // and reconstructs strictly causal minimum-phase FIR of exact physical duration (10.67 ms).
        constexpr size_t kSrcFft = 2048;
        std::vector<double> sRe(kSrcFft, 0.0), sIm(kSrcFft, 0.0);
        for (size_t i = 0; i < kSrcLen; ++i) sRe[i] = static_cast<double>(src[i]);
        fftRadix2(sRe, sIm, false);

        std::vector<double> srcLogMag(kSrcFft / 2 + 1, 0.0);
        for (size_t k = 0; k <= kSrcFft / 2; ++k) {
            const double mag = std::hypot(sRe[k], sIm[k]);
            srcLogMag[k] = std::log(std::max(1.0e-5, mag));
        }

        constexpr size_t kDstFft = 4096;
        std::vector<double> dRe(kDstFft, 0.0), dIm(kDstFft, 0.0);
        const double maxSrcHz = 0.48 * chimerax::kBodyIrSampleRate;
        for (size_t k = 0; k <= kDstFft / 2; ++k) {
            const double fHz = static_cast<double>(k) * sampleRate / static_cast<double>(kDstFft);
            const double fClamp = std::min(fHz, maxSrcHz);
            const double binPos = fClamp * static_cast<double>(kSrcFft) / chimerax::kBodyIrSampleRate;
            const size_t b0 = std::min(static_cast<size_t>(binPos), kSrcFft / 2 - 1);
            const double frac = std::clamp(binPos - static_cast<double>(b0), 0.0, 1.0);
            const double lm = srcLogMag[b0] + frac * (srcLogMag[b0 + 1] - srcLogMag[b0]);
            dRe[k] = lm;
            if (k > 0 && k < kDstFft / 2) {
                dRe[kDstFft - k] = lm;
            }
        }

        // Real cepstrum -> causal minimum-phase fold
        fftRadix2(dRe, dIm, true);
        std::fill(dIm.begin(), dIm.end(), 0.0);
        for (size_t k = 1; k < kDstFft / 2; ++k) dRe[k] *= 2.0;
        for (size_t k = kDstFft / 2 + 1; k < kDstFft; ++k) dRe[k] = 0.0;

        // Analytic log-spectrum -> complex minimum-phase H(f) -> time-domain FIR
        fftRadix2(dRe, dIm, false);
        for (size_t k = 0; k < kDstFft; ++k) {
            const double mag = std::exp(std::clamp(dRe[k], -14.0, 6.0));
            const double ph  = dIm[k];
            dRe[k] = mag * std::cos(ph);
            dIm[k] = mag * std::sin(ph);
        }
        fftRadix2(dRe, dIm, true);

        const size_t fadeLen = std::max<size_t>(16, activeLen / 10);
        for (size_t i = 0; i < activeLen; ++i) {
            double w = 1.0;
            if (i >= activeLen - fadeLen) {
                const double u = static_cast<double>(i - (activeLen - fadeLen)) / static_cast<double>(fadeLen);
                w = 0.5 * (1.0 + std::cos(kPi * u));
            }
            dst[i] = static_cast<float>(flushDenormal(dRe[i] * w));
        }
    }

    void prepare(double newSampleRate) {
        sampleRate = std::max(newSampleRate, 8000.0);
        const double ratio = sampleRate / chimerax::kBodyIrSampleRate;
        size_t len = static_cast<size_t>(std::lround(static_cast<double>(kSrcLen) * ratio));
        len = std::clamp<size_t>(len, 64, kMaxTaps);
        len = (len + 3u) & ~size_t(3u);
        if (len > kMaxTaps) len = kMaxTaps;
        activeLen = len;

        for (int id = 0; id < kNumIrs; ++id) {
            if (id == 0) {
                irs[0].assign(activeLen, 0.0f);
                irs[0][0] = 1.0f;
            } else {
                resampleIrFrom48k(chimerax::kBodyIrTable[static_cast<size_t>(id)], irs[static_cast<size_t>(id)]);
            }
        }

        ringL.assign(kMaxTaps * 2, 0.0f);
        ringR.assign(kMaxTaps * 2, 0.0f);
        writePos = 0;
        xfadeSamples = std::max(1, static_cast<int>(std::lround(0.012 * sampleRate)));
        xfadeRem = 0;
        smMix.setTimeConstant(sampleRate, 0.010);
        smMix.snap(0.0);
    }

    void setCustomIrForTest(int slot, const std::array<float, kSrcLen>& ir48k) {
        if (slot <= 0 || slot >= kNumIrs) return;
        resampleIrFrom48k(ir48k, irs[static_cast<size_t>(slot)]);
    }

    void reset() noexcept {
        std::fill(ringL.begin(), ringL.end(), 0.0f);
        std::fill(ringR.begin(), ringR.end(), 0.0f);
        writePos = 0;
        xfadeRem = 0;
        prevIrId = activeIrId;
    }

    void snap(int irId, double mix) noexcept {
        const int clampedId = std::clamp(irId, 0, kNumIrs - 1);
        activeIrId = clampedId;
        prevIrId = clampedId;
        xfadeRem = 0;
        smMix.snap(std::clamp(mix, 0.0, 1.0));
    }

    void setTarget(int irId, double mix) noexcept {
        const int clampedId = std::clamp(irId, 0, kNumIrs - 1);
        if (clampedId != activeIrId) {
            prevIrId = activeIrId;
            activeIrId = clampedId;
            xfadeRem = xfadeSamples;
        }
        smMix.setTarget(std::clamp(mix, 0.0, 1.0));
    }

    inline void convolveStereo(int irId, double& outL, double& outR) const noexcept {
        if (irId == 0) {
            outL = static_cast<double>(ringL[writePos]);
            outR = static_cast<double>(ringR[writePos]);
            return;
        }
        const float* xL = ringL.data() + writePos;
        const float* xR = ringR.data() + writePos;
        const float* h  = irs[static_cast<size_t>(irId)].data();
        const size_t n  = activeLen;

        float aL0 = 0.0f, aL1 = 0.0f, aL2 = 0.0f, aL3 = 0.0f;
        float aR0 = 0.0f, aR1 = 0.0f, aR2 = 0.0f, aR3 = 0.0f;
        for (size_t k = 0; k < n; k += 4) {
            const float h0 = h[k + 0];
            const float h1 = h[k + 1];
            const float h2 = h[k + 2];
            const float h3 = h[k + 3];
            aL0 += xL[k + 0] * h0;
            aL1 += xL[k + 1] * h1;
            aL2 += xL[k + 2] * h2;
            aL3 += xL[k + 3] * h3;
            aR0 += xR[k + 0] * h0;
            aR1 += xR[k + 1] * h1;
            aR2 += xR[k + 2] * h2;
            aR3 += xR[k + 3] * h3;
        }
        outL = static_cast<double>((aL0 + aL1) + (aL2 + aL3));
        outR = static_cast<double>((aR0 + aR1) + (aR2 + aR3));
    }

    inline void processSample(double& inL, double& inR) noexcept {
        if (ringL.empty() || activeLen == 0) return;

        const double dryL = flushDenormal(inL);
        const double dryR = flushDenormal(inR);
        const float xL = static_cast<float>(dryL);
        const float xR = static_cast<float>(dryR);

        // Always update duplicated ring buffer so enabling/switching IR mid-note is click-free
        writePos = (writePos == 0) ? (kMaxTaps - 1u) : (writePos - 1u);
        ringL[writePos] = xL;
        ringL[writePos + kMaxTaps] = xL;
        ringR[writePos] = xR;
        ringR[writePos + kMaxTaps] = xR;

        const double mix = smMix.next();
        if (xfadeRem == 0 && (mix <= 1.0e-6 || activeIrId == 0)) {
            inL = dryL;
            inR = dryR;
            return;
        }

        double wetL = dryL, wetR = dryR;
        convolveStereo(activeIrId, wetL, wetR);

        if (xfadeRem > 0) {
            double prevL = dryL, prevR = dryR;
            convolveStereo(prevIrId, prevL, prevR);
            const double t = 1.0 - static_cast<double>(xfadeRem) / static_cast<double>(xfadeSamples);
            const double alpha = t * t * (3.0 - 2.0 * t); // C1 smoothstep crossfade
            wetL = prevL + (wetL - prevL) * alpha;
            wetR = prevR + (wetR - prevR) * alpha;
            --xfadeRem;
        }

        inL = dryL + (wetL - dryL) * mix;
        inR = dryR + (wetR - dryR) * mix;
    }
};

// Explicit Physical Articulation State Machine (Phase 2A)
// Unified across startNote / legatoToNote / releaseNote for all instrument families.
enum class ArticulationState : int {
    Default = 0,
    // Plucked Strings (Guitar 00/01 & Harp 02)
    Pluck,
    HammerOn,       // Guitar ascending overlap <= 4 st -> soft fingertip tap via setPluckArticulation
    PullOff,        // Guitar descending overlap <= 4 st -> finger snap-release via setPluckArticulation
    DampRelease,    // Guitar palm mute / Harp deliberate hand-damp (CC67)
    FreeRingOut,    // Harp / Gong / Bowl / Handpan / Sitar natural ring-out on note-off
    // Bowed Strings (Violin 03, Cello 04, Sul Ponticello 05)
    BowOnset,       // Cold bow catch
    BowReversal,    // Guettler bow-direction reversal (+1 <-> -1)
    FingerChange,   // Same-string finger-stop slur (Doppler-free XDL)
    StringCrossing, // Adjacent string crossing (soft warm catch, previous string rings out)
    // Brass (Trumpet 06, French Horn 07, Trombone 08, Tuba 24)
    TonguedAttack,  // Crisp tongue seal -> release
    LipSlur,        // Overlapping brass slur -> smooth lip tension ramp, articScale=0, useXdl=true
    SlideLegato,    // Trombone continuous bore glide (useXdl=false)
    // Woodwinds (Clarinet 09, Sax 10, Flute 11, Shakuhachi 12)
    FingerLegato,   // Overlapping XDL tonehole switch, continuous breath (articScale=0)
    Portato,        // Connected gentle tonguing (articScale ~ 0.60)
    Muraiki,        // Shakuhachi explosive breath attack (vel > 0.88 or fluteMuraiki > 0.05)
    // Hand Drums / Conga (16)
    CongaBass,      // 0 = BassTone
    CongaOpen,      // 1 = OpenTone
    CongaMuted,     // 2 = MutedTone
    CongaSlap       // 3 = CrispSlap
};

struct TenorControls {
    double pressure = 1.0, jaw = 0.0, tract = 0.0, vibrato = 0.0;
};

struct VoiceExpressiveParams {
    double vibDelayMs = 0.0;
    double exprSwell = 0.0;
    double bowHairWidth = 0.0;
    double bowScratch = 0.0;
    double liveExpr = 1.0;
    bool damperActive = false;
    const chimera::perf::PerformerState* perfState = nullptr;
    const chimera::perf::MusicianControls* musControls = nullptr;
    uint64_t sampleClock = 0;
    TenorControls tenor{};
    const chimera::perf::BowPerformer* sharedArm = nullptr;
};

struct ChimeraVoice {
    MorphExciter exciter;
    MorphResonator resonator;
    PaspBowedString paspBow;
    PaspReedBore paspReed;
    PaspReedBore paspCone;
    PaspAirJetFlute paspFlute;
    PaspBrassHorn paspBrass;
    PaspVocalTract paspVocal;
    PaspBellShell paspBell;
    PaspHelmholtzVessel paspVessel;
    PaspDispersiveSpring paspSpring;
    // Chimera v2 Per-Voice Physical Performers (0 FLOPs when inactive!)
    chimera::perf::BowPerformer bowPerformer;
    chimera::perf::BrassEmbouchure brassEmb;
    chimera::perf::BreathPerformer breathPerf;
    chimera::perf::PercussionPerformer percPerformer;
    uint64_t voiceSeed = 0xA5A50000ULL;
    bool bowPerformerActive = false;
    bool brassEmbActive = false;
    bool breathPerfActive = false;
    bool percCongaActive = false;
    double pluckBetaOverride = -1.0;
    bool pluckHarmonicMode = false;
    CubicDelayLine harmCombDelay;
    int harmCombDrain = 0;
    int resolvedCongaArtic = -1;
    uint64_t lastBreathStepSample = 0;
    bool hasBreathHistory = false;
    double cachedHandpanStrikePos = -2.0;
    double lastVoiceRms = 0.0;
    ZdfSvf paspMidEq;
    ZdfSvf paspMidEqR;
    double lastPaspMidGain = 1.0;
    int paspEqCountdown = 0;
    double cachedResMidHz = -1.0;
    double cachedResMidDb = 1.0e9;
    double cachedCurveSt = 0.0;
    double cachedCurveMult = 1.0;
    double cachedRelScale = -1.0;
    double cachedRelDamp = -1.0;
    double cachedRelCoeff = 0.999;
    double cachedExEqX = -1.0;
    double cachedExEqY = -1.0;
    double cachedExEqPow = 1.0;

    // Smoothed ~25 ms peak-hold activity envelopes so zero-crossings NEVER prematurely freeze a ringing waveguide!
    enum PaspActIdx : size_t {
        kActBow = 0, kActReed, kActCone, kActFlute, kActBrass,
        kActVocal, kActBell, kActVessel, kActSpring, kActCount
    };
    std::array<double, kActCount> paspActivity{};
    double activityDecayCoeff = 0.999;

    // Smooth key-off damper & live family/topology switch tracking
    double relDampSmooth = 0.0;
    double relDampCoeff = 0.998;
    int lastResFamily = -1;
    int lastResTopo = -1;

    bool active = false;
    bool held = false;
    unsigned overlappingNotes = 0;
    bool sustained = false;
    int midiNote = -1;
    uint64_t age = 0;

    double panL = 1.0;
    double panR = 1.0;

    double sampleRate = 48000.0;
    double ampEnv = 0.0;
    double pitchEnvPhase = 1.0;
    double pitchRelEnv = 0.0;
    double glideSemiOffset = 0.0;
    double legatoGlideMs = 0.0;
    double lastActiveHz = 0.0;
    double pitchVel = 1.0;
    double celloGain = 1.0;
    double celloTargetGain = 1.0;

    // A finger or valve change can leave a body or bore ringing. New velocity, pan
    // or vibrato phase can otherwise multiply that waveform by a step.
    struct VoiceReadout {
        double velocity = -1.0;
        double left = 1.0, right = 1.0, shimmer = 1.0;

        void follow(double v, double l, double r, double s, double alpha) noexcept {
            if (velocity < 0.0) {
                *this = {v, l, r, s};  // preserve the first attack
                return;
            }
            velocity += alpha * (v - velocity);
            left += alpha * (l - left);
            right += alpha * (r - right);
            shimmer += alpha * (s - shimmer);
        }
    } voiceReadout;
    double lastPitchSt = 0.0;
    uint64_t samplesSinceStart = 0;
    uint64_t samplesSinceRelease = 0;
    double stealTailL = 0.0, stealTailR = 0.0;
    double stealTailGain = 0.0;
    double stealFadeCoeff = 0.99;

    double lastL = 0.0, lastR = 0.0;

    // Per-note physical gesture randomization bundle (drawn once per noteOn from engine noteRng)
    struct NoteStochastic {
        double pitchCents    = 0.0;
        double attackScoopSt = 0.0;
        double forceMult     = 1.0;
        double toneOff       = 0.0;
        double dampOff       = 0.0;
        double attMult       = 1.0;
        double tongueGain    = 1.0;
        double tongueColor   = 1.0;
        double pluckPosOff   = 0.0;
        double pickDirOff    = 0.0;
        double pickSnapMult  = 1.0;
        double bowPosOff     = 0.0;
        double bowSlopeMult  = 1.0;
        double rosinMult     = 1.0;
        double lipTensOff    = 0.0;
        double panOff        = 0.0;
        double vibInitPhase  = 0.0;
        double vibRateMult   = 1.0;
        double vibDelayMult  = 1.0;
        void reset() noexcept { *this = NoteStochastic{}; }
    } stoch;
    double stochAttackEnv = 0.0;
    double stochAttackCoeff = 0.999;

    // Phase 2: Delayed Human Vibrato, Living Messa di Voce Swell & Bow Hair/Scratch Physics
    double exprVibPhase = 0.0;
    double exprVibDelayTimer = 0.0;
    double exprVibEnv = 0.0;
    double exprVibEnvCoeff = 0.999;
    double exprVibWanderA = 0.0;
    double exprVibWanderB = 0.0;
    double exprVoiceSeedPhase = 0.0;

    // Approximate radiating efficiency away from the nominal mf operating
    // point. Smooth key changes independently of the respiratory envelope.
    static double tenorProjection(double velocity) noexcept {
        const double v = std::clamp(velocity / 0.78, 0.3, 1.28);
        return v * v;
    }
    double tenorLevel = 1.0;
    double swellTimeSec = 0.0;
    double swellFloor = 0.80;
    double swellBloomSec = 0.28;
    double swellDriftA = 0.0;
    double swellDriftB = 0.0;
    double swellSmooth = 1.0;
    double swellSmoothCoeff = 0.999;

    double bowHairLpState = 0.0;
    double bowHairLpAlpha = 0.0;
    double lastBowHairWidth = -1.0;
    double bowGripEnv = 0.0;
    double bowGripTauSec = 0.028;
    double bowGripDecay = 0.999;
    double bowScratchEnv = 0.0;
    double bowScratchTauSec = 0.022;
    double bowScratchDecay = 0.999;
    double prevBowVelEst = 0.0;
    double bowAccelEnv = 0.0;
    double bowAccelDecay = 0.999;
    ZdfSvf bowScratchBp;

    // Phase 2A: Explicit Physical Articulation State Machine, Free Ring-Out & Physical Component Caches
    ArticulationState articulation = ArticulationState::Default;
    int explicitArticCode = -1; // ArticulationCode (-1 = Auto)
    uint8_t noteSource = 0;     // 0 = Host MIDI/UI, 1 = DemoMidiPlayer
    bool freeRingOut = false;
    bool handDamped = false;
    double ringOutSilenceSec = 0.0;
    double ringOutTotalSec = 0.0;

    double lipSlurEnv = 0.0;
    double lipSlurDecay = 0.999;
    double lipSlurDelta = 0.0;
    double muraikiBurstEnv = 0.0;
    double muraikiBurstDecay = 0.999;

    int cachedBarGeoMode = -1;
    int cachedMagPickupMode = -1;
    double cachedBarStiff = -1.0;
    double cachedBarMetalMix = -2.0;
    double cachedBarPickupDrive = -1.0;
    int cachedMembArtic = -2;
    double cachedMembCongaMix = -2.0;
    bool cachedStringProfileActive = false;
    bool cachedFreeRingOut = false;
    bool cachedHandDamp = false;
    double cachedSteelAmt = -1.0;

    using ExpressiveParams = VoiceExpressiveParams;

    struct VoiceStereo {
        double left;
        double right;
        double exEnergy;
        double wgEnergy;
        double modalEnergy;
    };

    void prepare(double maxSr, uint64_t seed) {
        voiceSeed = (seed == 0ULL) ? 0xA5A50000ULL : seed;
        exprVoiceSeedPhase = static_cast<double>(voiceSeed % 997ULL) / 997.0;
        exciter.prepare(maxSr, voiceSeed);
        resonator.prepare(maxSr);
        paspBow.prepare(maxSr);
        paspReed.prepare(maxSr);
        paspCone.prepare(maxSr);
        paspFlute.prepare(maxSr);
        paspBrass.prepare(maxSr);
        paspVocal.prepare(maxSr);
        paspBell.prepare(maxSr);
        paspVessel.prepare(maxSr);
        paspSpring.prepare(maxSr);
        bowPerformer.prepare(maxSr, chimera::perf::BowedInstrumentType::Violin);
        brassEmb.prepare(maxSr, chimera::perf::BrassInstrumentType::Trumpet, 1000.0);
        breathPerf.prepare(maxSr, voiceSeed ^ 0x57494E44ULL);
        percPerformer.prepare(maxSr, voiceSeed ^ 0x50E8C105ULL);
        harmCombDelay.prepare(static_cast<uint32_t>(std::ceil(maxSr / 35.0)) + 16u);
        setOperatingRate(maxSr);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        const double oldSr = std::max(sampleRate, 8000.0);
        const double newSr = std::max(sr, 8000.0);
        if (std::abs(newSr - oldSr) > 1.0) {
            const double ratio = newSr / oldSr;
            samplesSinceStart   = static_cast<uint64_t>(std::llround(static_cast<double>(samplesSinceStart) * ratio));
            samplesSinceRelease = static_cast<uint64_t>(std::llround(static_cast<double>(samplesSinceRelease) * ratio));
            if (hasBreathHistory) {
                lastBreathStepSample = static_cast<uint64_t>(std::llround(static_cast<double>(lastBreathStepSample) * ratio));
            }
        }
        sampleRate = newSr;
        exciter.setOperatingRate(sampleRate);
        resonator.setOperatingRate(sampleRate);
        paspBow.setOperatingRate(sampleRate);
        paspReed.setOperatingRate(sampleRate);
        paspCone.setOperatingRate(sampleRate);
        paspFlute.setOperatingRate(sampleRate);
        paspBrass.setOperatingRate(sampleRate);
        paspVocal.setOperatingRate(sampleRate);
        paspBell.setOperatingRate(sampleRate);
        paspVessel.setOperatingRate(sampleRate);
        paspSpring.setOperatingRate(sampleRate);
        if (std::abs(newSr - oldSr) > 1.0) {
            bowPerformer.sampleRate = sampleRate;
            bowPerformer.invSampleRate = 1.0 / sampleRate;
            breathPerf.sampleRate = sampleRate;
            breathPerf.controlStepSamples = std::max(1, static_cast<int>(std::llround(sampleRate / 1000.0)));
            breathPerf.controlDt = static_cast<double>(breathPerf.controlStepSamples) / sampleRate;
            percPerformer.sampleRate = sampleRate;
            percPerformer.handContact.sampleRate = sampleRate;
        }
        brassEmb.setOperatingRate(sampleRate, 1000.0);
        paspMidEq.setParams(1400.0, 1.15, sampleRate);
        paspMidEqR.copyCoeffsFrom(paspMidEq);
        paspEqCountdown = 0;
        cachedResMidHz = -1.0;
        cachedResMidDb = 1.0e9;
        cachedCurveSt = 0.0;
        cachedCurveMult = 1.0;
        cachedRelScale = -1.0;
        cachedRelDamp = -1.0;
        cachedExEqX = -1.0;
        cachedExEqY = -1.0;
        cachedExEqPow = 1.0;
        stealFadeCoeff = std::exp(-1.0 / (0.005 * sampleRate));
        stochAttackCoeff = std::exp(-1.0 / (0.042 * sampleRate));
        activityDecayCoeff = std::exp(-1.0 / (0.025 * sampleRate));
        relDampCoeff = std::exp(-1.0 / (0.012 * sampleRate));
        exprVibEnvCoeff = std::exp(-1.0 / (0.025 * sampleRate));
        swellSmoothCoeff = std::exp(-1.0 / (0.012 * sampleRate));
        bowAccelDecay = std::exp(-1.0 / (0.018 * sampleRate));
        bowGripDecay = std::exp(-1.0 / (std::max(0.002, bowGripTauSec) * sampleRate));
        bowScratchDecay = std::exp(-1.0 / (std::max(0.002, bowScratchTauSec) * sampleRate));
        lipSlurDecay = std::exp(-1.0 / (0.032 * sampleRate));
        muraikiBurstDecay = std::exp(-1.0 / (0.055 * sampleRate));
        bowScratchBp.setParams(std::clamp(2400.0, 1200.0, 0.38 * sampleRate), 0.90, sampleRate);
        lastBowHairWidth = -1.0;
    }

    // Clears delay buffers & filter state cleanly on live OS switch (preserves active held performers!)
    void clearDelayState() noexcept {
        resonator.reset();
        harmCombDelay.reset();
        harmCombDrain = 0;
        paspBow.reset();
        paspReed.reset();
        paspCone.reset();
        paspFlute.reset();
        paspBrass.reset();
        // Clear ONLY acoustic delay/filter memory on paspVocal — preserve vocalPerformer, singers, noteActive & noteTimeSec!
        for (int t = 0; t < PaspVocalTract::kNumTracts; ++t) {
            paspVocal.tracts[static_cast<size_t>(t)].reset(PaspVocalTract::kTractProfiles[static_cast<size_t>(t)]);
        }
        paspVocal.aspBp.reset();
        paspVocal.lipHp.reset();
        paspVocal.chestF1.reset();
        paspVocal.nasalCut.reset();
        paspVocal.singerFormant.reset();
        paspVocal.warmthLp.reset();
        paspVocal.dcOut.reset();
        paspVocal.extInterp.reset();
        paspVocal.sympInterp.reset();
        paspVocal.outDecim.reset();
        paspVocal.coeffCountdown = 0;
        paspBell.reset();
        paspVessel.reset();
        paspSpring.reset();
        cachedHandpanStrikePos = -2.0;
        lastVoiceRms = 0.0;
        paspMidEq.reset();
        paspMidEqR.reset();
        paspEqCountdown = 0;
        paspActivity.fill(0.0);
        stealTailL = stealTailR = 0.0;
        stealTailGain = 0.0;
        lastL = lastR = 0.0;
        bowHairLpState = 0.0;
        prevBowVelEst = 0.0;
        bowAccelEnv = 0.0;
        bowScratchBp.reset();
    }

    [[nodiscard]] inline bool isModuleActive(size_t idx, double weight) const noexcept {
        return (weight > 1.0e-4) || (paspActivity[idx] > 1.0e-6);
    }

    inline void updateModuleActivity(size_t idx, double absVal) noexcept {
        const double decayed = flushDenormal(paspActivity[idx] * activityDecayCoeff);
        paspActivity[idx] = (absVal > decayed) ? absVal : decayed;
    }

    void reset() noexcept {
        exciter.reset();
        resonator.reset();
        paspBow.reset();
        paspReed.reset();
        paspCone.reset();
        paspFlute.reset();
        paspBrass.reset();
        paspVocal.reset();
        paspBell.reset();
        paspVessel.reset();
        paspSpring.reset();
        bowPerformer.reset(voiceSeed ^ 0xB0705712ULL);
        brassEmb.reset(voiceSeed ^ 0xB8A55E3BULL);
        // The tract motor initializes from the base voicing. Don't seed
        // a new performance with the last note's register.
        breathPerf.setOralVoicing(0.0);
        breathPerf.reset(voiceSeed ^ 0x57494E44ULL);
        percPerformer.reset(voiceSeed ^ 0x50E8C105ULL);
        bowPerformerActive = false;
        brassEmbActive = false;
        breathPerfActive = false;
        percCongaActive = false;
        pluckBetaOverride = -1.0;
        pluckHarmonicMode = false;
        harmCombDelay.reset();
        harmCombDrain = 0;
        resolvedCongaArtic = -1;
        lastBreathStepSample = 0;
        hasBreathHistory = false;
        cachedHandpanStrikePos = -2.0;
        paspReed.clearPerformerDrive();
        paspCone.clearPerformerDrive();
        paspFlute.clearPerformerDrive();
        paspVocal.vocalPerformer.setMovement(0.0);
        lastVoiceRms = 0.0;
        paspMidEq.reset();
        paspMidEqR.reset();
        lastPaspMidGain = 1.0;
        paspEqCountdown = 0;
        cachedResMidHz = -1.0;
        cachedResMidDb = 1.0e9;
        cachedCurveSt = 0.0;
        cachedCurveMult = 1.0;
        cachedRelScale = -1.0;
        cachedRelDamp = -1.0;
        cachedExEqX = -1.0;
        cachedExEqY = -1.0;
        cachedExEqPow = 1.0;
        paspActivity.fill(0.0);
        relDampSmooth = 0.0;
        lastResFamily = -1;
        lastResTopo = -1;
        active = false;
        held = false;
        overlappingNotes = 0;
        sustained = false;
        midiNote = -1;
        age = 0;
        panL = panR = 1.0;
        ampEnv = 0.0;
        pitchEnvPhase = 1.0;
        pitchRelEnv = 0.0;
        glideSemiOffset = 0.0;
        legatoGlideMs = 0.0;
        lastActiveHz = 0.0;
        pitchVel = 1.0;
        celloGain = celloTargetGain = 1.0;
        voiceReadout = {};
        lastPitchSt = 0.0;
        samplesSinceStart = 0;
        samplesSinceRelease = 0;
        stealTailL = stealTailR = 0.0;
        stealTailGain = 0.0;
        lastL = lastR = 0.0;
        stoch.reset();
        stochAttackEnv = 0.0;
        exprVibPhase = 0.0;
        exprVibDelayTimer = 0.0;
        exprVibEnv = 0.0;
        exprVibWanderA = exprVoiceSeedPhase;
        exprVibWanderB = std::fmod(exprVoiceSeedPhase * 1.61803398875, 1.0);
        swellTimeSec = 0.0;
        swellFloor = 0.80;
        swellBloomSec = 0.28;
        swellDriftA = exprVoiceSeedPhase;
        swellDriftB = std::fmod(exprVoiceSeedPhase * 2.2360679775, 1.0);
        swellSmooth = 1.0;
        bowHairLpState = 0.0;
        lastBowHairWidth = -1.0;
        bowGripEnv = 0.0;
        bowGripTauSec = 0.028;
        bowGripDecay = std::exp(-1.0 / (bowGripTauSec * sampleRate));
        bowScratchEnv = 0.0;
        bowScratchTauSec = 0.022;
        bowScratchDecay = std::exp(-1.0 / (bowScratchTauSec * sampleRate));
        prevBowVelEst = 0.0;
        bowAccelEnv = 0.0;
        bowScratchBp.reset();
        articulation = ArticulationState::Default;
        explicitArticCode = -1;
        noteSource = 0;
        freeRingOut = false;
        handDamped = false;
        ringOutSilenceSec = 0.0;
        ringOutTotalSec = 0.0;
        lipSlurEnv = 0.0;
        lipSlurDelta = 0.0;
        muraikiBurstEnv = 0.0;
        cachedBarGeoMode = -1;
        cachedMagPickupMode = -1;
        cachedBarStiff = -1.0;
        cachedBarMetalMix = -2.0;
        cachedBarPickupDrive = -1.0;
        cachedMembArtic = -2;
        cachedMembCongaMix = -2.0;
        cachedStringProfileActive = false;
        cachedFreeRingOut = false;
        cachedHandDamp = false;
        cachedSteelAmt = -1.0;
        exciter.clearPluckArticulation();
        exciter.clearMalletProfile();
        resonator.clearBarPhysics();
        resonator.clearPluckStringProfile();
        resonator.clearMembraneFamily();
        resonator.setMembraneDrumType(-1);
        resonator.clearExternalHandContact();
        resonator.setStrikePositionMicroOffset(0.0);
        resonator.setMembraneArticulation(-1);
    }

    // Sync explicit Phase 2A physical component overrides into MorphResonator ONLY on parameter change
    inline void syncPhysicalComponents(const ExpertParams& ex, double resX, double resY,
                                       double stiff, bool damperActive) noexcept {
        // 1. Bar geometry & magnetic pickup decoupling (Marimba / Glockenspiel / Rhodes isolation)
        const int geoMode = std::clamp(ex.barGeometryMode, -1, 2);
        const int magMode = std::clamp(ex.magneticPickupMode, -1, 1);
        if (geoMode < 0 && magMode < 0) {
            if (cachedBarGeoMode >= 0 || cachedMagPickupMode >= 0) {
                resonator.clearBarPhysics();
                cachedBarGeoMode = -1;
                cachedMagPickupMode = -1;
            }
        } else {
            const bool autoStiffChanged = (geoMode < 0)
                && (std::abs(stiff - cachedBarStiff) > 1.0e-4
                    || std::abs(ex.barMetalMix - cachedBarMetalMix) > 1.0e-4);
            const bool pickupDriveChanged = (std::abs(ex.pickupDriveScale - cachedBarPickupDrive) > 1.0e-4);
            if (geoMode != cachedBarGeoMode || magMode != cachedMagPickupMode
                || autoStiffChanged || pickupDriveChanged) {
                cachedBarGeoMode = geoMode;
                cachedMagPickupMode = magMode;
                cachedBarStiff = stiff;
                cachedBarMetalMix = ex.barMetalMix;
                cachedBarPickupDrive = ex.pickupDriveScale;

                MorphResonator::BarPhysics bp{};
                bp.pickupDistance   = std::clamp(0.60 - 0.08 * std::clamp(ex.pickupDriveScale, 0.25, 2.0), 0.38, 0.72);
                bp.pickupVertOffset = std::clamp(0.24 + 0.06 * std::clamp(ex.pickupDriveScale, 0.25, 2.0), 0.18, 0.44);
                if (geoMode == 0) {
                    // Free-free arch-undercut wooden bar (Marimba)
                    bp.freeFreeWeight = 1.0;
                    bp.cantileverWeight = 0.0;
                    bp.undercutDepth = 1.0;
                    bp.youngModulus = 0.35;
                    bp.density = 0.72;
                    bp.internalFriction = 0.55;
                    bp.acousticRadiation = 1.0;
                    bp.magneticPickup = (magMode == 1) ? 1.0 : 0.0;
                    bp.resonatorTubeCoupling = 0.85;
                } else if (geoMode == 1) {
                    // Free-free uniform steel bar (Glockenspiel)
                    bp.freeFreeWeight = 1.0;
                    bp.cantileverWeight = 0.0;
                    bp.undercutDepth = 0.0;
                    bp.youngModulus = 1.0;
                    bp.density = 1.0;
                    bp.internalFriction = 0.15;
                    bp.acousticRadiation = 1.0;
                    bp.magneticPickup = (magMode == 1) ? 1.0 : 0.0;
                    bp.resonatorTubeCoupling = 0.0;
                } else if (geoMode == 2) {
                    // Clamped-free cantilever tine + tonebar (Vintage Tine)
                    bp.freeFreeWeight = 0.0;
                    bp.cantileverWeight = 1.0;
                    bp.undercutDepth = 0.0;
                    bp.youngModulus = 1.0;
                    bp.density = 1.0;
                    bp.internalFriction = 0.25;
                    bp.acousticRadiation = 0.20;
                    bp.magneticPickup = (magMode == 0) ? 0.0 : 1.0;
                    bp.resonatorTubeCoupling = 0.0;
                } else {
                    // Auto bar geometry with explicit magnetic pickup override:
                    // Keep auto bar geometry purely intact (do NOT corrupt cantileverWeight!)
                    const double lowStiff = std::clamp((0.20 - stiff) / 0.12, 0.0, 1.0);
                    const double zeroBarHint = (ex.barMetalMix >= 0.0)
                        ? std::clamp((0.04 - ex.barMetalMix) / 0.04, 0.0, 1.0)
                        : 1.0;
                    const double autoCant = lowStiff * zeroBarHint;
                    bp.cantileverWeight = autoCant;
                    bp.freeFreeWeight   = 1.0 - autoCant;
                    bp.magneticPickup   = (magMode == 1) ? 1.0 : 0.0;
                    const double marimbaHint = (ex.barMetalMix >= 0.0)
                        ? (std::clamp((0.28 - ex.barMetalMix) / 0.18, 0.0, 1.0) * bp.freeFreeWeight)
                        : 0.0;
                    bp.undercutDepth = marimbaHint;
                    bp.resonatorTubeCoupling = marimbaHint * 0.85;
                    bp.acousticRadiation = 1.0;
                }
                resonator.setBarPhysics(bp);
            }
        }

        // 2. Membrane / Conga family & explicit articulation state
        int effMembArtic = -1;
        if (ex.membraneArticulation >= 0) {
            effMembArtic = std::clamp(ex.membraneArticulation, 0, 3);
        } else if (resolvedCongaArtic >= 0) {
            effMembArtic = std::clamp(resolvedCongaArtic, 0, 3);
        } else if (damperActive && (resX * resY) > 0.25
                   && (ex.membraneCongaMix > 0.25 || ex.membraneDropSt > 2.30)) {
            effMembArtic = 2; // Muted hand tone when damper/CC67 is pressed
        } else if (articulation == ArticulationState::CongaBass) {
            effMembArtic = 0;
        } else if (articulation == ArticulationState::CongaOpen) {
            effMembArtic = 1;
        } else if (articulation == ArticulationState::CongaMuted) {
            effMembArtic = 2;
        } else if (articulation == ArticulationState::CongaSlap) {
            effMembArtic = 3;
        }
        if (effMembArtic != cachedMembArtic) {
            cachedMembArtic = effMembArtic;
            resonator.setMembraneArticulation(effMembArtic);
        }

        if (ex.membraneCongaMix != cachedMembCongaMix) {
            cachedMembCongaMix = ex.membraneCongaMix;
            if (ex.membraneCongaMix >= 0.0) {
                resonator.setMembraneFamily(ex.membraneCongaMix);
            } else {
                resonator.clearMembraneFamily();
            }
        }

        // 3. Plucked String Profile (Harp natural free ring-out vs deliberate CC67/hand damping)
        // Latch freeRingOut cleanly per released note rather than overriding a released voice mid-tail.
        const bool wantProfile = (held || sustained)
            ? (ex.naturalRingOutOnRelease || handDamped || damperActive)
            : (freeRingOut || handDamped || damperActive);
        if (!wantProfile) {
            if (cachedStringProfileActive) {
                resonator.clearPluckStringProfile();
                cachedStringProfileActive = false;
            }
        } else {
            const double steelAmt = (ex.pluckPos >= 0.38)
                ? 0.0
                : std::clamp((ex.pickSnapScale - 0.62) / 0.25, 0.0, 1.0);
            const bool wantFree = ((held || sustained) ? ex.naturalRingOutOnRelease : freeRingOut)
                               && !damperActive && !handDamped;
            const bool wantDamp = damperActive || handDamped;
            if (!cachedStringProfileActive || wantFree != cachedFreeRingOut
                || wantDamp != cachedHandDamp || std::abs(steelAmt - cachedSteelAmt) > 1.0e-3) {
                cachedStringProfileActive = true;
                cachedFreeRingOut = wantFree;
                cachedHandDamp = wantDamp;
                cachedSteelAmt = steelAmt;
                resonator.setPluckStringProfile(steelAmt, wantFree, wantDamp);
            }
        }
    }

    void engageHandDamp() noexcept {
        if (!active) return;
        freeRingOut = false;
        handDamped = true;
        articulation = ArticulationState::DampRelease;
        if (held || sustained) {
            held = false;
            sustained = false;
            exciter.noteOff();
        }
    }

    void startNote(int note, double velocity, double totalSemitoneOffset, double keyPanWidth,
                   uint64_t voiceAge, double prevHz = 0.0, double glideMs = 0.0,
                   double humanize = 0.0, XorShift64* noteRng = nullptr,
                   bool suppressPitchEnv = false, bool softStringCross = false,
                   ArticulationState artic = ArticulationState::Default,
                   double muraikiStrength = 0.0,
                   int explicitArtic = -1, double tongueScale = 1.0) noexcept {
        note = std::clamp(note, 0, 127);
        velocity = std::isfinite(velocity) ? std::clamp(velocity, 0.001, 1.0) : 0.75;
        totalSemitoneOffset = std::isfinite(totalSemitoneOffset) ? std::clamp(totalSemitoneOffset, -48.0, 48.0) : 0.0;
        keyPanWidth = std::isfinite(keyPanWidth) ? std::clamp(keyPanWidth, 0.0, 1.0) : 0.0;
        prevHz = std::isfinite(prevHz) ? prevHz : 0.0;
        glideMs = std::isfinite(glideMs) ? std::clamp(glideMs, 0.0, 2000.0) : 0.0;
        humanize = std::isfinite(humanize) ? std::clamp(humanize, 0.0, 1.0) : 0.0;
        muraikiStrength = std::isfinite(muraikiStrength) ? std::clamp(muraikiStrength, 0.0, 1.0) : 0.0;
        tongueScale = std::isfinite(tongueScale) ? std::clamp(tongueScale, 0.10, 1.80) : 1.0;
        if (active) {
            stealTailL = lastL;
            stealTailR = lastR;
            stealTailGain = 1.0;
        }
        const bool isSoftCross = softStringCross || (artic == ArticulationState::StringCrossing);
        articulation = artic;
        explicitArticCode = explicitArtic;
        freeRingOut = false;
        handDamped = false;
        ringOutSilenceSec = 0.0;
        ringOutTotalSec = 0.0;
        lipSlurEnv = 0.0;
        lipSlurDelta = 0.0;
        muraikiBurstEnv = 0.0;

        midiNote = note;
        age = voiceAge;
        active = true;
        held = true;
        overlappingNotes = 0;
        sustained = false;
        ampEnv = 1.0;
        pitchEnvPhase = suppressPitchEnv ? 1.0 : 0.0;
        pitchRelEnv = 0.0;
        legatoGlideMs = 0.0;
        samplesSinceStart = 0;
        samplesSinceRelease = 0;
        pitchVel = std::clamp(velocity, 0.05, 1.0);
        lastPitchSt = 0.0;

        // Draw organic per-note acoustic gesture variations (bounded Gaussian, 0 at humanize=0)
        const double h = std::clamp(humanize, 0.0, 1.0);
        stoch.reset();
        stochAttackEnv = 0.0;
        if (h > 1.0e-4 && noteRng != nullptr) {
            stoch.pitchCents    = 5.2   * h * noteRng->nextGaussian();
            stoch.attackScoopSt = 0.11  * h * noteRng->nextGaussian();
            stoch.forceMult     = std::clamp(1.0 + 0.075 * h * noteRng->nextGaussian(), 0.78, 1.24);
            stoch.toneOff       = 0.062 * h * noteRng->nextGaussian();
            stoch.dampOff       = 0.042 * h * noteRng->nextGaussian();
            stoch.attMult       = std::clamp(1.0 + 0.24  * h * noteRng->nextGaussian(), 0.55, 1.60);
            stoch.tongueGain    = std::clamp(1.0 + 0.30  * h * noteRng->nextGaussian(), 0.50, 1.75);
            stoch.tongueColor   = std::clamp(1.0 + 0.14  * h * noteRng->nextGaussian(), 0.76, 1.30);
            stoch.pluckPosOff   = 0.042 * h * noteRng->nextGaussian();
            stoch.pickDirOff    = 0.26  * h * noteRng->nextGaussian();
            stoch.pickSnapMult  = std::clamp(1.0 + 0.28  * h * noteRng->nextGaussian(), 0.50, 1.65);
            stoch.bowPosOff     = 0.032 * h * noteRng->nextGaussian();
            stoch.bowSlopeMult  = std::clamp(1.0 + 0.13  * h * noteRng->nextGaussian(), 0.75, 1.30);
            stoch.rosinMult     = std::clamp(1.0 + 0.26  * h * noteRng->nextGaussian(), 0.55, 1.65);
            stoch.lipTensOff    = 0.008 * h * noteRng->nextGaussian();
            stoch.panOff        = 0.075 * h * noteRng->nextGaussian();
            stoch.vibInitPhase  = noteRng->nextUnipolar();
            stoch.vibRateMult   = std::clamp(1.0 + 0.095 * h * noteRng->nextGaussian(), 0.80, 1.22);
            stoch.vibDelayMult  = std::clamp(1.0 + 0.26  * h * noteRng->nextGaussian(), 0.58, 1.50);
            stochAttackEnv = suppressPitchEnv ? 0.0 : 1.0;
        }

        const double keyPan = std::clamp((static_cast<double>(note) - 60.0) / 36.0 * std::clamp(keyPanWidth, 0.0, 1.0)
                                         + stoch.panOff, -1.0, 1.0);
        const double angle = (keyPan + 1.0) * 0.25 * kPi;
        panL = std::cos(angle) * 1.41421356;
        panR = std::sin(angle) * 1.41421356;
        voiceReadout = {};

        const double hz = midiToHz(note, totalSemitoneOffset);
        lastActiveHz = hz;
        if (glideMs > 0.5 && prevHz > 15.0) {
            glideSemiOffset = std::clamp(12.0 * std::log2(prevHz / hz), -36.0, 36.0);
        } else {
            glideSemiOffset = 0.0;
        }
        // Clear stolen resonator & exciter transient/filter history cleanly (preserving RNG & stroke alternation!)
        // Physical pitch continuity belongs strictly in legatoToNote(); stolen voices fade out via stealTailL/R!
        const auto savedStrokeCount = exciter.noteStrokeCount;
        exciter.reset();
        exciter.noteStrokeCount = savedStrokeCount;
        exciter.clearPluckArticulation();
        exciter.clearMalletProfile();
        resonator.reset();
        resonator.setMembraneDrumType(-1);
        resonator.setNoteHz(hz);
        resonator.triggerStrike(velocity);
        paspBow.reset();
        paspReed.reset();
        paspCone.reset();
        paspFlute.reset();
        paspBrass.reset();
        paspVocal.reset();
        paspBell.reset();
        paspVessel.reset();
        paspSpring.reset();
        bowPerformer.reset(voiceSeed ^ 0xB0705712ULL);
        brassEmb.reset(voiceSeed ^ 0xB8A55E3BULL);
        // Preserve breathPerf lungVolume & attackRng across consecutive phrase notes (full reset only in voice.reset()!)
        // Preserve percPerformer strokeCounter across consecutive strikes for L/R alternation (reset HandContact only!)
        percPerformer.handContact.reset();
        bowPerformerActive = false;
        brassEmbActive = false;
        breathPerfActive = false;
        percCongaActive = false;
        pluckBetaOverride = -1.0;
        pluckHarmonicMode = false;
        harmCombDelay.reset();
        harmCombDrain = 0;
        resolvedCongaArtic = -1;
        cachedHandpanStrikePos = -2.0;
        paspReed.clearPerformerDrive();
        paspCone.clearPerformerDrive();
        paspFlute.clearPerformerDrive();
        lastVoiceRms = 0.0;
        paspMidEq.reset();
        paspMidEqR.reset();
        paspActivity.fill(0.0);
        relDampSmooth = 0.0;
        lastResFamily = -1;
        lastResTopo = -1;
        paspVessel.triggerNote(velocity);
        const double effTongue = stoch.tongueGain * std::clamp(tongueScale, 0.10, 1.80);
        const bool isSpiccato  = (explicitArtic == static_cast<int>(ArticulationCode::Spiccato)
                                  || explicitArtic == static_cast<int>(ArticulationCode::Staccato));
        const bool isMarcato   = (explicitArtic == static_cast<int>(ArticulationCode::Marcato)
                                  || explicitArtic == static_cast<int>(ArticulationCode::Accent));
        const double bowCatchMul = isSoftCross ? 0.65 : (isMarcato ? 1.25 : (isSpiccato ? 1.12 : 1.0));
        paspBow.triggerBowCatch(velocity, stoch.tongueGain * bowCatchMul, stoch.tongueColor);
        paspReed.triggerAttack(velocity, effTongue, stoch.tongueColor);
        paspCone.triggerAttack(velocity, effTongue, stoch.tongueColor);
        paspFlute.triggerAttack(velocity, effTongue, stoch.tongueColor);
        if (artic == ArticulationState::Muraiki || muraikiStrength > 0.05) {
            const double mur = std::clamp(std::max(muraikiStrength, (velocity > 0.88) ? (velocity - 0.80) * 4.5 : 0.0),
                                          0.25, 1.0);
            paspFlute.muraikiEnv = std::max(paspFlute.muraikiEnv, mur);
            muraikiBurstEnv = mur;
        }
        paspBrass.triggerAttack(velocity, effTongue, stoch.tongueColor);
        if (isSoftCross) {
            exciter.noteOnSoftCross(hz, velocity, stoch.vibInitPhase, stoch.vibRateMult, stoch.vibDelayMult, h);
        } else {
            exciter.noteOn(hz, velocity, stoch.vibInitPhase, stoch.vibRateMult, stoch.vibDelayMult, h);
        }

        // Phase 2: initialize delayed vibrato, living swell arc & pre-Helmholtz bow scratch/grip
        exprVibDelayTimer = isSoftCross ? 0.08 : 0.0;
        exprVibEnv = isSoftCross ? 0.25 : 0.0;
        exprVibPhase = (h > 1.0e-4) ? stoch.vibInitPhase : 0.0;
        exprVibWanderA = (h > 1.0e-4) ? stoch.vibInitPhase : exprVoiceSeedPhase;
        exprVibWanderB = std::fmod(exprVibWanderA * 1.61803398875 + exprVoiceSeedPhase, 1.0);

        tenorLevel = tenorProjection(pitchVel);
        swellTimeSec = 0.0;
        swellFloor = isSoftCross ? 0.88 : (0.78 + 0.06 * pitchVel);
        swellBloomSec = std::clamp(0.28 * stoch.attMult, 0.22, 0.36);
        swellDriftA = (h > 1.0e-4) ? stoch.vibInitPhase : exprVoiceSeedPhase;
        swellDriftB = std::fmod(swellDriftA * 1.7320508 + 0.27, 1.0);
        swellSmooth = -1.0; // snap cleanly to initial swell level on sample 0

        bowHairLpState = 0.0;
        bowGripEnv = isSoftCross ? 0.35 : (isMarcato ? 1.25 : (isSpiccato ? 0.90 : 1.0));
        bowGripTauSec = isSoftCross ? 0.015 : (isSpiccato ? 0.016 : 0.028);
        bowGripDecay = std::exp(-1.0 / (bowGripTauSec * sampleRate));
        bowScratchEnv = isSoftCross ? 0.25 : (isMarcato ? 1.15 : (isSpiccato ? 1.10 : 1.0));
        bowScratchTauSec = isSpiccato ? 0.014 : 0.022;
        bowScratchDecay = std::exp(-1.0 / (bowScratchTauSec * sampleRate));
        prevBowVelEst = 0.0;
        bowAccelEnv = 0.0;
        bowScratchBp.setParams(std::clamp(hz < 185.0 ? 1950.0 : 2550.0, 1200.0, 0.38 * sampleRate), 0.90, sampleRate);
        bowScratchBp.reset();
    }

    // Unified Physical Articulation Legato / Transition:
    //   Supports Guitar HammerOn/PullOff, Bowed FingerChange/BowReversal,
    //   Brass LipSlur/SlideLegato, and Woodwind FingerLegato/Portato!
    void legatoToNote(int note, double velocity, double totalSemitoneOffset, double keyPanWidth,
                      uint64_t voiceAge, double explicitGlideMs, double softArtic,
                      int bowMode = 0, double humanize = 0.0, XorShift64* noteRng = nullptr,
                      ArticulationState artic = ArticulationState::Default,
                      int explicitArtic = -1, double tongueScale = 1.0) noexcept {
        note = std::clamp(note, 0, 127);
        velocity = std::isfinite(velocity) ? std::clamp(velocity, 0.001, 1.0) : 0.75;
        totalSemitoneOffset = std::isfinite(totalSemitoneOffset) ? std::clamp(totalSemitoneOffset, -48.0, 48.0) : 0.0;
        keyPanWidth = std::isfinite(keyPanWidth) ? std::clamp(keyPanWidth, 0.0, 1.0) : 0.0;
        explicitGlideMs = std::isfinite(explicitGlideMs) ? std::clamp(explicitGlideMs, 0.0, 2000.0) : 0.0;
        softArtic = std::isfinite(softArtic) ? std::clamp(softArtic, 0.0, 1.0) : 0.0;
        humanize = std::isfinite(humanize) ? std::clamp(humanize, 0.0, 1.0) : 0.0;
        tongueScale = std::isfinite(tongueScale) ? std::clamp(tongueScale, 0.10, 1.80) : 1.0;
        const double curHz = (lastActiveHz > 15.0) ? lastActiveHz : exciter.noteHz;
        const int prevNote = (midiNote >= 0 && midiNote <= 127) ? midiNote : note;
        const double hz = midiToHz(note, totalSemitoneOffset);

        articulation = artic;
        explicitArticCode = explicitArtic;
        freeRingOut = false;
        handDamped = false;
        ringOutSilenceSec = 0.0;
        ringOutTotalSec = 0.0;
        muraikiBurstEnv = 0.0;

        midiNote = note;
        age = voiceAge;
        active = true;
        held = true;
        sustained = false;
        // Re-catching a ringing string must recover from its actual level.
        // The per-sample recovery in process() brings it back over 4 ms.
        if (!paspBrass.lowerActive && (!bowPerformerActive || !bowPerformer.soloBowed()))
            ampEnv = std::max(ampEnv, 0.85);
        relDampSmooth = 0.0;
        pitchEnvPhase = 1.0; // Never re-fire cold pitch-env scoop on legato/connected notes!
        pitchRelEnv = 0.0;
        stochAttackEnv = 0.0;
        samplesSinceStart = 0;
        samplesSinceRelease = 0;
        pitchVel = std::clamp(velocity, 0.05, 1.0);

        const double h = std::clamp(humanize, 0.0, 1.0);
        if (h > 1.0e-4 && noteRng != nullptr) {
            stoch.pitchCents  = 2.6 * h * noteRng->nextGaussian();
            stoch.tongueGain  = std::clamp(1.0 + 0.18 * h * noteRng->nextGaussian(), 0.65, 1.45);
            stoch.tongueColor = std::clamp(1.0 + 0.10 * h * noteRng->nextGaussian(), 0.82, 1.22);
            stoch.forceMult   = std::clamp(1.0 + 0.04 * h * noteRng->nextGaussian(), 0.86, 1.16);
        }

        const double keyPan = std::clamp((static_cast<double>(note) - 60.0) / 36.0 * std::clamp(keyPanWidth, 0.0, 1.0)
                                         + stoch.panOff, -1.0, 1.0);
        const double angle = (keyPan + 1.0) * 0.25 * kPi;
        panL = std::cos(angle) * 1.41421356;
        panR = std::sin(angle) * 1.41421356;

        // Guitar Hammer-On / Pull-Off: smooth string re-pitch + fingertip tap/snap via setPluckArticulation!
        if (artic == ArticulationState::HammerOn || artic == ArticulationState::PullOff) {
            const bool isHammer = (artic == ArticulationState::HammerOn);
            legatoGlideMs = 0.0;
            glideSemiOffset = 0.0;
            resonator.setNoteHz(hz);
            if (isHammer) {
                exciter.setPluckArticulation(0.18, -0.35, 0.72, -1.0);
            } else {
                exciter.setPluckArticulation(0.32, 0.25, 0.90, -1.0);
            }
            const double tapVel = std::clamp(velocity * (isHammer ? 0.62 : 0.68), 0.12, 0.85);
            exciter.noteOn(hz, tapVel, stoch.vibInitPhase, stoch.vibRateMult, stoch.vibDelayMult, h);
            return;
        }

        // SlideLegato (Trombone) forces continuous bore glide (useXdl = false);
        // LipSlur / FingerLegato / FingerChange / BowReversal use Doppler-free XDL when glideMs <= 0.5.
        const bool isSlide = (artic == ArticulationState::SlideLegato);
        const bool useXdl = !isSlide && (explicitGlideMs <= 0.5);
        legatoGlideMs = useXdl ? 0.0 : (isSlide ? std::max(explicitGlideMs, 55.0) : explicitGlideMs);
        if (!useXdl && curHz > 15.0) {
            glideSemiOffset = std::clamp(12.0 * std::log2(curHz / hz), -36.0, 36.0);
        } else {
            glideSemiOffset = 0.0;
        }

        // Smooth lip tension slur ramp on overlapping brass LipSlur
        if (artic == ArticulationState::LipSlur) {
            const int deltaSt = note - prevNote;
            lipSlurDelta = std::clamp(-0.025 * static_cast<double>(deltaSt), -0.18, 0.18);
            lipSlurEnv = 1.0;
        } else {
            lipSlurEnv = 0.0;
            lipSlurDelta = 0.0;
        }

        const bool isReversal = (bowMode == 1) || (artic == ArticulationState::BowReversal);
        const double effArtic = (artic == ArticulationState::LipSlur || artic == ArticulationState::FingerLegato)
            ? 0.0
            : ((artic == ArticulationState::Portato && explicitArtic <= 0) ? std::max(softArtic, 0.58) : softArtic);

        resonator.setNoteHz(hz);
        if (isReversal) {
            paspBow.triggerBowReversal(velocity, stoch.tongueGain, stoch.tongueColor);
        } else if (useXdl) {
            paspBow.triggerFingerStop(velocity, stoch.tongueGain, stoch.tongueColor);
        } else {
            paspBow.triggerBowCatch(velocity, stoch.tongueGain * 0.55, stoch.tongueColor);
        }
        const double effTongue = stoch.tongueGain * std::clamp(tongueScale, 0.10, 1.80);
        paspReed.triggerLegato(velocity, effArtic, effTongue, stoch.tongueColor, useXdl);
        paspCone.triggerLegato(velocity, effArtic, effTongue, stoch.tongueColor, useXdl);
        paspFlute.triggerLegato(velocity, effArtic, effTongue, stoch.tongueColor, useXdl);
        paspBrass.triggerLegato(velocity, effArtic, effTongue, stoch.tongueColor, useXdl);
        exciter.legatoTo(hz, velocity, effArtic);

        // Phase 2 legato continuity: preserve vibrato momentum & keep swell floor >= 0.88 (zero gaps!)
        exprVibEnv *= 0.85;
        swellTimeSec = 0.0;
        swellFloor = std::max(0.88, std::min(0.96, (swellSmooth > 0.0) ? swellSmooth : 0.90));
        swellBloomSec = 0.16;
        if (isReversal) {
            // Detache bow-direction reversal: brief ~12ms grip boost + ~16ms rosin turnaround bite
            bowGripEnv = 0.72;
            bowGripTauSec = 0.012;
            bowGripDecay = std::exp(-1.0 / (bowGripTauSec * sampleRate));
            bowScratchEnv = 0.65;
            bowScratchTauSec = 0.016;
            bowScratchDecay = std::exp(-1.0 / (bowScratchTauSec * sampleRate));
        }
        bowScratchBp.setParams(std::clamp(hz < 185.0 ? 1950.0 : 2550.0, 1200.0, 0.38 * sampleRate), 0.90, sampleRate);
    }

    void releaseNote(ArticulationState relArtic = ArticulationState::Default) noexcept {
        held = false;
        overlappingNotes = 0;
        sustained = false;
        exciter.noteOff();
        if (bowPerformerActive) {
            bowPerformer.releaseNote();
        }
        if (brassEmbActive) {
            brassEmb.releaseNote(toPerformerIntent(explicitArticCode), static_cast<double>(samplesSinceStart) / sampleRate);
        }
        if (breathPerfActive) {
            breathPerf.releaseNote(explicitArticCode == static_cast<int>(ArticulationCode::Staccato));
        }
        paspVocal.noteOffPerformer();
        if (relArtic == ArticulationState::FreeRingOut) {
            articulation = ArticulationState::FreeRingOut;
            freeRingOut = true;
            handDamped = false;
            ringOutSilenceSec = 0.0;
            ringOutTotalSec = 0.0;
        } else if (relArtic == ArticulationState::DampRelease) {
            articulation = ArticulationState::DampRelease;
            freeRingOut = false;
            handDamped = true;
        } else {
            freeRingOut = false;
            handDamped = false;
        }
    }

    [[nodiscard]] inline double processBowWithExpr(double activeHz, double bowEnv, double force, double tone,
                                                   double damp, double paspSymp,
                                                   const ExpertParams& exIn,
                                                   double hairWidth, double bowScratch,
                                                   const ExpressiveParams& expr = ExpressiveParams{},
                                                   double fingerPitchRatio = 1.0) noexcept {
        const ExpertParams* bowExPtr = &exIn;
        ExpertParams bowExMod;
        // 1. Attack-to-sustain bow-force relaxation (~1.22x stronger grip = smaller Friedlander slope!)
        if (bowGripEnv > 1.0e-5) {
            if (hairWidth > 1.0e-4 || bowScratch > 1.0e-4) {
                bowExMod = exIn;
                bowExMod.bowSlope = std::clamp(bowExMod.bowSlope / (1.0 + 0.22 * bowGripEnv), 1.0, 16.0);
                bowExPtr = &bowExMod;
            }
            bowGripEnv = flushDenormal(bowGripEnv * bowGripDecay);
            if (bowGripEnv < 1.0e-6) bowGripEnv = 0.0;
        }

        double bOut = 0.0;
        if (bowPerformerActive && expr.perfState != nullptr && expr.musControls != nullptr) {
            const bool externalFinger = bowPerformer.soloBowed();
            const auto bc = bowPerformer.step(1.0 / sampleRate, *expr.perfState, *expr.musControls,
                                              externalFinger ? fingerPitchRatio : 0.0);
            PaspBowedString::BowPerformanceInput pin{};
            bc.fillBowInput(pin);
            if (expr.sharedArm != nullptr) {
                bowPerformer.followArm(*expr.sharedArm);
                pin.bowVelocityMps = bowPerformer.bow.velocityMps;
            }
            pin.normalViolin = bowPerformer.normalViolin;
            pin.quickStroke = bowPerformer.shortStroke;
            pin.expression = expr.liveExpr;
            if (bowPerformer.soloBowed()) {
                pin.sharedLoad = bowPerformer.sharedLoad;
                pin.normalForceN *= 1.0 - 0.14 * pin.sharedLoad;
                pin.expression *= 1.0 - 0.15 * pin.sharedLoad;
            }
            pin.soloCello = bowPerformer.soloCello;
            pin.stringIndex = bc.activeStringIndex;
            const auto& string = bowPerformer.strings[static_cast<size_t>(bc.activeStringIndex)];
            pin.transverseImpedance = string.tensionN /
                (2.0 * bowPerformer.nominalStringLengthM * string.openHz);
            // Scale BowPerformer's physical force & velocity cleanly by preset force, release envelope & expression
            const double forceRatio = std::clamp(force / 0.50, 0.25, 2.0);
            const double relGate = (held || sustained) ? 1.0 : std::clamp(bowEnv, 0.0, 1.0);
            pin.normalForceN = std::clamp(pin.normalForceN * forceRatio * relGate, 0.0, 2.5);
            pin.bowVelocityMps *= std::clamp(0.65 + 0.70 * force, 0.35, 1.45) * (0.15 + 0.85 * relGate);
            // Preserve preset bow-position anchor (e.g. Sul Ponticello 0.082) while honoring performer beta shifts
            const double betaAnchorScale = std::clamp(exIn.bowPosBeta / 0.12, 0.55, 2.20);
            pin.beta = std::clamp(pin.beta * betaAnchorScale, 0.055, 0.42);
            // Avoid double-vibrato when voice delayed-vibrato is active or vibDepthCents == 0
            if (externalFinger) {
                // activeHz already includes the finger roll. The distance from
                // bow to bridge follows the arm only, so beta varies as 1/L.
                pin.beta /= pin.vibratoLengthRatio;
                pin.vibratoLengthRatio = 1.0;
            } else if (exIn.vibDepthCents <= 0.05 || expr.vibDelayMs > 1.0e-3) {
                pin.vibratoLengthRatio = 1.0;
            } else {
                const double vibScale = std::clamp(exIn.vibDepthCents / 18.0, 0.0, 2.0);
                pin.vibratoLengthRatio = 1.0 + (pin.vibratoLengthRatio - 1.0) * vibScale;
            }
            bOut = paspBow.processWithPerformance(activeHz, tone, damp, exciter.lastPink, paspSymp, *bowExPtr, pin);
            if (pin.soloCello) {
                bowPerformer.bow.rosinTemperature = paspBow.telemetry().rosinTemp;
                // Preserve dynamic contrast as the stick-slip junction saturates.
                // Smooth the change across slurs without resetting the ringing string.
                celloGain = celloTargetGain + exprVibEnvCoeff * (celloGain - celloTargetGain);
                bOut *= celloGain;
            }
        } else {
            bOut = paspBow.process(activeHz, bowEnv, force, tone, damp,
                                   exciter.bowCatchEnv, exciter.lastBowDrift, exciter.lastPink,
                                   paspSymp, *bowExPtr);
        }

        // 2. Finite bow-hair width spatial LPF (5.5..10 kHz) rounds off harsh ultrasonic sawtooth edges
        if (hairWidth > 1.0e-4) {
            const double hw = std::clamp(hairWidth, 0.0, 1.0);
            if (std::abs(hw - lastBowHairWidth) > 1.0e-5) {
                lastBowHairWidth = hw;
                const double cutHz = std::clamp(10000.0 * std::pow(0.55, hw), 2500.0, 0.44 * sampleRate);
                bowHairLpAlpha = std::exp(-kTwoPi * cutHz / sampleRate);
            }
            bowHairLpState = flushDenormal(bowHairLpAlpha * bowHairLpState + (1.0 - bowHairLpAlpha) * bOut);
            bOut = bowHairLpState;
        } else {
            bowHairLpState = bOut;
        }

        // 3. Pre-Helmholtz rosin bite (15..32ms, bow-acceleration-coupled |dv_b/dt|, 1.4..4.2 kHz BP)
        //    Decays strictly to 0 once Helmholtz locks in -> never hisses during sustain!
        const double vBowEst = bowEnv * force * paspBow.bowDirSmooth;
        const double dvdt = std::abs(vBowEst - prevBowVelEst) * sampleRate;
        prevBowVelEst = vBowEst;
        const double accelInst = std::min(1.5, dvdt * 0.025);
        bowAccelEnv = flushDenormal(std::max(accelInst, bowAccelEnv * bowAccelDecay));
        if (bowScratch > 1.0e-4 && bowScratchEnv > 1.0e-5) {
            const double scrBp = bowScratchBp.processBandpass(exciter.lastPink) * bowScratchBp.k;
            const double scrGate = bowScratchEnv * (0.45 + 0.55 * std::min(1.0, bowAccelEnv));
            const double scrGain = std::clamp(bowScratch, 0.0, 1.0) * (0.14 + 0.18 * force * pitchVel);
            const double seated = bowPerformerActive && bowPerformer.soloBowed()
                ? std::min(bowPerformer.noteElapsedSec / 0.006, 1.0) : 1.0;
            bOut += scrBp * scrGate * scrGain * seated;
        }
        if (bowScratchEnv > 0.0) {
            bowScratchEnv = flushDenormal(bowScratchEnv * bowScratchDecay);
            if (bowScratchEnv < 1.0e-6) bowScratchEnv = 0.0;
        }
        return bOut;
    }

    [[nodiscard]] VoiceStereo process(double cavityReturn,
                                      double exX, double exY, double forceIn, double toneIn,
                                      double resX, double resY, double stiff, double dampIn,
                                      double coupling, const ExpertParams& exIn,
                                      double modPitchSt = 0.0,
                                      const ExpressiveParams& expr = ExpressiveParams{},
                                      bool needAuxExciter = true) noexcept {
        if (!active && stealTailGain < 1.0e-5) {
            lastL = lastR = 0.0;
            lastPitchSt = 0.0;
            return { 0.0, 0.0, 0.0, 0.0, 0.0 };
        }

        double outL = 0.0, outR = 0.0;
        double exE = 0.0, wgE = 0.0, modE = 0.0;
        if (active) {
            const double h = std::clamp(exIn.humanize, 0.0, 1.0);
            double force = forceIn;
            double tone  = toneIn;
            double damp  = dampIn;
            const double wBellCheck  = resX * (1.0 - resY);
            const double wBrassCheck = resX * resY;
            const double wOpenCheck  = (1.0 - resX) * resY;
            const double wHelmCheck  = (1.0 - resX) * resY;
            const double wCylCheck   = (1.0 - resX) * (1.0 - resY);
            const double wConeCheck  = resX * (1.0 - resY);

            // Smooth C0 continuous participation weights (ZERO step discontinuities across XY morph!)
            const double bowSusW = (exIn.resonatorFamily == 0)
                ? (std::clamp((exX - 0.50) / 0.25, 0.0, 1.0) * std::clamp((0.50 - exY) / 0.25, 0.0, 1.0))
                : 0.0;
            const double airSusW  = (exIn.resonatorFamily == 1) ? 1.0 : 0.0;
            const double fam2AirW = (exIn.resonatorFamily == 2) ? std::clamp((exY - 0.35) / 0.30, 0.0, 1.0) : 0.0;
            const double fam2RubW = (exIn.resonatorFamily == 2)
                ? (wBellCheck * std::clamp(((exX * (1.0 - exY) + exY) - 0.05) / 0.15, 0.0, 1.0))
                : 0.0;
            const double fam2SusW   = std::clamp(std::max(fam2AirW, fam2RubW), 0.0, 1.0);
            const double sustainedW = std::clamp(bowSusW + airSusW + fam2SusW, 0.0, 1.0);
            const bool isSustainedVoice = (sustainedW > 1.0e-6);
            const bool isAirBoreVoice   = (exIn.resonatorFamily == 1);
            const bool clarinetVoice = isAirBoreVoice && exIn.reedBoreType == 0 && wCylCheck > 0.0;
            const bool tenorVoice = isAirBoreVoice && exIn.reedBoreType != 0 && wConeCheck > 0.0;
            using Brass = chimera::perf::BrassInstrumentType;
            const bool brassPlayer = isAirBoreVoice && wBrassCheck > 1.0e-6 && brassEmbActive
                && brassEmb.usesAirControls();
            const bool trumpet = brassPlayer && brassEmb.instrumentType == Brass::Trumpet;
            const bool lowBrass = brassPlayer && !trumpet;
            const double brassWeight = exY * wBrassCheck;
            const double swellAmt = std::clamp(expr.exprSwell, 0.0, 1.0);

            // Unified Phase 2A needExCopy: enabled for all sustained voices, humanized voices,
            // Family 1/2 morph modulation, and active flute/brass articulation modulation (eliminates duplicate struct copies!)
            const bool hasFluteEmbMod = (isAirBoreVoice && wOpenCheck > 1.0e-6
                                         && (std::abs(exIn.fluteEmbAngle) > 1.0e-4 || muraikiBurstEnv > 1.0e-5));
            const bool hasLipSlurMod  = (isAirBoreVoice && wBrassCheck > 1.0e-6 && lipSlurEnv > 1.0e-5);
            const bool hasPluckMod    = (pluckBetaOverride > 0.0 || pluckHarmonicMode);
            const bool needExCopy = (h > 1.0e-4) || isSustainedVoice || isAirBoreVoice
                                 || (exIn.resonatorFamily == 2) || hasFluteEmbMod || hasLipSlurMod || hasPluckMod;
            ExpertParams exMod;
            if (needExCopy) exMod = exIn;
            const ExpertParams& ex = needExCopy ? exMod : exIn;
            const double basePluckPos = (pluckBetaOverride > 0.0)
                ? std::clamp(pluckBetaOverride, 0.05, 0.50)
                : exIn.pluckPos;
            if (hasPluckMod) {
                exMod.pluckPos = pluckHarmonicMode ? 0.50 : basePluckPos;
                if (pluckHarmonicMode) {
                    // Bypass exciter's negative 1 - g*z^{-N/2} comb (which nulls even harmonics);
                    // positive half-period comb 0.5*(1 + g*z^{-N/2}) runs directly on exStrike below!
                    exMod.pluckCombDepth = 0.0;
                }
            }
            if (h > 1.0e-4) {
                force = std::clamp(forceIn * stoch.forceMult, 0.02, 1.0);
                tone  = std::clamp(toneIn + stoch.toneOff + exciter.lastTimbreDrift, 0.0, 1.0);
                damp  = std::clamp(dampIn + stoch.dampOff, 0.0, 1.0);
                exMod.exEnvAttackMs   = std::clamp(exIn.exEnvAttackMs * stoch.attMult, 1.0, 2000.0);
                if (!pluckHarmonicMode) {
                    exMod.pluckPos    = std::clamp(basePluckPos + stoch.pluckPosOff, 0.05, 0.50);
                }
                exMod.pickDir         = std::clamp(exIn.pickDir + stoch.pickDirOff, -1.0, 1.0);
                exMod.pickSnapScale   = std::clamp(exIn.pickSnapScale * stoch.pickSnapMult, 0.0, 2.5);
                exMod.bowPosBeta      = std::clamp(exIn.bowPosBeta + stoch.bowPosOff, 0.06, 0.44);
                exMod.bowSlope        = std::clamp(exIn.bowSlope * stoch.bowSlopeMult, 1.5, 12.0);
                exMod.bowRosinScale   = std::clamp(exIn.bowRosinScale * stoch.rosinMult * exciter.lastAirGust, 0.0, 2.5);
                exMod.reedNoise       = std::clamp(exIn.reedNoise * exciter.lastAirGust, 0.0, 0.55);
                exMod.fluteJetNoise   = std::clamp(exIn.fluteJetNoise * exciter.lastAirGust, 0.0, 0.60);
                exMod.brassLipTension = std::clamp(exIn.brassLipTension + stoch.lipTensOff, 0.50, 4.0);
            }
            if (stochAttackEnv != 0.0) stochAttackEnv = flushDenormal(stochAttackEnv * stochAttackCoeff);

            // Smooth crossfade on live resonator family or topology patchbay switches
            if (lastResFamily >= 0 && (ex.resonatorFamily != lastResFamily || ex.resonatorTopology != lastResTopo)) {
                stealTailL = lastL;
                stealTailR = lastR;
                stealTailGain = 1.0;
                if (ex.resonatorFamily != 1 && ex.resonatorFamily != 2 && breathPerfActive) {
                    breathPerfActive = false;
                    paspReed.clearPerformerDrive();
                    paspCone.clearPerformerDrive();
                    paspFlute.clearPerformerDrive();
                }
            }
            lastResFamily = ex.resonatorFamily;
            lastResTopo = ex.resonatorTopology;

            // Smooth ~12 ms key-off damper engagement (kept at 0 during FreeRingOut unless CC67/handDamp engages!)
            const bool isFreeRinging = freeRingOut && !expr.damperActive && !handDamped;
            const double relDampTarget = (!held && !sustained && !isFreeRinging) ? 1.0 : 0.0;
            if (relDampSmooth != relDampTarget) {
                relDampSmooth = flushDenormal(relDampCoeff * relDampSmooth + (1.0 - relDampCoeff) * relDampTarget);
            }

            const double wPluck  = (1.0 - exX) * (1.0 - exY);
            const double wBow    = exX * (1.0 - exY);
            const double wBreath = (1.0 - exX) * exY;
            const double wReed   = exX * exY;
            // 2D Equal-Power Exciter Morph Norm: 1.0 at all 4 corners, compensates uncorrelated -6 dB dip at (0.5, 0.5)!
            if (exX != cachedExEqX || exY != cachedExEqY) {
                cachedExEqX = exX;
                cachedExEqY = exY;
                cachedExEqPow = std::clamp(1.0 / std::sqrt(std::max(0.0625,
                    wPluck * wPluck + wBow * wBow + wBreath * wBreath + wReed * wReed)), 1.0, 1.72);
            }
            const double exEqPow = cachedExEqPow;

            const double wStr = (1.0 - resX) * (1.0 - resY);
            const double harmPluckW = std::clamp(wStr, 0.0, 1.0);

            // --- PHASE 2A: UNIFIED VELOCITY + CC11/AFTERTOUCH/SWELL PHYSICAL EXCITATION COUPLING ---
            // Always advance swellSmooth smoothly for sustained voices and bypass ONLY once BOTH targetDyn
            // AND swellSmooth have converged within 1e-4 of 1.0 (eliminates CC11/AT unity-crossing steps!).
            double dynExpr = 1.0;
            const double windPressurePitchSt = 0.0;
            if (isSustainedVoice || (swellSmooth >= 0.0 && std::abs(swellSmooth - 1.0) > 1.0e-4)) {
                double swellTarget = 1.0;
                if (isSustainedVoice && swellAmt > 1.0e-4) {
                    const double invSr = 1.0 / sampleRate;
                    swellTimeSec += invSr;
                    swellDriftA += 0.41 * invSr;
                    if (swellDriftA >= 1.0) swellDriftA -= 1.0;
                    swellDriftB += 0.73 * invSr;
                    if (swellDriftB >= 1.0) swellDriftB -= 1.0;

                    const double uSwell = std::clamp(swellTimeSec / std::max(0.05, swellBloomSec), 0.0, 1.0);
                    const double bloom = uSwell * uSwell * (3.0 - 2.0 * uSwell);
                    const double breathe = (0.055 * std::sin(kTwoPi * swellDriftA)
                                          + 0.030 * std::sin(kTwoPi * swellDriftB)) * bloom;
                    double rawArc = swellFloor + (1.0 - swellFloor) * bloom + breathe;
                    if (bowPerformerActive && bowPerformer.soloCello) {
                        // A soft stroke lets go of the weight as it lengthens.
                        const double taper = std::clamp((swellTimeSec - 0.60) / 0.85, 0.0, 1.0);
                        const double soft = std::clamp((0.74 - pitchVel) / 0.20, 0.0, 1.0);
                        rawArc -= 0.84 * soft * taper * taper * (3.0 - 2.0 * taper);
                    }
                    if (trumpet) {
                        // Lean into a sustained note, then let the air settle. An
                        // accent spends more of its breath at the front of the note.
                        const double effort = std::clamp((pitchVel - 0.56) * 2.4, 0.0, 1.0);
                        const double attack = std::max(0.0, 1.0 - swellTimeSec / 0.19);
                        const double relax = std::clamp((swellTimeSec - 0.43) / 0.78, 0.0, 1.0);
                        const double taper = relax * relax * (3.0 - 2.0 * relax);
                        // Keep the tongue clear. Most of the swell comes after
                        // the attack and is smaller on an already moving airstream.
                        const double lift = (1.0 - swellFloor) * (1.22 * bloom - 0.20 - 1.02 * taper);
                        const double airArc = 1.0 + lift + (0.21 * effort - 0.14) * attack * attack
                                            - (0.095 + 0.11 * effort) * taper + 0.64 * breathe;
                        rawArc += brassWeight * (airArc - rawArc);
                    } else if (lowBrass) {
                        // A broad attack spends more air. Let the following
                        // phrase settle on the breath that remains.
                        const double accent = std::clamp((pitchVel - 0.53) * 2.8, 0.0, 1.0);
                        const double attack = std::max(0.0, 1.0 - swellTimeSec / 0.22);
                        const double decay = std::clamp((swellTimeSec - 0.31) / 0.84, 0.0, 1.0);
                        const double support = 1.0 + (0.28 * accent - 0.11) * attack * attack
                            - (0.08 + 0.18 * accent) * decay * decay * (3.0 - 2.0 * decay) + 1.19 * breathe;
                        rawArc += brassWeight * (support - rawArc);
                    }
                    swellTarget = 1.0 + swellAmt * (rawArc - 1.0);
                    if (clarinetVoice) {
                        // Expressive classical clarinet breath arc: smooth singing onset
                        // (50-120 ms bloom matching lyrical woodwind phrasing) and gentle taper.
                        const double clarion = std::clamp((midiNote - 69.0) / 12.0, 0.0, 1.0);
                        const double velHeadroom = std::clamp((pitchVel - 0.30) / 0.35, 0.0, 1.0);
                        const double riseT = std::clamp((swellTimeSec - 0.02) / (0.24 + 0.14 * clarion), 0.0, 1.0);
                        const double bloom = riseT * riseT * (3.0 - 2.0 * riseT);
                        const double fadeT = std::clamp((swellTimeSec - 1.05) / 1.15, 0.0, 1.0);
                        const double relax = fadeT * fadeT * (3.0 - 2.0 * fadeT);
                        const double softStart = 0.90 - 0.04 * clarion * velHeadroom;
                        const double peakArc = 1.03 + 0.08 * clarion * velHeadroom;
                        const double arc = softStart + (peakArc - softStart) * bloom - 0.10 * velHeadroom * relax;
                        swellTarget += wCylCheck * (1.0 + swellAmt * (arc - 1.0) - swellTarget);
                    }
                    if (tenorVoice) {
                        // Accent, then relax the diaphragm. Lower fingerings
                        // need more support to remain above oscillation threshold.
                        const double upper = std::clamp((midiNote - 49.0) / 17.0, 0.0, 1.0);
                        const double t = std::clamp((swellTimeSec - 0.13) / 0.67, 0.0, 1.0);
                        const double relax = t * t * (3.0 - 2.0 * t);
                        // Soft upper notes are already near the oscillation threshold.
                        // Limit only the automatic taper. Manual CCs retain their range.
                        const double palm = std::clamp((midiNote - 68.0) / 7.0, 0.0, 1.0);
                        const double reserve = std::clamp((0.58 + 0.14 * palm - pitchVel) / 0.30, 0.0, 1.0)
                                             * std::clamp((midiNote - 59.0) / 9.0, 0.0, 1.0);
                        const double arc = 1.0 + 0.055 * (1.0 - bloom) + 0.18 * breathe
                            - (0.21 + 0.44 * upper) * (1.0 - (0.80 + 0.20 * palm) * reserve) * relax;
                        swellTarget += wConeCheck * (1.0 + swellAmt * (arc - 1.0) - swellTarget);
                    }
                }
                // A scored tongue release also withdraws support and lowers the tract.
                // Keep this independent of the player's CC11 and the long-note swell.
                if ((tenorVoice || clarinetVoice) && breathPerfActive)
                    swellTarget *= 1.0 - (tenorVoice ? wConeCheck : wCylCheck) * breathPerf.tenorWithdrawal();
                const double targetDyn = isSustainedVoice
                    ? std::clamp(swellTarget * expr.liveExpr, 0.25, 1.32)
                    : 1.0;
                if (swellSmooth < 0.0) {
                    swellSmooth = targetDyn;
                } else if (std::abs(targetDyn - 1.0) <= 1.0e-4 && std::abs(swellSmooth - 1.0) <= 1.0e-4) {
                    swellSmooth = 1.0;
                } else {
                    swellSmooth = swellSmoothCoeff * swellSmooth + (1.0 - swellSmoothCoeff) * targetDyn;
                }
                dynExpr = swellSmooth;
            } else if (swellSmooth < 0.0) {
                swellSmooth = 1.0;
            }

            // Combine MIDI note velocity (pitchVel) & CC11/Aftertouch/swell (dynExpr) into ONE unified physical drive!
            // Normalized so nominal forte/test velocity (pitchVel=0.825) maps to velDyn=1.000,
            // while pp (0.275) -> ~0.517 and ff (0.984) -> ~1.140!
            const double velDyn = std::clamp(0.274 + 0.880 * pitchVel, 0.32, 1.16);
            const double velDelta = velDyn - 1.0;
            const double effVelDyn = std::clamp(velDyn * dynExpr, 0.24, 1.38);
            const double dynDelta = effVelDyn - 1.0;

            if (isSustainedVoice) {
                if (bowSusW > 1.0e-6) {
                    const double fMul = 1.0 + bowSusW * (std::clamp(1.0 + 0.72 * dynDelta, 0.62, 1.28) - 1.0);
                    force = std::clamp(force * fMul, 0.02, 1.0);
                    const double peakShift = std::clamp((dynExpr - 0.85) / 0.25, 0.0, 1.0) * swellAmt * bowSusW;
                    const double betaScale = 1.0 + bowSusW * (std::clamp(1.0 - 0.36 * velDelta, 0.84, 1.18) - 1.0);
                    exMod.bowPosBeta = std::clamp(exMod.bowPosBeta * betaScale * (1.0 - 0.10 * peakShift), 0.06, 0.44);
                    // In Friedlander friction rho = 1/(|dv*slope|+0.75)^4, smaller bowSlope = stronger forte grip
                    // (sharper Helmholtz sawtooth & firmer Period-T lock), larger bowSlope = gentler warm pp!
                    const double slopeScale = 1.0 + bowSusW * (std::clamp(1.0 - 0.22 * velDelta, 0.78, 1.28) - 1.0);
                    exMod.bowSlope = std::clamp(exMod.bowSlope * slopeScale, 1.5, 12.0);
                    tone = std::clamp(tone + bowSusW * std::clamp(0.26 * dynDelta, -0.12, 0.14), 0.0, 1.0);
                } else if (isAirBoreVoice) {
                    // Smooth bilinear weighting across Brass / Open Flute / Cylindrical+Conical Reeds (zero morph steps!)
                    const double wReedTot = wCylCheck + wConeCheck;
                    const double fMul = wBrassCheck * std::clamp(1.0 + 0.85 * dynDelta, 0.50, 1.30)
                                      + wOpenCheck  * std::clamp(1.0 + 0.65 * dynDelta, 0.62, 1.30)
                                      + wReedTot    * std::clamp(1.0 + 0.82 * dynDelta, 0.55, 1.28);
                    const double tOff = wBrassCheck * std::clamp(0.28 * dynDelta, -0.12, 0.16)
                                      + wOpenCheck  * std::clamp(0.32 * dynDelta, -0.14, 0.16)
                                      + wReedTot    * std::clamp(0.24 * dynDelta, -0.10, 0.14);
                    const double shockMul = 1.0 + wBrassCheck * (std::clamp(1.0 + 1.25 * dynDelta, 0.35, 1.35) - 1.0);
                    force = std::clamp(force * fMul, 0.04, 1.0);
                    tone  = std::clamp(tone + tOff, 0.0, 1.0);
                    exMod.brassShock = std::clamp(exMod.brassShock * shockMul, 0.0, 1.0);
                } else if (ex.resonatorFamily == 2) {
                    // Smooth weighting across Ocarina (wHelm) vs Vocal/Rubbed Bowl (1 - wHelm), gated by fam2SusW!
                    const double fTarget = wHelmCheck * std::clamp(1.0 + 0.85 * dynDelta, 0.55, 1.30)
                                         + (1.0 - wHelmCheck) * std::clamp(1.0 + 0.78 * dynDelta, 0.55, 1.28);
                    force = std::clamp(force * (1.0 + fam2SusW * (fTarget - 1.0)), 0.04, 1.0);
                    tone  = std::clamp(tone + fam2SusW * std::clamp(0.20 * dynDelta, -0.08, 0.12), 0.0, 1.0);
                }
            }

            // Continuous Shakuhachi / Flute meri/kari embouchure angle & explosive Muraiki burst (smoothly weighted!)
            double embPitchSt = 0.0;
            if (isAirBoreVoice && wOpenCheck > 1.0e-6) {
                const double openModW = std::clamp(wOpenCheck * 4.0, 0.0, 1.0);
                const double embAng = std::clamp(ex.fluteEmbAngle, -1.0, 1.0) * openModW;
                if (std::abs(embAng) > 1.0e-4) {
                    const double meri = std::max(0.0, -embAng);
                    const double kari = std::max(0.0,  embAng);
                    exMod.fluteJetRatio = std::clamp(exMod.fluteJetRatio + 0.045 * meri - 0.035 * kari, 0.15, 0.68);
                    exMod.fluteJetNoise = std::clamp(exMod.fluteJetNoise + 0.08 * meri, 0.0, 0.55);
                    tone = std::clamp(tone - 0.22 * meri + 0.16 * kari, 0.0, 1.0);
                    embPitchSt = -1.15 * meri + 0.35 * kari;
                }
                if (muraikiBurstEnv > 1.0e-5) {
                    const double murEff = muraikiBurstEnv * openModW;
                    exMod.fluteJetNoise = std::clamp(exMod.fluteJetNoise + 0.20 * murEff, 0.0, 0.55);
                    force = std::clamp(force * (1.0 + 0.22 * murEff), 0.04, 1.0);
                    muraikiBurstEnv = flushDenormal(muraikiBurstEnv * muraikiBurstDecay);
                    if (muraikiBurstEnv < 1.0e-5) muraikiBurstEnv = 0.0;
                }
            }

            // Smooth brass LipSlur tension transition ramp (smoothly weighted by wBrass!)
            if (isAirBoreVoice && wBrassCheck > 1.0e-6 && lipSlurEnv > 1.0e-5) {
                const double brassSlurW = std::clamp(wBrassCheck * 4.0, 0.0, 1.0);
                exMod.brassLipTension = std::clamp(exMod.brassLipTension + lipSlurDelta * lipSlurEnv * brassSlurW, 0.70, 1.45);
                lipSlurEnv = flushDenormal(lipSlurEnv * lipSlurDecay);
                if (lipSlurEnv < 1.0e-5) lipSlurEnv = 0.0;
            }

            // A zero delay starts the player's finger roll immediately.
            // It must not also enable a second oscillator in the exciter.
            const bool violinRoll = bowPerformerActive && bowPerformer.normalViolin;
            const bool celloRoll = bowPerformerActive && bowPerformer.soloCello;
            const bool useDelayedVib = (expr.vibDelayMs > 1.0e-3) || tenorVoice || clarinetVoice || brassPlayer || violinRoll || celloRoll;
            const double vibratoCents = tenorVoice
                ? std::max(ex.vibDepthCents, 26.0 * expr.tenor.vibrato)
                : clarinetVoice
                    ? std::max(ex.vibDepthCents, 18.0 * expr.tenor.vibrato)
                    : brassPlayer ? ex.vibDepthCents * brassEmb.vibrato : ex.vibDepthCents;
            const ExpertParams* exExcPtr = &ex;
            ExpertParams exForExciterMod;
            if (useDelayedVib && ex.vibDepthCents != 0.0) {
                exForExciterMod = ex;
                exForExciterMod.vibDepthCents = 0.0;
                exExcPtr = &exForExciterMod;
            }
            const bool computeAuxMixed = needAuxExciter || (ex.exciterDirectTap > 1.0e-6);
            const double exSig = exciter.process(exX, exY, force, tone, resonator.getLastVelocity(),
                                                 *exExcPtr, harmPluckW, computeAuxMixed);
            double exStrike = exciter.lastStrike;
            if (pluckHarmonicMode && (exStrike != 0.0 || harmCombDrain > 0)) {
                const double halfPeriodD = std::clamp(0.5 * (sampleRate / std::max(exciter.noteHz, 35.0)),
                                                      1.5, static_cast<double>(harmCombDelay.mask - 4u));
                if (exStrike != 0.0) {
                    harmCombDrain = static_cast<int>(std::ceil(halfPeriodD)) + 4;
                } else {
                    --harmCombDrain;
                }
                harmCombDelay.write(exStrike);
                // Positive half-period comb H(z) = 0.5 * (1 + g * z^{-N/2}): nulls odd harmonics, reinforces even (octave) harmonics!
                exStrike = 0.5 * (exStrike + 0.92 * harmCombDelay.read(halfPeriodD));
            }
            const double exMeterVal = computeAuxMixed ? std::abs(exSig) : std::abs(exStrike);

            // --- UNIFIED PITCH CURVE ENVELOPE + RELEASE SAG + PORTAMENTO GLIDE + MODMATRIX PITCH ---
            double attackPitchSt = 0.0;
            if (pitchEnvPhase < 1.0) {
                if (std::abs(ex.pitchEnvStartSt) > 1.0e-4) {
                    const double u = pitchEnvPhase;
                    const double c = std::clamp(ex.pitchEnvCurve, -1.0, 1.0);
                    double shaped = 1.0 - u;
                    if (c < -1.0e-4) {
                        shaped = std::pow(1.0 - u, 1.0 + 4.5 * (-c));
                    } else if (c > 1.0e-4) {
                        shaped = 1.0 - std::pow(u, 1.0 + 4.5 * c);
                    }
                    const double velW = std::clamp(ex.pitchEnvVel, 0.0, 1.0);
                    const double velScale = (1.0 - velW) + velW * pitchVel;
                    attackPitchSt = ex.pitchEnvStartSt * shaped * velScale;
                }
                const double decSec = std::clamp(ex.pitchEnvDecayMs, 5.0, 2000.0) * 0.001;
                pitchEnvPhase = std::min(1.0, pitchEnvPhase + 1.0 / (decSec * sampleRate));
            }

            double relPitchSt = 0.0;
            if (!held && !sustained && std::abs(ex.pitchEnvRelSt) > 1.0e-4) {
                const double relSec = std::max(0.03, 0.18 * std::clamp(ex.releaseScale, 0.15, 3.0));
                const double relA = std::exp(-1.0 / (relSec * sampleRate));
                pitchRelEnv = flushDenormal(relA * pitchRelEnv + (1.0 - relA) * 1.0);
                relPitchSt = ex.pitchEnvRelSt * pitchRelEnv;
            }

            ++samplesSinceStart;
            if (!held && !sustained) ++samplesSinceRelease;
            else samplesSinceRelease = 0;

            if (std::abs(glideSemiOffset) > 1.0e-5) {
                const double effGlideMs = std::max(ex.glideTimeMs, legatoGlideMs);
                if (effGlideMs > 0.5) {
                    const double gCoeff = std::exp(-4.0 / (std::clamp(effGlideMs, 0.5, 800.0) * 0.001 * sampleRate));
                    glideSemiOffset = flushDenormal(glideSemiOffset * gCoeff);
                } else {
                    glideSemiOffset = 0.0;
                }
            } else {
                legatoGlideMs = 0.0;
            }

            const double stochPitchSt = (h > 1.0e-4)
                ? (stoch.pitchCents * 0.01 + stoch.attackScoopSt * stochAttackEnv + exciter.lastPitchDriftCents * 0.01)
                : 0.0;

            // --- PHASE 2: DELAYED ORGANIC HUMAN VIBRATO + BODY-MODE AMPLITUDE/FORMANT SHIMMER ---
            double delayedVibSt = 0.0;
            double vibAmpShimmer = 1.0;
            const bool soloBow = bowPerformerActive && bowPerformer.soloBowed();
            const bool openBowedString = soloBow
                && bowPerformer.strings[static_cast<size_t>(bowPerformer.activeString)].isOpen;
            const bool straightBow = (violinRoll || celloRoll) &&
                (bowPerformer.activeGesture == chimera::perf::BowGestureType::Spiccato
                 || bowPerformer.activeGesture == chimera::perf::BowGestureType::Harmonic);
            if (useDelayedVib && vibratoCents > 1.0e-3 && !openBowedString && !straightBow) {
                const double invSr = 1.0 / sampleRate;
                if (held || sustained) {
                    exprVibDelayTimer += invSr;
                }
                const double onset = celloRoll ? 0.89 - 1.08 * (pitchVel - 0.72)
                    : violinRoll ? 1.25 - 0.95 * pitchVel
                    : tenorVoice ? 1.28 - 0.45 * pitchVel : brassPlayer ? 0.86 + 0.39 * pitchVel : 1.0;
                const double delaySec = std::clamp(expr.vibDelayMs, 0.0, 500.0) * 0.001 * stoch.vibDelayMult * onset;
                const double rampSec = violinRoll ? 0.18 + 0.09 * (1.0 - pitchVel) : celloRoll ? 0.165 : 0.26;
                const double uRamp = std::clamp((exprVibDelayTimer - delaySec) / rampSec, 0.0, 1.0);
                const double targetVibEnv = (held || sustained)
                    ? (uRamp * uRamp * (3.0 - 2.0 * uRamp)) * ((violinRoll || celloRoll) && bowPerformer.chordSize > 1 ? (celloRoll ? 0.91 : 0.71) : 1.0)
                    : (exprVibEnv * 0.65);
                exprVibEnv = flushDenormal(exprVibEnvCoeff * exprVibEnv + (1.0 - exprVibEnvCoeff) * targetVibEnv);

                exprVibWanderA += 0.43 * invSr;
                if (exprVibWanderA >= 1.0) exprVibWanderA -= 1.0;
                exprVibWanderB += 0.71 * invSr;
                if (exprVibWanderB >= 1.0) exprVibWanderB -= 1.0;
                // Ease into a steadier, narrower roll as the hand settles.
                double rateShape = 1.0;
                double depthShape = 1.0;
                if (brassPlayer) {
                    const double relaxation = std::clamp((exprVibDelayTimer - delaySec - 0.55) / 0.75, 0.0, 1.0);
                    rateShape = 0.95 + 0.12 * pitchVel - 0.075 * relaxation;
                    depthShape = (1.30 - 0.45 * pitchVel) * (0.57 + 0.52 * expr.liveExpr) * (1.0 - 0.16 * relaxation);
                } else if (celloRoll) {
                    const double settle = std::clamp((exprVibDelayTimer - delaySec - 0.53) / 0.58, 0.0, 1.0);
                    const double relax = settle * settle * (3.0 - 2.0 * settle);
                    const double accent = std::clamp((pitchVel - 0.75) * 5.0, 0.0, 1.0);
                    rateShape += 0.06 * (1.0 - exprVibEnv) + 0.025 * accent - 0.025 * relax;
                    const double high = std::clamp((exciter.noteHz - 225.0) / 235.0, 0.0, 1.0);
                    rateShape += 0.085 * high - 0.05 * (1.0 - expr.liveExpr);
                    depthShape = (1.0 - 0.35 * accent) * (1.0 - 0.35 * relax)
                        * (0.68 + 0.29 * expr.liveExpr + 0.19 * high);
                } else if (violinRoll) {
                    bowPerformer.violinRoll(rateShape, depthShape, exprVibPhase, exprVibDelayTimer - delaySec,
                                            exciter.noteHz, pitchVel, expr.liveExpr, dynExpr,
                                            ex.humanize, 1.0 - exprVibEnvCoeff);
                }
                // Two fingers on one hand rock at one speed. Keep each
                // pad's own excursion and onset.
                const bool chord = (violinRoll || celloRoll) && bowPerformer.chordSize > 1;
                const double rateHz = std::clamp(ex.vibRateHz * (chord ? (celloRoll ? 0.97 : 1.12) : stoch.vibRateMult * rateShape)
                                                 + (celloRoll ? 0.39 : violinRoll ? 0.16 : 0.35) * std::sin(kTwoPi * exprVibWanderA), 0.8, 12.0);
                const double depthWander = 1.0 + (celloRoll ? 0.21 : violinRoll ? 0.085 : 0.18) * std::sin(kTwoPi * exprVibWanderB);
                exprVibPhase += rateHz * invSr;
                if (exprVibPhase >= 1.0) exprVibPhase -= 1.0;

                const double phase = kTwoPi * exprVibPhase;
                // A shorter excursion below pitch, with a flatter crest.
                // cos(2 * phase) has zero mean over a complete roll.
                const double roll = std::sin(phase);
                const double vibSin = (celloRoll || violinRoll)
                    ? (roll + (violinRoll ? 0.075 : 0.14) * (1.0 - 2.0 * roll * roll)) * depthShape
                    : roll * depthShape;
                delayedVibSt = (std::clamp(vibratoCents, 0.0, 100.0) * 0.01) * vibSin * exprVibEnv * depthWander;
                const double vibShimW = std::clamp(bowSusW + airSusW, 0.0, 1.0);
                if (tenorVoice) {
                    // The jaw modulates the tip opening and closing pressure.
                    delayedVibSt *= std::clamp(0.35 + 0.65 * dynExpr, 0.0, 1.0);
                } else if (!violinRoll && vibShimW > 1.0e-6) {
                    // The violin already gets amplitude motion from the
                    // moving harmonics crossing the fixed body modes.
                    // A shallow finger roll should not produce full tremolo
                    // when the player turns down the vibrato depth.
                    const double motion = std::min(1.0, vibratoCents / 22.0);
                    const double shimmer = celloRoll ? 0.099 * motion : brassPlayer ? 0.15 * motion : 0.035;
                    vibAmpShimmer = 1.0 + shimmer * vibShimW * vibSin * exprVibEnv * depthWander;
                    const double toneSwing = celloRoll ? 0.087 * motion : brassPlayer ? 0.126 * motion : 0.025;
                    if (brassPlayer) force = std::clamp(force * (0.4 + 0.60 * vibAmpShimmer), 0.04, 1.0);
                    tone = std::clamp(tone + toneSwing * vibShimW * vibSin * exprVibEnv * depthWander, 0.0, 1.0);
                }
            }

            const bool smoothReadout = soloBow || brassPlayer;
            if (smoothReadout) {
                // Approx. 3.6 ms on the controls only, at the internal rate.
                voiceReadout.follow(exciter.velocity, panL, panR, vibAmpShimmer,
                                    7.0 * (1.0 - exprVibEnvCoeff));
                vibAmpShimmer = voiceReadout.shimmer;
            }
            if (soloBow) {
                attackPitchSt += (celloRoll ? 0.86 : 1.0) * bowPerformer.fingerArrival(ex.humanize, stoch.pitchCents);
            }
            const double totalCurveSt = std::clamp(attackPitchSt + relPitchSt + glideSemiOffset + modPitchSt
                                                   + stochPitchSt + windPressurePitchSt + embPitchSt + delayedVibSt, -36.0, 36.0);
            const double excVibRatio = (useDelayedVib || (openBowedString && bowPerformer.soloCello))
                ? 1.0 : exciter.lastVibRatio;
            lastPitchSt = (excVibRatio == 1.0)
                ? totalCurveSt
                : (totalCurveSt + 12.0 * std::log2(std::max(0.25, excVibRatio)));
            if (totalCurveSt != cachedCurveSt) {
                cachedCurveSt = totalCurveSt;
                cachedCurveMult = (totalCurveSt == 0.0) ? 1.0 : std::pow(2.0, totalCurveSt / 12.0);
            }
            const double totalPitchMult = excVibRatio * cachedCurveMult;
            const double activeHz = exciter.noteHz * totalPitchMult;
            lastActiveHz = activeHz;

            // --- TRUE PASP SELF-OSCILLATING COUPLED WAVEGUIDE JUNCTIONS ---
            // cavityReturn is already centrally high-passed at ex.sympHpfHz & passively normalized by active voice count!
            const double paspSymp = (ex.enableSympBridge && cavityReturn != 0.0 && coupling > 0.0)
                ? std::tanh(cavityReturn * coupling * std::clamp(ex.sympDriveScale, 0.0, 2.5))
                : 0.0;

            // Refresh Resonator Visual Mid EQ every 8 internal samples (shared by all 3 families)
            if (paspEqCountdown <= 0) {
                paspEqCountdown = 8;
                const double resMidDbClamped = std::clamp(ex.resEqMidDb, -15.0, 15.0);
                if (resMidDbClamped != cachedResMidDb) {
                    cachedResMidDb = resMidDbClamped;
                    lastPaspMidGain = dbToLinear(resMidDbClamped);
                }
                if (std::abs(lastPaspMidGain - 1.0) > 0.005) {
                    const double resMidHz = std::clamp(ex.resEqMidHz, 120.0, 0.42 * sampleRate);
                    if (resMidHz != cachedResMidHz) {
                        cachedResMidHz = resMidHz;
                        paspMidEq.setParams(resMidHz, 1.15, sampleRate);
                        paspMidEqR.copyCoeffsFrom(paspMidEq);
                    }
                }
            }
            --paspEqCountdown;

            double combL = 0.0, combR = 0.0;
            if (ex.resonatorFamily == 1) {
                // =========================================================================
                // AIR BORE RESONATOR FAMILY (Dedicated Wind & Brass Acoustic Tube/Bell!)
                //   (0,0) CYL BORE   : Cylindrical Half-Wave Clarinet Bore
                //   (1,0) CONE BORE  : Conical Saxophone / Oboe Bore + Upturned Bell
                //   (0,1) OPEN TUBE  : Open-Open Flute / Shakuhachi / Pipe Bore
                //   (1,1) BRASS HORN : Lip-Reed Mass-Spring + Shock-Wave Flared Brass Bell!
                // =========================================================================
                const double wCyl   = (1.0 - resX) * (1.0 - resY);
                const double wCone  = resX * (1.0 - resY);
                const double wOpen  = (1.0 - resX) * resY;
                const double wBrass = resX * resY;
                const double boreEqPow = std::clamp(1.0 / std::sqrt(std::max(0.0625,
                    wCyl * wCyl + wCone * wCone + wOpen * wOpen + wBrass * wBrass)), 1.0, 1.72);

                const double velScale = 0.45 + 0.675 * exciter.velocity;
                const double airWeight = wReed + wBreath;
                const double airDriveEnv = (airWeight > 1.0e-4)
                    ? std::clamp((wReed * exciter.reedEnv + wBreath * exciter.sustainEnv) / airWeight, 0.0, 1.0)
                    : 0.0;
                // Keep nonlinear reeds/flutes/lips above oscillation threshold while morphing Exciter XY!
                const double boreAirDrive = (airWeight > 0.01) ? airDriveEnv : 0.0;
                const double airGate = std::clamp(airWeight * exEqPow, 0.0, 1.0);
                const double extGate = std::clamp((wPluck + wBow) * exEqPow, 0.0, 1.0);
                const double boreOutGate = std::max(airGate, extGate);

                // External acoustic excitation into tubes when PLUCK (slap/pop) or BOW (hybrid horn) is active!
                double bowToTube = 0.0;
                if (isModuleActive(kActBow, wBow)) {
                    const double bRaw = processBowWithExpr(activeHz, exciter.sustainEnv, force, tone, damp,
                                                           paspSymp, ex, expr.bowHairWidth, expr.bowScratch);
                    updateModuleActivity(kActBow, std::abs(bRaw));
                    bowToTube = bRaw * (wBow * exEqPow);
                }
                const double extTubeEx = exStrike * (wPluck * exEqPow) * 0.95 + bowToTube * 0.55;

                // Blend STIFFNESS cleanly into brass bell flare / tonehole edge (mutating exMod in-place: zero extra copy!)
                exMod.brassBellFlare = std::clamp(exMod.brassBellFlare + (stiff - 0.25) * 0.45, 0.0, 1.0);
                exMod.boreTonehole   = std::clamp(exMod.boreTonehole   + (stiff - 0.25) * 0.35, 0.0, 1.0);
                const ExpertParams& boreEx = exMod;

                double boreSum = 0.0;
                double boreStereoDiff = 0.0;
                double woodwindPitchMult = 1.0;
                double tongueAccent = 0.0;
                if (breathPerfActive && (wCyl > 1.0e-4 || wCone > 1.0e-4 || wOpen > 1.0e-4)) {
                    breathPerf.setHumanize(ex.humanize);
                    const double instFlowFb = wCyl * paspReed.lastFlowU + wCone * paspCone.lastFlowU;
                    const auto bo = breathPerf.processSample(instFlowFb);
                    if (tenorVoice && articulation != ArticulationState::FingerLegato)
                        tongueAccent = swellAmt * breathPerf.tenorTongueAccent();
                    lastBreathStepSample = expr.sampleClock;
                    hasBreathHistory = true;
                    // Preserve exact 0..1 respiratory seal/ramp/taper while preventing double-overshoot on top of
                    // PaspReedBore's built-in tongueBurst pOvershoot (keeps altissimo Sax F#5 register-locked!).
                    const double effOralScale = (bo.oralPressureScale <= 1.0)
                        ? bo.oralPressureScale
                        : (1.0 + 0.20 * (bo.oralPressureScale - 1.0));
                    if (isModuleActive(kActReed, wCyl) || isModuleActive(kActCone, wCone)) {
                        ReedPerformerDrive rd{};
                        rd.active             = true;
                        rd.concertKey         = midiNote;
                        rd.oralPressureScale  = effOralScale;
                        rd.tongueOpening      = bo.tongueOpening;
                        rd.tongueContactForce = bo.tongueContactForce;
                        rd.embouchureOffset   = bo.embouchureOffset;
                        rd.oralVoicing        = bo.oralVoicing;
                        rd.subtone            = bo.subtone;
                        rd.fingerTransitionMs = bo.fingerTransitionMs;
                        if (isModuleActive(kActReed, wCyl)) {
                            if (clarinetVoice) {
                                ReedPerformerDrive cd = rd;
                                const double effort = std::clamp(dynExpr - 1.0, -0.70, 0.30);
                                const double clarion = std::clamp((midiNote - 67.0) / 14.0, 0.0, 1.0);
                                const double support = 1.0 + (0.24 + 0.18 * clarion) * effort;
                                cd.oralPressureScale *= support;
                                cd.embouchureOffset += 0.10 * effort;
                                cd.oralVoicing += (0.30 + 0.45 * clarion) * effort;
                                cd.subtone += std::max(0.0, -0.14 * effort);
                                if (articulation == ArticulationState::FingerLegato) {
                                    const double interval = breathPerf.previousMidiPitch - breathPerf.currentMidiPitch;
                                    const double lag = std::max(0.0, 1.0 - samplesSinceStart / (0.060 * sampleRate));
                                    cd.embouchureOffset += std::clamp(0.06 * interval, -0.22, 0.22) * lag * lag;
                                }
                                cd.tongueBurst = bo.tongueBurst;
                                cd.tongueStopping = breathPerf.tongueStopping;
                                cd.lipDamping = breathPerf.clarinetCushion();
                                cd.oralVoicing -= 0.18 * cd.lipDamping;
                                paspReed.setPerformerDrive(cd);
                            } else {
                                paspReed.setPerformerDrive(rd);
                            }
                        }
                        if (isModuleActive(kActCone, wCone) && ex.reedBoreType != 0) {
                            const double effort = std::clamp(dynExpr - 1.0, -0.75, 0.25);
                            const double upper = std::clamp((midiNote - 49.0) / 17.0, 0.0, 1.0);
                            const double support = 1.0 + (0.14 + 0.12 * upper) * effort;
                            // Keep the pressure perturbation small at the soft oscillation
                            // threshold. The larger transient is in radiated projection.
                            rd.oralPressureScale *= (support + 0.09 * tongueAccent) * expr.tenor.pressure;
                            rd.embouchureOffset += expr.tenor.jaw + 0.13 * effort
                                + std::clamp(1.3 * delayedVibSt, -0.36, 0.36);
                            rd.oralVoicing += expr.tenor.tract + (0.38 + 0.85 * upper) * effort;
                            rd.subtone += std::max(0.0, -0.18 * effort);
                            if (articulation == ArticulationState::FingerLegato) {
                                // The jaw settles more slowly than the pads.
                                // Carry a little of the preceding lip tension
                                // into the new note without retonguing it.
                                const double interval = breathPerf.previousMidiPitch - breathPerf.currentMidiPitch;
                                const double lag = std::max(0.0, 1.0 - samplesSinceStart / (0.075 * sampleRate));
                                rd.embouchureOffset += std::clamp(0.09 * interval, -0.30, 0.30) * lag * lag;
                            }
                            rd.tongueBurst = bo.tongueBurst;
                            rd.tongueStopping = breathPerf.tongueStopping;
                            rd.lipDamping = breathPerf.tenorCushion();
                            rd.oralVoicing -= 0.24 * rd.lipDamping;
                        }
                        if (isModuleActive(kActCone, wCone)) paspCone.setPerformerDrive(rd);
                    }
                    if (isModuleActive(kActFlute, wOpen)) {
                        PaspAirJetFlute::PerformerDrive fd{};
                        fd.active             = true;
                        fd.oralPressureScale  = effOralScale;
                        fd.tongueOpening      = bo.tongueOpening;
                        fd.tongueBurst        = bo.tongueBurst;
                        fd.embouchureFocus    = bo.embouchureOffset;
                        fd.meriKariOffset     = bo.meriKariOffset;
                        fd.breathCoherence    = bo.breathCoherence;
                        fd.fingerTransitionMs = bo.fingerTransitionMs;
                        paspFlute.setPerformerDrive(fd);
                    }
                    if (std::abs(bo.pitchMicroCents) > 1.0e-6) {
                        woodwindPitchMult = std::pow(2.0, bo.pitchMicroCents / 1200.0);
                    }
                }
                const double windHz = activeHz * woodwindPitchMult;
                if (isModuleActive(kActReed, wCyl)) {
                    const double cOut = paspReed.process(windHz, boreAirDrive, force, tone, damp,
                                                         exciter.clickEnv, exciter.lastBowDrift, exciter.lastPink,
                                                         paspSymp, boreEx, 0, extTubeEx);
                    updateModuleActivity(kActReed, std::abs(cOut));
                    const double sc = cOut * (0.76 * velScale * wCyl * boreEqPow * boreOutGate);
                    boreSum += sc;
                    boreStereoDiff += sc * 0.06;
                }
                if (isModuleActive(kActCone, wCone)) {
                    const double kOut = paspCone.process(windHz, boreAirDrive, force, tone, damp,
                                                         exciter.clickEnv, exciter.lastBowDrift, exciter.lastPink,
                                                         paspSymp, boreEx, 1, extTubeEx);
                    updateModuleActivity(kActCone, std::abs(kOut));
                    if (tenorVoice) {
                        const double target = tenorProjection(pitchVel) * (1.0 + tongueAccent);
                        tenorLevel += (1.0 - swellSmoothCoeff) * (target - tenorLevel);
                    }
                    const double sc = kOut * (0.78 * velScale * wCone * boreEqPow * boreOutGate)
                                      * (tenorVoice ? tenorLevel : 1.0);
                    boreSum += sc;
                    boreStereoDiff -= sc * 0.06;
                }
                if (isModuleActive(kActFlute, wOpen)) {
                    const double fOut = paspFlute.process(windHz, boreAirDrive, force, tone, damp,
                                                          exciter.clickEnv, exciter.lastBowDrift, exciter.lastPink,
                                                          paspSymp, boreEx, extTubeEx);
                    updateModuleActivity(kActFlute, std::abs(fOut));
                    const double sc = fOut * (0.44 * velScale * wOpen * boreEqPow * boreOutGate);
                    boreSum += sc;
                    boreStereoDiff += sc * 0.08;
                }
                if (isModuleActive(kActBrass, wBrass)) {
                    double brOut = 0.0;
                    if (brassEmbActive) {
                        const double support = brassPlayer ? expr.liveExpr : 1.0;
                        const double wind = brassPlayer ? brassEmb.wind : 1.0;
                        const double pressure = (0.79 + 0.21 * support) * (0.48 + 0.52 * wind);
                        const auto& emb = brassEmb.processSample(pressure, ex.humanize);
                        auto drive = brassEmb.toBrassDrive();
                        // Track pitch bend, tuning, vibrato & attack/release pitch curves cleanly on lip/bore Hz
                        // without double-applying glideSemiOffset during SlideLegato.
                        const double nomNoteHz = midiToHz(midiNote, 0.0);
                        const double playingHz = brassPlayer ? activeHz * (1.0 + brassEmb.lipBend) : activeHz;
                        double pitchTrackRatio = (nomNoteHz > 20.0)
                            ? std::clamp(playingHz / nomNoteHz, 0.25, 4.0)
                            : 1.0;
                        if (emb.lastTransition == chimera::perf::BrassTransitionType::SlideLegato
                            && std::abs(glideSemiOffset) > 1.0e-5) {
                            pitchTrackRatio = std::clamp(pitchTrackRatio * std::pow(2.0, -glideSemiOffset / 12.0), 0.25, 4.0);
                        }
                        if (!trumpet) drive.tuning = exciter.noteHz / nomNoteHz;
                        if (drive.actualLipHz > 20.0) {
                            const double rest = drive.instrument == Brass::FrenchHorn ? .98 : 1.;
                            if (lowBrass) drive.lipSetting = exIn.brassLipTension / rest;
                            drive.actualLipHz *= pitchTrackRatio * std::clamp(boreEx.brassLipTension, 0.70, 4.0) / rest;
                        }
                        if (drive.fixedBoreHz > 20.0) {
                            drive.fixedBoreHz *= pitchTrackRatio;
                        }
                        // Normalize steady-state velocity breath around unity so PaspBrassHorn's velDriveScale
                        // & ChimeraVoice's velDyn don't double-boost pMouth (preserving 100% of tongue buildup,
                        // Accent/Da scaling, staccato stop, breath fatigue & perfEffort macro!).
                        const double nomBreath = std::clamp((0.28 + 0.68 * pitchVel) * 1.15, 0.15, 1.35);
                        const double nomPressScale = 0.45 + 0.85 * nomBreath;
                        drive.mouthPressureScale = std::clamp(
                            drive.mouthPressureScale / std::max(0.45, nomPressScale), 0.20, 1.35);
                        const bool slide = emb.lastTransition == chimera::perf::BrassTransitionType::SlideLegato && drive.instrument == Brass::Trombone;
                        const double effBrassHz = ((slide || emb.holdBoreLength) && emb.boreTargetHz > 20.0)
                            ? (emb.boreTargetHz * pitchTrackRatio)
                            : playingHz;
                        const double breath = boreAirDrive * std::min(1.0, 8.0 * support * wind);
                        const double driveForce = force * (0.36 + 0.64 * wind) * (lowBrass ? 0.60 + 0.40 * support : 1.0);
                        brOut = paspBrass.processWithEmbouchure(effBrassHz, breath, driveForce, tone, damp,
                                                                exciter.clickEnv, exciter.lastBowDrift, exciter.lastPink,
                                                                paspSymp, boreEx, drive, extTubeEx);
                    } else {
                        brOut = paspBrass.process(activeHz, boreAirDrive, force, tone, damp,
                                                  exciter.clickEnv, exciter.lastBowDrift, exciter.lastPink,
                                                  paspSymp, boreEx, extTubeEx);
                    }
                    updateModuleActivity(kActBrass, std::abs(brOut));
                    const double level = brassPlayer ? 0.45 + 0.675 * voiceReadout.velocity : velScale;
                    const double sc = brOut * (0.78 * level * wBrass * boreEqPow * boreOutGate);
                    boreSum += sc;
                    boreStereoDiff -= sc * 0.08;
                }

                if (std::abs(lastPaspMidGain - 1.0) > 0.005 && std::abs(boreSum) > 1.0e-9) {
                    boreSum += paspMidEq.processBandpass(boreSum) * paspMidEq.k * (lastPaspMidGain - 1.0);
                }

                combL = boreSum + boreStereoDiff;
                combR = boreSum - boreStereoDiff;
                exE   = std::max(exMeterVal, std::abs(boreSum) * 0.6);
                wgE   = std::abs(boreSum);
                modE  = std::abs(paspBrass.lastOut) * wBrass + std::abs(paspCone.lastOut) * wCone;
            } else if (ex.resonatorFamily == 2) {
                // =========================================================================
                // VOCAL & SHELL RESONATOR FAMILY (Kelly-Lochbaum, Bell, Helmholtz, Spring!)
                //   (0,0) VOCAL TRACT : 8-Section Normalized Kelly-Lochbaum Vocal Tract
                //   (1,0) BELL SHELL  : Doubly-Curved Singing Bowl / Handpan / Bronze Bell
                //   (0,1) HELMHOLTZ   : Coupled Ceramic Vessel (Ocarina / Udu Clay Pot)
                //   (1,1) SPRING      : 8-Stage Allpass Dispersive Spring / Waterphone / Sitar
                // =========================================================================
                const double wVoc   = (1.0 - resX) * (1.0 - resY);
                const double wBell  = resX * (1.0 - resY);
                const double wHelm  = (1.0 - resX) * resY;
                const double wSpr   = resX * resY;
                const double exResEqPow = std::clamp(1.0 / std::sqrt(std::max(0.0625,
                    wVoc * wVoc + wBell * wBell + wHelm * wHelm + wSpr * wSpr)), 1.0, 1.72);

                const double velScale = 0.45 + 0.675 * exciter.velocity;
                const double airWeight = wReed + wBreath;
                const double airDriveEnv = (airWeight > 1.0e-4)
                    ? std::clamp((wReed * exciter.reedEnv + wBreath * exciter.sustainEnv) / airWeight, 0.0, 1.0)
                    : 0.0;
                const double sustainAirDrive = (airWeight > 0.01) ? airDriveEnv : 0.0;
                const double airGate = std::clamp(airWeight * exEqPow, 0.0, 1.0);
                const double extGate = std::clamp((wPluck + wBow) * exEqPow, 0.0, 1.0);
                const double relDamp = relDampSmooth;

                const double strikeSig = exStrike * (wPluck * exEqPow);
                const double rubEnv = std::clamp((wBow * exciter.sustainEnv + airWeight * airDriveEnv * 0.65) * exEqPow, 0.0, 1.0);
                // On rubbed wBell (rubEnv >= 0.05), smoothly taper sawtooth bowDriveSig out of strikeExcite to 0.0
                // so PaspBellShell's physical Stribeck rim-rub junction owns sustain cleanly!
                const double bowToBellStrike = 0.28 * (1.0 - std::clamp((rubEnv - 0.01) / 0.04, 0.0, 1.0));
                const bool needBowForFam2 = ((wVoc + wHelm + wSpr) > 1.0e-4) || (bowToBellStrike > 1.0e-5);

                // External acoustic excitations: pluck strike + continuous bow drive (skipped when pure rubbed bowl!)
                double bowDriveSig = 0.0;
                if (needBowForFam2 && isModuleActive(kActBow, wBow)) {
                    const double bRaw = processBowWithExpr(activeHz, exciter.sustainEnv, force, tone, damp,
                                                           paspSymp, ex, expr.bowHairWidth, expr.bowScratch);
                    updateModuleActivity(kActBow, std::abs(bRaw));
                    bowDriveSig = bRaw * (wBow * exEqPow);
                } else if (!needBowForFam2 && paspActivity[kActBow] > 0.0) {
                    paspBow.reset();
                    paspActivity[kActBow] = 0.0;
                }

                // Let main PERF STIFFNESS (relabelled MORPH/VOWEL) sculpt all 4 exotic resonators (in-place on exMod!)
                exMod.vocalVowel = std::clamp(exMod.vocalVowel + (stiff - 0.25) * 0.75, 0.0, 1.0);
                exMod.shellShape = std::clamp(exMod.shellShape + (stiff - 0.25) * 0.65, 0.0, 1.0);
                exMod.vesselPort = std::clamp(exMod.vesselPort + (stiff - 0.25) * 0.55, 0.0, 1.0);
                exMod.springDisp = std::clamp(exMod.springDisp + (stiff - 0.25) * 0.65, 0.0, 1.0);
                const ExpertParams& shEx = exMod;

                double sumL = 0.0, sumR = 0.0;
                if (isModuleActive(kActVocal, wVoc)) {
                    const double extVoc = strikeSig * 0.90 + bowDriveSig * 0.65;
                    const bool hasExplicitMove = (expr.musControls != nullptr)
                        && (std::abs(perfMacroDelta(exIn.perfMovement)) > 1.0e-5);
                    if (hasExplicitMove) {
                        const double resolvedMove = (expr.musControls->movement <= 1.0e-9)
                            ? 0.0
                            : std::clamp(expr.musControls->movement, 0.0, 1.0);
                        paspVocal.vocalPerformer.setMovement(resolvedMove);
                        ExpertParams vocEx = shEx;
                        vocEx.humanize = resolvedMove;
                        const double vOut = paspVocal.process(activeHz, sustainAirDrive, force, tone, damp,
                                                              exciter.clickEnv, exciter.lastBowDrift, exciter.lastPink,
                                                              paspSymp, vocEx, extVoc);
                        updateModuleActivity(kActVocal, std::abs(vOut));
                        const double vGate = std::max(airGate, extGate);
                        const double sc = vOut * (0.95 * velScale * wVoc * exResEqPow * vGate);
                        sumL += sc * 1.04;
                        sumR += sc * 0.96;
                    } else {
                        const double vOut = paspVocal.process(activeHz, sustainAirDrive, force, tone, damp,
                                                              exciter.clickEnv, exciter.lastBowDrift, exciter.lastPink,
                                                              paspSymp, shEx, extVoc);
                        updateModuleActivity(kActVocal, std::abs(vOut));
                        const double vGate = std::max(airGate, extGate);
                        const double sc = vOut * (0.95 * velScale * wVoc * exResEqPow * vGate);
                        sumL += sc * 1.04;
                        sumR += sc * 0.96;
                    }
                }
                if (isModuleActive(kActBell, wBell)) {
                    const double wantStrikePos = (std::abs(perfMacroDelta(ex.perfPosition)) > 1.0e-5)
                        ? std::clamp(ex.perfPosition, 0.0, 1.0)
                        : -1.0;
                    if (std::abs(wantStrikePos - cachedHandpanStrikePos) > 1.0e-6) {
                        cachedHandpanStrikePos = wantStrikePos;
                        paspBell.setToneFieldStrikePosition(wantStrikePos);
                    }
                    double bL = 0.0, bR = 0.0;
                    paspBell.process(activeHz, strikeSig + bowDriveSig * bowToBellStrike, rubEnv,
                                     force, tone, damp, relDamp, exciter.lastPink, paspSymp, shEx, bL, bR);
                    updateModuleActivity(kActBell, std::max(std::abs(bL), std::abs(bR)));
                    const double g = 0.78 * velScale * wBell * exResEqPow;
                    sumL += bL * g;
                    sumR += bR * g;
                }
                if (isModuleActive(kActVessel, wHelm)) {
                    double vesselHz = activeHz;
                    double vesselBreath = sustainAirDrive;
                    double vesselClick = exciter.clickEnv;
                    if (breathPerfActive && airWeight > 0.01) {
                        breathPerf.setHumanize(ex.humanize);
                        const auto bo = breathPerf.processSample(paspVessel.lastCavity);
                        lastBreathStepSample = expr.sampleClock;
                        hasBreathHistory = true;
                        const double effOralScale = (bo.oralPressureScale <= 1.0)
                            ? bo.oralPressureScale
                            : (1.0 + 0.20 * (bo.oralPressureScale - 1.0));
                        vesselBreath = sustainAirDrive * std::clamp(effOralScale * bo.tongueOpening, 0.0, 1.35);
                        vesselClick  = std::clamp(exciter.clickEnv + 0.35 * bo.tongueBurst, 0.0, 2.0);
                        if (std::abs(bo.pitchMicroCents) > 1.0e-6) {
                            vesselHz = activeHz * std::pow(2.0, bo.pitchMicroCents / 1200.0);
                        }
                    }
                    const double hOut = paspVessel.process(vesselHz, vesselBreath,
                                                           strikeSig * 1.15 + bowDriveSig * 0.35,
                                                           force, tone, damp, relDamp,
                                                           vesselClick, exciter.lastBowDrift, exciter.lastPink,
                                                           paspSymp, shEx);
                    updateModuleActivity(kActVessel, std::abs(hOut));
                    const double hGate = std::max(airGate, extGate);
                    const double sc = hOut * (0.86 * velScale * wHelm * exResEqPow * hGate);
                    sumL += sc * 0.96;
                    sumR += sc * 1.04;
                }
                if (isModuleActive(kActSpring, wSpr)) {
                    const double airToSpr = (airWeight > 0.01)
                        ? (exciter.lastPink * (0.04 + 0.08 * force) * airDriveEnv * airGate) : 0.0;
                    const double spOut = paspSpring.process(activeHz, strikeSig * 1.05 + airToSpr,
                                                            bowDriveSig * 0.85,
                                                            force, tone, damp, relDamp, paspSymp, shEx);
                    updateModuleActivity(kActSpring, std::abs(spOut));
                    const double sc = spOut * (0.84 * velScale * wSpr * exResEqPow);
                    sumL += sc * 1.06;
                    sumR += sc * 0.94;
                }

                if (std::abs(lastPaspMidGain - 1.0) > 0.005 && (std::abs(sumL) + std::abs(sumR)) > 1.0e-9) {
                    const double eqDelta = lastPaspMidGain - 1.0;
                    sumL += paspMidEq.processBandpass(sumL) * paspMidEq.k * eqDelta;
                    sumR += paspMidEqR.processBandpass(sumR) * paspMidEqR.k * eqDelta;
                }

                combL = sumL;
                combR = sumR;
                exE   = std::max(exMeterVal, 0.5 * (std::abs(sumL) + std::abs(sumR)) * 0.6);
                wgE   = std::abs(paspVocal.lastOut) * wVoc + std::abs(paspSpring.lastOut) * wSpr;
                modE  = std::abs(paspBell.lastOut) * wBell + std::abs(paspVessel.lastOut) * wHelm;
            } else {
                // =========================================================================
                // SOLID RESONATOR FAMILY (String / Tine / Plate / Membrane)
                // =========================================================================
                syncPhysicalComponents(ex, resX, resY, stiff, expr.damperActive);
                double paspWgSum = 0.0;
                double paspAirReedDrive = 0.0;
                const bool runPasp = ex.enableWaveguide && (wStr > 1.0e-4 || (1.0 - wPluck) > 1.0e-4 || ex.resonatorTopology != 0 || !ex.enableModal);
                if (runPasp) {
                    const double velScale = 0.45 + 0.675 * exciter.velocity;
                    if (isModuleActive(kActBow, wBow)) {
                        // Dynamic bow-hair ribbon contact width: soft flautando ribbon at pp, crisp biting edge at ff
                        const double effHairW = (expr.bowHairWidth > 1.0e-4)
                            ? std::clamp(expr.bowHairWidth * (1.0 - 0.55 * velDelta), 0.05, 1.0)
                            : 0.0;
                        const double bOut = processBowWithExpr(activeHz, exciter.sustainEnv, force, tone, damp,
                                                               paspSymp, ex, effHairW, expr.bowScratch, expr,
                                                               bowPerformerActive && bowPerformer.soloBowed() && useDelayedVib
                                                                   ? std::exp2(delayedVibSt / 12.0) : excVibRatio);
                        updateModuleActivity(kActBow, std::abs(bOut));
                        const double bowScale = soloBow ? 0.45 + 0.675 * voiceReadout.velocity : velScale;
                        const double bScaled = bOut * (0.92 * bowScale * wBow * exEqPow);
                        paspWgSum += bScaled;
                        paspAirReedDrive += bScaled * 0.24;
                    }
                    if (isModuleActive(kActReed, wReed)) {
                        const double rOut = paspReed.process(activeHz, exciter.reedEnv, force, tone, damp,
                                                             exciter.clickEnv, exciter.lastBowDrift, exciter.lastPink,
                                                             paspSymp, ex);
                        updateModuleActivity(kActReed, std::abs(rOut));
                        const double rScaled = rOut * (0.72 * velScale * wReed * exEqPow);
                        paspWgSum += rScaled;
                        paspAirReedDrive += rScaled * 0.26;
                    }
                    if (isModuleActive(kActFlute, wBreath)) {
                        const double fOut = paspFlute.process(activeHz, exciter.sustainEnv, force, tone, damp,
                                                              exciter.clickEnv, exciter.lastBowDrift, exciter.lastPink,
                                                              paspSymp, ex);
                        updateModuleActivity(kActFlute, std::abs(fOut));
                        const double fScaled = fOut * (0.42 * velScale * wBreath * exEqPow);
                        paspWgSum += fScaled;
                        paspAirReedDrive += fScaled * 0.30;
                    }
                }

                if (std::abs(lastPaspMidGain - 1.0) > 0.005 && std::abs(paspWgSum) > 1.0e-9) {
                    paspWgSum += paspMidEq.processBandpass(paspWgSum) * paspMidEq.k * (lastPaspMidGain - 1.0);
                }

                const double wMemb = resX * resY;
                if (percCongaActive) {
                    if (wMemb > 0.25 && (ex.membraneCongaMix > 0.25 || ex.membraneDropSt > 2.30 || ex.membraneArticulation >= 0)) {
                        const auto hf = percPerformer.processHandSample(held || sustained, lastVoiceRms);
                        // Scale multi-mass contact impulse by physical strike velocity energy (normalized below
                        // loopSafeClamp ceiling at vel=0.85 so pp..ff dynamic range & 4-stroke headroom stay clean!)
                        const double vNorm = std::clamp(pitchVel / 0.85, 0.08, 1.25);
                        const double handVelScale = 0.24 * std::pow(vNorm, 1.60);
                        const double scaledF[4] = {
                            hf.zoneForce[0] * handVelScale,
                            hf.zoneForce[1] * handVelScale,
                            hf.zoneForce[2] * handVelScale,
                            hf.zoneForce[3] * handVelScale
                        };
                        resonator.setExternalHandContact(scaledF, hf.zoneDamp.data(),
                                                         hf.zoneRadius.data(), hf.zoneAngle.data(),
                                                         hf.skinCrackDrive * handVelScale);
                    } else {
                        resonator.clearExternalHandContact();
                        percCongaActive = false;
                    }
                }
                const double wgOrSurfDrive = (wStr > 0.99 && ex.resonatorTopology == 0)
                    ? (exStrike * (wPluck * exEqPow))
                    : (exStrike * (wPluck * exEqPow) + paspAirReedDrive * (1.0 - wStr) * (0.85 + 1.55 * wMemb)
                       + ((ex.resonatorTopology == 1) ? paspWgSum * 1.45 : 0.0));

                const double bowBandEnv = wBow * exciter.sustainEnv * (1.0 - wStr);
                const auto res = resonator.process(wgOrSurfDrive, cavityReturn, resX, resY, stiff, damp, coupling,
                                                   held || sustained, ex, totalPitchMult,
                                                   bowBandEnv, force, exciter.lastPink);

                const double paspMixW = (ex.resonatorTopology == 1 && ex.enableModal) ? 0.0 : (ex.enableModal ? wStr : 1.0);
                combL = res.left  + paspWgSum * paspMixW;
                combR = res.right + paspWgSum * paspMixW;

                if (exciter.steelContact != 0.0) {
                    const double brush = exciter.steelContact * wPluck * exEqPow;
                    combL += brush;
                    combR += brush;
                }
                exE  = std::max(exMeterVal, std::abs(paspWgSum) * 0.5);
                wgE  = res.wgEnergy + std::abs(paspWgSum);
                modE = res.modalEnergy;
            }

            if (!held && !sustained) {
                if (isFreeRinging) {
                    // Natural resonator ring-out on note-off (Harp, Gong, Bowl, Handpan, Sitar):
                    // Keep unity VCA so physical modal/waveguide decay finishes cleanly unless CC67 damps it!
                    const double invSr = 1.0 / std::max(sampleRate, 8000.0);
                    ringOutTotalSec += invSr;
                    if (std::max(std::abs(combL), std::abs(combR)) < 1.0e-4) {
                        ringOutSilenceSec += invSr;
                    } else {
                        ringOutSilenceSec = 0.0;
                    }
                    if (ringOutSilenceSec > 0.060 || ringOutTotalSec > 16.0) {
                        active = false;
                        ampEnv = 0.0;
                        freeRingOut = false;
                    }
                } else {
                    // True physical damper release RT60 (-60 dB time in seconds):
                    // Continuous self-oscillating waveguides (bowed strings, brass, winds, vocal) have natural
                    // acoustic body/bore inertia (~40ms natural waveguide ring-down before VCA damper ramps in)
                    // so normal 15-65ms keyboard/MIDI note transitions never suffer artificial -25 dB silent gaps!
                    const double contWgW = std::clamp(bowSusW + airSusW + fam2AirW, 0.0, 1.0);
                    const double relScale = std::clamp(ex.releaseScale, 0.10, 4.0);
                    double relRt60 = std::max(0.025, 0.35 * std::pow(relScale, 1.65) * (1.25 - 0.55 * damp));
                    if (handDamped || expr.damperActive) {
                        // Deliberate hand-damp / CC67 damper pedal
                        // A stopped cello string still speaks during the roll
                        // onto its neighbour. Keep pedal damping independent.
                        const bool rolling = bowPerformerActive && bowPerformer.soloCello && !expr.damperActive;
                        relRt60 = std::min(relRt60, rolling ? 0.33 : 0.085);
                        ampEnv = flushDenormal(ampEnv * std::exp(-6.90775528 / (relRt60 * sampleRate)));
                    } else if (contWgW > 1.0e-6) {
                        // Acoustic bore/corpus natural inertia blended continuously with standard damper decay
                        const double relSecElapsed = static_cast<double>(samplesSinceRelease) / std::max(sampleRate, 8000.0);
                        const double inertiaRamp = std::clamp((relSecElapsed - 0.022) / 0.038, 0.0, 1.0);
                        const double smoothInertia = inertiaRamp * inertiaRamp * (3.0 - 2.0 * inertiaRamp);
                        const double contRt60 = std::max(relRt60, 0.240);
                        const double contDecay = 6.90775528 * smoothInertia / (contRt60 * sampleRate);
                        const double stdDecay  = 6.90775528 / (relRt60 * sampleRate);
                        const double effDecay  = stdDecay + contWgW * (contDecay - stdDecay);
                        if (effDecay > 0.0) {
                            ampEnv = flushDenormal(ampEnv * std::exp(-effDecay));
                        }
                    } else {
                        if (relScale != cachedRelScale || damp != cachedRelDamp) {
                            cachedRelScale = relScale;
                            cachedRelDamp = damp;
                            cachedRelCoeff = std::exp(-6.90775528 / (relRt60 * sampleRate));
                        }
                        ampEnv = flushDenormal(ampEnv * cachedRelCoeff);
                    }
                    // A stopped brass column has already unloaded into the
                    // mouthpiece. Preserve the 95 ms legato window, then
                    // finish the remaining tail smoothly. The room runs
                    // downstream and continues ringing after the voice.
                    if (lowBrass && paspBrass.lowerActive && brassWeight > .995
                        && samplesSinceRelease > .096 * sampleRate) {
                        const double taper = .040 * std::clamp(relScale, .5, 2.);
                        const double u = (samplesSinceRelease / sampleRate - .096) / taper;
                        ampEnv *= std::max(0., 1. - 18. * u / (taper * sampleRate));
                    }
                    if (ampEnv < 1.0e-4) {
                        active = false;
                        ampEnv = 0.0;
                    }
                }
            } else if (ampEnv < 1.0) {
                // Smooth ~4ms recovery back to unity on legato re-capture (zero step click!)
                const double recCoeff = std::exp(-1.0 / (0.004 * sampleRate));
                ampEnv = 1.0 - (1.0 - ampEnv) * recCoeff;
                if (ampEnv > (paspBrass.lowerActive ? .999999 : .9995)) ampEnv = 1.0;
            }
            const double dirTap = exSig * std::clamp(ex.exciterDirectTap, 0.0, 1.0) * 0.35;
            const double rawExprGain = (std::abs(dynExpr - 1.0) > 1.0e-6)
                ? std::pow(std::clamp(dynExpr, 0.25, 1.32), 0.55)
                : 1.0;
            const double gainWeight = tenorVoice ? sustainedW * (1.0 - 0.34 * wConeCheck) : sustainedW;
            const double exprOutGain = (1.0 + gainWeight * (rawExprGain - 1.0)) * vibAmpShimmer;
            outL = (combL * exprOutGain + dirTap) * (smoothReadout ? voiceReadout.left : panL) * ampEnv;
            outR = (combR * exprOutGain + dirTap) * (smoothReadout ? voiceReadout.right : panR) * ampEnv;
            if (brassPlayer) {
                const double playedSec = static_cast<double>(samplesSinceStart) / sampleRate;
                const double air = trumpet
                    ? brassEmb.trumpetProjection(pitchVel, playedSec, 1.0 - swellSmoothCoeff, expr.liveExpr)
                    : brassEmb.lowBrassProjection(pitchVel, playedSec, 1.0 - swellSmoothCoeff, expr.liveExpr);
                // Plucks and bows enter the tube downstream of the tongue.
                const double gain = 1.0 + brassWeight * (air - 1.0);
                outL *= gain;
                outR *= gain;
            }
            if (bowPerformerActive && bowPerformer.soloBowed()) {
                // The physical drive has a floor for stable stick-slip. The
                // pedal can still reach silence without restarting the voice.
                const double pedal = expr.liveExpr;
                const double shape = expr.musControls ? expr.musControls->expression : 0.5;
                const double envelope = bowPerformer.soloCello
                    ? bowPerformer.celloProjection(2.4 * (1.0 - exprVibEnvCoeff), shape)
                    : bowPerformer.violinProjection(2.8 * (1.0 - exprVibEnvCoeff), shape);
                const double gain = envelope * pedal * (1.69 - 0.69 * pedal);
                outL *= gain;
                outR *= gain;
            }
        }

        if (stealTailGain > 1.0e-5) {
            outL += stealTailL * stealTailGain;
            outR += stealTailR * stealTailGain;
            stealTailGain = flushDenormal(stealTailGain * stealFadeCoeff);
        }

        lastL = outL;
        lastR = outR;
        lastVoiceRms = 0.5 * (std::abs(outL) + std::abs(outR));
        return { outL, outR, exE, wgE, modE };
    }
};

// ============================================================================
// Engine-Level Persistent Shared Physical Body (Phase 2A)
//   Survives MIDI note-off & voice stealing across all 12 voices!
//   1. Persistent Handpan Shared Nitrided-Steel Dome + Fixed Helmholtz Gu Cavity (~98 Hz):
//      Fed from every voice's paspBell.getGuExcitationTap() / getDomeExcitationTap()
//      and softly coupled back via paspBell.injectSharedShellEnergy(...) + stereo radiation.
//   2. Persistent Sitar 12-String Scale-Tuned Sympathetic Taraf Bank:
//      Fed from every voice's paspSpring.getBridgeForceTap() and coupled back via
//      paspSpring.injectTarafSymp(...) + stereo sympathetic shimmer.
//   - Strictly passive (r < 1, bounded excitation, denormal-flushed), 0 FLOPs when inactive,
//     clean state reset on active -> inactive transition, zero audio-thread allocations.
// ============================================================================
struct SharedAcousticBody {
    static constexpr int kDomeModes = 3;
    static constexpr int kTarafStrings = 12;

    static constexpr double kDomeRatios[kDomeModes] = { 1.000, 1.4983, 3.014 };
    static constexpr double kDomeT60s[kDomeModes]   = { 0.85,  0.65,   0.22  };
    static constexpr double kDomeAmps[kDomeModes]   = { 0.14,  0.11,   0.09  };

    // C Yaman, matching the factory sitar demo. Custom scales still override it.
    static constexpr double kDefaultTarafHz[kTarafStrings] = {
        130.813, 146.832, 164.814, 184.997, 195.998, 220.000,
        246.942, 261.626, 293.665, 329.628, 391.995, 523.251
    };

    double sampleRate = 48000.0;

    // 1. Handpan Fixed Gu Helmholtz Cavity (~98 Hz) + 3-mode Shared Steel Dome
    double guFreqHz = 98.0;
    double domeRootHz = 293.6648;
    double guRe = 0.0, guIm = 0.0;
    double guCRe = 1.0, guCIm = 0.0;
    double guGain = 0.0;
    double domeRe[kDomeModes]{}, domeIm[kDomeModes]{};
    double domeCRe[kDomeModes]{}, domeCIm[kDomeModes]{};
    double domeGain[kDomeModes]{};
    bool handpanWasActive = false;
    double handpanEnergy = 0.0;
    double handpanCachedDamp = -1.0;
    double handpanCachedRel = -1.0;
    bool handpanCachedDamped = false;

    // 2. Sitar 12-String Scale-Tuned Sympathetic Taraf Bank
    double tarafHz[kTarafStrings]{};
    double tarafRe[kTarafStrings]{}, tarafIm[kTarafStrings]{};
    double tarafCRe[kTarafStrings]{}, tarafCIm[kTarafStrings]{};
    double tarafGain[kTarafStrings]{};
    bool sitarWasActive = false;
    double sitarEnergy = 0.0;
    double sitarCachedDamp = -1.0;
    double sitarCachedRel = -1.0;
    bool sitarCachedDamped = false;

    // Causal 1-sample-delayed passive feedback taps back into voices
    double lastGuReturn = 0.0;
    double lastDomeReturn = 0.0;
    double lastTarafReturn = 0.0;

    struct BodyOut {
        double left = 0.0;
        double right = 0.0;
    };

    void prepare(double maxSr) noexcept {
        for (int i = 0; i < kTarafStrings; ++i) tarafHz[i] = kDefaultTarafHz[i];
        setOperatingRate(maxSr);
        reset();
    }

    void setOperatingRate(double sr) noexcept {
        sampleRate = std::max(sr, 8000.0);
        handpanCachedDamp = -1.0;
        sitarCachedDamp = -1.0;
    }

    void setHandpanTuning(double guHz, double shellRootHz) noexcept {
        guFreqHz = std::clamp(guHz, 65.0, 145.0);
        domeRootHz = std::clamp(shellRootHz, 180.0, 480.0);
        handpanCachedDamp = -1.0;
    }

    void setTarafScaleHz(const double* freqs, int count) noexcept {
        if (freqs == nullptr || count <= 0) {
            for (int i = 0; i < kTarafStrings; ++i) tarafHz[i] = kDefaultTarafHz[i];
        } else {
            for (int i = 0; i < kTarafStrings; ++i) {
                const double f = (i < count) ? freqs[i] : kDefaultTarafHz[i];
                tarafHz[i] = std::clamp(f, 55.0, 4000.0);
            }
        }
        sitarCachedDamp = -1.0;
    }

    void clearHandpanState() noexcept {
        guRe = guIm = 0.0;
        for (int j = 0; j < kDomeModes; ++j) domeRe[j] = domeIm[j] = 0.0;
        handpanEnergy = 0.0;
        lastGuReturn = 0.0;
        lastDomeReturn = 0.0;
        handpanWasActive = false;
    }

    void clearSitarState() noexcept {
        for (int i = 0; i < kTarafStrings; ++i) tarafRe[i] = tarafIm[i] = 0.0;
        sitarEnergy = 0.0;
        lastTarafReturn = 0.0;
        sitarWasActive = false;
    }

    void reset() noexcept {
        clearHandpanState();
        clearSitarState();
        handpanCachedDamp = -1.0;
        handpanCachedRel = -1.0;
        handpanCachedDamped = false;
        sitarCachedDamp = -1.0;
        sitarCachedRel = -1.0;
        sitarCachedDamped = false;
    }

    [[nodiscard]] inline BodyOut process(bool handpanMode, double guExcite, double domeExcite,
                                         bool sitarMode, double bridgeExcite,
                                         double damping, double releaseScale, bool damped) noexcept {
        BodyOut out{};
        const double sr = sampleRate;
        const double nyqLim = 0.43 * sr;
        const double relS = std::clamp(releaseScale, 0.35, 2.5);

        // --- 1. Persistent Handpan Fixed Helmholtz Gu Cavity + Shared Steel Dome ---
        // Unity-peak-bounded complex resonators: g = gainPeak * (1 - r) -> |H(w0)| == gainPeak across ALL SRs,
        // guaranteeing strictly contractive passive round-trip loop gain (<= 1.45 * 0.35 * 0.10 = 0.051 << 1.0)!
        // 0 FLOPs during silence even on Handpan patches (gated on nonzero input OR residual energy > 1e-12).
        const bool hasHandpanIn = handpanMode && (std::abs(guExcite) > 1.0e-9 || std::abs(domeExcite) > 1.0e-9);
        const bool runHandpan = hasHandpanIn || (handpanEnergy > 1.0e-12);
        if (!runHandpan) {
            if (handpanWasActive) clearHandpanState();
        } else {
            handpanWasActive = true;
            if (damping != handpanCachedDamp || relS != handpanCachedRel || damped != handpanCachedDamped) {
                handpanCachedDamp = damping;
                handpanCachedRel = relS;
                handpanCachedDamped = damped;
                const double dampMul = damped ? 0.14 : 1.0;
                const double fGu = std::clamp(guFreqHz, 65.0, std::min(145.0, nyqLim));
                const double guT60 = std::max(0.025, std::clamp((0.52 - 0.22 * damping) * relS, 0.14, 1.15) * dampMul);
                const double rGu = std::exp(-6.907755278982137 / (guT60 * sr));
                const double wGu = kTwoPi * fGu / sr;
                guCRe = rGu * std::cos(wGu);
                guCIm = rGu * std::sin(wGu);
                guGain = 1.45 * (1.0 - rGu);

                for (int j = 0; j < kDomeModes; ++j) {
                    const double fD = domeRootHz * kDomeRatios[j];
                    if (fD > nyqLim || fD < 40.0) {
                        domeCRe[j] = domeCIm[j] = domeGain[j] = 0.0;
                        domeRe[j] = domeIm[j] = 0.0;
                        continue;
                    }
                    const double dT60 = std::max(0.03, kDomeT60s[j] * (1.25 - 0.58 * damping) * std::clamp(relS, 0.5, 1.8) * dampMul);
                    const double rD = std::exp(-6.907755278982137 / (dT60 * sr));
                    const double wD = kTwoPi * fD / sr;
                    domeCRe[j] = rD * std::cos(wD);
                    domeCIm[j] = rD * std::sin(wD);
                    domeGain[j] = kDomeAmps[j] * 2.2 * (1.0 - rD);
                }
            }

            const double guIn   = hasHandpanIn ? std::tanh(guExcite * 0.75) : 0.0;
            const double domeIn = hasHandpanIn ? std::tanh(domeExcite * 0.75) : 0.0;

            const double nGuRe = flushDenormal(guRe * guCRe - guIm * guCIm + guIn * guGain);
            const double nGuIm = flushDenormal(guRe * guCIm + guIm * guCRe);
            guRe = nGuRe;
            guIm = nGuIm;
            double eH = nGuRe * nGuRe + nGuIm * nGuIm;

            double dL = 0.0, dR = 0.0, dSum = 0.0;
            for (int j = 0; j < kDomeModes; ++j) {
                const double nDRe = flushDenormal(domeRe[j] * domeCRe[j] - domeIm[j] * domeCIm[j] + domeIn * domeGain[j]);
                const double nDIm = flushDenormal(domeRe[j] * domeCIm[j] + domeIm[j] * domeCRe[j]);
                domeRe[j] = nDRe;
                domeIm[j] = nDIm;
                eH += nDRe * nDRe + nDIm * nDIm;
                dSum += nDRe;
                const double pan = (j == 1) ? 0.24 : -0.18;
                dL += nDRe * (1.0 - pan);
                dR += nDRe * (1.0 + pan);
            }
            handpanEnergy = eH;
            // Strictly contractive passive coupling return (peak round-trip loop gain <= 0.051 << 1.0)
            lastGuReturn   = std::clamp(nGuRe * 0.10, -0.5, 0.5);
            lastDomeReturn = std::clamp(dSum  * 0.10, -0.5, 0.5);
            out.left  += nGuRe * 0.22 + dL * 0.28;
            out.right += nGuRe * 0.24 + dR * 0.28;
        }

        // --- 2. Persistent Sitar 12-String Scale-Tuned Sympathetic Taraf Bank ---
        const bool hasSitarIn = sitarMode && (std::abs(bridgeExcite) > 1.0e-9);
        const bool runSitar = hasSitarIn || (sitarEnergy > 1.0e-12);
        if (!runSitar) {
            if (sitarWasActive) clearSitarState();
        } else {
            sitarWasActive = true;
            if (damping != sitarCachedDamp || relS != sitarCachedRel || damped != sitarCachedDamped) {
                sitarCachedDamp = damping;
                sitarCachedRel = relS;
                sitarCachedDamped = damped;
                const double dampMul = damped ? 0.12 : 1.0;
                const double baseT60 = std::max(0.04, std::clamp((2.6 - 1.5 * damping) * std::clamp(relS, 0.5, 1.8), 0.25, 3.6) * dampMul);
                for (int i = 0; i < kTarafStrings; ++i) {
                    const double fT = tarafHz[i];
                    if (fT > nyqLim || fT < 50.0) {
                        tarafCRe[i] = tarafCIm[i] = tarafGain[i] = 0.0;
                        tarafRe[i] = tarafIm[i] = 0.0;
                        continue;
                    }
                    const double mT60 = std::max(0.05, baseT60 / std::pow(std::max(1.0, fT / 146.832), 0.28));
                    const double rT = std::exp(-6.907755278982137 / (mT60 * sr));
                    const double wT = kTwoPi * fT / sr;
                    tarafCRe[i] = rT * std::cos(wT);
                    tarafCIm[i] = rT * std::sin(wT);
                    tarafGain[i] = ((i % 3 == 0) ? 0.42 : 0.30) * (1.0 - rT);
                }
            }

            const double bIn = hasSitarIn ? std::tanh(bridgeExcite * 0.85) : 0.0;
            double tL = 0.0, tR = 0.0, tSum = 0.0, eS = 0.0;
            for (int i = 0; i < kTarafStrings; ++i) {
                const double nRe = flushDenormal(tarafRe[i] * tarafCRe[i] - tarafIm[i] * tarafCIm[i] + bIn * tarafGain[i]);
                const double nIm = flushDenormal(tarafRe[i] * tarafCIm[i] + tarafIm[i] * tarafCRe[i]);
                tarafRe[i] = nRe;
                tarafIm[i] = nIm;
                eS += nRe * nRe + nIm * nIm;
                tSum += nRe;
                const double pan = ((i & 1) == 0) ? -0.32 : 0.32;
                tL += nRe * (1.0 - pan);
                tR += nRe * (1.0 + pan);
            }
            sitarEnergy = eS;
            lastTarafReturn = std::clamp(tSum * 0.14, -0.5, 0.5);
            out.left  += tL * 0.92;
            out.right += tR * 0.92;
        }

        return out;
    }
};

struct ChimeraEngine {
    static constexpr int kMaxVoices = 12;
    static constexpr int kMaxOversampling = 4;

    double hostSampleRate = 48000.0;
    double internalSampleRate = 96000.0;
    int activeOsFactor = 2;

    std::array<ChimeraVoice, kMaxVoices> voices{};
    SharedAcousticBody sharedBody;
    GrandPiano piano;
    ModOutputs pianoMod{};
    double pedalDepth = 0;
    bool sostenutoDown = false;
    unsigned pianoButtons = 0;
    double scorePedalDepth = 0;
    bool scoreSostenuto = false, scoreSoft = false;
    double lastBankL = 0, lastBankR = 0, bankTailL = 0, bankTailR = 0;
    Cavity3D cavity;
    ModMatrix modMatrix;
    // Chimera v2 Engine-Level Performance Core & 6-String Persistent Pluck Performer
    chimera::perf::PerformanceEngine perfEngine;
    chimera::perf::PluckPerformer pluckPerformer;
    chimera::perf::MusicianControls activeControls{};
    chimera::perf::PerformerIdentity activeIdentity = chimera::perf::PerformerIdentity::ClassicalSoloist();
    int cachedPerfProfile = -1;
    int cachedMicPos = -1;
    double cachedMicPersp = -2.0;
    int cachedPluckGuitarType = -1; // 0 = Nylon, 1 = Steel
    bool pluckPerformerActive = false;
    std::array<uint64_t, 6> guitarStringVoiceAge{};
    std::array<uint8_t, 6> guitarStringSource{};

    [[nodiscard]] static inline double finiteClamp(double x, double lo, double hi, double fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    [[nodiscard]] static inline float finiteClampF(float x, float lo, float hi, float fallback) noexcept {
        return std::isfinite(x) ? std::clamp(x, lo, hi) : fallback;
    }

    static inline void sanitizeEngineParams(EngineParams& p) noexcept {
        p.exciterX           = finiteClamp(p.exciterX,           0.0, 1.0, 0.25);
        p.exciterY           = finiteClamp(p.exciterY,           0.0, 1.0, 0.25);
        p.exciterForce       = finiteClamp(p.exciterForce,       0.0, 1.0, 0.65);
        p.exciterTone        = finiteClamp(p.exciterTone,        0.0, 1.0, 0.60);
        p.resonatorX         = finiteClamp(p.resonatorX,         0.0, 1.0, 0.30);
        p.resonatorY         = finiteClamp(p.resonatorY,         0.0, 1.0, 0.20);
        p.resonatorStiffness = finiteClamp(p.resonatorStiffness, 0.0, 1.0, 0.25);
        p.resonatorDamping   = finiteClamp(p.resonatorDamping,   0.0, 1.0, 0.35);
        p.couplingBridge     = finiteClamp(p.couplingBridge,     0.0, 1.0, 0.45);
        p.cavitySize         = finiteClamp(p.cavitySize,         0.0, 1.0, 0.50);
        p.cavityWidth        = finiteClamp(p.cavityWidth,        0.0, 1.0, 0.60);
        p.cavityHeight       = finiteClamp(p.cavityHeight,       0.0, 1.0, 0.45);
        p.cavityDepth        = finiteClamp(p.cavityDepth,        0.0, 1.0, 0.55);
        p.wallMaterial       = finiteClamp(p.wallMaterial,       0.0, 1.0, 0.35);
        p.cavityFeedback     = finiteClamp(p.cavityFeedback,     0.0, 1.0, 0.55);
        p.stereoWidth        = finiteClamp(p.stereoWidth,        0.0, 1.0, 0.75);
        p.micX               = finiteClamp(p.micX,               0.0, 1.0, 0.65);
        p.micY               = finiteClamp(p.micY,               0.0, 1.0, 0.35);
        p.outputGainDb       = finiteClamp(p.outputGainDb,     -48.0, 24.0, 0.0);
        p.bodyIrId           = std::clamp(p.bodyIrId, 0, kBodyIrCount - 1);
        p.bodyIrMix          = finiteClampF(p.bodyIrMix,         0.0f, 1.0f, 0.0f);
        p.vibDelayMs         = finiteClampF(p.vibDelayMs,        0.0f, 500.0f, 0.0f);
        p.exprSwell          = finiteClampF(p.exprSwell,         0.0f, 1.0f, 0.0f);
        p.bowHairWidth       = finiteClampF(p.bowHairWidth,      0.0f, 1.0f, 0.0f);
        p.bowScratch         = finiteClampF(p.bowScratch,        0.0f, 1.0f, 0.0f);
        for (auto& m : p.mods) {
            m.dest   = std::clamp(m.dest, 0, static_cast<int>(ModDest::Count) - 1);
            m.amount = finiteClamp(m.amount, -1.0, 1.0, 0.0);
            m.paramA = finiteClamp(m.paramA,  0.0, 1.0, 0.25);
            m.paramB = finiteClamp(m.paramB,  0.0, 4.0, 0.0);
        }
        auto& ex = p.expert;
        ex.resonatorFamily      = std::clamp(ex.resonatorFamily,   0, 3);
        ex.resonatorTopology    = std::clamp(ex.resonatorTopology, 0, 2);
        ex.bodyTopology         = std::clamp(ex.bodyTopology,      0, 2);
        ex.sympSource           = std::clamp(ex.sympSource,        0, 2);
        ex.followerSource       = std::clamp(ex.followerSource,    0, 2);
        ex.exciterDirectTap     = finiteClamp(ex.exciterDirectTap, 0.0, 1.0, 0.0);
        ex.bowVelFeedback       = finiteClamp(ex.bowVelFeedback,   0.0, 1.0, 0.18);

        ex.pickSnapScale        = finiteClamp(ex.pickSnapScale,    0.0, 2.5, 1.0);
        ex.pluckPos             = finiteClamp(ex.pluckPos,         0.05, 0.50, 0.22);
        ex.pluckCombDepth       = finiteClamp(ex.pluckCombDepth,   0.0, 0.95, 0.45);
        ex.pickDir              = finiteClamp(ex.pickDir,         -1.0, 1.0, 0.0);
        ex.commutedBodyMix      = finiteClamp(ex.commutedBodyMix,  0.0, 1.0, 0.22);
        ex.strPolDetuneCt       = finiteClamp(ex.strPolDetuneCt,   0.0, 25.0, 1.6);
        ex.strPolCoupling       = finiteClamp(ex.strPolCoupling,   0.0, 0.50, 0.10);
        ex.strPolDampRatio      = finiteClamp(ex.strPolDampRatio,  0.20, 1.5, 0.68);

        ex.bowPosBeta           = finiteClamp(ex.bowPosBeta,       0.055, 0.44, 0.127);
        ex.bowSlope             = finiteClamp(ex.bowSlope,         1.0, 16.0, 5.2);
        ex.bowOffset            = finiteClamp(ex.bowOffset,       -0.40, 0.40, 0.0);
        ex.bowRosinScale        = finiteClamp(ex.bowRosinScale,    0.0, 2.5, 1.0);
        ex.bowHpfRatio          = finiteClamp(ex.bowHpfRatio,      0.40, 4.0, 1.15);

        ex.reedBoreType         = std::clamp(ex.reedBoreType,      0, 1);
        ex.reedStiffness        = finiteClamp(ex.reedStiffness,   -1.50, -0.10, -0.44);
        ex.reedAperture         = finiteClamp(ex.reedAperture,     0.15, 1.10, 0.72);
        ex.reedNoise            = finiteClamp(ex.reedNoise,        0.0, 0.55, 0.08);
        ex.grainRateScale       = finiteClamp(ex.grainRateScale,   0.25, 3.0, 1.0);

        ex.fluteJetRatio        = finiteClamp(ex.fluteJetRatio,    0.10, 0.80, 0.48);
        ex.fluteJetNoise        = finiteClamp(ex.fluteJetNoise,    0.0, 0.65, 0.14);
        ex.fluteJetFb           = finiteClamp(ex.fluteJetFb,       0.10, 0.95, 0.52);
        ex.fluteEndRefl         = finiteClamp(ex.fluteEndRefl,     0.20, 0.96, 0.56);
        ex.fluteEmbAngle        = finiteClamp(ex.fluteEmbAngle,   -1.0, 1.0, 0.0);
        ex.fluteMuraiki         = finiteClamp(ex.fluteMuraiki,     0.0, 1.0, 0.0);

        ex.brassLipTension      = finiteClamp(ex.brassLipTension,  0.50, 4.0, 1.02);
        ex.brassBellFlare       = finiteClamp(ex.brassBellFlare,   0.0, 1.0, 0.55);
        ex.brassShock           = finiteClamp(ex.brassShock,       0.0, 1.0, 0.45);
        ex.brassMute            = std::clamp(ex.brassMute,         0, 3);
        ex.boreTonehole         = finiteClamp(ex.boreTonehole,     0.0, 1.0, 0.35);

        ex.vocalVowel           = finiteClamp(ex.vocalVowel,       0.0, 1.0, 0.0);
        ex.vocalNasal           = finiteClamp(ex.vocalNasal,       0.0, 1.0, 0.0);
        ex.shellShape           = finiteClamp(ex.shellShape,       0.0, 1.0, 0.50);
        ex.vesselPort           = finiteClamp(ex.vesselPort,       0.0, 1.0, 0.45);
        ex.springDisp           = finiteClamp(ex.springDisp,       0.0, 1.0, 0.45);

        ex.vibRateHz            = finiteClamp(ex.vibRateHz,        0.2, 20.0, 5.4);
        ex.vibDepthCents        = finiteClamp(ex.vibDepthCents,    0.0, 120.0, 6.57);
        ex.velToTone            = finiteClamp(ex.velToTone,        0.0, 1.0, 0.30);
        ex.exEnvAttackMs        = finiteClamp(ex.exEnvAttackMs,    0.5, 3000.0, 140.0);
        ex.exEnvDecayMs         = finiteClamp(ex.exEnvDecayMs,     1.0, 6000.0, 6.0);
        ex.exEnvSustain         = finiteClamp(ex.exEnvSustain,     0.0, 1.0, 1.0);
        ex.exEnvReleaseMs       = finiteClamp(ex.exEnvReleaseMs,   5.0, 6000.0, 95.0);
        ex.exHpfHz              = finiteClamp(ex.exHpfHz,         10.0, 2000.0, 20.0);
        ex.exEqMidHz            = finiteClamp(ex.exEqMidHz,      100.0, 12000.0, 1200.0);
        ex.exEqMidDb            = finiteClamp(ex.exEqMidDb,      -18.0, 18.0, 0.0);

        ex.radiationTilt        = finiteClamp(ex.radiationTilt,    0.0, 1.5, 0.58);
        ex.modalDecaySlope      = finiteClamp(ex.modalDecaySlope,  0.0, 3.0, 1.0);
        ex.pickupPosL           = finiteClamp(ex.pickupPosL,       0.02, 0.49, 0.19);
        ex.pickupPosR           = finiteClamp(ex.pickupPosR,       0.02, 0.49, 0.29);
        ex.bridgeHpfHz          = finiteClamp(ex.bridgeHpfHz,     20.0, 1200.0, 150.0);
        ex.pickupDriveScale     = finiteClamp(ex.pickupDriveScale, 0.0, 3.0, 1.0);
        ex.membraneDropSt       = finiteClamp(ex.membraneDropSt,   0.0, 12.0, 2.11);
        ex.membDropDecayMs      = finiteClamp(ex.membDropDecayMs,  5.0, 500.0, 36.0);
        ex.modalSpread          = finiteClamp(ex.modalSpread,      0.0, 1.0, 0.24);
        ex.barMetalMix          = (!std::isfinite(ex.barMetalMix) || ex.barMetalMix < 0.0) ? -1.0 : std::clamp(ex.barMetalMix, 0.0, 1.0);
        ex.plateShimmerAmt      = finiteClamp(ex.plateShimmerAmt,  0.0, 3.0, 1.0);
        ex.plateDispStages      = std::clamp(ex.plateDispStages,   1, 4);
        ex.resEqMidHz           = finiteClamp(ex.resEqMidHz,     100.0, 12000.0, 1400.0);
        ex.resEqMidDb           = finiteClamp(ex.resEqMidDb,     -18.0, 18.0, 0.0);

        ex.sympHpfHz            = finiteClamp(ex.sympHpfHz,       40.0, 4000.0, 380.0);
        ex.sympDriveScale       = finiteClamp(ex.sympDriveScale,   0.0, 2.5, 1.0);
        ex.releaseScale         = finiteClamp(ex.releaseScale,     0.10, 4.0, 1.0);
        ex.keyPanWidth          = finiteClamp(ex.keyPanWidth,      0.0, 1.0, 0.28);
        ex.pitchBendRange       = finiteClamp(ex.pitchBendRange,   1.0, 24.0, 2.0);
        ex.tuningCents          = finiteClamp(ex.tuningCents,   -100.0, 100.0, 0.0);
        ex.humanize             = finiteClamp(ex.humanize,         0.0, 1.0, 0.0);

        ex.pitchEnvStartSt      = finiteClamp(ex.pitchEnvStartSt, -24.0, 24.0, 0.0);
        ex.pitchEnvDecayMs      = finiteClamp(ex.pitchEnvDecayMs,   2.0, 4000.0, 35.0);
        ex.pitchEnvCurve        = finiteClamp(ex.pitchEnvCurve,    -1.0, 1.0, -0.45);
        ex.pitchEnvRelSt        = finiteClamp(ex.pitchEnvRelSt,   -12.0, 12.0, 0.0);
        ex.pitchEnvVel          = finiteClamp(ex.pitchEnvVel,       0.0, 1.0, 0.50);
        ex.glideTimeMs          = finiteClamp(ex.glideTimeMs,       0.0, 800.0, 0.0);

        ex.bodyModeQScale       = finiteClamp(ex.bodyModeQScale,    0.2, 4.0, 1.0);
        ex.bodyModeGain         = finiteClamp(ex.bodyModeGain,      0.0, 2.5, 1.0);
        ex.vocalFormantQ        = finiteClamp(ex.vocalFormantQ,     1.5, 18.0, 6.0);
        ex.vocalShift           = finiteClamp(ex.vocalShift,        0.50, 2.0, 1.0);
        ex.directHpfHz          = finiteClamp(ex.directHpfHz,      15.0, 600.0, 72.0);
        ex.directMicMix         = finiteClamp(ex.directMicMix,      0.0, 1.5, 1.0);
        ex.erMix                = finiteClamp(ex.erMix,             0.0, 1.5, 0.55);

        ex.magneticPickupMode   = std::clamp(ex.magneticPickupMode,  -1, 1);
        ex.barGeometryMode      = std::clamp(ex.barGeometryMode,     -1, 2);
        ex.membraneArticulation = std::clamp(ex.membraneArticulation, -1, 3);
        ex.membraneCongaMix     = (!std::isfinite(ex.membraneCongaMix) || ex.membraneCongaMix < 0.0)
            ? -1.0 : std::clamp(ex.membraneCongaMix, 0.0, 1.0);

        ex.eqScoopHz            = finiteClamp(ex.eqScoopHz,        80.0, 1500.0, 280.0);
        ex.eqScoopDepth         = finiteClamp(ex.eqScoopDepth,      0.0, 0.95, 0.32);
        ex.eqAirHz              = finiteClamp(ex.eqAirHz,        1200.0, 14000.0, 3800.0);
        ex.eqAirBoost           = finiteClamp(ex.eqAirBoost,        0.0, 1.5, 0.24);
        ex.ceilingThresh        = finiteClamp(ex.ceilingThresh,     0.25, 8.0, 3.9810717055349722);

        ex.performerProfile     = std::clamp(ex.performerProfile,   0, chimera::perf::kPerformerProfileCount - 1);
        ex.micPosition          = std::clamp(ex.micPosition,        0, 4);
        auto sanitizeMacro = [](double v) noexcept {
            return (!std::isfinite(v) || v < 0.0) ? -1.0 : std::clamp(v, 0.0, 1.0);
        };
        ex.perfEffort           = sanitizeMacro(ex.perfEffort);
        ex.perfTouch            = sanitizeMacro(ex.perfTouch);
        ex.perfPosition         = sanitizeMacro(ex.perfPosition);
        ex.perfMovement         = sanitizeMacro(ex.perfMovement);
        ex.perfExpression       = sanitizeMacro(ex.perfExpression);
        ex.perfPrecision        = sanitizeMacro(ex.perfPrecision);
        ex.perfResonance        = sanitizeMacro(ex.perfResonance);
        ex.perfPerspective      = sanitizeMacro(ex.perfPerspective);

        auto& fx = p.masterFx;
        fx.ottDepth             = finiteClampF(fx.ottDepth,     0.0f, 1.0f, 0.35f);
        fx.ottTime              = finiteClampF(fx.ottTime,      0.1f, 4.0f, 1.0f);
        fx.ottUp                = finiteClampF(fx.ottUp,        0.0f, 2.0f, 1.0f);
        fx.ottDown              = finiteClampF(fx.ottDown,      0.0f, 2.0f, 1.0f);
        fx.compThresh           = finiteClampF(fx.compThresh, -40.0f, 0.0f, -16.0f);
        fx.compAttack           = finiteClampF(fx.compAttack,   0.0002f, 0.100f, 0.003f);
        fx.compRelease          = finiteClampF(fx.compRelease,  0.015f, 2.0f, 0.25f);
        fx.compRatio            = finiteClampF(fx.compRatio,    1.0f, 20.0f, 4.0f);
        fx.chorusRate           = finiteClampF(fx.chorusRate,   0.05f, 6.0f, 0.6f);
        fx.chorusDepth          = finiteClampF(fx.chorusDepth,  0.0f, 1.0f, 0.5f);
        fx.chorusMix            = finiteClampF(fx.chorusMix,    0.0f, 1.0f, 0.45f);
        fx.echoMode             = std::clamp(fx.echoMode,       0, 1);
        fx.echoTime             = finiteClampF(fx.echoTime,     0.02f, 1.5f, 0.28f);
        fx.echoFb               = finiteClampF(fx.echoFb,       0.0f, 0.92f, 0.45f);
        fx.echoMix              = finiteClampF(fx.echoMix,      0.0f, 1.0f, 0.32f);
        fx.echoTone             = finiteClampF(fx.echoTone,   400.0f, 12000.0f, 4500.0f);
        fx.echoSat              = finiteClampF(fx.echoSat,      0.0f, 1.0f, 0.28f);
        fx.echoWow              = finiteClampF(fx.echoWow,      0.0f, 1.0f, 0.22f);
        fx.echoFlutter          = finiteClampF(fx.echoFlutter,  0.0f, 1.0f, 0.15f);
        fx.echoWidth            = finiteClampF(fx.echoWidth,    0.0f, 1.0f, 1.0f);
        fx.reverbType           = std::clamp(fx.reverbType,     0, 1);
        fx.reverbSize           = finiteClampF(fx.reverbSize,   0.0f, 1.0f, 0.72f);
        fx.reverbDamp           = finiteClampF(fx.reverbDamp,   0.0f, 1.0f, 0.42f);
        fx.reverbMix            = finiteClampF(fx.reverbMix,    0.0f, 1.0f, 0.30f);
    }

    static inline void ensureSmootherFinite(OnePoleSmoother& sm, double fallback) noexcept {
        if (!std::isfinite(sm.current) || !std::isfinite(sm.target)) {
            sm.snap(fallback);
        }
    }

    inline void releaseGuitarStringsForVoice(int voiceSlot, uint64_t expectedAge, uint8_t expectedSource,
                                             bool hardMute) noexcept {
        if (!pluckPerformerActive) return;
        for (int s = 0; s < 6; ++s) {
            const size_t si = static_cast<size_t>(s);
            auto& str = pluckPerformer.strings[si];
            if (str.assignedVoice == voiceSlot
                && guitarStringVoiceAge[si] == expectedAge
                && guitarStringSource[si] == expectedSource) {
                if (hardMute) {
                    pluckPerformer.muteString(s);
                    guitarStringVoiceAge[si] = 0ULL;
                    guitarStringSource[si] = 0u;
                } else if (str.fretPosition > 0 || cachedPluckGuitarType == 1) {
                    str.fingerPressure = 0.0;
                }
            }
        }
    }

    inline void clearGuitarStringOwnership() noexcept {
        guitarStringVoiceAge.fill(0ULL);
        guitarStringSource.fill(0u);
    }

    inline void invalidateGuitarStringsForVoice(int voiceSlot, uint64_t expectedAge) noexcept {
        if (!pluckPerformerActive) return;
        for (int s = 0; s < 6; ++s) {
            const size_t si = static_cast<size_t>(s);
            if (pluckPerformer.strings[si].assignedVoice == voiceSlot
                && guitarStringVoiceAge[si] == expectedAge) {
                pluckPerformer.strings[si].assignedVoice = -1;
                guitarStringVoiceAge[si] = 0ULL;
                guitarStringSource[si] = 0u;
            }
        }
    }
    StereoDecimator4x decimator;
    ZdfSvf sympHpFilter;
    int sympHpCountdown = 0;
    double cachedSympHpHz = -1.0;
    DcBlocker outDcL;
    DcBlocker outDcR;
    BodyIrConvolver bodyIr;
    MasterFxChain masterFx;

    OnePoleSmoother smExX, smExY, smForce, smTone;
    OnePoleSmoother smResX, smResY, smStiff, smDamp;
    OnePoleSmoother smCoupling, smOutGain, smSustainSympLift, smLiveExpr, smScoreExpr;

    EngineParams params{};
    double lastCavityReturn = 0.0;
    double lastVoiceEnergy = 0.0;
    double lastCavityOutEnergy = 0.0;
    double lastExciterEnergy = 0.0;
    double lastTuningCents = 0.0;
    int lastMidiNote = -1;
    double lastNoteHz = 220.0;
    bool hasPrevNote = false;
    double pitchBendSemitones = 0.0;
    TenorControls tenorTarget{}, tenorLive{};
    double tenorAlpha = 0.0;
    double midiExprCc11 = 1.0, scoreExprCc11 = 1.0;
    double brassWind = 1.0, brassVibrato = 1.0;
    double scoreWind = 1.0, scoreVibrato = 1.0;
    double midiAftertouch = 0.0;
    bool sustainPedalDown = false;
    bool bowLiftPending = false;
    bool damperPedalDown = false; // CC67 / deliberate harpist hand-damp / guitar palm mute
    uint64_t ageCounter = 0;
    uint64_t samplesSinceLastNoteOff = (UINT64_MAX / 4);
    uint64_t engineSampleClock = 0;
    // In seconds so live oversampling changes preserve the phrase tempo.
    std::array<double, 2> brassLastOnset{-1., -1.};
    XorShift64 noteRng;

    TelemetryRing* telemetry = nullptr;
    uint32_t telemetryDecim = 0;

    void publishBrass() const noexcept {
        const ChimeraVoice* lead = nullptr;
        for (const auto& voice : voices) {
            if (voice.active && (voice.held || voice.sustained) && voice.brassEmbActive
                && voice.brassEmb.usesAirControls()
                && (!lead || voice.age > lead->age))
                lead = &voice;
        }
        uint32_t value = 0;
        if (lead) {
            const auto& player = lead->brassEmb;
            const double level = player.state.mouthpiecePressure * player.expression * player.wind;
            value = static_cast<uint32_t>(lead->midiNote + 1)
                  | (static_cast<uint32_t>(255.0 * std::clamp(level, 0.0, 1.0) + 0.5) << 8);
            if (player.instrumentType == chimera::perf::BrassInstrumentType::Trombone) {
                using Chart = chimera::perf::LowBrassFingering;
                const int target = Chart::slide(lead->midiNote);
                double position = target;
                if (player.state.lastTransition == chimera::perf::BrassTransitionType::SlideLegato
                    && player.currentMidi != player.previousMidi) {
                    const int start = Chart::slide(static_cast<int>(std::lround(player.previousMidi)));
                    const double progress = (player.boreSemiMotor.motor.position - player.previousMidi)
                                          / (player.currentMidi - player.previousMidi);
                    position = start + (target - start) * std::clamp(progress, 0.0, 1.0);
                }
                value |= static_cast<uint32_t>(position * 256.0 + 0.5) << 16;
            }
        }
        telemetry->brass.store(value, std::memory_order_relaxed);
    }

    void publishBow() const noexcept {
        auto& dst = telemetry->bow;
        const ChimeraVoice* anchor = nullptr;
        std::array<int, 4> stops{-1, -1, -1, -1};
        double weight = 0.0, course = 0.0, pressure = 0.0;
        for (const auto& voice : voices) {
            const auto& player = voice.bowPerformer;
            if (!voice.active || !(voice.held || voice.sustained)
                || !voice.bowPerformerActive || !player.soloBowed()) continue;
            // The held string carries a continuous draw under a moving
            // finger. Let the same weights that roll a chord tilt the bow.
            if (!anchor || voice.age < anchor->age) anchor = &voice;
            const auto i = static_cast<size_t>(player.activeString);
            stops[i] = std::max(0, voice.midiNote - player.strings[i].openMidi);
            const double w = player.chordWeight(player.noteElapsedSec);
            weight += w * w;
            course += w * w * player.activeString;
            pressure += w * w * voice.paspBow.telemetry().normalForceN * std::clamp(4.0 * player.expression, 0.0, 1.0);
        }
        if (!anchor || weight <= 0.0) {
            dst.course.store(-1.f, std::memory_order_relaxed);
            return;
        }
        const auto& player = anchor->bowPerformer;
        const auto& bow = player.bow;
        dst.travel.store(static_cast<float>(bow.positionM / bow.lengthM), std::memory_order_relaxed);
        dst.speed.store(static_cast<float>(bow.velocityMps), std::memory_order_relaxed);
        dst.force.store(static_cast<float>(pressure / weight), std::memory_order_relaxed);
        dst.beta.store(static_cast<float>(anchor->paspBow.cBeta), std::memory_order_relaxed);
        for (size_t i = 0; i < stops.size(); ++i) dst.stops[i].store(stops[i], std::memory_order_relaxed);
        dst.course.store(static_cast<float>(course / weight), std::memory_order_release);
    }

    void clearPianoState(bool resetPedals) noexcept {
        piano.reset();
        pianoMod = {};
        if (resetPedals) {
            scorePedalDepth = pedalDepth = 0;
            scoreSostenuto = scoreSoft = false;
            sostenutoDown = sustainPedalDown = damperPedalDown = false;
            lastBankL = lastBankR = bankTailL = bankTailR = 0;
        }
        pianoButtons = 0;
        piano.setSostenuto(sostenutoDown, scoreSostenuto);
        if (!telemetry) return;
        for (size_t i = 0; i < 2; ++i) {
            telemetry->pianoHeld[i].store(0, std::memory_order_relaxed);
            telemetry->pianoStruck[i].store(0, std::memory_order_relaxed);
            telemetry->pianoCaptured[i].store(0, std::memory_order_relaxed);
        }
        telemetry->pianoPedals.store(0, std::memory_order_relaxed);
        telemetry->pianoLatched.store(0, std::memory_order_relaxed);
        telemetry->pianoPedalDepth.store(0, std::memory_order_relaxed);
    }

    void prepare(double newHostSampleRate) {
        sanitizeEngineParams(params);
        hostSampleRate = finiteClamp(newHostSampleRate, 8000.0, 384000.0, 48000.0);
        if (telemetry != nullptr) {
            telemetry->sampleRateHz.store(static_cast<float>(hostSampleRate), std::memory_order_relaxed);
        }
        // Pre-allocate delay lines ONCE for up to 4x oversampling (capped at 384 kHz for 192 kHz hosts)
        const double maxInternalSr = std::min(hostSampleRate * static_cast<double>(kMaxOversampling), 384000.0);
        noteRng.seed(0xC41E9A7755AA1101ULL);
        for (int i = 0; i < kMaxVoices; ++i) {
            voices[static_cast<size_t>(i)].prepare(maxInternalSr, 0xA5A50000ULL + static_cast<uint64_t>(i) * 7919ULL);
        }
        piano.prepare(maxInternalSr);
        sharedBody.prepare(maxInternalSr);
        cavity.prepare(maxInternalSr);
        // PerformanceEngine runs at hostSampleRate (1x control-rate) so live 1x/2x/4x OS switches never reset motors!
        perfEngine.prepare(hostSampleRate, 1000.0);
        pluckPerformer.prepare(maxInternalSr, 0x51607A120064ULL);
        engineSampleClock = 0;
        brassLastOnset.fill(-1.);
        cachedPerfProfile = -1;
        cachedMicPos = -1;
        cachedMicPersp = -2.0;
        cachedPluckGuitarType = -1;
        pluckPerformerActive = false;
        clearGuitarStringOwnership();
        clearPianoState(true);
        bowLiftPending = false;
        if (telemetry) {
            telemetry->bow.course.store(-1.f, std::memory_order_relaxed);
            telemetry->brass.store(0, std::memory_order_relaxed);
        }
        modMatrix.prepare(maxInternalSr);
        sympHpFilter.setParams(380.0, 0.7071067811865476, maxInternalSr);
        sympHpFilter.reset();
        sympHpCountdown = 0;
        cachedSympHpHz = -1.0;
        outDcL.prepare(hostSampleRate, 10.0);
        outDcR.prepare(hostSampleRate, 10.0);
        bodyIr.prepare(hostSampleRate);
        bodyIr.snap(params.bodyIrId, static_cast<double>(params.bodyIrMix));
        masterFx.prepare(hostSampleRate);
        decimator.reset();
        hasPrevNote = false;

        activeOsFactor = 0; // force initial applyOversamplingFactor()
        applyOversamplingFactor(params.oversamplingFactor);

        smExX.snap(params.exciterX);
        smExY.snap(params.exciterY);
        smForce.snap(params.exciterForce);
        smTone.snap(params.exciterTone);
        smResX.snap(params.resonatorX);
        smResY.snap(params.resonatorY);
        smStiff.snap(params.resonatorStiffness);
        smDamp.snap(params.resonatorDamping);
        smCoupling.snap(params.couplingBridge);
        smOutGain.snap(dbToLinear(params.outputGainDb));
        smSustainSympLift.snap(1.0);
        midiExprCc11 = 1.0;
        midiAftertouch = 0.0;
        smLiveExpr.snap(1.0);
        resetBrassControls();
        scoreExprCc11 = scoreWind = scoreVibrato = 1.0;
        smScoreExpr.snap(1.0);
        tenorTarget = tenorLive = {};
        cavity.snapSmoothers(params.cavitySize, params.cavityWidth, params.cavityHeight, params.cavityDepth,
                             params.wallMaterial, params.cavityFeedback,
                             params.micX, params.micY, params.stereoWidth);
        syncPerformanceSettings(true);
    }

    // Allocation-free live oversampling switch (1x / 2x / 4x)
    void applyOversamplingFactor(int requested) noexcept {
        int factor = (requested >= 4) ? 4 : ((requested >= 2) ? 2 : 1);
        // Cap effective internal rate at 384 kHz so 192 kHz hosts stay inside pre-allocated buffers
        while (factor > 1 && hostSampleRate * static_cast<double>(factor) > 384000.5) {
            factor >>= 1;
        }
        if (factor == activeOsFactor) return;

        const bool isLiveSwitch = (activeOsFactor != 0);
        const double oldInternalSr = std::max(internalSampleRate, 8000.0);
        activeOsFactor = factor;
        internalSampleRate = hostSampleRate * static_cast<double>(activeOsFactor);
        if (isLiveSwitch) {
            const double srRatio = internalSampleRate / oldInternalSr;
            if (samplesSinceLastNoteOff < (UINT64_MAX / 8)) {
                samplesSinceLastNoteOff = static_cast<uint64_t>(std::llround(static_cast<double>(samplesSinceLastNoteOff) * srRatio));
            }
            if (engineSampleClock < (UINT64_MAX / 8)) {
                engineSampleClock = static_cast<uint64_t>(std::llround(static_cast<double>(engineSampleClock) * srRatio));
            }
        }

        for (auto& v : voices) {
            v.setOperatingRate(internalSampleRate);
            if (isLiveSwitch) {
                v.clearDelayState();
            }
        }
        piano.setRate(internalSampleRate);
        sharedBody.setOperatingRate(internalSampleRate);
        if (isLiveSwitch) {
            sharedBody.reset();
        }
        cavity.setOperatingRate(internalSampleRate);
        if (isLiveSwitch) {
            cavity.clearDelayState();
        }
        // perfEngine runs at hostSampleRate (untouched across live OS switches!)
        if (isLiveSwitch) {
            pluckPerformer.sampleRate = internalSampleRate;
        } else {
            pluckPerformer.prepare(internalSampleRate, 0x51607A120064ULL);
            clearGuitarStringOwnership();
        }
        modMatrix.setOperatingRate(internalSampleRate);
        decimator.reset();
        sympHpFilter.setParams(std::clamp(params.expert.sympHpfHz, 40.0, 0.42 * internalSampleRate),
                               0.7071067811865476, internalSampleRate);
        sympHpFilter.reset();
        sympHpCountdown = 0;
        cachedSympHpHz = -1.0;
        lastCavityReturn = 0.0;

        smExX.setTimeConstant(internalSampleRate, 0.010);
        smExY.setTimeConstant(internalSampleRate, 0.010);
        smForce.setTimeConstant(internalSampleRate, 0.010);
        smTone.setTimeConstant(internalSampleRate, 0.010);
        smResX.setTimeConstant(internalSampleRate, 0.010);
        smResY.setTimeConstant(internalSampleRate, 0.010);
        smStiff.setTimeConstant(internalSampleRate, 0.010);
        smDamp.setTimeConstant(internalSampleRate, 0.010);
        smCoupling.setTimeConstant(internalSampleRate, 0.010);
        smOutGain.setTimeConstant(internalSampleRate, 0.010);
        smSustainSympLift.setTimeConstant(internalSampleRate, 0.025);
        smLiveExpr.setTimeConstant(internalSampleRate, 0.018);
        smScoreExpr.setTimeConstant(internalSampleRate, 0.018);
        tenorAlpha = -std::expm1(-1.0 / (0.012 * internalSampleRate));
    }

    void reset() noexcept {
        sanitizeEngineParams(params);
        noteRng.seed(0xC41E9A7755AA1101ULL);
        for (int i = 0; i < kMaxVoices; ++i) {
            voices[static_cast<size_t>(i)].reset();
            voices[static_cast<size_t>(i)].exciter.rng.seed(0xA5A50000ULL + static_cast<uint64_t>(i) * 7919ULL);
        }
        clearPianoState(true);
        bowLiftPending = false;
        if (telemetry) {
            telemetry->bow.course.store(-1.f, std::memory_order_relaxed);
            telemetry->brass.store(0, std::memory_order_relaxed);
        }
        sharedBody.reset();
        cavity.reset();
        cavity.setSympatheticDamp(false);
        cavity.snapSmoothers(params.cavitySize, params.cavityWidth, params.cavityHeight, params.cavityDepth,
                             params.wallMaterial, params.cavityFeedback,
                             params.micX, params.micY, params.stereoWidth);
        perfEngine.reset(0x517CC1B727220A95ULL);
        pluckPerformer.reset(0x51607A120064ULL);
        cachedPerfProfile = -1;
        cachedMicPos = -1;
        cachedMicPersp = -2.0;
        cachedPluckGuitarType = -1;
        pluckPerformerActive = false;
        clearGuitarStringOwnership();
        syncPerformanceSettings(true);
        modMatrix.reset();
        decimator.reset();
        sympHpFilter.reset();
        sympHpCountdown = 0;
        cachedSympHpHz = -1.0;
        outDcL.reset();
        outDcR.reset();
        bodyIr.reset();
        bodyIr.snap(params.bodyIrId, static_cast<double>(params.bodyIrMix));
        masterFx.reset();
        lastCavityReturn = 0.0;
        lastVoiceEnergy = 0.0;
        lastCavityOutEnergy = 0.0;
        lastExciterEnergy = 0.0;
        lastTuningCents = params.expert.tuningCents;
        lastMidiNote = -1;
        lastNoteHz = 220.0;
        hasPrevNote = false;
        pitchBendSemitones = 0.0;
        midiExprCc11 = 1.0;
        midiAftertouch = 0.0;
        ageCounter = 0;
        samplesSinceLastNoteOff = (UINT64_MAX / 4);
        engineSampleClock = 0;
        brassLastOnset.fill(-1.);

        smExX.snap(params.exciterX);
        smExY.snap(params.exciterY);
        smForce.snap(params.exciterForce);
        smTone.snap(params.exciterTone);
        smResX.snap(params.resonatorX);
        smResY.snap(params.resonatorY);
        smStiff.snap(params.resonatorStiffness);
        smDamp.snap(params.resonatorDamping);
        smCoupling.snap(params.couplingBridge);
        smOutGain.snap(dbToLinear(params.outputGainDb));
        smSustainSympLift.snap(1.0);
        midiExprCc11 = 1.0;
        midiAftertouch = 0.0;
        smLiveExpr.snap(1.0);
        resetBrassControls();
        scoreExprCc11 = scoreWind = scoreVibrato = 1.0;
        smScoreExpr.snap(1.0);
        tenorTarget = tenorLive = {};
    }

    void syncPerformanceSettings(bool snapMic = false) noexcept {
        const auto& ex = params.expert;
        const int profIdx = std::clamp(ex.performerProfile, 0, chimera::perf::kPerformerProfileCount - 1);
        const auto newCtrl = buildMusicianControls(ex);
        const bool ctrlChanged = (std::abs(newCtrl.effort - activeControls.effort) > 1.0e-6)
                              || (std::abs(newCtrl.touch - activeControls.touch) > 1.0e-6)
                              || (std::abs(newCtrl.position - activeControls.position) > 1.0e-6)
                              || (std::abs(newCtrl.movement - activeControls.movement) > 1.0e-6)
                              || (std::abs(newCtrl.expression - activeControls.expression) > 1.0e-6)
                              || (std::abs(newCtrl.precision - activeControls.precision) > 1.0e-6)
                              || (std::abs(newCtrl.resonance - activeControls.resonance) > 1.0e-6)
                              || (std::abs(newCtrl.perspective - activeControls.perspective) > 1.0e-6);

        if (profIdx != cachedPerfProfile) {
            cachedPerfProfile = profIdx;
            activeIdentity = chimera::perf::PerformerIdentity::fromIndex(profIdx);
            perfEngine.setIdentity(activeIdentity);
            const auto profEnum = static_cast<chimera::perf::PerformerProfile>(profIdx);
            for (auto& v : voices) {
                v.paspVocal.setPerformerProfile(profEnum);
                v.brassEmb.setIdentity(activeIdentity);
                v.breathPerf.setIdentity(activeIdentity);
                v.percPerformer.setIdentity(activeIdentity);
            }
        }
        if (ctrlChanged || snapMic) {
            activeControls = newCtrl;
            perfEngine.setControls(activeControls);
            const double vocalMove = (std::abs(perfMacroDelta(ex.perfMovement)) > 1.0e-5)
                ? activeControls.movement
                : ex.humanize;
            for (auto& v : voices) {
                v.paspVocal.setMusicianControls(activeControls);
                v.paspVocal.vocalPerformer.setMovement(vocalMove);
                v.brassEmb.setControls(activeControls);
                v.breathPerf.setControls(activeControls);
                v.percPerformer.setControls(activeControls);
            }
        }

        // Sync Cavity3D MicPosition with continuous perfPerspective around selected micPosition anchor
        // (strictly neutral Body=0.25 at defaults; zero jump when perfPerspective moves 0.500 -> 0.501!)
        const int mPos = std::clamp(ex.micPosition, 0, 4);
        const double dPersp = perfMacroDelta(ex.perfPerspective);
        if (std::abs(dPersp) > 1.0e-5) {
            const double anchor = static_cast<double>(mPos) * 0.25;
            const double pVal = std::clamp(anchor + 1.5 * dPersp, 0.0, 1.0);
            if (snapMic || std::abs(pVal - cachedMicPersp) > 1.0e-5) {
                cachedMicPersp = pVal;
                cachedMicPos = -1;
                cavity.setMicPerspective(pVal);
            }
        } else {
            if (snapMic || mPos != cachedMicPos || cachedMicPersp >= -1.0) {
                cachedMicPos = mPos;
                cachedMicPersp = -2.0;
                cavity.setMicPosition(static_cast<Cavity3D::MicPosition>(mPos));
            }
        }
    }

    void setParameters(const EngineParams& p) noexcept {
        const auto pureBrass = [](const EngineParams& settings) noexcept {
            return settings.expert.resonatorFamily == 1
                && settings.resonatorX == 1.0 && settings.resonatorY == 1.0
                && settings.exciterX == 1.0 && settings.exciterY == 1.0;
        };
        const bool wasBrass = pureBrass(params);
        const bool wasPiano = params.expert.resonatorFamily == 3;
        const int previousBody = params.bodyIrId;
        params = p;
        sanitizeEngineParams(params);
        if (previousBody != params.bodyIrId) {
            if (telemetry) telemetry->brass.store(0, std::memory_order_relaxed);
            if (telemetry && (previousBody == 3 || previousBody == 4))
                telemetry->bow.course.store(-1.f, std::memory_order_relaxed);
            // A note on the first sample after changing instruments must
            // not excite a pluck while the XY pad slews toward the bow.
            // Keep normal smoothing during a morph or a ringing tail.
            if ((params.bodyIrId == 3 || params.bodyIrId == 4)
                && std::none_of(voices.begin(), voices.end(), [](const auto& voice) { return voice.active; })) {
                smExX.snap(params.exciterX);
                smExY.snap(params.exciterY);
            }
        }
        if (wasPiano != (params.expert.resonatorFamily == 3)) {
            // A piano owns its own courses. Retire the old bank so a
            // held note cannot come back after switching families twice.
            bankTailL = lastBankL;
            bankTailR = lastBankR;
            clearPianoState(false);
            hasPrevNote = false;
            sharedBody.reset();
            for (auto& v : voices) if (v.active) v.reset();
            pluckPerformerActive = false;
            clearGuitarStringOwnership();
            perfEngine.noteOff();
            cavity.setSympatheticDamp(wasPiano && damperPedalDown);
        }
        // On an idle switch to brass the first key can arrive before the
        // pads settle. The old exciter would then bypass the closed tongue
        // and pedal. Leave moving pads smooth while a voice is sounding.
        if (!wasBrass && pureBrass(params)
            && std::none_of(voices.begin(), voices.end(), [](const auto& voice) { return voice.active; })) {
            smExX.snap(params.exciterX);
            smExY.snap(params.exciterY);
            smResX.snap(params.resonatorX);
            smResY.snap(params.resonatorY);
        }
        applyOversamplingFactor(params.oversamplingFactor);
        masterFx.setParams(params.masterFx);
        syncPerformanceSettings(false);
        if (std::abs(params.expert.tuningCents - lastTuningCents) > 1.0e-6) {
            lastTuningCents = params.expert.tuningCents;
            const double totalSemi = pitchBendSemitones + lastTuningCents / 100.0;
            if (lastMidiNote >= 0) lastNoteHz = midiToHz(lastMidiNote, totalSemi);
            for (auto& v : voices) {
                if (v.active && v.midiNote >= 0) {
                    const double hz = midiToHz(v.midiNote, totalSemi);
                    v.resonator.setNoteHz(hz);
                    v.exciter.setNoteHz(hz);
                }
            }
        }
    }

    enum class NoteSource : uint8_t {
        Host = 0,
        Demo = GrandPiano::demoSource
    };

    void noteOn(int midiNote, double velocity) noexcept {
        noteOnWithArticulation(midiNote, velocity, static_cast<int>(ArticulationCode::Auto), NoteSource::Host);
    }

    void noteOnWithArticulation(int midiNote, double velocity, ArticulationCode artic,
                                NoteSource source = NoteSource::Host, chimera::perf::NoteTiming score = {}) noexcept {
        noteOnWithArticulation(midiNote, velocity, static_cast<int>(artic), source, score);
    }

    static void shareBow(ChimeraVoice& a, ChimeraVoice& b) noexcept {
        a.bowPerformer.chordSize = b.bowPerformer.chordSize = 2;
        a.bowPerformer.chordRank = a.midiNote > b.midiNote ? 1 : 0;
        b.bowPerformer.chordRank = 1 - a.bowPerformer.chordRank;
    }

    // Wait until all releases on this sample have arrived. Reassigning
    // weight between successive note-offs can accent the last string of a
    // chord that was lifted all at once. Released strings keep their tails.
    void finishBowLift(NoteSource source) noexcept {
        ChimeraVoice* first = nullptr;
        ChimeraVoice* second = nullptr;
        for (auto& v : voices) {
            if (!v.active || !v.held || v.noteSource != static_cast<uint8_t>(source)
                || !v.bowPerformerActive || !v.bowPerformer.soloBowed()) continue;
            if (second) return;
            if (first) second = &v;
            else first = &v;
        }
        // Keep doubleStop set across a rest in the moving part.
        if (second) shareBow(*first, *second);
        else if (first) {
            first->bowPerformer.chordSize = 1;
            // A wide, brief overlap after a long bass can be a slur.
            // If the older finger lifted at once, the new note is free.
            if (first->bowPerformer.soloCello && first->samplesSinceStart < 0.070 * internalSampleRate)
                first->bowPerformer.doubleStop = false;
        }
    }

    // Keep an older finger on its own string. Notes that arrive together
    // can be redistributed across adjacent strings without any look-ahead.
    int prepareBowedChord(ChimeraVoice& current, uint8_t source, uint64_t window) noexcept {
        auto& bow = current.bowPerformer;
        bow.doubleStop = false;
        bow.chordSize = 1;
        bow.chordRank = 0;
        std::array<ChimeraVoice*, kMaxVoices> group{&current};
        ChimeraVoice* partner = nullptr;
        int partnerString = -1;
        int others = 0;
        size_t count = 1;
        for (auto& other : voices) {
            if (&other == &current || !other.active || !other.held || other.noteSource != source
                || !other.bowPerformerActive || !other.bowPerformer.soloBowed()) continue;
            other.bowPerformer.doubleStop = bow.doubleStop = true;
            const int direction = other.midiNote < current.midiNote ? 1 : -1;
            if (!partner || other.age < partner->age)
                partner = &other;
            partnerString = other.bowPerformer.activeString + direction;
            ++others;
            if (other.samplesSinceStart > window) continue;
            size_t i = count++;
            while (i > 0 && group[i - 1]->midiNote > other.midiNote) {
                group[i] = group[i - 1];
                --i;
            }
            group[i] = &other;
        }
        if (partner) {
            // Join the hand that's already rocking. Resetting that finger
            // when the second one lands would produce a pitch discontinuity.
            if (bow.soloCello && partner->samplesSinceStart > window) {
                auto& arm = partner->bowPerformer;
                if (!arm.canContinueStroke(0.21) && arm.reversalPhase == chimera::perf::ReversalPhase::Idle)
                    arm.initiateReversal(-arm.bow.direction, 1.0, true);
                bow.followArm(arm);
                bow.noteHeld = true;
            }
            current.exprVibPhase = partner->exprVibPhase;
            current.exprVibWanderA = partner->exprVibWanderA;
            if (others == 1 && count == 1) shareBow(current, *partner);
        }
        if (count < 2) {
            // A slur beside a held note stays on the neighbouring string.
            if (others == 1 && partnerString >= 0 && partnerString < bow.kNumStrings) {
                const int stop = current.midiNote - bow.strings[static_cast<size_t>(partnerString)].openMidi;
                if (stop >= 0 && stop <= 24) return partnerString;
            }
            return -1;
        }
        for (size_t i = 0; i < count; ++i) {
            group[i]->bowPerformer.chordSize = static_cast<int>(count);
            group[i]->bowPerformer.chordRank = static_cast<int>(i);
        }

        // Prefer first position on adjacent strings. MIDI note-ons at the
        // same sample can arrive in either order. Never move a sounding
        // finger on a rolled chord or wait for a future event.
        for (int low = bow.kNumStrings - static_cast<int>(count); low >= 0; --low) {
            bool playable = true;
            for (size_t i = 0; i < count; ++i) {
                const auto& voice = *group[i];
                const int string = low + static_cast<int>(i);
                const int stop = voice.midiNote - bow.strings[static_cast<size_t>(string)].openMidi;
                if (stop < 0 || stop > 24 || (&voice != &current && voice.samplesSinceStart > 0
                                             && voice.bowPerformer.activeString != string)) {
                    playable = false;
                    break;
                }
            }
            if (!playable) continue;
            for (size_t i = 0; i < count; ++i) {
                auto& voice = *group[i];
                auto& other = voice.bowPerformer;
                const int string = low + static_cast<int>(i);
                if (&voice != &current && other.activeString != string)
                    other.placeFinger(string, voice.midiNote, other.activeGesture);
            }
            return low + bow.chordRank;
        }
        return -1;
    }

    void noteOnWithArticulation(int midiNote, double velocity, int articulation,
                                NoteSource source = NoteSource::Host, chimera::perf::NoteTiming score = {}) noexcept {
        if (midiNote < 0 || midiNote > 127) return;
        if (params.expert.resonatorFamily == 3 && !chimerax::piano::inRange(midiNote)) return;
        if (!std::isfinite(velocity) || velocity <= 0.0) {
            noteOff(midiNote, source);
            return;
        }
        velocity = std::clamp(velocity, 0.001, 1.0);
        const uint8_t srcTag = static_cast<uint8_t>(source);
        const double totalSemi = pitchBendSemitones + params.expert.tuningCents / 100.0;
        const double prevHz = hasPrevNote ? lastNoteHz : 0.0;
        lastMidiNote = midiNote;
        lastNoteHz = midiToHz(midiNote, totalSemi);
        hasPrevNote = true;
        modMatrix.triggerNoteOn();
        syncPerformanceSettings(false);
        if (params.expert.resonatorFamily == 3) {
            auto atStrike = [&](double value, ModDest dest) {
                return std::clamp(value + pianoMod.offsets[static_cast<size_t>(dest)], 0.0, 1.0);
            };
            const auto& ex = params.expert;
            const double effort = perfMacroDelta(ex.perfEffort);
            const double variation = ex.humanize * (1 - 2 * perfMacroDelta(ex.perfPrecision));
            const double touch = variation * noteRng.nextBipolar();
            const double position = variation * noteRng.nextBipolar();
            piano.noteOn(midiNote, srcTag, velocity, {
                atStrike(params.exciterX + 0.4 * perfMacroDelta(ex.perfTouch) + .032 * touch, ModDest::ExciterX),
                atStrike(params.exciterY + 0.4 * perfMacroDelta(ex.perfPosition) + .024 * position, ModDest::ExciterY),
                atStrike(params.exciterForce + 0.35 * effort + .025 * touch, ModDest::Force),
                atStrike(params.exciterTone + 0.2 * effort + ex.velToTone * (velocity - .7) * .3, ModDest::Tone),
                atStrike(params.resonatorX, ModDest::ResonatorX),
                atStrike(params.resonatorStiffness, ModDest::Stiffness),
                damperPedalDown || (pianoButtons & piano::soft) || (source == NoteSource::Demo && scoreSoft),
                ex.keyPanWidth
            });
            if (telemetry) telemetry->pianoStruck[static_cast<size_t>(midiNote / 64)].fetch_or(
                uint64_t{1} << (midiNote % 64), std::memory_order_relaxed);
            return;
        }
        const bool isBowed        = (params.expert.resonatorFamily == 0 && params.exciterX > 0.65 && params.exciterY < 0.35);
        const bool soloCello = isBowed && params.bodyIrId == 4 && params.expert.bridgeHpfHz < 110.0;
        // Both violin presets use the violin IR. Keep the near-bridge
        // technique on its own response, using the PASP contact threshold.
        const bool normalViolin = isBowed && params.bodyIrId == 3 && params.expert.bridgeHpfHz >= 110.0
                                && params.expert.bowPosBeta >= 0.105;
        const bool isAirBore      = (params.expert.resonatorFamily == 1);
        const bool isContVocal    = (params.expert.resonatorFamily == 2 && params.exciterY > 0.55);
        const bool isBlownOcarina = isContVocal && (((1.0 - params.resonatorX) * params.resonatorY) > 0.25);
        const bool isPluckStr     = (params.expert.resonatorFamily == 0 && params.exciterX < 0.35 && params.exciterY < 0.35
                                     && params.resonatorX < 0.35 && params.resonatorY < 0.35);
        const bool isGuitar       = isPluckStr && !params.expert.naturalRingOutOnRelease && (params.expert.pluckPos < 0.38);
        const bool isBrass        = isAirBore && ((params.resonatorX * params.resonatorY) > 0.25);
        using Brass = chimera::perf::BrassInstrumentType;
        const auto brassType = chimera::perf::inferBrassTypeFromFlare(params.expert.brassBellFlare);
        const bool isHorn = isBrass && brassType == Brass::FrenchHorn;
        const bool isTuba = isBrass && brassType == Brass::Tuba;
        const bool isTrumpet = isBrass && brassType == Brass::Trumpet;
        const bool isTrombone = isBrass && brassType == Brass::Trombone;
        const bool isFlute        = isAirBore && (((1.0 - params.resonatorX) * params.resonatorY) > 0.25);
        const bool isConicalSax   = isAirBore && ((params.resonatorX * (1.0 - params.resonatorY)) > 0.25);
        const bool isClarinet     = isAirBore && (((1.0 - params.resonatorX) * (1.0 - params.resonatorY)) > 0.25)
                                    && params.expert.reedBoreType == 0;
        const bool isTenor = isConicalSax && params.expert.reedBoreType != 0;
        const bool isConga        = (params.expert.resonatorFamily == 0 && (params.resonatorX * params.resonatorY) > 0.25
                                     && (params.expert.membraneCongaMix > 0.25 || params.expert.membraneDropSt > 2.30
                                         || params.expert.membraneArticulation >= 0));
        int crossingFrom = -1;
        bool slurredCross = false;
        bool softStringCross = false;
        ArticulationState startArtic = ArticulationState::Default;
        double muraikiStrength = 0.0;
        double tongueScale = 1.0;

        const uint64_t chordWinSamps = static_cast<uint64_t>(0.045 * internalSampleRate);

        auto findBestLegatoVoice = [&](uint64_t connWinSamps, bool requireHeld) noexcept -> int {
            int heldIdx = -1;
            uint64_t newestHeldAge = 0;
            for (int i = 0; i < kMaxVoices; ++i) {
                const auto& v = voices[static_cast<size_t>(i)];
                if (v.active && v.held && v.noteSource == srcTag
                    && v.samplesSinceStart > chordWinSamps && v.age >= newestHeldAge) {
                    newestHeldAge = v.age;
                    heldIdx = i;
                }
            }
            if (heldIdx >= 0 || requireHeld) return heldIdx;
            if (soloCello || isBrass) {
                for (const auto& v : voices)
                    if (v.active && v.held && v.noteSource == srcTag) return -1;
            }
            int recentIdx = -1;
            uint64_t newestRelAge = 0;
            for (int i = 0; i < kMaxVoices; ++i) {
                const auto& v = voices[static_cast<size_t>(i)];
                if (v.active && !v.held && !v.sustained && v.noteSource == srcTag
                    && v.samplesSinceRelease < connWinSamps && v.age >= newestRelAge) {
                    newestRelAge = v.age;
                    recentIdx = i;
                }
            }
            return recentIdx;
        };

        // In a singing line, finger D and A a fifth up on the next lower
        // string so the player can roll the finger. Explicit crossings and
        // straight-tone playing keep the open-string fingering.
        const bool singingCello = soloCello && articulation <= 0 && params.expert.vibDepthCents > 0.05;
        const int celloString = chimera::perf::BowPerformer::celloString(midiNote, singingCello);
        const bool soloBowed = normalViolin || soloCello;
        if (isTrumpet && articulation <= 0 && params.expert.glideTimeMs <= 0.5) {
            const int idx = findBestLegatoVoice(static_cast<uint64_t>(0.085 * internalSampleRate), false);
            if (idx >= 0) {
                const auto& from = voices[static_cast<size_t>(idx)];
                const double gap = static_cast<double>(from.samplesSinceRelease) / internalSampleRate;
                const double interval = static_cast<double>(from.samplesSinceStart) / internalSampleRate;
                const int step = std::abs(midiNote - from.midiNote);
                // Overlaps and quick stepwise runs share one airstream.
                // Same-key strikes still need a consonant even at zero gap.
                const bool turn = interval < 0.30 && step <= 2 &&
                    (midiNote - from.midiNote) * (from.midiNote - from.brassEmb.previousMidi) < 0.0;
                const bool moving = interval < 0.30 || std::abs(velocity - from.pitchVel) > 0.04;
                const bool connected = from.samplesSinceRelease == 0 || (step <= 2 && gap < 0.009 && moving);
                const bool slur = step > 0 && (from.held || (connected && !turn));
                // Fast playing alone does not mean a light tongue. After
                // a full closure the lips need a fresh impulse, especially
                // on a low note with few cycles before the next change.
                const bool brief = gap < 0.009 || (gap < 0.024 && (step > 0 || interval < 0.20));
                const bool light = brief && velocity - from.pitchVel < 0.10;
                articulation = static_cast<int>(slur ? ArticulationCode::Legato :
                    light ? ArticulationCode::TonguedDa : ArticulationCode::TonguedTa);
            }
        }
        if ((isTrombone || isTuba || isHorn) && articulation <= 0) {
            const int idx = findBestLegatoVoice(static_cast<uint64_t>(0.085 * internalSampleRate), false);
            if (idx >= 0) {
                const auto& from = voices[static_cast<size_t>(idx)];
                const bool repeat = midiNote == from.midiNote;
                // A slur can carry a pitch change, but a second strike of
                // the same pitch needs its own consonant even on overlap.
                if (repeat || (!from.held && params.expert.glideTimeMs <= 0.5)) {
                    const double gap = from.samplesSinceRelease / internalSampleRate;
                    articulation = static_cast<int>(gap < 0.014 ? ArticulationCode::TonguedDa
                                                               : ArticulationCode::TonguedTa);
                }
            }
        }
        const chimera::perf::ArticulationIntent perfIntent = toPerformerIntent(articulation);
        perfEngine.noteOn(static_cast<double>(midiNote), velocity, perfIntent);

        auto activatePerformerForVoice = [&](int vIdx, bool isLegatoTransition, ArticulationState effArtic,
                                             double glideMsUsed, chimera::perf::BrassTiming timing = {}) noexcept {
            auto& v = voices[static_cast<size_t>(vIdx)];
            const bool isWoodwind = (isAirBore && !isBrass) || isBlownOcarina;
            v.bowPerformerActive = false;
            v.brassEmbActive = false;
            v.percCongaActive = false;
            if (!isLegatoTransition || !isWoodwind) {
                v.breathPerfActive = false;
                v.paspReed.clearPerformerDrive();
                v.paspCone.clearPerformerDrive();
                v.paspFlute.clearPerformerDrive();
            }
            if (!isLegatoTransition) {
                v.resonator.setMembraneDrumType(-1);
                v.exciter.clearMalletProfile();
                v.pluckBetaOverride = -1.0;
                v.pluckHarmonicMode = false;
                if (!isConga) v.resolvedCongaArtic = -1;
            }
            v.resonator.clearExternalHandContact();
            v.resonator.setStrikePositionMicroOffset(0.0);

            // Ordinary solo strings use the performer even with neutral controls.
            // Retain the distinct near-bridge response for sul ponticello.
            const bool automaticBow = soloBowed && articulation <= 0;
            const bool hasExplicitBowGesture = (articulation > 0)
                && (articulation == static_cast<int>(ArticulationCode::Spiccato)
                    || articulation == static_cast<int>(ArticulationCode::Staccato)
                    || articulation == static_cast<int>(ArticulationCode::Marcato)
                    || articulation == static_cast<int>(ArticulationCode::Accent)
                    || articulation == static_cast<int>(ArticulationCode::SulPonticello)
                    || articulation == static_cast<int>(ArticulationCode::SulTasto)
                    || articulation == static_cast<int>(ArticulationCode::Harmonic)
                    || articulation == static_cast<int>(ArticulationCode::BowReversal)
                    || articulation == static_cast<int>(ArticulationCode::BowStringCross)
                    || articulation == static_cast<int>(ArticulationCode::Legato)
                    || articulation == static_cast<int>(ArticulationCode::Tenuto));
            const bool hasBowPerfControls = (params.expert.performerProfile != 0)
                || (std::abs(perfMacroDelta(params.expert.perfEffort)) > 1.0e-5)
                || (std::abs(perfMacroDelta(params.expert.perfTouch)) > 1.0e-5)
                || (std::abs(perfMacroDelta(params.expert.perfPosition)) > 1.0e-5)
                || (std::abs(perfMacroDelta(params.expert.perfMovement)) > 1.0e-5)
                || (std::abs(perfMacroDelta(params.expert.perfExpression)) > 1.0e-5)
                || (std::abs(perfMacroDelta(params.expert.perfPrecision)) > 1.0e-5);
            if (isBowed && (automaticBow || soloCello || hasExplicitBowGesture || hasBowPerfControls)) {
                const auto instType = (params.expert.bridgeHpfHz < 110.0)
                    ? chimera::perf::BowedInstrumentType::Cello
                    : chimera::perf::BowedInstrumentType::Violin;
                if (v.bowPerformer.instrument != instType) {
                    v.bowPerformer.configureInstrument(instType);
                    // Match reset() on first use as well as recycled voices.
                    // configureInstrument alone starts the cello motor at 0.115.
                    if (soloCello) v.bowPerformer.betaMotor.snap(v.bowPerformer.baseTargetBeta);
                }
                v.bowPerformerActive = true;
                auto& bow = v.bowPerformer;
                bow.soloCello = soloCello;
                bow.normalViolin = normalViolin;
                int stringIndex = -1;
                if (soloBowed) {
                    // A fresh string has its own sound, even when it inherits
                    // arm motion from the previous voice.
                    if (!isLegatoTransition) {
                        bow.projection = 0.0;
                        bow.sharedLoad = 0.0;
                    }
                    stringIndex = prepareBowedChord(v, srcTag, chordWinSamps);
                }
                const bool reverse = articulation == static_cast<int>(ArticulationCode::BowReversal)
                                  || (soloBowed && effArtic == ArticulationState::BowReversal);
                const bool crossing = articulation == static_cast<int>(ArticulationCode::BowStringCross)
                                   || (automaticBow && effArtic == ArticulationState::StringCrossing)
                                   || (soloCello && crossingFrom >= 0 && reverse);
                const bool slur = slurredCross || (automaticBow && soloCello && bow.doubleStop && bow.noteHeld && !isLegatoTransition)
                               || articulation == static_cast<int>(ArticulationCode::Legato);
                const bool newFinger = soloBowed && (slur || effArtic == ArticulationState::FingerChange);
                if (soloBowed) {
                    // A bow change on the same pitch keeps the finger rolling.
                    if (!(isLegatoTransition && bow.targetMidi == midiNote)) {
                        const bool connected = newFinger && isLegatoTransition;
                        v.exprVibDelayTimer = connected ? 0.04 : 0.0;
                        v.exprVibEnv = connected ? 0.30 * v.exprVibEnv : 0.0;
                    }
                    // In fast passagework keep first position and the open-string
                    // pedal. A sustained expressive line retains automatic fingering.
                    if (soloCello) {
                        if (stringIndex < 0) {
                            const int stop = midiNote - bow.strings[static_cast<size_t>(bow.activeString)].openMidi;
                            if (newFinger && isLegatoTransition && std::abs(midiNote - bow.targetMidi) <= 2.0
                                && stop >= 0 && stop <= 9 && !bow.doubleStop) {
                                stringIndex = bow.activeString;
                            } else {
                                const bool stopped = singingCello && !bow.doubleStop && bow.timeSinceLastOnsetSec >= 0.32;
                                stringIndex = chimera::perf::BowPerformer::celloString(midiNote, stopped);
                            }
                        }
                        const double effort = std::clamp((v.pitchVel - 0.25) / 0.73, 0.0, 1.0);
                        v.celloTargetGain = 0.40 + 0.64 * effort * effort * (1.43 - 0.66 * effort);
                        if (!isLegatoTransition) v.celloGain = v.celloTargetGain;
                    } else if (stringIndex < 0 && isLegatoTransition && newFinger
                               && std::abs(midiNote - bow.targetMidi) <= 2.0
                               && midiNote >= bow.strings[static_cast<size_t>(bow.activeString)].openMidi
                               && midiNote <= bow.strings[static_cast<size_t>(bow.activeString)].openMidi + 12) {
                        // A trill to D, A or E can use a finger on this string
                        // instead of crossing to the open string and back.
                        stringIndex = bow.activeString;
                    } else if (!crossing && !bow.doubleStop && params.expert.vibDepthCents > 0.05
                               && bow.timeSinceLastOnsetSec >= 0.32
                               && (midiNote == 62 || midiNote == 69 || midiNote == 76)) {
                        // D, A and E can sing as stopped fifths. Never put
                        // vibrato directly on an open string.
                        stringIndex = (midiNote - 62) / 7;
                    } else if (stringIndex < 0 && (crossing || bow.doubleStop || bow.timeSinceLastOnsetSec < 0.32)) {
                        for (int i = 0; i < bow.kNumStrings; ++i) {
                            if (midiNote >= bow.strings[static_cast<size_t>(i)].openMidi) stringIndex = i;
                        }
                    }
                }
                if ((newFinger && isLegatoTransition)
                    || (soloCello && slur && (isLegatoTransition || crossingFrom >= 0 || bow.doubleStop))) {
                    bow.triggerNote(midiNote, velocity, chimera::perf::BowGestureType::SameBowFingerChange,
                                    perfIntent, perfEngine.state(), activeControls, stringIndex);
                } else if (reverse || crossing) {
                    const auto gesture = crossing ? chimera::perf::BowGestureType::StringCrossing
                                                  : chimera::perf::BowGestureType::BowReversal;
                    bow.triggerNote(midiNote, velocity, gesture, perfIntent, perfEngine.state(), activeControls, stringIndex);
                } else {
                    bow.triggerNoteAuto(midiNote, velocity, perfIntent, perfEngine.state(), activeControls, stringIndex);
                }
            }

            // 2. Brass (Trumpet 06, French Horn 07, Trombone 08, Tuba 24): wire BrassEmbouchure!
            if (isBrass) {
                v.brassEmbActive = true;
                v.brassEmb.setInstrumentType(brassType);
                v.brassEmb.setIdentity(activeIdentity);
                v.brassEmb.setControls(activeControls);
                if (!isTrumpet) {
                    const double time = engineSampleClock / internalSampleRate;
                    auto& last = brassLastOnset[source == NoteSource::Demo ? 1 : 0];
                    const double interval = time - last;
                    // Do not mistake simultaneous chord tones for a fast run.
                    v.brassEmb.pace = interval > .045 ? std::clamp((.46 - interval) / .24, 0., 1.) : 0.;
                    last = time;
                }
                if (isLegatoTransition) {
                    if (effArtic == ArticulationState::LipSlur) {
                        v.brassEmb.triggerLipSlur(static_cast<double>(midiNote), velocity,
                                                  params.expert.humanize, 0.0, &perfEngine.state());
                    } else if (effArtic == ArticulationState::SlideLegato) {
                        v.brassEmb.triggerSlideLegato(static_cast<double>(midiNote), velocity,
                                                      std::max(glideMsUsed, 55.0), params.expert.humanize,
                                                      false, &perfEngine.state());
                    } else {
                        v.brassEmb.triggerValveChange(static_cast<double>(midiNote), velocity,
                                                      perfIntent, params.expert.humanize, &perfEngine.state(), timing);
                    }
                    if (v.brassEmb.usesAirControls()) {
                        // Carry some of the previous oscillation through a
                        // slur, but give a new consonant a straight onset.
                        const bool slur = v.brassEmb.state.lastTongueStyle == chimera::perf::BrassTongueStyle::Slurred;
                        v.exprVibDelayTimer = slur ? std::min(v.exprVibDelayTimer, 0.095) : 0.0;
                        v.exprVibEnv *= slur ? 0.52 : 0.20;
                    }
                    (void)v.brassEmb.consumeXdlValveSwitch();
                } else {
                    v.brassEmb.triggerAttack(static_cast<double>(midiNote), velocity, perfIntent,
                                             params.expert.humanize, &perfEngine.state());
                }
            }

            // 2b. Woodwinds (Clarinet 09, Tenor Sax 10, Concert Flute 11, Shakuhachi 12) + Blown Ocarina (22): wire BreathPerformer!
            if (isWoodwind) {
                // Exact closed-form breath reserve recovery across silence (0 FLOPs when idle, exact 0.0 block-size invariance!)
                if (!isLegatoTransition && v.hasBreathHistory && engineSampleClock > v.lastBreathStepSample) {
                    const double elapsedSec = static_cast<double>(engineSampleClock - v.lastBreathStepSample)
                                            / std::max(internalSampleRate, 8000.0);
                    const double prevRest = v.breathPerf.restTimer;
                    v.breathPerf.restTimer = prevRest + elapsedSec;
                    const double inhaleSec = std::max(0.0, v.breathPerf.restTimer - 0.04)
                                           - std::max(0.0, prevRest - 0.04);
                    if (inhaleSec > 0.0) {
                        v.breathPerf.resp.lungVolume = std::clamp(
                            1.0 - (1.0 - v.breathPerf.resp.lungVolume) * std::exp(-inhaleSec / 0.45), 0.0, 1.0);
                    }
                    if (elapsedSec > 0.005) {
                        v.breathPerf.resp.oralPressure = flushDenormal(
                            v.breathPerf.resp.oralPressure * std::exp(-elapsedSec / 0.020));
                        v.breathPerf.noteActive = false;
                        v.breathPerf.tongueStopping = false;
                    }
                }
                v.breathPerf.setIdentity(activeIdentity);
                v.breathPerf.setControls(activeControls);
                v.breathPerf.setHumanize(params.expert.humanize);
                if (isTenor)
                    v.breathPerf.setTenorVoicing(midiNote, velocity);
                else if (isClarinet)
                    v.breathPerf.setClarinetVoicing(midiNote, velocity);
                else
                    v.breathPerf.setOralVoicing(0.0, 0.0);
                v.breathPerf.setShakuhachiControl(1.0, 0.0);
                if (isLegatoTransition && effArtic == ArticulationState::FingerLegato
                    && articulation != static_cast<int>(ArticulationCode::BreathHa)) {
                    v.breathPerf.triggerFingerLegato(static_cast<double>(midiNote), velocity);
                } else {
                    const auto bArtic = (articulation == static_cast<int>(ArticulationCode::FluteMuraiki))
                        ? chimera::perf::BreathArticulation::Accent
                        : chimera::perf::breathArticulationFromIntent(perfIntent, isLegatoTransition);
                    v.breathPerf.triggerNote(static_cast<double>(midiNote), velocity, bArtic, isLegatoTransition);
                    if (isTenor)
                        v.breathPerf.supportTenorAttack(isLegatoTransition, score, articulation <= 0);
                    else if (isClarinet)
                        v.breathPerf.supportClarinetAttack(isLegatoTransition, score, articulation <= 0);
                    if (isFlute && effArtic != ArticulationState::Muraiki
                        && params.expert.fluteMuraiki == 0.0 && params.expert.fluteJetNoise <= 0.16)
                        v.breathPerf.supportFluteAttack();
                    // Hybrid conical patches retain their original partially open channel.
                    if (isConicalSax && !isTenor && !v.breathPerf.tongueStopping
                        && bArtic != chimera::perf::BreathArticulation::Ha
                        && bArtic != chimera::perf::BreathArticulation::Slur) {
                        const double coneInitOpen = std::max(v.breathPerf.tongue.opening, 0.62);
                        v.breathPerf.tongueMotor.snap(coneInitOpen);
                        v.breathPerf.tongueMotor.setTarget(coneInitOpen);
                        v.breathPerf.prevRawTongueOpening = coneInitOpen;
                        v.breathPerf.tongue.opening = coneInitOpen;
                        v.breathPerf.resp.tongueOpening = coneInitOpen;
                    }
                }
                v.breathPerfActive = true;
            }

            // 3. Conga & Mallet/Kettle Percussion: wire PercussionPerformer (4-mass HandContact + Mallet micro-variation)!
            if (isConga) {
                v.percPerformer.setIdentity(activeIdentity);
                v.percPerformer.setControls(activeControls);
                // Respect explicit APVTS membraneArticulation, explicit stroke/articulation intent, or CC67 damper;
                // plain un-articulated notes play a velocity-dynamic CongaOpen stroke via coupled 4-zone HandContact
                // (so pp..ff crescendo scales loudness & brightness cleanly instead of choking ff into a muted slap!).
                chimera::perf::ArticulationIntent congaIntent = perfIntent;
                if (params.expert.membraneArticulation >= 0) {
                    const int ma = std::clamp(params.expert.membraneArticulation, 0, 3);
                    congaIntent = (ma == 0) ? chimera::perf::ArticulationIntent::CongaBass
                                : (ma == 1) ? chimera::perf::ArticulationIntent::CongaOpen
                                : (ma == 2) ? chimera::perf::ArticulationIntent::CongaMuted
                                            : chimera::perf::ArticulationIntent::CongaSlap;
                } else if (damperPedalDown) {
                    congaIntent = chimera::perf::ArticulationIntent::CongaMuted;
                } else {
                    const bool hasExplicitCongaIntent =
                        (perfIntent == chimera::perf::ArticulationIntent::CongaBass
                         || perfIntent == chimera::perf::ArticulationIntent::CongaOpen
                         || perfIntent == chimera::perf::ArticulationIntent::CongaMuted
                         || perfIntent == chimera::perf::ArticulationIntent::CongaSlap
                         || perfIntent == chimera::perf::ArticulationIntent::Accent
                         || perfIntent == chimera::perf::ArticulationIntent::Marcato
                         || perfIntent == chimera::perf::ArticulationIntent::Staccato
                         || perfIntent == chimera::perf::ArticulationIntent::PalmMute);
                    if (!hasExplicitCongaIntent) {
                        congaIntent = chimera::perf::ArticulationIntent::CongaOpen;
                    }
                }
                const auto st = v.percPerformer.triggerCongaStroke(
                    static_cast<double>(midiNote), velocity, congaIntent, damperPedalDown, params.expert.humanize);
                const int stCode = chimera::perf::PercussionPerformer::toResonatorArticCode(st);
                v.articulation = (stCode == 0) ? ArticulationState::CongaBass
                               : (stCode == 1) ? ArticulationState::CongaOpen
                               : (stCode == 2) ? ArticulationState::CongaMuted
                                               : ArticulationState::CongaSlap;
                v.resolvedCongaArtic = stCode;
                v.cachedMembArtic = stCode;
                v.resonator.setMembraneDrumType(2);
                v.resonator.setMembraneArticulation(stCode);
                v.percCongaActive = true;
            } else if (params.expert.resonatorFamily == 0 && (params.resonatorX > 0.5 || params.resonatorY > 0.5)) {
                const bool isMembDrum = (params.resonatorX * params.resonatorY) > 0.25;
                // On the shared kettle/barrel patch, Marcato selects the wooden stick and second head.
                const bool kettlePatch = isMembDrum && params.expert.membraneCongaMix >= 0.0
                    && params.expert.membraneCongaMix < 0.05;
                const bool bachi = kettlePatch && perfIntent == chimera::perf::ArticulationIntent::Marcato;
                if (kettlePatch) {
                    v.resonator.setMembraneDrumType(bachi ? 1 : 0);
                }
                const bool hasMalletTouchOrArtic = (std::abs(perfMacroDelta(params.expert.perfTouch)) > 1.0e-5)
                    || (perfIntent == chimera::perf::ArticulationIntent::Accent)
                    || (perfIntent == chimera::perf::ArticulationIntent::Marcato)
                    || (perfIntent == chimera::perf::ArticulationIntent::Tenuto);
                const bool needMalletMicro = (params.expert.humanize > 1.0e-4)
                    || hasMalletTouchOrArtic
                    || (std::abs(perfMacroDelta(params.expert.perfPosition)) > 1.0e-5);
                if (needMalletMicro) {
                    using MT = chimera::perf::MalletType;
                    MT mType = MT::MarimbaMediumYarn;
                    double defR = 0.46;
                    if (isMembDrum) {
                        mType = bachi ? MT::TaikoBachi : MT::TimpaniFelt;
                        defR = bachi ? 0.36 : 0.68;
                    } else if (params.resonatorY > 0.5 && params.resonatorX < 0.5) {
                        mType = MT::GongFleece; defR = 0.30;
                    } else if (params.expert.barGeometryMode == 1) {
                        mType = MT::GlockenspielBrass; defR = 0.47;
                    } else if (params.expert.barGeometryMode == 2) {
                        mType = MT::RhodesNeoprene; defR = 0.18;
                    }
                    const auto mg = v.percPerformer.triggerMalletStrike(
                        mType, static_cast<double>(midiNote), velocity, perfIntent, params.expert.humanize);
                    v.resonator.setStrikePositionMicroOffset(mg.strikeRadius - defR);
                    v.exciter.setMalletProfile(mg.alpha, mg.mass, mg.contactMs);
                }
            }

            // 4. Choir Vocal Tract (Preset 20): notify PaspVocalTract's embedded VocalPerformer!
            if (isContVocal) {
                const double vocalMove = (std::abs(perfMacroDelta(params.expert.perfMovement)) > 1.0e-5)
                    ? activeControls.movement
                    : params.expert.humanize;
                v.paspVocal.vocalPerformer.setMovement(vocalMove);
                v.paspVocal.noteOnPerformer(static_cast<double>(midiNote), velocity, perfIntent);
            }

            // 5. Plucked 6-String Guitar (Presets 00/01): wire engine-level PluckPerformer!
            if (isGuitar) {
                const int wantType = (params.expert.pickSnapScale >= 0.70) ? 1 : 0;
                if (wantType != cachedPluckGuitarType) {
                    cachedPluckGuitarType = wantType;
                    if (wantType == 1) pluckPerformer.configureSteelGuitar();
                    else pluckPerformer.configureNylonGuitar();
                    clearGuitarStringOwnership();
                }
                pluckPerformerActive = true;
                v.resonator.steelGuitarVoice = (wantType == 1);
                chimera::perf::ArticulationIntent guitarIntent = perfIntent;
                if (effArtic == ArticulationState::HammerOn) {
                    guitarIntent = chimera::perf::ArticulationIntent::HammerOn;
                } else if (effArtic == ArticulationState::PullOff) {
                    guitarIntent = chimera::perf::ArticulationIntent::PullOff;
                }
                const auto pa = pluckPerformer.noteOn(midiNote, velocity, vIdx, guitarIntent, activeControls, activeIdentity);
                const size_t sIdx = static_cast<size_t>(std::clamp(pa.stringIndex, 0, 5));
                if (!isLegatoTransition && pa.interruptedSameString
                    && pa.previousVoiceOnString >= 0 && pa.previousVoiceOnString < kMaxVoices
                    && pa.previousVoiceOnString != vIdx) {
                    auto& prevV = voices[static_cast<size_t>(pa.previousVoiceOnString)];
                    if (prevV.active && prevV.noteSource == srcTag
                        && guitarStringVoiceAge[sIdx] != 0ULL
                        && prevV.age == guitarStringVoiceAge[sIdx]
                        && guitarStringSource[sIdx] == srcTag) {
                        prevV.engageHandDamp();
                    }
                }
                guitarStringVoiceAge[sIdx] = v.age;
                guitarStringSource[sIdx] = srcTag;
                if (pa.isPalmMuted) {
                    v.handDamped = true;
                }
                if (pa.isHarmonic) {
                    v.pluckHarmonicMode = true;
                    v.pluckBetaOverride = 0.50; // 12th-fret node excites pure even/octave harmonics
                } else {
                    if (v.pluckHarmonicMode) {
                        v.harmCombDelay.reset();
                        v.harmCombDrain = 0;
                    }
                    v.pluckHarmonicMode = false;
                    v.pluckBetaOverride = (std::abs(perfMacroDelta(params.expert.perfPosition)) > 1.0e-5)
                        ? std::clamp(pa.effectivePluckBeta, 0.06, 0.48)
                        : -1.0;
                }
                const bool applyPlectrumArtic = pa.isHarmonic || pa.isPalmMuted
                    || (std::abs(perfMacroDelta(params.expert.perfTouch)) > 1.0e-5)
                    || (std::abs(perfMacroDelta(params.expert.perfPosition)) > 1.0e-5);
                if (wantType == 1 && !pa.isHammerOn && !pa.isPullOff) {
                    // A flexible pick still excites steel. Keep pick compliance
                    // independent of string material, including at neutral touch.
                    v.exciter.setSteelPluck(pa.pickStiffness, pa.pickAngle, pa.releaseSpeed,
                                            pa.woundBias, pa.bassToMelodyGain);
                } else if (applyPlectrumArtic) {
                    v.exciter.setPluckArticulation(pa.pickStiffness, pa.pickAngle, pa.releaseSpeed, pa.woundBias);
                }
            }
        };

        auto finishLegatoVoice = [&](int idx, double glide, double softA, int bowM,
                                     ArticulationState legArt, int expArt, double tScale) noexcept {
            auto& voice = voices[static_cast<size_t>(idx)];
            if (isTuba || isHorn) {
                using Chart = chimera::perf::LowBrassFingering;
                const auto tube = isTuba ? Chart::tubaTubeMidi : Chart::hornTubeMidi;
                glide = 0.0;
                if (legArt == ArticulationState::LipSlur || legArt == ArticulationState::SlideLegato)
                    legArt = voice.midiNote != midiNote && tube(voice.midiNote) == tube(midiNote)
                        ? ArticulationState::LipSlur : ArticulationState::FingerLegato;
            }
            // Overlapping notes on the same partial use a moving delay.
            // Changing both partial and position calls for a new mode.
            if (isTrombone && legArt == ArticulationState::LipSlur
                && expArt != static_cast<int>(ArticulationCode::LipSlur)) {
                using Chart = chimera::perf::LowBrassFingering;
                const int travel = Chart::slideTubeMidi(midiNote) - Chart::slideTubeMidi(voice.midiNote);
                if (travel && travel == midiNote - voice.midiNote) {
                    legArt = ArticulationState::SlideLegato;
                    glide = 48.0 + 7.0 * std::abs(travel);
                } else if (travel) {
                    legArt = ArticulationState::FingerLegato;
                }
            }
            // A slur only keeps the tube length if the two slots use
            // the same fingering. Honour an explicit alternate lip slur.
            if (isTrumpet && legArt == ArticulationState::LipSlur
                && expArt != static_cast<int>(ArticulationCode::LipSlur)
                && !chimera::perf::TrumpetFingering::lipSlur(voice.midiNote, midiNote))
                legArt = ArticulationState::FingerLegato;
            if ((isTenor || isClarinet) && legArt == ArticulationState::FingerLegato && expArt <= 0
                && voice.midiNote == midiNote) {
                legArt = ArticulationState::Portato;
                softA = 0.60;
            }
            voice.overlappingNotes = (soloBowed || isBrass || isTenor || isClarinet) && voice.held && voice.midiNote == midiNote
                ? voice.overlappingNotes + 1 : 0;
            const chimera::perf::BrassTiming timing{voice.samplesSinceStart / internalSampleRate,
                                                    voice.samplesSinceRelease / internalSampleRate};
            voice.legatoToNote(
                midiNote, velocity, totalSemi, params.expert.keyPanWidth,
                ++ageCounter, glide, softA, bowM, params.expert.humanize, &noteRng,
                legArt, expArt, tScale);
            activatePerformerForVoice(idx, true, legArt, glide, timing);
        };

        // Explicit per-event articulation path (strictly family-gated so mismatched demos fall back cleanly to Auto!)
        bool handledExplicit = false;
        int effExplicitCode = -1;
        if (articulation > 0) {
            const auto code = static_cast<ArticulationCode>(articulation);
            if (code == ArticulationCode::CongaBass || code == ArticulationCode::CongaOpen
                || code == ArticulationCode::CongaMuted || code == ArticulationCode::CongaSlap) {
                if (isConga) {
                    startArtic = (code == ArticulationCode::CongaBass)  ? ArticulationState::CongaBass
                               : (code == ArticulationCode::CongaOpen)  ? ArticulationState::CongaOpen
                               : (code == ArticulationCode::CongaMuted) ? ArticulationState::CongaMuted
                                                                        : ArticulationState::CongaSlap;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (soloCello && (code == ArticulationCode::BowReversal || code == ArticulationCode::Legato
                                     || code == ArticulationCode::BowStringCross)) {
                // A left-hand change can cross a string under a single bow.
                // Conversely a right-hand turn may stay on the same string.
                const bool turn = code != ArticulationCode::Legato;
                const int idx = findBestLegatoVoice(static_cast<uint64_t>(0.095 * internalSampleRate), false);
                if (idx >= 0) {
                    auto& from = voices[static_cast<size_t>(idx)];
                    const auto& bow = from.bowPerformer;
                    if (from.bowPerformerActive && bow.soloCello) {
                        if (bow.activeString == celloString) {
                            finishLegatoVoice(idx, params.expert.glideTimeMs, turn ? 0.15 : 0.0, turn ? 1 : 0,
                                              turn ? ArticulationState::BowReversal : ArticulationState::FingerChange,
                                              articulation, 1.0);
                            return;
                        }
                        crossingFrom = idx;
                        const bool open = bow.strings[static_cast<size_t>(bow.activeString)].isOpen;
                        from.releaseNote(open && bow.timeSinceLastOnsetSec >= 0.27
                            ? ArticulationState::Default : ArticulationState::DampRelease);
                        softStringCross = true;
                    }
                }
                startArtic = softStringCross ? ArticulationState::StringCrossing : ArticulationState::BowOnset;
                handledExplicit = true;
                effExplicitCode = articulation;
            } else if (code == ArticulationCode::BowReversal) {
                if (isBowed) {
                    const uint64_t connWinSamps = static_cast<uint64_t>(0.095 * internalSampleRate);
                    const int legIdx = findBestLegatoVoice(connWinSamps, false);
                    if (legIdx >= 0) {
                        finishLegatoVoice(legIdx, params.expert.glideTimeMs, 0.15, 1,
                                          ArticulationState::BowReversal, articulation, 1.0);
                        return;
                    }
                    startArtic = ArticulationState::BowOnset;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (code == ArticulationCode::BowStringCross) {
                if (isBowed) {
                    const int heldIdx = findBestLegatoVoice(0, true);
                    if (heldIdx >= 0) {
                        auto& from = voices[static_cast<size_t>(heldIdx)];
                        if (normalViolin && from.bowPerformerActive && from.bowPerformer.normalViolin) crossingFrom = heldIdx;
                        const auto& bow = from.bowPerformer;
                        const bool stop = crossingFrom >= 0 && !bow.strings[static_cast<size_t>(bow.activeString)].isOpen;
                        from.releaseNote(stop ? ArticulationState::DampRelease : ArticulationState::Default);
                    }
                    softStringCross = true;
                    startArtic = ArticulationState::StringCrossing;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (code == ArticulationCode::LipSlur || code == ArticulationCode::SlideLegato) {
                if (isBrass) {
                    const uint64_t connWinSamps = static_cast<uint64_t>(0.095 * internalSampleRate);
                    const int legIdx = findBestLegatoVoice(connWinSamps, false);
                    if (legIdx >= 0) {
                        const ArticulationState legArtic = (code == ArticulationCode::LipSlur)
                            ? ArticulationState::LipSlur
                            : ArticulationState::SlideLegato;
                        const double glide = (code == ArticulationCode::SlideLegato)
                            ? std::max(params.expert.glideTimeMs, 55.0)
                            : params.expert.glideTimeMs;
                        finishLegatoVoice(legIdx, glide, 0.0, 0, legArtic, articulation, 1.0);
                        return;
                    }
                    startArtic = ArticulationState::TonguedAttack;
                    tongueScale = 0.45;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (code == ArticulationCode::Legato) {
                if (isBowed || isAirBore || isContVocal) {
                    const uint64_t connWinSamps = static_cast<uint64_t>(0.095 * internalSampleRate);
                    const int legIdx = findBestLegatoVoice(connWinSamps, false);
                    if (legIdx >= 0) {
                        ArticulationState legArtic = ArticulationState::FingerLegato;
                        if (isBowed) {
                            legArtic = ArticulationState::FingerChange;
                        } else if (isBrass) {
                            legArtic = (params.expert.glideTimeMs > 0.5)
                                ? ArticulationState::SlideLegato
                                : ArticulationState::LipSlur;
                        }
                        finishLegatoVoice(legIdx, params.expert.glideTimeMs, 0.0, 0, legArtic, articulation, 1.0);
                        return;
                    }
                    startArtic = isBowed ? ArticulationState::BowOnset : ArticulationState::TonguedAttack;
                    tongueScale = isBowed ? 1.0 : 0.45;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (code == ArticulationCode::Spiccato || code == ArticulationCode::SulPonticello
                       || code == ArticulationCode::SulTasto) {
                if (isBowed) {
                    startArtic = ArticulationState::BowOnset;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (code == ArticulationCode::Staccato) {
                if (isBowed) {
                    startArtic = ArticulationState::BowOnset;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                } else if (isAirBore || isBlownOcarina) {
                    startArtic = ArticulationState::TonguedAttack;
                    tongueScale = 1.15;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                } else if (isPluckStr) {
                    startArtic = ArticulationState::Pluck;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (code == ArticulationCode::TonguedTa || code == ArticulationCode::TonguedDa
                       || code == ArticulationCode::TonguedKa || code == ArticulationCode::BreathHa) {
                if (isAirBore || isContVocal) {
                    const bool isBreath = (code == ArticulationCode::BreathHa);
                    const double softArt = isBreath ? 0.0
                                         : (code == ArticulationCode::TonguedDa) ? 0.48
                                         : (code == ArticulationCode::TonguedTa) ? 0.90
                                                                                 : 0.85;
                    tongueScale = isBreath ? 0.12
                                : (code == ArticulationCode::TonguedDa) ? 0.55
                                : (code == ArticulationCode::TonguedTa) ? 1.05
                                                                        : 0.95;
                    const uint64_t connWinSamps = static_cast<uint64_t>(0.095 * internalSampleRate);
                    const int legIdx = findBestLegatoVoice(connWinSamps, false);
                    if (legIdx >= 0) {
                        const ArticulationState wArtic = isBreath
                            ? ArticulationState::FingerLegato
                            : ((code == ArticulationCode::TonguedDa)
                                ? ArticulationState::Portato
                                : ArticulationState::TonguedAttack);
                        finishLegatoVoice(legIdx, params.expert.glideTimeMs, softArt, 0, wArtic, articulation, tongueScale);
                        return;
                    }
                    startArtic = (isBreath || code == ArticulationCode::TonguedDa)
                        ? ArticulationState::Portato
                        : ArticulationState::TonguedAttack;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (code == ArticulationCode::Accent || code == ArticulationCode::Marcato
                       || code == ArticulationCode::Tenuto) {
                if (isBowed) {
                    if (code == ArticulationCode::Tenuto) {
                        const uint64_t connWinSamps = static_cast<uint64_t>(0.095 * internalSampleRate);
                        const int legIdx = findBestLegatoVoice(connWinSamps, false);
                        if (legIdx >= 0) {
                            finishLegatoVoice(legIdx, params.expert.glideTimeMs, 0.15, 1,
                                              ArticulationState::BowReversal, articulation, 1.0);
                            return;
                        }
                    }
                    startArtic = ArticulationState::BowOnset;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                } else if (isAirBore || isContVocal) {
                    const double softArt = (code == ArticulationCode::Tenuto) ? 0.48 : 1.00;
                    tongueScale = (code == ArticulationCode::Tenuto) ? 0.60 : 1.35;
                    const uint64_t connWinSamps = static_cast<uint64_t>(0.095 * internalSampleRate);
                    const int legIdx = findBestLegatoVoice(connWinSamps, false);
                    if (legIdx >= 0) {
                        const ArticulationState wArtic = (code == ArticulationCode::Tenuto)
                            ? ArticulationState::Portato
                            : ArticulationState::TonguedAttack;
                        finishLegatoVoice(legIdx, params.expert.glideTimeMs, softArt, 0, wArtic, articulation, tongueScale);
                        return;
                    }
                    startArtic = (code == ArticulationCode::Tenuto)
                        ? ArticulationState::Portato
                        : ArticulationState::TonguedAttack;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                } else if (isPluckStr) {
                    startArtic = ArticulationState::Pluck;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (code == ArticulationCode::FluteMuraiki) {
                if (isFlute) {
                    startArtic = ArticulationState::Muraiki;
                    muraikiStrength = std::clamp(std::max(params.expert.fluteMuraiki, 0.72), 0.25, 1.0);
                    tongueScale = 1.25;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (code == ArticulationCode::HammerOn || code == ArticulationCode::PullOff) {
                if (isGuitar || isPluckStr) {
                    const int heldIdx = findBestLegatoVoice(0, true);
                    if (heldIdx >= 0) {
                        bool canCommitGuitarLegato = true;
                        if (isGuitar) {
                            const int wantType = (params.expert.pickSnapScale >= 0.70) ? 1 : 0;
                            if (wantType != cachedPluckGuitarType) {
                                cachedPluckGuitarType = wantType;
                                if (wantType == 1) pluckPerformer.configureSteelGuitar();
                                else pluckPerformer.configureNylonGuitar();
                                clearGuitarStringOwnership();
                            }
                            const auto legIntent = (code == ArticulationCode::HammerOn)
                                ? chimera::perf::ArticulationIntent::HammerOn
                                : chimera::perf::ArticulationIntent::PullOff;
                            const size_t actS = static_cast<size_t>(std::clamp(pluckPerformer.activeStringIdx, 0, 5));
                            const auto& hv = voices[static_cast<size_t>(heldIdx)];
                            canCommitGuitarLegato = pluckPerformer.canPlaySameStringLegato(midiNote, legIntent)
                                && (pluckPerformer.strings[actS].assignedVoice == heldIdx)
                                && (guitarStringVoiceAge[actS] == hv.age)
                                && (guitarStringSource[actS] == srcTag);
                        }
                        if (canCommitGuitarLegato) {
                            const ArticulationState gArtic = (code == ArticulationCode::HammerOn)
                                ? ArticulationState::HammerOn
                                : ArticulationState::PullOff;
                            finishLegatoVoice(heldIdx, 0.0, 0.0, 0, gArtic, articulation, 1.0);
                            return;
                        }
                    }
                    startArtic = ArticulationState::Pluck;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            } else if (code == ArticulationCode::PalmMute || code == ArticulationCode::Harmonic) {
                if (isPluckStr) {
                    startArtic = ArticulationState::Pluck;
                    handledExplicit = true;
                    effExplicitCode = articulation;
                }
            }
        }

        if (!handledExplicit) {
            // Legacy Auto inference path (100% bit-identical to original noteOn!)
            // Guitar Hammer-On / Pull-Off on overlapping single-string interval (1..4 st)
            if (isGuitar) {
                startArtic = ArticulationState::Pluck;
                int heldIdx = -1;
                uint64_t newestHeldAge = 0;
                for (int i = 0; i < kMaxVoices; ++i) {
                    const auto& v = voices[static_cast<size_t>(i)];
                    if (v.active && v.held && v.noteSource == srcTag
                        && v.samplesSinceStart > chordWinSamps && v.age >= newestHeldAge) {
                        newestHeldAge = v.age;
                        heldIdx = i;
                    }
                }
                if (heldIdx >= 0) {
                    auto& hv = voices[static_cast<size_t>(heldIdx)];
                    const int deltaSt = midiNote - hv.midiNote;
                    const int absSt = std::abs(deltaSt);
                    if (absSt >= 1 && absSt <= 4) {
                        const int wantType = (params.expert.pickSnapScale >= 0.70) ? 1 : 0;
                        if (wantType != cachedPluckGuitarType) {
                            cachedPluckGuitarType = wantType;
                            if (wantType == 1) pluckPerformer.configureSteelGuitar();
                            else pluckPerformer.configureNylonGuitar();
                            clearGuitarStringOwnership();
                        }
                        const auto legIntent = (deltaSt > 0)
                            ? chimera::perf::ArticulationIntent::HammerOn
                            : chimera::perf::ArticulationIntent::PullOff;
                        const size_t actS = static_cast<size_t>(std::clamp(pluckPerformer.activeStringIdx, 0, 5));
                        if (pluckPerformer.isValidSameStringLegato(midiNote, legIntent)
                            && pluckPerformer.strings[actS].assignedVoice == heldIdx
                            && guitarStringVoiceAge[actS] == hv.age
                            && guitarStringSource[actS] == srcTag) {
                            const ArticulationState gArtic = (deltaSt > 0) ? ArticulationState::HammerOn : ArticulationState::PullOff;
                            finishLegatoVoice(heldIdx, 0.0, 0.0, 0, gArtic, static_cast<int>(legIntent), 1.0);
                            return;
                        }
                    }
                }
            } else if (isPluckStr) {
                startArtic = ArticulationState::Pluck;
            } else if (isConga) {
                if (params.expert.membraneArticulation >= 0) {
                    const int ma = std::clamp(params.expert.membraneArticulation, 0, 3);
                    startArtic = (ma == 0) ? ArticulationState::CongaBass
                               : (ma == 1) ? ArticulationState::CongaOpen
                               : (ma == 2) ? ArticulationState::CongaMuted
                                           : ArticulationState::CongaSlap;
                } else if (damperPedalDown) {
                    startArtic = ArticulationState::CongaMuted;
                }
            }

            if (isBowed || isAirBore || isContVocal) {
                const uint64_t connWinSamps = static_cast<uint64_t>((isBowed ? 0.080 : 0.085) * internalSampleRate);
                int heldIdx = -1;
                uint64_t newestHeldAge = 0;
                bool anyHeld = false;
                int movingFinger = -1, heldStrings = 0, nearestStep = 3;
                int partner = -1;
                for (int i = 0; i < kMaxVoices; ++i) {
                    const auto& v = voices[static_cast<size_t>(i)];
                    if (v.active && v.held && v.noteSource == srcTag) {
                        // A second moving finger can slur above or below a
                        // drone. Only borrow the nearest of two held notes,
                        // outside the chord window and within a whole step.
                        // A bass already sustained across a beat can
                        // carry a moving line on a different string. A quick
                        // overlap in a run is still a slurred crossing.
                        const int leap = std::abs(midiNote - v.midiNote);
                        const bool wideRoll = leap >= 12 && v.bowPerformer.activeString <= 1;
                        const bool pedalTone = soloCello && leap >= 5 && v.samplesSinceStart >
                            (wideRoll || v.bowPerformer.activeString == 0 ? 0.23 : 0.31) * internalSampleRate;
                        if (soloBowed && (v.bowPerformer.doubleStop || pedalTone) && v.midiNote != midiNote) {
                            if (v.samplesSinceStart <= chordWinSamps) {
                                anyHeld = true;
                                continue;
                            }
                            ++heldStrings;
                            partner = i;
                            const int step = std::abs(v.midiNote - midiNote);
                            if (step <= nearestStep) {
                                movingFinger = step < nearestStep ? i : -1;
                                nearestStep = step;
                            }
                            continue;
                        }
                        anyHeld = true;
                        // In a rapid turn an entire note can be shorter than
                        // the chord window. Let its next neighbour overlap.
                        const bool turn = soloBowed && v.bowPerformer.recentIoiSec < 0.072
                            && std::abs(v.midiNote - midiNote) <= 2;
                        const auto window = turn ? chordWinSamps / 2 : chordWinSamps;
                        if (v.samplesSinceStart > window && v.age >= newestHeldAge) {
                            newestHeldAge = v.age;
                            heldIdx = i;
                        }
                    }
                }
                if (!anyHeld && heldStrings == 2 && movingFinger >= 0)
                    heldIdx = movingFinger;
                if (heldIdx >= 0) {
                    auto& hv = voices[static_cast<size_t>(heldIdx)];
                    const int intervalSt = std::abs(midiNote - hv.midiNote);
                    if (isBowed && intervalSt >= 5 && params.expert.glideTimeMs <= 0.5) {
                        if (soloBowed && hv.bowPerformerActive) crossingFrom = heldIdx;
                        // Overlapping keys can take a single bow across the
                        // G, D and A strings. A lift asks for a new stroke.
                        slurredCross = soloCello && hv.bowPerformerActive;
                        const auto& former = hv.bowPerformer;
                        // In a fast crossing the hand quiets even an open
                        // string so the next note speaks on the beat.
                        const bool liftFinger = slurredCross && (former.timeSinceLastOnsetSec < 0.27
                            || !former.strings[static_cast<size_t>(former.activeString)].isOpen);
                        hv.releaseNote(liftFinger ? ArticulationState::DampRelease : ArticulationState::Default);
                        softStringCross = true;
                        startArtic = ArticulationState::StringCrossing;
                    } else {
                        ArticulationState legArtic = ArticulationState::FingerLegato;
                        if (isBowed) {
                            legArtic = (soloBowed && intervalSt == 0)
                                ? ArticulationState::BowReversal : ArticulationState::FingerChange;
                        } else if (isBrass) {
                            legArtic = (params.expert.glideTimeMs > 0.5)
                                ? ArticulationState::SlideLegato
                                : ArticulationState::LipSlur;
                        }
                        finishLegatoVoice(heldIdx, params.expert.glideTimeMs, 0.0, 0, legArtic, -1, 1.0);
                        return;
                    }
                } else if (!anyHeld && soloCello && heldStrings == 1) {
                    // Start a second contact on a moving bow. Keep the
                    // sustained string's delay lines and hand position.
                    crossingFrom = partner;
                    slurredCross = true;
                    startArtic = ArticulationState::StringCrossing;
                } else if (!anyHeld) {
                    int recentIdx = -1;
                    uint64_t newestRelAge = 0;
                    for (int i = 0; i < kMaxVoices; ++i) {
                        const auto& v = voices[static_cast<size_t>(i)];
                        if (v.active && !v.held && !v.sustained && v.noteSource == srcTag
                            && v.samplesSinceRelease < connWinSamps && v.age >= newestRelAge) {
                            newestRelAge = v.age;
                            recentIdx = i;
                        }
                    }
                    if (recentIdx >= 0) {
                        auto& rv = voices[static_cast<size_t>(recentIdx)];
                        const int intervalSt = std::abs(midiNote - rv.midiNote);
                        if (isBowed && intervalSt >= 5 && params.expert.glideTimeMs <= 0.5) {
                            if (soloBowed && rv.bowPerformerActive) crossingFrom = recentIdx;
                            softStringCross = true;
                            startArtic = ArticulationState::StringCrossing;
                        } else {
                            // Only bridge a short key gap if there is room to continue the stroke.
                            if ((isTenor || isClarinet) && intervalSt > 0 &&
                                rv.samplesSinceRelease < chimera::perf::BreathPerformer::fingerGapSec * internalSampleRate) {
                                finishLegatoVoice(recentIdx, params.expert.glideTimeMs, 0.0, 0,
                                                  ArticulationState::FingerLegato, -1, 1.0);
                                return;
                            }
                            // Touching keys in a fast run usually mean détaché.
                            // Keep true overlaps, trills and slower connected
                            // lines on a single bow when travel permits.
                            const double intervalSec = rv.bowPerformer.timeSinceLastOnsetSec;
                            if (soloBowed && intervalSt > 0 && rv.samplesSinceRelease < 0.018 * internalSampleRate
                                && (intervalSec < 0.072 || intervalSec > (soloCello ? 0.29 : 0.245))
                                && rv.bowPerformer.canContinueStroke(intervalSec < 0.072 ? 0.08 : soloCello ? 0.30 : 0.23)) {
                                finishLegatoVoice(recentIdx, params.expert.glideTimeMs, 0.0, 0,
                                                  ArticulationState::FingerChange, -1, 1.0);
                                return;
                            }
                            const double softArtic = isBowed ? 0.15 : 0.60;
                            const ArticulationState connArtic = isBowed
                                ? ArticulationState::BowReversal
                                : ((isBrass && params.expert.glideTimeMs > 0.5)
                                    ? ArticulationState::SlideLegato
                                    : ArticulationState::Portato);
                            finishLegatoVoice(recentIdx, params.expert.glideTimeMs, softArtic,
                                              (isBowed ? 1 : 0), connArtic, -1, 1.0);
                            return;
                        }
                    }
                }
                if (startArtic == ArticulationState::Default) {
                    if (isBowed) {
                        startArtic = ArticulationState::BowOnset;
                    } else if (isFlute && (params.expert.fluteMuraiki > 0.05
                                           || (params.expert.fluteJetNoise > 0.25 && velocity > 0.88))) {
                        startArtic = ArticulationState::Muraiki;
                        muraikiStrength = std::clamp(std::max(params.expert.fluteMuraiki,
                                                              (velocity > 0.88) ? (velocity - 0.82) * 5.0 : 0.0),
                                                     0.0, 1.0);
                    } else if (isAirBore) {
                        startArtic = ArticulationState::TonguedAttack;
                    }
                }
            }
        }

        const bool suppressPitchEnv = (isBowed || isAirBore || isContVocal)
            && (softStringCross || samplesSinceLastNoteOff < static_cast<uint64_t>(0.240 * internalSampleRate));

        int chosen = -1;
        uint64_t oldestAge = UINT64_MAX;
        for (int i = 0; i < kMaxVoices; ++i) {
            if (!voices[static_cast<size_t>(i)].active) {
                chosen = i;
                break;
            }
        }
        if (chosen < 0) {
            for (int i = 0; i < kMaxVoices; ++i) {
                const auto& v = voices[static_cast<size_t>(i)];
                if (!v.held && v.age < oldestAge) {
                    oldestAge = v.age;
                    chosen = i;
                }
            }
        }
        if (chosen < 0) {
            oldestAge = UINT64_MAX;
            for (int i = 0; i < kMaxVoices; ++i) {
                const auto& v = voices[static_cast<size_t>(i)];
                if (v.age < oldestAge) {
                    oldestAge = v.age;
                    chosen = i;
                }
            }
        }
        auto& dstVoice = voices[static_cast<size_t>(chosen)];
        if (dstVoice.active) {
            invalidateGuitarStringsForVoice(chosen, dstVoice.age);
        }
        dstVoice.noteSource = srcTag;
        dstVoice.startNote(midiNote, velocity, totalSemi, params.expert.keyPanWidth,
                           ++ageCounter, prevHz, params.expert.glideTimeMs,
                           params.expert.humanize, &noteRng, suppressPitchEnv, softStringCross,
                           startArtic, muraikiStrength, effExplicitCode, tongueScale);
        // Keep the outgoing string ringing in its own waveguide. Only the
        // player's motion and fingering history travel to the next string.
        if (crossingFrom >= 0 && chosen != crossingFrom) {
            dstVoice.bowPerformer = voices[static_cast<size_t>(crossingFrom)].bowPerformer;
            dstVoice.bowPerformer.noteHeld = true;
        }
        activatePerformerForVoice(chosen, false, startArtic, params.expert.glideTimeMs);
    }

    void noteOff(int midiNote, NoteSource source = NoteSource::Host) noexcept {
        if (params.expert.resonatorFamily == 3) {
            piano.noteOff(midiNote, static_cast<uint8_t>(source));
            return;
        }
        if (midiNote < 0 || midiNote > 127) return;
        const uint8_t srcTag = static_cast<uint8_t>(source);
        const ArticulationState relArtic = damperPedalDown
            ? ArticulationState::DampRelease
            : (params.expert.naturalRingOutOnRelease ? ArticulationState::FreeRingOut : ArticulationState::Default);
        bool anyStillHeld = false;
        for (int vi = 0; vi < kMaxVoices; ++vi) {
            auto& v = voices[static_cast<size_t>(vi)];
            if (v.active && v.midiNote == midiNote && v.held && v.noteSource == srcTag) {
                if (v.overlappingNotes == 0 && v.bowPerformerActive && v.bowPerformer.soloBowed()
                    && v.bowPerformer.doubleStop)
                    bowLiftPending = true;
                if (v.overlappingNotes > 0) {
                    --v.overlappingNotes;
                } else if (sustainPedalDown && source == NoteSource::Host) {
                    v.held = false;
                    v.sustained = true;
                } else {
                    v.releaseNote(relArtic);
                    releaseGuitarStringsForVoice(vi, v.age, srcTag, damperPedalDown);
                }
            }
            if (v.active && v.held) anyStillHeld = true;
        }
        if (!anyStillHeld) {
            perfEngine.noteOff();
        }
    }

    void allNotesOffForSource(NoteSource source) noexcept {
        piano.releaseAll(static_cast<int>(source));
        if (source == NoteSource::Demo) resetScorePedals();
        const uint8_t srcTag = static_cast<uint8_t>(source);
        const ArticulationState relArtic = damperPedalDown
            ? ArticulationState::DampRelease
            : (params.expert.naturalRingOutOnRelease ? ArticulationState::FreeRingOut : ArticulationState::Default);
        bool anyStillHeld = false;
        for (int vi = 0; vi < kMaxVoices; ++vi) {
            auto& v = voices[static_cast<size_t>(vi)];
            if (v.active && v.noteSource == srcTag && (v.held || v.sustained)) {
                v.releaseNote(relArtic);
                releaseGuitarStringsForVoice(vi, v.age, srcTag, damperPedalDown);
            }
            if (v.active && v.held) anyStillHeld = true;
        }
        if (pluckPerformerActive) {
            for (int s = 0; s < 6; ++s) {
                const size_t si = static_cast<size_t>(s);
                if (guitarStringSource[si] == srcTag) {
                    if (damperPedalDown) {
                        pluckPerformer.muteString(s);
                        guitarStringVoiceAge[si] = 0ULL;
                        guitarStringSource[si] = 0u;
                    } else if (pluckPerformer.strings[si].fretPosition > 0 || cachedPluckGuitarType == 1) {
                        pluckPerformer.strings[si].fingerPressure = 0.0;
                    }
                }
            }
        }
        if (!anyStillHeld) {
            perfEngine.noteOff();
        }
    }

    void setSustainPedal(bool down) noexcept {
        pedalDepth = down ? 1.0 : 0.0;
        sustainPedalDown = down;
        if (!down) {
            const ArticulationState relArtic = damperPedalDown
                ? ArticulationState::DampRelease
                : (params.expert.naturalRingOutOnRelease ? ArticulationState::FreeRingOut : ArticulationState::Default);
            for (int vi = 0; vi < kMaxVoices; ++vi) {
                auto& v = voices[static_cast<size_t>(vi)];
                if (v.active && v.sustained) {
                    v.releaseNote(relArtic);
                    releaseGuitarStringsForVoice(vi, v.age, v.noteSource, damperPedalDown);
                }
            }
        }
    }

    void setPedalDepth(double depth) noexcept {
        depth = finiteClamp(depth, 0.0, 1.0, 0.0);
        setSustainPedal(depth >= 0.5);
        pedalDepth = depth;
    }

    void setSostenuto(bool down) noexcept {
        sostenutoDown = down;
        piano.setSostenuto(down || (pianoButtons & piano::sostenuto), scoreSostenuto);
    }

    void resetScorePedals() noexcept {
        scoreExprCc11 = scoreWind = scoreVibrato = 1.0;
        scorePedalDepth = 0;
        scoreSoft = scoreSostenuto = false;
        piano.setSostenuto(sostenutoDown || (pianoButtons & piano::sostenuto));
    }

    // Imported controls follow the score's transport. They must never
    // overwrite a live controller or latch a pedal on another instrument.
    void setScorePedal(int controller, int value) noexcept {
        switch (controller) {
            case 1: scoreVibrato = 1.8 * std::clamp(value, 0, 127) / 127.0; break;
            case 2: scoreWind = std::clamp(value, 0, 127) / 127.0; break;
            case 11: scoreExprCc11 = std::clamp(value, 0, 127) / 127.0; break;
            case 64: scorePedalDepth = std::clamp(value, 0, 127) / 127.0; break;
            case 66:
                scoreSostenuto = value >= 64;
                piano.setSostenuto(sostenutoDown || (pianoButtons & piano::sostenuto), scoreSostenuto);
                break;
            case 67: scoreSoft = value >= 64; break;
            case 121: resetScorePedals(); break;
        }
    }

    // Local pedal latches are independent of hardware controller state.
    // The editor sends zero on close. A real pedal can still hold a note.
    void togglePianoPedal(unsigned bit) noexcept {
        if (params.expert.resonatorFamily != 3) return;
        pianoButtons = bit ? pianoButtons ^ bit : 0;
        piano.setSostenuto(sostenutoDown || (pianoButtons & piano::sostenuto), scoreSostenuto);
    }

    double pianoPedalDepth() const noexcept {
        return pianoButtons & piano::sustain ? 1.0 : pedalDepth;
    }

    // CC67 / Deliberate Hand-Damp Pedal (Harpist damping, Guitar palm mute, Conga mute, Shared Body damp)
    void setDamperPedal(bool down) noexcept {
        damperPedalDown = down;
        if (params.expert.resonatorFamily == 3) return; // una corda
        cavity.setSympatheticDamp(down);
        if (down) {
            for (auto& v : voices) {
                if (v.active && v.freeRingOut) {
                    v.engageHandDamp();
                }
            }
        }
    }

    // Optional Phase 2 shared-shell & raga sympathetic tuning API (zero audio-thread allocations)
    void setHandpanShellTuning(double guHz, double shellRootHz) noexcept {
        sharedBody.setHandpanTuning(guHz, shellRootHz);
        for (auto& v : voices) {
            v.paspBell.setHandpanShellTuning(guHz, shellRootHz);
        }
    }

    void setTarafScaleHz(const double* freqs, int count) noexcept {
        sharedBody.setTarafScaleHz(freqs, count);
        for (auto& v : voices) {
            v.paspSpring.setTarafScaleHz(freqs, count);
        }
    }

    // Chimera v2 Cavity3D passive mechanical bridge impedance & acoustic body perspective API
    void setInstrumentBodyType(Cavity3D::InstrumentBodyType type, double mix = 0.65) noexcept {
        cavity.setInstrumentBodyType(type, mix);
    }
    void clearInstrumentBodyType() noexcept {
        cavity.clearInstrumentBodyType();
    }
    [[nodiscard]] double getBridgeMobilityFeedback() const noexcept {
        return cavity.getBridgeMobilityFeedback();
    }

    void setPitchBend(double semitones) noexcept {
        pitchBendSemitones = finiteClamp(semitones, -12.0, 12.0, 0.0);
        const double totalSemi = pitchBendSemitones + params.expert.tuningCents / 100.0;
        if (lastMidiNote >= 0) lastNoteHz = midiToHz(lastMidiNote, totalSemi);
        for (auto& v : voices) {
            if (v.active && v.midiNote >= 0) {
                const double hz = midiToHz(v.midiNote, totalSemi);
                v.resonator.setNoteHz(hz);
                v.exciter.setNoteHz(hz);
            }
        }
    }

    void setTenorControls(TenorControls c) noexcept {
        tenorTarget = {finiteClamp(c.pressure, 0.50, 1.25, 1.0),
                       finiteClamp(c.jaw, -1.0, 1.0, 0.0),
                       finiteClamp(c.tract, -1.0, 1.0, 0.0),
                       finiteClamp(c.vibrato, 0.0, 1.0, 0.0)};
    }

    // Until a controller is moved, pressure and vibrato come from
    // the performer and the preset. The pedal remains independent.
    void setBrassBreath(double norm01) noexcept {
        brassWind = finiteClamp(norm01, 0.0, 1.0, 1.0);
    }
    void setBrassModulation(double norm01) noexcept {
        brassVibrato = finiteClamp(1.8 * norm01, 0.0, 1.8, 1.0);
    }
    void resetBrassControls() noexcept {
        brassWind = brassVibrato = 1.0;
    }
    void setExpression(double norm01) noexcept {
        midiExprCc11 = finiteClamp(norm01, 0.0, 1.0, 1.0);
    }

    void setAftertouch(double norm01) noexcept {
        midiAftertouch = finiteClamp(norm01, 0.0, 1.0, 0.0);
    }

    void allSoundOff() noexcept {
        for (auto& voice : voices) voice.reset();
        scoreExprCc11 = scoreWind = scoreVibrato = 1.0;
        smScoreExpr.snap(1.0);
        clearPianoState(true);
        bowLiftPending = false;
        if (telemetry) {
            telemetry->bow.course.store(-1.f, std::memory_order_relaxed);
            telemetry->brass.store(0, std::memory_order_relaxed);
        }
        sharedBody.reset();
        cavity.reset();
        cavity.setSympatheticDamp(false);
        perfEngine.reset(0x517CC1B727220A95ULL);
        pluckPerformer.reset(0x51607A120064ULL);
        pluckPerformerActive = false;
        clearGuitarStringOwnership();
        syncPerformanceSettings(true);
        decimator.reset();
        sympHpFilter.reset();
        sympHpCountdown = 0;
        cachedSympHpHz = -1.0;
        outDcL.reset();
        outDcR.reset();
        bodyIr.reset();
        bodyIr.snap(params.bodyIrId, static_cast<double>(params.bodyIrMix));
        masterFx.reset();
        lastCavityReturn = lastVoiceEnergy = lastCavityOutEnergy = lastExciterEnergy = 0.0;
        smSustainSympLift.snap(1.0);
        hasPrevNote = false;
        samplesSinceLastNoteOff = (UINT64_MAX / 4);
        engineSampleClock = 0;
        brassLastOnset.fill(-1.);
    }

    [[nodiscard]] MasterFxTelemetry readFxTelemetry() const noexcept {
        return masterFx.readTelemetry();
    }

    void allNotesOff() noexcept {
        piano.releaseAll();
        pianoButtons = 0;
        pedalDepth = 0;
        sostenutoDown = sustainPedalDown = false;
        resetScorePedals();
        const ArticulationState relArtic = damperPedalDown
            ? ArticulationState::DampRelease
            : (params.expert.naturalRingOutOnRelease ? ArticulationState::FreeRingOut : ArticulationState::Default);
        for (auto& v : voices) {
            if (v.active && (v.held || v.sustained)) {
                v.releaseNote(relArtic);
            }
        }
        if (pluckPerformerActive) {
            for (int s = 0; s < 6; ++s) {
                const size_t si = static_cast<size_t>(s);
                if (damperPedalDown) {
                    pluckPerformer.muteString(s);
                    guitarStringVoiceAge[si] = 0ULL;
                    guitarStringSource[si] = 0u;
                } else if (pluckPerformer.strings[si].activeMidi >= 0) {
                    pluckPerformer.noteOff(pluckPerformer.strings[si].activeMidi, false);
                }
            }
        }
        perfEngine.noteOff();
    }

    struct TickResult {
        double l, r, coreMono, cavEnergy;
        double exE, wgE, modE, erE, bodyE;
        double exEnv, resEnv, pitchSt, pitchProg;
        double exX, exY, resX, resY, micX, micY;
        std::array<float, 4> modVals;
    };

    [[nodiscard]] inline TickResult processOneInternalSample() noexcept {
        auto modOff = [](const ModOutputs& m, ModDest d) noexcept {
            return m.offsets[static_cast<size_t>(d)];
        };

        double followIn = lastVoiceEnergy;
        if (params.expert.followerSource == 1) followIn = lastCavityOutEnergy;
        else if (params.expert.followerSource == 2) followIn = lastExciterEnergy;
        const auto mod = modMatrix.processSample(params.mods, followIn);

        const double exX      = std::clamp(smExX.next()      + modOff(mod, ModDest::ExciterX),  0.0, 1.0);
        const double exY      = std::clamp(smExY.next()      + modOff(mod, ModDest::ExciterY),  0.0, 1.0);
        const double dEffort  = perfMacroDelta(params.expert.perfEffort);
        const double dReson   = perfMacroDelta(params.expert.perfResonance);
        const double dExpr    = perfMacroDelta(params.expert.perfExpression);
        const double force    = std::clamp(smForce.next()    + modOff(mod, ModDest::Force) + 0.35 * dEffort, 0.0, 1.0);
        const double tone     = std::clamp(smTone.next()     + modOff(mod, ModDest::Tone)  + 0.20 * dEffort, 0.0, 1.0);
        const double resX     = std::clamp(smResX.next()     + modOff(mod, ModDest::ResonatorX),0.0, 1.0);
        const double resY     = std::clamp(smResY.next()     + modOff(mod, ModDest::ResonatorY),0.0, 1.0);
        const double stiff    = std::clamp(smStiff.next()    + modOff(mod, ModDest::Stiffness), 0.0, 1.0);
        const double damp     = std::clamp(smDamp.next()     + modOff(mod, ModDest::Damping) - 0.25 * dReson, 0.0, 1.0);
        const double coupling = std::clamp(smCoupling.next() + modOff(mod, ModDest::Coupling) + 0.35 * dReson, 0.0, 1.0);
        const double outGain  = smOutGain.next();

        const double modCavSize = modOff(mod, ModDest::CavitySize);
        const double modWallMat = modOff(mod, ModDest::WallMaterial);
        const double modMicX    = modOff(mod, ModDest::MicX);
        const double modMicY    = modOff(mod, ModDest::MicY);
        const double modPitchSt = modOff(mod, ModDest::Pitch) * 12.0;

        // Passive N-voice normalized sympathetic bridge bus + centralized ex.sympHpfHz highpass
        // Prevents +21.6 dB runaway feedback on 12-voice chords for the three non-piano families.
        int activeVoiceCount = 0;
        bool anyHeldVoice = false;
        for (const auto& v : voices) {
            if (v.active) {
                ++activeVoiceCount;
                if (v.held) anyHeldVoice = true;
            }
        }
        if (anyHeldVoice) {
            samplesSinceLastNoteOff = 0;
        } else if (samplesSinceLastNoteOff < (UINT64_MAX / 4)) {
            ++samplesSinceLastNoteOff;
        }
        if (sympHpCountdown <= 0) {
            sympHpCountdown = 8;
            const double sympHpHz = std::clamp(params.expert.sympHpfHz, 40.0, 0.42 * internalSampleRate);
            if (sympHpHz != cachedSympHpHz) {
                cachedSympHpHz = sympHpHz;
                sympHpFilter.setParams(sympHpHz, 0.7071067811865476, internalSampleRate);
            }
        }
        --sympHpCountdown;
        const double bridgeAdmittance = 1.0 / (1.0 + 0.35 * static_cast<double>(activeVoiceCount));
        // Tier-1 #3: Smoothed sustain-pedal sympathetic lift (~25 ms tau, 1.0 -> 2.4x, strictly bounded & passive)
        smSustainSympLift.setTarget(sustainPedalDown ? 2.4 : 1.0);
        const double sustainSympLift = smSustainSympLift.next();
        smLiveExpr.setTarget(midiExprCc11 * (1.0 + 0.22 * midiAftertouch));
        const double liveExpr = smLiveExpr.next();
        smScoreExpr.setTarget(scoreExprCc11);
        const double scoreExpr = smScoreExpr.next();
        // Advance persistent 6-string decay even during silence (perfEngine steps once per host sample in processBlock!)
        ++engineSampleClock;
        if (pluckPerformerActive) {
            (void)pluckPerformer.processSample(activeControls, activeIdentity);
        }
        const double effExprSwell = std::clamp(static_cast<double>(params.exprSwell) + 0.45 * dExpr, 0.0, 1.0);
        auto follow = [this](double& value, double target) noexcept {
            value = flushDenormal(value + tenorAlpha * (target - value));
        };
        follow(tenorLive.pressure, tenorTarget.pressure);
        follow(tenorLive.jaw, tenorTarget.jaw);
        follow(tenorLive.tract, tenorTarget.tract);
        follow(tenorLive.vibrato, tenorTarget.vibrato);
        ChimeraVoice::ExpressiveParams voiceExpr{
            static_cast<double>(params.vibDelayMs),
            effExprSwell,
            static_cast<double>(params.bowHairWidth),
            static_cast<double>(params.bowScratch),
            liveExpr,
            damperPedalDown,
            &perfEngine.state(),
            &activeControls,
            engineSampleClock, tenorLive
        };
        const double sympBusReturn = params.expert.enableSympBridge
            ? (0.85 * std::tanh((sympHpFilter.processHighpass(lastCavityReturn * bridgeAdmittance) * sustainSympLift) / 0.85))
            : 0.0;

        // Smoothly weighted engine-level persistent shared-body participation (0 FLOPs when idle, zero morph steps!)
        const double effShellShape = std::clamp(params.expert.shellShape + (stiff - 0.25) * 0.65, 0.0, 1.0);
        const double handpanShapeW = std::clamp(1.0 - 2.0 * std::abs(effShellShape - 0.5), 0.0, 1.0);
        const double wBellEng = resX * (1.0 - resY);
        const double wSprEng  = resX * resY;
        const double handpanBodyW = (params.expert.resonatorFamily == 2)
            ? (handpanShapeW
               * std::clamp((wBellEng - 0.05) / 0.15, 0.0, 1.0)
               * std::clamp((0.20 - (exX * (1.0 - exY) + exY)) / 0.15, 0.0, 1.0))
            : 0.0;
        const double sitarBodyW = (params.expert.resonatorFamily == 2)
            ? std::clamp((wSprEng - 0.05) / 0.15, 0.0, 1.0)
            : 0.0;
        const bool isHandpanBody = (handpanBodyW > 1.0e-5);
        const bool isSitarBody   = (sitarBodyW > 1.0e-5);

        double sumL = 0.0;
        double sumR = 0.0;
        double sumExE = 0.0, sumWgE = 0.0, sumModE = 0.0;
        double maxExEnv = 0.0, maxResEnv = 0.0;
        double latestPitchSt = modPitchSt;
        double latestPitchProg = 1.0;
        uint64_t newestAge = 0;
        double guExSum = 0.0, domeExSum = 0.0, sitarBridgeSum = 0.0;
        // Audio DSP & filter state MUST remain strictly independent of whether TelemetryRing is attached
        const bool needAuxExciter = (params.expert.followerSource == 2);
        // Keep two independent hands for a file and a live keyboard.
        const chimera::perf::BowPerformer* celloArms[2]{};
        for (auto& v : voices) {
            if (v.active) {
                if (isHandpanBody) {
                    v.paspBell.injectSharedShellEnergy(sharedBody.lastGuReturn * handpanBodyW,
                                                       sharedBody.lastDomeReturn * handpanBodyW);
                }
                if (isSitarBody) {
                    v.paspSpring.injectTarafSymp(sharedBody.lastTarafReturn * sitarBodyW);
                }
            }
            // Hardware expression rides on top of a file's written dynamics.
            // The score must never turn down a note played on the keyboard.
            const bool scored = v.noteSource == static_cast<uint8_t>(NoteSource::Demo);
            voiceExpr.sharedArm = nullptr;
            const bool brassPlayer = v.brassEmbActive && v.brassEmb.usesAirControls();
            if (v.active && (brassPlayer || (v.bowPerformerActive && v.bowPerformer.soloBowed()))) {
                if (!brassPlayer && v.held && v.bowPerformer.soloCello && v.bowPerformer.doubleStop) {
                    auto& arm = celloArms[scored ? 1 : 0];
                    if (arm) voiceExpr.sharedArm = arm;
                    else arm = &v.bowPerformer;
                }
                // A new attack inherits the controller position before
                // the first sample. Raising it never reopens a release.
                auto followControl = [&](double& value, double target) noexcept {
                    if (!v.held && !v.sustained) target = std::min(target, value);
                    value = v.swellSmooth < 0.0 ? target
                        : flushDenormal(smLiveExpr.coeff * value + (1.0 - smLiveExpr.coeff) * target);
                };
                if (brassPlayer) {
                    followControl(v.brassEmb.wind, brassWind * (scored ? scoreWind : 1.0));
                    followControl(v.brassEmb.vibrato, std::min(1.8, brassVibrato * (scored ? scoreVibrato : 1.0)));
                }
                auto& support = brassPlayer ? v.brassEmb.expression : v.bowPerformer.expression;
                followControl(support, smLiveExpr.target * (scored ? scoreExprCc11 : 1.0));
                voiceExpr.liveExpr = support;
            } else {
                voiceExpr.liveExpr = std::max(0.15, scored ? liveExpr * scoreExpr : liveExpr);
            }
            const auto vs = v.process(sympBusReturn, exX, exY, force, tone, resX, resY, stiff, damp, coupling,
                                      params.expert, modPitchSt, voiceExpr, needAuxExciter);
            sumL += vs.left;
            sumR += vs.right;
            sumExE += vs.exEnergy;
            sumWgE += vs.wgEnergy;
            sumModE += vs.modalEnergy;
            if (v.active) {
                if (isHandpanBody) {
                    guExSum   += v.paspBell.getGuExcitationTap() * handpanBodyW;
                    domeExSum += v.paspBell.getDomeExcitationTap() * handpanBodyW;
                }
                if (isSitarBody) {
                    sitarBridgeSum += v.paspSpring.getBridgeForceTap() * sitarBodyW;
                }
                maxExEnv = std::max(maxExEnv, v.exciter.getEnvLevel());
                maxResEnv = std::max(maxResEnv, v.ampEnv);
                if (v.age >= newestAge) {
                    newestAge = v.age;
                    latestPitchSt = v.lastPitchSt;
                    latestPitchProg = v.pitchEnvPhase;
                }
            }
        }
        // Tick persistent SharedAcousticBody (Handpan steel dome + fixed Gu ~98 Hz, Sitar 12-string Taraf bank)
        const double bodyNorm = 1.0 / (1.0 + 0.25 * static_cast<double>(activeVoiceCount));
        const auto sbOut = sharedBody.process(isHandpanBody, guExSum * bodyNorm, domeExSum * bodyNorm,
                                              isSitarBody, sitarBridgeSum * bodyNorm,
                                              damp, params.expert.releaseScale, damperPedalDown);
        sumL = sumL * 0.65 + sbOut.left;
        sumR = sumR * 0.65 + sbOut.right;
        if (params.expert.resonatorFamily == 3) {
            pianoMod = mod;
            const auto& ex = params.expert;
            const auto p = piano.process(pitchBendSemitones + ex.tuningCents / 100 + modPitchSt,
                damp, ex.releaseScale, resY, ex.enableSympBridge ? coupling * ex.sympDriveScale : 0,
                pianoPedalDepth(), scorePedalDepth);
            const double gain = ex.enableModal ? std::max(0.15, liveExpr) : 0;
            sumL += gain * p.left + ex.exciterDirectTap * p.excitation;
            sumR += gain * p.right + ex.exciterDirectTap * p.excitation;
            maxExEnv = sumExE = std::min(p.excitation, 1.0);
            maxResEnv = sumModE = std::min(p.envelope * gain * 4, 1.0);
        }
        // De-click crossings between the conventional and piano voice
        // banks while allowing the downstream cavity and FX to ring.
        if (std::abs(bankTailL) + std::abs(bankTailR) > 0) {
            sumL += bankTailL;
            sumR += bankTailR;
            const double decay = 1 - 500 / internalSampleRate;
            bankTailL = std::abs(bankTailL) < 1.e-9 ? 0 : bankTailL * decay;
            bankTailR = std::abs(bankTailR) < 1.e-9 ? 0 : bankTailR * decay;
        }
        lastBankL = sumL;
        lastBankR = sumR;
        const double coreMono = 0.5 * (sumL + sumR);
        lastVoiceEnergy = 0.5 * (std::abs(sumL) + std::abs(sumR));
        lastExciterEnergy = sumExE * 0.5;

        const auto cav = cavity.process(
            sumL, sumR, params.spaceMode, lastNoteHz,
            params.cavitySize, params.cavityWidth, params.cavityHeight, params.cavityDepth,
            params.wallMaterial, params.cavityFeedback,
            params.micX, params.micY, params.stereoWidth,
            coupling,
            modCavSize, modWallMat, modMicX, modMicY,
            params.expert
        );
        lastCavityReturn = cav.couplingReturn;
        lastCavityOutEnergy = 0.5 * (std::abs(cav.left) + std::abs(cav.right));

        return {
            cav.left * outGain,
            cav.right * outGain,
            coreMono,
            std::abs(cav.couplingReturn),
            sumExE, sumWgE, sumModE, cav.erEnergy, cav.bodyEnergy,
            maxExEnv, maxResEnv, latestPitchSt, latestPitchProg,
            exX, exY, resX, resY, cav.effectiveMicX, cav.effectiveMicY,
            mod.sourceValues
        };
    }

    void processBlock(float* outL, float* outR, size_t numSamples) noexcept {
        if (numSamples == 0 || outL == nullptr) return;
        if (bowLiftPending) {
            finishBowLift(NoteSource::Host);
            finishBowLift(NoteSource::Demo);
            bowLiftPending = false;
        }
        sanitizeEngineParams(params);
        masterFx.setParams(params.masterFx);
        ensureSmootherFinite(smExX, params.exciterX);
        ensureSmootherFinite(smExY, params.exciterY);
        ensureSmootherFinite(smForce, params.exciterForce);
        ensureSmootherFinite(smTone, params.exciterTone);
        ensureSmootherFinite(smResX, params.resonatorX);
        ensureSmootherFinite(smResY, params.resonatorY);
        ensureSmootherFinite(smStiff, params.resonatorStiffness);
        ensureSmootherFinite(smDamp, params.resonatorDamping);
        ensureSmootherFinite(smCoupling, params.couplingBridge);
        ensureSmootherFinite(smOutGain, dbToLinear(params.outputGainDb));
        ensureSmootherFinite(smSustainSympLift, 1.0);
        ensureSmootherFinite(smLiveExpr, 1.0);
        ensureSmootherFinite(smScoreExpr, 1.0);

        if (telemetry && params.expert.resonatorFamily == 3) {
            const auto keys = piano.keyState();
            for (size_t i = 0; i < keys.held.size(); ++i) {
                telemetry->pianoHeld[i].store(keys.held[i], std::memory_order_relaxed);
                telemetry->pianoCaptured[i].store(keys.captured[i], std::memory_order_relaxed);
            }
            const double depth = std::max(pianoPedalDepth(), scorePedalDepth);
            telemetry->pianoPedalDepth.store(static_cast<float>(depth), std::memory_order_relaxed);
            telemetry->pianoPedals.store(pianoButtons | (damperPedalDown || scoreSoft ? piano::soft : 0u)
                | (sostenutoDown || scoreSostenuto ? piano::sostenuto : 0u) | (depth >= .5 ? piano::sustain : 0u),
                std::memory_order_relaxed);
            telemetry->pianoLatched.store(pianoButtons, std::memory_order_relaxed);
        }
        smExX.setTarget(params.exciterX);
        smExY.setTarget(params.exciterY);
        smForce.setTarget(params.exciterForce);
        smTone.setTarget(params.exciterTone);
        smResX.setTarget(params.resonatorX);
        smResY.setTarget(params.resonatorY);
        smStiff.setTarget(params.resonatorStiffness);
        smDamp.setTarget(params.resonatorDamping);
        smCoupling.setTarget(params.couplingBridge);
        smOutGain.setTarget(dbToLinear(params.outputGainDb));
        bodyIr.setTarget(params.bodyIrId, static_cast<double>(params.bodyIrMix));

        for (size_t s = 0; s < numSamples; ++s) {
            // Advance engine-level PerformanceEngine once per host sample (OS-invariant & live-OS-switch continuous!)
            perfEngine.feedInstrumentState(lastVoiceEnergy, 0.0, 0.5, 0.0);
            (void)perfEngine.processSample();

            double finalL = 0.0;
            double finalR = 0.0;
            TickResult lastTick{};

            if (activeOsFactor == 1) {
                lastTick = processOneInternalSample();
                finalL = lastTick.l;
                finalR = lastTick.r;
            } else if (activeOsFactor == 2) {
                const auto t0 = processOneInternalSample();
                lastTick = processOneInternalSample();
                decimator.process2x(t0.l, lastTick.l, t0.r, lastTick.r, finalL, finalR);
            } else {
                double ls[4], rs[4];
                for (int k = 0; k < 4; ++k) {
                    lastTick = processOneInternalSample();
                    ls[k] = lastTick.l;
                    rs[k] = lastTick.r;
                }
                decimator.process4x(ls, rs, finalL, finalR);
            }

            finalL = outDcL.process(finalL);
            finalR = outDcR.process(finalR);

            // 512-tap zero-latency stereo Acoustic Body IR Convolver (1x base SR, pre-Master FX)
            bodyIr.processSample(finalL, finalR);

            // Master FX Chain comes LAST in the signal chain (OTT -> COMP -> CHORUS -> TAPE ECHO -> REVERB)
            masterFx.processSample(finalL, finalR);

            finalL = TransparentCeiling::process(finalL, params.expert.ceilingThresh, params.expert.enableCeiling);
            finalR = TransparentCeiling::process(finalR, params.expert.ceilingThresh, params.expert.enableCeiling);

            if (outR != nullptr) {
                outL[s] = static_cast<float>(finalL);
                outR[s] = static_cast<float>(finalR);
            } else {
                outL[s] = static_cast<float>(0.5 * (finalL + finalR));
            }

            if (telemetry != nullptr) {
                telemetry->pushFftSample(static_cast<float>(0.5 * (finalL + finalR)));
                if ((++telemetryDecim & 3u) == 0u) {
                    telemetry->pushSample(static_cast<float>(lastTick.coreMono),
                                          static_cast<float>(finalL),
                                          static_cast<float>(finalR),
                                          static_cast<float>(lastTick.cavEnergy),
                                          static_cast<float>(lastTick.exE),
                                          static_cast<float>(lastTick.wgE),
                                          static_cast<float>(lastTick.modE),
                                          static_cast<float>(lastTick.erE),
                                          static_cast<float>(lastTick.bodyE),
                                          static_cast<float>(lastTick.exEnv),
                                          static_cast<float>(lastTick.resEnv),
                                          static_cast<float>(lastTick.pitchSt),
                                          static_cast<float>(lastTick.pitchProg),
                                          static_cast<float>(lastTick.exX), static_cast<float>(lastTick.exY),
                                          static_cast<float>(lastTick.resX), static_cast<float>(lastTick.resY),
                                          static_cast<float>(lastTick.micX), static_cast<float>(lastTick.micY),
                                          lastTick.modVals);
                }
            }
        }
        if (telemetry && (params.bodyIrId == 3 || params.bodyIrId == 4)) publishBow();
        if (telemetry && params.expert.resonatorFamily == 1) publishBrass();
    }
};

} // namespace chimerax::dsp
