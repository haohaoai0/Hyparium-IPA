# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from unit_trial_metrics import startup_parts, compare_blocks, low_load


class UnitTrialTests(unittest.TestCase):
    def test_phases(self):
        launch = dict(LaunchState="HOT", Status="ok", TotalTime="701", runtime_ms=[100, 900])
        frame = dict(offset=250, start=400, ui=130, window="main")
        sub = dict(frame, window="sub", ui=210)
        phases = startup_parts([launch], [[dict(frame, offset=400), sub, frame]])[0]
        self.assertEqual((phases["hot"], phases["command_to_input"], phases["main_to_sub"],
                          phases["runtime_ms"]), (701, 650, 80, 100))
        with self.assertRaises(ValueError):
            startup_parts([launch], [[frame, dict(sub, start=450)]])
        with self.assertRaises(ValueError):
            startup_parts([dict(launch, LaunchState="COLD")], [[frame, sub]])

    def test_reversal(self):
        blocks = [dict(order=i, session="s", requested=n, confirmed=n, end_limit=n,
                       warmup=[dict(hot=10000)], measured=[dict(hot=t) for t in (m, m, 999)])
                  for i, (n, m) in enumerate([(6, 50), (3, 40), (3, 80), (6, 60)])]
        r = compare_blocks(blocks)
        self.assertEqual(r["shorter_minus_standard_ms"], [dict(hot=-10), dict(hot=20)])
        self.assertEqual(r["pooled"]["3"]["hot"], 80)
        for change in (dict(session="other"), dict(end_limit=3), dict(confirmed=0),
                       dict(measured=[]), dict(warmup=[]), dict(order=1)):
            with self.assertRaises(ValueError):
                compare_blocks([dict(blocks[0], **change)] + blocks[1:])

    def test_idle(self):
        readings = [(0, 4), (1, 14), (2, 25), (3, 10), (7, 20), (8, 15)]
        self.assertIsNone(low_load(readings, 0, 3))
        self.assertEqual(low_load(readings, 0, 2), 8)
