// SPDX-License-Identifier: GPL-2.0-or-later

@main struct NativeStrokeCheck {
    static func main() {
        precondition(NativeStroke("left") == nil && NativeStroke("pairLeft ") == nil)
        for prefix in ["all", "pair"] {
            let left = NativeStroke(prefix + "Left")!
            let right = NativeStroke(prefix + "Right")!
            precondition(left.left && !right.left && left.paired == (prefix == "pair"))
            var samples = Set<Int>()
            for i in 0...NativeStroke.steps {
                let tick = left.latest(left.due(i))
                precondition(tick == i && left.sample(i) <= i)
                if i > 0 { precondition(left.latest(left.due(i) - 1) == i - 1) }
                samples.insert(left.sample(i))
                precondition(abs(left.x(i) - right.x(NativeStroke.steps - i)) < 0.0001)
            }
            precondition(samples.count == (left.paired ? 52 : 103))
            precondition(left.x(0) == 1140 && left.x(102) == 245)
            precondition(left.latest(UInt64.max) == 102 && left.due(102) == 850_000_000)
            precondition(left.sample(left.latest(87_000_000)) == 10)
        }
    }
}
