import Foundation
import CoreMediaIO
import CoreMedia

/// Delivers finished pictures to the camera extension's sink stream.
final class SinkClient
{
    private var deviceID = CMIODeviceID(0)
    private var streamID = CMIOStreamID(0)
    private var queue: CMSimpleQueue?
    private(set) var connected = false
    private var lastTry = Date.distantPast

    private static func address(_ selector: Int, scope: Int = kCMIOObjectPropertyScopeGlobal) -> CMIOObjectPropertyAddress
    {
        CMIOObjectPropertyAddress(mSelector: CMIOObjectPropertySelector(selector), mScope: CMIOObjectPropertyScope(scope), mElement: CMIOObjectPropertyElement(kCMIOObjectPropertyElementMain))
    }

    private static func ids(_ object: CMIOObjectID, _ selector: Int) -> [CMIOObjectID]
    {
        var a = address(selector)
        var size: UInt32 = 0
        guard CMIOObjectGetPropertyDataSize(object, &a, 0, nil, &size) == 0, size > 0 else { return [] }
        var list = [CMIOObjectID](repeating: 0, count: Int(size) / MemoryLayout<CMIOObjectID>.size)
        guard CMIOObjectGetPropertyData(object, &a, 0, nil, size, &size, &list) == 0 else { return [] }
        return list
    }

    private static func name(_ object: CMIOObjectID) -> String?
    {
        var a = address(kCMIOObjectPropertyName)
        var cf: Unmanaged<CFString>?
        var size = UInt32(MemoryLayout<Unmanaged<CFString>?>.size)
        guard CMIOObjectGetPropertyData(object, &a, 0, nil, size, &size, &cf) == 0, let v = cf else { return nil }
        return v.takeRetainedValue() as String
    }

    /// True when the camera "SimpleWebcam" exists (the extension is installed and approved).
    static func cameraInstalled() -> Bool
    {
        ids(CMIOObjectID(kCMIOObjectSystemObject), kCMIOHardwarePropertyDevices).contains { name($0) == Const.cameraName }
    }

    /// Finds the camera's sink stream and gets its picture queue. Safe to call again and again.
    func connect() -> Bool
    {
        if connected { return true }
        if Date().timeIntervalSince(lastTry) < 2 { return false }
        lastTry = Date()
        guard let dev = SinkClient.ids(CMIOObjectID(kCMIOObjectSystemObject), kCMIOHardwarePropertyDevices).first(where: { SinkClient.name($0) == Const.cameraName }) else { return false }
        let streams = SinkClient.ids(dev, kCMIODevicePropertyStreams)
        var sink: CMIOStreamID?
        for s in streams
        {
            var a = SinkClient.address(kCMIOStreamPropertyDirection)
            var direction: UInt32 = 0
            var size = UInt32(MemoryLayout<UInt32>.size)
            if CMIOObjectGetPropertyData(s, &a, 0, nil, size, &size, &direction) == 0, direction == 1 { sink = s }
        }
        if sink == nil, streams.count >= 2 { sink = streams[1] }
        guard let sinkStream = sink else { return false }

        let pointer = UnsafeMutablePointer<Unmanaged<CMSimpleQueue>?>.allocate(capacity: 1)
        pointer.initialize(to: nil)
        defer { pointer.deallocate() }
        let status = CMIOStreamCopyBufferQueue(sinkStream, { _, _, _ in }, nil, pointer)
        guard status == 0, let q = pointer.pointee else
        {
            Log.write("camera: cannot get the picture queue (\(status))")
            return false
        }
        guard CMIODeviceStartStream(dev, sinkStream) == 0 else
        {
            q.release()
            Log.write("camera: cannot start the sink stream")
            return false
        }
        deviceID = dev
        streamID = sinkStream
        queue = q.takeRetainedValue()
        connected = true
        Log.write("camera: connected to the virtual camera")
        return true
    }

    func disconnect()
    {
        if connected { CMIODeviceStopStream(deviceID, streamID) }
        connected = false
        queue = nil
    }

    func send(_ sample: CMSampleBuffer)
    {
        guard connected, let q = queue else { return }
        let element = Unmanaged.passRetained(sample).toOpaque()
        if CMSimpleQueueEnqueue(q, element: element) != noErr
        {
            Unmanaged<CMSampleBuffer>.fromOpaque(element).release() // queue full: drop this picture
        }
    }
}
