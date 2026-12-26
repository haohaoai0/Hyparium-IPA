# SPDX-License-Identifier: GPL-2.0-or-later
"""Command boundaries and optional dispatcher evidence for a verified launcher swipe."""

import re

# Accept only a touchscreen event with an explicit time inside this stroke.
# Never return queue lines, coordinates, recipients, key events or identifiers.
FILTER = r"""
/^[[:space:]]*RecentQueue:/ { section=1; seen=1; next }
section && /^[[:space:]]*[A-Za-z]+:/ { section=0 }
section && /MotionEvent\(/ && /source=0x0*1002[, )]/ {
 if (!match($0,/action=(ACTION_)?(DOWN|UP|MOVE)[, )]/)) next
 action=substr($0,RSTART,RLENGTH-1)
 sub(/^action=(ACTION_)?/,"",action)
 if (!match($0,/eventTime=[0-9]+(ms|ns)[, )]/)) next
 stamp=substr($0,RSTART+10,RLENGTH-11)
 unit=substr(stamp,length(stamp)-1)
 sub(/(ms|ns)$/,"",stamp)
 sec=stamp/(unit=="ns"?1000000000:1000)
 if (sec>=lo && sec<hi+0.01 && ++n<=128) print "EVENT",action,stamp unit
}
END { print "HISTORY",seen+0,n+0 }
""".strip()


def observed(reference):
    """Add a bounded post-action query after all original focus checks."""
    begin = "echo BEGIN $(cut -d' ' -f1 /proc/uptime)"
    end = "echo END $(cut -d' ' -f1 /proc/uptime)"
    if (reference.count(begin) != 1 or reference.count(end) != 1
            or reference.count("input touchscreen swipe ") != 1
            or reference.count("showing=false") != 2 or reference.count("mCurrentFocus=") != 2
            or reference.count(" || exit 31") != 2 or reference.count(" 635 || exit 32") != 1
            or not reference.index(begin) < reference.index("input touchscreen swipe ") <
            reference.index(end) < reference.rindex(" || exit 31")):
        raise ValueError("expected a guarded short stroke")
    shell = reference.replace(begin, "lo=" + begin.removeprefix("echo BEGIN ") + '\necho BEGIN "$lo"')
    shell = shell.replace(end, "hi=" + end.removeprefix("echo END ") + '\necho END "$hi"')
    return shell + '\ndumpsys input 2>/dev/null | awk -v lo="$lo" -v hi="$hi" \'%s\' || echo HISTORY 0 0' % FILTER


def boundaries(reference):
    """Leave the original loop and checks intact. Record each input command's return."""
    result = []
    for line in reference.splitlines():
        result.append(line)
        if line.strip().startswith("input touchscreen swipe "):
            if not line.endswith(" 850 || exit 32"):
                raise ValueError("unexpected stroke")
            result.append("    echo RETURN $(cut -d' ' -f1 /proc/uptime)")
    if len(result) != len(reference.splitlines()) + 2 or "echo RETURN " in reference:
        raise ValueError("expected two strokes")
    return "\n".join(result) + "\n"


def evidence(reply, start_ns, end_ns):
    """A partial queue is never a complete stroke. Times denote events, not receipt."""
    rows = re.findall(r"^EVENT (DOWN|MOVE|UP) ([0-9]+)(ms|ns)$", reply, re.M)
    counts = re.findall(r"^HISTORY ([01]) ([0-9]+)$", reply, re.M)
    result = dict(available=len(counts) == 1 and counts[0][0] == "1", complete=False)
    if not result["available"] or len(rows) != int(counts[0][1]) or len(rows) > 128:
        return result
    times = [int(t) * (1_000_000 if u == "ms" else 1) for _, t, u in rows]
    names = [k for k, _, _ in rows]
    result["seen"] = len(rows)
    if (len(times) >= 3 and names == ["DOWN"] + ["MOVE"] * (len(times) - 2) + ["UP"]
            and all(a <= b for a, b in zip(times, times[1:]))
            and start_ns <= times[0] < times[-1] < end_ns + 10_000_000):
        result.update(complete=True, down_ns=times[0], move_ns=times[1:-1], up_ns=times[-1])
    return result
