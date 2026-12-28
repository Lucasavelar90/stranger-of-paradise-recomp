"""Recompute the December 28 timing tables with the Python standard library."""
import csv
from pathlib import Path
from statistics import mean, median

DATA = Path(__file__).with_name("fps6-720p.csv")


def load(path=DATA):
    runs = {}
    previous = {}
    with path.open(encoding="utf-8", newline="") as source:
        for row in csv.DictReader(source):
            name = row["run"]
            samples = runs.setdefault(name, [])
            end = int(row["end_frame"])
            duration = int(row["duration_ns"])
            if int(row["interval"]) != len(samples) + 1 or duration <= 0:
                raise ValueError(f"{name}: invalid interval")
            if samples and end != previous[name] + 1:
                raise ValueError(f"{name}: missing or duplicate presentation")
            previous[name] = end
            samples.append(duration / 1_000_000)
    for name, samples in runs.items():
        if len(samples) != 160:
            raise ValueError(f"{name}: expected 160 intervals")
    return runs


def table_row(name, ms):
    # The device log analyzer used index floor(0.95 * n), zero-based.
    # Keep this convention for comparisons with its December 28 readings.
    p95 = sorted(ms)[95 * len(ms) // 100]
    slow = sum(t > 100 for t in ms)
    return (f"| {name} | {1000 / mean(ms):.2f} | {mean(ms):.2f} | "
            f"{median(ms):.1f} | {p95:.1f} | {slow} |")


if __name__ == "__main__":
    for name, values in load().items():
        print(table_row(name, values))
