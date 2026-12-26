// SPDX-License-Identifier: GPL-2.0-or-later
                if ["unitThree", "unitSix", "unitStatus"].contains(op) {
                    guard self.active, UIApplication.shared.applicationState == .active,
                          self.runActive, self.runMark == mark, !self.androidIsGoingDown else { return }
                    let message: NSMutableDictionary = ["op": op]
                    NotificationCenter.default.post(name: Notification.Name("HostTransitionCapture"), object: message)
                    guard let limit = message["result"] as? NSNumber else { return }
                    do {
                        try Data(("OK " + op + "\n" + limit.stringValue).utf8).write(to: response, options: .atomic)
                    } catch { return }
                    continue
                }
