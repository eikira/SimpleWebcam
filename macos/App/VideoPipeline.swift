import Foundation
import CoreVideo
import CoreImage

/// Newest camera picture + overlay picture -> output size -> the camera extension, at a steady rate.
final class VideoPipeline
{
    struct Stats
    {
        var inFps = 0.0, outFps = 0.0
        var connected = false
    }

    private let overlay: Overlay
    private let compositor = Compositor()
    private let sink = SinkClient()
    private let queue = DispatchQueue(label: "simplewebcam.video", qos: .userInteractive)
    private var timer: DispatchSourceTimer?
    private let lock = NSLock()
    private var camera: CVPixelBuffer?
    private var cameraActive = false
    private var outW = 1920, outH = 1080
    private var overlayShown = false
    private var inCount = 0, outCount = 0
    private var stats = Stats()
    private var statStart = Date()
    private var lastIn = 0, lastOut = 0
    static let fps = Int(Const.fps)

    init(overlay: Overlay) { self.overlay = overlay }

    func start()
    {
        queue.async {
            guard self.timer == nil else { return }
            let t = DispatchSource.makeTimerSource(queue: self.queue)
            t.schedule(deadline: .now(), repeating: .milliseconds(1000 / VideoPipeline.fps), leeway: .milliseconds(2))
            t.setEventHandler { [weak self] in self?.tick() }
            self.timer = t
            t.resume()
        }
    }

    func stop()
    {
        queue.sync {
            timer?.cancel()
            timer = nil
            sink.disconnect()
        }
    }

    func setOutput(width: Int, height: Int)
    {
        lock.lock(); outW = width; outH = height; lock.unlock()
    }

    func setOverlayShown(_ on: Bool)
    {
        lock.lock(); overlayShown = on; lock.unlock()
    }

    func setCameraActive(_ on: Bool)
    {
        lock.lock()
        cameraActive = on
        if !on { camera = nil }
        lock.unlock()
    }

    func pushCamera(_ px: CVPixelBuffer)
    {
        lock.lock()
        camera = px
        inCount += 1
        lock.unlock()
    }

    func getStats() -> Stats
    {
        lock.lock()
        defer { lock.unlock() }
        return stats
    }

    private func tick()
    {
        lock.lock()
        let cam = cameraActive ? camera : nil
        let w = outW, h = outH
        let showOverlay = overlayShown
        lock.unlock()

        let connected = sink.connect()
        if connected
        {
            let ov = showOverlay ? overlay.latest() : nil
            if let px = compositor.compose(camera: cam, overlay: ov, width: w, height: h), let sb = Compositor.sampleBuffer(px, fps: VideoPipeline.fps)
            {
                sink.send(sb)
                outCount += 1
            }
        }

        let now = Date()
        let secs = now.timeIntervalSince(statStart)
        if secs >= 1
        {
            lock.lock()
            stats.inFps = Double(inCount - lastIn) / secs
            stats.outFps = Double(outCount - lastOut) / secs
            stats.connected = connected
            lastIn = inCount
            lastOut = outCount
            lock.unlock()
            statStart = now
        }
    }
}
