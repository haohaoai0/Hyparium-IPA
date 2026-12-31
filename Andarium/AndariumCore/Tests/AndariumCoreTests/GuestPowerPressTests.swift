// SPDX-License-Identifier: GPL-2.0-or-later

import Testing
@testable import AndariumCore

@MainActor
struct GuestPowerPressTests {
    @Test func cancellationAndLateTouchUpReleaseOnlyTheirOwnPress() throws {
        let key = GuestPowerPress()
        var events: [Bool] = []
        func press() -> EndPowerPress? {
            key.begin(send: { events.append($0) }, confirm: { Issue.record("Unexpected shutdown prompt") })
        }

        #expect(GuestPowerPress.threshold == .seconds(12))
        let first = try #require(press())
        #expect(press() == nil)
        key.cancel()
        let second = try #require(press())
        first()
        #expect(key.isDown)
        #expect(events == [true, false, true])
        second()
        second()
        key.cancel()
        #expect(!key.isDown)
        #expect(events == [true, false, true, false])
    }

    @Test func releaseBeforePromptAndIgnoreDelayedTouchUp() async throws {
        let key = GuestPowerPress()
        var events: [String] = []
        let pending = key.begin(send: { events.append($0 ? "down" : "up") },
                                confirm: { events.append("confirm") })
        let release = try #require(pending)
        try await Task.sleep(for: .seconds(1))
        #expect(key.isDown)
        #expect(events == ["down"])
        let deadline = ContinuousClock.now + .seconds(14)
        while key.isDown && ContinuousClock.now < deadline {
            try await Task.sleep(for: .milliseconds(100))
        }
        #expect(!key.isDown)
        release()
        #expect(events == ["down", "up", "confirm"])
    }
}
