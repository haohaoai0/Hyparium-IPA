# SPDX-License-Identifier: GPL-2.0-or-later
"""Fixed diagnostic variants of the two-direction launcher workload.

Keep the reference command intact. Apply the same lock and focus checks before
both strokes, then optionally add 150 ms before each interior guard. The marks
identify command starts and do not measure delivery to the input dispatcher.
"""


def matched_profiles(reference):
    lines = reference.splitlines(keepends=True)
    left, = [i for i, s in enumerate(lines) if s.strip().startswith("echo LEFT ")]
    right, = [i for i, s in enumerate(lines) if s.strip().startswith("echo RIGHT ")]
    guard = lines[left - 1]
    policy = "    dumpsys window policy | grep -q 'showing=false' && "
    if (not guard.startswith(policy) or right != left + 3
            or lines[right - 1] != "    " + guard[len(policy):]
            or "mCurrentFocus=" not in guard or not guard.endswith(" || exit 31\n")
            or lines[left - 2].strip() != "for i in 1 2 3 4 5 6 7 8 9 10; do"
            or lines[right + 2].strip() != "done"):
        raise ValueError("unexpected focus checks or loop")
    for i, name in ((left, "LEFT"), (right, "RIGHT")):
        if (lines[i].strip() != f"echo {name} $(cut -d' ' -f1 /proc/uptime)"
                or not lines[i + 1].strip().startswith("input touchscreen swipe ")
                or not lines[i + 1].endswith(" 850 || exit 32\n")):
            raise ValueError("unexpected stroke or timestamp")

    lines[right - 1] = guard
    even = "".join(lines)
    lines[left - 1] = '    if [ "$i" != 1 ]; then sleep 0.15 || exit 32; fi\n' + guard
    lines[right - 1] = "    sleep 0.15 || exit 32\n" + guard
    return {"motionEven": even, "motionSpaced": "".join(lines)}
