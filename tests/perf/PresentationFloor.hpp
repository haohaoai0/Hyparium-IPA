// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdio>

namespace uml::gpu {

// Main thread except for complete(). Each presentation can publish only
// into the ticket it received, including across a reset or wrap of the ring.
class PresentationFloor final {
    using Word = unsigned long long;
    static constexpr Word ms = 1'000'000;
    static constexpr Word mask = 0xffff'ffff;
    static_assert(std::atomic<Word>::is_always_lock_free);

    struct Row {
        Word submitted {}, cookie {};
        std::atomic<Word> stamp {};

        Word shown() const noexcept {
            const Word value = stamp.load(std::memory_order_relaxed);
            return (value & ~mask) == cookie && (value & mask) ?
                submitted + (value & mask) : 0;
        }
    };
    struct Counts {
        Word seen {}, dense {}, known {}, pending {}, requests {}, first {}, overflow {};
        std::array<unsigned, 512> bits {};
    } count_;

    std::array<Row, 4> rows_ {};
    std::array<Word, 96> history_ {};
    Word serial_ {}, active_ {}, cookie_ {}, capture_ {}, last_ {}, frame_ {};
    Word start_ {}, run_ {}, cool_ {};
    bool target_ {}, absolute_ {};
    Word advance_ {};

public:
    struct Ticket {
        Word cookie {}, frame {}, submitted {};
        bool floor {};
        Word deadline {};
    };

    bool active() const noexcept { return active_ != 0; }

    void suspend() noexcept {
        run_ = 0;
        cool_ = 0;
        capture_ = 0;
    }

    Word start(bool target, bool absolute = false) noexcept {
        if (active()) return 0;
        suspend();
        count_ = {};
        target_ = target;
        absolute_ = absolute;
        advance_ = 0;
        active_ = ++serial_;
        return active_;
    }

    Word startCompensated(bool target) noexcept {
        const auto serial = start(target, true);
        // Use the measured link period for this experiment only.
        if (serial) advance_ = 8'336'582;
        return serial;
    }

    Ticket prepare(Word capture, Word frame, Word arrival, Word submit, bool allowed) noexcept {
        if (!active()) return {};
        ++count_.seen;
        if (!allowed || !frame || !capture || !arrival || arrival > submit ||
            submit - arrival > 2 * ms || cookie_ == (mask << 32)) {
            suspend();
            return {};
        }
        if (!run_ || capture != capture_ || frame != frame_ + 1 ||
            arrival <= last_ || arrival - last_ >= 150 * ms) {
            suspend();
            capture_ = capture;
            start_ = arrival;
        }
        const auto gap = run_ ? arrival - last_ : 0;
        const auto index = run_ % history_.size();
        const bool dense = run_ >= history_.size() && arrival - start_ >= 2000 * ms &&
            arrival - history_[index] <= 2000 * ms;
        history_[index] = arrival;
        ++run_;
        last_ = arrival;
        frame_ = frame;
        bool hit = false;
        Word deadline = 0;
        if (dense) ++count_.dense;
        if (cool_) {
            --cool_;
        } else if (dense && gap >= 14 * ms && gap < 20 * ms) {
            const Word older = rows_[(frame - 2) % rows_.size()].shown();
            const Word prior = rows_[(frame - 1) % rows_.size()].shown();
            if (older && older <= arrival) {
                const bool known = prior >= older && prior <= submit &&
                    prior - older >= 20'590'000 && prior - older <= 21'090'000 &&
                    submit - prior < 4 * ms;
                const bool pending = !prior && submit - older >= 17 * ms && submit - older < 21 * ms;
                if (known || pending) {
                    if (!count_.first) count_.first = frame;
                    const auto relative = frame - count_.first;
                    if (relative < count_.bits.size() * 4) {
                        count_.bits[relative / 4] |= 1U << (relative % 4);
                        count_.known += known;
                        count_.pending += pending;
                        // The earlier generation is an estimate only while
                        // the previous callback is outstanding. Do not build
                        // a sequence of future targets from this estimate.
                        const auto anchor = known ? prior : older + 20'841'500;
                        deadline = anchor + 16'450'000 - advance_;
                        hit = true;
                        cool_ = 2;
                    } else {
                        ++count_.overflow;
                    }
                }
            }
        }
        auto& row = rows_[frame % rows_.size()];
        row.submitted = submit;
        cookie_ += 1ULL << 32;
        row.cookie = cookie_;
        row.stamp.store(cookie_, std::memory_order_relaxed);
        count_.requests += hit && target_;
        return {cookie_, frame, submit, hit && target_ && !absolute_,
            hit && target_ && absolute_ ? deadline : 0};
    }

    void complete(Ticket ticket, double seconds) noexcept {
        if (!ticket.cookie || !(seconds > 0 && seconds < 1e10)) return;
        const auto shown = static_cast<Word>(seconds * 1e9);
        if (shown <= ticket.submitted || shown - ticket.submitted >= mask) return;
        auto expected = ticket.cookie;
        rows_[ticket.frame % rows_.size()].stamp.compare_exchange_strong(
            expected, ticket.cookie | (shown - ticket.submitted), std::memory_order_relaxed);
    }

    bool stop(const char* reason, Word expected = 0) noexcept {
        if (!active() || (expected && expected != active_)) return false;
        active_ = 0;
        const auto& c = count_;
        char bits[513] {};
        unsigned length = 1;
        for (unsigned i = 0; i < c.bits.size(); ++i) {
            bits[i] = "0123456789abcdef"[c.bits[i]];
            if (c.bits[i]) length = i + 1;
        }
        bits[length] = 0;
        const char* name = advance_ ? "pulseLead" : (absolute_ ? "pulseTime" : "pulseFloor");
        std::fprintf(stderr, "Transition hits=%s serial=%llu seen=%llu dense=%llu known=%llu "
            "pending=%llu requests=%llu first=%llu overflow=%llu bits=%s reason=%s\n",
            target_ ? name : "pulseBase", serial_, c.seen, c.dense, c.known,
            c.pending, c.requests, c.first, c.overflow, bits, reason);
        return true;
    }
};

inline constinit PresentationFloor presentationFloor;

} // namespace uml::gpu
