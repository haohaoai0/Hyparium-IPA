# SPDX-License-Identifier: GPL-2.0-or-later
"""Fixed, opt-in Perfetto events for short service-wait diagnostics."""
import re

BASE = ("binder/binder_transaction", "binder/binder_transaction_received",
        "sched/sched_switch", "sched/sched_waking")
WAIT = ("sched/sched_blocked_reason", "sched/sched_stat_iowait", "sched/sched_stat_blocked",
        "sched/sched_stat_sleep", "syscalls/sys_exit_futex")


def extend_profile(config):
    """Only extend the pinned profile. A missing event must be reported by the reader."""
    if (tuple(re.findall(r'ftrace_events:\s*"([^"]+)"', config)) != BASE
            or config.count("compact_sched { enabled: false }") != 1
            or config.count("duration_ms: 2300\n") != 1
            or config.count('name: "linux.ftrace"') != 1):
        raise ValueError("unexpected diagnostic profile")
    anchor = 'ftrace_events: "sched/sched_waking"'
    if config.count(anchor) != 1:
        raise ValueError("unexpected insertion point")
    extra = " ".join(f'ftrace_events: "{event}"' for event in WAIT)
    return config.replace(anchor, anchor + " " + extra)
