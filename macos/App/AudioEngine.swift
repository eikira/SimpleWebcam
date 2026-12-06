import Foundation
import AVFoundation
import AudioToolbox
import CoreAudio
import CoreMedia
import ScreenCaptureKit

/// Values the window changes while the audio threads read them (plain values: a torn read of a Float cannot happen on this hardware).
final class AudioMix
{
    var micGain: Float = 1
    var micMute = false
    var overlayGain: Float = 1
    var overlayMute = false
    var duckOn = false
    var duckThr: Float = 0.08
    var duckTo: Float = 0.25
}

/// Linear resampler to 48 kHz for stereo audio of any sample rate; keeps its position between calls.
struct Resampler
{
    private var pos: Double = 0
    private var lastL: Float = 0, lastR: Float = 0

    /// Writes interleaved stereo at 48 kHz into `out` (returns frames). `l`/`r` hold `frames` samples at `rate`.
    mutating func process(l: UnsafePointer<Float>, r: UnsafePointer<Float>, frames: Int, rate: Double, out: inout [Float]) -> Int
    {
        out.removeAll(keepingCapacity: true)
        if frames == 0 { return 0 }
        if abs(rate - 48000) < 1
        {
            for i in 0..<frames { out.append(l[i]); out.append(r[i]) }
            return frames
        }
        let step = rate / 48000
        // position p is in input samples relative to the start of this buffer; sample -1 is the last one of the previous buffer
        // sample -1 is the last sample of the previous buffer, so the picture between two buffers has no seam
        var p = pos
        while p < Double(frames - 1)
        {
            let i = Int(floor(p))
            let f = Float(p - Double(i))
            let l0 = i >= 0 ? l[i] : lastL, r0 = i >= 0 ? r[i] : lastR
            let l1 = l[i + 1], r1 = r[i + 1]
            out.append(l0 + (l1 - l0) * f)
            out.append(r0 + (r1 - r0) * f)
            p += step
        }
        pos = p - Double(frames)
        lastL = l[frames - 1]
        lastR = r[frames - 1]
        return out.count / 2
    }
}

/// Real microphone + the sound of the overlay -> one mix -> VB-CABLE (the virtual microphone other apps listen to).
/// The overlay's sound is picked up with ScreenCaptureKit (audio of this app only).
final class AudioEngine: NSObject, SCStreamOutput, SCStreamDelegate
{
    struct Status
    {
        var micOk = false, overlayOk = false, cableOk = false
        var micPeak: Float = 0, overlayPeak: Float = 0
        var overlayLowered = false
        var overlayError = ""
        var micError = ""
    }

    let mix = AudioMix()
    private let micRing = AudioRing()
    private let ovRing = AudioRing()

    private var micEngine: AVAudioEngine?
    private var outEngine: AVAudioEngine?
    private var scStream: SCStream?
    private var micResampler = Resampler()
    private var scratch: [Float] = []
    private var micUID = ""
    private var status = Status()
    private let statusLock = NSLock()
    private var observers: [NSObjectProtocol] = []

    // render side (real-time thread): preallocated blocks
    private static let block = 2048
    private let bufMic = UnsafeMutablePointer<Float>.allocate(capacity: AudioEngine.block * 2)
    private let bufOv = UnsafeMutablePointer<Float>.allocate(capacity: AudioEngine.block * 2)
    private var duck = Duck()
    private var gMic: Float = 0, gOv: Float = 0
    private var peakMic: Float = 0, peakOv: Float = 0
    private var lowered = false

    deinit
    {
        bufMic.deallocate()
        bufOv.deallocate()
    }

    func getStatus() -> Status
    {
        statusLock.lock()
        defer { statusLock.unlock() }
        var s = status
        s.micPeak = peakMic
        s.overlayPeak = peakOv
        s.overlayLowered = lowered
        peakMic = 0
        peakOv = 0
        return s
    }

    private func update(_ f: (inout Status) -> Void)
    {
        statusLock.lock()
        f(&status)
        statusLock.unlock()
    }

    // MARK: start / stop

    func start(micUID: String)
    {
        self.micUID = micUID
        startOutput()
        startMic()
        startOverlayCapture()
        let nc = NotificationCenter.default
        observers.append(nc.addObserver(forName: .AVAudioEngineConfigurationChange, object: nil, queue: .main) { [weak self] _ in
            // a device changed (unplugged, other sample rate): start again after a moment
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.5) { self?.restartDevices() }
        })
    }

    func stop()
    {
        for o in observers { NotificationCenter.default.removeObserver(o) }
        observers.removeAll()
        stopMic()
        outEngine?.stop()
        outEngine = nil
        let s = scStream
        scStream = nil
        if let s = s { Task { try? await s.stopCapture() } }
    }

    func restartDevices()
    {
        stopMic()
        outEngine?.stop()
        outEngine = nil
        startOutput()
        startMic()
    }

    func setMic(uid: String)
    {
        micUID = uid
        stopMic()
        startMic()
    }

    // MARK: microphone

    private func startMic()
    {
        let engine = AVAudioEngine()
        let input = engine.inputNode
        if !micUID.isEmpty, let dev = AudioDevices.byUID(micUID)
        {
            do { try input.auAudioUnit.setDeviceID(dev.id) }
            catch { Log.write("audio: cannot select the microphone: \(error.localizedDescription)") }
        }
        let format = input.outputFormat(forBus: 0)
        guard format.sampleRate > 0, format.channelCount > 0 else
        {
            update { $0.micOk = false; $0.micError = "No microphone found, or no permission (System Settings \u{2192} Privacy & Security \u{2192} Microphone)." }
            return
        }
        micResampler = Resampler()
        micRing.reset()
        input.installTap(onBus: 0, bufferSize: 1024, format: format) { [weak self] buffer, _ in self?.micTap(buffer) }
        do
        {
            engine.prepare()
            try engine.start()
            micEngine = engine
            update { $0.micOk = true; $0.micError = "" }
            Log.write("audio: microphone running (\(Int(format.sampleRate)) Hz, \(format.channelCount) ch)")
        }
        catch
        {
            input.removeTap(onBus: 0)
            update { $0.micOk = false; $0.micError = error.localizedDescription }
            Log.write("audio: microphone failed: \(error.localizedDescription)")
        }
    }

    private func stopMic()
    {
        micEngine?.inputNode.removeTap(onBus: 0)
        micEngine?.stop()
        micEngine = nil
        update { $0.micOk = false }
    }

    private func micTap(_ buffer: AVAudioPCMBuffer)
    {
        guard let data = buffer.floatChannelData else { return }
        let frames = Int(buffer.frameLength)
        let l = data[0]
        let r = buffer.format.channelCount > 1 ? data[1] : data[0]
        let n = micResampler.process(l: l, r: r, frames: frames, rate: buffer.format.sampleRate, out: &scratch)
        if n > 0 { scratch.withUnsafeBufferPointer { micRing.write($0.baseAddress!, frames: n) } }
    }

    // MARK: overlay sound (ScreenCaptureKit)

    private func startOverlayCapture()
    {
        Task {
            do
            {
                let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
                guard let display = content.displays.first else
                {
                    update { $0.overlayOk = false; $0.overlayError = "No display found." }
                    return
                }
                let mine = content.applications.filter { $0.bundleIdentifier == Bundle.main.bundleIdentifier }
                guard !mine.isEmpty else
                {
                    update { $0.overlayOk = false; $0.overlayError = "The app is not visible to the capture service yet." }
                    return
                }
                let filter = SCContentFilter(display: display, including: mine, exceptingWindows: [])
                let cfg = SCStreamConfiguration()
                cfg.capturesAudio = true
                cfg.sampleRate = 48000
                cfg.channelCount = 2
                cfg.excludesCurrentProcessAudio = false
                cfg.width = 2
                cfg.height = 2
                cfg.minimumFrameInterval = CMTime(value: 1, timescale: 1)
                let s = SCStream(filter: filter, configuration: cfg, delegate: self)
                try s.addStreamOutput(self, type: .audio, sampleHandlerQueue: DispatchQueue(label: "simplewebcam.overlayaudio", qos: .userInteractive))
                try await s.startCapture()
                scStream = s
                update { $0.overlayOk = true; $0.overlayError = "" }
                Log.write("audio: overlay sound capture running")
            }
            catch
            {
                update { $0.overlayOk = false; $0.overlayError = "Overlay sound: allow SimpleWebcam under Privacy & Security \u{2192} Screen & System Audio Recording, then restart the app. (\(error.localizedDescription))" }
                Log.write("audio: overlay capture failed: \(error.localizedDescription)")
            }
        }
    }

    func stream(_ stream: SCStream, didStopWithError error: Error)
    {
        update { $0.overlayOk = false; $0.overlayError = error.localizedDescription }
        Log.write("audio: overlay capture stopped: \(error.localizedDescription)")
    }

    func stream(_ stream: SCStream, didOutputSampleBuffer sampleBuffer: CMSampleBuffer, of type: SCStreamOutputType)
    {
        guard type == .audio, sampleBuffer.isValid, let fd = CMSampleBufferGetFormatDescription(sampleBuffer),
              let asbd = CMAudioFormatDescriptionGetStreamBasicDescription(fd)?.pointee else { return }
        let frames = CMSampleBufferGetNumSamples(sampleBuffer)
        if frames <= 0 { return }

        var sizeNeeded = 0
        CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(sampleBuffer, bufferListSizeNeededOut: &sizeNeeded, bufferListOut: nil, bufferListSize: 0,
                                                                blockBufferAllocator: nil, blockBufferMemoryAllocator: nil, flags: 0, blockBufferOut: nil)
        if sizeNeeded == 0 { return }
        let raw = UnsafeMutableRawPointer.allocate(byteCount: sizeNeeded, alignment: 16)
        defer { raw.deallocate() }
        let abl = raw.assumingMemoryBound(to: AudioBufferList.self)
        var block: CMBlockBuffer?
        defer { withExtendedLifetime(block) {} } // the audio memory belongs to this block buffer
        let st = CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(sampleBuffer, bufferListSizeNeededOut: nil, bufferListOut: abl, bufferListSize: sizeNeeded,
                                                                         blockBufferAllocator: nil, blockBufferMemoryAllocator: nil,
                                                                         flags: kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment, blockBufferOut: &block)
        guard st == noErr else { return }
        let list = UnsafeMutableAudioBufferListPointer(abl)
        let channels = Int(asbd.mChannelsPerFrame)
        let planar = (asbd.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0
        guard asbd.mBitsPerChannel == 32, (asbd.mFormatFlags & kAudioFormatFlagIsFloat) != 0, channels >= 1 else { return }

        var out = [Float](repeating: 0, count: frames * 2)
        if planar
        {
            guard let l = list[0].mData?.assumingMemoryBound(to: Float.self) else { return }
            let r = (list.count > 1 ? list[1].mData?.assumingMemoryBound(to: Float.self) : nil) ?? l
            for i in 0..<frames { out[i * 2] = l[i]; out[i * 2 + 1] = r[i] }
        }
        else
        {
            guard let p = list[0].mData?.assumingMemoryBound(to: Float.self) else { return }
            for i in 0..<frames
            {
                out[i * 2] = p[i * channels]
                out[i * 2 + 1] = p[i * channels + (channels > 1 ? 1 : 0)]
            }
        }
        out.withUnsafeBufferPointer { ovRing.write($0.baseAddress!, frames: frames) }
    }

    // MARK: output (the mix into VB-CABLE)

    private func startOutput()
    {
        guard let cable = AudioDevices.cableOutput() else
        {
            update { $0.cableOk = false }
            return
        }
        let engine = AVAudioEngine()
        let format = AVAudioFormat(commonFormat: .pcmFormatFloat32, sampleRate: 48000, channels: 2, interleaved: false)!
        let source = AVAudioSourceNode(format: format) { [unowned self] _, _, frameCount, abl -> OSStatus in
            self.render(Int(frameCount), abl)
            return noErr
        }
        engine.attach(source)
        engine.connect(source, to: engine.mainMixerNode, format: format)
        do { try engine.outputNode.auAudioUnit.setDeviceID(cable.id) }
        catch
        {
            Log.write("audio: cannot select VB-CABLE: \(error.localizedDescription)")
            update { $0.cableOk = false }
            return
        }
        do
        {
            engine.prepare()
            try engine.start()
            outEngine = engine
            update { $0.cableOk = true }
            Log.write("audio: playing the mix into \(cable.name)")
        }
        catch
        {
            update { $0.cableOk = false }
            Log.write("audio: output failed: \(error.localizedDescription)")
        }
    }

    /// Real-time callback: no allocation, no locks other than the rings'.
    private func render(_ frames: Int, _ abl: UnsafeMutablePointer<AudioBufferList>)
    {
        let list = UnsafeMutableAudioBufferListPointer(abl)
        guard list.count >= 2, let lp = list[0].mData?.assumingMemoryBound(to: Float.self), let rp = list[1].mData?.assumingMemoryBound(to: Float.self) else
        {
            for b in list { if let d = b.mData { memset(d, 0, Int(b.mDataByteSize)) } }
            return
        }
        var done = 0
        while done < frames
        {
            let n = min(frames - done, AudioEngine.block)
            mixBlock(n, left: lp + done, right: rp + done)
            done += n
        }
    }

    private func mixBlock(_ n: Int, left: UnsafeMutablePointer<Float>, right: UnsafeMutablePointer<Float>)
    {
        micRing.read(bufMic, frames: n)
        ovRing.read(bufOv, frames: n)
        let tm: Float = mix.micMute ? 0 : mix.micGain
        let to: Float = mix.overlayMute ? 0 : mix.overlayGain
        let doDuck = mix.duckOn && !mix.micMute
        let dp = DuckParams(thr: mix.duckThr, low: mix.duckTo)
        var pm: Float = 0, po: Float = 0
        for i in 0..<n
        {
            let k = Float(i + 1) / Float(n) // short ramp to the new value, no clicks
            let g1 = gMic + (tm - gMic) * k
            var g2 = gOv + (to - gOv) * k
            let a0 = bufMic[i * 2], a1 = bufMic[i * 2 + 1]
            g2 *= duckStep(&duck, dp, level: max(abs(a0), abs(a1)), active: doDuck)
            let v0 = a0 * g1 + bufOv[i * 2] * g2
            let v1 = a1 * g1 + bufOv[i * 2 + 1] * g2
            left[i] = max(-1, min(1, v0))
            right[i] = max(-1, min(1, v1))
            pm = max(pm, abs(a0), abs(a1))
            po = max(po, abs(bufOv[i * 2]), abs(bufOv[i * 2 + 1]))
        }
        gMic = tm
        gOv = to
        if pm > peakMic { peakMic = pm }
        if po > peakOv { peakOv = po }
        lowered = duck.g < 0.9
    }
}
