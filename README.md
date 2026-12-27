# Retake

[![Code-first music studio written in Blood](docs/img/og.png)](https://nodetool.ai/retake/)

Code-first music studio written in [Blood](https://blood-lang.org), for macOS and Linux (Windows is experimental). Your agent writes every song as a program. The notes, the instruments and even the singing voice are code, with no samples. You listen and mark a moment, your coding agent changes the code behind it, and you hear the change while the song plays. `B` plays the version from before, `X` takes the change back.

[Hear a real mark, before and after](https://nodetool.ai/retake/#hear)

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

## Mark a moment

- Hold `M` while something bothers you. The mark starts 1.5 s before the press.
- Or drag to select a part, or click a note. Then tap `M` or click the Mark button. A drag alone makes no mark.
- Press `Esc` to discard the open mark. Press `Esc` again to clear the selection.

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
