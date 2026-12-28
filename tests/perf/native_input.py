# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline diagnostics for the two fixed native launcher trajectories."""

import math


def sample(text, paired):
    """Only use actual reports. Count skipped ticks instead of interpolating them."""
    ticks = []
    stamps = []
    for line in text.splitlines():
        index, ns = map(int, line.split())
        if (not 0 <= index <= 102 or ns <= 0 or (paired and index % 2)
                or (ticks and (index <= ticks[-1] or ns <= stamps[-1]))):
            raise ValueError("invalid touch sample")
        ticks.append(index)
        stamps.append(ns)
    if (not ticks or ticks[0] != 0 or ticks[-1] != 102
            or not 800_000_000 <= stamps[-1] - stamps[0] <= 950_000_000):
        raise ValueError("incomplete touch window")
    return dict(start=stamps[0], end=stamps[-1], reports=len(ticks),
                skipped=(52 if paired else 103) - len(ticks),
                max_gap_ms=max(b - a for a, b in zip(stamps, stamps[1:])) / 1e6)


def intervals(row, frames):
    """frames contains generation, arrival, actual presentation and change flag."""
    start, end = row["start"], row["end"]
    active = [(k, a, p, c) for k, a, p, c in frames if start <= a < end]
    if any(a <= 0 or p is not None and p < a for _, a, p, _ in active):
        raise ValueError("invalid clock")
    shown = [(k, a, p, c) for k, a, p, c in active if p is not None]
    if any(i >= j or a >= b or p >= q for (i, a, p, _), (j, b, q, _) in zip(shown, shown[1:])):
        raise ValueError("invalid order")
    gaps = [(b[2] - a[2]) / 1e6 for a, b in zip(shown, shown[1:]) if b[0] == a[0] + 1]
    changes = [(p - start) / 1e6 for _, _, p, c in shown if c == 1]
    return dict(seconds=(end - start) / 1e9, missing=len(active) - len(shown), shown=len(shown),
                changed=len(changes), first_change_ms=changes[0] if changes else None,
                gaps_ms=gaps, ages_ms=[(p - a) / 1e6 for _, a, p, _ in shown])


def pool(rows):
    """Use actual stroke durations and weight gaps by count. Never join strokes."""
    def p95(values):
        return sorted(values)[math.ceil(len(values) * .95) - 1] if values else None

    gaps = [gap for row in rows for gap in row["gaps_ms"]]
    ages = [age for row in rows for age in row["ages_ms"]]
    first = [r["first_change_ms"] for r in rows if r["first_change_ms"] is not None]
    duration = sum(r["seconds"] for r in rows)
    if not gaps or duration <= 0:
        raise ValueError("no valid intervals")
    return dict(strokes=len(rows), seconds=duration, fps=len(ages) / duration, gaps=len(gaps),
                ge20_pct=100 * sum(g >= 20 for g in gaps) / len(gaps),
                ge50_pct=100 * sum(g >= 50 for g in gaps) / len(gaps),
                p95_ms=p95(ages), first_change_p95_ms=p95(first), with_change=len(first),
                changed=sum(r["changed"] for r in rows), missing=sum(r["missing"] for r in rows))
