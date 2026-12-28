#pragma once
#include "dsp_utils.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace chimerax::dsp {

// ============================================================================
// Master FX Chain Parameters (coming LAST in CHIMERAX's signal chain):
//   OTT -> COMP -> CHORUS -> TAPE ECHO -> REVERB (ROOM / PLATE)
// Ported faithfully from FableSynth's pure C++20 DSP engine.
// All modules default to OFF so baseline factory presets stay 100% untouched.
// ============================================================================
struct MasterFxParams {
    // 1. OTT (3-Band Upward/Downward Multiband Compressor)
    bool ottOn      = false;
    float ottDepth  = 0.35f; // 0..1
    float ottTime   = 1.0f;  // 0.1..4.0
    float ottUp     = 1.0f;  // 0..2.0
    float ottDown   = 1.0f;  // 0..2.0

    // 2. COMP (Stereo-Linked 9 dB Soft-Knee Bus Compressor)
    bool compOn      = false;
    bool compAuto    = true;
    float compThresh = -16.0f; // -40..0 dB
    float compAttack = 0.003f; // 0.0002..0.100 s
    float compRelease = 0.25f; // 0.015..2.0 s
    float compRatio  = 4.0f;   // 1..20

    // 3. CHORUS (Stereo Dual-Tap Modulated Hermite Delay)
    bool chorusOn    = false;
    float chorusRate = 0.6f;  // 0.05..6.0 Hz
    float chorusDepth = 0.5f; // 0..1
    float chorusMix  = 0.45f; // 0..1

    // 4. TAPE ECHO (Stereo / Ping-Pong Tape Delay w/ Sat, Wow, Flutter, Width)
    bool echoOn      = false;
    int echoMode     = 0;       // 0 = PING PONG, 1 = STEREO
    float echoTime   = 0.28f;   // 0.02..1.5 s
    float echoFb     = 0.45f;   // 0..0.92
    float echoMix    = 0.32f;   // 0..1
    float echoTone   = 4500.0f; // 400..12000 Hz
    float echoSat    = 0.28f;   // 0..1
    float echoWow    = 0.22f;   // 0..1
    float echoFlutter = 0.15f;  // 0..1
    float echoWidth  = 1.0f;    // 0..1

    // 5. REVERB (Stereo 8-Ch Velvet/FFM Jot ROOM FDN or Dattorro 1997 PLATE)
    bool reverbOn    = false;
    int reverbType   = 1;     // 0 = ROOM, 1 = PLATE
    float reverbSize = 0.72f; // 0..1
    float reverbDamp = 0.42f; // 0..1
    float reverbMix  = 0.30f; // 0..1
};

// ============================================================================
// Lock-Free Seqlock Master FX Telemetry (exact FableSynth meter set)
// ============================================================================
struct MasterFxTelemetry {
    enum Field {
        ottIn = 0, ottOut, compIn, compOut,
        echoL, echoR, verbL, verbR,
        ottLow, ottMid, ottHigh,
        gainLow, gainMid, gainHigh,
        ottAuto, compAuto, reduction,
        time, driftL, driftR, correlation,
        count
    };
    std::array<float, count> values{};
    uint64_t serial = 0;
    double seconds = 0.0;
    double sampleRate = 48000.0;

    MasterFxTelemetry() noexcept {
        for (int i = ottIn; i <= ottHigh; ++i)
            values[static_cast<size_t>(i)] = -90.0f;
    }
    float operator[](Field f) const noexcept { return values[static_cast<size_t>(f)]; }
};

class MasterFxMeter {
public:
    static_assert(std::atomic<uint64_t>::is_always_lock_free);
    static_assert(std::atomic<float>::is_always_lock_free);
    static_assert(std::atomic<double>::is_always_lock_free);

    MasterFxMeter() noexcept { clear(); }

    void prepare(double sr) noexcept {
        sr_ = std::max(sr, 8000.0);
        rate_.store(sr_, std::memory_order_relaxed);
        window_ = std::max(1, static_cast<int>(sr_ / 30.0));
        reset();
    }

    void reset() noexcept {
        sums_.fill(0.0);
        cross_ = 0.0;
        samples_ = 0;
        elapsed_ = 0.0;
        clear();
    }

    static inline float ampToDb(double amp) noexcept {
        return static_cast<float>(std::max(-90.0, 20.0 * std::log10(std::max(1.0e-9, amp))));
    }

    inline void stereo(MasterFxTelemetry::Field first, double l, double r) noexcept {
        sums_[static_cast<size_t>(first)] += l * l;
        sums_[static_cast<size_t>(first) + 1u] += r * r;
        if (first == MasterFxTelemetry::verbL) cross_ += l * r;
    }

    inline void level(MasterFxTelemetry::Field field, double l, double r) noexcept {
        sums_[static_cast<size_t>(field)] += 0.5 * (l * l + r * r);
    }

    void finish(const std::array<double, 3>& ottEnv, const std::array<double, 3>& ottGain,
                double ottAutoG, double compGain, double compAutoG,
                double echoTimeSec, double driftL, double driftR) noexcept {
        if (++samples_ < window_) return;

        beginPublish();
        for (int i = 0; i < 8; ++i)
            put(i, ampToDb(std::sqrt(sums_[static_cast<size_t>(i)] / static_cast<double>(samples_))));
        const double denom = std::sqrt(sums_[6] * sums_[7]);
        put(MasterFxTelemetry::correlation,
            denom > 1.0e-18 ? static_cast<float>(std::clamp(cross_ / denom, -1.0, 1.0)) : 0.0f);

        for (int i = 0; i < 3; ++i) {
            put(MasterFxTelemetry::ottLow + i, ampToDb(ottEnv[static_cast<size_t>(i)]));
            put(MasterFxTelemetry::gainLow + i, ampToDb(ottGain[static_cast<size_t>(i)]));
        }
        put(MasterFxTelemetry::ottAuto, ampToDb(ottAutoG));
        put(MasterFxTelemetry::compAuto, ampToDb(compAutoG));
        put(MasterFxTelemetry::reduction, std::max(0.0f, -ampToDb(compGain)));
        put(MasterFxTelemetry::time, static_cast<float>(echoTimeSec));
        put(MasterFxTelemetry::driftL, static_cast<float>(driftL));
        put(MasterFxTelemetry::driftR, static_cast<float>(driftR));

        elapsed_ += static_cast<double>(samples_) / sr_;
        sums_.fill(0.0);
        cross_ = 0.0;
        samples_ = 0;

        ++serialVal_;
        serial_.store(serialVal_, std::memory_order_relaxed);
        seconds_.store(elapsed_, std::memory_order_relaxed);
        rate_.store(sr_, std::memory_order_relaxed);
        endPublish();
    }

    MasterFxTelemetry read() const noexcept {
        for (int attempt = 0; attempt < 4; ++attempt) {
            const uint64_t before = sequence_.load(std::memory_order_acquire);
            if ((before & 1u) != 0u) continue;
            MasterFxTelemetry res;
            for (size_t i = 0; i < res.values.size(); ++i)
                res.values[i] = published_[i].load(std::memory_order_relaxed);
            res.serial = serial_.load(std::memory_order_relaxed);
            res.seconds = seconds_.load(std::memory_order_relaxed);
            res.sampleRate = rate_.load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (before == sequence_.load(std::memory_order_relaxed)) return res;
        }
        MasterFxTelemetry fb;
        fb.sampleRate = rate_.load(std::memory_order_relaxed);
        return fb;
    }

private:
    void beginPublish() noexcept {
        const uint64_t seq = sequence_.load(std::memory_order_relaxed);
        sequence_.store(seq + 1u, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
    }
    void endPublish() noexcept {
        const uint64_t seq = sequence_.load(std::memory_order_relaxed);
        sequence_.store(seq + 1u, std::memory_order_release);
    }
    void put(int field, float v) noexcept {
        published_[static_cast<size_t>(field)].store(std::isfinite(v) ? v : 0.0f, std::memory_order_relaxed);
    }
    void clear() noexcept {
        MasterFxTelemetry idle;
        beginPublish();
        for (size_t i = 0; i < idle.values.size(); ++i)
            published_[i].store(idle.values[i], std::memory_order_relaxed);
        ++serialVal_;
        serial_.store(serialVal_, std::memory_order_relaxed);
        seconds_.store(elapsed_, std::memory_order_relaxed);
        rate_.store(sr_, std::memory_order_relaxed);
        endPublish();
    }

    std::array<double, 8> sums_{};
    std::array<std::atomic<float>, MasterFxTelemetry::count> published_{};
    std::atomic<uint64_t> sequence_{ 0 };
    std::atomic<uint64_t> serial_{ 0 };
    std::atomic<double> seconds_{ 0.0 }, rate_{ 48000.0 };
    uint64_t serialVal_ = 0;
    double cross_ = 0.0, elapsed_ = 0.0, sr_ = 48000.0;
    int samples_ = 0, window_ = 1600;
};

// ============================================================================
// Internal FX Primitives (FableSynth port: zero allocations in process)
// ============================================================================
namespace fx_detail {

static constexpr double kDbToLn = 0.1151292546497022842;

struct FxSmooth {
    double cur = 0.0, target = 0.0, coef = 0.01;
    void setTime(double tau, double sr) noexcept { coef = 1.0 - std::exp(-1.0 / (std::max(1.0e-5, tau) * sr)); }
    inline double next() noexcept { cur += (target - cur) * coef; return cur; }
    void snap(double v) noexcept { cur = target = v; }
};

struct FxBiquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;

    void lowpass(double freq, double q, double sr) noexcept {
        const double w0 = kTwoPi * std::clamp(freq, 5.0, sr * 0.49) / sr;
        const double cw = std::cos(w0), sw = std::sin(w0);
        const double alpha = sw / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = (1.0 - cw) * 0.5 / a0;
        b1 = (1.0 - cw) / a0;
        b2 = b0;
        a1 = (-2.0 * cw) / a0;
        a2 = (1.0 - alpha) / a0;
    }

    void highpass(double freq, double q, double sr) noexcept {
        const double w0 = kTwoPi * std::clamp(freq, 5.0, sr * 0.49) / sr;
        const double cw = std::cos(w0), sw = std::sin(w0);
        const double alpha = sw / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = (1.0 + cw) * 0.5 / a0;
        b1 = -(1.0 + cw) / a0;
        b2 = b0;
        a1 = (-2.0 * cw) / a0;
        a2 = (1.0 - alpha) / a0;
    }

    inline double process(double x) noexcept {
        const double y = b0 * x + z1;
        z1 = flushDenormal(b1 * x - a1 * y + z2);
        z2 = flushDenormal(b2 * x - a2 * y);
        return y;
    }

    void reset() noexcept { z1 = z2 = 0.0; }
};

struct FxAutoGain {
    double gain = 1.0;
    double energyCoef = 0.0, gainCoef = 0.0;
    double inputE = 0.0, wetE = 0.0, target = 1.0;
    int tick = 0;

    void prepare(double sr) noexcept {
        energyCoef = 1.0 - std::exp(-1.0 / (0.3 * sr));
        gainCoef   = 1.0 - std::exp(-1.0 / (0.15 * sr));
        reset();
    }

    void reset() noexcept {
        inputE = wetE = 0.0;
        gain = target = 1.0;
        tick = 0;
    }

    inline double next(double inL, double inR, double wetL, double wetR) noexcept {
        const double inP  = 0.5 * (inL * inL + inR * inR);
        const double wetP = 0.5 * (wetL * wetL + wetR * wetR);
        inputE = flushDenormal(inputE + (inP - inputE) * energyCoef);
        wetE   = flushDenormal(wetE + (wetP - wetE) * energyCoef);
        if (tick == 0 && inP > 1.0e-12 && inputE > 1.0e-12 && wetE > 1.0e-16) {
            target = std::clamp(std::sqrt(inputE / wetE), 0.003981071706, 15.848931925);
        }
        tick = (tick + 1) & 15;
        gain += (target - gain) * gainCoef;
        return gain;
    }
};

struct FxPeakGuard {
    static constexpr double kFeedbackCeiling = 0.8912509381337456; // -1 dBFS
    static constexpr double kInternalCeiling = 16.0;               // +24 dBFS
    double gain = 1.0, release = 0.0, ceiling = kInternalCeiling;

    void prepare(double sr, double ceil = kInternalCeiling) noexcept {
        release = 1.0 - std::exp(-1.0 / (0.08 * sr));
        ceiling = ceil;
        reset();
    }
    void reset() noexcept { gain = 1.0; }

    inline double gainFor(double l, double r) noexcept {
        if (!std::isfinite(l) || !std::isfinite(r)) return 0.0;
        const double pk = std::max(std::abs(l), std::abs(r));
        const double req = (pk > ceiling) ? (ceiling / pk) : 1.0;
        gain = std::min(req, gain + (1.0 - gain) * release);
        if (req == 1.0 && 1.0 - gain < 1.0e-8) gain = 1.0;
        return gain;
    }
};

struct FxDelayLine {
    std::vector<float> buf;
    uint32_t w = 0, mask = 0;
    double maxDelay = 0.0;

    void prepare(int maxSamples) {
        const int req = std::max(4, maxSamples) + 4;
        int sz = 4;
        while (sz < req && sz < (1 << 24)) sz <<= 1;
        buf.assign(static_cast<size_t>(sz), 0.0f);
        mask = static_cast<uint32_t>(sz - 1);
        maxDelay = static_cast<double>(sz - 4);
        w = 0;
    }

    void reset() noexcept {
        std::fill(buf.begin(), buf.end(), 0.0f);
        w = 0;
    }

    inline void write(float x) noexcept {
        if (buf.empty()) return;
        buf[w] = x;
        w = (w + 1u) & mask;
    }

    inline float readHermite(double delaySamples) const noexcept {
        if (buf.empty()) return 0.0f;
        const double minD = (maxDelay >= 2.0) ? 2.0 : 0.0;
        if (!std::isfinite(delaySamples)) delaySamples = minD;
        const double d = std::clamp(delaySamples, minD, maxDelay);
        const uint32_t dInt = static_cast<uint32_t>(d);
        const float t = static_cast<float>(d - static_cast<double>(dInt));
        const float y0 = buf[(w - dInt + 1u) & mask];
        const float y1 = buf[(w - dInt) & mask];
        const float y2 = buf[(w - dInt - 1u) & mask];
        const float y3 = buf[(w - dInt - 2u) & mask];
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + y1;
    }
};

struct TapePhasor {
    double re = 1.0, im = 0.0, c = 1.0, s = 0.0, hz = 0.0, initPhase = 0.0;
    void prepare(double freqHz, double phase0, double sr) noexcept {
        hz = freqHz; initPhase = phase0;
        const double w = kTwoPi * hz / sr;
        c = std::cos(w); s = std::sin(w);
        sync(0.0);
    }
    void sync(double tSec) noexcept {
        const double ph = kTwoPi * hz * tSec + initPhase;
        re = std::cos(ph); im = std::sin(ph);
    }
    inline double step() noexcept {
        const double out = im;
        const double nRe = re * c - im * s;
        const double nIm = re * s + im * c;
        re = nRe; im = nIm;
        return out;
    }
    inline void renorm() noexcept {
        const double g = 0.5 * (3.0 - (re * re + im * im));
        re *= g; im *= g;
    }
};

// --- 1. FableSynth 3-Band OTT Compressor ---
struct OttStage {
    double sr = 48000.0, lowCoef = 0.0, highCoef = 0.0, smooth = 0.0;
    double depthTarget = 0.0, depth = 0.0;
    double up = 1.0, down = 1.0, time = 0.0;
    std::array<double, 4> split{};
    std::array<double, 3> env{}, gain{ 1.0, 1.0, 1.0 }, grDb{};
    std::array<double, 3> attack{}, release{};
    FxAutoGain autoGain;

    static inline double softRamp(double u, double w) noexcept {
        const double half = 0.5 * w;
        if (u <= -half) return 0.0;
        if (u < half) {
            const double t = u + half;
            return (t * t) / (2.0 * w);
        }
        return u;
    }

    void prepare(double sampleRate) noexcept {
        sr = std::max(sampleRate, 8000.0);
        lowCoef  = 1.0 - std::exp(-kTwoPi * 120.0 / sr);
        highCoef = 1.0 - std::exp(-kTwoPi * 2500.0 / sr);
        smooth   = 1.0 - std::exp(-1.0 / (0.015 * sr));
        autoGain.prepare(sr);
        time = 0.0;
        setParams(false, 0.35f, 1.0f, 1.0f, 1.0f);
        reset();
    }

    void setParams(bool on, float d, float t, float u, float dn) noexcept {
        depthTarget = on ? std::clamp(static_cast<double>(d), 0.0, 1.0) : 0.0;
        up   = std::clamp(static_cast<double>(u), 0.0, 2.0);
        down = std::clamp(static_cast<double>(dn), 0.0, 2.0);
        const double tc = std::clamp(static_cast<double>(t), 0.01, 10.0);
        if (std::abs(tc - time) > 1.0e-7) {
            time = tc;
            static constexpr double kAtt[3] = { 0.008, 0.003, 0.001 };
            static constexpr double kRel[3] = { 0.18, 0.12, 0.08 };
            for (int b = 0; b < 3; ++b) {
                attack[static_cast<size_t>(b)]  = 1.0 - std::exp(-1.0 / (std::max(1.0e-4, kAtt[b] * time) * sr));
                release[static_cast<size_t>(b)] = 1.0 - std::exp(-1.0 / (std::max(1.0e-4, kRel[b] * time) * sr));
            }
        }
    }

    void reset() noexcept {
        split.fill(0.0);
        env.fill(0.0);
        gain.fill(1.0);
        grDb.fill(0.0);
        depth = 0.0;
        autoGain.reset();
    }

    inline void processSample(double inL, double inR, double& outL, double& outR) noexcept {
        if (depthTarget == 0.0 && depth < 1.0e-6) {
            if (depth != 0.0) { depth = 0.0; reset(); }
            outL = inL; outR = inR;
            return;
        }
        split[0] = flushDenormal(split[0] + lowCoef  * (inL - split[0]));
        split[1] = flushDenormal(split[1] + lowCoef  * (inR - split[1]));
        split[2] = flushDenormal(split[2] + highCoef * (inL - split[0] - split[2]));
        split[3] = flushDenormal(split[3] + highCoef * (inR - split[1] - split[3]));

        const double bL[3] = { split[0], split[2], inL - split[0] - split[2] };
        const double bR[3] = { split[1], split[3], inR - split[1] - split[3] };
        double wetL = 0.0, wetR = 0.0;

        for (int b = 0; b < 3; ++b) {
            const size_t bi = static_cast<size_t>(b);
            const double pk = std::max(std::abs(bL[b]), std::abs(bR[b]));
            env[bi] = flushDenormal(env[bi] + (pk - env[bi]) * (pk > env[bi] ? attack[bi] : release[bi]));
            const double db = 20.0 * std::log10(std::max(1.0e-9, env[bi]));
            const double floor = std::clamp((db + 90.0) / 18.0, 0.0, 1.0);
            const double boost = std::min(24.0, softRamp(-36.0 - db, 6.0) * 0.75) * up * floor;
            const double cut   = softRamp(db + 18.0, 6.0) * 0.9 * down;
            const double targetGr = boost - cut;
            grDb[bi] = flushDenormal(grDb[bi] + (targetGr - grDb[bi]) * (targetGr < grDb[bi] ? attack[bi] : release[bi]));
            gain[bi] = (grDb[bi] == 0.0) ? 1.0 : std::exp(grDb[bi] * kDbToLn);
            wetL += bL[b] * gain[bi];
            wetR += bR[b] * gain[bi];
        }
        depth += (depthTarget - depth) * smooth;
        const double comp = autoGain.next(inL, inR, wetL, wetR);
        outL = inL + depth * (wetL * comp - inL);
        outR = inR + depth * (wetR * comp - inR);
    }
};

// --- 2. FableSynth Soft-Knee Bus Compressor ---
struct BusCompStage {
    double sr = 48000.0, smooth = 0.0, attack = 0.0, release = 0.0;
    bool wetTarget = false, autoOn = true;
    double wet = 0.0, threshold = -16.0, thresholdTarget = -16.0;
    double ratio = 4.0, ratioTarget = 4.0;
    double env = 0.0, gain = 1.0, grDb = 0.0;
    FxAutoGain autoGain;

    static inline double compGainDb(double xDb, double thr, double rat) noexcept {
        const double over = xDb - thr;
        if (over <= 0.0) return 0.0;
        const double slope = 1.0 / rat - 1.0;
        if (over < 9.0) return slope * over * over / 18.0;
        return slope * (over - 4.5);
    }

    void prepare(double sampleRate) noexcept {
        sr = std::max(sampleRate, 8000.0);
        smooth  = 1.0 - std::exp(-1.0 / (0.02 * sr));
        attack  = 1.0 - std::exp(-1.0 / (0.003 * sr));
        release = 1.0 - std::exp(-1.0 / (0.25 * sr));
        autoGain.prepare(sr);
        reset();
    }

    void setParams(bool on, bool useAuto, float thrDb, float attS, float relS, float rat) noexcept {
        wetTarget = on;
        autoOn = useAuto;
        attack  = 1.0 - std::exp(-1.0 / (std::clamp(static_cast<double>(attS), 0.0001, 0.1) * sr));
        release = 1.0 - std::exp(-1.0 / (std::clamp(static_cast<double>(relS), 0.01, 2.0) * sr));
        thresholdTarget = std::clamp(static_cast<double>(thrDb), -40.0, 0.0);
        ratioTarget     = std::clamp(static_cast<double>(rat), 1.0, 20.0);
    }

    void reset() noexcept {
        env = 0.0; gain = 1.0; grDb = 0.0; wet = 0.0;
        autoGain.reset();
    }

    inline void processSample(double inL, double inR, double& outL, double& outR) noexcept {
        if (!wetTarget && wet < 1.0e-6) {
            if (wet != 0.0) { wet = 0.0; reset(); }
            outL = inL; outR = inR;
            return;
        }
        const double pk = std::max(std::abs(inL), std::abs(inR));
        env = flushDenormal(env + (pk - env) * (pk > env ? attack : release));
        threshold += (thresholdTarget - threshold) * smooth;
        ratio     += (ratioTarget - ratio) * smooth;
        const double envDb = 20.0 * std::log10(std::max(1.0e-9, env));
        grDb = compGainDb(envDb, threshold, ratio);
        gain = (grDb == 0.0) ? 1.0 : std::exp(grDb * kDbToLn);
        const double autoG = autoGain.next(inL, inR, gain * inL, gain * inR);
        const double g = autoOn ? (gain * autoG) : gain;
        wet += ((wetTarget ? 1.0 : 0.0) - wet) * smooth;
        outL = inL + wet * (g * inL - inL);
        outR = inR + wet * (g * inR - inR);
    }
};

// --- 3. Modern 8-Channel Velvet-Noise + 2-Stage Paraunitary FFM + Givens Jot ROOM FDN ---
//   - Replaces legacy metallic Freeverb combs with studio-grade Schlecht/Valimaki FDN
//   - 24-tap stereo Velvet-Noise input diffuser (0 multiplies, SR-invariant ms taps)
//   - 2-stage paraunitary Filter Feedback Matrix: H_8 * D_short(z) * H_8
//   - 4 slow pitch-free quadrature Givens rotations (0.17..0.43 Hz, 0 trig/sample)
//   - Jot per-line HF absorption shelf + strictly passive normalized 18 Hz DC blockers
struct RoomFdnTank {
    static constexpr int kCh = 8;
    static constexpr int kVelTaps = 24;
    static constexpr double kH8Scale = 0.35355339059327376; // 1 / sqrt(8)
    static constexpr double kVelNorm = 0.20412414523193151; // 1 / sqrt(24)

    // Mutually incommensurate prime-like main FDN delay times (ms) and short FFM scattering delays (ms)
    static constexpr std::array<double, kCh> kMainMs  = { 23.17, 27.43, 31.89, 36.71, 41.93, 47.61, 53.87, 60.73 };
    static constexpr std::array<double, kCh> kShortMs = {  1.13,  1.87,  2.71,  3.67,  4.89,  6.13,  7.61,  9.29 };
    static constexpr std::array<double, 4>   kGivensHz    = { 0.17, 0.23, 0.31, 0.43 };
    static constexpr std::array<double, 4>   kGivensPhase = { 0.0, 0.7853981633974483, 1.5707963267948966, 2.356194490192345 };

    // Deterministic balanced (+/-1, exact zero DC sum) 24-tap stereo velvet-noise diffuser (0.38..17.8 ms)
    static constexpr std::array<double, kVelTaps> kVelMsL = {
        0.38,  1.09,  1.83,  2.54,  3.29,  4.01,  4.78,  5.49,
        6.23,  6.98,  7.71,  8.46,  9.19,  9.94, 10.67, 11.42,
       12.16, 12.91, 13.64, 14.39, 15.13, 15.88, 16.61, 17.36
    };
    static constexpr std::array<double, kVelTaps> kVelMsR = {
        0.52,  1.24,  1.97,  2.71,  3.44,  4.18,  4.91,  5.66,
        6.39,  7.13,  7.88,  8.61,  9.36, 10.09, 10.84, 11.57,
       12.31, 13.06, 13.79, 14.54, 15.28, 16.02, 16.77, 17.51
    };
    static constexpr std::array<int8_t, kVelTaps> kVelSignL = {
        +1, -1, +1, +1, -1, -1, +1, -1, -1, +1, -1, +1,
        +1, -1, -1, +1, -1, +1, +1, -1, +1, -1, -1, +1
    };
    static constexpr std::array<int8_t, kVelTaps> kVelSignR = {
        -1, +1, -1, +1, +1, -1, -1, +1, +1, -1, +1, -1,
        -1, +1, +1, -1, +1, -1, -1, +1, -1, +1, +1, -1
    };

    struct FixedRing {
        std::vector<float> buf;
        int len = 2;
        int idx = 0;

        void prepare(int length) {
            len = std::max(2, length);
            buf.assign(static_cast<size_t>(len), 0.0f);
            idx = 0;
        }
        void reset() noexcept {
            std::fill(buf.begin(), buf.end(), 0.0f);
            idx = 0;
        }
        inline double readWrite(double x) noexcept {
            const double out = static_cast<double>(buf[static_cast<size_t>(idx)]);
            buf[static_cast<size_t>(idx)] = static_cast<float>(flushDenormal(x));
            if (++idx >= len) idx = 0;
            return out;
        }
    };

    double sr = 48000.0;

    // Input HPF & power-of-2 stereo velvet diffuser ring
    double inHpCoef = 0.01, inHpL = 0.0, inHpR = 0.0;
    std::vector<float> velBufL, velBufR;
    uint32_t velMask = 0, velW = 0;
    std::array<uint32_t, kVelTaps> velOffL{}, velOffR{};

    // 8-channel main FDN tank + 8 short FFM scattering delays
    std::array<FixedRing, kCh> mainLines{};
    std::array<FixedRing, kCh> shortLines{};
    std::array<double, kCh> loopSec{};

    // Jot per-line absorption (1st-order TPT HF shelf + passive 18 Hz DC blocker)
    std::array<double, kCh> gDc{};
    std::array<double, kCh> hfRatio{};
    std::array<double, kCh> lpState{};
    std::array<DcBlocker, kCh> dcBlockers{};
    double shelfA = 0.5;

    // 4 slow pitch-free quadrature Givens rotation oscillators
    std::array<TapePhasor, 4> givensOsc{};
    uint32_t renormTick = 0;

    double outL = 0.0, outR = 0.0;

    static inline void hadamard8(std::array<double, kCh>& x) noexcept {
        for (int i = 0; i < 8; i += 2) {
            const double a = x[static_cast<size_t>(i)];
            const double b = x[static_cast<size_t>(i + 1)];
            x[static_cast<size_t>(i)]     = a + b;
            x[static_cast<size_t>(i + 1)] = a - b;
        }
        for (int i = 0; i < 8; i += 4) {
            for (int j = 0; j < 2; ++j) {
                const double a = x[static_cast<size_t>(i + j)];
                const double b = x[static_cast<size_t>(i + j + 2)];
                x[static_cast<size_t>(i + j)]     = a + b;
                x[static_cast<size_t>(i + j + 2)] = a - b;
            }
        }
        for (int j = 0; j < 4; ++j) {
            const double a = x[static_cast<size_t>(j)];
            const double b = x[static_cast<size_t>(j + 4)];
            x[static_cast<size_t>(j)]     = (a + b) * kH8Scale;
            x[static_cast<size_t>(j + 4)] = (a - b) * kH8Scale;
        }
    }

    void prepare(double sampleRate) {
        sr = std::max(sampleRate, 8000.0);
        inHpCoef = 1.0 - std::exp(-kTwoPi * std::min(85.0, 0.40 * sr) / sr);

        // Pre-allocate stereo velvet ring (~22 ms)
        const uint32_t needVel = static_cast<uint32_t>(std::ceil(0.022 * sr)) + 16u;
        uint32_t velSz = 16u;
        while (velSz < needVel) velSz <<= 1;
        velBufL.assign(velSz, 0.0f);
        velBufR.assign(velSz, 0.0f);
        velMask = velSz - 1u;
        velW = 0;
        for (int i = 0; i < kVelTaps; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const uint32_t oL = static_cast<uint32_t>(std::lround(kVelMsL[idx] * 0.001 * sr));
            const uint32_t oR = static_cast<uint32_t>(std::lround(kVelMsR[idx] * 0.001 * sr));
            velOffL[idx] = std::clamp(oL, 1u, velMask - 1u);
            velOffR[idx] = std::clamp(oR, 1u, velMask - 1u);
        }

        double meanShortSec = 0.0;
        for (int i = 0; i < kCh; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const int sLen = std::max(2, static_cast<int>(std::lround(kShortMs[idx] * 0.001 * sr)));
            shortLines[idx].prepare(sLen);
            meanShortSec += static_cast<double>(sLen) / sr;
        }
        meanShortSec /= static_cast<double>(kCh);

        for (int i = 0; i < kCh; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const int mLen = std::max(4, static_cast<int>(std::lround(kMainMs[idx] * 0.001 * sr)));
            mainLines[idx].prepare(mLen);
            loopSec[idx] = static_cast<double>(mLen) / sr + meanShortSec;
            dcBlockers[idx].prepare(sr, 18.0);
        }

        for (int k = 0; k < 4; ++k) {
            const size_t ku = static_cast<size_t>(k);
            givensOsc[ku].prepare(kGivensHz[ku], kGivensPhase[ku], sr);
        }

        setParams(0.72, 0.42);
        reset();
    }

    void reset() noexcept {
        inHpL = inHpR = 0.0;
        std::fill(velBufL.begin(), velBufL.end(), 0.0f);
        std::fill(velBufR.begin(), velBufR.end(), 0.0f);
        velW = 0;
        for (int i = 0; i < kCh; ++i) {
            const size_t idx = static_cast<size_t>(i);
            mainLines[idx].reset();
            shortLines[idx].reset();
            lpState[idx] = 0.0;
            dcBlockers[idx].reset();
        }
        for (auto& osc : givensOsc) osc.sync(0.0);
        renormTick = 0;
        outL = outR = 0.0;
    }

    void setParams(double size, double dampAmt) noexcept {
        const double s = std::clamp(size, 0.0, 1.0);
        const double d = std::clamp(dampAmt, 0.0, 1.0);

        // Smooth room RT60: 0.25 s (tight room) -> 6.0 s (lush hall)
        const double rt60Dc = 0.25 * std::pow(24.0, s);
        const double hfScale = 0.85 * std::pow(0.14, d);
        const double rt60Hf = std::max(0.08, rt60Dc * hfScale);

        constexpr double kNeg3Ln10 = -6.90775527898213705205;
        const double invT60Dc = kNeg3Ln10 / rt60Dc;
        const double invT60Hf = kNeg3Ln10 / rt60Hf;

        for (int i = 0; i < kCh; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const double dc = std::clamp(std::exp(invT60Dc * loopSec[idx]), 0.0, 0.992);
            const double hf = std::clamp(std::exp(invT60Hf * loopSec[idx]), 0.0, dc);
            gDc[idx] = dc;
            hfRatio[idx] = (dc > 1.0e-9) ? (hf / dc) : 1.0;
        }

        const double shelfHz = std::clamp(2600.0 + 3800.0 * (1.0 - d), 900.0, 0.42 * sr);
        const double gShelf = std::tan(kPi * shelfHz / sr);
        shelfA = gShelf / (1.0 + gShelf);
    }

    inline void process(double inL, double inR) noexcept {
        // 1. Sub-85 Hz input HPF + 24-tap 0-multiply stereo Velvet-Noise input diffuser
        inHpL = flushDenormal(inHpL + inHpCoef * (inL - inHpL));
        inHpR = flushDenormal(inHpR + inHpCoef * (inR - inHpR));
        const double hpL = inL - inHpL;
        const double hpR = inR - inHpR;

        velBufL[velW] = static_cast<float>(flushDenormal(hpL));
        velBufR[velW] = static_cast<float>(flushDenormal(hpR));
        const uint32_t curW = velW;
        velW = (velW + 1u) & velMask;

        double vSumL = 0.0, vSumR = 0.0;
        for (int i = 0; i < kVelTaps; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const double xL = static_cast<double>(velBufL[(curW - velOffL[idx]) & velMask]);
            const double xR = static_cast<double>(velBufR[(curW - velOffR[idx]) & velMask]);
            vSumL += (kVelSignL[idx] > 0) ? xL : -xL;
            vSumR += (kVelSignR[idx] > 0) ? xR : -xR;
        }
        const double diffL = 0.52 * hpL + 0.48 * (vSumL * kVelNorm);
        const double diffR = 0.52 * hpR + 0.48 * (vSumR * kVelNorm);

        // 2. Read 8 main FDN lines & apply strictly passive Jot absorption + 18 Hz DC blockers
        std::array<double, kCh> tapped{};
        std::array<double, kCh> fb{};
        for (int i = 0; i < kCh; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const double raw = static_cast<double>(mainLines[idx].buf[static_cast<size_t>(mainLines[idx].idx)]);
            const double v = (raw - lpState[idx]) * shelfA;
            const double lp = v + lpState[idx];
            lpState[idx] = flushDenormal(lp + v);
            const double shelfOut = hfRatio[idx] * raw + (1.0 - hfRatio[idx]) * lp;
            const double cleaned = flushDenormal(dcBlockers[idx].process(shelfOut));
            tapped[idx] = cleaned;
            fb[idx] = cleaned * gDc[idx];
        }

        // 3. 2-Stage Paraunitary Filter Feedback Matrix: M(z) = H_8 * D_short(z) * H_8
        hadamard8(fb);
        for (int i = 0; i < kCh; ++i) {
            const size_t idx = static_cast<size_t>(i);
            fb[idx] = shortLines[idx].readWrite(fb[idx]);
        }
        hadamard8(fb);

        // 4. 4 Slow Pitch-Free Orthogonal Givens Rotations (zero trig/sample!)
        for (int k = 0; k < 4; ++k) {
            const size_t ku = static_cast<size_t>(k);
            (void)givensOsc[ku].step();
            const double c = givensOsc[ku].re;
            const double s = givensOsc[ku].im;
            const size_t i0 = ku * 2u;
            const size_t i1 = i0 + 1u;
            const double a = fb[i0];
            const double b = fb[i1];
            fb[i0] =  c * a + s * b;
            fb[i1] = -s * a + c * b;
        }
        if ((++renormTick & 1023u) == 0u) {
            for (auto& osc : givensOsc) osc.renorm();
        }

        // 5. Write back into 8 main FDN delay lines with balanced decorrelated stereo injection
        const double inL8 = diffL * kH8Scale;
        const double inR8 = diffR * kH8Scale;
        const double inj[kCh] = { +inL8, +inR8, -inL8, -inR8, +inL8, -inR8, -inL8, +inR8 };
        for (int i = 0; i < kCh; ++i) {
            const size_t idx = static_cast<size_t>(i);
            (void)mainLines[idx].readWrite(fb[idx] + inj[i]);
        }

        // 6. Zero-sum mutually orthogonal stereo readout
        const double tapL = (tapped[0] - tapped[2] + tapped[4] - tapped[6])
                          + 0.5 * (tapped[1] - tapped[3] - tapped[5] + tapped[7]);
        const double tapR = (tapped[1] - tapped[3] + tapped[5] - tapped[7])
                          + 0.5 * (-tapped[0] + tapped[2] + tapped[4] - tapped[6]);
        outL = 0.24 * tapL;
        outR = 0.24 * tapR;
    }
};

// --- 4. FableSynth Dattorro 1997 PLATE Reverb ---
struct PlateLine {
    std::vector<float> buf;
    int len = 2, n = 6, w = 0;
    void prepare(int length) { len = std::max(2, length); n = len + 6; buf.assign(static_cast<size_t>(n), 0.0f); w = 0; }
    void reset() noexcept { std::fill(buf.begin(), buf.end(), 0.0f); w = 0; }
    inline float tap(int d) const noexcept {
        int i = w - d;
        if (i < 0) i += n;
        else if (i >= n) i -= n;
        return buf[static_cast<size_t>(i)];
    }
    inline double tapFrac(double d) const noexcept {
        if (!std::isfinite(d)) d = 2.0;
        d = std::clamp(d, 2.0, static_cast<double>(len));
        const double fl = std::floor(d);
        const int i = static_cast<int>(fl);
        const double t = d - fl;
        const double y0 = tap(i - 1), y1 = tap(i), y2 = tap(i + 1), y3 = tap(i + 2);
        const double c1 = 0.5 * (y2 - y0);
        const double c2 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
        const double c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + y1;
    }
    inline void write(double x) noexcept {
        buf[static_cast<size_t>(w)] = static_cast<float>(flushDenormal(x));
        if (++w >= n) w = 0;
    }
};

struct PlateTank {
    static constexpr double kFs = 29761.0;
    static constexpr int kInAp[6] = { 142, 107, 379, 277, 613, 491 };
    static constexpr double kInG[6] = { 0.75, 0.75, 0.625, 0.625, 0.6, 0.6 };
    static constexpr double kExcursion = 16.0;
    static constexpr double kModHz[2] = { 0.5, 0.31 };
    static constexpr double kDiffusion1 = 0.7;
    static constexpr int kLines[6] = { 4453, 3720, 1800, 4217, 3163, 2656 };
    struct Tap { int line, pos, sign; };
    static constexpr Tap kTapsL[7] = { {3, 266, 1}, {3, 2974, 1}, {5, 1913, -1}, {4, 1996, 1}, {0, 1990, -1}, {2, 187, -1}, {1, 1066, -1} };
    static constexpr Tap kTapsR[7] = { {0, 353, 1}, {0, 3627, 1}, {2, 1228, -1}, {1, 2673, 1}, {3, 2111, -1}, {5, 335, -1}, {4, 121, -1} };
    static constexpr double kBranchSec = (672 + 4453 + 1800 + 3720 + 908 + 4217 + 2656 + 3163) / 2.0 / kFs;

    double sr = 48000.0;
    std::array<PlateLine, 6> inAp{}, lines{};
    std::array<PlateLine, 2> modAp{};
    int modLen[2] = { 2, 2 }, tapL[7] = { 0 }, tapR[7] = { 0 };
    double exc = 0.0, modCos[2] = { 1.0, 1.0 }, modSin[2] = { 0.0, 0.0 }, hpK = 0.0;
    double decay = 0.5, diffusion2 = 0.5, damp = 0.0;
    double hp = 0.0, lpL = 0.0, lpR = 0.0;
    double osc0Re = 1.0, osc0Im = 0.0, osc1Re = 0.0, osc1Im = 1.0;
    uint32_t renormTick = 0;
    double outL = 0.0, outR = 0.0;

    void prepare(double sampleRate) {
        sr = std::max(sampleRate, 8000.0);
        const double k = sr / kFs;
        auto len = [k](int n) { return std::max(2, static_cast<int>(std::lround(n * k))); };
        for (size_t i = 0; i < 6; ++i) inAp[i].prepare(len(kInAp[i]));
        exc = kExcursion * k;
        modLen[0] = len(672); modLen[1] = len(908);
        for (size_t i = 0; i < 2; ++i) modAp[i].prepare(modLen[i] + static_cast<int>(std::ceil(exc)) + 4);
        for (size_t i = 0; i < 6; ++i) lines[i].prepare(len(kLines[i]));
        auto pos = [&](const Tap& t) {
            return std::min(lines[static_cast<size_t>(t.line)].len, std::max(1, static_cast<int>(std::lround(t.pos * k))));
        };
        for (size_t i = 0; i < 7; ++i) { tapL[i] = pos(kTapsL[i]); tapR[i] = pos(kTapsR[i]); }
        for (size_t i = 0; i < 2; ++i) {
            const double inc = kTwoPi * kModHz[i] / sr;
            modCos[i] = std::cos(inc);
            modSin[i] = std::sin(inc);
        }
        hpK = 1.0 - std::exp(-kTwoPi * 120.0 / sr);
        setParams(0.5, 0.5);
        reset();
    }

    void reset() noexcept {
        for (auto& l : inAp) l.reset();
        for (auto& l : modAp) l.reset();
        for (auto& l : lines) l.reset();
        hp = lpL = lpR = 0.0;
        osc0Re = 1.0; osc0Im = 0.0;
        osc1Re = 0.0; osc1Im = 1.0;
        renormTick = 0;
        outL = outR = 0.0;
    }

    void setParams(double size, double dampAmt) noexcept {
        const double s = std::clamp(size, 0.0, 1.0);
        const double rt60 = (-3.0 * 0.0312) / std::log10(0.7 + 0.28 * s);
        decay = std::pow(10.0, (-3.0 * kBranchSec) / (2.0 * rt60));
        diffusion2 = std::clamp(decay + 0.15, 0.25, 0.5);
        const double dampHz = 16000.0 * std::pow(2.0, -4.2 * std::clamp(dampAmt, 0.0, 1.0));
        damp = std::exp(-kTwoPi * dampHz / sr);
    }

    inline void process(double x) noexcept {
        hp = flushDenormal(hp + hpK * (x - hp));
        x -= hp;
        for (size_t i = 0; i < 6; ++i) {
            auto& line = inAp[i];
            const double g = kInG[i];
            const double d = line.tap(line.len);
            const double v = x - g * d;
            line.write(v);
            x = d + g * v;
        }
        const double endL = lines[1].tap(lines[1].len);
        const double endR = lines[4].tap(lines[4].len);

        const double n0Re = osc0Re * modCos[0] - osc0Im * modSin[0];
        const double n0Im = osc0Re * modSin[0] + osc0Im * modCos[0];
        osc0Re = n0Re; osc0Im = n0Im;
        const double n1Re = osc1Re * modCos[1] - osc1Im * modSin[1];
        const double n1Im = osc1Re * modSin[1] + osc1Im * modCos[1];
        osc1Re = n1Re; osc1Im = n1Im;
        if ((++renormTick & 1023u) == 0u) {
            const double g0 = 0.5 * (3.0 - (osc0Re * osc0Re + osc0Im * osc0Im));
            osc0Re *= g0; osc0Im *= g0;
            const double g1 = 0.5 * (3.0 - (osc1Re * osc1Re + osc1Im * osc1Im));
            osc1Re *= g1; osc1Im *= g1;
        }

        // Left branch
        double a = x + decay * endR;
        double d = modAp[0].tapFrac(modLen[0] + exc * osc0Im);
        double v = a + kDiffusion1 * d;
        modAp[0].write(v);
        a = d - kDiffusion1 * v;
        d = lines[0].tap(lines[0].len); lines[0].write(a);
        lpL = flushDenormal(d + damp * (lpL - d));
        a = lpL * decay;
        d = lines[2].tap(lines[2].len);
        v = a - diffusion2 * d;
        lines[2].write(v);
        lines[1].write(d + diffusion2 * v);

        // Right branch
        a = x + decay * endL;
        d = modAp[1].tapFrac(modLen[1] + exc * osc1Im);
        v = a + kDiffusion1 * d;
        modAp[1].write(v);
        a = d - kDiffusion1 * v;
        d = lines[3].tap(lines[3].len); lines[3].write(a);
        lpR = flushDenormal(d + damp * (lpR - d));
        a = lpR * decay;
        d = lines[5].tap(lines[5].len);
        v = a - diffusion2 * d;
        lines[5].write(v);
        lines[4].write(d + diffusion2 * v);

        double l = 0.0, r = 0.0;
        for (size_t i = 0; i < 7; ++i) {
            l += static_cast<double>(kTapsL[i].sign) * static_cast<double>(lines[static_cast<size_t>(kTapsL[i].line)].tap(tapL[i]));
            r += static_cast<double>(kTapsR[i].sign) * static_cast<double>(lines[static_cast<size_t>(kTapsR[i].line)].tap(tapR[i]));
        }
        outL = 0.6 * l;
        outR = 0.6 * r;
    }
};

} // namespace fx_detail

// ============================================================================
// Complete CHIMERAX Master FX Rack (Runs LAST at Host Sample Rate)
//   OTT -> COMP -> CHORUS -> TAPE ECHO -> REVERB (ROOM / PLATE)
// ============================================================================
class MasterFxChain {
public:
    static constexpr double kPlateGain = 0.62;

    void prepare(double sampleRate) {
        sr = std::max(sampleRate, 8000.0);
        meter.prepare(sr);

        room.prepare(sr);
        plate.prepare(sr);

        chDl1.prepare(static_cast<int>(0.05 * sr));
        chDl2.prepare(static_cast<int>(0.05 * sr));
        dlL.prepare(static_cast<int>(2.0 * sr) + 4);
        dlR.prepare(static_cast<int>(2.0 * sr) + 4);

        tapeOsc[0].prepare(0.23, 0.0, sr);
        tapeOsc[1].prepare(0.37, 0.0, sr);
        tapeOsc[2].prepare(6.70, 0.0, sr);
        tapeOsc[3].prepare(0.23, 1.8, sr);
        tapeOsc[4].prepare(0.41, 0.7, sr);
        tapeOsc[5].prepare(8.30, 1.1, sr);

        chWet.setTime(0.02, sr); chDry.setTime(0.02, sr);
        chRateSm.setTime(0.02, sr); chDepthSm.setTime(0.02, sr);
        dlTime.setTime(0.08, sr); dlFb.setTime(0.02, sr);
        dlWet.setTime(0.02, sr); dlDry.setTime(0.02, sr);
        dlSat.setTime(0.03, sr); dlWow.setTime(0.03, sr);
        dlFlutter.setTime(0.03, sr); dlWidth.setTime(0.03, sr); dlMode.setTime(0.03, sr);
        dlToneLog.setTime(0.03, sr);
        verbWet.setTime(0.02, sr); verbDry.setTime(0.02, sr);
        verbSizeSm.setTime(0.02, sr); verbDampSm.setTime(0.02, sr);
        verbXfTotal = std::max(1, static_cast<int>(std::lround(0.004 * sr)));

        dlDampL.lowpass(4500.0, 0.707, sr); dlDampR.lowpass(4500.0, 0.707, sr);
        dlHpL.highpass(45.0, 0.707, sr);    dlHpR.highpass(45.0, 0.707, sr);

        ott.prepare(sr);
        comp.prepare(sr);
        fbGuard.prepare(sr, fx_detail::FxPeakGuard::kFeedbackCeiling);
        outGuard.prepare(sr, fx_detail::FxPeakGuard::kInternalCeiling);

        primed = false;
        reset();
    }

    void reset() noexcept {
        meter.reset();
        ott.reset();
        comp.reset();
        chDl1.reset(); chDl2.reset();
        dlL.reset(); dlR.reset();
        dlDampL.reset(); dlDampR.reset();
        dlHpL.reset(); dlHpR.reset();
        dlSatL.reset(); dlSatR.reset();
        resetRoom();
        plate.reset();
        fbGuard.reset();
        outGuard.reset();

        chPhase = 0.0;
        tapeClock = 0.0;
        for (auto& osc : tapeOsc) osc.sync(0.0);
        tapeRenormTick = 0;
        dlDriftL = dlDriftR = 0.0;
        verbXfLeft = 0;
        verbCoefCountdown = 0;
        chorusGated = delayGated = verbGated = false;

        chWet.snap(chWet.target); chDry.snap(chDry.target);
        chRateSm.snap(chRateSm.target); chDepthSm.snap(chDepthSm.target);
        dlTime.snap(dlTime.target); dlFb.snap(dlFb.target);
        dlWet.snap(dlWet.target); dlDry.snap(dlDry.target);
        dlSat.snap(dlSat.target); dlWow.snap(dlWow.target);
        dlFlutter.snap(dlFlutter.target); dlWidth.snap(dlWidth.target); dlMode.snap(dlMode.target);
        dlToneLog.snap(dlToneLog.target);
        dlToneCur = std::exp2(dlToneLog.cur);
        dlDampL.lowpass(dlToneCur, 0.707, sr); dlDampR.lowpass(dlToneCur, 0.707, sr);
        verbWet.snap(verbWet.target); verbDry.snap(verbDry.target);
        verbSizeSm.snap(verbSizeSm.target); verbDampSm.snap(verbDampSm.target);
        applyReverbCoefs(verbSizeSm.cur, verbDampSm.cur);
    }

    void setParams(const MasterFxParams& p) noexcept {
        auto mixW = [](bool on, double amt) noexcept { return on ? std::sin(std::clamp(amt, 0.0, 1.0) * 0.5 * kPi) : 0.0; };
        auto mixD = [](bool on, double amt) noexcept { return on ? std::cos(std::clamp(amt, 0.0, 1.0) * 0.5 * kPi) : 1.0; };

        ott.setParams(p.ottOn, p.ottDepth, p.ottTime, p.ottUp, p.ottDown);
        comp.setParams(p.compOn, p.compAuto, p.compThresh, p.compAttack, p.compRelease, p.compRatio);

        chorusOff = !p.chorusOn;
        chRateSm.target  = std::clamp(static_cast<double>(p.chorusRate), 0.05, 6.0);
        chDepthSm.target = std::clamp(static_cast<double>(p.chorusDepth), 0.0, 1.0);
        chWet.target = mixW(p.chorusOn, p.chorusMix * 0.8);
        chDry.target = mixD(p.chorusOn, p.chorusMix * 0.8);

        delayOff = !p.echoOn;
        dlTime.target    = std::clamp(static_cast<double>(p.echoTime), 0.02, 1.5);
        dlFb.target      = std::clamp(static_cast<double>(p.echoFb), 0.0, 0.92);
        dlWet.target     = mixW(p.echoOn, p.echoMix * 0.85);
        dlDry.target     = mixD(p.echoOn, p.echoMix * 0.85);
        dlToneLog.target = std::log2(std::clamp(static_cast<double>(p.echoTone), 400.0, 12000.0));
        dlSat.target     = std::clamp(static_cast<double>(p.echoSat), 0.0, 1.0);
        dlWow.target     = std::clamp(static_cast<double>(p.echoWow), 0.0, 1.0);
        dlFlutter.target = std::clamp(static_cast<double>(p.echoFlutter), 0.0, 1.0);
        dlWidth.target   = std::clamp(static_cast<double>(p.echoWidth), 0.0, 1.0);
        dlMode.target    = (p.echoMode != 0) ? 1.0 : 0.0;

        verbOff = !p.reverbOn;
        verbSizeSm.target = std::clamp(static_cast<double>(p.reverbSize), 0.0, 1.0);
        verbDampSm.target = std::clamp(static_cast<double>(p.reverbDamp), 0.0, 1.0);
        verbWet.target    = mixW(p.reverbOn, p.reverbMix * 0.9);
        verbDry.target    = mixD(p.reverbOn, p.reverbMix * 0.9);

        const int nextType = (p.reverbType != 0) ? 1 : 0;
        if (nextType != verbType) {
            verbType = nextType;
            if (!primed || verbGated) {
                resetRoom(); plate.reset(); verbXfLeft = 0;
            } else {
                if (verbType == 1) plate.reset(); else resetRoom();
                verbXfLeft = verbXfTotal;
            }
        }

        if (!primed) {
            primed = true;
            chWet.snap(chWet.target); chDry.snap(chDry.target);
            chRateSm.snap(chRateSm.target); chDepthSm.snap(chDepthSm.target);
            dlTime.snap(dlTime.target); dlFb.snap(dlFb.target);
            dlWet.snap(dlWet.target); dlDry.snap(dlDry.target);
            dlSat.snap(dlSat.target); dlWow.snap(dlWow.target);
            dlFlutter.snap(dlFlutter.target); dlWidth.snap(dlWidth.target); dlMode.snap(dlMode.target);
            dlToneLog.snap(dlToneLog.target);
            dlToneCur = std::exp2(dlToneLog.cur);
            dlDampL.lowpass(dlToneCur, 0.707, sr); dlDampR.lowpass(dlToneCur, 0.707, sr);
            verbWet.snap(verbWet.target); verbDry.snap(verbDry.target);
            verbSizeSm.snap(verbSizeSm.target); verbDampSm.snap(verbDampSm.target);
            applyReverbCoefs(verbSizeSm.cur, verbDampSm.cur);
        }
    }

    inline void processSample(double& l, double& r) noexcept {
        // 1. OTT (3-Band Multiband Upward/Downward Compressor)
        meter.level(MasterFxTelemetry::ottIn, l, r);
        double ottL = l, ottR = r;
        ott.processSample(l, r, ottL, ottR);
        l = ottL; r = ottR;
        meter.level(MasterFxTelemetry::ottOut, l, r);

        // 2. Bus Compressor (9 dB Soft Knee + Auto Gain)
        meter.level(MasterFxTelemetry::compIn, l, r);
        double compL = l, compR = r;
        comp.processSample(l, r, compL, compR);
        l = compL; r = compR;
        meter.level(MasterFxTelemetry::compOut, l, r);

        // 3. Stereo Chorus
        const bool cGate = chorusOff && chWet.target == 0.0 && std::abs(chWet.cur) < 1.0e-6;
        if (cGate && !chorusGated) {
            chWet.snap(0.0); chDry.snap(1.0);
            chDl1.reset(); chDl2.reset();
        }
        chorusGated = cGate;
        if (!chorusGated) {
            const double rate = chRateSm.next();
            const double dKnob = chDepthSm.next();
            chPhase += rate / sr;
            if (chPhase >= 1.0) chPhase -= 1.0;
            const double lfo = std::sin(kTwoPi * chPhase);
            const double exc = 0.0008 + dKnob * 0.0045;
            const float mono = static_cast<float>(0.5 * (l + r));
            chDl1.write(mono);
            chDl2.write(mono);
            const double c1 = chDl1.readHermite((0.012 + exc * lfo) * sr);
            const double c2 = chDl2.readHermite((0.017 - exc * 0.8 * lfo) * sr);
            const double w = chWet.next(), d = chDry.next();
            l = d * l + w * c1;
            r = d * r + w * c2;
        }

        // 4. Stereo / Ping-Pong Tape Echo
        const bool dGate = delayOff && dlWet.target == 0.0 && std::abs(dlWet.cur) < 1.0e-6;
        if (dGate && !delayGated) {
            dlWet.snap(0.0); dlDry.snap(1.0);
            dlL.reset(); dlR.reset();
            dlDampL.reset(); dlDampR.reset(); dlHpL.reset(); dlHpR.reset();
            dlSatL.reset(); dlSatR.reset(); fbGuard.reset();
            tapeClock = 0.0;
            for (auto& osc : tapeOsc) osc.sync(0.0);
            dlDriftL = dlDriftR = 0.0;
        }
        delayGated = dGate;
        if (!delayGated) {
            if (std::abs(dlToneLog.cur - dlToneLog.target) > 1.0e-7) {
                dlToneLog.next();
                if (std::abs(dlToneLog.target - dlToneLog.cur) < 1.0e-6) dlToneLog.cur = dlToneLog.target;
                dlToneCur = std::exp2(dlToneLog.cur);
                dlDampL.lowpass(dlToneCur, 0.707, sr);
                dlDampR.lowpass(dlToneCur, 0.707, sr);
            }
            const double dt = dlTime.next();
            const double fb = dlFb.next();
            const double wow = dlWow.next() * 0.0025;
            const double flt = dlFlutter.next() * 0.00022;
            const double s0 = tapeOsc[0].step(), s1 = tapeOsc[1].step(), s2 = tapeOsc[2].step();
            const double s3 = tapeOsc[3].step(), s4 = tapeOsc[4].step(), s5 = tapeOsc[5].step();
            if ((++tapeRenormTick & 1023u) == 0u)
                for (auto& osc : tapeOsc) osc.renorm();
            dlDriftL = wow * (0.72 * s0 + 0.28 * s1) + flt * s2;
            dlDriftR = wow * (0.72 * s3 + 0.28 * s4) + flt * s5;
            tapeClock += 1.0;

            const double dL = dlL.readHermite(std::max(0.005, dt + dlDriftL) * sr);
            const double dR = dlR.readHermite(std::max(0.005, dt + dlDriftR) * sr);
            const double mono = 0.5 * (l + r);
            const double mode = dlMode.next();
            const double sat = dlSat.next();
            const double kSat = 1.0 + sat * 4.0;

            double recL = mono + mode * (l - mono) + fb * (dR + mode * (dL - dR));
            double recR = mode * r + fb * (dL + mode * (dR - dL));
            if (sat > 0.0) {
                const double sL = dlSatL.process(kSat * recL) / kSat;
                const double sR = dlSatR.process(kSat * recR) / kSat;
                recL += sat * (sL - recL);
                recR += sat * (sR - recR);
            } else {
                (void)dlSatL.process(recL);
                (void)dlSatR.process(recR);
            }
            const double fL = dlDampL.process(dlHpL.process(recL));
            const double fR = dlDampR.process(dlHpR.process(recR));
            const double gFb = fbGuard.gainFor(fL, fR);
            dlL.write(static_cast<float>(fL * gFb));
            dlR.write(static_cast<float>(fR * gFb));

            const double w = dlWet.next(), d = dlDry.next();
            const double mid  = 0.5 * (dL + dR);
            const double side = 0.5 * (dL - dR) * dlWidth.next();
            const double wetL = w * (mid + side);
            const double wetR = w * (mid - side);
            meter.stereo(MasterFxTelemetry::echoL, wetL, wetR);
            l = d * l + wetL;
            r = d * r + wetR;
        }

        // 5. Stereo Reverb: ROOM (8-Ch Velvet/FFM/Givens Jot FDN) or PLATE (Dattorro 1997) w/ click-free crossfade
        const bool vGate = verbOff && verbWet.target == 0.0 && std::abs(verbWet.cur) < 1.0e-6;
        if (vGate && !verbGated) {
            verbWet.snap(0.0); verbDry.snap(1.0);
            resetRoom(); plate.reset(); verbXfLeft = 0;
        }
        verbGated = vGate;
        if (!verbGated) {
            const double sz = verbSizeSm.next();
            const double dm = verbDampSm.next();
            if (verbCoefCountdown <= 0) {
                verbCoefCountdown = 32;
                applyReverbCoefs(sz, dm);
            }
            --verbCoefCountdown;

            auto runPlate = [&](double& pL, double& pR) noexcept {
                plate.process(0.5 * (l + r));
                pL = plate.outL * kPlateGain;
                pR = plate.outR * kPlateGain;
            };
            auto runRoom = [&](double& rL, double& rR) noexcept {
                room.process(l, r);
                rL = room.outL;
                rR = room.outR;
            };

            double vL = 0.0, vR = 0.0;
            if (verbXfLeft > 0) {
                double pL = 0.0, pR = 0.0, rL = 0.0, rR = 0.0;
                runPlate(pL, pR);
                runRoom(rL, rR);
                const double t = 1.0 - static_cast<double>(verbXfLeft) / static_cast<double>(verbXfTotal);
                const double gNew = std::sin(t * 0.5 * kPi);
                const double gOld = std::cos(t * 0.5 * kPi);
                vL = (verbType == 1) ? (gNew * pL + gOld * rL) : (gNew * rL + gOld * pL);
                vR = (verbType == 1) ? (gNew * pR + gOld * rR) : (gNew * rR + gOld * pR);
                if (--verbXfLeft == 0) {
                    if (verbType == 1) resetRoom(); else plate.reset();
                }
            } else if (verbType == 1) {
                runPlate(vL, vR);
            } else {
                runRoom(vL, vR);
            }

            const double w = verbWet.next(), d = verbDry.next();
            const double wetL = w * vL, wetR = w * vR;
            meter.stereo(MasterFxTelemetry::verbL, wetL, wetR);
            l = d * l + wetL;
            r = d * r + wetR;
        }

        const double gOut = outGuard.gainFor(l, r);
        l *= gOut; r *= gOut;

        meter.finish(ott.env, ott.gain, ott.autoGain.gain,
                     comp.gain, comp.autoGain.gain,
                     dlTime.cur, dlDriftL, dlDriftR);
    }

    MasterFxTelemetry readTelemetry() const noexcept { return meter.read(); }

private:
    void resetRoom() noexcept {
        room.reset();
    }

    void applyReverbCoefs(double size, double dampAmt) noexcept {
        room.setParams(size, dampAmt);
        plate.setParams(size, dampAmt);
    }

    double sr = 48000.0;
    bool primed = false;
    MasterFxMeter meter;

    fx_detail::OttStage ott;
    fx_detail::BusCompStage comp;

    // Chorus
    double chPhase = 0.0;
    bool chorusOff = true, chorusGated = false;
    fx_detail::FxSmooth chWet, chDry, chRateSm, chDepthSm;
    fx_detail::FxDelayLine chDl1, chDl2;

    // Tape Echo
    bool delayOff = true, delayGated = false;
    fx_detail::FxSmooth dlTime, dlFb, dlWet, dlDry;
    fx_detail::FxSmooth dlSat, dlWow, dlFlutter, dlWidth, dlMode, dlToneLog;
    double dlToneCur = 4500.0;
    fx_detail::FxDelayLine dlL, dlR;
    fx_detail::FxBiquad dlDampL, dlDampR, dlHpL, dlHpR;
    AdaaTanh dlSatL, dlSatR;
    std::array<fx_detail::TapePhasor, 6> tapeOsc{};
    uint32_t tapeRenormTick = 0;
    double tapeClock = 0.0, dlDriftL = 0.0, dlDriftR = 0.0;

    // Reverb (ROOM + PLATE)
    bool verbOff = true, verbGated = false;
    int verbType = 1, verbXfTotal = 192, verbXfLeft = 0, verbCoefCountdown = 0;
    fx_detail::FxSmooth verbWet, verbDry, verbSizeSm, verbDampSm;
    fx_detail::RoomFdnTank room;
    fx_detail::PlateTank plate;

    fx_detail::FxPeakGuard fbGuard, outGuard;
};

} // namespace chimerax::dsp
