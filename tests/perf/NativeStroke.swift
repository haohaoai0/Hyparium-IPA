// SPDX-License-Identifier: GPL-2.0-or-later

/// A single fixed trajectory for the foreground input diagnostic. Both
/// streams consume the same logical 120 Hz samples. Never replay stale moves.
struct NativeStroke {
    static let steps = 102
    static let duration: UInt64 = 850_000_000
    let left: Bool
    let paired: Bool

    init?(_ name: String) {
        switch name {
        case "allLeft", "allRight", "pairLeft", "pairRight":
            left = name.hasSuffix("Left")
            paired = name.hasPrefix("pair")
        default: return nil
        }
    }

    func due(_ tick: Int) -> UInt64 {
        precondition((0...Self.steps).contains(tick))
        return (UInt64(tick) * Self.duration + UInt64(Self.steps - 1)) / UInt64(Self.steps)
    }

    func latest(_ elapsed: UInt64) -> Int {
        Int(min(elapsed, Self.duration) * UInt64(Self.steps) / Self.duration)
    }

    func sample(_ tick: Int) -> Int {
        paired ? tick - tick % 2 : tick
    }

    func x(_ tick: Int) -> Double {
        let distance = 895.0 * Double(tick) / Double(Self.steps)
        return left ? 1140.0 - distance : 245.0 + distance
    }
}
