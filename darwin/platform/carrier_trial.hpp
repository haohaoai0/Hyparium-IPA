// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <mach/mach.h>
#include <pthread.h>
#include <pthread/qos.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string_view>
#include <utility>

namespace uml::platform {

/* One override, only for carrier zero, independent of background audio.
 * The runtime opens the gate before a boot and closes it while the carriers
 * are alive. The guest-end hook must never wait on logging or the UI. */
class CarrierTrial final {
    struct Sample {
        int priority = -1;
        std::uint64_t cpu {};
    };
    using Samples = std::array<Sample, 8>;

public:
    struct Result {
        unsigned serial {}, base {}, peers {};
        int relative {}, query = -1, before = -1, start = -1, last = -1, after = -1, ended = -1;
        std::uint64_t cpu {}, peerCpu {};
        std::array<std::array<int, 7>, 4> priorities {};
    };

    ~CarrierTrial() { close(); }

    template <typename StopPending>
    void open(StopPending&& pending) noexcept
    {
        std::lock_guard guard(lock_);
        open_ = !pending();
    }

    void close() noexcept
    {
        std::lock_guard guard(lock_);
        open_ = false;
        release();
    }

    [[nodiscard]] Result start(const std::atomic_bool& running) noexcept
    {
        std::lock_guard guard(lock_);
        if (!open_ || failed_ || override_ || !running.load(std::memory_order_acquire))
            return {};
        result_ = {};
        if (collect()) {
            auto thread = pthread_from_mach_thread_np(ports_[0]);
            qos_class_t base = QOS_CLASS_UNSPECIFIED;
            if (thread)
                result_.query = pthread_get_qos_class_np(thread, &base, &result_.relative);
            result_.base = static_cast<unsigned>(base);
            result_.before = baseline_[0].priority;
            if (!result_.query && base != QOS_CLASS_USER_INTERACTIVE && base != QOS_CLASS_USER_INITIATED)
                override_ = pthread_override_qos_class_start_np(thread, QOS_CLASS_USER_INITIATED, 0);
        }
        if (!override_) {
            release();
            return result_;
        }
        result_.start = sample(1);
        if (++serial_ == 0)
            ++serial_;
        result_.serial = serial_;
        return result_;
    }

    /* A delayed callback for a previous selection cannot end a new one. */
    [[nodiscard]] Result stop(unsigned serial = 0) noexcept
    {
        std::lock_guard guard(lock_);
        if (!override_ || (serial && serial != serial_))
            return {};
        result_.last = sample(2);
        endOverride();
        result_.after = sample(3);
        release();
        return result_;
    }

private:
    static bool read(thread_act_t port, thread_extended_info_data_t& info) noexcept
    {
        mach_msg_type_number_t count = THREAD_EXTENDED_INFO_COUNT;
        return thread_info(port, THREAD_EXTENDED_INFO, reinterpret_cast<thread_info_t>(&info),
                   &count) == KERN_SUCCESS && count == THREAD_EXTENDED_INFO_COUNT;
    }

    /* Retain the eight send rights only for this selection. A partial,
     * duplicate or larger carrier set cannot establish the control group. */
    bool collect() noexcept
    {
        thread_act_array_t threads = nullptr;
        mach_msg_type_number_t count = 0;
        if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS)
            return false;
        constexpr std::string_view prefix = "uml-vcpu-";
        constexpr std::string_view suffix = "-carrier";
        unsigned found = 0;
        bool valid = true;
        for (mach_msg_type_number_t i = 0; i < count; ++i) {
            thread_extended_info_data_t info {};
            if (read(threads[i], info)) {
                std::string_view name(info.pth_name, strnlen(info.pth_name, sizeof(info.pth_name)));
                if (name.starts_with(prefix) && name.ends_with(suffix)) {
                    name.remove_prefix(prefix.size());
                    const unsigned index = static_cast<unsigned>(name.front() - '0');
                    if (name.size() != 1 + suffix.size() || index >= ports_.size() || ports_[index]) {
                        valid = false;
                    } else {
                        ++found;
                        ports_[index] = threads[i];
                        baseline_[index] = {info.pth_priority, info.pth_user_time + info.pth_system_time};
                        continue;
                    }
                }
            }
            (void)mach_port_deallocate(mach_task_self(), threads[i]);
        }
        (void)vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads),
            count * sizeof(thread_act_t));
        return valid && found == ports_.size();
    }

    /* The requested QoS does not reflect an override. Compare Mach base
     * priority at both ends, including the seven untreated carriers. */
    int sample(unsigned phase) noexcept
    {
        int priority = -1;
        for (unsigned i = 0; i < ports_.size(); ++i) {
            thread_extended_info_data_t info {};
            if (!read(ports_[i], info)) {
                result_.peers |= 1U << i;
                continue;
            }
            if (!i)
                priority = info.pth_priority;
            else if (info.pth_priority != baseline_[i].priority)
                result_.peers |= 1U << i;
            if (i) {
                result_.priorities[0][i - 1] = baseline_[i].priority;
                result_.priorities[phase][i - 1] = info.pth_priority;
            }
            if (phase == 2) {
                const auto cpu = info.pth_user_time + info.pth_system_time;
                if (cpu >= baseline_[i].cpu)
                    (i ? result_.peerCpu : result_.cpu) += cpu - baseline_[i].cpu;
            }
        }
        return priority;
    }

    void endOverride() noexcept
    {
        if (override_) {
            result_.ended = pthread_override_qos_class_end_np(std::exchange(override_, nullptr));
            failed_ = result_.ended != 0;
        }
    }

    void release() noexcept
    {
        endOverride();
        for (auto& port : ports_) {
            if (port)
                (void)mach_port_deallocate(mach_task_self(), std::exchange(port, MACH_PORT_NULL));
        }
    }

    std::mutex lock_;
    std::array<thread_act_t, 8> ports_ {};
    Samples baseline_ {};
    Result result_ {};
    pthread_override_t override_ {};
    unsigned serial_ {};
    bool open_ {}, failed_ {};
};

#if defined(UML_CARRIER_TRIAL) && UML_CARRIER_TRIAL
inline CarrierTrial& carrierTrial = *new CarrierTrial;
#endif

} // namespace uml::platform
