# SPDX-License-Identifier: GPL-2.0-or-later
import unittest

from native_input import intervals, pool, sample


class TestInput(unittest.TestCase):
    def test_deadlines(self):
        for paired in (True, False):
            rows = [f"{i} {1 + round(i * 1e9 / 120)}" for i in range(0, 103, 2 if paired else 1)]
            self.assertEqual(sample("\n".join(rows), paired)["skipped"], 0)
            del rows[2]
            self.assertEqual(sample("\n".join(rows), paired)["skipped"], 1)
            for subset in ([], rows[1:], rows[:-1], rows + rows, rows[::-1]):
                with self.assertRaises(ValueError):
                    sample("\n".join(subset), paired)
        with self.assertRaises(ValueError):
            sample("\n".join(rows), True)

    def test_coverage(self):
        info = dict(start=1_000_000, end=851_000_000)
        data = [(i, a * 10**6, p * 10**6 if p else None, c) for i, a, p, c in (
            (1, 1, 3, 0), (2, 11, 23, 1), (3, 20, None, 0), (4, 70, 74, 0),
            (6, 140, 146, 1), (7, 190, 196, 1), (8, 851, 855, 1))]
        row = intervals(info, data)
        self.assertEqual(row["gaps_ms"], [20, 50])
        self.assertEqual(row["first_change_ms"], 22)
        group = pool([row, row])
        self.assertEqual(group["missing"], 2)
        self.assertEqual(group["ge50_pct"], 50)
        self.assertEqual(group["gaps"], 4)
        self.assertEqual(group["p95_ms"], 12)
        with self.assertRaises(ValueError):
            intervals(info, data[::-1])
