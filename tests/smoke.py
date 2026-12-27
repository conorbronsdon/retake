#!/usr/bin/env python3
"""Starts the real programs on this computer: the first start of the example, pictures of the
window, and playback in real time.

    python3 tests/smoke.py OUT_FOLDER

The window stays in the background, and the sound goes to nothing on Linux and Windows.
"""
import os, shutil, subprocess, sys, time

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
    """Like subprocess.run, but a program that hangs still shows what it printed."""
    try:
        return subprocess.run(command, env=env, capture_output=True, text=True, timeout=seconds)
    except subprocess.TimeoutExpired as e:
        words = [x.decode(errors="replace") if isinstance(x, bytes) else x or "" for x in (e.stdout, e.stderr)]
        sys.exit(f"FAIL no end after {seconds} s: {os.path.basename(command[0])}\n" + "\n".join(words)[-4000:])


def main():
    out = os.path.abspath(sys.argv[1])
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ, RETAKE_BACKGROUND="1", RETAKE_AUDIO="null",
               RETAKE_HOME=os.path.join(out, "home"))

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
    finally:
        if os.name == "nt":
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(first.pid)], capture_output=True)
        else:
            subprocess.run(["pkill", "-P", str(first.pid)])
            first.kill()
        first.wait()

    shots = os.path.join(out, "shots")
    os.makedirs(shots, exist_ok=True)
    done = run([APP, SONG, "--size", "1440x900", "--shot", shots], env, 240)
    print(done.stdout[-600:], done.stderr[-2000:])
    check(done.returncode == 0 and "shot false" not in done.stdout + done.stderr, "every picture was made")
    if os.name == "nt":
        # The UI library loses every triangle over this number.
        most = max(int(x.split()[1]) for x in done.stdout.splitlines() if x.startswith("triangles "))
        check(most <= 4096, f"no picture needs more than 4096 triangles ({most})")
    size = os.path.getsize(os.path.join(shots, "default.png"))
    check(size > 60000, f"the picture has content ({size} bytes)")

    done = run([APP, SONG, "--probe", "6", "--trace", "--probe-shot", os.path.join(out, "playing.png")], env, 60)
    text = done.stdout + done.stderr
    print(text)
    check(done.returncode == 0, "the probe ended")
    if "no sound device" in text:
        check(sys.platform == "darwin", "a Mac without a sound device still opens")
    else:
        played = int(text.split("played_s=")[1].split()[0])
        check(played >= 4, f"the song played for {played} s")
    shutil.rmtree(os.path.join(out, "home"), ignore_errors=True)


if __name__ == "__main__":
    main()
