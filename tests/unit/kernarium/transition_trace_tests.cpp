// SPDX-License-Identifier: GPL-2.0-or-later

#include "require.hpp"
#include "compile_activity.hpp"
#include "transition_trace.hpp"

#include <memory>

int main()
{
    using uml::testing::require;
    uml::platform::CompileActivity::History history;
    const std::array<std::uint32_t, 2> words {1, 2}, changed {1, 3};
    require(!history.seen(1, 5, words) && history.seen(1, 5, words), "same compile input");
    require(!history.seen(1, 6, words) && !history.seen(1, 5, changed), "independent inputs");
    require(!history.seen(2, 5, changed), "fresh window");
    auto& activity = uml::platform::compileActivity;
    auto& slot = activity.carriers[1];
    slot.port.store(pthread_mach_thread_np(pthread_self()));
    { uml::platform::CompileSample disabled(5, words); }
    require(slot.units.load() == 0, "off by default");
    activity.token.store(1);
    { uml::platform::CompileSample firstCompile(5, words); }
    { uml::platform::CompileSample secondCompile(5, words); }
    require(slot.units.load() == 2 && slot.repeats.load() == 1, "compile counters");
    activity.token.store(0);
    auto trace = std::make_unique<uml::gpu::TransitionTrace>();
    require(!trace->active(), "disabled by default");
    require(!trace->spaced(false), "direct by default");
    trace->setMinimumDuration(true, 120);
    require(!trace->spaced(false), "preserve display link");
    trace->setMinimumDuration(true, 60);
    require(trace->spaced(false) && !trace->spaced(true), "only native frames");
    trace->setMinimumDuration(false, 60);
    require(!trace->spaced(false), "back to direct");
    const auto first = trace->begin();
    trace->compare(first, 1, 123, 20);
    trace->compare(first, 2, 123, 40);
    trace->compare(first, 3, 456, 60);
    trace->finish([](auto events, auto lost) {
        require(events.size() == 3 && !lost, "frame count");
        require(events[0][3] == 2 && !events[1][3] && events[2][3] == 1, "change flags");
    });
    require(!trace->active(), "window closed");
    const auto next = trace->begin();
    trace->compare(first, 4, 789, 80);
    trace->add(first, {1});
    trace->compare(next, 5, 456, 100);
    for (int i = 0; i < 32768; ++i)
        trace->add(next, {4});
    trace->finish([](auto events, auto lost) {
        require(events.size() == 32768 && lost == 1, "bounded storage");
        require(events[0][2] == 5 && !events[0][3], "late callback ignored");
    });
}
