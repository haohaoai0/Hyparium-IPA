// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>

namespace uml::platform {

/* One immutable mode and separate counters per foreground interval. Never
 * recycle a slot: a concurrent lookup may finish after the final snapshot.
 * No locks or shared cache-line updates between carriers on the hot path. */
class SyncTrial final {
public:
    struct alignas(128) Counts {
        std::atomic<std::uint64_t> primary {}, secondary {}, slow {};
    };

    struct Block {
        bool paired {};
        std::array<Counts, 32> counts {};

        Counts& local() noexcept
        {
            static std::atomic<unsigned> next {};
            thread_local const auto index = next.fetch_add(1, std::memory_order_relaxed) % counts.size();
            return counts[index];
        }
    };

    [[nodiscard]] Block* current() const noexcept
    {
        return active_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool paired() const noexcept
    {
        auto* block = current();
        return block && block->paired;
    }

    unsigned start(bool paired, const std::atomic_bool& running) noexcept
    {
        std::lock_guard guard(lock_);
        if (current() || !running.load() || used_ == blocks_.size())
            return 0;
        auto& block = blocks_[used_++];
        block.paired = paired;
        active_.store(&block, std::memory_order_release);
        return used_;
    }

    void stop(const char* reason, unsigned serial = 0) noexcept
    {
        std::lock_guard guard(lock_);
        if (serial && serial != used_)
            return;
        auto* block = active_.exchange(nullptr, std::memory_order_acq_rel);
        if (!block)
            return;
        unsigned long long primary = 0, secondary = 0, slow = 0;
        for (const auto& c : block->counts) {
            primary += c.primary.load(std::memory_order_relaxed);
            secondary += c.secondary.load(std::memory_order_relaxed);
            slow += c.slow.load(std::memory_order_relaxed);
        }
        std::fprintf(stderr, "Transition hits=%s serial=%u primary=%llu secondary=%llu slow=%llu reason=%s\n",
            block->paired ? "syncPair" : "syncBase", used_, primary, secondary, slow, reason);
    }

private:
    std::mutex lock_;
    unsigned used_ {};
    std::array<Block, 32> blocks_ {};
    std::atomic<Block*> active_ {};
};

inline SyncTrial syncTrial;

} // namespace uml::platform
