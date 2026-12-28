// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <span>

namespace uml::gpu {

/* One transport thread runs the control queue and calls present() inline.
 * A retry leaves that queue's head in place, but the request ID is new on
 * every attempt. Count the span from its first blocked flush to admission,
 * including any intervening scheduling delay. All contexts contribute to
 * the submit totals. Neither span measures hardware GPU execution. */
class TransportTimeline final {
    using Word = std::uint64_t;
    Word token_ {}, blocked_ {}, flush_ {}, admitted_ {}, submits_ {}, duration_ {};

public:
    void begin(Word token, bool flush, bool blocked, Word now) noexcept
    {
        if (token != token_) {
            *this = {};
            token_ = token;
        }
        flush_ = 0;
        if (!token || !flush) {
            blocked_ = 0;
            return;
        }
        if (blocked) {
            if (!blocked_)
                blocked_ = now;
            return;
        }
        flush_ = blocked_ ? blocked_ : now;
        admitted_ = now;
        blocked_ = 0;
    }

    void submitted(Word duration) noexcept
    {
        ++submits_;
        duration_ += duration;
    }

    [[nodiscard]] std::array<Word, 6> arrival(Word token, Word generation) const noexcept
    {
        if (!token || token_ != token || !flush_)
            return {};
        return {7, flush_, generation, admitted_ - flush_, submits_, duration_};
    }
};

/* A short diagnostic window. Never retain images, thread names or addresses.
 * Callbacks may arrive after a new measurement has begun. */
class TransitionTrace final {
public:
    using Word = std::uint64_t;
    using Event = std::array<Word, 6>;

    Word begin()
    {
        std::lock_guard guard(lock_);
        count_ = overflow_ = 0;
        active_.store(++serial_);
        return serial_;
    }

    Word active() const { return active_.load(std::memory_order_relaxed); }

    void add(Word token, Event event)
    {
        std::lock_guard guard(lock_);
        if (!token || token != active()) return;
        if (count_ < events_.size())
            events_[count_++] = event;
        else
            ++overflow_;
    }

    /* A sparse comparison in GPU completion order. A fresh baseline is
     * unknown, and the fingerprint itself never leaves the process. */
    void compare(Word token, Word frame, Word fingerprint, Word now)
    {
        Word change = 2;
        {
            std::lock_guard guard(lock_);
            if (!token || token != active()) return;
            if (known_) change = fingerprint != previous_;
            previous_ = fingerprint;
            known_ = true;
        }
        add(token, {3, now, frame, change});
    }

    template <class Export>
    void finish(Export exportEvents)
    {
        std::lock_guard guard(lock_);
        active_.store(0);
        exportEvents(std::span<const Event>(events_.data(), count_), overflow_);
    }

private:
    std::mutex lock_;
    std::atomic<Word> active_ {};
    Word serial_ {}, overflow_ {}, previous_ {};
    bool known_ {};
    std::size_t count_ {};
    std::array<Event, 32768> events_;
};

#if defined(UML_TRANSITION_TRACE)
inline constinit thread_local TransportTimeline transportTimeline;

inline TransitionTrace& transitionTrace()
{
    static auto* trace = new TransitionTrace;
    return *trace;
}
#endif

} // namespace uml::gpu
