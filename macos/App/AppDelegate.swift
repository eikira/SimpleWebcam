import AppKit
import AVFoundation

final class AppDelegate: NSObject, NSApplicationDelegate
{
    private var overlay: Overlay!
    private var audio: AudioEngine!
    private var pipeline: VideoPipeline!
    private var main: MainWindowController!
    private var statusItem: NSStatusItem?

    func applicationDidFinishLaunching(_ notification: Notification)
    {
        // one instance only: a second start brings the first one forward
        let bundleID = Bundle.main.bundleIdentifier ?? Const.appBundleID
        if let other = NSRunningApplication.runningApplications(withBundleIdentifier: bundleID).first(where: { $0 != NSRunningApplication.current })
        {
            other.activate(options: [])
            NSApp.terminate(nil)
            return
        }

        Log.write("SimpleWebcam starting")
        Log.cleanup(keepDays: Settings.shared.logKeepDays)
        overlay = Overlay()
        audio = AudioEngine()
        pipeline = VideoPipeline(overlay: overlay)
        main = MainWindowController(overlay: overlay, audio: audio, pipeline: pipeline)
        pipeline.start()
        makeMenus()
        makeStatusItem()

        AVCaptureDevice.requestAccess(for: .audio) { [weak self] _ in
            DispatchQueue.main.async {
                guard let self = self else { return }
                self.audio.start(micUID: self.main.selectedMicUID)
            }
        }

        if !CommandLine.arguments.contains("--tray") { main.window.makeKeyAndOrderFront(nil) }
        NSApp.activate(ignoringOtherApps: true)
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { false }

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool
    {
        main?.window.makeKeyAndOrderFront(nil)
        return true
    }

    func applicationWillTerminate(_ notification: Notification)
    {
        Log.write("SimpleWebcam quitting")
        main?.shutdown()
        pipeline?.stop()
        audio?.stop()
    }

    private func makeStatusItem()
    {
        let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        if let icon = NSApp.applicationIconImage.copy() as? NSImage
        {
            icon.size = NSSize(width: 18, height: 18)
            item.button?.image = icon
        }
        else { item.button?.title = "SW" }
        let menu = NSMenu()
        let open = NSMenuItem(title: "Open SimpleWebcam", action: #selector(openWindow), keyEquivalent: "")
        open.target = self
        menu.addItem(open)
        menu.addItem(.separator())
        menu.addItem(NSMenuItem(title: "Quit", action: #selector(NSApplication.terminate(_:)), keyEquivalent: ""))
        item.menu = menu
        statusItem = item
    }

    @objc private func openWindow()
    {
        main.window.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps: true)
    }

    private func makeMenus()
    {
        let bar = NSMenu()
        let appItem = NSMenuItem()
        let appMenu = NSMenu()
        appMenu.addItem(NSMenuItem(title: "Hide SimpleWebcam", action: #selector(NSApplication.hide(_:)), keyEquivalent: "h"))
        appMenu.addItem(.separator())
        appMenu.addItem(NSMenuItem(title: "Quit SimpleWebcam", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q"))
        appItem.submenu = appMenu
        bar.addItem(appItem)

        // the Edit menu makes copy and paste work in the text field
        let editItem = NSMenuItem()
        let edit = NSMenu(title: "Edit")
        edit.addItem(NSMenuItem(title: "Cut", action: #selector(NSText.cut(_:)), keyEquivalent: "x"))
        edit.addItem(NSMenuItem(title: "Copy", action: #selector(NSText.copy(_:)), keyEquivalent: "c"))
        edit.addItem(NSMenuItem(title: "Paste", action: #selector(NSText.paste(_:)), keyEquivalent: "v"))
        edit.addItem(NSMenuItem(title: "Select All", action: #selector(NSText.selectAll(_:)), keyEquivalent: "a"))
        editItem.submenu = edit
        bar.addItem(editItem)
        NSApp.mainMenu = bar
    }
}
