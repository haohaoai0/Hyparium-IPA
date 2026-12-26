// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "gpu/transition_trace.hpp"
#include "runtime/kernel_threads.hpp"
#if defined(UML_BATCH_TIMES)
#include "platform/compile_activity.hpp"
#endif
#include "runtime/vcpu_carrier_name.hpp"

#if defined(UML_JIT_FETCH_TRIAL)
#include "platform/fetch_trial.hpp"
#endif
#if defined(UML_JIT_UNIT_TRIAL)
#include "platform/unit_trial.hpp"
#endif

#import <Foundation/Foundation.h>

#include <cstring>
#include <string_view>
#include <time.h>
#include <unistd.h>

namespace kernarium {

class TransitionObserver final {
    using Word = uml::gpu::TransitionTrace::Word;

    static void sample(Word token)
    {
        auto& trace = uml::gpu::transitionTrace();
        auto now = [] { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); };
        const auto start = now();
        const auto cpu = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
        for (unsigned tick = 0; tick < 1800 && trace.active() == token; ++tick) {
            const auto before = now();
            if (before - start > 3'600'000'000ULL) break;
            uml::runtime::KernelThreadSnapshot snapshot;
            uml::runtime::snapshot_kernel_threads(snapshot);
            for (std::size_t i = 0; i < snapshot.thread_count; ++i) {
                thread_extended_info_data_t info {};
                mach_msg_type_number_t count = THREAD_EXTENDED_INFO_COUNT;
                if (thread_info(snapshot.threads[i], THREAD_EXTENDED_INFO,
                        reinterpret_cast<thread_info_t>(&info), &count) != KERN_SUCCESS)
                    continue;
                const int index = uml::runtime::vcpu_carrier_index(
                    {info.pth_name, strnlen(info.pth_name, sizeof(info.pth_name))});
                if (index < 0 || index >= 16) continue;
#if defined(UML_BATCH_TIMES)
                auto& slot = uml::platform::compileActivity.carriers[index];
                slot.port.store(snapshot.threads[i], std::memory_order_relaxed);
                const auto units = slot.units.load(std::memory_order_acquire);
                trace.add(token, {6, now(), static_cast<Word>(index),
                    slot.cpu.load(std::memory_order_relaxed), units,
                    slot.repeats.load(std::memory_order_relaxed)});
#endif
                trace.add(token, {4, now(), static_cast<Word>(index),
                    info.pth_user_time + info.pth_system_time,
                    static_cast<Word>(info.pth_run_state), snapshot.waits[i]});
            }
            trace.add(token, {5, before, now(), clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - cpu});
            usleep(1900);
        }
#if defined(UML_BATCH_TIMES)
        uml::platform::compileActivity.token.compare_exchange_strong(token, 0);
#endif
    }

public:
    TransitionObserver()
    {
        if (!std::getenv("VMTEST_LOCAL_PROBE28")) return;
        observer_ = [NSNotificationCenter.defaultCenter
            addObserverForName:@"HostTransitionCapture" object:nil queue:nil
            usingBlock:^(NSNotification* note) {
                auto& trace = uml::gpu::transitionTrace();
#if defined(UML_JIT_FETCH_TRIAL)
                if ([note.object isKindOfClass:NSMutableDictionary.class]) {
                    NSMutableDictionary* message = note.object;
                    auto& fetch = uml::platform::fetchTrial;
                    if ([message[@"op"] isEqual:@"fetchStatus"]) {
                        const unsigned width = fetch.confirmedWidth();
                        const auto counts = fetch.snapshot(width == 16);
                        message[@"result"] = [NSString stringWithFormat:@"%@ %@ %@",
                            @(width), @(counts.calls), @(counts.words)];
                        return;
                    }
                    if ([message[@"op"] isEqual:@"fetchOne"] ||
                        [message[@"op"] isEqual:@"fetchGroup"]) {
                        const bool grouped = [message[@"op"] isEqual:@"fetchGroup"];
                        fetch.select(grouped);
                        message[@"result"] = grouped ? @"16" : @"1";
                        return;
                    }
                }
#endif
#if defined(UML_JIT_UNIT_TRIAL)
                if ([note.object isKindOfClass:NSMutableDictionary.class]) {
                    NSMutableDictionary* message = note.object;
                    auto& trial = uml::platform::unitTrial;
                    if ([message[@"op"] isEqual:@"unitStatus"]) {
                        message[@"result"] = @(trial.confirmedLimit());
                    } else if ([message[@"op"] isEqual:@"unitThree"] ||
                               [message[@"op"] isEqual:@"unitSix"]) {
                        const bool compact = [message[@"op"] isEqual:@"unitThree"];
                        trial.select(compact);
                        message[@"result"] = @(compact ? 3 : 6);
                    }
                    return;
                }
#endif
                if ([note.object isKindOfClass:NSMutableData.class]) {
                    NSMutableData* result = note.object;
#if defined(UML_BATCH_TIMES)
                    uml::platform::compileActivity.token.store(0);
#endif
                    trace.finish([&](auto events, Word overflow) {
                        [result appendBytes:&overflow length:sizeof(overflow)];
                        [result appendBytes:events.data() length:events.size_bytes()];
                    });
                } else if ([note.object isEqual:@"schedule"]) {
                    Word token = trace.begin();
#if defined(UML_BATCH_TIMES)
                    uml::platform::compileActivity.token.store(token);
#endif
                    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
                        sample(token);
                    });
                } else if ([note.object isEqual:@"frames"]) {
                    trace.begin();
                }
            }];
    }

    ~TransitionObserver()
    {
        if (observer_) [NSNotificationCenter.defaultCenter removeObserver:observer_];
        uml::gpu::transitionTrace().finish([](auto, Word) {});
    }

private:
    id observer_ = nil;
};

} // namespace kernarium
