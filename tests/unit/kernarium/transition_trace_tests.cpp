// SPDX-License-Identifier: GPL-2.0-or-later

#include "require.hpp"
#include "compile_activity.hpp"
#include "delivery_trial.hpp"
#include "transition_trace.hpp"
#include "transport_trial.hpp"

#include <chrono>
#include <memory>
#include <semaphore>
#include <thread>

namespace {

void testTransportTrial()
{
    using namespace std::chrono_literals;
    using uml::testing::require;
    uml::gpu::TransportTrial trial;
    std::atomic_bool running {true};
    require(!trial.start(running), "no worker registered");
    for (const auto qos : {QOS_CLASS_USER_INITIATED, QOS_CLASS_USER_INTERACTIVE}) {
        std::binary_semaphore ready(0), finish(0);
        std::thread worker([&] {
            require(!pthread_set_qos_class_self_np(qos, 0), "set test worker QoS");
            trial.connect();
            ready.release();
            require(finish.try_acquire_for(5s), "worker exit deadline");
            trial.disconnect();
        });
        require(ready.try_acquire_for(5s), "worker registration deadline");
        running.store(false);
        require(!trial.start(running), "shutdown vetoes new requests");
        running.store(true);
        const auto first = trial.start(running);
        if (qos == QOS_CLASS_USER_INTERACTIVE) {
            require(!first, "skip an interactive worker");
        } else {
            require(first && !trial.start(running), "one live request");
            for (const bool flush : {false, true}) {
                const auto sample = trial.snapshot(flush);
                trial.completed(flush, sample);
                require(sample && trial.snapshot(flush) == sample + 1, "count both command kinds");
            }
            const auto stale = trial.snapshot(false);
            trial.stop("direct");
            require(!trial.snapshot(false) && !trial.snapshot(true), "stop invalidates both counters");
            const auto second = trial.start(running);
            require(second && second != first, "fresh serial");
            trial.stop("timeout", first);
            trial.completed(false, stale);
            require(trial.snapshot(false) == (std::uint64_t {second} << 32), "reject stale timer and command");
            trial.stop("timeout", second);
            require(!trial.snapshot(false) && trial.start(running), "timeout then restart");
            trial.stop("inactive");
            require(!trial.snapshot(true) && trial.start(running), "deactivate then restart");
        }
        finish.release();
        worker.join();
        require(!trial.snapshot(true) && !trial.start(running), "disconnect cancels and unregisters");
    }
}

void testTransportTimeline()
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

void testDeliveryTrial()
{
    using uml::gpu::DeliveryTrial;
    using uml::testing::require;
    using Mode = DeliveryTrial::Mode;
    DeliveryTrial trial;
    require(!trial.refresh() && trial.interval(100, true) == 100, "direct by default");
    trial.select(Mode::fence, 120);
    require(trial.interval(100, true) == 100, "preserve high-rate poll");
    trial.select(Mode::refresh, 120);
    require(!trial.refresh(), "preserve high-rate display link");

    trial.select(Mode::fence, 60);
    require(trial.interval(100, false) == 100, "no renderer-only polling change");
    for (int delay : {100, 200, 400, 800})
        require(trial.interval(delay, true) == delay / 2, "shorter initial waits");
    require(trial.interval(1000, true) == 1000, "keep the backoff tail");
    trial.tick(1.0 / 60.0);
    require(!trial.refresh() && trial.arms() == 4 && !trial.ticks(), "poll trial only");
    const auto fence = trial.select(Mode::refresh, 60);
    require(fence.mode == Mode::fence && fence.arms == 4 && !fence.meanMicroseconds(),
        "report the previous trial");
    require(trial.refresh() && trial.interval(100, true) == 100 && !trial.arms(),
        "no overlap between trials");

    trial.tick(0);
    trial.tick(-1);
    trial.tick(1.0 / 60.0);
    trial.tick(1.0 / 120.0);
    const auto refresh = trial.select(Mode::direct, 60);
    require(refresh.mode == Mode::refresh && refresh.ticks == 2 && refresh.near60 == 1 &&
            refresh.meanMicroseconds() == 12500 && refresh.arms == 0,
        "positive intervals only, distinguish the actual refresh");
    require(!trial.refresh() && !trial.ticks() && !trial.arms(), "reset on return to direct");
    trial.select(Mode::fence, 60);
    require(trial.interval(200, true) == 100, "second poll trial");
    require(trial.select(Mode::fence, 60).arms == 1 && !trial.arms(), "fresh counters on reselection");
}

void testSustainedCadence()
{
    using uml::gpu::SustainedCadence;
    using uml::testing::require;
    constexpr std::uint64_t ms = 1'000'000;
    SustainedCadence stream;
    for (unsigned i = 0; i < 125; ++i)
        require(!stream.limit(i + 1, 1 + i * 16 * ms, 2), "direct for first two seconds");
    require(stream.limit(126, 1 + 2000 * ms, 2), "stable stream");
    require(!stream.limit(127, 1 + 2016 * ms, 2), "single paced frame");
    require(stream.limit(128, 1 + 2032 * ms, 2), "stream remains eligible");
    require(!stream.limit(129, 1 + 2048 * ms, 2), "direct after pacing");
    stream.presented(129);
    stream.presented(128);
    require(!stream.limit(130, 1 + 2064 * ms, 2), "late callback cannot undo presentation");
    require(stream.limit(131, 1 + 2080 * ms, 2), "pending again");
    require(!stream.limit(132, 1 + 2280 * ms, 2) && !stream.limit(133, 1 + 2296 * ms, 2),
        "a 200 ms pause restarts warmup");

    for (unsigned count : {95u, 96u}) {
        SustainedCadence boundary;
        for (unsigned i = 0; i <= count; ++i)
            require(boundary.limit(i + 1, 1 + i * 2000 * ms / count, 2) == (i == 96),
                "minimum number of preceding submissions");
    }
    SustainedCadence sparse;
    for (unsigned i = 0; i < 200; ++i)
        require(!sparse.limit(i + 1, 1 + i * 25 * ms, 2), "sparse motion stays direct");

    enum Reset { selection, fallback, stale, redraw };
    for (Reset reset : {selection, fallback, stale, redraw}) {
        SustainedCadence interrupted;
        for (unsigned i = 0; i < 125; ++i)
            require(!interrupted.limit(i + 1, 1 + i * 16 * ms, 2), "warmup");
        const unsigned request = reset == selection ? 6 : 2;
        const auto arrival = reset == fallback ? 0 : 1 + (reset == stale ? 1984 : 2000) * ms;
        require(!interrupted.limit(reset == redraw ? 125 : 126, arrival, request), "interrupted stream");
        for (unsigned i = 1; i <= 90; ++i)
            require(!interrupted.limit(126 + i, 1 + (2000 + i * 16) * ms, request),
                "short motion cannot inherit eligibility");
    }
}

} // namespace

int main()
{
    using uml::testing::require;
    testTransportTrial();
    testTransportTimeline();
    testDeliveryTrial();
    testSustainedCadence();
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
    trace->setAdaptive(120);
    require(!trace->adaptive(), "grant gate");
    trace->setAdaptive(60);
    require(trace->adaptive() && !trace->spaced(false), "adaptive only");
#if defined(UML_SUSTAINED_CADENCE) && UML_SUSTAINED_CADENCE
    const auto request = trace->adaptiveRequest();
    require(request && trace->adaptiveRequest() == request, "stable policy between selections");
    trace->setMinimumDuration(false, 60);
    require(!trace->adaptiveRequest(), "direct ends the previous stream");
    trace->setAdaptive(60);
    require(trace->adaptiveRequest() && trace->adaptiveRequest() != request, "fresh adaptive request");
#endif
    uml::gpu::FrameCadence cadence;
    require(!cadence.limit(1, 1), "initial frame");
    require(cadence.limit(2, 16'000'001), "prior frame outstanding");
    cadence.presented(2);
    cadence.presented(1);
    require(!cadence.limit(3, 32'000'001), "prior frame presented");
    require(!cadence.limit(4, 61'000'001), "reset after a gap");
    require(!cadence.limit(4, 61'000'001), "redraw");
    require(!cadence.limit(5, 0) && !cadence.limit(6, 72'000'001), "fallback resets burst");
    uml::gpu::FrameCadence original;
    uml::gpu::OneShotCadence single;
    for (std::uint64_t frame = 1; frame <= 32; ++frame) {
        const auto arrival = frame * 16'000'000;
        require(original.limit(frame, arrival) == (frame > 1), "original adaptive burst");
        require(single.limit(frame, arrival) == (frame % 2 == 0), "no consecutive pacing");
    }
    require(!single.limit(33, 528'000'000), "direct after pacing");
    single.presented(33);
    single.presented(32);
    require(!single.limit(34, 544'000'000), "direct frame callback counted");
    require(single.limit(35, 560'000'000), "outstanding again");
    require(!single.limit(36, 589'000'000), "gap after pacing");
    require(single.limit(37, 605'000'000), "new burst after gap");
    require(!single.limit(38, 0) && !single.limit(39, 621'000'000), "direct after fallback");
    trace->setMinimumDuration(false, 60);
    require(!trace->adaptive(), "restore direct");
    const auto first = trace->begin();
    trace->compare(first, 1, 123, 20);
    trace->compare(first, 2, 123, 40, 7, 0);
    trace->compare(first, 3, 456, 60, 0, 8);
    trace->finish([](auto events, auto lost) {
        require(events.size() == 3 && !lost, "frame count");
        require(!events[0][4] && !events[0][5] && events[1][4] == 7 && !events[1][5] &&
                !events[2][4] && events[2][5] == 8,
            "per-submission counters at completion");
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
