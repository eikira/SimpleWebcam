import AppKit
import AVFoundation

/// Settings: logging, overlay ducking, requirements check.
enum SettingsWindow
{
    static func show(audio: AudioEngine, parent: NSWindow, saveDucking: @escaping () -> Void)
    {
        let s = Settings.shared
        let m = audio.mix

        // logging
        let logCheck = UI.check("Write a log file") {}
        logCheck.state = s.loggingEnabled ? .on : .off
        let days = NSPopUpButton(frame: .zero, pullsDown: false)
        let dayChoices = [(1, "1 day"), (3, "3 days"), (7, "7 days"), (30, "30 days"), (0, "Delete all old logs now")]
        for (_, t) in dayChoices { days.addItem(withTitle: t) }
        days.selectItem(at: dayChoices.firstIndex { $0.0 == s.logKeepDays } ?? 2)
        let openLogs = UI.button("Open log folder") {
            try? FileManager.default.createDirectory(at: Log.dir, withIntermediateDirectories: true)
            NSWorkspace.shared.open(Log.dir)
        }
        logCheck.onAction { s.loggingEnabled = logCheck.state == .on }
        days.onAction {
            let d = dayChoices[max(0, days.indexOfSelectedItem)].0
            if d == 0 { Log.cleanup(keepDays: 0); days.selectItem(at: 2) }
            else { s.logKeepDays = d; Log.cleanup(keepDays: d) }
        }

        // ducking
        let duckCheck = UI.check("Lower the overlay sound while I speak") {}
        duckCheck.state = m.duckOn ? .on : .off
        let thrValue = UI.label("", secondary: true), toValue = UI.label("", secondary: true)
        let thr = UI.slider(1, 80) {}
        let to = UI.slider(0, 90) {}
        thr.integerValue = Int(m.duckThr * 100 + 0.5)
        to.integerValue = Int(m.duckTo * 100 + 0.5)
        let live = UI.label("", secondary: true)
        func apply()
        {
            m.duckOn = duckCheck.state == .on
            m.duckThr = Float(thr.integerValue) / 100
            m.duckTo = Float(to.integerValue) / 100
            thrValue.stringValue = "\(thr.integerValue)%"
            toValue.stringValue = "\(to.integerValue)%"
            thr.isEnabled = m.duckOn
            to.isEnabled = m.duckOn
            saveDucking()
        }
        duckCheck.onAction(apply)
        thr.onAction(apply)
        to.onAction(apply)
        apply()
        for sl in [thr, to] { sl.widthAnchor.constraint(equalToConstant: 200).isActive = true }

        // requirements
        let req = UI.label("")
        req.font = NSFont.monospacedSystemFont(ofSize: 11, weight: .regular)
        func status(_ ok: Bool, _ text: String) -> String { (ok ? "\u{2713} " : "\u{2717} ") + text }
        func refresh()
        {
            let a = audio.getStatus()
            let cam = AVCaptureDevice.authorizationStatus(for: .video) == .authorized
            let mic = AVCaptureDevice.authorizationStatus(for: .audio) == .authorized
            req.stringValue = [
                status(SinkClient.cameraInstalled(), "Virtual camera \u{201C}SimpleWebcam\u{201D} installed"),
                status(AudioDevices.cableOutput() != nil, "VB-CABLE (virtual microphone) installed"),
                status(cam, "Camera permission"),
                status(mic, "Microphone permission"),
                status(a.overlayOk, "Overlay sound capture (Screen & System Audio Recording permission)"),
                status(a.cableOk, "Mix is playing into VB-CABLE"),
            ].joined(separator: "\n")
            let p = Int((min(1, a.micPeak) * 100).rounded())
            live.stringValue = "Microphone now: \(p)%  \u{2022}  overlay \(a.overlayLowered ? "lowered" : "normal")"
        }
        refresh()
        let timer = Timer(timeInterval: 0.2, repeats: true) { _ in refresh() }
        RunLoop.main.add(timer, forMode: .common)

        let stack = UI.column([
            UI.label("Logging").bolded(),
            UI.row([logCheck, days, openLogs]),
            UI.label("Overlay sound").bolded(),
            duckCheck,
            UI.row([UI.label("Trigger level"), thr, thrValue]),
            UI.row([UI.label("Lower to"), to, toValue]),
            live,
            UI.label("Requirements").bolded(),
            req,
            UI.button("About SimpleWebcam") {
                let a = NSAlert()
                a.messageText = "SimpleWebcam \(Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "")"
                a.informativeText = "A virtual webcam with an HTML overlay and a virtual microphone.\nOpen source, MIT License."
                a.runModal()
            },
        ], spacing: 8)
        stack.frame = NSRect(x: 0, y: 0, width: 480, height: stack.fittingSize.height)

        let alert = NSAlert()
        alert.messageText = "SimpleWebcam settings"
        alert.accessoryView = stack
        alert.addButton(withTitle: "Close")
        alert.beginSheetModal(for: parent) { _ in timer.invalidate() }
    }
}

private extension NSTextField
{
    func bolded() -> NSTextField
    {
        font = NSFont.boldSystemFont(ofSize: 12)
        return self
    }
}
