// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <pthread.h>
#include <span>
#include <time.h>

namespace uml::platform {

/* Per-carrier counters for short diagnostic windows. Only the compiling
 * thread touches the direct-mapped history. Nothing exports code or keys. */
struct CompileActivity {
    using Word = std::uint64_t;
    struct alignas(64) Counters {
        std::atomic<unsigned> port {0};
        std::atomic<Word> cpu {0}, units {0}, repeats {0};
    };
    std::array<Counters, 16> carriers {};
    std::atomic<Word> token {0};

    struct History {
        std::array<Word, 2048> entries {};
        Word epoch {};
        bool seen(Word capture, Word key, std::span<const std::uint32_t> words)
        {
            if (capture != epoch) {
                entries.fill(0);
                epoch = capture;
            }
            Word tag = key ^ (key >> 27);
            for (auto word : words)
                tag = (tag ^ word) * 1099511628211ULL;
            tag = (tag ^ (tag >> 32)) | 1;
            auto& prior = entries[(tag >> 1) % entries.size()];
            const bool hit = prior == tag;
            prior = tag;
            return hit;
        }
    };
};

inline CompileActivity compileActivity;

class CompileSample final {
    using Word = CompileActivity::Word;
    CompileActivity::Counters* slot_ {};
    Word epoch_, start_ {};
    bool repeat_ {};

public:
    CompileSample(Word key, std::span<const std::uint32_t> words)
        : epoch_(compileActivity.token.load(std::memory_order_relaxed))
    {
        if (!epoch_) return;
        const auto port = pthread_mach_thread_np(pthread_self());
        for (auto& c : compileActivity.carriers) {
            if (port == 0 || c.port.load(std::memory_order_relaxed) != port) continue;
            static thread_local CompileActivity::History recent;
            slot_ = &c;
            repeat_ = recent.seen(epoch_, key, words);
            start_ = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
            break;
        }
    }

    ~CompileSample()
    {
        if (!slot_ || epoch_ != compileActivity.token.load(std::memory_order_relaxed)) return;
        auto elapsed = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - start_;
        slot_->cpu.fetch_add(elapsed, std::memory_order_relaxed);
        if (repeat_) slot_->repeats.fetch_add(1, std::memory_order_relaxed);
        slot_->units.fetch_add(1, std::memory_order_release);
    }

    CompileSample(const CompileSample&) = delete;
    CompileSample& operator=(const CompileSample&) = delete;
};

} // namespace uml::platform
