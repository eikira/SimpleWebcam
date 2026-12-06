import Foundation
import AVFoundation
import CoreMedia
import CoreVideo

struct CameraInfo
{
    let uid: String
    let name: String
}

struct CameraMode
{
    let width: Int
    let height: Int
    let fps: Double
    let formatIndex: Int

    var label: String { "\(width) \u{00D7} \(height), \(Int(fps.rounded())) fps" }
    var key: String { "\(width)x\(height)@\(Int(fps.rounded()))" }
}

/// Webcams through AVFoundation. Delivers BGRA pictures.
final class CameraCapture: NSObject, AVCaptureVideoDataOutputSampleBufferDelegate
{
    private let session = AVCaptureSession()
    private var input: AVCaptureDeviceInput?
    private let output = AVCaptureVideoDataOutput()
    private let queue = DispatchQueue(label: "simplewebcam.camera", qos: .userInteractive)
    private(set) var running = false
    private(set) var lastError = ""
    var onFrame: ((CVPixelBuffer) -> Void)?

    static func cameras() -> [CameraInfo]
    {
        var types: [AVCaptureDevice.DeviceType] = [.builtInWideAngleCamera, .deskViewCamera]
        if #available(macOS 14.0, *)
        {
            types.append(.external)
            types.append(.continuityCamera)
        }
        else { types.append(.externalUnknown) }
        let found = AVCaptureDevice.DiscoverySession(deviceTypes: types, mediaType: .video, position: .unspecified).devices
        return found
            .filter { !$0.localizedName.lowercased().contains("simplewebcam") }
            .map { CameraInfo(uid: $0.uniqueID, name: $0.localizedName) }
    }

    static func modes(uid: String) -> [CameraMode]
    {
        guard let dev = AVCaptureDevice(uniqueID: uid) else { return [] }
        var best: [String: CameraMode] = [:]
        for (i, f) in dev.formats.enumerated()
        {
            let dim = CMVideoFormatDescriptionGetDimensions(f.formatDescription)
            let fps = f.videoSupportedFrameRateRanges.map { $0.maxFrameRate }.max() ?? 30
            let m = CameraMode(width: Int(dim.width), height: Int(dim.height), fps: fps, formatIndex: i)
            let k = "\(m.width)x\(m.height)"
            if let old = best[k], old.fps >= m.fps { continue }
            best[k] = m
        }
        return best.values.sorted { ($0.width * $0.height, $0.fps) > ($1.width * $1.height, $1.fps) }
    }

    func start(uid: String, mode: CameraMode) -> Bool
    {
        stop()
        guard let dev = AVCaptureDevice(uniqueID: uid), mode.formatIndex < dev.formats.count else
        {
            lastError = "The camera is not available."
            return false
        }
        do
        {
            let inp = try AVCaptureDeviceInput(device: dev)
            session.beginConfiguration()
            for old in session.inputs { session.removeInput(old) }
            guard session.canAddInput(inp) else
            {
                session.commitConfiguration()
                lastError = "The camera cannot be used by this app."
                return false
            }
            session.addInput(inp)
            input = inp
            output.videoSettings = [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA]
            output.alwaysDiscardsLateVideoFrames = true
            output.setSampleBufferDelegate(self, queue: queue)
            if !session.outputs.contains(output), session.canAddOutput(output) { session.addOutput(output) }
            session.commitConfiguration()

            // on the Mac, choosing the device's format directly is what the "input priority" preset does on iOS
            try dev.lockForConfiguration()
            dev.activeFormat = dev.formats[mode.formatIndex]
            let duration = CMTime(value: 1, timescale: CMTimeScale(max(1, Int(mode.fps.rounded()))))
            dev.activeVideoMinFrameDuration = duration
            dev.activeVideoMaxFrameDuration = duration
            dev.unlockForConfiguration()
        }
        catch
        {
            lastError = error.localizedDescription
            return false
        }
        lastError = ""
        queue.async { [session] in session.startRunning() }
        running = true
        return true
    }

    func stop()
    {
        guard running else { return }
        running = false
        let s = session
        queue.async { s.stopRunning() }
    }

    func captureOutput(_ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer, from connection: AVCaptureConnection)
    {
        guard let px = CMSampleBufferGetImageBuffer(sampleBuffer) else { return }
        onFrame?(px)
    }
}
