# SPDX-License-Identifier: GPL-2.0-or-later
"""Reduce numeric device events. All input clocks and offsets are in nanoseconds."""

from collections import defaultdict
from statistics import median
from struct import iter_unpack, unpack_from

MS = 1_000_000


def decode(data):
    if len(data) < 8 or (len(data) - 8) % 48:
        raise ValueError("missing or truncated capture")
    if unpack_from("<Q", data)[0]:
        raise ValueError("trace overflow")
    return list(iter_unpack("<6Q", data[8:]))


def bracket(readings):
    """Bound host minus guest. /proc/uptime rounds down to a centisecond."""
    if not readings or any(end < begin for begin, _, end in readings):
        raise ValueError("invalid calibration")
    low = max(begin - uptime - 10 * MS for begin, uptime, _ in readings)
    high = min(end - uptime for _, uptime, end in readings)
    if low > high:
        raise ValueError("non-overlapping clock bounds")
    return low, high


def millis(ns):
    return round(ns / MS, 3)


def gaps(stamps):
    return _gap_counts([b - a for a, b in zip(stamps, stamps[1:])])


def _gap_counts(lengths):
    if any(delta <= 0 for delta in lengths):
        raise ValueError("invalid display order")
    return {
        "intervals": len(lengths),
        "ge33": sum(dt >= 33_300_000 for dt in lengths),
        "ge50": sum(dt >= 50 * MS for dt in lengths),
        "max_ms": millis(max(lengths, default=0)),
    }


def paired_changes(records, keys, order, *, candidate="spacing"):
    """Compare consecutive opposite policies. Keep missing measures in their original pair."""
    if not records or len(records) % 2 or [r["policy"] for r in records] != list(order):
        raise ValueError("incomplete or reordered trial")
    differences = []
    for index in range(0, len(records), 2):
        pair = {r["policy"]: r for r in records[index:index + 2]}
        if candidate == "direct" or set(pair) != {"direct", candidate}:
            raise ValueError("unbalanced pair")
        direct, trial = pair["direct"], pair[candidate]
        if direct["op"] != trial["op"] or direct["op"] != records[0]["op"]:
            raise ValueError("mixed directions")
        differences.append({
            key: round(trial[key] - direct[key], 3)
            for key in keys if direct.get(key) is not None and trial.get(key) is not None
        })
    return {
        "deltas_ms": differences,
        "median_delta_ms": {
            key: round(median(row[key] for row in differences), 3)
            for key in keys if all(key in row for row in differences)
        },
    }


def adjacent_gaps(ids, times, flags):
    """Supplement full-window scores. Never bridge a missing presentation or unknown change."""
    pairs = []
    motion = []
    previous = changed = None
    for frame in ids:
        stamp = times.get(frame)
        if stamp is None:
            previous = changed = None
            continue
        if previous is not None:
            pairs.append(stamp - previous)
        previous = stamp
        if flags.get(frame) not in (0, 1):
            changed = None
        elif flags[frame]:
            if changed is not None:
                motion.append(stamp - changed)
            changed = stamp

    return {
        "possible": max(0, len(ids) - 1),
        "display": _gap_counts(pairs),
        "motion": _gap_counts(motion),
    }


def presentation(events, command, end, *, include_adjacent=False):
    """Describe both displayed content and observed motion, without bridging a missing timestamp."""
    sent, shown, flags, callbacks = {}, {}, {}, {}
    for kind, stamp, frame, value, _, _ in events:
        target = {1: sent, 2: shown, 3: flags}.get(kind)
        if target is None:
            continue
        if frame in target:
            raise ValueError("repeated generation")
        target[frame] = (stamp, value) if kind == 1 else value
        if kind == 3:
            callbacks[frame] = stamp
            # The recorder can retain its last comparison across windows.
            # Establish a local baseline even when the pre-roll was quiet.
            if len(callbacks) == 1:
                flags[frame] = 2
    ids = sorted(k for k, (_, arrival) in sent.items() if command <= arrival < end)
    if any(sent[k][1] > sent[k][0] for k in ids):
        raise ValueError("submission before arrival")
    valid = [k for k in ids if shown.get(k, 0) >= sent[k][0]]
    completed = [k for k in ids if callbacks.get(k, 0) >= sent[k][0]]
    changes = [k for k in valid if flags.get(k) == 1]
    # Ignore isolated clock/caret changes when locating the burst edges.
    # Keep every interior pause, however long. Report isolated changes separately.
    dense = set()
    for a, b in zip(changes, changes[1:]):
        if shown[b] - shown[a] <= 180 * MS:
            dense.update((a, b))
    latency = [shown[k] - sent[k][1] for k in valid]

    def stage(values):
        return millis(median(values)) if values else None

    result = {
        "submitted": len(ids),
        "shown": len(valid),
        "completed": len(completed),
        "arrival_to_submit_ms": stage([sent[k][0] - sent[k][1] for k in ids]),
        "submit_to_callback_ms": stage([callbacks[k] - sent[k][0] for k in completed]),
        "submit_to_display_ms": stage([shown[k] - sent[k][0] for k in valid]),
        "compared": sum(flags.get(k) in (0, 1) for k in valid),
        "changed": len(changes),
        "first_change_ms": millis(shown[changes[0]] - command) if changes else None,
        "first_shown_ms": millis(shown[valid[0]] - command) if valid else None,
        "age_ms": stage(latency),
    }
    if dense:
        first, last = min(dense), max(dense)
        active = [k for k in ids if first <= k <= last]
        if include_adjacent:
            result["adjacent"] = adjacent_gaps(active, {k: shown[k] for k in valid}, flags)
        result.update(
            onset_ms=millis(shown[first] - command),
            duration_ms=millis(shown[last] - shown[first]),
            skipped_generations=last - first + 1 - len(active),
        )
        if len(valid) == len(ids):
            result["display"] = gaps([shown[k] for k in active])
            if all(flags.get(k) in (0, 1) for k in active):
                result["motion"] = gaps([shown[k] for k in active if flags[k]])
    return result


def carrier_intervals(events):
    """Bracket CPU increments. Unobserved time is unknown, including long polling gaps."""
    previous = {}
    for kind, stamp, cpu, elapsed, state, word in events:
        if kind != 4:
            continue
        if cpu in previous:
            start, then, prior, wait = previous[cpu]
            duration, work = stamp - start, elapsed - then
            if duration <= 0 or work < 0:
                raise ValueError("nonmonotonic carrier sample")
            if duration <= 6 * MS:
                # TH_STATE_RUNNING includes both running and runnable. Require
                # both endpoints and no intervening marked host wait.
                stable = prior == state == 1 and wait == word and (word & 255) == 0
                yield cpu, start, stamp, work, stable, wait == word and (word & 255) != 0
        previous[cpu] = stamp, elapsed, state, word


def overlap_cpu(events, running, shift):
    """Use only intervals wholly inside a same-carrier guest execution slice.

    Keep uncapped counters to reveal accounting granularity. The low-CPU
    classification is evidence at sample resolution, not a scheduler trace.
    """
    per_cpu = defaultdict(list)
    total = covered = cpu_ns = low = longest = marked = 0
    for cpu, start, stop in running:
        if stop <= start:
            raise ValueError("empty running slice")
        total += stop - start
        per_cpu[cpu].append((start + shift, stop + shift))
    streak = {}
    for cpu, start, stop, work, stable, waiting in carrier_intervals(events):
        if not any(a <= start and stop <= b for a, b in per_cpu[cpu]):
            continue
        duration = stop - start
        covered += duration
        cpu_ns += work
        if waiting:
            marked += duration
        if stable and work * 10 < duration:
            low += duration
            prior, since = streak.get(cpu, (None, None))
            since = since if prior == start else start
            streak[cpu] = stop, since
            longest = max(longest, stop - since)
    return {
        "guest_ms": millis(total),
        "covered_ms": millis(covered),
        "cpu_ms": millis(cpu_ns),
        "marked_wait_ms": millis(marked),
        "runnable_low_cpu_ms": millis(low),
        "longest_ms": millis(longest),
    }


def fit_idle_clock(samples, switches, bounds, step=100_000):
    """Cross-check bracket against matching idle tasks and carrier idle waits.

    Use the intersection of the guest and host windows for every candidate.
    Estimate independently on odd/even CPUs to expose ambiguous fits.
    """
    from bisect import bisect_right

    changes = defaultdict(list)
    states = defaultdict(list)
    for item in switches:
        if item["prev"] == -1:
            continue
        cpu = item["cpu"]
        changes[cpu].append(item["ns"])
        states[cpu].append(item["next"] == 0)
    lo, hi = bounds
    if hi < lo or hi - lo > 200 * MS:
        raise ValueError("invalid clock bounds")
    groups = [[], []]
    for kind, stamp, cpu, _, state, wait in samples:
        if kind != 4 or state not in (1, 3):
            continue
        times = changes[cpu]
        if times and times[0] <= stamp - hi and stamp - lo < times[-1]:
            groups[cpu % 2].append((stamp, times, states[cpu], state == 3 and wait & 255 == 1))
    if not all(groups):
        raise ValueError("no common clock window")
    offsets = sorted(set(range(lo, hi, step)) | {hi})
    scores = [
        [
            sum(states[bisect_right(times, stamp - offset) - 1] == idle for stamp, times, states, idle in group)
            for offset in offsets
        ]
        for group in groups
    ]
    overall = [a + b for a, b in zip(*scores)]
    fits = [offsets[row.index(max(row))] for row in [*scores, overall]]
    count = sum(map(len, groups))
    return {
        "shift": fits[-1],
        "even_odd_delta_ms": millis(abs(fits[0] - fits[1])),
        "peak_pct": round(100 * max(overall) / count, 2),
        "worst_pct": round(100 * min(overall) / count, 2),
        "width_ms": millis(hi - lo),
        "observations": count,
    }


def compile_intervals(events):
    """Join adjacent counters on one carrier. Display events can interleave.

    CPU, count and recurrence are separate atomic samples. They may straddle
    a completion. Retain their uncapped increments for aggregation.
    """
    prior = {}
    pending = {}
    seen = False
    for kind, stamp, cpu, x, y, z in events:
        if kind == 6:
            if cpu in pending:
                raise ValueError("duplicate compilation sample")
            pending[cpu] = stamp, x, y, z
        if kind != 4:
            continue
        if cpu not in pending:
            raise ValueError("unpaired CPU sample")
        begin, cost, units, repeats = pending.pop(cpu)
        if begin > stamp:
            raise ValueError("invalid counter order")
        now = x, cost, units, repeats
        if cpu in prior:
            left, last, counters = prior[cpu]
            diff = tuple(a - b for a, b in zip(now, counters))
            if begin <= last or min(diff) < 0:
                raise ValueError("counter reversal")
            if stamp - left <= 6 * MS:
                seen = True
                yield cpu, left, stamp, stamp - last, *diff
        prior[cpu] = begin, stamp, now
    if pending or not seen:
        raise ValueError("incomplete compilation samples")


def compile_totals(intervals, running, shift):
    """Attribute completions only when both pairs fit the same running slice."""
    spans = defaultdict(list)
    for cpu, start, stop in running:
        if stop <= start:
            raise ValueError("empty running slice")
        spans[cpu].append((start + shift, stop + shift))
    covered = cpu_time = cost = units = repeats = 0
    for cpu, left, right, duration, work, elapsed, count, recurring in intervals:
        if any(a <= left and right <= b for a, b in spans[cpu]):
            covered += duration
            cpu_time += work
            cost += elapsed
            units += count
            repeats += recurring
    return dict(covered_ms=millis(covered), cpu_ms=millis(cpu_time),
                compile_ms=millis(cost), units=units, repeats=repeats)


def service_waits(selected, peers, segments, *, outgoing=()):
    """Split queue waits and associate wake contexts with in-flight peer calls.

    Supply synchronous calls into the same process. The scheduled context
    at wake is only a correlation. It can include interrupt handling.
    """
    active = defaultdict(list)
    for row in peers:
        active[row["handler"]].append(row)
    times = defaultdict(int)
    contexts = defaultdict(int)
    peer_state = defaultdict(int)
    peer_codes = defaultdict(int)
    blocking = defaultdict(int)
    requests = defaultdict(list)
    for q in outgoing:
        requests[q["tid"]].append((q["ns"], q["end"]))
    for call in selected:
        start, end = call["received"], call["reply_time"]
        for a, b, state, event in segments(call["handler"]):
            duration = min(b, end) - max(a, start)
            if duration <= 0:
                continue
            times[state] += duration
            if state != "blocked":
                continue
            actor = event.get("context")
            matching = [q for q in active.get(actor, []) if q["received"] <= b < q["reply_time"]]
            if b > end or event["prev"] != -1:
                key = "unobserved"
            elif not matching:
                key = "outside_observed_rpc"
            elif len(matching) > 1:
                key = "nested"
            elif matching[0]["node"] == call["node"]:
                key = "same_node"
                peer = matching[0]
                peer_codes[str(peer["code"])] += duration
                # Count only the part of the wait concurrent with that
                # transaction. Keep unobservable intervals separate.
                left = max(a, start, peer["received"])
                peer_state["pre_receive"] += left - max(a, start)
                unseen = b - left
                for x, y, kind, _ in segments(actor):
                    overlap = max(0, min(b, y) - max(left, x))
                    if overlap:
                        peer_state[kind] += overlap
                        unseen -= overlap
                        if kind == "blocked":
                            lo, hi = max(x, left), min(y, b)
                            intervals = sorted(requests[actor])
                            union = 0
                            for start_ns, end_ns in intervals:
                                union += max(0, min(end_ns, hi) - max(lo, start_ns))
                                lo = max(lo, end_ns)
                                if lo >= hi:
                                    break
                            blocking["sync_overlap"] += union
                            blocking["remaining"] += overlap - union
                if unseen < 0:
                    raise ValueError("overlapping states")
                peer_state["unknown"] += unseen
            else:
                key = "other_node"
            contexts[key] += duration
    return {name: {k: millis(v) for k, v in sorted(values.items())}
            for name, values in (("handler_ms", times), ("wake_context_ms", contexts),
                                  ("same_node_peer_ms", peer_state), ("same_node_codes_ms", peer_codes),
                                  ("peer_blocked_ms", blocking))}


def display_samples(events, command, end, *, adaptive):
    """Yield arrival-to-display time, adjacent gap (or None), and pacing flag.

    Restrict the sample to the requested arrival window. Do not join different
    gestures, missing callbacks, or presentations with invalid timestamps.
    """
    sent = {}
    shown = {}
    for kind, stamp, frame, value, _, paced in events:
        if kind == 1 and command <= value < end:
            if frame in sent or value > stamp or paced not in (0, 1) or (paced and not adaptive):
                raise ValueError("invalid submission or cadence")
            sent[frame] = stamp, value, paced
        elif kind == 2:
            if frame in shown:
                raise ValueError("repeated presentation")
            shown[frame] = value
    last = None
    for frame in sorted(sent):
        stamp, arrival, paced = sent[frame]
        display = shown.get(frame)
        if display is None or display < stamp:
            last = None
            continue
        gap = display - last if last is not None else None
        if gap is not None and gap <= 0:
            raise ValueError("invalid display order")
        yield display - arrival, gap, paced
        last = display


def pacing_runs(events, command, end, *, adaptive):
    """Measure consecutive minimum-duration requests within one recorded action.

    Estimate the trigger using the timestamp immediately before submission.
    The producer actually decides slightly earlier. A missing callback cannot
    resolve whether the previous image had already appeared.
    """
    rows = sorted((e for e in events if e[0] == 1), key=lambda e: e[2])
    callbacks = {e[2]: (e[1], e[3]) for e in events if e[0] == 2}
    counts = dict(submitted=0, paced=0, following_paced=0, longest=0,
                  matched=0, late_callback=0, unknown_previous=0, proxy_trigger=0)
    previous = None
    run = 0
    for row in rows:
        _, stamp, frame, arrival, _, paced = row
        if not command <= arrival < end:
            previous = row
            run = 0
            continue
        if paced not in (0, 1) or (paced and not adaptive):
            raise ValueError("unexpected policy flag")
        counts["submitted"] += 1
        counts["paced"] += paced
        counts["following_paced"] += int(paced and run > 0)
        run = run + 1 if paced else 0
        counts["longest"] = max(run, counts["longest"])
        pair = callbacks.get(previous[2]) if previous else None
        if pair and pair[1] >= previous[1]:
            pending = pair[0] > stamp and 0 < arrival - previous[3] < 29 * MS
            counts["proxy_trigger"] += int(pending)
            counts["matched"] += int(paced and pending)
            counts["late_callback"] += int(paced and pending and pair[1] <= stamp)
        else:
            counts["unknown_previous"] += 1
        previous = row
    return counts
