// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdio>
#include <time.h>

namespace uml::gpu {

/* Main-thread state, except for complete(). The callback owns its ticket.
 * A single CAS publishes the presentation delay only to the matching slot.
 * Closing a window exchanges the slot to zero without waiting for a callback. */
class MetalPhaseTrial final {
    using Word = unsigned long long;
    static constexpr Word ms = 1'000'000;
    static constexpr Word invalid = 0xffff'ffff;
    static_assert(std::atomic<Word>::is_always_lock_free);

    struct Row {
        Word frame {}, target {}, arrival {}, submit {};
        bool candidate {}, armed {};
        std::atomic<Word> callback {};
    };
    struct Counts {
        Word seen {}, sustained {}, ticks {}, near60 {}, badClock {}, noTarget {}, missed {};
        Word overflow {}, candidate {}, eligible {}, armed {}, halted {};
    };
    std::array<Row, 2048> rows_ {};
    Counts counts_;
    Word serial_ {}, active_ {}, cookie_ {}, capture_ {}, first_ {}, last_ {}, frame_ {};
    Word run_ {}, target_ {}, stable_ {}, used_ {}, history_ {}, outstanding_ {};
    bool targetMode_ {}, dense_ {};

    static Word ns(double time) noexcept
    {
        return time > 0.0 && time < 9.0e9 ? static_cast<Word>(time * 1e9) : 0;
    }

    static bool sameClock(double media) noexcept
    {
        const Word now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        const Word then = ns(media);
        return then && then <= now + ms / 2 && now <= then + ms / 2;
    }

    static bool near60(Word interval) noexcept
    {
        return interval >= 15'500'000 && interval <= 17'800'000;
    }

    static Word result(const Row& row) noexcept
    {
        return row.callback.load(std::memory_order_relaxed) & invalid;
    }

    // Require early direct presentations in the same uninterrupted cadence
    // and lead band. Do not treat a pending callback as an early presentation.
    bool evidence() const noexcept
    {
        Word early = 0, shown = 0;
        for (Word i = used_; i > history_ && used_ - i < 32; --i) {
            const auto& row = rows_[i - 1];
            if (!row.candidate || row.armed)
                continue;
            const Word delay = result(row);
            if (!delay || delay == invalid)
                continue;
            ++shown;
            early += row.submit + delay + 2 * ms <= row.target;
        }
        return shown >= 6 && early >= 3 && early * 2 >= shown;
    }

    bool healthy() noexcept
    {
        if (counts_.halted)
            return false;
        if (!outstanding_)
            return true;
        const auto& previous = rows_[outstanding_ - 1];
        const Word delay = result(previous);
        if (!delay)
            return false;
        outstanding_ = 0;
        if (delay == invalid || previous.submit + delay > previous.target + 2 * ms) {
            counts_.halted = 1;
            return false;
        }
        return true;
    }

public:
    struct Ticket {
        Word index {}, cookie {}, submit {};
        double atTime {};
    };

    [[nodiscard]] bool active() const noexcept { return active_ != 0; }
    [[nodiscard]] bool wantsTicks(Word capture) const noexcept
    {
        return active() && dense_ && capture && capture == capture_;
    }

    void invalidate() noexcept
    {
        target_ = stable_ = 0;
        history_ = used_;
    }

    // Keep all recorded rows and any outstanding safety check. Require a
    // fresh uninterrupted run after the rate or power limit clears.
    void suspend() noexcept
    {
        dense_ = false;
        capture_ = frame_ = first_ = last_ = run_ = 0;
        invalidate();
    }

    Word start(bool targeting) noexcept
    {
        if (active())
            return 0;
        if (!++serial_)
            ++serial_;
        active_ = serial_;
        counts_ = {};
        used_ = outstanding_ = first_ = last_ = frame_ = capture_ = run_ = 0;
        dense_ = false;
        targetMode_ = targeting;
        invalidate();
        return active_;
    }

    void tick(double timestamp, double target, double media) noexcept
    {
        ++counts_.ticks;
        const Word a = ns(timestamp), b = ns(target);
        if (!sameClock(media) || !a || b <= a || b - a > 50 * ms ||
            b > ns(media) + 50 * ms || b + 50 * ms < ns(media)) {
            ++counts_.badClock;
            invalidate();
            return;
        }
        const bool regular = near60(b - a);
        counts_.near60 += regular;
        if (!regular || b <= target_ || !near60(b - target_))
            invalidate();
        target_ = b;
        if (regular)
            ++stable_;
    }

    Ticket prepare(Word capture, Word frame, Word arrival, Word submit, double media,
                   bool allowed) noexcept
    {
        ++counts_.seen;
        if (!allowed) {
            suspend();
            return {};
        }
        const bool continuous = capture == capture_ && frame == frame_ + 1 &&
            arrival > last_ && arrival - last_ < 40 * ms;
        const Word gap = continuous ? arrival - last_ : 0;
        if (!continuous) {
            invalidate();
            first_ = arrival;
            run_ = 0;
        }
        capture_ = capture;
        frame_ = frame;
        last_ = arrival;
        ++run_;
        dense_ = run_ >= 97 && arrival - first_ >= 2'000 * ms;
        if (!dense_)
            return {};
        ++counts_.sustained;
        if (!target_) {
            ++counts_.noTarget;
            return {};
        }
        if (!sameClock(media) || !arrival || arrival > submit || target_ > submit + 50 * ms) {
            ++counts_.badClock;
            invalidate();
            ++counts_.noTarget;
            return {};
        }
        if (target_ <= submit) {
            ++counts_.missed;
            return {};
        }
        if (used_ >= rows_.size() || cookie_ == (invalid << 32)) {
            ++counts_.overflow;
            return {};
        }

        auto& row = rows_[used_];
        row.frame = frame;
        row.target = target_;
        row.arrival = arrival;
        row.submit = submit;
        row.candidate = false;
        row.armed = false;
        const Word lead = target_ - submit;
        if (allowed && stable_ >= 3 && used_ > history_ && gap >= 14 * ms && gap < 20 * ms &&
            lead >= 12 * ms && lead <= 15'500'000 && submit - arrival < 2 * ms) {
            const auto& prev = rows_[used_ - 1];
            const Word delay = result(prev);
            row.candidate = prev.frame + 1 == frame && !prev.armed && target_ > prev.target &&
                near60(target_ - prev.target) && delay && delay != invalid &&
                prev.submit + delay <= submit && near60(target_ - (prev.submit + delay));
        }
        if (row.candidate) {
            ++counts_.candidate;
            if (healthy() && evidence() &&
                clock_gettime_nsec_np(CLOCK_UPTIME_RAW) + ms < target_) {
                ++counts_.eligible;
                if (targetMode_) {
                    ++counts_.armed;
                    row.armed = true;
                    outstanding_ = used_ + 1;
                }
            }
        }
        // A unique high half makes a late callback harmless after reuse.
        cookie_ += 1ULL << 32;
        row.callback.store(cookie_, std::memory_order_relaxed);
        const Ticket ticket {used_, cookie_, submit, row.armed ? target_ * 1e-9 : 0.0};
        ++used_;
        return ticket;
    }

    void complete(Ticket ticket, double time) noexcept
    {
        if (!ticket.cookie)
            return;
        const Word end = ns(time);
        const Word delay = end > ticket.submit && end - ticket.submit < invalid
            ? end - ticket.submit : invalid;
        Word expected = ticket.cookie;
        rows_[ticket.index].callback.compare_exchange_strong(
            expected, ticket.cookie | delay, std::memory_order_relaxed);
    }

    bool stop(const char* reason, Word expected = 0) noexcept
    {
        if (!active() || (expected && expected != active_))
            return false;
        active_ = 0;
        Word shown = 0, pending = 0, missing = 0, early = 0, late = 0, near = 0;
        Word arrivalNs = 0, leadNs = 0, earlyNs = 0, lateNs = 0, armedShown = 0, armedLate = 0;
        Word samples = 0;
        const Word stride = used_ / 6 + 1;
        for (Word i = 0; i < used_; ++i) {
            auto& row = rows_[i];
            const Word delay = row.callback.exchange(0, std::memory_order_relaxed) & invalid;
            if (!delay || delay == invalid) {
                pending += !delay;
                missing += delay == invalid;
                continue;
            }
            const Word presented = row.submit + delay;
            ++shown;
            arrivalNs += row.target - row.arrival;
            leadNs += row.target - row.submit;
            armedShown += row.armed;
            if (presented + ms < row.target)
                ++early;
            else if (presented > row.target + ms) {
                ++late;
                armedLate += row.armed;
            } else {
                ++near;
            }
            if (presented < row.target)
                earlyNs += row.target - presented;
            else
                lateNs += presented - row.target;
            if (samples < 6 && i >= samples * stride) {
                ++samples;
                std::fprintf(stderr, "Metal phase sample=%llu %llu %llu %llu %llu %llu %u\n",
                    samples, row.frame, row.target, row.arrival, row.submit, presented,
                    static_cast<unsigned>(row.armed));
            }
        }
        const auto& c = counts_;
        std::fprintf(stderr,
            "Transition hits=%s seen=%llu sustained=%llu ticks=%llu near60=%llu bad_clock=%llu "
            "no_target=%llu missed=%llu overflow=%llu observed=%llu candidate=%llu eligible=%llu "
            "armed=%llu halted=%llu shown=%llu pending=%llu invalid=%llu early=%llu near=%llu late=%llu "
            "arrival_ns=%llu lead_ns=%llu early_ns=%llu late_ns=%llu armed_shown=%llu armed_late=%llu "
            "samples=%llu reason=%s\n",
            targetMode_ ? "phaseTarget" : "phaseObserve",
            c.seen, c.sustained, c.ticks, c.near60, c.badClock,
            c.noTarget, c.missed, c.overflow, used_, c.candidate, c.eligible,
            c.armed, c.halted, shown, pending, missing, early, near, late,
            arrivalNs, leadNs, earlyNs, lateNs, armedShown, armedLate, samples, reason);
        return true;
    }
};

inline constinit MetalPhaseTrial metalPhaseTrial;

} // namespace uml::gpu
