# SPDX-License-Identifier: GPL-2.0-or-later
"""Decode a foreground threadLoad sample and compare same-session boundaries.

Wakeups, context switches and faults are process-wide. Do not add overlapping
wakeup classes. A thread state is an observation at one endpoint, never a
duration or a reason for blocking. Bucket totals include live threads only.
Equal counts cannot rule out a replacement or a thread that lived entirely
between reads. Use task CPU for totals; never sum it with thread CPU.
"""

import json

from host_load import counters as host_counters

GROUPS = ("probe", "carrier", "gpu", "input", "audio", "console", "runtime", "other")
STATES = ("running", "waiting", "uninterruptible")
EVENTS = ("interrupt_wakeups", "idle_wakeups", "voluntary", "involuntary", "faults", "pageins")
HOST = ("cpu_ns", "carrier_ns", "performance_ns", "energy_nj", "presented_frames")
HEADER = ("boot", "ncpus", "time_ns", "span_ns", "thermal", "listed", "unread", "groups")


def _natural(value):
    return type(value) is int and 0 <= value < 2**64


def _validate(row):
    if not isinstance(row, dict) or set(row) != set(HEADER + HOST + EVENTS):
        raise ValueError("invalid thread sample fields or missing host identity")
    if (not all(_natural(row[k]) for k in HEADER[:-3] + ("unread",))
            or row["ncpus"] == 0 or row["thermal"] > 3 or row["time_ns"] <= row["span_ns"]):
        raise ValueError("invalid host boundary")
    if any(row[k] is not None and not _natural(row[k]) for k in HOST + EVENTS + ("listed",)):
        raise ValueError("invalid task counter")
    groups = row["groups"]
    if not isinstance(groups, dict) or set(groups) != set(GROUPS):
        raise ValueError("invalid thread categories")
    for bucket in groups.values():
        if (not isinstance(bucket, dict) or set(bucket) != {"count", "user_ns", "system_ns", *STATES}
                or not all(_natural(v) for v in bucket.values())
                or sum(bucket[k] for k in STATES) > bucket["count"]
                or (not bucket["count"] and (bucket["user_ns"] or bucket["system_ns"]))):
            raise ValueError("invalid thread counts or states")
    observed = sum(bucket["count"] for bucket in groups.values())
    if observed + row["unread"] != (row["listed"] or 0):
        raise ValueError("inconsistent thread census")


def _unique(pairs):
    fields = dict(pairs)
    if len(fields) != len(pairs):
        raise ValueError("duplicate JSON key")
    return fields


def parse(text):
    """Accept the JSON payload alone or a complete successful probe reply."""
    if isinstance(text, bytes):
        text = text.decode("utf-8")
    sample = json.loads(text.removeprefix("OK threadLoad\n"), object_pairs_hook=_unique)
    _validate(sample)
    return sample


def counters(before, after, *, ncpus):
    """Return flat increments and missing reasons, preserving host_load keys.

    <group>_thread_ns is the difference of the two live sums. carrier_ns is
    the independently sampled host statistic; it overlaps carrier_thread_ns.
    No endpoint run-state count is differenced.
    """
    for sample in (before, after):
        _validate(sample)
    changes, missing = host_counters(before, after, ncpus=ncpus)
    for key in EVENTS:
        a, b = before[key], after[key]
        if None in (a, b):
            missing[key] = "counter unavailable"
        elif b < a:
            missing[key] = "counter regressed or wrapped"
        changes[key] = None if key in missing else b - a

    for name in GROUPS:
        key = name + "_thread_ns"
        a, b = before["groups"][name], after["groups"][name]
        if any(not s["listed"] or s["unread"] for s in (before, after)):
            missing[key] = "incomplete thread census"
        elif a["count"] != b["count"]:
            missing[key] = "thread count changed"
        elif not a["count"]:
            missing[key] = "category absent"
        elif name == "carrier" and a["count"] != ncpus:
            missing[key] = "incomplete carrier set"
        elif name == "probe" and a["count"] != 1:
            missing[key] = "ambiguous sampling thread"
        elif any(a[k] > b[k] for k in ("user_ns", "system_ns")):
            missing[key] = "live thread counter regressed"
        changes[key] = None if key in missing else sum(b[k] - a[k] for k in ("user_ns", "system_ns"))
    return changes, missing
