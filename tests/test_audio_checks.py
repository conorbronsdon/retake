"""Regression cases for failures a moving playhead or a valid WAV header can hide."""
from pathlib import Path
import struct
import tempfile
import unittest

from audio_checks import RATE, playback, exported

STATS = ("moves=5 played_s=5 underruns=0 underrun_frames=0 transport=240000 "
         "captured=240000 callbacks=938 lost=0 running=1 max_request=256 late_callbacks=0 "
         "producer_blocks=941 producer_late=0 producer_max_us=300")
FRAME = struct.pack("<ff", 0.125, -0.125)


class PlaybackChecks(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.capture = Path(work.name, "audio.f32")
        self.capture.write_bytes(FRAME * (5 * RATE))

    def test_stats(self):
        playback(STATS, self.capture)
        for key, bad in [("transport", 0), ("callbacks", 0), ("lost", 1), ("running", 0),
                         ("underruns", 1), ("underrun_frames", 1), ("moves", 0), ("captured", 10)]:
            with self.subTest(key=key), self.assertRaises(AssertionError):
                playback(STATS + f" {key}={bad}", self.capture)
        with self.assertRaises(AssertionError):
            playback("played_s=9", self.capture)

    def test_deadlines(self):
        # A late block is not itself an underrun.
        playback(STATS + " producer_late=1 producer_max_us=6000 late_callbacks=1", self.capture)
        for key, bad in [("producer_blocks", 0), ("producer_max_us", 0), ("max_request", 0),
                         ("producer_late", 942), ("late_callbacks", 939)]:
            with self.subTest(key=key), self.assertRaises(AssertionError):
                playback(STATS + f" {key}={bad}", self.capture)
        with self.assertRaisesRegex(AssertionError, "missing playback metric producer_blocks"):
            playback(STATS.replace("producer_blocks=941", ""), self.capture)

    def test_unaligned_gap_and_quiet_start(self):
        silent = bytes(RATE * 4)
        self.capture.write_bytes(silent + FRAME * (9 * RATE // 2))
        playback(STATS, self.capture)
        for start in [RATE // 4, 9 * RATE // 2]:
            self.capture.write_bytes(FRAME * start + silent + FRAME * (9 * RATE // 2 - start))
            with self.subTest(start=start), self.assertRaisesRegex(AssertionError, "silent half-second"):
                playback(STATS, self.capture)

    def test_broken_audio(self):
        for value in (0.0, float("nan"), float("inf"), 1.1):
            with self.subTest(value=value), self.assertRaises(AssertionError):
                self.capture.write_bytes(struct.pack("<ff", value, 0.125) * (5 * RATE))
                playback(STATS, self.capture)
        self.capture.write_bytes(FRAME * RATE + bytes(RATE * 8) + FRAME * (3 * RATE))
        with self.assertRaisesRegex(AssertionError, "silent half-second"):
            playback(STATS, self.capture)

    def test_wav_payload(self):
        header = struct.pack("<4sI8sIHHIIHH4sI", b"RIFF", RATE * 8 + 36, b"WAVEfmt ", 16,
                             3, 2, RATE, RATE * 8, 8, 32, b"data", RATE * 8)
        self.capture.write_bytes(header + FRAME * RATE)
        exported(self.capture, RATE)
        for bad in [header, header + bytes(RATE * 8), header.replace(b"WAVE", b"wAvE") + FRAME * RATE]:
            with self.assertRaises(AssertionError):
                self.capture.write_bytes(bad)
                exported(self.capture, RATE)


if __name__ == "__main__":
    unittest.main()
