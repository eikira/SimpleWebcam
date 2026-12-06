import Foundation
import SystemExtensions

/// Installs and removes the camera extension (the app must be in /Applications; the user approves in System Settings).
final class ExtensionManager: NSObject, OSSystemExtensionRequestDelegate
{
    var onMessage: ((String) -> Void)?

    func activate()
    {
        submit(OSSystemExtensionRequest.activationRequest(forExtensionWithIdentifier: Const.extensionBundleID, queue: .main))
        onMessage?("Asking macOS to install the camera\u{2026}")
    }

    func deactivate()
    {
        submit(OSSystemExtensionRequest.deactivationRequest(forExtensionWithIdentifier: Const.extensionBundleID, queue: .main))
    }

    private func submit(_ r: OSSystemExtensionRequest)
    {
        r.delegate = self
        OSSystemExtensionManager.shared.submitRequest(r)
    }

    func request(_ request: OSSystemExtensionRequest, actionForReplacingExtension existing: OSSystemExtensionProperties, withExtension ext: OSSystemExtensionProperties) -> OSSystemExtensionRequest.ReplacementAction
    {
        .replace
    }

    func requestNeedsUserApproval(_ request: OSSystemExtensionRequest)
    {
        onMessage?("Approve the camera in System Settings \u{2192} Privacy & Security.")
        Log.write("extension: needs approval")
    }

    func request(_ request: OSSystemExtensionRequest, didFinishWithResult result: OSSystemExtensionRequest.Result)
    {
        Log.write("extension: finished (\(result.rawValue))")
        onMessage?(result == .completed ? "The camera is installed." : "The camera will be installed after a restart.")
    }

    func request(_ request: OSSystemExtensionRequest, didFailWithError error: Error)
    {
        Log.write("extension: failed: \(error.localizedDescription)")
        onMessage?("The camera could not be installed: \(error.localizedDescription)")
    }
}
