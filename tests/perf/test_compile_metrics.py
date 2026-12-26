# SPDX-License-Identifier: GPL-2.0-or-later
import unittest

from transition_metrics import MS, compile_intervals, compile_totals, paired_changes


def sample(t, cpu, n):
    return [(6, t * MS, cpu, n * 50000, n * 3, n),
            (1, t * MS, 99, 0, 0, 0),
            (4, t * MS + 10, cpu, n * MS, 1, 0)]


class Compilation(unittest.TestCase):
    def test_local_deltas(self):
        events = sample(0, 1, 4) + sample(1, 0, 200) + sample(2, 1, 5) + sample(3, 0, 201)
        rows = list(compile_intervals(events))
        self.assertEqual(compile_totals(rows, [(1, 0, 3 * MS)], 0),
                         dict(covered_ms=2, cpu_ms=1, compile_ms=.05, units=3, repeats=1))
        self.assertEqual(compile_totals(rows, [(0, 0, 3 * MS)], MS)["units"], 3)
        self.assertEqual(compile_totals(rows, [(0, 0, 2 * MS), (0, 2 * MS, 4 * MS)], 0)["units"], 0)

    def test_gap(self):
        events = sample(0, 0, 0) + sample(2, 0, 1) + sample(10, 0, 2)
        self.assertEqual(len(list(compile_intervals(events))), 1)

    def test_invalid(self):
        for events in [sample(1, 0, 3) + sample(2, 0, 1), sample(2, 0, 1)[1:],
                       sample(1, 0, 0) + sample(2, 0, 1) + sample(3, 0, 2)[:-1]]:
            with self.assertRaises(ValueError):
                list(compile_intervals(events))

    def test_adaptive(self):
        order = ["adaptive", "direct"]
        rows = [dict(policy=k, op="enter", age=i) for i, k in enumerate(order)]
        self.assertEqual(paired_changes(rows, ["age"], order, candidate="adaptive")
                         ["median_delta_ms"]["age"], -1)
        with self.assertRaises(ValueError):
            paired_changes(rows, ["age"], order)

    def test_handler_windows(self):
        from transition_metrics import service_waits
        rpc = dict(handler=1, node=4, code=7, received=MS, reply_time=8 * MS)
        peer = dict(rpc, handler=2)
        wake = dict(prev=-1, context=2)
        states = [(0, 3 * MS, "blocked", wake), (3 * MS, 4 * MS, "wake", {}),
                  (4 * MS, 6 * MS, "running", {}), (6 * MS, 9 * MS, "reschedule", {})]
        row = service_waits([rpc], [rpc, peer], lambda tid: states if tid == 1 else [(2 * MS, 3 * MS, "running", {})])
        self.assertEqual(row["handler_ms"], dict(blocked=2, wake=1, running=2, reschedule=2))
        self.assertEqual(row["wake_context_ms"], dict(same_node=2))
        self.assertEqual(row["same_node_peer_ms"], dict(unknown=1, running=1, pre_receive=0))
        self.assertEqual(row["same_node_codes_ms"], {"7": 2})
        outgoing = [dict(tid=2, ns=MS, end=2 * MS), dict(tid=2, ns=MS, end=MS * 3 // 2)]
        row = service_waits([rpc], [peer], lambda tid: states, outgoing=outgoing)
        self.assertEqual(row["peer_blocked_ms"], dict(sync_overlap=1, remaining=1))
        peer["reply_time"] = 3 * MS
        self.assertEqual(service_waits([rpc], [peer], lambda tid: states if tid == 1 else [(2 * MS, 3 * MS, "running", {})])["wake_context_ms"],
                         dict(outside_observed_rpc=2))

    def test_pacing_samples(self):
        from transition_metrics import display_samples
        def frame(i, paced=0):
            t = i * MS
            return [(1, t + 100, i, t, 0, paced), (2, t + 900, i, t + 500, 0, 0)]
        events = frame(0) + frame(1) + frame(2, 1) + frame(3)[:1] + frame(4) + frame(5)
        self.assertEqual(list(display_samples(events, MS, 5 * MS, adaptive=True)),
                         [(500, None, 0), (500, MS, 1), (500, None, 0)])
        with self.assertRaises(ValueError):
            list(display_samples(events, MS, 5 * MS, adaptive=False))
        with self.assertRaises(ValueError):
            list(display_samples(events + frame(1), MS, 5 * MS, adaptive=True))

    def test_consecutive_requests(self):
        from transition_metrics import pacing_runs
        events = [(1, i * MS + 1, i, i * MS, 0, p) for i, p in enumerate([1, 1, 1, 0, 1])]
        events += [(2, 2 * MS, 0, MS, 0, 0), (2, 3 * MS, 1, 3 * MS, 0, 0)]
        row = pacing_runs(events, MS, 5 * MS, adaptive=True)
        self.assertEqual(row, dict(submitted=4, paced=3, following_paced=1, longest=2,
                                   matched=2, late_callback=1, unknown_previous=2, proxy_trigger=2))
