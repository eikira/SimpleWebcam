import AppKit
import AVFoundation
import ServiceManagement
import UniformTypeIdentifiers

final class MainWindowController: NSObject, NSWindowDelegate
{
    let window: NSWindow
    private let overlay: Overlay
    private let audio: AudioEngine
    private let pipeline: VideoPipeline
    private let capture = CameraCapture()
    private let extensions = ExtensionManager()
    private let s = Settings.shared

    // controls
    private let camPopup = NSPopUpButton(frame: .zero, pullsDown: false)
    private let modePopup = NSPopUpButton(frame: .zero, pullsDown: false)
    private let outPopup = NSPopUpButton(frame: .zero, pullsDown: false)
    private let overlayField = NSTextField()
    private var overlayCheck: NSButton!
    private var interactButton: NSButton!
    private let micPopup = NSPopUpButton(frame: .zero, pullsDown: false)
    private let micLevelLabel = UI.label("", secondary: true)
    private var micSlider: NSSlider!, ovSlider: NSSlider!
    private var micMute: NSButton!, ovMute: NSButton!
    private let micMeter = NSLevelIndicator()
    private let ovMeter = NSLevelIndicator()
    private let audioNote = UI.label("", secondary: true)
    private let statusLabel = UI.label("")
    private var installCameraButton: NSButton!
    private var installCableButton: NSButton!
    private var autostart: NSButton!

    // state
    private var cameras: [CameraInfo] = []
    private var modes: [CameraMode] = []
    private var mics: [AudioDevice] = []
    private var currentCamera: CameraInfo?
    private var cameraError = ""
    private var retryAt = Date.distantPast
    private var loading = true
    private var interact: InteractWindow?
    private var extensionMessage = ""
    private var timer: Timer?
    private static let outputs: [(Int, Int)] = Const.formats.map { (Int($0.width), Int($0.height)) }

    init(overlay: Overlay, audio: AudioEngine, pipeline: VideoPipeline)
    {
        self.overlay = overlay
        self.audio = audio
        self.pipeline = pipeline
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 620, height: 600), styleMask: [.titled, .closable, .miniaturizable], backing: .buffered, defer: false)
        super.init()
        window.title = "SimpleWebcam"
        window.isReleasedWhenClosed = false
        window.delegate = self
        build()
        extensions.onMessage = { [weak self] m in
            self?.extensionMessage = m
            self?.refreshStatus()
        }
        capture.onFrame = { [weak pipeline] px in pipeline?.pushCamera(px) }
        loadSettings()
        loading = false
        refreshCameras()
        refreshMics()
        applyOverlay()
        refreshStatus()
        timer = Timer.scheduledTimer(withTimeInterval: 1.0, repeats: true) { [weak self] _ in self?.poll() }
        window.center()
    }

    // MARK: layout

    private func build()
    {
        let version = UI.label("Version \(Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "")  \u{2022}  Open source, MIT License", secondary: true, size: 11)

        overlayField.placeholderString = "https://\u{2026}  or  /path/to/page.html"
        overlayField.target = nil
        overlayField.onAction { [weak self] in self?.overlayChanged() }
        overlayCheck = UI.check("Show overlay") { [weak self] in self?.overlayChanged() }
        interactButton = UI.button("Interact") { [weak self] in self?.toggleInteract() }
        let browse = UI.button("Browse\u{2026}") { [weak self] in self?.browse() }
        let reload = UI.button("Reload") { [weak self] in self?.overlay.reload() }

        camPopup.onAction { [weak self] in self?.cameraChosen() }
        modePopup.onAction { [weak self] in self?.modeChosen() }
        outPopup.onAction { [weak self] in self?.outputChosen() }
        micPopup.onAction { [weak self] in self?.micChosen() }
        for (w, h) in MainWindowController.outputs { outPopup.addItem(withTitle: "\(w) \u{00D7} \(h), \(Const.fps) fps") }

        micSlider = UI.slider(0, 100) { [weak self] in self?.audioChanged() }
        ovSlider = UI.slider(0, 100) { [weak self] in self?.audioChanged() }
        micMute = UI.check("Mute") { [weak self] in self?.audioChanged() }
        ovMute = UI.check("Mute") { [weak self] in self?.audioChanged() }
        for m in [micMeter, ovMeter]
        {
            m.levelIndicatorStyle = .continuousCapacity
            m.minValue = 0
            m.maxValue = 1
            m.warningValue = 0.85
            m.criticalValue = 0.97
        }

        installCameraButton = UI.button("Install camera\u{2026}") { [weak self] in self?.extensions.activate() }
        installCableButton = UI.button("Install VB-CABLE\u{2026}") { [weak self] in self?.installCable() }
        let settingsButton = UI.button("Settings\u{2026}") { [weak self] in self?.showSettings() }
        let hide = UI.button("Hide") { [weak self] in self?.window.orderOut(nil) }
        let quit = UI.button("Quit") { NSApp.terminate(nil) }
        autostart = UI.check("Start with login") { [weak self] in self?.autostartChanged() }

        let camRow = UI.column([UI.label("Input device"), camPopup])
        let modeRow = UI.column([UI.label("Resolution"), modePopup])
        let top = NSStackView(views: [camRow, modeRow])
        top.orientation = .horizontal
        top.distribution = .fillEqually
        top.alignment = .top
        top.spacing = 16

        overlayField.setContentHuggingPriority(.defaultLow, for: .horizontal)
        let overlayRow = UI.row([overlayField, browse])
        let overlayButtons = UI.row([overlayCheck, interactButton, reload])

        let micRow = UI.row([UI.label("Your microphone"), micPopup, micLevelLabel])
        let gridRow1: [NSView] = [UI.label("Microphone"), micSlider, micMute, micMeter]
        let gridRow2: [NSView] = [UI.label("Overlay"), ovSlider, ovMute, ovMeter]
        let grid = NSGridView(views: [gridRow1, gridRow2])
        grid.columnSpacing = 10
        grid.rowSpacing = 8
        micSlider.widthAnchor.constraint(equalToConstant: 220).isActive = true
        ovSlider.widthAnchor.constraint(equalToConstant: 220).isActive = true
        micMeter.widthAnchor.constraint(equalToConstant: 80).isActive = true
        ovMeter.widthAnchor.constraint(equalToConstant: 80).isActive = true

        statusLabel.font = NSFont.monospacedSystemFont(ofSize: 11, weight: .regular)
        statusLabel.preferredMaxLayoutWidth = 560
        audioNote.preferredMaxLayoutWidth = 560

        let buttons = UI.row([installCameraButton, installCableButton, NSView(), settingsButton, hide, quit])
        let bottom = UI.row([autostart, NSView(), version])

        let stack = UI.column([
            top,
            UI.label("SimpleWebcam output"), outPopup,
            UI.label("Overlay (web address or file)"), overlayRow, overlayButtons,
            micRow, grid, audioNote,
            statusLabel,
            buttons, bottom,
        ], spacing: 10)
        stack.edgeInsets = NSEdgeInsets(top: 16, left: 16, bottom: 14, right: 16)
        for v in [top, overlayRow, micRow, buttons, bottom] { v.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -32).isActive = true }
        stack.translatesAutoresizingMaskIntoConstraints = false

        let content = NSView()
        content.addSubview(stack)
        NSLayoutConstraint.activate([
            stack.leadingAnchor.constraint(equalTo: content.leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            stack.topAnchor.constraint(equalTo: content.topAnchor),
            stack.bottomAnchor.constraint(equalTo: content.bottomAnchor),
            content.widthAnchor.constraint(equalToConstant: 620),
        ])
        window.contentView = content
        window.setContentSize(content.fittingSize)
    }

    // MARK: settings load / save

    private func loadSettings()
    {
        overlayField.stringValue = s.overlaySource
        overlayCheck.state = s.overlayEnabled ? .on : .off
        micSlider.integerValue = s.micLevel
        ovSlider.integerValue = s.overlayLevel
        micMute.state = s.micMute ? .on : .off
        ovMute.state = s.overlayMute ? .on : .off
        outPopup.selectItem(at: min(max(s.outputSize, 0), MainWindowController.outputs.count - 1))
        autostart.state = SMAppService.mainApp.status == .enabled ? .on : .off
        let m = audio.mix
        m.duckOn = s.duckOn
        m.duckThr = Float(min(max(s.duckThreshold, 1), 80)) / 100
        m.duckTo = Float(min(max(s.duckTo, 0), 90)) / 100
        applyAudio()
        outputChosen()
    }

    private func applyAudio()
    {
        let m = audio.mix
        m.micGain = Float(micSlider.integerValue) / 100
        m.overlayGain = Float(ovSlider.integerValue) / 100
        m.micMute = micMute.state == .on
        m.overlayMute = ovMute.state == .on
    }

    private func audioChanged()
    {
        if loading { return }
        applyAudio()
        s.micLevel = micSlider.integerValue
        s.overlayLevel = ovSlider.integerValue
        s.micMute = micMute.state == .on
        s.overlayMute = ovMute.state == .on
    }

    private func saveDucking()
    {
        let m = audio.mix
        s.duckOn = m.duckOn
        s.duckThreshold = Int(m.duckThr * 100 + 0.5)
        s.duckTo = Int(m.duckTo * 100 + 0.5)
    }

    // MARK: camera

    private func refreshCameras()
    {
        cameras = CameraCapture.cameras()
        camPopup.removeAllItems()
        for c in cameras { camPopup.addItem(withTitle: c.name) }
        if let i = cameras.firstIndex(where: { $0.uid == s.camera }) { camPopup.selectItem(at: i) }
        if cameras.isEmpty
        {
            capture.stop()
            pipeline.setCameraActive(false)
            modePopup.removeAllItems()
            currentCamera = nil
            return
        }
        cameraChosen()
    }

    private func cameraChosen()
    {
        let i = camPopup.indexOfSelectedItem
        guard i >= 0, i < cameras.count else { return }
        let cam = cameras[i]
        currentCamera = cam
        s.camera = cam.uid
        modes = CameraCapture.modes(uid: cam.uid)
        modePopup.removeAllItems()
        for m in modes { modePopup.addItem(withTitle: m.label) }
        // default: the largest mode up to 1920 x 1080 with at least 29 fps, unless one was saved
        var pick = modes.firstIndex { $0.width * $0.height <= 1920 * 1080 && $0.fps >= 29 } ?? 0
        let saved = UserDefaults.standard.string(forKey: "Mode/" + cam.uid) ?? ""
        if let j = modes.firstIndex(where: { $0.key == saved }) { pick = j }
        if !modes.isEmpty { modePopup.selectItem(at: pick) }
        startCamera()
    }

    private func modeChosen()
    {
        let i = modePopup.indexOfSelectedItem
        guard let cam = currentCamera, i >= 0, i < modes.count else { return }
        UserDefaults.standard.set(modes[i].key, forKey: "Mode/" + cam.uid)
        startCamera()
    }

    private func startCamera()
    {
        capture.stop()
        let i = modePopup.indexOfSelectedItem
        guard let cam = currentCamera, i >= 0, i < modes.count else
        {
            pipeline.setCameraActive(false)
            return
        }
        AVCaptureDevice.requestAccess(for: .video) { [weak self] granted in
            DispatchQueue.main.async {
                guard let self = self else { return }
                if !granted
                {
                    self.cameraError = "No permission: System Settings \u{2192} Privacy & Security \u{2192} Camera."
                    self.pipeline.setCameraActive(false)
                    return
                }
                if self.capture.start(uid: cam.uid, mode: self.modes[i])
                {
                    self.cameraError = ""
                    self.pipeline.setCameraActive(true)
                }
                else
                {
                    self.cameraError = self.capture.lastError
                    Log.write("camera: \(self.cameraError)")
                    self.pipeline.setCameraActive(false)
                    self.retryAt = Date().addingTimeInterval(3)
                }
            }
        }
    }

    private func outputChosen()
    {
        let i = min(max(outPopup.indexOfSelectedItem, 0), MainWindowController.outputs.count - 1)
        pipeline.setOutput(width: MainWindowController.outputs[i].0, height: MainWindowController.outputs[i].1)
        if !loading { s.outputSize = i }
    }

    // MARK: overlay

    private func overlayChanged()
    {
        if loading { return }
        s.overlaySource = overlayField.stringValue
        s.overlayEnabled = overlayCheck.state == .on
        applyOverlay()
    }

    private func applyOverlay()
    {
        let on = overlayCheck.state == .on && !overlayField.stringValue.trimmingCharacters(in: .whitespaces).isEmpty
        overlay.set(source: overlayField.stringValue, enabled: on)
        pipeline.setOverlayShown(on)
    }

    private func browse()
    {
        let p = NSOpenPanel()
        p.allowedContentTypes = [.html]
        p.canChooseDirectories = false
        p.allowsMultipleSelection = false
        p.message = "Choose the overlay page"
        guard p.runModal() == .OK, let url = p.url else { return }
        overlayField.stringValue = url.path
        overlayCheck.state = .on
        overlayChanged()
    }

    private func toggleInteract()
    {
        if let w = interact, w.isVisible
        {
            w.close()
            return
        }
        let w = InteractWindow(overlay: overlay)
        w.onClose = { [weak self] in
            self?.interactButton.title = "Interact"
            self?.interact = nil
        }
        interact = w
        w.makeKeyAndOrderFront(nil)
        interactButton.title = "Stop interacting"
    }

    // MARK: microphone

    private func refreshMics()
    {
        let list = AudioDevices.microphones()
        if list.map({ $0.uid }) == mics.map({ $0.uid }), micPopup.numberOfItems > 0 { return }
        mics = list
        micPopup.removeAllItems()
        micPopup.addItem(withTitle: "System default microphone")
        for m in mics { micPopup.addItem(withTitle: m.name) }
        if let i = mics.firstIndex(where: { $0.uid == s.micDevice }) { micPopup.selectItem(at: i + 1) }
    }

    private func micChosen()
    {
        let i = micPopup.indexOfSelectedItem
        let uid = i > 0 && i <= mics.count ? mics[i - 1].uid : ""
        s.micDevice = uid
        if !loading { audio.setMic(uid: uid) }
    }

    var selectedMicUID: String
    {
        let i = micPopup.indexOfSelectedItem
        return i > 0 && i <= mics.count ? mics[i - 1].uid : ""
    }

    private func installCable()
    {
        if let pkg = Bundle.main.url(forResource: "vb-cable-installer", withExtension: "pkg", subdirectory: "VBCable")
        {
            NSWorkspace.shared.open(pkg)
        }
        else
        {
            let a = NSAlert()
            a.messageText = "VB-CABLE is not part of this build"
            a.informativeText = "Install VB-CABLE from vb-audio.com, then restart SimpleWebcam."
            a.runModal()
        }
    }

    // MARK: status

    private func poll()
    {
        refreshMics()
        if currentCamera != nil, !capture.running, Date() >= retryAt
        {
            retryAt = Date().addingTimeInterval(3)
            startCamera()
        }
        refreshStatus()
    }

    private func refreshStatus()
    {
        let st = pipeline.getStats()
        let a = audio.getStatus()
        micMeter.doubleValue = Double(min(1, a.micPeak))
        ovMeter.doubleValue = Double(min(1, a.overlayPeak))

        let cameraInstalled = SinkClient.cameraInstalled()
        let cableFound = AudioDevices.cableOutput() != nil
        installCameraButton.isHidden = cameraInstalled
        installCableButton.isHidden = cableFound

        var lines: [String] = []
        if !cameraInstalled { lines.append("\u{26A0} The virtual camera is not installed yet. Click \u{201C}Install camera\u{2026}\u{201D}." + (extensionMessage.isEmpty ? "" : "\n   " + extensionMessage)) }
        else if st.connected { lines.append("\u{25CF} Camera \u{201C}SimpleWebcam\u{201D} is on: \(Int(st.outFps.rounded())) fps") }
        else { lines.append("\u{25CB} Connecting to the camera\u{2026}") }
        if !cameraError.isEmpty { lines.append("Input: " + cameraError) }
        else if currentCamera == nil { lines.append("No camera found: a dark card is sent") }
        else if capture.running { lines.append("Input: \(Int(st.inFps.rounded())) fps from the device") }
        lines.append(overlayCheck.state == .on ? "Overlay: on" : "Overlay: off")
        if !a.micOk { lines.append("Microphone: " + (a.micError.isEmpty ? "starting\u{2026}" : a.micError)) }
        if !cableFound { lines.append("\u{26A0} VB-CABLE is not installed: the virtual microphone is missing. Click \u{201C}Install VB-CABLE\u{2026}\u{201D}.") }
        else if !a.cableOk { lines.append("Virtual microphone: not running") }
        if overlayCheck.state == .on && !a.overlayOk && !a.overlayError.isEmpty { lines.append(a.overlayError) }
        statusLabel.stringValue = lines.joined(separator: "\n")

        audioNote.stringValue = cableFound
            ? "In your video app choose the camera \u{201C}SimpleWebcam\u{201D} and the microphone \u{201C}VB-Cable\u{201D}. The overlay also plays on your speakers; the sliders above only change what the virtual microphone carries."
            : "The virtual microphone is VB-CABLE: install it with the button below, then choose \u{201C}VB-Cable\u{201D} as the microphone in your video app."
    }

    private func autostartChanged()
    {
        do
        {
            if autostart.state == .on { try SMAppService.mainApp.register() }
            else { try SMAppService.mainApp.unregister() }
        }
        catch { Log.write("autostart: \(error.localizedDescription)") }
    }

    private func showSettings()
    {
        SettingsWindow.show(audio: audio, parent: window) { [weak self] in self?.saveDucking() }
    }

    func windowShouldClose(_ sender: NSWindow) -> Bool
    {
        sender.orderOut(nil)
        return false
    }

    func shutdown()
    {
        timer?.invalidate()
        capture.stop()
        interact?.close()
    }
}
