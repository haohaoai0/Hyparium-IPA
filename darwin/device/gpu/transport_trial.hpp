// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <mach/mach.h>
#include <pthread.h>
#include <pthread/qos.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>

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

/* Service connection registration and withdrawal run on the transport
 * thread, inside its lifetime. No caller may retain its pthread_t. Timed
 * withdrawal uses the original serial even when a newer trial has begun. */
class TransportTrial final {
    using Word = std::uint64_t;
    static constexpr Word countMask = 0xffff'ffff;
    std::mutex lock_;
    pthread_t worker_ {};
    pthread_override_t override_ {};
    unsigned serial_ {};
    int before_ {}, start_ {};
    bool failed_ {};
    std::atomic<Word> submits_ {}, flushes_ {};

    [[nodiscard]] int priority() const noexcept
    {
        thread_extended_info_data_t info {};
        mach_msg_type_number_t count = THREAD_EXTENDED_INFO_COUNT;
        if (thread_info(pthread_mach_thread_np(worker_), THREAD_EXTENDED_INFO,
                reinterpret_cast<thread_info_t>(&info), &count) != KERN_SUCCESS)
            return -1;
        return info.pth_priority;
    }

    void endLocked(const char* reason) noexcept
    {
        if (!override_)
            return;
        const auto submits = submits_.exchange(0) & countMask;
        const auto flushes = flushes_.exchange(0) & countMask;
        const int last = priority();
        const int ended = pthread_override_qos_class_end_np(override_);
        override_ = nullptr;
        failed_ = ended != 0;
        std::fprintf(stderr, "Transport priority before=%d start=%d last=%d after=%d\n",
            before_, start_, last, priority());
        std::fprintf(stderr, "Transition hits=transport submits=%llu flushes=%llu ended=%d reason=%s\n",
            static_cast<unsigned long long>(submits), static_cast<unsigned long long>(flushes),
            ended, reason);
    }

public:
    void connect() noexcept
    {
        std::lock_guard guard(lock_);
        if (worker_)
            return;
        worker_ = pthread_self();
        qos_class_t base = QOS_CLASS_UNSPECIFIED;
        int relative = 0;
        const int query = pthread_get_qos_class_np(worker_, &base, &relative);
        std::fprintf(stderr, "Transport ready base=%u relative=%d query=%d\n",
            static_cast<unsigned>(base), relative, query);
    }

    void disconnect() noexcept
    {
        std::lock_guard guard(lock_);
        if (worker_ != pthread_self())
            return;
        endLocked("disconnect");
        worker_ = nullptr;
    }

    [[nodiscard]] unsigned start(const std::atomic_bool& running) noexcept
    {
        std::lock_guard guard(lock_);
        if (!running.load(std::memory_order_acquire) || !worker_ || override_ || failed_)
            return 0;
        qos_class_t base = QOS_CLASS_UNSPECIFIED;
        if (pthread_get_qos_class_np(worker_, &base, nullptr) != 0 || base == QOS_CLASS_USER_INTERACTIVE)
            return 0;
        before_ = priority();
        override_ = pthread_override_qos_class_start_np(worker_, QOS_CLASS_USER_INTERACTIVE, 0);
        if (!override_)
            return 0;
        start_ = priority();
        if (++serial_ == 0)
            ++serial_;
        submits_.store(Word {serial_} << 32);
        flushes_.store(Word {serial_} << 32);
        return serial_;
    }

    void stop(const char* reason, unsigned serial = 0) noexcept
    {
        std::lock_guard guard(lock_);
        if (!serial || serial == serial_)
            endLocked(reason);
    }

    /* The sole writer while running is the transport. A concurrent stop or
     * restart makes the old command's compare-and-exchange fail. */
    [[nodiscard]] Word snapshot(bool flush) const noexcept
    {
        return (flush ? flushes_ : submits_).load(std::memory_order_relaxed);
    }

    void completed(bool flush, Word sample) noexcept
    {
        if (sample && (sample & countMask) != countMask)
            (flush ? flushes_ : submits_).compare_exchange_strong(
                sample, sample + 1, std::memory_order_relaxed);
    }
};

#if defined(UML_TRANSPORT_TRIAL) && UML_TRANSPORT_TRIAL
inline constinit thread_local TransportTimeline transportTimeline;
inline constinit TransportTrial transportTrial;
#endif

} // namespace uml::gpu
