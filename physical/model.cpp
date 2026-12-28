// Retake's shared 48 kHz performance engine. Each handle is owned by one
// lane renderer or by the live producer. No plugin or filesystem at runtime.
#define CHIMERAX_MOUTH_STUDY
#define CHIMERAX_PIANO_HARNESS
#include "vendor/tools/benchmark_presets.hpp"
#include <memory>

using Engine = chimerax::dsp::ChimeraEngine;
struct Player {
    Engine engine;
    bool started = false;
    // Match the monitor's post-voice controls for live and recorded CCs.
    struct Controls {
        double volume = 1., pan = .5, cutoff = 1., resonance = 0.;
    } target, current;
    chimerax::dsp::ZdfSvf left, right;
    bool filtering = false;

    void mix(float l, float r, float* out) noexcept {
        constexpr double alpha = .00415799815489; // 5 ms at 48 kHz
        auto smooth = [](double& x, double y) {
            x += alpha * (y - x);
            if (std::abs(y-x) < 1.e-7) x = y;
        };
        smooth(current.volume, target.volume);
        smooth(current.pan, target.pan);
        if (filtering) {
            smooth(current.cutoff, target.cutoff);
            smooth(current.resonance, target.resonance);
            left.setParams(80. * std::pow(225.,current.cutoff), .707 + 4.5*current.resonance, 48000.);
            right.copyCoeffsFrom(left);
            l = float(left.processLowpass(l));
            r = float(right.processLowpass(r));
        }
        const double a = current.pan * 1.5707963267948966;
        out[0] = std::isfinite(l) ? float(l * current.volume * 1.4142135623730951 * std::cos(a)) : 0.f;
        out[1] = std::isfinite(r) ? float(r * current.volume * 1.4142135623730951 * std::sin(a)) : 0.f;
    }
};

extern "C" Player* rt_model_open(int patch) noexcept {
    if (patch != 6 && patch != 7 && patch != 8 && patch != 24 && patch != 25) return nullptr;
    try {
        auto player = std::make_unique<Player>();
        auto& engine = player->engine;
        auto preset = chimerax::kFactoryPresets.at(patch);
        if (patch == 25) {
            // keys3 comparison host output_gain = 0.36, mapped from -24 to +20 dB.
            preset.outputDb = -8.16f;
        } else {
            preset.micX = .5f;
            if (patch == 6) {
                // tools/video/quintet_render.cpp, concert-pitch duet voicing.
                preset.force = .733f;
                preset.tone = .741f;
                preset.ex.exEnvAttMs = 22.5f;
                preset.ex.brassShock = .431f;
                preset.ex.reedNoise = .02f;
                preset.ex.exprSwell = .618f;
                for (auto& voice : engine.voices) voice.paspBrass.useCoupled = true;
            }
        }
        engine.setParameters(chimerax::bench::makeEngineParams(preset, patch == 25 ? 1 : 2, false, false, .30));
        engine.prepare(48000);
        engine.reset();
        engine.setExpression(1.);
        return player.release();
    } catch (...) { return nullptr; }
}

extern "C" void rt_model_close(Player* p) noexcept { delete p; }

extern "C" void rt_model_event(Player* p, int status, int key, double value) noexcept {
    auto& e = p->engine;
    if (key < 0 || key > 127 || !std::isfinite(value)) return;
    switch (status & 0xf0) {
        case 0x90:
            if (value > 0) {
                e.noteOn(key, std::min(value, 1.));
                p->started = true;
                break;
            }
            [[fallthrough]];
        case 0x80: e.noteOff(key); break;
        case 0xe0: e.setPitchBend(value * 2.); break;
        case 0xd0: case 0xa0: e.setAftertouch(value); break;
        case 0xb0:
            value = std::clamp(value,0.,1.);
            switch (key) {
                case 7: p->target.volume = value; break;
                case 10: p->target.pan = value; break;
                case 71: p->target.resonance = value; p->filtering = true; break;
                case 74: p->target.cutoff = value; p->filtering = true; break;
                case 1: e.setBrassModulation(value); break;
                case 2: e.setBrassBreath(value); break;
                case 11: e.setExpression(value); break;
                case 64: e.setPedalDepth(value); break;
                case 66: e.setSostenuto(value >= .5); break;
                case 67: e.setDamperPedal(value >= .5); break;
                case 120: case 123: e.allSoundOff(); p->started = false; [[fallthrough]];
                case 121:
                    p->target = p->current = {};
                    p->filtering = false;
                    p->left.reset();
                    p->right.reset();
                    e.resetBrassControls();
                    e.setExpression(1.);
                    e.setPedalDepth(0.);
                    e.setSostenuto(false);
                    e.setDamperPedal(false);
                    e.setPitchBend(0.);
                    e.setAftertouch(0.);
                    break;
            }
    }
}

extern "C" int rt_model_render(Player* p, float* out, size_t count) noexcept {
    if (!p->started) {
        std::fill_n(out, count, 0.f);
        return 0;
    }
    while (count >= 2) {
        float l[64], r[64];
        const int n = int(std::min<size_t>(64, count/2));
        p->engine.processBlock(l,r,n);
        for (int i=0; i<n; ++i) {
            p->mix(l[i],r[i],out);
            out += 2;
        }
        count -= 2*n;
    }
    return 1;
}
