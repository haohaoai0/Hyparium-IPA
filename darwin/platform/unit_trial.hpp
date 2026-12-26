// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <atomic>

namespace uml::platform {

/* Foreground test builds only. One decision at the third conditional of an
 * untracked scan. Acknowledge the first such scan after each selection.
 * Existing translations remain valid and can outlive a selection. */
class UnitTrial final {
    static constexpr unsigned shortened = 1;
    static constexpr unsigned observed = 2;
    std::atomic<unsigned> state_ {0};

public:
    void select(bool compact) noexcept
    {
        state_.store(compact ? shortened : 0, std::memory_order_relaxed);
    }

    bool stopAtThird() noexcept
    {
        auto state = state_.load(std::memory_order_relaxed);
        const bool compact = state & shortened;
        if (!(state & observed))
            state_.compare_exchange_strong(state, state | observed, std::memory_order_relaxed);
        return compact;
    }

    unsigned confirmedLimit() const noexcept
    {
        auto state = state_.load(std::memory_order_relaxed);
        if (!(state & observed)) return 0;
        return state & shortened ? 3 : 6;
    }
};

inline UnitTrial unitTrial;
} // namespace uml::platform
