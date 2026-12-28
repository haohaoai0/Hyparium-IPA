# SPDX-License-Identifier: GPL-2.0-or-later
"""Count consecutive long and short presentation intervals in a direct trace.

All timestamps and deltas are nanoseconds. The caller must form adjacent
generations within a single capture, with no missing timestamp or crossing
between actions. Attach both shown neighbors only when the triple is valid.
Each center counts once, even when both neighbors are short. The two bands
describe observed intervals. No physical refresh opportunity is inferred.
"""

from collections import Counter

MS = 1_000_000


def presentation_pairs(rows, *, period_ns, tolerance_ns):
    """Measure timely arrivals followed by a 20 to under 50 ms interval."""
    if not 0 < tolerance_ns < period_ns / 4:
        raise ValueError("invalid interval tolerance")
    centers = covered = paired = 0
    histogram = Counter()
    for row in rows:
        if row["arrival"] <= 0 or row["shown"] <= 0:
            raise ValueError("non-positive interval")
        if row["arrival"] >= 20 * MS or not 20 * MS <= row["shown"] < 50 * MS:
            continue
        histogram[round(row["shown"] / (MS / 10))] += 1
        if abs(row["shown"] - 2.5 * period_ns) > tolerance_ns:
            continue
        centers += 1
        if "neighbors" not in row:
            continue
        left, right = row["neighbors"]
        if min(left, right) <= 0:
            raise ValueError("non-positive neighbor")
        covered += 1
        paired += any(
            abs(gap - 1.5 * period_ns) <= tolerance_ns for gap in (left, right)
        )
    return {
        "period_ns": period_ns,
        "tolerance_ns": tolerance_ns,
        "middle": sum(histogram.values()),
        "histogram_ms": {f"{k / 10:.1f}": histogram[k] for k in sorted(histogram)},
        "centers": centers,
        "with_neighbors": covered,
        "paired": paired,
        "paired_pct": round(100 * paired / covered, 4) if covered else None,
    }
