# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from service_wait_profile import BASE, WAIT, extend_profile


class ProfileTests(unittest.TestCase):
    def test_wait_events(self):
        config = ('duration_ms: 2300\ndata_sources { config { name: "linux.ftrace" '
                  'ftrace_config { compact_sched { enabled: false } '
                  + " ".join(f'ftrace_events: "{name}"' for name in BASE) + " } } }")
        result = extend_profile(config)
        self.assertEqual(result.count("ftrace_events:"), 9)
        for event in BASE + WAIT:
            self.assertEqual(result.count('"' + event + '"'), 1)
        self.assertNotIn("sys_enter", result)
        self.assertNotIn("callstack", result)
        self.assertNotIn("symbolize", result)
        for bad in (config.replace("2300", "2301"), config.replace("false", "true"),
                    config.replace("sched_switch", "sched_waking"), result):
            with self.assertRaises(ValueError):
                extend_profile(bad)
