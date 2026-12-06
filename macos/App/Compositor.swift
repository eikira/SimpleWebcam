import Foundation
import CoreImage
import CoreVideo
import CoreMedia

/// Camera picture + overlay picture -> one BGRA picture of the output size.
final class Compositor
{
    private let ci = CIContext(options: [.cacheIntermediates: false])
    private let space = CGColorSpace(name: CGColorSpace.sRGB)
    private var pool: CVPixelBufferPool?
    private var poolW = 0, poolH = 0

    private func buffer(_ w: Int, _ h: Int) -> CVPixelBuffer?
    {
        if pool == nil || poolW != w || poolH != h
        {
            let attrs: [String: Any] = [
                kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
                kCVPixelBufferWidthKey as String: w,
                kCVPixelBufferHeightKey as String: h,
                kCVPixelBufferIOSurfacePropertiesKey as String: [String: Any](),
            ]
            var p: CVPixelBufferPool?
            CVPixelBufferPoolCreate(kCFAllocatorDefault, nil, attrs as CFDictionary, &p)
            pool = p
            poolW = w
            poolH = h
        }
        guard let pool = pool else { return nil }
        var out: CVPixelBuffer?
        CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &out)
        return out
    }

    /// camera nil: a dark background only. overlay nil: no overlay.
    func compose(camera: CVPixelBuffer?, overlay: CIImage?, width: Int, height: Int) -> CVPixelBuffer?
    {
        guard let out = buffer(width, height) else { return nil }
        let rect = CGRect(x: 0, y: 0, width: width, height: height)
        var image = CIImage(color: CIColor(red: 0.08, green: 0.08, blue: 0.09, alpha: 1)).cropped(to: rect)
        if let cam = camera
        {
            let c = CIImage(cvPixelBuffer: cam)
            let cw = c.extent.width, ch = c.extent.height
            if cw > 0 && ch > 0
            {
                let k = min(CGFloat(width) / cw, CGFloat(height) / ch)
                let t = CGAffineTransform(scaleX: k, y: k).concatenating(CGAffineTransform(translationX: (CGFloat(width) - cw * k) / 2, y: (CGFloat(height) - ch * k) / 2))
                image = c.transformed(by: t).composited(over: CIImage(color: CIColor.black).cropped(to: rect))
            }
        }
        if let ov = overlay
        {
            let e = ov.extent
            if e.width > 0 && e.height > 0
            {
                let t = CGAffineTransform(scaleX: CGFloat(width) / e.width, y: CGFloat(height) / e.height)
                image = ov.transformed(by: t).composited(over: image)
            }
        }
        ci.render(image, to: out, bounds: rect, colorSpace: space)
        return out
    }

    static func sampleBuffer(_ px: CVPixelBuffer, fps: Int) -> CMSampleBuffer?
    {
        var fd: CMFormatDescription?
        CMVideoFormatDescriptionCreateForImageBuffer(allocator: kCFAllocatorDefault, imageBuffer: px, formatDescriptionOut: &fd)
        guard let desc = fd else { return nil }
        var timing = CMSampleTimingInfo(duration: CMTime(value: 1, timescale: CMTimeScale(fps)), presentationTimeStamp: CMClockGetTime(CMClockGetHostTimeClock()), decodeTimeStamp: .invalid)
        var sample: CMSampleBuffer?
        let st = CMSampleBufferCreateForImageBuffer(allocator: kCFAllocatorDefault, imageBuffer: px, dataReady: true, makeDataReadyCallback: nil, refcon: nil, formatDescription: desc, sampleTiming: &timing, sampleBufferOut: &sample)
        return st == noErr ? sample : nil
    }
}
