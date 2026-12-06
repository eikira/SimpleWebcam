import AppKit
import CoreImage

/// Shows the overlay as the video sees it (on a checkerboard) and passes mouse clicks to the page.
final class InteractView: NSView
{
    private let overlay: Overlay
    private let ci = CIContext()
    private var timer: Timer?

    init(overlay: Overlay)
    {
        self.overlay = overlay
        super.init(frame: NSRect(x: 0, y: 0, width: 960, height: 540))
        timer = Timer.scheduledTimer(withTimeInterval: 1.0 / 15.0, repeats: true) { [weak self] _ in self?.needsDisplay = true }
    }

    required init?(coder: NSCoder) { fatalError("not used") }

    deinit { timer?.invalidate() }

    override var isFlipped: Bool { true }

    override func updateTrackingAreas()
    {
        super.updateTrackingAreas()
        for a in trackingAreas { removeTrackingArea(a) }
        addTrackingArea(NSTrackingArea(rect: .zero, options: [.mouseMoved, .activeInKeyWindow, .inVisibleRect], owner: self, userInfo: nil))
    }

    override func draw(_ dirtyRect: NSRect)
    {
        let cell: CGFloat = 16
        var y: CGFloat = 0
        var row = 0
        while y < bounds.height
        {
            var x: CGFloat = 0
            var col = 0
            while x < bounds.width
            {
                ((row + col) % 2 == 0 ? NSColor(white: 0.30, alpha: 1) : NSColor(white: 0.22, alpha: 1)).setFill()
                NSRect(x: x, y: y, width: cell, height: cell).fill()
                x += cell
                col += 1
            }
            y += cell
            row += 1
        }
        if let img = overlay.latest(), let cg = ci.createCGImage(img, from: img.extent)
        {
            NSImage(cgImage: cg, size: bounds.size).draw(in: bounds, from: .zero, operation: .sourceOver, fraction: 1, respectFlipped: true, hints: nil)
        }
    }

    private func page(_ e: NSEvent) -> CGPoint
    {
        let p = convert(e.locationInWindow, from: nil)
        return CGPoint(x: p.x / max(1, bounds.width) * CGFloat(Overlay.width), y: p.y / max(1, bounds.height) * CGFloat(Overlay.height))
    }

    override func mouseDown(with e: NSEvent) { overlay.mouse(.leftMouseDown, at: page(e), clickCount: max(1, e.clickCount)) }
    override func mouseUp(with e: NSEvent) { overlay.mouse(.leftMouseUp, at: page(e), clickCount: max(1, e.clickCount)) }
    override func mouseDragged(with e: NSEvent) { overlay.mouse(.leftMouseDragged, at: page(e)) }
    override func mouseMoved(with e: NSEvent) { overlay.mouse(.mouseMoved, at: page(e)) }
}

final class InteractWindow: NSWindow
{
    var onClose: (() -> Void)?

    init(overlay: Overlay)
    {
        super.init(contentRect: NSRect(x: 0, y: 0, width: 960, height: 540), styleMask: [.titled, .closable, .resizable, .miniaturizable], backing: .buffered, defer: false)
        title = "Overlay \u{2013} click here to use it"
        contentView = InteractView(overlay: overlay)
        contentAspectRatio = NSSize(width: 16, height: 9)
        isReleasedWhenClosed = false
        center()
    }

    override func close()
    {
        super.close()
        onClose?()
    }
}
