// SPDX-License-Identifier: GPL-2.0-or-later
                if let stroke = NativeStroke(op) {
                    @MainActor func foreground() -> Bool {
                        self.runActive && self.runMark == mark && self.active && !self.androidIsGoingDown
                            && LandscapePanel.active && self.view?.window != nil
                            && UIApplication.shared.applicationState == .active
                    }
                    @MainActor func perform() async throws -> String {
                        guard foreground(), let home = commands["home"] else { return "ERROR 31" }
                        let check = try await self.runtimeShell(home, limit: .seconds(4))
                        guard check.exitCode == 0, foreground() else { return "ERROR 31" }
                        guard ProcessInfo.processInfo.thermalState.rawValue < 2 else {
                            return "OK " + op + "\nCOOL"
                        }
                        let slot = UInt32(KERNARIUM_RUNTIME_TOUCH_CONTACTS) - 1
                        let size = CGSize(width: 1389, height: 970)
                        var pressed = false
                        defer {
                            if pressed && self.runMark == mark { kernarium_runtime_loader_cancel_touch(slot) }
                        }
                        var events: [String] = []
                        var tick = 0
                        var last = -1
                        let start = DispatchTime.now().uptimeNanoseconds
                        while tick <= NativeStroke.steps {
                            let due = start + stroke.due(tick)
                            let now = DispatchTime.now().uptimeNanoseconds
                            if now < due { try await Task.sleep(nanoseconds: due - now) }
                            guard foreground(), !Task.isCancelled else { return "ERROR 72" }
                            let stamp = DispatchTime.now().uptimeNanoseconds
                            guard stamp <= due + 100_000_000 else { return "ERROR 73" }
                            let current = tick == 0 ? 0 : max(tick, stroke.latest(stamp - start))
                            let index = stroke.sample(current)
                            tick = current + 1
                            if index <= last { continue }
                            let point = CGPoint(x: stroke.x(index), y: 585)
                            guard let pos = GuestInputCoordinateSpace.touchscreen.location(point, in: size)
                            else { return "ERROR 74" }
                            let raw = LandscapePanel.raw(pos.x, pos.y)
                            kernarium_runtime_loader_send_touch(slot, raw.x, raw.y, 1)
                            pressed = true
                            events.append("\(index) \(stamp)")
                            last = index
                            if current == NativeStroke.steps {
                                kernarium_runtime_loader_send_touch(slot, raw.x, raw.y, 0)
                                pressed = false
                            }
                        }
                        return "OK " + op + "\n" + events.joined(separator: "\n")
                    }
                    let result = (try? await perform()) ?? "ERROR 75"
                    guard self.runMark == mark, self.runActive else { return }
                    do { try Data(result.utf8).write(to: response, options: .atomic) }
                    catch { return }
                    continue
                }
