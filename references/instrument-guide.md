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
