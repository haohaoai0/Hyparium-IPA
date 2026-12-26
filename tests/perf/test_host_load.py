# SPDX-License-Identifier: GPL-2.0-or-later
import unittest

from host_load import cooling_reason, counters


def history(*labels, end=10):
    rows = []
    for i, label in enumerate(labels):
        phase = "change" if i else "start"
        rows.append(f"{i}.00s Andarium thermal state: phase={phase} state={label}")
    return "\n".join([*rows, f"{end}.00s Andarium stats: cpu=0%"])


class ThermalTests(unittest.TestCase):
    def test_fair_and_nominal(self):
        self.assertIsNone(cooling_reason(history("nominal", "fair")))
        self.assertTrue(cooling_reason(history("nominal", "fair"), initial=True))
        self.assertTrue(cooling_reason(history("serious", "fair")))
        self.assertIsNone(cooling_reason(history("serious", "nominal")))

    def test_hold_is_from_last_critical_exit(self):
        states = ("critical", "nominal", "critical", "nominal")
        self.assertTrue(cooling_reason(history(*states, end=122)))
        self.assertIsNone(cooling_reason(history(*states, end=123)))

    def test_missing_duplicate_or_finished(self):
        start = history("nominal")
        for text in ("", start + "\n" + start, history("unknown"), start + "\nruntime returned",
                     start.replace("start", "finish"), start + "\nThe app terminated"):
            with self.assertRaises(ValueError):
                cooling_reason(text)


class CounterTests(unittest.TestCase):
    def setUp(self):
        self.a = dict(boot=0, ncpus=8, time_ns=100, span_ns=10, thermal=0,
                      cpu_ns=80, carrier_ns=60, performance_ns=40, energy_nj=10)
        self.b = dict(self.a, time_ns=200, cpu_ns=180, carrier_ns=145, energy_nj=2)

    def test_missing_and_regression_are_not_zero(self):
        d, missing = counters(self.a, self.b, ncpus=8)
        self.assertEqual(d["cpu_ns"], 100)
        self.assertEqual(d["carrier_ns"], 85)
        self.assertEqual(d["performance_ns"], 0)
        self.assertIsNone(d["energy_nj"])
        self.assertIsNone(d["presented_frames"])
        self.assertEqual(set(missing), {"energy_nj", "presented_frames"})

    def test_incompatible_boundaries(self):
        for field, value in (("boot", 1), ("ncpus", 6), ("thermal", 4), ("span_ns", 100),
                             ("time_ns", 100), ("cpu_ns", -1), ("energy_nj", False)):
            with self.assertRaises(ValueError):
                counters(self.a, dict(self.b, **{field: value}), ncpus=8)
