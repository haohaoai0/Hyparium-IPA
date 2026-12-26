# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate foreground process readings and defer new workloads while hot."""

import re

LEVELS = ("nominal", "fair", "serious", "critical")
SAMPLE = re.compile(r"^([0-9]+\.[0-9]+)s Andarium thermal state: phase=(\w+) state=(\w+)$", re.M)


def cooling_reason(console, *, initial=False):
    """Use console time for both notifications and elapsed hold time.

    Callers check freshness and bound their wait. A serious notification
    defers the next workload until nominal. Only critical activates the
    Android cap, which survives its last falling edge for two minutes.
    """
    records = SAMPLE.findall(console)
    times = re.findall(r"^([0-9]+\.[0-9]+)s ", console, re.M)
    if (not records or len(records) != console.count("Andarium thermal state:")
            or "runtime returned" in console or "The app terminated" in console):
        raise ValueError("missing thermal stream or finished session")
    current = None
    previous = -1
    until = 0
    pending = initial
    for stamp, phase, label in records:
        when = float(stamp)
        if (label not in LEVELS or when < previous
                or phase != ("start" if current is None else "change")):
            raise ValueError("invalid thermal history")
        if current == "critical" and label != current:
            until = when + 120
        if label in ("serious", "critical"):
            pending = True
        elif label == "nominal":
            pending = False
        current, previous = label, when
    now = float(times[-1])
    if now < previous:
        raise ValueError("console time regressed")
    if pending or (initial and current != "nominal"):
        return current
    return "critical hold" if now < until else None


def counters(before, after, *, ncpus):
    """Return raw increments and explicit reasons for missing fields."""
    if type(ncpus) is not int or ncpus <= 0:
        raise ValueError("invalid processor count")
    for sample in (before, after):
        for key in ("boot", "ncpus", "time_ns", "span_ns", "thermal"):
            if type(sample.get(key)) is not int or sample[key] < 0:
                raise ValueError(f"invalid {key}")
        if (sample["ncpus"] != ncpus or sample["thermal"] >= len(LEVELS)
                or sample["time_ns"] <= sample["span_ns"]):
            raise ValueError("inconsistent host sample")
    if (before["boot"] != after["boot"]
            or before["time_ns"] >= after["time_ns"] - after["span_ns"]):
        raise ValueError("different boots or overlapping snapshots")
    changes, missing = {}, {}
    for key in ("cpu_ns", "carrier_ns", "performance_ns", "energy_nj", "presented_frames"):
        a, b = before.get(key), after.get(key)
        if any(v is not None and (type(v) is not int or v < 0) for v in (a, b)):
            raise ValueError(f"invalid {key}")
        if a is None or b is None:
            missing[key] = "counter unavailable"
        elif b < a:
            missing[key] = "counter regressed"
        changes[key] = None if key in missing else b - a
    return changes, missing
