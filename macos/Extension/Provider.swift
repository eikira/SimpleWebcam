import Foundation
import CoreMediaIO
import CoreVideo
import CoreImage
import AppKit

// MARK: - provider

final class ProviderSource: NSObject, CMIOExtensionProviderSource
{
    private(set) var provider: CMIOExtensionProvider!
    private var deviceSource: DeviceSource!

    init(clientQueue: DispatchQueue?)
    {
        super.init()
        provider = CMIOExtensionProvider(source: self, clientQueue: clientQueue)
        deviceSource = DeviceSource(localizedName: Const.cameraName)
        do { try provider.addDevice(deviceSource.device) }
        catch { fatalError("Cannot add the device: \(error)") }
    }

    func connect(to client: CMIOExtensionClient) throws {}
    func disconnect(from client: CMIOExtensionClient) {}

    var availableProperties: Set<CMIOExtensionProperty> { [.providerManufacturer] }

    func providerProperties(forProperties properties: Set<CMIOExtensionProperty>) throws -> CMIOExtensionProviderProperties
    {
        let p = CMIOExtensionProviderProperties(dictionary: [:])
        if properties.contains(.providerManufacturer) { p.manufacturer = "SimpleWebcam" }
        return p
    }

    func setProviderProperties(_ providerProperties: CMIOExtensionProviderProperties) throws {}
}

// MARK: - device

final class DeviceSource: NSObject, CMIOExtensionDeviceSource
{
    private(set) var device: CMIOExtensionDevice!
    private var sourceStream: CMIOExtensionStream!
    private var sinkStream: CMIOExtensionStream!
    private var sourceImpl: SourceStreamImpl!
    private var sinkImpl: SinkStreamImpl!

    init(localizedName: String)
    {
        super.init()
        device = CMIOExtensionDevice(localizedName: localizedName, deviceID: UUID(), legacyDeviceID: nil, source: self)

        let hub = FrameHub()
        sourceImpl = SourceStreamImpl(hub: hub)
        sinkImpl = SinkStreamImpl(hub: hub)
        sourceStream = CMIOExtensionStream(localizedName: "\(localizedName).Video", streamID: UUID(), direction: .source, clockType: .hostTime, source: sourceImpl)
        sinkStream = CMIOExtensionStream(localizedName: "\(localizedName).Sink", streamID: UUID(), direction: .sink, clockType: .hostTime, source: sinkImpl)
        sourceImpl.stream = sourceStream
        sinkImpl.stream = sinkStream
        do
        {
            try device.addStream(sourceStream)
            try device.addStream(sinkStream)
        }
        catch { fatalError("Cannot add the streams: \(error)") }
    }

    var availableProperties: Set<CMIOExtensionProperty> { [.deviceModel] }

    func deviceProperties(forProperties properties: Set<CMIOExtensionProperty>) throws -> CMIOExtensionDeviceProperties
    {
        let p = CMIOExtensionDeviceProperties(dictionary: [:])
        if properties.contains(.deviceModel) { p.model = "SimpleWebcam virtual camera" }
        return p
    }

    func setDeviceProperties(_ deviceProperties: CMIOExtensionDeviceProperties) throws {}
}

// MARK: - the newest picture from the app

final class FrameHub
{
    private let lock = NSLock()
    private var buffer: CVPixelBuffer?
    private var stamp: UInt64 = 0

    func put(_ b: CVPixelBuffer)
    {
        lock.lock()
        buffer = b
        stamp = DispatchTime.now().uptimeNanoseconds
        lock.unlock()
    }

    /// The newest picture when it is younger than `maxAge` seconds.
    func latest(maxAge: Double) -> CVPixelBuffer?
    {
        lock.lock()
        defer { lock.unlock() }
        guard let b = buffer else { return nil }
        let age = Double(DispatchTime.now().uptimeNanoseconds &- stamp) / 1e9
        return age <= maxAge ? b : nil
    }
}

// MARK: - formats

func makeFormats() -> [CMIOExtensionStreamFormat]
{
    var result: [CMIOExtensionStreamFormat] = []
    for f in Const.formats
    {
        var desc: CMFormatDescription?
        let st = CMVideoFormatDescriptionCreate(allocator: kCFAllocatorDefault, codecType: kCVPixelFormatType_32BGRA, width: f.width, height: f.height, extensions: nil, formatDescriptionOut: &desc)
        guard st == noErr, let d = desc else { continue }
        let duration = CMTime(value: 1, timescale: Const.fps)
        result.append(CMIOExtensionStreamFormat(formatDescription: d, maxFrameDuration: duration, minFrameDuration: duration, validFrameDurations: nil))
    }
    return result
}

// MARK: - source stream (what other apps see as the camera)

final class SourceStreamImpl: NSObject, CMIOExtensionStreamSource
{
    weak var stream: CMIOExtensionStream?
    private let hub: FrameHub
    private let formatList = makeFormats()
    private var activeIndex = 0
    private var timer: DispatchSourceTimer?
    private let queue = DispatchQueue(label: "simplewebcam.source", qos: .userInteractive)
    private let ci = CIContext(options: [.cacheIntermediates: false])
    private var pool: CVPixelBufferPool?
    private var poolW: Int32 = 0, poolH: Int32 = 0
    private var card: CVPixelBuffer?
    private var clients = 0

    init(hub: FrameHub)
    {
        self.hub = hub
        super.init()
    }

    var formats: [CMIOExtensionStreamFormat] { formatList }

    var availableProperties: Set<CMIOExtensionProperty> { [.streamActiveFormatIndex, .streamFrameDuration] }

    func streamProperties(forProperties properties: Set<CMIOExtensionProperty>) throws -> CMIOExtensionStreamProperties
    {
        let p = CMIOExtensionStreamProperties(dictionary: [:])
        if properties.contains(.streamActiveFormatIndex) { p.activeFormatIndex = activeIndex }
        if properties.contains(.streamFrameDuration) { p.frameDuration = CMTime(value: 1, timescale: Const.fps) }
        return p
    }

    func setStreamProperties(_ streamProperties: CMIOExtensionStreamProperties) throws
    {
        if let i = streamProperties.activeFormatIndex, i >= 0, i < formatList.count { activeIndex = i }
    }

    func authorizedToStartStream(for client: CMIOExtensionClient) -> Bool { true }

    func startStream() throws
    {
        queue.sync {
            guard timer == nil else { return }
            let t = DispatchSource.makeTimerSource(queue: queue)
            let ns = UInt64(1_000_000_000) / UInt64(Const.fps)
            t.schedule(deadline: .now(), repeating: .nanoseconds(Int(ns)), leeway: .milliseconds(1))
            t.setEventHandler { [weak self] in self?.tick() }
            timer = t
            t.resume()
        }
    }

    func stopStream() throws
    {
        queue.sync {
            timer?.cancel()
            timer = nil
        }
    }

    private func size() -> (Int32, Int32)
    {
        let i = min(max(activeIndex, 0), Const.formats.count - 1)
        return (Const.formats[i].width, Const.formats[i].height)
    }

    private func outputBuffer(_ w: Int32, _ h: Int32) -> CVPixelBuffer?
    {
        if pool == nil || poolW != w || poolH != h
        {
            let attrs: [String: Any] = [
                kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
                kCVPixelBufferWidthKey as String: Int(w),
                kCVPixelBufferHeightKey as String: Int(h),
                kCVPixelBufferIOSurfacePropertiesKey as String: [String: Any](),
            ]
            var p: CVPixelBufferPool?
            CVPixelBufferPoolCreate(kCFAllocatorDefault, nil, attrs as CFDictionary, &p)
            pool = p
            poolW = w
            poolH = h
            card = nil
        }
        guard let pool = pool else { return nil }
        var out: CVPixelBuffer?
        CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &out)
        return out
    }

    private func tick()
    {
        guard let stream = stream else { return }
        let (w, h) = size()
        let source: CVPixelBuffer?
        if let b = hub.latest(maxAge: 0.5) { source = b }
        else { source = darkCard(w, h) }
        guard let src = source, let out = outputBuffer(w, h) else { return }

        if CVPixelBufferGetWidth(src) == Int(w) && CVPixelBufferGetHeight(src) == Int(h)
        {
            copy(src, to: out)
        }
        else
        {
            fit(src, into: out, width: Int(w), height: Int(h))
        }

        var fd: CMFormatDescription?
        CMVideoFormatDescriptionCreateForImageBuffer(allocator: kCFAllocatorDefault, imageBuffer: out, formatDescriptionOut: &fd)
        guard let desc = fd else { return }
        let now = CMClockGetTime(CMClockGetHostTimeClock())
        var timing = CMSampleTimingInfo(duration: CMTime(value: 1, timescale: Const.fps), presentationTimeStamp: now, decodeTimeStamp: .invalid)
        var sample: CMSampleBuffer?
        let st = CMSampleBufferCreateForImageBuffer(allocator: kCFAllocatorDefault, imageBuffer: out, dataReady: true, makeDataReadyCallback: nil, refcon: nil, formatDescription: desc, sampleTiming: &timing, sampleBufferOut: &sample)
        guard st == noErr, let sb = sample else { return }
        stream.send(sb, discontinuity: [], hostTimeInNanoseconds: UInt64(now.seconds * Double(NSEC_PER_SEC)))
    }

    private func copy(_ src: CVPixelBuffer, to dst: CVPixelBuffer)
    {
        CVPixelBufferLockBaseAddress(src, .readOnly)
        CVPixelBufferLockBaseAddress(dst, [])
        defer
        {
            CVPixelBufferUnlockBaseAddress(dst, [])
            CVPixelBufferUnlockBaseAddress(src, .readOnly)
        }
        guard let s = CVPixelBufferGetBaseAddress(src), let d = CVPixelBufferGetBaseAddress(dst) else { return }
        let sb = CVPixelBufferGetBytesPerRow(src), db = CVPixelBufferGetBytesPerRow(dst)
        let rows = min(CVPixelBufferGetHeight(src), CVPixelBufferGetHeight(dst))
        let bytes = min(sb, db)
        for y in 0..<rows { memcpy(d + y * db, s + y * sb, bytes) }
    }

    /// Scales the picture to fit inside the target (black bars where the shapes differ).
    private func fit(_ src: CVPixelBuffer, into dst: CVPixelBuffer, width: Int, height: Int)
    {
        let img = CIImage(cvPixelBuffer: src)
        let sw = CGFloat(CVPixelBufferGetWidth(src)), sh = CGFloat(CVPixelBufferGetHeight(src))
        let k = min(CGFloat(width) / sw, CGFloat(height) / sh)
        let tx = (CGFloat(width) - sw * k) / 2, ty = (CGFloat(height) - sh * k) / 2
        let scaled = img.transformed(by: CGAffineTransform(scaleX: k, y: k).concatenating(CGAffineTransform(translationX: tx, y: ty)))
        let rect = CGRect(x: 0, y: 0, width: width, height: height)
        let canvas = CIImage(color: CIColor(red: 0, green: 0, blue: 0, alpha: 1)).cropped(to: rect)
        ci.render(scaled.composited(over: canvas), to: dst, bounds: rect, colorSpace: CGColorSpace(name: CGColorSpace.sRGB))
    }

    /// The picture shown while the app sends nothing.
    private func darkCard(_ w: Int32, _ h: Int32) -> CVPixelBuffer?
    {
        if let c = card, CVPixelBufferGetWidth(c) == Int(w), CVPixelBufferGetHeight(c) == Int(h) { return c }
        var out: CVPixelBuffer?
        let attrs: [String: Any] = [kCVPixelBufferIOSurfacePropertiesKey as String: [String: Any]()]
        guard CVPixelBufferCreate(kCFAllocatorDefault, Int(w), Int(h), kCVPixelFormatType_32BGRA, attrs as CFDictionary, &out) == kCVReturnSuccess, let b = out else { return nil }
        CVPixelBufferLockBaseAddress(b, [])
        defer { CVPixelBufferUnlockBaseAddress(b, []) }
        guard let base = CVPixelBufferGetBaseAddress(b),
              let ctx = CGContext(data: base, width: Int(w), height: Int(h), bitsPerComponent: 8, bytesPerRow: CVPixelBufferGetBytesPerRow(b),
                                  space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue)
        else { return nil }
        ctx.setFillColor(CGColor(red: 0.08, green: 0.08, blue: 0.09, alpha: 1))
        ctx.fill(CGRect(x: 0, y: 0, width: Int(w), height: Int(h)))
        let gc = NSGraphicsContext(cgContext: ctx, flipped: false)
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = gc
        let text = NSAttributedString(string: "SimpleWebcam", attributes: [
            .font: NSFont.systemFont(ofSize: CGFloat(h) / 12, weight: .semibold),
            .foregroundColor: NSColor(white: 0.55, alpha: 1),
        ])
        let sz = text.size()
        text.draw(at: NSPoint(x: (CGFloat(w) - sz.width) / 2, y: (CGFloat(h) - sz.height) / 2))
        NSGraphicsContext.restoreGraphicsState()
        card = b
        return b
    }
}

// MARK: - sink stream (where the app delivers its pictures)

final class SinkStreamImpl: NSObject, CMIOExtensionStreamSource
{
    weak var stream: CMIOExtensionStream?
    private let hub: FrameHub
    private let formatList = makeFormats()
    private var activeIndex = 0
    private var client: CMIOExtensionClient?
    private var running = false

    init(hub: FrameHub)
    {
        self.hub = hub
        super.init()
    }

    var formats: [CMIOExtensionStreamFormat] { formatList }

    var availableProperties: Set<CMIOExtensionProperty>
    {
        [.streamActiveFormatIndex, .streamFrameDuration, .streamSinkBufferQueueSize, .streamSinkBuffersRequiredForStartup]
    }

    func streamProperties(forProperties properties: Set<CMIOExtensionProperty>) throws -> CMIOExtensionStreamProperties
    {
        let p = CMIOExtensionStreamProperties(dictionary: [:])
        if properties.contains(.streamActiveFormatIndex) { p.activeFormatIndex = activeIndex }
        if properties.contains(.streamFrameDuration) { p.frameDuration = CMTime(value: 1, timescale: Const.fps) }
        if properties.contains(.streamSinkBufferQueueSize) { p.sinkBufferQueueSize = 4 }
        if properties.contains(.streamSinkBuffersRequiredForStartup) { p.sinkBuffersRequiredForStartup = 1 }
        return p
    }

    func setStreamProperties(_ streamProperties: CMIOExtensionStreamProperties) throws
    {
        if let i = streamProperties.activeFormatIndex, i >= 0, i < formatList.count { activeIndex = i }
    }

    func authorizedToStartStream(for client: CMIOExtensionClient) -> Bool
    {
        self.client = client
        return true
    }

    func startStream() throws
    {
        guard let c = client else { return }
        running = true
        pull(from: c)
    }

    func stopStream() throws { running = false }

    private func pull(from client: CMIOExtensionClient)
    {
        guard running, let stream = stream else { return }
        stream.consumeSampleBuffer(from: client) { [weak self] sbuf, sequence, _, _, error in
            guard let self = self else { return }
            if let sb = sbuf, let image = CMSampleBufferGetImageBuffer(sb)
            {
                self.hub.put(image)
                let now = CMClockGetTime(CMClockGetHostTimeClock())
                let out = CMIOExtensionScheduledOutput(sequenceNumber: sequence, hostTimeInNanoseconds: UInt64(now.seconds * Double(NSEC_PER_SEC)))
                self.stream?.notifyScheduledOutputChanged(out)
            }
            guard self.running else { return }
            if sbuf != nil { self.pull(from: client) }
            else
            {
                // nothing arrived (or an error): look again shortly instead of spinning
                _ = error
                DispatchQueue.global().asyncAfter(deadline: .now() + 0.02) { self.pull(from: client) }
            }
        }
    }
}
