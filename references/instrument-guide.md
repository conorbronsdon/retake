# Instrument guide

An instrument is a Blood function. It gets one note and returns the sound of that note.
The files are in `<song>/instruments/`. The list of sounds is in `<song>/instruments/band.blood`.
Run `blood guide` before you write Blood.

## Contract

```blood
pub fn name(t: retake.engine.Trigger) -> retake.engine.Sound
```

Write `pub fn name(` at the start of a line. The engine finds that line for `events.json`.
Sample 0 is the onset. The sound must start in the first 10 ms (a slow pad is the exception).

| `Trigger` field | Meaning |
|---|---|
| `gate` | Seconds until release. Add your release time to the length |
| `hz` | One frequency per pitch. `t.frequency(fallback)` gives the first |
| `from_hz` | Glide start, or 0 |
| `gain` | The note `level` as a factor. Multiply the output by it |
| `vowel` | `a e i o u` |
| `seed` | Seed for `retake.engine.Rng.new`. Use no other random source |
| `beat` | Seconds per beat, for movement in tempo |
| `sound` | The sound name |

## Parts in `retake.engine`

- `Sound.new(seconds)`, `out.frames()`, `out.set(i, left, right)`
- `Osc {}`: `step(hz)` gives a phase (use `sine(phase)`), `saw(hz)`, `pulse(hz, width)`
- `Svf.new(cutoff, q)`, `set(cutoff, q)`, `run(x)` gives `.low .band .high`
- `Adsr { attack, decay, sustain, release }`: `at(seconds, gate)`
- `fall(seconds, tau)`: exponential decay
- `soft(x, drive)`: soft saturation
- `Rng.new(seed)`: `noise()` in -1..1, `unit()` in 0..1

The engine adds a 3 ms fade at the end of each note.
A sound with `mono: true` stops when the next note of its lane starts.

## Built-in NodeTool headless instruments (`retake.instruments`)

Every song built by Retake also has access to the pure-Blood headless instrument library `retake.instruments` (ported from NodeTool's non-physical-modeling VST instruments). Each module provides a `Patch` struct, factory presets, and a `play(t, patch)` function (or drum voice functions) that records parameter traces automatically:

- `retake.instruments.junox`: JUNO-X 60 (DCO saw/pulse/PWM/sub/noise, 4-mode HPF, 2x-oversampled IR3109 ZDF VCF, MN3009 BBD chorus) — e.g. `junox.play(t, junox.warm_strings())`, `poly_brass()`, `sub_bass()`, `synthwave_pluck()`, `dreamy_pad()`, `funky_clav()`, `rotary_organ()`, `acid_bass()`
- `retake.instruments.moogx`: MOOGX D (3 VCOs, CP3 mixer + overload feedback, 4x-oversampled ZDF 24 dB/oct ladder filter, dual ADS contours) — e.g. `moogx.play(t, moogx.funky_worm_bass())`, `lucky_man_lead()`, `sub_bass_1971()`, `cp3_overload_growl()`, `berlin_sequence()`, `acid_ladder()`, `filter_fm_bell()`
- `retake.instruments.prophetx`: PROPHET-X 5 (dual VCO with fractional-sample hard sync, Poly-Mod matrix, Rev 2 SSM2040 / Rev 3 CEM3320 ZDF filter) — e.g. `prophetx.play(t, prophetx.prophet_brass_78())`, `sync_lead()`, `warm_rev2_strings()`, `poly_mod_bell()`, `cem3320_pluck()`, `blade_swell()`, `punchy_synth_bass()`
- `retake.instruments.dxxx`: DXXX (6-operator DX7 FM synth, all 32 algorithms, 4-rate/4-level jump-start envelopes, YM3012 DAC) — e.g. `dxxx.play(t, dxxx.epiano1())`, `brass1()`, `bass1()`, `solid_fm_bass()`, `tubular_bells()`, `marimba()`, `clav1()`
- `retake.instruments.hammondx`: HammondX B-3 (91-tonewheel additive organ, 9 drawbars, foldback, harmonic percussion, key click, scanner vibrato/chorus, AO-28 tube preamp, Leslie 122 rotary) — e.g. `hammondx.play(t, hammondx.jimmy_jazz())`, `gospel_shout()`, `deep_purple_growl()`, `green_onions()`, `whiter_shade()`, `full_organ()`, `funky_click_stabs()`
- `retake.instruments.drumx`: DRUMX (modal + noise synthesized drums) — `drumx.kick(t, drumx.kick_acoustic())`, `kick_punchy_808()`, `snare(t, drumx.snare_maple())`, `snare_tight_funk()`, `clap(t, drumx.clap_studio())`, `tom(t, drumx.tom_floor())`, `tom_mid()`, `tom_high()`, `hat_closed(t, drumx.hat_closed_crisp())`, `hat_open(t, drumx.hat_open_wash())`, `crash(t, drumx.crash_bronze())`, `ride(t, drumx.ride_ping())`
- `retake.instruments.choirx`: CHOIRX (Rosenberg glottal source, Sundberg 6-vowel 2D formant plane, Auto-SATB, 5-formant parallel SVF bank, multi-singer ensemble; honors `t.vowel`) — e.g. `choirx.play(t, choirx.cathedral_satb_aah())`, `nordic_ooh()`, `epic_fortissimo()`, `solo_soprano()`, `gregorian_basses()`, `sacred_hum()`, `gothic_whisper()`
- `retake.instruments.grainy`: STRATA (deterministic procedural source bank, windowed grain cloud engine, harmonic halo, sub-osc, ZDF filter) — e.g. `grainy.play(t, grainy.nordic_horizon())`, `glass_cathedral()`, `submerged_monolith()`, `pharlight_choir()`, `felt_nocturne()`, `koto_rain()`
- `retake.instruments.fablesynth`: FableSynth WT-1 (dual morphing wavetable oscillators, 6 procedural tables × 16 frames × 11 FFT band-limited mip levels, up to 16 unison voices, all 10 warp modes including Hard Sync & cross-osc FM/AM/RM, sub + Kellet pink/white noise, dual ZDF SVF / Comb / Vowel filters with 11th-order HIIR 2x oversampled ADAA1 drive in Serial/Parallel/Split routing, 2 ADSRs, 2 LFOs, 4-slot mod matrix, optional post-voice Drive/Chorus/EQ) — use `fablesynth.play(t, preset)` standalone or precompute `Bank.new()` once on `Band` and call `fablesynth.play_bank(t, preset, bank)`. 23 presets: `init()`, `velvet_pad()`, `acid_line()`, `crystal_pluck()`, `hyper_saw()`, `vowel_talk()`, `cathedral_bell()`, `neuro_wobble()`, `reese_bass()`, `power_fifths()`, `growl_bass()`, `future_chord()`, `screech_lead()`, `donk_stab()`, `harpsi_comb()`, `ghost_choir()`, `twin_sky()`, `talkbox_bass()`, `glass_morph()`, `blade_brass()`, `notch_sweep()`, `sync_lead()`, `fm_bell()`

## Trace: show what drives the sound

The window draws each note from the values that the instrument records. Recording is part of an instrument.

    out.trace(name, unit, i, value)
    out.trace_note(k, name, unit, i, value)   // note k of a chord

- Call it in the sample loop, once per sample. The engine keeps one value each millisecond.
- Pass the same variable that the sound uses in that sample. Put the number in a `let` first. Never write a second formula for the picture.
- Write the name as a text literal. The engine finds that line for `curves.json`.
- `pitch` (Hz, after glide, vibrato and drops) sets the height of a note. Leave it out for a drum without a note.
- `level` (0 to 1, the envelope times `t.gain`) sets the thickness. Every instrument records it.
- `cutoff` (Hz) sets the shade.
- Then add what matters for this sound, the most important first: `wobble`, `vibrato`, `formant 1`, `noise`.

A trace never changes the audio. A sound without traces shows as a plain block.

## Rules

- Keep the output dry: no reverb, echo, pan automation, pump or limiter. The mixer does these.
- Keep state inside the function. A note knows nothing of other notes.
- Keep one lane below a peak of 0.5. The test fails at 0.7 per lane and 0.79 for the sum.
- Put a fixed low-pass on noise above 11 kHz. Harsh sound is a defect.

## Worked example: add a cowbell to the snare lane

1. Add this to `instruments/drums.blood`:

```blood
/// Two square-ish tones through a band-pass.
pub fn cowbell(t: retake.engine.Trigger) -> retake.engine.Sound {
    let out = retake.engine.Sound.new(0.3)
    let low = retake.engine.Osc {}
    let high = retake.engine.Osc {}
    let band = retake.engine.Svf.new(800.0, 2.0)
    for i in 0..out.frames() {
        let s = i.to_f64() / 48000.0
        let x = low.pulse(540.0, 0.5) + high.pulse(800.0, 0.5)
        let amp = retake.engine.fall(s, 0.08)
        let attack = std.f64.min(s / 0.001, 1.0)
        out.trace("level", "", i, amp * attack * t.gain)
        let y = band.run(x).band * amp * attack * 0.08 * t.gain
        out.set(i, y, y)
    }
    out
}
```

2. In `instruments/band.blood`, add to the list in `sounds`:

```blood
            info("cowbell", "drums", "cowbell", false),
```

3. In `instruments/band.blood`, add before the last `else` in `play`:

```blood
        else if t.sound == "cowbell" { cowbell(t) }
```

4. In `song.json`, add `"cowbell"` to the `sounds` of the `snare` lane.
5. Add a note to a pattern of that lane: `{ "at": "1.4.3", "len": 1, "sound": "cowbell" },`
6. Run these commands:

```sh
blood check songs/how-low-60s
blood test songs/how-low-60s
blood run --release song.how_low_60s.main -- songs/how-low-60s songs/how-low-60s/cache/001
```

To change an existing sound, edit only its function. All notes of that sound change.
