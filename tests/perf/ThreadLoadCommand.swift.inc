// SPDX-License-Identifier: GPL-2.0-or-later
                if op == "threadLoad" {
                    guard self.active, UIApplication.shared.applicationState == .active,
                          self.runActive, self.runMark == mark, !self.androidIsGoingDown else { return }
                    let before = DispatchTime.now().uptimeNanoseconds
                    let sample = await self.readStatistics()
                    guard self.active, UIApplication.shared.applicationState == .active,
                          self.runActive, self.runMark == mark, !self.androidIsGoingDown else { return }
                    var row: [String: Any] = [
                        "thermal": ProcessInfo.processInfo.thermalState.rawValue,
                        "carrier_ns": NSNull(), "presented_frames": NSNull(),
                        "cpu_ns": NSNull(), "performance_ns": NSNull(), "energy_nj": NSNull(),
                        "interrupt_wakeups": NSNull(), "idle_wakeups": NSNull(),
                        "voluntary": NSNull(), "involuntary": NSNull(),
                        "faults": NSNull(), "pageins": NSNull(), "listed": NSNull()
                    ]
                    if let sample {
                        row["ncpus"] = sample.processorCount
                        row["boot"] = sample.bootIndex
                        row["carrier_ns"] = sample.processorTimeNanoseconds
                        row["presented_frames"] = sample.presentedFrames
                    }

                    func taskReading<T>(_ value: inout T, _ flavor: task_flavor_t) -> Bool {
                        let words = MemoryLayout<T>.size / MemoryLayout<integer_t>.stride
                        var count = mach_msg_type_number_t(words)
                        let result = withUnsafeMutablePointer(to: &value) { ptr in
                            ptr.withMemoryRebound(to: integer_t.self, capacity: words) {
                                task_info(mach_task_self_, flavor, $0, &count)
                            }
                        }
                        return result == KERN_SUCCESS && count == words
                    }
                    var power = task_power_info_v2_data_t()
                    if taskReading(&power, task_flavor_t(TASK_POWER_INFO_V2)) {
                        row["interrupt_wakeups"] = power.cpu_energy.task_interrupt_wakeups
                        row["idle_wakeups"] = power.cpu_energy.task_platform_idle_wakeups
                        row["energy_nj"] = power.task_energy
                        var base = mach_timebase_info_data_t()
                        if mach_timebase_info(&base) == KERN_SUCCESS, base.numer > 0, base.denom > 0 {
                            func nanos(_ ticks: UInt64) -> UInt64 {
                                ticks * UInt64(base.numer) / UInt64(base.denom)
                            }
                            row["cpu_ns"] = nanos(power.cpu_energy.total_user + power.cpu_energy.total_system)
                            row["performance_ns"] = nanos(power.task_ptime)
                        }
                    }
                    var events = task_events_info_data_t()
                    if taskReading(&events, task_flavor_t(TASK_EVENTS_INFO)) {
                        row["faults"] = UInt32(truncatingIfNeeded: events.faults)
                        row["pageins"] = UInt32(truncatingIfNeeded: events.pageins)
                    }
                    var usage = rusage()
                    if getrusage(RUSAGE_SELF, &usage) == 0 {
                        row["voluntary"] = usage.ru_nvcsw
                        row["involuntary"] = usage.ru_nivcsw
                    }

                    // No names, ports, addresses or identifiers leave the process.
                    let sampler = pthread_mach_thread_np(pthread_self())
                    func category(_ name: String) -> String {
                        if name.hasPrefix("uml-vcpu-"), name.hasSuffix("-carrier") {
                            let number = name.dropFirst(9).dropLast(8)
                            if !number.isEmpty, number.utf8.allSatisfy({ (48...57).contains($0) }) {
                                return "carrier"
                            }
                        }
                        switch name {
                        case "uml-gpu": return "gpu"
                        case "uml-touch", "uml-keyboard", "uml-hwkeyboard", "uml-mouse",
                             "uml-pointer", "uml-stylus", "uml-input": return "input"
                        case "uml-audio": return "audio"
                        case "uml-console": return "console"
                        default: return name.hasPrefix("uml-") ? "runtime" : "other"
                        }
                    }
                    let buckets = ["probe", "carrier", "gpu", "input", "audio", "console", "runtime", "other"]
                    var groups = [String: [String: UInt64]]()
                    for key in buckets {
                        groups[key] = ["count": 0, "user_ns": 0, "system_ns": 0,
                                       "running": 0, "waiting": 0, "uninterruptible": 0]
                    }
                    var threads: thread_act_array_t?
                    var size: mach_msg_type_number_t = 0
                    var unread = 0
                    if task_threads(mach_task_self_, &threads, &size) == KERN_SUCCESS, let threads {
                        defer {
                            let bytes = Int(size) * MemoryLayout<thread_act_t>.stride
                            _ = vm_deallocate(mach_task_self_, vm_address_t(UInt(bitPattern: threads)),
                                              vm_size_t(bytes))
                        }
                        row["listed"] = size
                        let words = MemoryLayout<thread_extended_info_data_t>.size / MemoryLayout<integer_t>.stride
                        for index in 0..<Int(size) {
                            let port = threads[index]
                            defer { _ = mach_port_deallocate(mach_task_self_, port) }
                            var info = thread_extended_info_data_t()
                            var count = mach_msg_type_number_t(words)
                            let result = withUnsafeMutablePointer(to: &info) { ptr in
                                ptr.withMemoryRebound(to: integer_t.self, capacity: words) {
                                    thread_info(port, thread_flavor_t(THREAD_EXTENDED_INFO), $0, &count)
                                }
                            }
                            guard result == KERN_SUCCESS, count == words else {
                                unread += 1
                                continue
                            }
                            let key = port == sampler ? "probe" : Swift.withUnsafeBytes(of: info.pth_name) {
                                category(String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self))
                            }
                            groups[key]?["count", default: 0] += 1
                            groups[key]?["user_ns", default: 0] += info.pth_user_time
                            groups[key]?["system_ns", default: 0] += info.pth_system_time
                            switch info.pth_run_state {
                            case TH_STATE_RUNNING: groups[key]?["running", default: 0] += 1
                            case TH_STATE_WAITING: groups[key]?["waiting", default: 0] += 1
                            case TH_STATE_UNINTERRUPTIBLE: groups[key]?["uninterruptible", default: 0] += 1
                            default: break
                            }
                        }
                    }
                    let now = DispatchTime.now().uptimeNanoseconds
                    row["time_ns"] = now
                    row["span_ns"] = now - before
                    row["groups"] = groups
                    row["unread"] = unread
                    do {
                        var data = Data(("OK " + op + "\n").utf8)
                        data.append(try JSONSerialization.data(withJSONObject: row))
                        try data.write(to: response, options: .atomic)
                    } catch { return }
                    continue
                }
