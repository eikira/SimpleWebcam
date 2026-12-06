// Ring buffer between an audio capture callback and the playback callback (48 kHz, stereo interleaved, Float).
// The two sides run on different clocks: the reader waits until a short backlog exists before it starts,
// returns silence when it runs dry (and waits for the backlog again), and drops the oldest audio when the backlog
// grows too long. A port of linux/src/audio_ring.h.
import Foundation
import os

final class AudioRing
{
    static let rate = 48000
    static let prime = rate * 30 / 1000     // backlog (frames) before playback starts
    static let maxBacklog = rate * 120 / 1000
    static let capacity = rate              // one second

    private var buf = [Float](repeating: 0, count: AudioRing.capacity * 2)
    private var r = 0
    private var count = 0
    private var primed = false
    private var lock = os_unfair_lock()

    func write(_ input: UnsafePointer<Float>, frames: Int)
    {
        os_unfair_lock_lock(&lock)
        defer { os_unfair_lock_unlock(&lock) }
        var src = input
        var n = frames
        if n > AudioRing.capacity
        {
            src += (n - AudioRing.capacity) * 2
            n = AudioRing.capacity
        }
        if count + n > AudioRing.capacity { drop(count + n - AudioRing.capacity) }
        var w = (r + count) % AudioRing.capacity
        for i in 0..<n
        {
            buf[w * 2] = src[i * 2]
            buf[w * 2 + 1] = src[i * 2 + 1]
            w += 1
            if w == AudioRing.capacity { w = 0 }
        }
        count += n
    }

    /// Fills `out` with `frames` frames. Returns false when it had to fill with silence.
    @discardableResult
    func read(_ out: UnsafeMutablePointer<Float>, frames: Int) -> Bool
    {
        os_unfair_lock_lock(&lock)
        defer { os_unfair_lock_unlock(&lock) }
        if !primed
        {
            if count < AudioRing.prime
            {
                out.update(repeating: 0, count: frames * 2)
                return false
            }
            primed = true
        }
        if count > AudioRing.maxBacklog { drop(count - AudioRing.prime) }
        let n = min(frames, count)
        for i in 0..<n
        {
            out[i * 2] = buf[r * 2]
            out[i * 2 + 1] = buf[r * 2 + 1]
            r += 1
            if r == AudioRing.capacity { r = 0 }
        }
        count -= n
        if n < frames
        {
            (out + n * 2).update(repeating: 0, count: (frames - n) * 2)
            primed = false
            return false
        }
        return true
    }

    func reset()
    {
        os_unfair_lock_lock(&lock)
        r = 0
        count = 0
        primed = false
        os_unfair_lock_unlock(&lock)
    }

    private func drop(_ frames: Int)
    {
        let n = min(frames, count)
        r = (r + n) % AudioRing.capacity
        count -= n
    }
}
