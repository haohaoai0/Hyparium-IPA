# SPDX-License-Identifier: GPL-2.0-or-later
import json
import unittest

from thread_load import GROUPS, counters, parse


def sample(t):
    groups = {}
    for name in GROUPS:
        count = {"carrier": 8, "gpu": 1, "probe": 1, "other": 2}.get(name, 0)
        groups[name] = dict(count=count, user_ns=count * t // 2, system_ns=count * t // 4,
                            running=0, waiting=count, uninterruptible=0)
    return dict(boot=0, ncpus=8, thermal=0, time_ns=t, span_ns=10,
                cpu_ns=9*t, carrier_ns=6*t, performance_ns=5*t, energy_nj=t, presented_frames=4,
                interrupt_wakeups=t, idle_wakeups=t // 2, voluntary=2*t, involuntary=t,
                faults=20, pageins=0, listed=12, unread=0, groups=groups)


class ThreadLoadTests(unittest.TestCase):
    def setUp(self):
        self.a = sample(100)
        self.b = sample(200)

    def test_payload_and_framing(self):
        self.assertEqual(parse(json.dumps(self.a)), self.a)
        self.assertEqual(parse(b"OK threadLoad\n" + json.dumps(self.b).encode()), self.b)
        for payload in ("ERR threadLoad\n{}", '{"boot":0,"boot":0}', '{"boot":0}',
                        json.dumps(dict(self.a, unexpected="data"))):
            with self.assertRaises(ValueError):
                parse(payload)

    def test_task_and_thread_counters_are_independent(self):
        self.b["groups"]["gpu"].update(running=1, waiting=0)
        self.b["carrier_ns"] += 5
        changes, missing = counters(self.a, self.b, ncpus=8)
        self.assertEqual(changes["cpu_ns"], 900)
        self.assertEqual(changes["carrier_ns"], 605)
        self.assertEqual(changes["carrier_thread_ns"], 600)
        self.assertEqual(changes["gpu_thread_ns"], 75)
        self.assertEqual(changes["idle_wakeups"], 50)
        self.assertEqual(changes["voluntary"], 200)
        self.assertEqual(changes["pageins"], 0)
        self.assertNotIn("running", changes)
        self.assertIsNone(changes["audio_thread_ns"])
        self.assertIn("audio_thread_ns", missing)

    def test_compatible_boundaries_required(self):
        for field, value in (("time_ns", 110), ("boot", 1), ("ncpus", 6), ("thermal", 4),
                             ("listed", 11), ("idle_wakeups", True), ("voluntary", -1)):
            with self.assertRaises(ValueError):
                counters(self.a, dict(self.b, **{field: value}), ncpus=8)
        self.b["groups"]["gpu"]["uninterruptible"] = 1
        with self.assertRaises(ValueError):
            parse(json.dumps(self.b))

    def test_partial_census_never_becomes_zero_cost(self):
        self.b.update(unread=1, listed=13)
        changes, missing = counters(self.a, self.b, ncpus=8)
        self.assertIsNone(changes["carrier_thread_ns"])
        self.assertIn("gpu_thread_ns", missing)
        self.assertEqual(changes["interrupt_wakeups"], 100)

    def test_churn_and_decreasing_components(self):
        self.b["listed"] += 1
        self.b["groups"]["other"]["count"] += 1
        self.b["groups"]["gpu"].update(user_ns=500, system_ns=0)
        self.b.update(faults=2, voluntary=None)
        changes, missing = counters(self.a, self.b, ncpus=8)
        for key in ("gpu_thread_ns", "other_thread_ns", "voluntary", "faults"):
            self.assertIsNone(changes[key])
            self.assertIn(key, missing)
        self.assertEqual(changes["cpu_ns"], 900)


if __name__ == "__main__":
    unittest.main()
