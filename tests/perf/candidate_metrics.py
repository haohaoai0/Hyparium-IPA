# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare two three-launch blocks and keep display crossover directions separate."""
from math import isfinite
from statistics import median


def _number(value):
    if type(value) not in (float, int) or not isfinite(value) or value < 0:
        raise ValueError("invalid measurement")
    return value


def _summarize(row):
    launches = row["launches"]
    if len(launches) != 6:
        raise ValueError("two groups of three required")
    hot = [_number(record["hot"]) for record in launches]
    if min(hot) <= 0 or median(hot) != row["ms"]["hot"]:
        raise ValueError("inconsistent launch clock")
    if not 0 <= row["ge50_pct"] <= row["ge20_pct"] <= 100 or _number(row["fps"]) <= 0:
        raise ValueError("display measurements")
    return [median(hot[:3]), median(hot[3:])]


def compare_sessions(groups):
    """A candidate is between two separate control sessions. No drift model assumed."""
    if len(groups) != 3 or len({g["session"] for g in groups}) != 3:
        raise ValueError("three distinct sessions required")
    counts = {_number(g["vcpus"]) for g in groups}
    if len(counts) != 1 or not next(iter(counts)):
        raise ValueError("different vCPU counts")
    medians = [_summarize(g) for g in groups]
    candidate = groups[1]
    comparisons = []
    for index in (0, 2):
        control = groups[index]
        comparisons.append(dict(
            session=control["session"],
            group_hot_ms=[round(a - b, 3) for a, b in zip(medians[1], medians[index])],
            hot_ms=round(candidate["ms"]["hot"] - control["ms"]["hot"], 3),
            fps=round(candidate["fps"] - control["fps"], 2),
            ge20_pp=round(candidate["ge20_pct"] - control["ge20_pct"], 2),
            ge50_pp=round(candidate["ge50_pct"] - control["ge50_pct"], 2)))
    return dict(vcpus=counts.pop(), group_hot_ms=medians, candidate=candidate["session"],
                candidate_minus_controls=comparisons,
                faster_in_both_groups=all(d < 0 for row in comparisons for d in row["group_hot_ms"]))


def compare_display(runs):
    """Balance ABBA and BAAB. Compare per-interval rates instead of raw counts."""
    if [r["arm"] for r in runs] != list("ABBABAAB"):
        raise ValueError("incorrect order")
    if len({r["session"] for r in runs}) != 1 or len({r["vcpus"] for r in runs}) != 1:
        raise ValueError("mixed conditions")
    if any(a["end_seq"] >= b["start_seq"] for a, b in zip(runs, runs[1:])):
        raise ValueError("overlapping samples")
    rates = []
    for row in runs:
        frames = _number(row["shown"])
        middle, long = _number(row["gaps20_50"]), _number(row["gaps50_plus"])
        if (not frames or row["end_seq"] < row["start_seq"] or middle + long > frames
                or _number(row["seconds"]) <= 0 or _number(row["vcpus"]) <= 0):
            raise ValueError("invalid window")
        drops = _number(row["dropped"])
        rates.append(dict(fps=frames / row["seconds"], ge20_pp=100 * (middle + long) / frames,
                          ge50_pp=100 * long / frames, drops_per_second=drops / row["seconds"]))
    pairs = []
    for i in range(0, len(runs), 2):
        a, b = (i, i + 1) if runs[i]["arm"] == "A" else (i + 1, i)
        pairs.append({k: round(rates[b][k] - rates[a][k], 4) for k in rates[a]})
    return dict(vcpus=runs[0]["vcpus"], session=runs[0]["session"], candidate_minus_control=pairs,
                directions={k: [sum(d[k] < 0 for d in pairs), sum(d[k] == 0 for d in pairs),
                                sum(d[k] > 0 for d in pairs)] for k in pairs[0]})
