// SPDX-License-Identifier: GPL-2.0-or-later

#include "require.hpp"
#include "transition_trace.hpp"

#include <memory>

static void testTransportTimeline()
{
    using uml::testing::require;
    uml::gpu::TransportTimeline timeline;
    using Event = uml::gpu::TransitionTrace::Event;
    timeline.begin(1, false, false, 0);
    timeline.submitted(7);
    timeline.submitted(12);
    timeline.begin(1, true, true, 33);
    timeline.begin(1, true, true, 45);
    require(!timeline.arrival(1, 3)[0], "blocked flush not presented");
    timeline.begin(1, true, false, 50);
    require(timeline.arrival(1, 3) == Event {7, 33, 3, 17, 2, 19}, "first retry and total submit wall time");
    require(!timeline.arrival(2, 3)[0] && !timeline.arrival(0, 3)[0], "no stale windows");
    timeline.begin(1, true, true, 55);
    timeline.begin(1, false, false, 0);
    timeline.begin(1, true, false, 60);
    require(timeline.arrival(1, 4) == Event {7, 60, 4, 0, 2, 19}, "intervening control cancels retry");
    timeline.begin(1, true, true, 61);
    timeline.begin(2, true, false, 80);
    require(timeline.arrival(2, 5) == Event {7, 80, 5, 0, 0, 0}, "new capture clears retries and counts");
    auto trace = std::make_unique<uml::gpu::TransitionTrace>();
    const auto token = trace->begin();
    for (unsigned frame = 1; frame <= 60 * 30; ++frame) {
        timeline.begin(token, true, false, frame);
        trace->add(token, timeline.arrival(token, frame));
        for (const unsigned kind : {1, 2, 3})
            trace->add(token, {kind, frame, frame});
    }
    trace->finish([](auto events, auto lost) {
        require(events.size() == 7200 && !lost, "thirty seconds at sixty complete frames per second");
    });
}

int main()
{
    testTransportTimeline();
    using uml::testing::require;
    auto trace = std::make_unique<uml::gpu::TransitionTrace>();
    require(!trace->active(), "disabled by default");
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
