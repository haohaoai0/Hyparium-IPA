// SPDX-License-Identifier: GPL-2.0-or-later
                if ["fetchOne", "fetchGroup", "fetchStatus", "fence", "refresh"].contains(op) {
                    guard self.active, UIApplication.shared.applicationState == .active,
                          self.runActive, self.runMark == mark, !self.androidIsGoingDown else { return }
                    let value: String
                    if op == "fence" || op == "refresh" {
                        NotificationCenter.default.post(name: Notification.Name("HostTransitionDuration"), object: op)
                        value = ""
                    } else {
                        let message: NSMutableDictionary = ["op": op]
                        NotificationCenter.default.post(name: Notification.Name("HostTransitionCapture"), object: message)
                        guard let result = message["result"] as? String else { return }
                        value = result
                    }
                    do {
                        try Data(("OK " + op + "\n" + value).utf8).write(to: response, options: .atomic)
                    } catch { return }
                    continue
                }
