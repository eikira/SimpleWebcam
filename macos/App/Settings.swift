import Foundation

/// Saved settings (UserDefaults). Audio levels are 0...100.
final class Settings
{
    static let shared = Settings()
    private let d = UserDefaults.standard

    private func value<T>(_ key: String, _ fallback: T) -> T { (d.object(forKey: key) as? T) ?? fallback }

    var camera: String { get { value("Camera", "") } set { d.set(newValue, forKey: "Camera") } }
    var cameraMode: String { get { value("CameraMode", "") } set { d.set(newValue, forKey: "CameraMode") } }
    var outputSize: Int { get { value("OutputSize", 0) } set { d.set(newValue, forKey: "OutputSize") } }
    var overlaySource: String { get { value("OverlaySource", "") } set { d.set(newValue, forKey: "OverlaySource") } }
    var overlayEnabled: Bool { get { value("OverlayEnabled", false) } set { d.set(newValue, forKey: "OverlayEnabled") } }
    var micDevice: String { get { value("MicDevice", "") } set { d.set(newValue, forKey: "MicDevice") } }

    var micLevel: Int { get { value("Audio/MicLevel", 100) } set { d.set(newValue, forKey: "Audio/MicLevel") } }
    var micMute: Bool { get { value("Audio/MicMute", false) } set { d.set(newValue, forKey: "Audio/MicMute") } }
    var overlayLevel: Int { get { value("Audio/OverlayLevel", 100) } set { d.set(newValue, forKey: "Audio/OverlayLevel") } }
    var overlayMute: Bool { get { value("Audio/OverlayMute", false) } set { d.set(newValue, forKey: "Audio/OverlayMute") } }

    var duckOn: Bool { get { value("Audio/DuckOn", false) } set { d.set(newValue, forKey: "Audio/DuckOn") } }
    var duckThreshold: Int { get { value("Audio/DuckThreshold", 8) } set { d.set(newValue, forKey: "Audio/DuckThreshold") } }
    var duckTo: Int { get { value("Audio/DuckTo", 25) } set { d.set(newValue, forKey: "Audio/DuckTo") } }

    var loggingEnabled: Bool { get { value("Logging/Enabled", false) } set { d.set(newValue, forKey: "Logging/Enabled") } }
    var logKeepDays: Int { get { value("Logging/KeepDays", 7) } set { d.set(newValue, forKey: "Logging/KeepDays") } }
    var trayHintShown: Bool { get { value("TrayHintShown", false) } set { d.set(newValue, forKey: "TrayHintShown") } }
}
