// SPDX-License-Identifier: GPL-2.0-or-later
                if op == "hostLoad" {
                    guard self.active, UIApplication.shared.applicationState == .active,
                          self.runActive, self.runMark == mark, !self.androidIsGoingDown else { return }
                    let before = DispatchTime.now().uptimeNanoseconds
                    let sample = await self.readStatistics()
                    guard self.active, UIApplication.shared.applicationState == .active,
                          self.runActive, self.runMark == mark, !self.androidIsGoingDown else { return }
                    var info = task_power_info_v2_data_t()
                    let words = MemoryLayout.size(ofValue: info) / MemoryLayout<integer_t>.stride
                    var count = mach_msg_type_number_t(words)
                    let status = withUnsafeMutablePointer(to: &info) { ptr in
                        ptr.withMemoryRebound(to: integer_t.self, capacity: words) {
                            task_info(mach_task_self_, task_flavor_t(TASK_POWER_INFO_V2), $0, &count)
                        }
                    }
                    let now = DispatchTime.now().uptimeNanoseconds
                    var row: [String: Any] = [
                        "time_ns": now, "span_ns": now - before,
                        "thermal": ProcessInfo.processInfo.thermalState.rawValue,
                        "carrier_ns": NSNull(), "presented_frames": NSNull(),
                        "cpu_ns": NSNull(), "performance_ns": NSNull(), "energy_nj": NSNull()
                    ]
                    if let sample {
                        row["ncpus"] = sample.processorCount
                        row["boot"] = sample.bootIndex
                        row["carrier_ns"] = sample.processorTimeNanoseconds
                        row["presented_frames"] = sample.presentedFrames
                    }
                    var base = mach_timebase_info_data_t()
                    if status == KERN_SUCCESS, count == words,
                       mach_timebase_info(&base) == KERN_SUCCESS, base.numer > 0, base.denom > 0 {
                        func nanos(_ ticks: UInt64) -> UInt64 {
                            ticks * UInt64(base.numer) / UInt64(base.denom)
                        }
                        row["cpu_ns"] = nanos(info.cpu_energy.total_user + info.cpu_energy.total_system)
                        row["performance_ns"] = nanos(info.task_ptime)
                        row["energy_nj"] = info.task_energy
                    }
                    do {
                        var data = Data(("OK " + op + "\n").utf8)
                        data.append(try JSONSerialization.data(withJSONObject: row))
                        try data.write(to: response, options: .atomic)
                    } catch { return }
                    continue
                }
