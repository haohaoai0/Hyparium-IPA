// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <atomic>
#include <cstdint>

namespace uml::gpu {

/* The main thread selects one experiment and reads its report. Only the
 * transport thread changes the poll count. Keep the selection and count in
 * one word so that an arm crossing a mode change cannot enter a later run. */
class DeliveryTrial final {
    using Word = std::uint64_t;
    static constexpr Word countMask = 0xffff'ffff;

public:
    enum class Mode { direct, fence, refresh };

    struct Report {
        Mode mode {};
        Word arms {};
        Word ticks {};
        Word near60 {};
        double intervalSum {};

        [[nodiscard]] Word meanMicroseconds() const noexcept
        {
            return ticks ? static_cast<Word>(intervalSum * 1e6 / ticks + 0.5) : 0;
        }
    };

    Report select(Mode mode, unsigned grant) noexcept
    {
        if (grant != 60)
            mode = Mode::direct;
        if (++serial_ == 0)
            ++serial_;
        const Word next = mode == Mode::fence ? Word {serial_} << 32 : 0;
        auto result = current_;
        result.arms = polls_.exchange(next) & countMask;
        current_ = {.mode = mode};
        return result;
    }

    /* Only the timer for a held renderer fence. The backoff tail stays
     * unchanged even if the GPU stalls; no fence is answered early. */
    [[nodiscard]] std::intptr_t interval(std::intptr_t normal, bool held) noexcept
    {
        if (!held || normal < 2 || normal >= 1000)
            return normal;
        auto state = polls_.load(std::memory_order_relaxed);
        if (state && (state & countMask) != countMask &&
            polls_.compare_exchange_strong(state, state + 1, std::memory_order_relaxed)) {
            return normal / 2;
        }
        return normal;
    }

    /* On the main thread, before submitting a traced frame. */
    [[nodiscard]] Word arms() const noexcept { return polls_.load() & countMask; }
    [[nodiscard]] Word ticks() const noexcept { return current_.ticks; }
    [[nodiscard]] bool refresh() const noexcept { return current_.mode == Mode::refresh; }

    void tick(double interval) noexcept
    {
        if (!refresh() || !(interval > 0.0 && interval < 1.0))
            return;
        ++current_.ticks;
        current_.near60 += interval >= 0.015 && interval <= 0.018;
        current_.intervalSum += interval;
    }

private:
    std::atomic<Word> polls_ {};
    std::uint32_t serial_ {};
    Report current_;
};

#if defined(UML_DELIVERY_TRIAL) && UML_DELIVERY_TRIAL
inline constinit DeliveryTrial deliveryTrial;
#endif

} // namespace uml::gpu
