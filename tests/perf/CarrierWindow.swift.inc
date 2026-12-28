// SPDX-License-Identifier: GPL-2.0-or-later
// Local performance harness only. Return monotonic time, read span, then
// cumulative user + system CPU nanoseconds in virtual CPU index order.
private enum CarrierWindow {
    nonisolated static func sample() async -> [[UInt64]] {
        var threads: thread_act_array_t?
        var size: mach_msg_type_number_t = 0
        guard task_threads(mach_task_self_, &threads, &size) == KERN_SUCCESS, let threads else {
            return []
        }
        defer {
            for index in 0..<Int(size) {
                _ = mach_port_deallocate(mach_task_self_, threads[index])
            }
            let bytes = Int(size) * MemoryLayout<thread_act_t>.stride
            _ = vm_deallocate(mach_task_self_, vm_address_t(UInt(bitPattern: threads)), vm_size_t(bytes))
        }

        func read(_ port: thread_act_t) -> thread_extended_info_data_t? {
            var info = thread_extended_info_data_t()
            let words = MemoryLayout.size(ofValue: info) / MemoryLayout<integer_t>.stride
            var count = mach_msg_type_number_t(words)
            let result = withUnsafeMutablePointer(to: &info) { ptr in
                ptr.withMemoryRebound(to: integer_t.self, capacity: words) {
                    thread_info(port, thread_flavor_t(THREAD_EXTENDED_INFO), $0, &count)
                }
            }
            return result == KERN_SUCCESS && count == words ? info : nil
        }

        var ports = [Int: thread_act_t]()
        for index in 0..<Int(size) {
            guard let info = read(threads[index]) else { continue }
            let name = Swift.withUnsafeBytes(of: info.pth_name) {
                String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self)
            }
            guard name.hasPrefix("uml-vcpu-"), name.hasSuffix("-carrier"),
                  let cpu = Int(name.dropFirst(9).dropLast(8)), cpu >= 0 else { continue }
            guard ports.updateValue(threads[index], forKey: cpu) == nil else { return [] }
        }
        let ordered = (0..<ports.count).compactMap { ports[$0] }
        guard !ordered.isEmpty, ordered.count == ports.count else { return [] }
        let start = DispatchTime.now().uptimeNanoseconds
        var rows = [[UInt64]]()
        for _ in 0..<1000 {
            let before = DispatchTime.now().uptimeNanoseconds
            if Task.isCancelled || before - start >= 5_000_000_000 { break }
            var row: [UInt64] = [before, 0]
            for port in ordered {
                guard let info = read(port) else { return rows }
                row.append(info.pth_user_time + info.pth_system_time)
            }
            row[1] = DispatchTime.now().uptimeNanoseconds - before
            rows.append(row)
            try? await Task.sleep(nanoseconds: 5_000_000)
        }
        return rows
    }
}
