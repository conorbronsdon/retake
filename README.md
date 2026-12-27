# Retake

[![Watch the launch video: this song compiles](docs/img/launch-play.jpg)](https://nodetool.ai/retake/#film)

```sh
curl -fsSL https://nodetool-ai.github.io/retake/install.sh | sh
```

Code-first music studio written in [Blood](https://blood-lang.org), for macOS and Linux (Windows is experimental). Your agent writes every song as a program. The notes, the instruments and even the singing voice are code, with no samples. You listen and mark a moment, your coding agent changes the code behind it, and you hear the change while the song plays. `B` plays the version from before, `X` takes the change back.

[Watch the launch video (35 s)](https://nodetool.ai/retake/#film) · [Hear a real mark, before and after](https://nodetool.ai/retake/#hear)

## Install

Tell your coding agent:

> Install Retake from https://github.com/nodetool-ai/retake and open it.

Or use the terminal, then start a new agent session and say "open Retake":

```sh
curl -fsSL https://nodetool-ai.github.io/retake/install.sh | sh   # macOS, Linux
irm https://nodetool-ai.github.io/retake/install.ps1 | iex        # Windows, in PowerShell
```

| System | You need |
|---|---|
| macOS 15 or newer, Apple silicon | Xcode Command Line Tools |
| Linux, x86-64 or arm64 | Clang 19 or newer, a Vulkan driver, `wgpu-native`, desktop development packages. The script says what is missing and how to get it |
| Windows 10 or 11, x86-64 (experimental: the window sometimes stops when a computer has no graphics card) | Git, Clang, Visual Studio Build Tools with the C++ workload |

The script ([macOS and Linux](docs/install.sh), [Windows](docs/install.ps1)) puts the source in `~/retake` and builds it there. It installs the [Blood](https://blood-lang.org) compiler 0.0.25 in `~/.blood` if you do not have it, and links the skill for your agent. Run it again to update.

This is the first release: playback, mixer, lanes and marks. There is no account, server or built-in AI. We build and test it with Claude Code.

### Build it by hand

With Blood 0.0.25 on macOS (on Linux and Windows, use the script):

```sh
blood pkg fetch
blood build --release retake.cli.main -o build/retake
blood build --release retake.app.main -o build/retake-app
build/retake open songs/how-low-60s
```

On Linux and Windows, use `Ctrl` where this page says `Cmd`. To zoom, hold `Ctrl` and turn the wheel, or pinch.

## Instruments

Nine instruments come with Retake, with more than 80 presets. All of them are Blood source: no plugins and no recordings. Your agent can play them, read them and change them, or write a new one for your song.

| Instrument | Sound |
|---|---|
| [MOOGX D](instruments/moogx.blood) | After the Minimoog Model D: three oscillators into a transistor ladder filter. |
| [PROPHET-X 5](instruments/prophetx.blood) | After the Prophet-5: hard sync, poly-mod and both filter revisions. |
| [JUNO-X 60](instruments/junox.blood) | After the Juno-60: one oscillator per voice and the wide stereo chorus. |
| [DXXX](instruments/dxxx.blood) | After the DX7: six FM operators and all 32 algorithms. |
| [HammondX B-3](instruments/hammondx.blood) | After the Hammond B-3: 91 tonewheels, nine drawbars and a rotary speaker. |
| [FableSynth WT-1](instruments/fablesynth.blood) | Two morphing wavetable oscillators with ten warp modes. |
| [CHOIRX](instruments/choirx.blood) | A solo singer or a full choir, from a model of the throat and mouth. |
| [STRATA](instruments/grainy.blood) | Clouds of tiny grains, cut from textures that the code computes. |
| [DRUMX](instruments/drumx.blood) | Kick, snare, clap, toms, hats and cymbals, modeled as skins and metal plates. |

## Mark a moment

- Hold `M` while something bothers you. The mark starts 1.5 s before the press.
- Or drag to select a part, or click a note. Then tap `M` or click the Mark button. A drag alone makes no mark.
- Press `Esc` to discard the open mark. Press `Esc` again to clear the selection.

## Mix with effects

Click a lane name, then its **FX** button at the bottom of the window. Click **Master FX** to open the full stereo rack. Choose **‹ Mix** to return to the faders. Click a power switch to enable an insert.

In the master rack, drag a knob vertically, hold Shift for fine changes, use the arrow keys or click the number to type. Double-click a knob to reset its value. Drag an EQ point horizontally for frequency and vertically for gain. One undo restores both. Select a band by number to edit overlapping points.

The curves preview the filter and dynamics settings, including while bypassed. The dynamics plots show steady-state response before automatic makeup. The top strip shows live playback loudness, output sample peak and limiter gain reduction.

Press Play to see the stereo output spectrum behind the EQ. The spectrum covers −84 to 0 dBFS, independently of the EQ gain scale. Cyan marks signal level, including the compressor detector or external key and the limiter input. The amber trace at the top of each dynamics graph shows roughly three seconds of gain reduction, with the newest reading on the right. The compressor reading is before makeup. OTT shows each band's boost or cut at the current depth before makeup. Finish shows input, clipper reduction and output. Reverb shows send and return levels.

The order is **EQ → OTT → Comp**. The master inserts process the combined signal, including effects returns, before the final limiter. All three inserts start off. Playback and WAV export use the same settings.

- **EQ 1–2** and **EQ 3–4** share one switch. Each band has gain, frequency, Q and a choice of low shelf, bell or high shelf. Set gain to zero to bypass one band.
- **OTT** splits at 120 Hz and 2.5 kHz. Depth blends in compression, Time scales attack and release, and Up and Down control how strongly the processor lifts quiet sounds and restrains loud ones.
- **Comp** uses stereo-linked detection and automatic makeup with **Key** set to **Self**. To duck the bass when the kick hits, open Bass FX, turn on Comp and set Key to Kick. Type the lane name or its number, starting at 1. The source follows lane order and is tapped before effects, mute and fader. External keys disable makeup. Key HP filters only the detector.
- **Master FX → Reverb** blends the existing room into a stereo plate. Raise **Space** on a lane to send it to the shared return. Reverb sets decay in seconds. Damp darkens the plate tail. Plate at 0% retains the original room sound.

### Master FX → Finish

Switch **Finish** on to process the stereo mix after compression. It starts bypassed. The safety limiter and its shared **Ceiling** control stay active even when Finish is off.

- **Low cut** removes rumble from both channels. **Tilt** brightens the mix at positive values and warms it at negative values.
- **Mono bass** filters low frequencies out of the stereo difference signal. **Width** adjusts that signal across the remaining spectrum. Use 100% for the original width or 0% to check the mono mix.
- **Push** adds gain before **Soft clip**. At 0% the clipper is bypassed. Increasing it rounds peaks progressively earlier, reaching a knee near −6 dBFS at 100%. Both channels share the same gain reduction.
- **Trim** adjusts the level after clipping. Match loudness with the bypassed mix before comparing.

The dynamics, four-band EQ and plate algorithms are adapted from FableSynth's `src/engine/ott-worklet.js` (AGPL-3.0). Retake uses its own control smoothing and shared reverb send.

## Set the scope of a mark

The card of a mark shows how your agent understood it, and the scope of the change. Click the scope to choose "Only here", "This sound everywhere" or "The whole song".

- While the agent works, it must confirm your choice.
- After the change is live, a wider scope sends the mark back to your agent.
- A narrower scope first takes the change back. This is possible only for the newest change.

## See your marks

- A mark stays on its object as an orange box: on the notes, on the curve of a parameter, or on the clip. Its badge shows the state: number (waits), `...` (the agent works on it), `?`, `!` or a check mark (done).
- The box moves with light while the agent works on it.
- Point at a box to find its card. Point at a card to find its box. Click a badge to open the card.

## Move and trim clips

- Drag the name bar of a clip to move it. It moves by whole bars. The pointer is a hand.
- Drag the left or right edge of a clip to trim it. The pointer is a left-right arrow.
- If you make a clip longer than its pattern, the pattern repeats.
- A clip that you put on another clip cuts the part below it. `Cmd+Z` gives it back.
- Click a name bar to select the clip. If a selected range holds several clips, they move together.
- Below the name bar, drag to select. The pointer is a cross. Hold `Shift` to select from any place.

A track that is less than 44 points high has no name bar. You can trim its clips, but you cannot move them.

## Change a note

- Drag a note to the left or right to move it in time. It moves on the grid. Hold `Cmd` to move it without the grid.
- Drag a note up or down to change its pitch. For a drum, this changes its level.
- Drag the right edge of a note to change its length.
- To move several notes, drag over them to select them. Start on an empty place or hold `Shift`. Then drag one of the selected notes. All of them move, and `Cmd+Z` takes the move back in one step.
- Press `Delete` or `Backspace` to remove the selected note.
- Press `Esc` during a drag to cancel it.
- Hold `Shift` and drag to select a range over notes.
- A small note does not move alone. Zoom in first, or select a range with the note in it.

A change applies to the pattern. A note stays inside its pattern, so a group stops when one of its notes is at the edge. All repeats of the pattern change together. The app makes a take, and you hear it in about one second.

A note that you changed is locked. It has a small orange dot. The agent cannot change it. To remove the lock, select the note and click `Unlock`.

Press `Cmd+Z` to take back the newest change.

## Folders

| Folder | Contents |
|---|---|
| `app/` | The window |
| `mixer/` | The permanent controls and live effects |
| `engine/` | Oscillators, filters, voices, rendering |
| `checks/` | Measurements |
| `song/` | File formats of a song folder |
| `cli/` | The `retake` command |
| `songs/how-low-60s/` | The example song, 35 bars |
| `references/` | Guides for the agent |
| `tests/` | End-to-end tests (`python3 tests/e2e.py`), a test of the real start (`python3 tests/smoke.py OUT`), and the short song that they use |

## Trust

A song folder contains code that runs on your computer. Retake builds only the example song and the songs you trust with `build/retake trust SONG`. An untrusted song with a finished render opens for playback only.

## Limits

- Takes are measured, not heard.
- The whole song renders after each change.
- There is no rules measurement yet.

## License

MIT, see [LICENSE](LICENSE). Two parts have their own license: miniaudio (`app/vendor/miniaudio-LICENSE.txt`) and the fonts of the page (`docs/fonts/OFL.txt`).
