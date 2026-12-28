# SPDX-License-Identifier: GPL-2.0-or-later
import subprocess
import unittest

from turn_capture import commands, markers

GUARD = "showing=false && mCurrentFocus=home || exit 31\n"
REFERENCE = GUARD + """    input touchscreen swipe 1 2 3 4 850 || exit 32
    input touchscreen swipe 3 4 1 2 850 || exit 32
"""
PROFILE = """umask 077
echo 'duration_ms: 2300 sched/sched_switch sched/sched_waking' | perfetto --txt &
job=$!
sleep 0.40
wait "$job"
test 1 -lt 680000 && base64 x
"""
REPLY = """ROLES 1 2 3 0
LEFT 1.00
RETURN 1.91
RIGHT 2.50
RETURN 3.46
LEFT 3.59
RETURN 4.51"""


class TurnTest(unittest.TestCase):
    def test_same_guard_before_both_turns(self):
        ops = commands(REFERENCE, GUARD, PROFILE, both_turns=True)
        self.assertIn("duration_ms: 3450", ops["turnTrace"])
        for name in ("turnTrace", "turnPlain"):
            text = ops[name]
            subprocess.run(["sh", "-n"], input=text, text=True, check=True)
            self.assertEqual(text.count("sleep 0.40"), 1)
            self.assertLess(text.index("sleep 0.40"), text.index("input touchscreen"))
            self.assertEqual(text.count("input touchscreen"), 3)
            self.assertEqual(text.count("echo RETURN"), 3)
            for field in text.split("input touchscreen")[:-1]:
                self.assertIn(GUARD, field)
        self.assertEqual(ops["turnBack"], commands(REFERENCE, GUARD, PROFILE)["turnBack"])

    def test_reverse(self):
        ops = commands(REFERENCE, GUARD, PROFILE, both_turns=True, reverse=True)
        for name in ("turnAltPlain", "turnAltTrace"):
            text = ops[name]
            subprocess.run(["sh", "-n"], input=text, text=True, check=True)
            self.assertEqual(text.count("sleep 0.40"), 1)
            self.assertEqual(text.count("duration_ms: 3450"), int(name == "turnAltTrace"))
            combined = ops["turnPrime"] + text
            strokes = combined.split("input touchscreen swipe ")
            self.assertEqual([part[:7] for part in strokes[1:]], ["1 2 3 4", "3 4 1 2"] * 2)
            self.assertTrue(all(GUARD in part for part in strokes))
        swapped = REPLY.replace("LEFT", "_").replace("RIGHT", "LEFT").replace("_", "RIGHT")
        self.assertEqual(markers(swapped, reverse=True), markers(REPLY))
        with self.assertRaises(ValueError):
            markers(REPLY, reverse=True)
        with self.assertRaises(ValueError):
            markers(swapped)
        with self.assertRaises(ValueError):
            commands(REFERENCE, GUARD, PROFILE, reverse=True)

    def test_fixed(self):
        ops = commands(REFERENCE, GUARD, PROFILE)
        for key, op in ops.items():
            subprocess.run(["sh", "-n"], input=op, text=True, check=True)
            self.assertEqual(op.count("input touchscreen"), 1 if key == "turnBack" else 3)
            self.assertEqual(op.count("perfetto --txt"), int(key == "turnTrace"))
            for part in op.split("input touchscreen")[:-1]:
                self.assertIn(GUARD, part)
        with self.assertRaises(ValueError):
            commands(REFERENCE.replace("3 4 1", "3 5 1"), GUARD, PROFILE)
        with self.assertRaises(ValueError):
            commands(REFERENCE, GUARD, PROFILE.replace("2300", "5000"))

    def test_window(self):
        self.assertEqual(markers(REPLY)["target"], 3_590_000_000)
        for bad in (REPLY * 2, REPLY.replace("3.59", "3.39"), REPLY.replace("4.51", "3.60"),
                    REPLY.replace("2 3", "0 3"), REPLY.replace("RIGHT", "LEFT")):
            with self.assertRaises(ValueError):
                markers(bad)
