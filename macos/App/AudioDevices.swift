import Foundation
import CoreAudio

struct AudioDevice
{
    let id: AudioObjectID
    let name: String
    let uid: String
}

/// Lists Core Audio devices and finds the VB-CABLE virtual device.
enum AudioDevices
{
    private static func address(_ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) -> AudioObjectPropertyAddress
    {
        AudioObjectPropertyAddress(mSelector: selector, mScope: scope, mElement: kAudioObjectPropertyElementMain)
    }

    private static func string(_ id: AudioObjectID, _ selector: AudioObjectPropertySelector) -> String?
    {
        var addr = address(selector)
        var cf: Unmanaged<CFString>?
        var size = UInt32(MemoryLayout<Unmanaged<CFString>?>.size)
        let st = AudioObjectGetPropertyData(id, &addr, 0, nil, &size, &cf)
        guard st == noErr, let value = cf else { return nil }
        return value.takeRetainedValue() as String
    }

    private static func channels(_ id: AudioObjectID, input: Bool) -> Int
    {
        var addr = address(kAudioDevicePropertyStreamConfiguration, scope: input ? kAudioObjectPropertyScopeInput : kAudioObjectPropertyScopeOutput)
        var size: UInt32 = 0
        guard AudioObjectGetPropertyDataSize(id, &addr, 0, nil, &size) == noErr, size > 0 else { return 0 }
        let raw = UnsafeMutableRawPointer.allocate(byteCount: Int(size), alignment: MemoryLayout<AudioBufferList>.alignment)
        defer { raw.deallocate() }
        guard AudioObjectGetPropertyData(id, &addr, 0, nil, &size, raw) == noErr else { return 0 }
        let list = UnsafeMutableAudioBufferListPointer(raw.assumingMemoryBound(to: AudioBufferList.self))
        return list.reduce(0) { $0 + Int($1.mNumberChannels) }
    }

    static func all() -> [AudioObjectID]
    {
        var addr = address(kAudioHardwarePropertyDevices)
        var size: UInt32 = 0
        guard AudioObjectGetPropertyDataSize(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size) == noErr, size > 0 else { return [] }
        var ids = [AudioObjectID](repeating: 0, count: Int(size) / MemoryLayout<AudioObjectID>.size)
        guard AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size, &ids) == noErr else { return [] }
        return ids
    }

    static func isCable(_ d: AudioDevice) -> Bool
    {
        let n = (d.name + " " + d.uid).lowercased()
        return n.contains("vb-cable") || n.contains("vbcable") || n.contains("vb cable")
    }

    private static func devices(input: Bool) -> [AudioDevice]
    {
        all().compactMap { id in
            guard channels(id, input: input) > 0, let name = string(id, kAudioObjectPropertyName), let uid = string(id, kAudioDevicePropertyDeviceUID) else { return nil }
            return AudioDevice(id: id, name: name, uid: uid)
        }
    }

    /// Real microphones (the virtual cable and our own devices are left out).
    static func microphones() -> [AudioDevice] { devices(input: true).filter { !isCable($0) && !$0.name.lowercased().contains("simplewebcam") } }

    /// The VB-CABLE playback side: what we write the mix into.
    static func cableOutput() -> AudioDevice? { devices(input: false).first(where: isCable) }

    static func defaultInput() -> AudioDevice?
    {
        var addr = address(kAudioHardwarePropertyDefaultInputDevice)
        var id = AudioObjectID(0)
        var size = UInt32(MemoryLayout<AudioObjectID>.size)
        guard AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size, &id) == noErr, id != 0,
              let name = string(id, kAudioObjectPropertyName), let uid = string(id, kAudioDevicePropertyDeviceUID) else { return nil }
        return AudioDevice(id: id, name: name, uid: uid)
    }

    static func byUID(_ uid: String) -> AudioDevice? { devices(input: true).first { $0.uid == uid } }
}
