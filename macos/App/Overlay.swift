import Foundation
import AppKit
import WebKit
import CoreImage

/// The HTML overlay: a web page in a window nobody can see (fully transparent, click-through), photographed ~30 times a second.
final class Overlay: NSObject
{
    static let width = 1920
    static let height = 1080

    private let web: WKWebView
    private let window: NSWindow
    private var source = ""
    private var enabled = false
    private var busy = false
    private let lock = NSLock()
    private var latestImage: CIImage?
    private var timer: Timer?
    private var checkedAlpha = false
    var onPicture: (() -> Void)?

    override init()
    {
        let cfg = WKWebViewConfiguration()
        cfg.mediaTypesRequiringUserActionForPlayback = []
        let frame = NSRect(x: 0, y: 0, width: Overlay.width, height: Overlay.height)
        web = WKWebView(frame: frame, configuration: cfg)
        web.setValue(false, forKey: "drawsBackground") // transparent page background
        window = NSWindow(contentRect: frame, styleMask: [.borderless], backing: .buffered, defer: false)
        super.init()
        window.isOpaque = false
        window.backgroundColor = .clear
        window.hasShadow = false
        window.ignoresMouseEvents = true
        window.alphaValue = 0
        window.level = .normal
        window.collectionBehavior = [.stationary, .ignoresCycle, .canJoinAllSpaces]
        window.isReleasedWhenClosed = false
        window.contentView = web
        window.orderFrontRegardless()
    }

    /// A web address, or the path of a local .html file.
    static func url(for text: String) -> URL?
    {
        let t = text.trimmingCharacters(in: .whitespaces)
        if t.isEmpty { return nil }
        if t.lowercased().hasPrefix("http://") || t.lowercased().hasPrefix("https://") || t.lowercased().hasPrefix("file://") { return URL(string: t) }
        let path = (t as NSString).expandingTildeInPath
        if FileManager.default.fileExists(atPath: path) { return URL(fileURLWithPath: path) }
        return URL(string: "https://" + t)
    }

    func set(source: String, enabled: Bool)
    {
        let changed = source != self.source
        self.source = source
        self.enabled = enabled
        if !enabled || Overlay.url(for: source) == nil
        {
            web.loadHTMLString("", baseURL: nil)
            lock.lock(); latestImage = nil; lock.unlock()
            timer?.invalidate()
            timer = nil
            return
        }
        if changed || timer == nil { reload() }
    }

    func reload()
    {
        guard enabled, let url = Overlay.url(for: source) else { return }
        checkedAlpha = false
        if url.isFileURL { web.loadFileURL(url, allowingReadAccessTo: url.deletingLastPathComponent()) }
        else { web.load(URLRequest(url: url)) }
        if timer == nil
        {
            timer = Timer.scheduledTimer(withTimeInterval: 1.0 / 30.0, repeats: true) { [weak self] _ in self?.snapshot() }
        }
    }

    /// The newest picture of the page (nil when the overlay is off).
    func latest() -> CIImage?
    {
        lock.lock()
        defer { lock.unlock() }
        return latestImage
    }

    private func snapshot()
    {
        guard enabled, !busy else { return }
        busy = true
        let cfg = WKSnapshotConfiguration()
        cfg.rect = NSRect(x: 0, y: 0, width: Overlay.width, height: Overlay.height)
        cfg.snapshotWidth = NSNumber(value: Overlay.width)
        cfg.afterScreenUpdates = false
        web.takeSnapshot(with: cfg) { [weak self] image, _ in
            guard let self = self else { return }
            self.busy = false
            guard let image = image, let cg = image.cgImage(forProposedRect: nil, context: nil, hints: nil) else { return }
            if !self.checkedAlpha
            {
                self.checkedAlpha = true
                Log.write("overlay: first picture \(cg.width) x \(cg.height), alpha info \(cg.alphaInfo.rawValue)")
            }
            self.lock.lock()
            self.latestImage = CIImage(cgImage: cg)
            self.lock.unlock()
            self.onPicture?()
        }
    }

    // MARK: clicking into the page (Interact window)

    /// Sends a mouse event to the page. `point` is in page pixels from the top left.
    func mouse(_ type: NSEvent.EventType, at point: CGPoint, clickCount: Int = 1)
    {
        let location = NSPoint(x: point.x, y: CGFloat(Overlay.height) - point.y) // window coordinates: origin bottom left
        guard let e = NSEvent.mouseEvent(with: type, location: location, modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                                         windowNumber: window.windowNumber, context: nil, eventNumber: 0, clickCount: clickCount, pressure: type == .leftMouseUp ? 0 : 1)
        else { return }
        switch type
        {
        case .leftMouseDown: web.mouseDown(with: e)
        case .leftMouseUp: web.mouseUp(with: e)
        case .leftMouseDragged: web.mouseDragged(with: e)
        default: web.mouseMoved(with: e)
        }
    }
}
