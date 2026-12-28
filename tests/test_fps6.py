"""Keep published FPS6 observations tied to the timing samples and captures."""
from pathlib import Path
import struct
import unittest

from bench.fps6 import load, table_row

ROOT = Path(__file__).resolve().parents[1]


class Fps6Evidence(unittest.TestCase):
    def test_published_windows(self):
        runs = load()
        self.assertEqual(set(runs), {
            "ab2_fps5", "ab2_fps6_twins", "c1_fps6", "r2_fps5", "c2_fps6",
            "r3_fps5", "c3_fps6_clean", "c3_fps6_256k", "fps6_tut", "final_tut",
        })
        report = (ROOT / "bench/FPS6.md").read_text(encoding="utf-8")
        for run, samples in runs.items():
            with self.subTest(run=run):
                self.assertIn(table_row(run, samples), report.splitlines())

    def test_capture_dimensions(self):
        for name in ("tiamat-1683", "tiamat-1745", "tiamat-1820", "field-3500"):
            with self.subTest(name=name):
                with (ROOT / "media/fps6" / (name + ".png")).open("rb") as shot:
                    header = shot.read(24)
                self.assertEqual(header[:8], b"\x89PNG\r\n\x1a\n")
                self.assertEqual(header[12:16], b"IHDR")
                self.assertEqual(struct.unpack(">II", header[16:24]), (1280, 720))
