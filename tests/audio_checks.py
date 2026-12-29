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
                "captured", "callbacks", "lost", "running", "max_request", "late_callbacks",
                "producer_blocks", "producer_late", "producer_max_us"):
        require(key in stats, "missing playback metric " + key)
    require(stats["lost"] == 0 and stats["running"] == 1, "output device stopped or was lost")
    require(stats["moves"] >= 3 and stats["callbacks"] > 0 and stats["played_s"] >= 4,
            "the callback or the UI stopped making progress")
    # A long block can be absorbed by the queue. Require working counters
    # without imposing hardware-dependent timing limits on shared runners.
    require(0 < stats["producer_blocks"] and stats["producer_max_us"] > 0,
            "producer timing was not recorded")
    require(stats["producer_late"] <= stats["producer_blocks"] and
            stats["late_callbacks"] <= stats["callbacks"], "inconsistent deadline counters")
    require(stats["max_request"] > 0, "no device frame requests")
    require(stats["transport"] >= 4 * RATE, "the song did not advance for four seconds")
    require(stats["underruns"] == stats["underrun_frames"] == 0, "audio underrun during playback")
    pcm = stereo(Path(capture).read_bytes(), "callback")
    require(len(pcm) == stats["captured"] * 2, "truncated callback capture")
    # Ignore the quiet window startup. This fixture has a continuous backing.
    audible = next(i // 2 for i, v in enumerate(pcm) if abs(v) > 0.0001)
    require(stats["captured"] - audible >= 4 * RATE, "less than four seconds after audio onset")
    # A dropout can straddle two aligned half-second windows.
    last = audible
    for frame in range(audible + 1, stats["captured"]):
        if abs(pcm[2 * frame]) > 0.0001 or abs(pcm[2 * frame + 1]) > 0.0001:
            last = frame
        elif frame - last >= RATE // 2:
            raise AssertionError(f"silent half-second at callback frame {last + 1}")


def exported(path, frames):
    data = Path(path).read_bytes()
    require(len(data) == 44 + frames * 8, "wrong WAV duration")
    header = struct.unpack_from("<4sI8sIHHIIHH4sI", data)
    require(header == (b"RIFF", len(data) - 8, b"WAVEfmt ", 16, 3, 2, RATE, RATE * 8,
                       8, 32, b"data", frames * 8), "wrong stereo float WAV header")
    stereo(data[44:], "export")
