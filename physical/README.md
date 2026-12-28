# Concert instruments

Retake links the CHIMERAX physical models directly. The app builds them once. Generated renderers include them only for songs that use a concert sound. Build with Clang and a C++20 standard library. No VST, JUCE, model download or external files are needed.

[model.cpp](model.cpp) configures the same 48 kHz stereo player for [live MIDI](../app/midi_synth.blood) and [offline tracks](render.blood). The preparation worker creates a player away from the audio thread. One player runs for the whole performance, including rests and pedal changes. For shared resonances, the note selection and level curves show the written gate and strike velocity. The audio continues past key release.

| Sound | Patch | Model |
|---|---:|---|
| `rt_grand_piano` | 25 | [Concert grand](vendor/dsp_core/grand_piano.hpp), fitted partial gains |
| `rt_trumpet` | 6 | [Coupled trumpet](vendor/dsp_core/coupled_trumpet.hpp), concert-pitch duet voicing |
| `rt_french_horn` | 7 | [Coupled low brass](vendor/dsp_core/coupled_low_brass.hpp), F and B♭ sides |
| `rt_trombone` | 8 | Continuous slide |
| `rt_tuba` | 24 | Four valves |

The headers under `vendor/` come from CHIMERAX revision `5c293aca716063d547a4a4eb0daf258ae4b52f3b`. The bridge uses the preset mapping from `tools/benchmark_presets.hpp` and the brass configuration from `tools/video/quintet_render.cpp`. Retake keeps stereo output before the film's mono fold and room processing.

The piano runs at 1× with the comparison host's −8.16 dB output setting. [piano_voicing.hpp](vendor/dsp_core/piano_voicing.hpp) fixes experimental controls at neutral. [piano_envelopes.hpp](vendor/dsp_core/piano_envelopes.hpp) reads [keys3.hpp](vendor/dsp_core/keys3.hpp) directly. Each table contains 18 keys × 3 velocities × 16 time points × 64 partial gains in row-major order. Values are the original unsigned bytes from the keys-only comparison, with no waveforms or oscillator states.

| Fit input | SHA-256 of original NPY |
|---|---|
| keys3-envelope.npy | `c1e2d2dacc39c2f1159402e9b41306263fdba8c04f5b6c17ba5f14ba2051245c` |
| keys3-upper_envelope.npy | `f82472d6aa55e632c162d82f304ee8cf87a1ad14a58ae82d5860730efb553469` |

Run `blood test physical` for model output and the overlapping-note comparison. Run `blood test app -k "concert monitor"` to exercise sustain, panic and swapping back to a prepared bank.
