#!/usr/bin/env python3
"""Starts the real programs on this computer: the first start of the example, pictures of the
window, and playback in real time.

    python3 tests/smoke.py OUT_FOLDER [--no-play | --play]     # default: everything

The window stays in the background, and no sound is heard.
On Linux run under xvfb-run -a with xdotool and ImageMagick installed.
"""
import json, os, shutil, subprocess, sys, tempfile, time
from pathlib import Path

import audio_checks

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = ".exe" if os.name == "nt" else ""
RETAKE = os.path.join(ROOT, "build", "retake" + EXE)
APP = os.path.join(ROOT, "build", "retake-app" + EXE)
SONG = os.path.join(ROOT, "songs", "how-low-60s")


def check(cond, what):
    if not cond:
        sys.exit("FAIL " + what)
    print("ok   " + what, flush=True)


def run(command, env, seconds, linux_shot=None):
    """Runs a program to its end. The output goes to a file: a helper process that lives longer
    than the program would keep a pipe open. A program that hangs still shows what it printed."""
    with tempfile.TemporaryFile("w+", encoding="utf-8", errors="replace") as log:
        p = subprocess.Popen(command, env=env, stdout=log, stderr=log)
        try:
            if linux_shot:
                # Blood's Linux screenshot API supports headless surfaces only.
                # Read this process's visible window during the six-second playback.
                window = subprocess.check_output(["xdotool", "search", "--sync", "--onlyvisible",
                                                  "--pid", str(p.pid)], timeout=15).splitlines()[0]
                time.sleep(5)
                subprocess.run(["import", "-silent", "-window", window.decode(), linux_shot],
                               timeout=15, check=True)
            p.wait(seconds)
        except subprocess.TimeoutExpired as exc:
            log.seek(0)
            sys.exit(f"FAIL {exc}\n" + log.read()[-4000:])
        finally:
            if p.poll() is None:
                p.kill()
                p.wait()
        log.seek(0)
        return p.returncode, log.read()


def main():
    out = os.path.abspath(sys.argv[1])
    os.makedirs(out, exist_ok=True)
    # The probes move faders, save settings and submit a mark. Never run
    # those operations on a musician's working files or preferences.
    with tempfile.TemporaryDirectory(prefix="retake-window-") as work:
        song = os.path.realpath(os.path.join(work, "how-low-60s"))
        shutil.copytree(SONG, song, ignore=shutil.ignore_patterns(
            "takes", "marks", "cache", ".retake", "export", "*.wav", "proposals.json"))
        home = Path(work, "home")
        home.mkdir()
        (home / "trusted").write_bytes((song + "\n").encode())
        env = dict(os.environ, RETAKE_BACKGROUND="1", RETAKE_AUDIO="null",
                   RETAKE_MIDI="null", RETAKE_HOME=str(home))
        first_start(song, env)
        if "--play" not in sys.argv:
            pictures(out, song, env)
        if "--no-play" not in sys.argv:
            play(out, song, env)
            interact(out, song, env)


def first_start(song, env):
    # The first start builds and renders the song, then opens the window.
    start = time.time()
    rendered = os.path.join(song, "cache", "001", "render.json")
    first = subprocess.Popen([RETAKE, "open", song], env=env)
    try:
        while first.poll() is None and not os.path.exists(rendered) and time.time() - start < 240:
            time.sleep(0.2)
        check(os.path.exists(rendered), f"the first start rendered the song in {time.time() - start:.0f} s")
        time.sleep(8)
        check(first.poll() is None, "the window stays open")
        code, text = run([RETAKE, "open", song], env, 30)
        check(code == 0 and "existing window" in text and first.poll() is None,
              "reopening the same song hands it to the existing window")
    finally:
        if os.name == "nt":
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(first.pid)], capture_output=True)
        else:
            subprocess.run(["pkill", "-P", str(first.pid)])
            first.kill()
        first.wait()



def pictures(out, song, env):
    shots = os.path.join(out, "shots")
    os.makedirs(shots, exist_ok=True)
    code, text = run([APP, song, "--size", "1440x900", "--shot", shots], env, 240)
    print(text[-2000:])
    check(code == 0 and "shot false" not in text, "every picture was made")
    if os.name == "nt":
        # The UI library loses every triangle over this number.
        most = max(int(x.split()[1]) for x in text.splitlines() if x.startswith("triangles "))
        check(most <= 4096, f"no picture needs more than 4096 triangles ({most})")
    for name in ("default", "zoom", "zoom-lane", "zoom-code", "zoom-range", "zoom-range-field",
                 "light", "lane", "takes", "scope-dark", "scope-menu-dark", "marks-dark",
                 "drag-pitch-dark", "clip-move-dark", "locked-selected-dark",
                 "fx-1", "fx-2", "fx-3", "fx-4", "fx-5"):
        image = Path(shots, name + ".png")
        check("shot true " + str(image).replace(os.sep, "/") in text.replace(chr(92), "/")
              and image.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"), "rendered " + name)
    for a, b in [("default", "light"), ("default", "zoom"), ("zoom", "zoom-lane"),
                 ("zoom-range", "zoom-range-field"), ("scope-dark", "scope-menu-dark")]:
        check(Path(shots, a + ".png").read_bytes() != Path(shots, b + ".png").read_bytes(),
              f"{a} and {b} show different UI states")
    size = os.path.getsize(os.path.join(shots, "default.png"))
    check(size > 60000, f"the picture has content ({size} bytes)")


def play(out, song, env):
    capture = os.path.join(env["RETAKE_HOME"], "device.f32")
    shot = os.path.join(out, "playing.png")
    linux = sys.platform.startswith("linux")
    command = [APP, song, "--probe", "6", "--trace", "--probe-capture", capture]
    if not linux:
        command.extend(["--probe-shot", shot])
    code, text = run(command, env, 90, linux_shot=shot if linux else None)
    print(text)
    Path(out, "playback.log").write_text(text, encoding="utf-8")
    check(code == 0 and "no sound device" not in text, "the audio probe completed with a device")
    if linux:
        colors = subprocess.check_output(["identify", "-format", "%k", shot], timeout=15)
        check(int(colors) > 100, "captured the playing window")
    else:
        check("shot true " in text and os.path.getsize(shot) > 60000, "captured the playing window")
    audio_checks.playback(text, capture)
    print("ok   stereo callback audio, uninterrupted transport and zero underruns")


def interact(out, song, env):
    """Drive the running window while the normal audio and file workers are active."""
    home = Path(env["RETAKE_HOME"])
    # Simulate a launch after unplugging a previously selected interface.
    (home / "settings.json").write_text(json.dumps({
        "audio_device": "Unplugged audio interface", "midi_device": "Unplugged controller"
    }), encoding="utf-8")
    folder = home / "Mélodie mixes"
    folder.mkdir()
    (folder / "not-a-directory").write_bytes(b"keep")
    previous = folder / "how-low-60s-take-1.wav"
    previous.write_bytes(b"old mix")
    code, text = run([APP, song, "--probe-ui", str(folder), "--trace",
                      "--size", "1440x900"], env, 120)
    print(text)
    Path(out, "interactions.log").write_text(text, encoding="utf-8")
    check(code == 0 and "UI completed: Exported " in text, "the running window completed the interaction script")
    settings = json.loads((home / "settings.json").read_bytes())
    check(not settings.get("audio_device") and not settings.get("midi_device"),
          "disconnected devices replaced by system output and all MIDI inputs")
    check(settings.get("buffer_frames") == 256 and settings.get("midi_channel") == 1,
          "the Audio and MIDI choices persisted")
    mark = json.loads(Path(song, "marks", "001.json").read_bytes())
    check(mark["words"] == "Bring the bass forward" and mark["state"] == "working",
          "the typed mark reached the song folder")
    code, text = run([RETAKE, "next", "--song", song, "--timeout", "10"], env, 120)
    check(code == 0 and "Bring the bass forward" in text, "the CLI received the window's mark")
    check(previous.read_bytes() == b"old mix" and (folder / "not-a-directory").read_bytes() == b"keep",
          "export preserved existing files")
    dest = folder / "how-low-60s-take-1 (2).wav"
    check(set(folder.glob("*.wav")) == {previous, dest}, "one WAV written after cancel, failure and retry")
    frames = json.loads(Path(song, "cache", "001", "render.json").read_bytes())["frames"]
    audio_checks.exported(dest, frames + audio_checks.RATE)  # one second of effect tails
    print("ok   exported full-length stereo audio")


if __name__ == "__main__":
    main()
