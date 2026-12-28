# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from candidate_metrics import compare_display, compare_sessions


class CandidateTests(unittest.TestCase):
    def test_two_controls(self):
        groups = [dict(vcpus=4, session=str(i), fps=50, ge20_pct=20, ge50_pct=1,
                       launches=[dict(hot=x) for x in [a, 1, a, b, b, 9000]],
                       ms=dict(hot=(a + b) / 2))
                  for i, (a, b) in enumerate([(80, 90), (50, 70), (60, 65)])]
        result = compare_sessions(groups)
        self.assertEqual(result["group_hot_ms"], [[80, 90], [50, 70], [60, 65]])
        self.assertFalse(result["faster_in_both_groups"])
        self.assertEqual(result["candidate_minus_controls"][1]["group_hot_ms"], [-10, 5])
        for delta in (dict(vcpus=3), dict(session="1"), dict(launches=[]), dict(ms=dict(hot=10)),
                      dict(fps=float("nan")), dict(ge20_pct=0)):
            with self.assertRaises(ValueError):
                compare_sessions([dict(groups[0], **delta), *groups[1:]])

    def test_direction(self):
        runs = [dict(arm=arm, session="s", vcpus=4, shown=100, seconds=2, dropped=0,
                     gaps20_50=10 if arm == "A" else 5, gaps50_plus=1, start_seq=3 * i, end_seq=3 * i + 2)
                for i, arm in enumerate("ABBABAAB")]
        result = compare_display(runs)
        self.assertEqual(result["directions"]["ge20_pp"], [4, 0, 0])
        self.assertEqual(result["directions"]["fps"], [0, 4, 0])
        runs[1].update(shown=200, seconds=4, gaps20_50=20, gaps50_plus=2, dropped=1)
        delta = compare_display(runs)["candidate_minus_control"][0]
        self.assertEqual(delta["ge20_pp"], 0)
        self.assertEqual(delta["drops_per_second"], .25)
        for change in (dict(arm="B"), dict(end_seq=3), dict(shown=0), dict(gaps50_plus=95),
                       dict(vcpus=2), dict(session="other"), dict(seconds=float("nan"))):
            with self.assertRaises(ValueError):
                compare_display([dict(runs[0], **change)] + runs[1:])
