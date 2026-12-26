// SPDX-License-Identifier: GPL-2.0-or-later
                if op == "adaptive" {
                    guard self.active, UIApplication.shared.applicationState == .active else { return }
                    NotificationCenter.default.post(name: Notification.Name("HostTransitionDuration"), object: op)
                    do {
                        try Data("OK adaptive\n".utf8).write(to: response, options: .atomic)
                    } catch { return }
                    continue
                }
