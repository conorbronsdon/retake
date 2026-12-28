"""Native MIDI and folder picker tests. Run with python3 tests/native.py."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
NATIVE = ROOT / "tests" / "native"


def run(*args, **kw):
    return subprocess.run(args, cwd=ROOT, timeout=120, check=True, **kw)


def linux_picker(work):
    # This subprocess runs on its own Xvfb display. Target only the named window.
    cmd = [ROOT / "build" / "retake-app", "--probe-picker"]
    env = dict(os.environ, GDK_BACKEND="x11", GSETTINGS_BACKEND="memory", HOME=str(work))
    with subprocess.Popen(cmd, stdout=subprocess.PIPE, text=True, env=env) as proc:
        try:
            window = subprocess.check_output(["xdotool", "search", "--sync", "--onlyvisible",
                                              "--name", "^Export Song$"], timeout=25).splitlines()[0]
            run("xdotool", "windowfocus", "--sync", window.decode())
            run("xdotool", "key", "Escape")
            result = proc.communicate(timeout=15)[0]
            if proc.returncode or result.strip() != "cancelled":
                raise AssertionError("desktop cancellation failed: " + result)
        finally:
            if proc.poll() is None:
                proc.kill()
    # Feed the exact selected path back through both desktop process adapters.
    for name in ("zenity", "kdialog"):
        tool = work / name
        tool.write_text('#!/bin/sh\nprintf "%s\\n" "$HOME"\n', encoding="utf-8")
        tool.chmod(0o755)
        answer = run(*cmd, stdout=subprocess.PIPE, encoding="utf-8", env=dict(env, PATH=str(work)))
        if answer.stdout.rstrip("\n") != str(work):
            raise AssertionError(name + " lost the folder path")
        tool.unlink()
    print("ok   native Zenity cancellation and both Linux folder adapters")


def main():
    if sys.argv[1:] == ["--xvfb"]:
        with tempfile.TemporaryDirectory(prefix="Mélodie mixes ") as folder:
            linux_picker(Path(folder).resolve())
        return
    mac = sys.platform == "darwin"
    win = os.name == "nt"
    cc = shutil.which("clang") or shutil.which("cc")
    if not cc:
        raise RuntimeError("no C compiler found")
    with tempfile.TemporaryDirectory(prefix="Mélodie mixes ") as folder:
        work = Path(folder).resolve()
        midi = work / ("midi.exe" if win else "midi")
        libs = ["-framework", "CoreMIDI", "-framework", "CoreFoundation"] if mac else ["-lwinmm"] if win else []
        run(cc, "-std=c11", NATIVE / "midi.c", *libs, "-o", midi)
        run(midi)
        if mac:
            run(cc, "-fblocks", NATIVE / "picker_mac.m", "-framework", "AppKit", "-o", work / "picker")
            run(work / "picker", work)
        elif win:
            run(cc, "-DUNICODE", "-D_UNICODE", NATIVE / "picker_win.c", "-luser32", "-lole32", "-luuid",
                "-o", work / "picker.exe")
            run(work / "picker.exe")
        else:
            run("xvfb-run", "-a", "dbus-run-session", "--", sys.executable, Path(__file__).resolve(), "--xvfb")


if __name__ == "__main__":
    main()
