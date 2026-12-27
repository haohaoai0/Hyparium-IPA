// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdio>
#include <time.h>

namespace uml::gpu {

/* Main thread except complete(). Tickets own a unique high half. A stale
 * callback cannot publish through a stopped or reused row. No per-frame logs,
 * waits, rescheduling, preferred rate requests or timed presentation. */
class MetalPhaseTrial final {
    using Word = unsigned long long;
    static constexpr Word ms = 1'000'000;
    static constexpr Word invalid = 0xffff'ffff;
    static_assert(std::atomic<Word>::is_always_lock_free);

    struct Counts {
        Word seen {};
        Word suspended {};
        Word sustained {};
        Word ticks {};
        Word bad_tick {};
        Word tick_overflow {};
        Word valid_ticks {};
        Word interval_ns {};
        Word sub12 {};
        Word near120 {};
        Word advances {};
        Word advance_ns {};
        Word confirmed {};
        Word period_ns {};
        Word expired {};
        Word bad_clock {};
        Word overflow {};
        Word observed {};
        Word shown {};
        Word pending {};
        Word invalid {};
        Word covered {};
        Word aligned {};
        Word early {};
        Word near {};
        Word late {};
        Word wait_ns {};
        Word commit_ns {};
        Word pairs {};
        Word timely {};
        Word middle {};
        Word matched {};
        Word matched_middle {};
        Word slot1 {};
        Word slot2 {};
        Word slot3 {};
        Word first {};
        Word first_middle {};
        Word second {};
        Word second_middle {};
        Word narrow1 {};
        Word narrow1_middle {};
        Word narrow2 {};
        Word narrow2_middle {};
        Word beyond {};
        Word commit_late {};
        Word callback_late {};
        Word samples {};
    };
    struct Tick {
        Word segment {}, stamp {}, target {}, callback {};
    };
    struct Row {
        Word capture {}, segment {}, frame {}, arrival {}, submit {}, commit {};
        std::atomic<Word> result {};
    };
    struct Frame {
        Word capture {}, segment {}, frame {}, arrival {}, shown {}, slot {}, index {};
    };
    Counts counts_;
    std::array<Tick, 8192> ticks_ {};
    std::array<Row, 4096> rows_ {};
    Word serial_ {}, active_ {}, cookie_ {}, segment_ {}, capture_ {}, first_ {}, last_ {}, run_ {};
    bool dense_ {}, targetMode_ {};

    static Word ns(double t) noexcept
    {
        return t > 0.0 && t < 9.0e9 ? static_cast<Word>(t * 1e9) : 0;
    }

    static Word distance(Word a, Word b) noexcept { return a >= b ? a - b : b - a; }

    static bool sameClock(Word media) noexcept
    {
        return media && distance(media, clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) <= ms / 2;
    }

    // A reported future target alone is insufficient. Demand the matching
    // next timestamp. Split on skips, duplicates, invalid times or new runs.
    static bool confirmed(const Tick& a, const Tick& b) noexcept
    {
        return a.segment == b.segment && b.stamp > a.stamp &&
            distance(b.stamp, a.target) <= ms / 2;
    }

public:
    struct Ticket {
        Word index {}, cookie {}, submit {};
    };

    [[nodiscard]] bool active() const noexcept { return active_ != 0; }
    [[nodiscard]] bool wantsTicks(Word capture) const noexcept
    {
        return active() && dense_ && capture && capture == capture_;
    }

    void invalidate() noexcept { ++segment_; }

    void suspend() noexcept
    {
        dense_ = false;
        capture_ = first_ = last_ = run_ = 0;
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
        targetMode_ = targeting;
        suspend();
        return active_;
    }

    void tick(double timestamp, double target, double media) noexcept
    {
        auto& c = counts_;
        ++c.ticks;
        const Word a = ns(timestamp), b = ns(target), now = ns(media);
        if (!sameClock(now) || !a || b <= a || b - a < 4 * ms || b - a > 50 * ms ||
            distance(b, now) > 50 * ms) {
            ++c.bad_tick;
            invalidate();
            return;
        }
        if (c.valid_ticks >= ticks_.size()) {
            ++c.tick_overflow;
            invalidate();
            return;
        }
        const Word delta = b - a;
        c.interval_ns += delta;
        c.sub12 += delta < 12 * ms;
        c.near120 += delta >= 7'800'000 && delta <= 8'900'000;
        c.expired += b <= now;
        Tick t {segment_, a, b, now};
        if (c.valid_ticks) {
            const Tick& prev = ticks_[c.valid_ticks - 1];
            if (prev.segment == segment_ && a > prev.stamp) {
                ++c.advances;
                c.advance_ns += a - prev.stamp;
            }
            if (confirmed(prev, t)) {
                ++c.confirmed;
                c.period_ns += a - prev.stamp;
            } else if (prev.segment == segment_) {
                invalidate();
                t.segment = segment_;
            }
        }
        ticks_[c.valid_ticks++] = t;
    }

    Ticket prepare(Word capture, Word frame, Word arrival, Word submit, double media,
                   bool allowed) noexcept
    {
        auto& c = counts_;
        ++c.seen;
        if (!allowed) {
            ++c.suspended;
            suspend();
            return {};
        }
        if (!sameClock(ns(media)) || !frame || !arrival || arrival > submit ||
            distance(ns(media), submit) > 50 * ms) {
            ++c.bad_clock;
            suspend();
            return {};
        }
        // Keep the link asleep during isolated frames. A missed generation
        // does not reset warmup, but no comparison may span that omission.
        if (capture != capture_ || arrival <= last_ || arrival - last_ >= 100 * ms) {
            suspend();
            capture_ = capture;
            first_ = arrival;
        }
        last_ = arrival;
        ++run_;
        dense_ = run_ >= 24 && arrival - first_ >= 400 * ms;
        if (!dense_)
            return {};
        ++c.sustained;
        if (c.observed == rows_.size() || cookie_ == (invalid << 32)) {
            ++c.overflow;
            return {};
        }
        auto& row = rows_[c.observed];
        row.capture = capture;
        row.segment = segment_;
        row.frame = frame;
        row.arrival = arrival;
        row.submit = submit;
        row.commit = 0;
        cookie_ += 1ULL << 32;
        row.result.store(cookie_, std::memory_order_relaxed);
        return {c.observed++, cookie_, submit};
    }

    void committing(Ticket ticket) noexcept
    {
        if (ticket.cookie && rows_[ticket.index].result.load(std::memory_order_relaxed) == ticket.cookie)
            rows_[ticket.index].commit = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    }

    void complete(Ticket ticket, double time) noexcept
    {
        const Word end = ns(time);
        const Word delay = end > ticket.submit && end - ticket.submit < invalid
            ? end - ticket.submit : invalid;
        Word expected = ticket.cookie;
        rows_[ticket.index].result.compare_exchange_strong(
            expected, ticket.cookie | delay, std::memory_order_relaxed);
    }

    bool stop(const char* reason, Word expected = 0) noexcept
    {
        if (!active() || (expected && expected != active_))
            return false;
        active_ = 0;
        auto& c = counts_;
        Word cursor = 0;
        Frame prev {};
        const Word stride = c.observed / 6 + 1;
        for (Word i = 0; i < c.observed; ++i) {
            auto& r = rows_[i];
            const Word delay = r.result.exchange(0, std::memory_order_relaxed) & invalid;
            if (!delay || delay == invalid || r.commit < r.submit || r.submit + delay < r.commit) {
                c.pending += !delay;
                c.invalid += delay != 0;
                prev = {};
                continue;
            }
            const Word shown = r.submit + delay;
            ++c.shown;
            c.wait_ns += shown - r.arrival;
            c.commit_ns += r.commit - r.arrival;
            const bool pair = prev.capture == r.capture && prev.frame + 1 == r.frame &&
                prev.arrival < r.arrival && prev.shown < shown;
            const Word gap = pair ? r.arrival - prev.arrival : 0;
            const bool timely = pair && gap < 20 * ms;
            const bool middle = timely && shown - prev.shown >= 20 * ms && shown - prev.shown < 50 * ms;
            c.pairs += pair;
            c.timely += timely;
            c.middle += middle;
            Frame now {r.capture, r.segment, r.frame, r.arrival, shown, 0, 0};

            // Offline join on stop. Walk the actual stamps, with no projection
            // before or beyond the captured slots. Use the same segment only.
            while (cursor < c.valid_ticks && (ticks_[cursor].segment < r.segment ||
                    (ticks_[cursor].segment == r.segment && cursor + 1 < c.valid_ticks &&
                     ticks_[cursor + 1].segment == r.segment && ticks_[cursor + 1].stamp <= r.arrival)))
                ++cursor;
            if (cursor + 1 >= c.valid_ticks || ticks_[cursor].segment != r.segment ||
                ticks_[cursor].stamp > r.arrival || !confirmed(ticks_[cursor], ticks_[cursor + 1])) {
                prev = now;
                continue;
            }
            const Tick& t = ticks_[cursor];
            const Word next = ticks_[cursor + 1].stamp;
            Word j = cursor;
            while (j + 1 < c.valid_ticks && ticks_[j + 1].segment == r.segment &&
                   ticks_[j + 1].stamp <= shown)
                ++j;
            if (j + 1 < c.valid_ticks && ticks_[j + 1].segment == r.segment) {
                if (distance(shown, ticks_[j + 1].stamp) < distance(shown, ticks_[j].stamp))
                    ++j;
            } else if (distance(shown, ticks_[j].stamp) > ms) {
                prev = now;
                continue;
            }
            ++c.covered;
            if (shown + ms < next)
                ++c.early;
            else if (shown > next + ms)
                ++c.late;
            else
                ++c.near;
            if (distance(shown, ticks_[j].stamp) <= ms) {
                ++c.aligned;
                now.slot = ticks_[j].stamp;
                now.index = j;
            }
            if (timely && prev.segment == now.segment && prev.slot && now.slot && now.index > prev.index) {
                ++c.matched;
                c.matched_middle += middle;
                const Word steps = now.index - prev.index;
                c.slot1 += steps == 1;
                c.slot2 += steps == 2;
                c.slot3 += steps >= 3;
                const bool first = r.arrival - t.stamp < next - r.arrival;
                ++(first ? c.first : c.second);
                (first ? c.first_middle : c.second_middle) += middle;
                if (gap >= 16 * ms && gap < 18 * ms) {
                    ++(first ? c.narrow1 : c.narrow2);
                    (first ? c.narrow1_middle : c.narrow2_middle) += middle;
                }
                if (now.index > cursor + 1) {
                    ++c.beyond;
                    c.commit_late += r.commit >= next;
                    c.callback_late += t.callback > r.submit;
                }
                if (c.samples < 6 && i >= c.samples * stride) {
                    ++c.samples;
                    std::fprintf(stderr, "Metal phase sample=%llu %llu %llu %llu %llu %llu %llu "
                        "%llu %llu %llu %llu %llu %llu %llu %llu\n",
                        c.samples, r.frame, t.stamp, t.target, next, t.callback, r.arrival, r.submit,
                        r.commit, now.slot, shown, prev.frame, prev.arrival, prev.slot, prev.shown);
                }
            }
            prev = now;
        }
        std::fprintf(stderr,
            "Transition hits=%s "
            "seen=%llu suspended=%llu sustained=%llu ticks=%llu bad_tick=%llu "
            "tick_overflow=%llu valid_ticks=%llu interval_ns=%llu sub12=%llu near120=%llu "
            "advances=%llu advance_ns=%llu confirmed=%llu period_ns=%llu expired=%llu "
            "bad_clock=%llu overflow=%llu observed=%llu shown=%llu pending=%llu "
            "invalid=%llu covered=%llu aligned=%llu early=%llu near=%llu "
            "late=%llu wait_ns=%llu commit_ns=%llu pairs=%llu timely=%llu "
            "middle=%llu matched=%llu matched_middle=%llu slot1=%llu slot2=%llu "
            "slot3=%llu first=%llu first_middle=%llu second=%llu second_middle=%llu "
            "narrow1=%llu narrow1_middle=%llu narrow2=%llu narrow2_middle=%llu beyond=%llu "
            "commit_late=%llu callback_late=%llu samples=%llu "
            "reason=%s\n",
            targetMode_ ? "phaseTarget" : "phaseObserve",
            c.seen, c.suspended, c.sustained, c.ticks, c.bad_tick,
            c.tick_overflow, c.valid_ticks, c.interval_ns, c.sub12, c.near120,
            c.advances, c.advance_ns, c.confirmed, c.period_ns, c.expired,
            c.bad_clock, c.overflow, c.observed, c.shown, c.pending,
            c.invalid, c.covered, c.aligned, c.early, c.near,
            c.late, c.wait_ns, c.commit_ns, c.pairs, c.timely,
            c.middle, c.matched, c.matched_middle, c.slot1, c.slot2,
            c.slot3, c.first, c.first_middle, c.second, c.second_middle,
            c.narrow1, c.narrow1_middle, c.narrow2, c.narrow2_middle, c.beyond,
            c.commit_late, c.callback_late, c.samples,
            reason);
        return true;
    }
};

inline constinit MetalPhaseTrial metalPhaseTrial;

} // namespace uml::gpu
