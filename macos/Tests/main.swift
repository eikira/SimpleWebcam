// Logic tests (no camera, no audio devices): swiftc -O Tests/main.swift App/Duck.swift App/AudioRing.swift -o tests && ./tests
import Foundation

var failures = 0
func check(_ cond: Bool, _ what: @autoclosure () -> String, line: Int = #line)
{
    if !cond { failures += 1; print("FAIL line \(line): \(what())") }
}

// --- ring
do
{
    let ring = AudioRing()
    let input = [Float](repeating: 0.5, count: 480 * 2)
    var out = [Float](repeating: 1, count: 480 * 2)
    out.withUnsafeMutableBufferPointer { _ = ring.read($0.baseAddress!, frames: 480) }
    check(out.allSatisfy { $0 == 0 }, "empty ring gives silence")
    for _ in 0..<5 { input.withUnsafeBufferPointer { ring.write($0.baseAddress!, frames: 480) } } // 50 ms > prime
    out.withUnsafeMutableBufferPointer { _ = ring.read($0.baseAddress!, frames: 480) }
    check(out[10] == 0.5, "primed data comes out (\(out[10]))")

    let starved = AudioRing()
    input.withUnsafeBufferPointer { starved.write($0.baseAddress!, frames: 100) }
    out = [Float](repeating: 1, count: 480 * 2)
    out.withUnsafeMutableBufferPointer { _ = starved.read($0.baseAddress!, frames: 480) }
    check(out.allSatisfy { $0 == 0 }, "starved ring is silent")

    // a long backlog is cut back to the prime level
    let big = AudioRing()
    let chunk = [Float](repeating: 0.25, count: 480 * 2)
    for _ in 0..<20 { chunk.withUnsafeBufferPointer { big.write($0.baseAddress!, frames: 480) } } // 200 ms
    var one = [Float](repeating: 0, count: 2)
    one.withUnsafeMutableBufferPointer { _ = big.read($0.baseAddress!, frames: 1) }
    check(one[0] == 0.25, "backlog read")
}

// --- ducking
do
{
    let p = DuckParams(thr: 0.08, low: 0.25)
    var d = Duck()
    var reached = -1
    for i in 0..<(48 * 100)
    {
        let g = duckStep(&d, p, level: 0.5, active: true)
        if reached < 0 && g <= 0.26 { reached = i }
    }
    check(reached >= 0 && reached <= 48 * 22, "reached the low level after \(reached) samples")

    var q = Duck()
    var mn: Float = 1
    for _ in 0..<(48 * 200) { mn = min(mn, duckStep(&q, p, level: 0.03, active: true)) }
    check(mn > 0.99, "quiet signal left alone (\(mn))")

    var g: Float = 0
    for _ in 0..<(48 * 500) { g = duckStep(&d, p, level: 0, active: true) }
    check(g > 0.97, "released to \(g)")

    var off = Duck()
    var gOff: Float = 0
    for _ in 0..<1000 { gOff = duckStep(&off, p, level: 0.9, active: false) }
    check(gOff == 1, "inactive ducking keeps gain 1")
}

print(failures == 0 ? "all tests passed" : "\(failures) FAILED")
exit(failures == 0 ? 0 : 1)
