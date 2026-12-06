// Ducking of the overlay sound while the microphone is loud. A port of src/common/duck.h (keep both in step):
// one step per audio frame at 48 kHz, the gain falls to `low` within 20 ms, stays 100 ms after the microphone
// dropped below `thr`, then rises back within 250 ms.
import Foundation

struct Duck
{
    var env: Float = 0   // peak follower of the microphone
    var g: Float = 1     // gain for the overlay
    var hold: Int = 0    // frames the overlay stays lowered after the microphone fell below the threshold
}

struct DuckParams
{
    var decay: Float
    var down: Float
    var up: Float
    var low: Float
    var thr: Float
    var hold: Int

    init(thr: Float, low: Float)
    {
        let rate: Float = 48000
        self.decay = expf(-1 / (0.02 * rate))
        self.hold = Int(0.1 * rate)
        let depth = max(0.1, 1 - low)
        self.down = depth / (0.02 * rate)
        self.up = depth / (0.25 * rate)
        self.low = low
        self.thr = thr
    }
}

/// level: the microphone's absolute sample (0...1); active false = no ducking (gain returns to 1).
@inline(__always)
func duckStep(_ d: inout Duck, _ p: DuckParams, level: Float, active: Bool) -> Float
{
    var target: Float = 1
    if active
    {
        d.env = level > d.env ? level : d.env * p.decay
        if d.env > p.thr { d.hold = p.hold }
        else if d.hold > 0 { d.hold -= 1 }
        if d.hold > 0 { target = p.low }
    }
    d.g = d.g > target ? max(target, d.g - p.down) : min(target, d.g + p.up)
    return d.g
}
