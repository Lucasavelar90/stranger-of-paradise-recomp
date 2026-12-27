"""Offline checks with synthetic fixtures and published timing data."""
import csv
from pathlib import Path
import tempfile
import unittest
from zipfile import ZipFile

from tools.check_apk import ALLOWED, check
from tools.imports import names

ROOT = Path(__file__).resolve().parents[1]


class ControllerLab(unittest.TestCase):
    def fixture(self, extra=None, machine=b"\xb7\x00"):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        path = Path(folder.name) / "fixture.apk"
        with ZipFile(path, "w") as apk:
            for item in ALLOWED:
                data = b"\x7fELF\x02" + bytes(13) + machine if item.endswith(".so") else b""
                apk.writestr(item, data)
            if extra:
                apk.writestr(extra, b"")
        return path

    def test_package_layout(self):
        check(self.fixture())

    def test_reject_extras(self):
        for name in ("assets/boot.bin", "lib/arm64-v8a/libbb_probe.so", "META-INF/extra"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                check(self.fixture(name))

    def test_reject_other_abi(self):
        with self.assertRaises(ValueError):
            check(self.fixture(machine=b"\x3e\x00"))


class ImportTable(unittest.TestCase):
    def test_resolve_once_skip_linked_unknown_and_existing(self):
        image = (b"abcdefghijk#A#B\0abcdefghijk#A#B\0abcdefghijk#G#H\0"
                 b"abcdefghijk#C#D\0abcdefghijk#libSceLibcInternal\0"
                 b"lmnopqrstuv#A#B\0")
        symbols = 'STUB("abcdefghijk", sampleFn)'
        existing = '{"abcdefghijk#C#D","sampleFn"},'
        self.assertEqual(list(names(image, symbols, existing)),
                         ['{"abcdefghijk#A#B","sampleFn"},\n'])


class ArenaData(unittest.TestCase):
    def test_intervals_and_summary(self):
        runs = {}
        with (ROOT / "bench/tiamat-720p.csv").open(encoding="utf-8-sig", newline="") as stream:
            reader = csv.reader(stream, delimiter=";")
            next(reader)
            for name, i, frame, elapsed, duration, capture in reader:
                rows = runs.setdefault(name, [])
                t = float(elapsed.replace(",", "."))
                dt = float(duration.replace(",", "."))
                self.assertEqual(int(i), len(rows) + 1)
                self.assertGreater(dt, 0)
                self.assertAlmostEqual(t - (rows[-1][1] if rows else 0), dt, delta=0.0011)
                if rows:
                    self.assertEqual(int(frame), rows[-1][0] + 1)
                rows.append((int(frame), t, dt, capture))
        self.assertEqual(set(runs), {"origB", "origC", "serial", "serial2", "poolA", "queueB"})
        status = (ROOT / "STATUS.md").read_text(encoding="utf-8")
        for name, rows in runs.items():
            self.assertEqual(len(rows), 160)
            self.assertEqual(sum(r[3] == "sim" for r in rows), 3)
            ms = rows[-1][1]
            p95 = sorted(r[2] for r in rows)[151]
            self.assertIn(f"| {160000/ms:.3f} | {ms/160:.3f} | {p95:.3f} |", status)
        for pair, expected in [(("origB", "origC"), 6.98), (("serial", "serial2"), 7.19)]:
            fps = 320000 / sum(runs[name][-1][1] for name in pair)
            self.assertEqual(round(fps, 2), expected)


if __name__ == "__main__":
    unittest.main()
