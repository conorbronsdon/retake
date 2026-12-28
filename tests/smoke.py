#!/usr/bin/env python3
"""Starts the real programs on this computer: the first start of the example, pictures of the
window, and playback in real time.

    python3 tests/smoke.py OUT_FOLDER [--no-play | --play]     # default: everything

The window stays in the background, and no sound is heard.
"""
import os, shutil, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = ".exe" if os.name == "nt" else ""
RETAKE = os.path.join(ROOT, "build", "retake" + EXE)
APP = os.path.join(ROOT, "build", "retake-app" + EXE)
SONG = os.path.join(ROOT, "songs", "how-low-60s")


def check(cond, what):
    if not cond:
        sys.exit("FAIL " + what)
    print("ok   " + what, flush=True)


def run(command, env, seconds):
    """Runs a program to its end. The output goes to a file: a helper process that lives longer
    than the program would keep a pipe open. A program that hangs still shows what it printed."""
    with tempfile.TemporaryFile("w+", errors="replace") as log:
        p = subprocess.Popen(command, env=env, stdout=log, stderr=log)
        try:
            p.wait(seconds)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
            log.seek(0)
            sys.exit(f"FAIL no end after {seconds} s: {os.path.basename(command[0])}\n" + log.read()[-4000:])
        log.seek(0)
        return p.returncode, log.read()


def main():
    out = os.path.abspath(sys.argv[1])
    os.makedirs(out, exist_ok=True)
    if "--play" not in sys.argv:
        pictures(out)
    if "--no-play" not in sys.argv:
        play(out)
    shutil.rmtree(os.path.join(out, "home"), ignore_errors=True)


def quiet(out):
    return dict(os.environ, RETAKE_BACKGROUND="1", RETAKE_AUDIO="null", RETAKE_HOME=os.path.join(out, "home"))


def pictures(out):
    env = quiet(out)

    # The first start builds and renders the song, then opens the window.
    start = time.time()
    rendered = os.path.join(SONG, "cache", "001", "render.json")
    first = subprocess.Popen([RETAKE, "open", SONG], env=env)
    try:
        while first.poll() is None and not os.path.exists(rendered) and time.time() - start < 240:
            time.sleep(0.2)
        check(os.path.exists(rendered), f"the first start rendered the song in {time.time() - start:.0f} s")
        time.sleep(8)
        check(first.poll() is None, "the window stays open")
        code, text = run([RETAKE, "open", SONG], env, 30)
        check(code == 0 and "existing window" in text and first.poll() is None,
              "reopening the same song hands it to the existing window")
    finally:
        if os.name == "nt":
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(first.pid)], capture_output=True)
        else:
            subprocess.run(["pkill", "-P", str(first.pid)])
            first.kill()
        first.wait()

    shots = os.path.join(out, "shots")
    os.makedirs(shots, exist_ok=True)
    code, text = run([APP, SONG, "--size", "1440x900", "--shot", shots], env, 240)
    print(text[-2000:])
    check(code == 0 and "shot false" not in text, "every picture was made")
    if os.name == "nt":
        # The UI library loses every triangle over this number.
        most = max(int(x.split()[1]) for x in text.splitlines() if x.startswith("triangles "))
        check(most <= 4096, f"no picture needs more than 4096 triangles ({most})")
    size = os.path.getsize(os.path.join(shots, "default.png"))
    check(size > 60000, f"the picture has content ({size} bytes)")


def play(out):
    env = quiet(out)
    code, text = run([APP, SONG, "--probe", "6", "--trace", "--probe-shot", os.path.join(out, "playing.png")], env, 60)
    print(text)
    check(code == 0, "the probe ended")
    if "no sound device" in text:
        check(sys.platform == "darwin", "a Mac without a sound device still opens")
    else:
        played = int(text.split("played_s=")[1].split()[0])
        check(played >= 4, f"the song played for {played} s")


if __name__ == "__main__":
    main()
