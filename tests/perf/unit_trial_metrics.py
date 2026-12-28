# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline checks for foreground A64 unit trials with an unchanged vCPU count."""
from statistics import median


def startup_parts(launches, groups):
    """Retain each first paired frame. Android's HOT clock has a different origin."""
    if not launches or len(launches) != len(groups):
        raise ValueError("unpaired launches")
    result = []
    for launch, group in zip(launches, groups):
        if launch["Status"] != "ok" or launch["LaunchState"] != "HOT":
            raise ValueError("unexpected activity state")
        main, sub = (min((f for f in group if f["window"].startswith(name)),
                         key=lambda f: f["offset"]) for name in ("main", "sub"))
        if (main["offset"], main["start"]) != (sub["offset"], sub["start"]):
            raise ValueError("different first frames")
        if sub["ui"] < main["ui"]:
            raise ValueError("wrong window order")
        row = dict(hot=int(launch["TotalTime"]), command_to_vsync=main["offset"],
                   vsync_to_input=main["start"], input_to_main=main["ui"],
                   command_to_input=round(main["offset"] + main["start"], 3),
                   main_to_sub=round(sub["ui"] - main["ui"], 3))
        for name in ("runtime_ms", "runqueue_ms"):
            if name in launch:
                row[name] = launch[name][0]
        result.append(row)
    return result


def medians(rows):
    return {key: round(median(r[key] for r in rows), 3)
            for key in sorted(set.intersection(*(set(row) for row in rows)))}


def compare_blocks(blocks):
    """Keep both chronological directions, separate warmups and all slow launches."""
    if [b["requested"] for b in blocks] != [6, 3, 3, 6]:
        raise ValueError("unexpected order")
    if len({b["session"] for b in blocks}) != 1:
        raise ValueError("mixed sessions")
    summaries = []
    for index, b in enumerate(blocks):
        if (b["order"] != index or b["confirmed"] != b["requested"]
                or b["end_limit"] != b["requested"]):
            raise ValueError("missing scanner confirmation")
        if len(b["measured"]) != 3 or len(b["warmup"]) != 1:
            raise ValueError("incomplete trial")
        summaries.append(medians(b["measured"]))
    pairs = []
    for standard, shorter in [(0, 1), (3, 2)]:
        a, b = summaries[standard], summaries[shorter]
        pairs.append({name: round(b[name] - a[name], 3) for name in sorted(a.keys() & b.keys())})
    pooled = {str(limit): medians([r for b in blocks if b["requested"] == limit
                                  for r in b["measured"]]) for limit in (6, 3)}
    return dict(medians_by_block=summaries, shorter_minus_standard_ms=pairs, pooled=pooled)


def low_load(samples, boot_completed, count=6, threshold=25):
    """First fully observed run under the limit, ignoring pre-boot samples and gaps."""
    if count < 1:
        raise ValueError("invalid window")
    streak = 0
    last = None
    for stamp, load in samples:
        if stamp <= boot_completed:
            continue
        if last is not None:
            if stamp < last:
                raise ValueError("reversed time")
            if stamp - last > 3:
                streak = 0
        streak = streak + 1 if 0 <= load < threshold else 0
        if streak >= count:
            return stamp
        last = stamp
    return None
