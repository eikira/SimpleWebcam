import AppKit
import ObjectiveC

private var actionKey: UInt8 = 0

final class ClosureTarget: NSObject
{
    let f: () -> Void
    init(_ f: @escaping () -> Void) { self.f = f }
    @objc func fire(_ sender: Any?) { f() }
}

extension NSControl
{
    /// Runs `f` when the control is used (instead of target/action boilerplate).
    func onAction(_ f: @escaping () -> Void)
    {
        let t = ClosureTarget(f)
        objc_setAssociatedObject(self, &actionKey, t, .OBJC_ASSOCIATION_RETAIN_NONATOMIC)
        target = t
        action = #selector(ClosureTarget.fire(_:))
    }
}

enum UI
{
    static func label(_ text: String, secondary: Bool = false, size: CGFloat = 12) -> NSTextField
    {
        let l = NSTextField(labelWithString: text)
        l.font = NSFont.systemFont(ofSize: size)
        if secondary { l.textColor = .secondaryLabelColor }
        l.lineBreakMode = .byWordWrapping
        l.maximumNumberOfLines = 0
        return l
    }

    static func button(_ title: String, _ f: @escaping () -> Void) -> NSButton
    {
        let b = NSButton(title: title, target: nil, action: nil)
        b.bezelStyle = .rounded
        b.onAction(f)
        return b
    }

    static func check(_ title: String, _ f: @escaping () -> Void) -> NSButton
    {
        let b = NSButton(checkboxWithTitle: title, target: nil, action: nil)
        b.onAction(f)
        return b
    }

    static func popup(_ f: @escaping () -> Void) -> NSPopUpButton
    {
        let p = NSPopUpButton(frame: .zero, pullsDown: false)
        p.onAction(f)
        return p
    }

    static func slider(_ min: Double, _ max: Double, _ f: @escaping () -> Void) -> NSSlider
    {
        let s = NSSlider(value: min, minValue: min, maxValue: max, target: nil, action: nil)
        s.isContinuous = true
        s.onAction(f)
        return s
    }

    static func row(_ views: [NSView], spacing: CGFloat = 8) -> NSStackView
    {
        let s = NSStackView(views: views)
        s.orientation = .horizontal
        s.alignment = .centerY
        s.spacing = spacing
        return s
    }

    static func column(_ views: [NSView], spacing: CGFloat = 10) -> NSStackView
    {
        let s = NSStackView(views: views)
        s.orientation = .vertical
        s.alignment = .leading
        s.spacing = spacing
        return s
    }
}
