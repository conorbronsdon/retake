# Drum comparison

Use the [preset guide](preset-guide.md) to choose sounds. These measurements describe the dry hits and explain why the kits differ. They describe punch and brightness only. Judge the sound in the arrangement.

## Peak-matched one-shots

The comparison set comprised 21 kick and 30 snare AIFF files from the local Logic Ultrabeat Samples / Drum Machine Designer folder, matching `*/Kick_*.aif` and `*/Snare_*.aif`. Each file counted once. Retake rendered one hit per ID through `play_builtin` with gain 0.9, seed 601, no pitch and a 400 ms gate. No mixer processing was applied.

Decode to 24 kHz stereo, average the channels and trim to the first sample exceeding 4% of absolute peak. Pad with silence or truncate at 500 ms, then normalize to peak. Compute RMS in each time window in dB relative to that peak. For the last column, sum squared FFT magnitudes from 2 kHz up as a fraction of total power over the first 200 ms, using a rectangular window and a one-sided FFT. Library rows show per-column medians.

| Hit | First 20 ms | 20–100 ms | 100–200 ms | Power above 2 kHz |
|---|---:|---:|---:|---:|
| Logic kicks | −8.0 | −6.2 | −11.7 | −30.4 |
| Original kick | −4.4 | −12.2 | −25.7 | −48.3 |
| Club | −5.6 | −6.1 | −13.0 | −31.3 |
| Knock | −4.8 | −6.8 | −17.1 | −28.0 |
| Felt | −5.4 | −7.0 | −16.0 | −38.8 |
| Crush | −3.9 | −3.7 | −8.8 | −30.1 |
| Logic snares | −9.6 | −16.6 | −33.1 | −3.3 |
| Original snare | −10.3 | −22.4 | −45.8 | −18.3 |
| Break | −8.9 | −18.2 | −34.0 | −3.0 |
| Stack | −8.6 | −16.0 | −29.0 | −2.1 |
| Dust | −7.6 | −17.4 | −36.0 | −7.5 |

The original kick already has a strong attack. It loses body quickly. Club holds another 6.1 dB in the second window and has a more audible click. Knock leaves more space for a sustained bass note. Crush sustains the most and can crowd an 808. The Break snare brings the wire noise and decay closer to the library median. Stack extends the tail and spreads the noise, while Dust deliberately rolls off the top.

## Mix references

Short Suno v6-mini instrumental excerpts informed the direction for future bass, trap, lo-fi, hyperpop, UK garage, drum and bass, house and techno. The future bass excerpt had more side energy relative to the center than hyperpop (about −8 versus −12 dB). This suggested keeping Future wider and bringing Hyper closer to the center. For the same A3, C4, E4 chord at seed 601, side-to-mid standard deviation ratios were −6.6 and −9.7 dB respectively after tuning.

The excerpts were captured through stereo playback at 24 kHz. They contain other instruments and mix processing. The measurements apply to these excerpts alone. The table uses isolated hits exclusively. All preset audio is generated in Retake. No reference recordings are needed for playback.
