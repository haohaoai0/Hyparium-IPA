# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the literal guest script against synthetic counters only."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from guest_load import command, delta, parse


def snapshot(index):
    t = 10 + index
    rows = [f"begin {t}.00", f"cpu {100 + 200 * index} 0 10 {600 + 580 * index} "
            f"{2 + 20 * index} 0 0 0", f"cpu_some {50 + 250000 * index}",
            "io_some 0", "memory_some 4"]
    for role in ("home", "settings", "system", "surface"):
        render = (f"21 {30 + index * 1000000} {4 + index} 8"
                  if role in ("home", "settings") else "-1 -1 -1 -1")
        rows.append(f"{role} 20 {1 + 30 * index} {2 + 10 * index} "
                    f"{22 + 500000 * index} {30 + 6000000 * index} {1 + index} {render}")
    return "\n".join(rows + [f"end {t}.03"])


class LoadTests(unittest.TestCase):
    def test_deltas(self):
        first = parse(snapshot(0).replace("\n", "\r\n"))
        d = delta(first, parse(snapshot(1)))
        self.assertEqual(d["missing_count"], 0)
        self.assertEqual(d["elapsed_ms"], 1000)
        self.assertEqual(d["spans_ms"], [30, 30])
        self.assertEqual(d["total_ticks"], 800)
        self.assertEqual(d["busy_ticks"], 200)
        self.assertEqual(d["busy_pct"], 25)
        self.assertEqual(d["pressure_pct"], dict(cpu=25, io=0, memory=0))
        home = d["roles"]["home"]
        self.assertEqual(home["cpu_ticks"], 40)
        self.assertEqual(home["cpu_pct"], 5)
        self.assertEqual((home["run_ms"], home["wait_ms"], home["slices"]), (0.5, 6, 1))
        self.assertEqual(home["render"]["run_ms"], 1)
        self.assertEqual(home["render"]["wait_ms"], 0.000001)

    def test_missing_restart_and_rollbacks(self):
        after = snapshot(1).replace("home 20 ", "home 50 ").replace("settings 20 31", "settings 20 0")
        after = after.replace("21 1000030", "23 1000030").replace("io_some 0", "io_some -1")
        after = after.replace("memory_some 4", "memory_some 1").replace("cpu 300", "cpu 1")
        d = delta(parse(snapshot(0)), parse(after))
        self.assertIsNone(d["busy_pct"])
        self.assertIsNone(d["pressure_us"]["io"])
        self.assertIsNone(d["pressure_pct"]["memory"])
        self.assertEqual(d["pressure_us"]["cpu"], 250000)
        self.assertGreater(d["missing_count"], 0)
        home, settings = (d["roles"][k] for k in ("home", "settings"))
        self.assertEqual(home["same_start"], 0)
        for k in ("cpu_ticks", "wait_ms", "run_ms", "slices"):
            self.assertIsNone(home[k])
        self.assertIsNone(home["render"]["run_ms"])
        self.assertIsNone(settings["cpu_ticks"])
        self.assertEqual(settings["wait_ms"], 6)
        self.assertEqual(settings["render"]["same_start"], 0)
        self.assertIsNone(settings["render"]["wait_ms"])
        self.assertEqual(d["roles"]["system"]["cpu_ticks"], 40)
        self.assertIsNone(d["roles"]["system"]["cpu_pct"])

    def test_invalid(self):
        first = snapshot(0)
        for text in (first + "\nunknown 0", first.replace("system", "settings"),
                     first.replace("cpu_some 50", "cpu_some bad"),
                     first.replace("10.03", "9.99"), first.split("surface")[0]):
            with self.assertRaises(ValueError):
                parse(text)
        for start in ("10.01", "9.99", "10.00"):
            with self.assertRaises(ValueError):
                delta(parse(first), parse(snapshot(1).replace("11.00", start)))

    def test_shell(self):
        self.assertLess(len(command.encode()), 4000)
        self.assertNotIn('"""##', command)
        self.assertNotIn(r"\##", command)
        self.assertNotIn("su ", command)
        with tempfile.TemporaryDirectory() as root:
            base = Path(root)

            def write(path, value):
                file = base / path
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_text(value + "\n")

            def stat(pid, count, birth):
                return (f"{pid} (a ) name) S " + "0 " * 10
                        + f"14 15 0 0 0 0 {count} 0 {birth} 0")

            # No external binary is on PATH. The only external call is replaced
            # with a shell function, including a multiple-PID and a denied case.
            stub = """
timeout() {
    [ "$1 $2" = "1 pidof" ] || exit 3
    case "$3" in
        com.miui.home) echo 123;;
        com.android.settings) echo 456;;
        system_server) echo "777 888";;
        surfaceflinger) return 1;;
        *) exit 4;;
    esac
}
"""
            def check():
                script = stub + command.replace("/proc/", "$base/")
                output = subprocess.run(["/bin/sh"], text=True, input=script,
                                        env={"base": root, "PATH": ""}, timeout=5,
                                        check=True, capture_output=True)
                self.assertEqual(output.stderr, "")
                self.assertNotIn("123", output.stdout)
                self.assertNotIn("name", output.stdout)
                return parse(output.stdout)

            write("uptime", "20.50 123.0")
            write("stat", "cpu 8 7 6 5 4 3 2 1 91 92")
            write("pressure/cpu", "some avg10=0 avg60=0 avg300=0 total=9007199254740993")
            write("pressure/io", "full avg10=0 avg60=0 avg300=0 total=2")
            write("123/stat", stat(123, 2, 90))
            write("123/schedstat", "500000 21000 2")
            write("123/task/123/comm", "main")
            write("123/task/124/comm", "RenderThread")
            write("123/task/124/stat", stat(124, 2, 91))
            write("123/task/124/schedstat", "6000 9000 4")
            write("456/stat", stat(456, 80, 93))
            sample = check()
            self.assertEqual(sample["begin_ms"], 20500)
            self.assertEqual(sample["cpu_ticks"], list(range(8, 0, -1)))
            self.assertEqual(sample["pressure_us"], dict(cpu=9007199254740993, io=None, memory=None))
            roles = sample["roles"]
            home = roles["home"]
            self.assertEqual((home["start_ticks"], home["user_ticks"], home["system_ticks"]),
                             (90, 14, 15))
            self.assertEqual(home["wait_ns"], 21000)
            self.assertEqual(home["render"]["run_ns"], 6000)
            self.assertEqual(roles["settings"]["start_ticks"], 93)
            self.assertIsNone(roles["settings"]["run_ns"])
            self.assertIsNone(roles["system"]["start_ticks"])
            self.assertIsNone(roles["surface"]["start_ticks"])
            write("123/task/123/comm", "RenderThread")
            write("123/schedstat", "0 0 0")
            home = check()["roles"]["home"]
            self.assertIsNone(home["render"]["start_ticks"])
            self.assertIsNone(home["run_ns"])
            write("123/stat", "unreadable")
            self.assertIsNone(check()["roles"]["home"]["start_ticks"])


if __name__ == "__main__":
    unittest.main()
