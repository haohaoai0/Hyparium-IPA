// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <time.h>

namespace uml::gpu {

/* All commands stay on the regular path. The low bit selects preallocation.
 * In-flight observations carry the serial they observed at entry. No device
 * call, renderer callback or diagnostic output executes under this mutex. */
class GpuChainTrial final {
    using Word = unsigned long long;
    struct Totals {
        Word chains {}, one {}, two {}, three {}, many {}, grows {}, reserves {}, chainNs {};
        Word submit {}, submitNs {}, scanout {}, scanoutNs {}, flush {}, flushNs {}, other {}, otherNs {};
        Word blocked {}, retired {}, polls {}, waitNs {}, peakNs {}, ge1 {}, ge4 {};
    };

    std::atomic<Word> token_ {};
    std::mutex mutex_;
    Word serial_ {};
    Word started_ {};
    Totals totals_;

public:
    enum class Kind { submit, scanout, flush, other };

    [[nodiscard]] static Word now() noexcept
    {
        return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    }

    [[nodiscard]] Word token() const noexcept
    {
        return token_.load(std::memory_order_acquire);
    }

    [[nodiscard]] Word start(bool reserve, const std::atomic_bool& running) noexcept
    {
        std::lock_guard lock(mutex_);
        if (token() || !running.load(std::memory_order_acquire))
            return 0;
        serial_ += 2;
        if (!serial_)
            serial_ = 2;
        const Word active = serial_ | (reserve ? 1U : 0U);
        totals_ = {};
        started_ = now();
        token_.store(active, std::memory_order_release);
        return active;
    }

    void stop(const char* reason, Word expected = 0) noexcept
    {
        Totals t;
        Word active;
        {
            std::lock_guard lock(mutex_);
            active = token();
            if (!active || (expected && expected != active))
                return;
            token_.store(0, std::memory_order_release);
            t = totals_;
        }
        std::fprintf(stderr,
            "Transition hits=%s chains=%llu one=%llu two=%llu three=%llu many=%llu "
            "grows=%llu reserves=%llu chain_ns=%llu submit=%llu submit_ns=%llu "
            "scanout=%llu scanout_ns=%llu flush=%llu flush_ns=%llu other=%llu other_ns=%llu "
            "blocked=%llu retired=%llu polls=%llu wait_ns=%llu peak_ns=%llu ge1=%llu ge4=%llu reason=%s\n",
            (active & 1U) ? "gpuReserve" : "gpuMeasure",
            t.chains, t.one, t.two, t.three, t.many, t.grows, t.reserves, t.chainNs,
            t.submit, t.submitNs, t.scanout, t.scanoutNs, t.flush, t.flushNs, t.other, t.otherNs,
            t.blocked, t.retired, t.polls, t.waitNs, t.peakNs, t.ge1, t.ge4, reason);
    }

    void chain(Word active, Word size, Word grows, Word elapsed) noexcept
    {
        std::lock_guard lock(mutex_);
        if (active != token())
            return;
        auto& t = totals_;
        ++t.chains;
        t.one += size == 1;
        t.two += size == 2;
        t.three += size == 3;
        t.many += size > 3;
        t.grows += grows;
        t.reserves += active & 1U;
        t.chainNs += elapsed;
    }

    void blocked(Word active) noexcept
    {
        std::lock_guard lock(mutex_);
        if (active == token())
            ++totals_.blocked;
    }

    void command(Word active, Kind kind, Word elapsed) noexcept
    {
        std::lock_guard lock(mutex_);
        if (active != token())
            return;
        auto& t = totals_;
        switch (kind) {
        case Kind::submit: ++t.submit; t.submitNs += elapsed; break;
        case Kind::scanout: ++t.scanout; t.scanoutNs += elapsed; break;
        case Kind::flush: ++t.flush; t.flushNs += elapsed; break;
        case Kind::other: ++t.other; t.otherNs += elapsed; break;
        }
    }

    /* Count only successful, same-selection retirements. The published
     * sinceNs is the start of the hold. This is observation latency, which
     * includes host scheduling and polling, not hardware execution time. */
    void retired(Word active, Word since, Word polls, Word end) noexcept
    {
        std::lock_guard lock(mutex_);
        if (active != token() || since < started_ || since > end)
            return;
        auto& t = totals_;
        const Word elapsed = end - since;
        ++t.retired;
        t.polls += polls;
        t.waitNs += elapsed;
        if (t.peakNs < elapsed)
            t.peakNs = elapsed;
        t.ge1 += elapsed >= 1'000'000;
        t.ge4 += elapsed >= 4'000'000;
    }
};

inline constinit GpuChainTrial gpuChainTrial;

} // namespace uml::gpu
