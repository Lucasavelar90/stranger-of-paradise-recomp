import csv
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


class CastleEvidence(unittest.TestCase):
    def test_alternating_groups(self):
        for order, count, wins in [('BAAB', 13, 13), ('rev43', 12, 12), ('half43', 12, 11)]:
            with self.subTest(order=order):
                path = ROOT / 'bench/lab038' / ('Castelo-43-' + order + '.csv')
                with path.open(encoding='utf-8-sig', newline='') as f:
                    data = list(csv.reader(f, delimiter=';'))[1:]
                self.assertEqual(len(data), count)
                self.assertEqual(len(set((r[0], r[1]) for r in data)), count)
                faster = 0
                for row in data:
                    a, b, delta = (float(v.replace(',', '.')) for v in row[6:9])
                    self.assertAlmostEqual(a - b, delta, delta=0.0002)
                    faster += b < a
                self.assertEqual(faster, wins)

    def test_private_inputs_absent(self):
        folder = ROOT / 'experiments/launcher038'
        for pattern in ['special42.h', '*.spv', 'local_*.h', '*.apk', '*.so', '*.zip']:
            self.assertEqual(list(folder.rglob(pattern)), [])
