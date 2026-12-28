"""Signal checks shared by the device probe and the mix exported by the UI."""
import array
import math
import re
import struct
import sys
from pathlib import Path

RATE = 48000


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def stereo(data, label):
    require(len(data) % 8 == 0 and len(data) >= RATE * 8, f"{label}: short or partial stereo frames")
    pcm = array.array("f", data)
    if sys.byteorder != "little":
        pcm.byteswap()
    # Check every sample, including the tail. A peak by itself could just be a click.
    require(all(math.isfinite(v) and abs(v) <= 1.0 for v in pcm), f"{label}: invalid or clipped PCM")
    for ch in (0, 1):
        signal = pcm[ch::2]
        rms = math.sqrt(sum(v * v for v in signal) / len(signal))
        require(rms > 0.0005, f"{label}: silent channel {ch}, RMS {rms}")
    return pcm


def playback(text, capture):
    stats = {k: int(v) for k, v in re.findall(r"\b(\w+)=(\d+)\b", text)}
    for key in ("moves", "played_s", "underruns", "underrun_frames", "transport",
                "captured", "callbacks", "lost", "running"):
        require(key in stats, "missing playback metric " + key)
    require(stats["lost"] == 0 and stats["running"] == 1, "output device stopped or was lost")
    require(stats["moves"] >= 3 and stats["callbacks"] > 0 and stats["played_s"] >= 4,
            "the callback or the UI stopped making progress")
    require(stats["transport"] >= 4 * RATE, "the song did not advance for four seconds")
    require(stats["underruns"] == stats["underrun_frames"] == 0, "audio underrun during playback")
    pcm = stereo(Path(capture).read_bytes(), "callback")
    require(len(pcm) == stats["captured"] * 2, "truncated callback capture")
    # Ignore the quiet window startup. This fixture has a continuous backing.
    audible = next(i // 2 for i, v in enumerate(pcm) if abs(v) > 0.0001)
    require(stats["captured"] - audible >= 4 * RATE, "less than four seconds after audio onset")
    for start in range(audible, stats["captured"] - RATE // 2 + 1, RATE // 2):
        chunk = pcm[2 * start:2 * start + RATE]
        require(max(map(abs, chunk)) > 0.0001, f"silent half-second at callback frame {start}")


def exported(path, frames):
    data = Path(path).read_bytes()
    require(len(data) == 44 + frames * 8, "wrong WAV duration")
    header = struct.unpack_from("<4sI8sIHHIIHH4sI", data)
    require(header == (b"RIFF", len(data) - 8, b"WAVEfmt ", 16, 3, 2, RATE, RATE * 8,
                       8, 32, b"data", frames * 8), "wrong stereo float WAV header")
    stereo(data[44:], "export")
