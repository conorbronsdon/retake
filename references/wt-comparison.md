# WT-1 factory reference comparison

I rendered 18 factory sounds through the installed Serum VST3 and selected eight for clear roles that work with ordinary notes. I adjusted WT-1's procedural oscillators, envelopes, filters, modulation and effects against the audio. The [patches](../instruments/fablesynth.blood) run independently of Serum. No Serum wavetables, preset files or recordings ship with the bank.

## Single-note measurements

Read each pair as **Serum → WT-1**. The first 25 ms level shows the strength of the onset relative to the held note. A higher spectral centroid usually indicates a brighter tone. Side fraction measures stereo difference. These describe individual renders and cannot score perceived similarity.

| WT-1 | Serum factory reference | Onset (dB) | Centroid (Hz) | Side fraction |
|---|---|---:|---:|---:|
| UK Garage Organ | BA Organ Bass | +6 → +6 | 80 → 74 | .02 → .00 |
| DnB Roller | BA DnB Roller | −3 → 0 | 108 → 87 | .18 → .18 |
| Nu Disco Pluck | PL Dreamy NuDisco | +13 → +11 | 1264 → 942 | .24 → .21 |
| Tropical Mallet | PL Mallety | +14 → +14 | 437 → 445 | .17 → .08 |
| Lo-Fi Tines | SY Eiano | +2 → +4 | 600 → 703 | .16 → .25 |
| Hyperpop Chip | LD C64 Lead | +2 → 0 | 1407 → 1328 | .39 → .44 |
| Trance Pad | PD Jp8k | −33 → −30 | 1033 → 688 | .73 → .51 |
| Future Bass Saw | SY Hypersaw Basic | 0 → 0 | 3097 → 2033 | .57 → .46 |

The pad and saw have less high end and stereo spread. The chip lead clears much faster after release. For space on longer lines, try a short delay send. The tines have a more prominent octave. Use the [playing guide](preset-guide.md#wt-1-by-style) to choose registers and alternatives.

## Method

Each Serum reference used a fresh instance, default macros, factory effects, MIDI velocity 105 and no external processing. WT-1 used gain 0.9, seed 601 and a 0.5 s beat. Both received a single 800 ms gate at 48 kHz, MIDI 45 for bass and 69 otherwise. For the onset, divide stereo RMS over the first 25 ms by RMS over the entire gate and convert to dB. Compute the centroid over the gate using a Hann window and summed left and right FFT power. Divide RMS of (L − R)/2 by stereo RMS for the side fraction. Oscillator phases, effects and free-running modulation can change the results between takes.
