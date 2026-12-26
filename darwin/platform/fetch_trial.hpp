// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace uml::platform {

/* Foreground experiment only. The selection is sampled on a translation
 * miss. Only a fetch begun under this selection can acknowledge it, even
 * after switching away and back while a carrier was reading guest code. */
class FetchTrial final {
  static constexpr std::uint64_t grouped_bit = 1;
  static constexpr std::uint64_t observed_bit = 2;
  std::atomic<std::uint64_t> state_{};

  /* Distribute carrier-local memory objects over separate cache lines. A
   * collision costs contention only. Snapshot totals are cumulative by mode,
   * and the two counters may be sampled on either side of an update. */
  struct alignas(128) Lane {
    std::atomic<std::uint64_t> calls{};
    std::atomic<std::uint64_t> words{};
  };
  static constexpr unsigned lane_bits = 6;
  std::array<std::array<Lane, 1U << lane_bits>, 2> lanes_{};

public:
  static constexpr unsigned width = 16;

  struct Totals {
    std::uint64_t calls{};
    std::uint64_t words{};
  };

  void select(bool grouped) noexcept {
    auto state = selection();
    while (!state_.compare_exchange_weak(
        state, ((state & ~(grouped_bit | observed_bit)) + 4U) |
                   (grouped ? grouped_bit : 0U),
        std::memory_order_relaxed)) {
    }
  }

  [[nodiscard]] std::uint64_t selection() const noexcept {
    return state_.load(std::memory_order_relaxed);
  }

  [[nodiscard]] static bool grouped(std::uint64_t state) noexcept {
    return (state & grouped_bit) != 0;
  }

  void record(std::uint64_t state, const void *owner, std::uint64_t calls,
              std::uint64_t words, bool observed) noexcept {
    const auto key = reinterpret_cast<std::uintptr_t>(owner);
    const auto lane = (key * 0x9e37'79b9'7f4a'7c15ULL) >> (64U - lane_bits);
    auto &slot = lanes_[grouped(state)][lane];
    slot.calls.fetch_add(calls, std::memory_order_relaxed);
    slot.words.fetch_add(words, std::memory_order_relaxed);
    if (observed && !(state & observed_bit))
      state_.compare_exchange_strong(state, state | observed_bit,
                                     std::memory_order_relaxed);
  }

  [[nodiscard]] unsigned confirmedWidth() const noexcept {
    const auto state = selection();
    if (!(state & observed_bit))
      return 0;
    return grouped(state) ? width : 1U;
  }

  [[nodiscard]] Totals snapshot(bool grouped) const noexcept {
    Totals totals{};
    for (const auto &slot : lanes_[grouped]) {
      totals.calls += slot.calls.load(std::memory_order_relaxed);
      totals.words += slot.words.load(std::memory_order_relaxed);
    }
    return totals;
  }
};

inline constinit FetchTrial fetchTrial;

} // namespace uml::platform
