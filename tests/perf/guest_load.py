# SPDX-License-Identifier: GPL-2.0-or-later
"""Read one bounded guest snapshot. Call delta only within the same guest boot.

CPU shares use all guest ticks. The per-process counters include every thread.
Schedstat describes one thread and cannot distinguish disabled wait accounting
from a genuinely zero wait. Uptime includes suspend and resolves to 10 ms.
"""

import re

ROLES = ("home", "settings", "system", "surface")
UI = ROLES[:2]
PRESSURE = ("cpu", "io", "memory")
THREAD = ("run_ns", "wait_ns", "slices")

# Read procfs with shell builtins. Keep identifiers inside the guest. Reject
# ambiguous targets and verify start times across the reads. The scan for a
# unique RenderThread runs only for small UI processes and never forks per TID.
command = r"""
{
set -f
nums() {
    for x do case "$x" in ''|*[!0-9]*) return 1;; esac; done
}
stamp() {
    if read -r now rest < /proc/uptime && nums "${now%.*}" "${now#*.}"; then
        echo "$1" "$now"
    else echo "$1" -1; fi
}
procstat() {
    read -r line < "$1/stat" || return 1
    case "$line" in "${1##*/} ("*") "*) ;; *) return 1;; esac
    set -- ${line##*) }
    nums "${12}" "${13}" "${18}" "${20}" || return 1
    user=${12} sys=${13} threads=${18} start=${20}
}
sched() {
    times="-1 -1 -1"
    if read -r run wait slices rest < "$1/schedstat" && nums "$run" "$wait" "$slices"; then
        times="$run $wait $slices"
    fi
}
render() {
    [ "$threads" -le 64 ] || return
    set +f
    set -- "$dir"/task/*/comm
    set -f
    [ "$#" = "$threads" ] && [ "$#" -le 64 ] || return
    target=
    for path do
        read -r name < "$path" || return
        [ "$name" = RenderThread ] || continue
        [ -z "$target" ] || return
        target=${path%/comm}
    done
    [ -n "$target" ] && procstat "$target" || return
    birth=$start
    sched "$target"
    procstat "$target" && [ "$start" = "$birth" ] &&
        read -r name < "$target/comm" && [ "$name" = RenderThread ] &&
        rt="$birth $times"
}
sample() {
    pid=$(timeout 1 pidof "$1") || return
    nums "$pid" || return
    dir=/proc/$pid
    procstat "$dir" || return
    first=$start
    count=$threads
    sched "$dir"
    main="$start $user $sys $times"
    if [ "$2" = home ] || [ "$2" = settings ]; then render; fi
    if ! procstat "$dir" || [ "$start" != "$first" ]; then
        main="$absent"
        rt="$none"
    elif [ "$threads" != "$count" ]; then rt="$none"; fi
}
stamp begin
if read -r label a b c d e f g h rest < /proc/stat &&
    [ "$label" = cpu ] && nums "$a" "$b" "$c" "$d" "$e" "$f" "$g" "$h"; then
    echo cpu "$a" "$b" "$c" "$d" "$e" "$f" "$g" "$h"
else echo cpu -1 -1 -1 -1 -1 -1 -1 -1; fi
for kind in cpu io memory; do
    if read -r label a b c last rest < "/proc/pressure/$kind" &&
        [ "$label" = some ] && [ "${last#total=}" != "$last" ] && nums "${last#total=}"; then
        echo "$kind"_some "${last#total=}"
    else echo "$kind"_some -1; fi
done
absent="-1 -1 -1 -1 -1 -1"
none="-1 -1 -1 -1"
for role in home settings system surface; do
    case "$role" in
        home) app=com.miui.home;;
        settings) app=com.android.settings;;
        system) app=system_server;;
        surface) app=surfaceflinger;;
    esac
    main="$absent" rt="$none"
    sample "$app" "$role"
    echo "$role" "$main" "$rt"
done
stamp end
} 2>/dev/null
""".strip()


def _value(field):
    if field == "-1":
        return None
    if not re.fullmatch(r"[0-9]{1,20}", field):
        raise ValueError("invalid guest counter")
    return int(field)


def _uptime_ms(field):
    if field == "-1":
        return None
    if not re.fullmatch(r"[0-9]{1,15}\.[0-9]{2}", field):
        raise ValueError("invalid guest uptime")
    return int(field.replace(".", "")) * 10


def _thread(start, run, wait, slices):
    # A live thread with no runtime or dispatches may lack accounting.
    if (run, wait, slices) == (0, 0, 0):
        run = wait = slices = None
    return dict(start_ticks=start, run_ns=run, wait_ns=wait, slices=slices)


def parse(text):
    """Decode exactly one command response. Denials are -1, a torn response is invalid."""
    lines = [line.split() for line in text.splitlines() if line.strip()]
    layout = [("begin", 1), ("cpu", 8), *((p + "_some", 1) for p in PRESSURE),
              *((role, 10) for role in ROLES), ("end", 1)]
    if [(row[0], len(row) - 1) for row in lines] != layout:
        raise ValueError("unexpected guest snapshot layout")
    begin = _uptime_ms(lines[0][1])
    end = _uptime_ms(lines[-1][1])
    span = None if None in (begin, end) else end - begin
    if span is not None and span < 0:
        raise ValueError("guest uptime went backwards")
    rows = {name: [_value(v) for v in fields] for name, *fields in lines[1:-1]}
    roles = {}
    for role in ROLES:
        start, user, system, run, wait, slices, *render = rows[role]
        main = _thread(start, run, wait, slices)
        main.update(user_ticks=user, system_ticks=system)
        if role in UI:
            main["render"] = _thread(*render)
        roles[role] = main
    return dict(begin_ms=begin, end_ms=end, span_ms=span, cpu_ticks=rows["cpu"],
                pressure_us={p: rows[p + "_some"][0] for p in PRESSURE}, roles=roles)


def _diff(a, b):
    return b - a if a is not None and b is not None and b >= a else None


def _pct(n, d):
    return 100 * n / d if n is not None and d else None


def _timing(a, b, parent_ok=True):
    same = None if None in (a["start_ticks"], b["start_ticks"]) else int(
        a["start_ticks"] == b["start_ticks"])
    run, wait, slices = (_diff(a[k], b[k]) if parent_ok and same else None for k in THREAD)
    return dict(same_start=same if parent_ok else None,
                run_ms=None if run is None else run / 1e6,
                wait_ms=None if wait is None else wait / 1e6, slices=slices)


def delta(before, after):
    """Compare disjoint snapshots. Shares are percentages, times are not additive.

    CPU and pressure are read at the start. Roles are sampled serially within
    each span. A fixed role's start tick detects restarts within the same boot,
    except a replacement in the very same tick. missing_count counts absent
    elapsed, aggregate CPU, individual pressures, process CPU and thread deltas.
    """
    elapsed = _diff(before["begin_ms"], after["begin_ms"])
    if None not in (before["begin_ms"], after["begin_ms"]):
        if not elapsed or (before["end_ms"] is not None and before["end_ms"] > after["begin_ms"]):
            raise ValueError("snapshots overlap or are out of order")
    ticks = [_diff(a, b) for a, b in zip(before["cpu_ticks"], after["cpu_ticks"])]
    total = None if None in ticks else sum(ticks)
    busy = None if total is None else total - ticks[3] - ticks[4]
    pressure = {p: _diff(before["pressure_us"][p], after["pressure_us"][p]) for p in PRESSURE}
    missing = int(elapsed is None) + int(not total) + list(pressure.values()).count(None)
    roles = {}
    for role in ROLES:
        a, b = before["roles"][role], after["roles"][role]
        main = _timing(a, b)
        user = _diff(a["user_ticks"], b["user_ticks"])
        system = _diff(a["system_ticks"], b["system_ticks"])
        cost = user + system if main["same_start"] and None not in (user, system) else None
        main.update(cpu_ticks=cost, cpu_pct=_pct(cost, total))
        missing += int(cost is None)
        threads = [main]
        if role in UI:
            main["render"] = _timing(a["render"], b["render"], main["same_start"])
            threads.append(main["render"])
        missing += sum(t[k] is None for t in threads for k in ("run_ms", "wait_ms", "slices"))
        roles[role] = main
    return dict(elapsed_ms=elapsed, spans_ms=[before["span_ms"], after["span_ms"]],
                busy_pct=_pct(busy, total), busy_ticks=busy, total_ticks=total, cpu_ticks=ticks,
                pressure_us=pressure,
                pressure_pct={p: _pct(v, elapsed * 1000 if elapsed else None)
                              for p, v in pressure.items()},
                roles=roles, missing_count=missing)
