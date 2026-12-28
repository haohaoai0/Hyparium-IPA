# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile fixed diagnostics around a reversal. No runtime shell arguments."""

import re


def commands(reference, guard, trace, *, both_turns=False, reverse=False):
    """Reuse the guarded long strokes and the bounded scheduler profile."""
    strokes = re.findall(r"^    input touchscreen swipe (.*) \|\| exit 32$", reference, re.M)
    if (len(strokes) != 2 or not all(re.fullmatch(r"(?:[0-9]+ ){4}850", s) for s in strokes)
            or strokes[0].split()[:4] != strokes[1].split()[2:4] + strokes[1].split()[:2]
            or not reference.startswith(guard) or not guard.strip().endswith("exit 31")
            or not all(item in guard for item in ("showing=false", "mCurrentFocus="))):
        raise ValueError("expected guarded opposite launcher strokes")
    if (trace.count("duration_ms: 2300") != 1 or trace.count("perfetto --txt") != 1
            or trace.count("wait \"$job\"") != 1 or trace.count("sleep 0.40") != 1
            or trace.count("sched/sched_switch") != 1 or trace.count("sched/sched_waking") != 1):
        raise ValueError("expected bounded schedule profile")
    start = trace[trace.index("umask 077"):trace.index("sleep 0.40")]
    start = start.replace('echo "ROLES $p $a"', '')
    finish = trace[trace.index('wait "$job"'):].replace("sleep 1\n", "")
    if "am start" in start + finish or "base64" not in finish or "680000" not in finish:
        raise ValueError("unexpected trace body")
    roles = """p=$(pidof com.miui.home) || exit 32
a=$(pidof system_server) || exit 33
s=$(pidof surfaceflinger) || exit 34
r=$(ps -T -p "$p" -o TID,NAME 2>/dev/null | awk '$2=="RenderThread" {print $1;exit}')
echo "ROLES $p $a $s ${r:-0}"
"""

    def stroke(index):
        label = ("LEFT", "RIGHT")[index]
        stamp = " $(cut -d' ' -f1 /proc/uptime)\n"
        return (guard + "echo " + label + stamp + "input touchscreen swipe " + strokes[index]
                + " || exit 32\necho RETURN" + stamp)

    if reverse and not both_turns:
        raise ValueError("reversal requires both turns")
    setup = guard + roles + stroke(0)
    if both_turns:
        # Move the recorder warm-up ahead of all three strokes. Both
        # reversals now have the same focus check and no inserted delay.
        start = start.replace("duration_ms: 2300", "duration_ms: 3450")
        first = int(reverse)
        sequence = "sleep 0.40\n" + stroke(first) + stroke(1 - first) + stroke(first) + guard
        if reverse:
            return {"turnAltPlain": guard + roles + sequence + "true",
                    "turnAltTrace": guard + roles + start + sequence + finish,
                    "turnPrime": stroke(0) + guard + "true"}
        return {"turnPlain": guard + roles + sequence + "true",
                "turnTrace": guard + roles + start + sequence + finish,
                "turnBack": stroke(1) + guard + "true"}
    # The final left is immediately preceded by the same right in both arms.
    pair = "sleep 0.40\n" + stroke(1) + stroke(0) + guard
    return {"turnPlain": setup + pair + "true",
            "turnTrace": setup + start + pair + finish,
            "turnBack": stroke(1) + guard + "true"}


def markers(reply, *, reverse=False):
    """Fail closed on missing, duplicated or reordered command receipts."""
    roles = re.findall(r"^ROLES (\d+) (\d+) (\d+) (\d+)$", reply, re.M)
    events = re.findall(r"^(LEFT|RIGHT|RETURN) (\d+\.\d{2})$", reply, re.M)
    first, second = ("RIGHT", "LEFT") if reverse else ("LEFT", "RIGHT")
    if (len(roles) != 1 or any(int(v) <= 0 for v in roles[0][:3])
            or [k for k, _ in events] != [first, "RETURN", second, "RETURN", first, "RETURN"]):
        raise ValueError("incomplete turn capture")
    ns = [int(s.replace(".", "")) * 10_000_000 for _, s in events]
    if any(a > b for a, b in zip(ns, ns[1:])) or any(
            not 800_000_000 <= b - a <= 4_000_000_000 for a, b in zip(ns[::2], ns[1::2])):
        raise ValueError("invalid turn timeline")
    return dict(roles=dict(zip(("home", "server", "sf", "render"), map(int, roles[0]))),
                turns=ns, target=ns[-2], end=ns[-1])
