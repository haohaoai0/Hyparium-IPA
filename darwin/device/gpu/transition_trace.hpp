// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <span>

namespace uml::gpu {

/* One producer per display. Presentation callbacks can arrive late or out
 * of order. A burst starts with a direct frame after any long arrival gap. */
class FrameCadence final {
    using Word = std::uint64_t;
    Word previous_ {}, arrival_ {};
    std::atomic<Word> shown_ {};

public:
    bool limit(Word frame, Word arrival)
    {
        const bool busy = frame > previous_ && arrival_ && arrival > arrival_ &&
            arrival - arrival_ < 29'000'000 && shown_.load(std::memory_order_relaxed) < previous_;
        previous_ = frame;
        arrival_ = arrival;
        return busy;
    }

    void presented(Word frame)
    {
        Word last = shown_.load(std::memory_order_relaxed);
        while (last < frame && !shown_.compare_exchange_weak(last, frame, std::memory_order_relaxed)) {}
    }
};

/* A paced frame can itself delay its presentation callback. Always submit
 * the next frame directly, but keep tracking its arrival and callback. */
class OneShotCadence final {
    using Word = std::uint64_t;
    FrameCadence cadence_;
    bool limited_ {};

public:
    bool limit(Word frame, Word arrival, bool allowed = true)
    {
        const bool busy = cadence_.limit(frame, arrival);
        limited_ = allowed && busy && !limited_;
        return limited_;
    }

    void presented(Word frame) { cadence_.presented(frame); }
};

/* Presentation sees no guest input events. Use a dense, uninterrupted
 * stream as a proxy: two seconds of activity and at least 96 preceding
 * submissions in the last two seconds. A long animation can also qualify. */
class SustainedCadence final {
    using Word = std::uint64_t;
    static constexpr Word window = 2'000'000'000;
    static constexpr Word pause = 200'000'000;
    OneShotCadence cadence_;
    std::array<Word, 96> arrivals_ {};
    Word first_ {}, last_ {}, previous_ {}, samples_ {};
    unsigned request_ {};

public:
    bool limit(Word frame, Word arrival, unsigned request)
    {
        if (!request || !arrival || frame <= previous_ || arrival <= last_) {
            last_ = previous_ = 0;
            return cadence_.limit(frame, 0, false);
        }
        if (request != request_ || !last_ || arrival - last_ >= pause) {
            request_ = request;
            first_ = arrival;
            samples_ = 0;
        }
        auto& oldest = arrivals_[samples_ % arrivals_.size()];
        const bool dense = samples_ >= arrivals_.size() &&
            arrival - first_ >= window && arrival - oldest <= window;
        oldest = last_ = arrival;
        previous_ = frame;
        ++samples_;
        return cadence_.limit(frame, arrival, dense);
    }

    void presented(Word frame) { cadence_.presented(frame); }
};

/* A short diagnostic window. Never retain images, thread names or addresses.
 * Callbacks may arrive after a new measurement has begun. */
class TransitionTrace final {
public:
    using Word = std::uint64_t;
    using Event = std::array<Word, 6>;

    void setMinimumDuration(bool requested, unsigned rate)
    {
        mode_.store(requested && rate == 60 ? 1 : 0);
    }

    void setAdaptive(unsigned rate)
    {
#if defined(UML_SUSTAINED_CADENCE) && UML_SUSTAINED_CADENCE
        // Distinguish requests even if direct mode drew no intervening frame.
        // Keep the low two bits equal to 2 across unsigned wraparound.
        static std::atomic<unsigned> next {2};
        mode_.store(rate == 60 ? next.fetch_add(4, std::memory_order_relaxed) : 0);
#else
        mode_.store(rate == 60 ? 2 : 0);
#endif
    }

    unsigned adaptiveRequest() const
    {
        const unsigned mode = mode_.load(std::memory_order_relaxed);
        return mode >= 2 ? mode : 0;
    }

    bool adaptive() const
    {
#if defined(UML_SUSTAINED_CADENCE) && UML_SUSTAINED_CADENCE
        return adaptiveRequest() != 0;
#else
        return mode_.load(std::memory_order_relaxed) == 2;
#endif
    }

    bool spaced(bool fallback) const
    {
        return !fallback && mode_.load(std::memory_order_relaxed) == 1;
    }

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
    void compare(Word token, Word frame, Word fingerprint, Word now,
        Word arms = 0, Word ticks = 0)
    {
        Word change = 2;
        {
            std::lock_guard guard(lock_);
            if (!token || token != active()) return;
            if (known_) change = fingerprint != previous_;
            previous_ = fingerprint;
            known_ = true;
        }
        add(token, {3, now, frame, change, arms, ticks});
    }

    template <class Export>
    void finish(Export exportEvents)
    {
        std::lock_guard guard(lock_);
        active_.store(0);
        exportEvents(std::span<const Event>(events_.data(), count_), overflow_);
    }

private:
    std::atomic<unsigned> mode_ {};
    std::mutex lock_;
    std::atomic<Word> active_ {};
    Word serial_ {}, overflow_ {}, previous_ {};
    bool known_ {};
    std::size_t count_ {};
    std::array<Event, 32768> events_;
};

#if defined(UML_TRANSITION_TRACE) || (defined(UML_TRANSPORT_TRIAL) && UML_TRANSPORT_TRIAL)
inline TransitionTrace& transitionTrace()
{
    static auto* trace = new TransitionTrace;
    return *trace;
}
#endif

} // namespace uml::gpu
