# SPDX-License-Identifier: GPL-2.0-or-later
import subprocess
import unittest

from guest_input import FILTER, evidence


class InputTest(unittest.TestCase):
    def test_filter(self):
        lines = ["  RecentQueue: length=6", "    KeyEvent(private)"]
        for name, stamp in (("DOWN","900ms"), ("DOWN","1010ms"), ("MOVE","1220000000ns"),
                            ("UP","1650ms"), ("UP","1800ms")):
            lines.append(f"    MotionEvent(source=0x00001002, action={name}, eventTime={stamp}, private)")
        lines.extend(["  OtherQueue:", lines[-2]])
        text = subprocess.check_output(["awk","-v","lo=1","-v","hi=1.65",FILTER],
                                       input="\n".join(lines), text=True)
        self.assertEqual(text, "EVENT DOWN 1010ms\nEVENT MOVE 1220000000ns\nEVENT UP 1650ms\nHISTORY 1 3\n")
        self.assertTrue(evidence(text, 10**9, 1650000000)["complete"])
        for bad in (text.replace("DOWN","MOVE"),text.replace("1220","2220"),
                    text.replace("1 3","1 4"),text.replace("1010","990"),"HISTORY 0 0"):
            self.assertFalse(evidence(bad,10**9,1650000000)["complete"])
