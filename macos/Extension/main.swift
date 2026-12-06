// SimpleWebcam camera extension: the virtual camera "SimpleWebcam" for every app on the Mac.
// The app sends its finished pictures into the extension's sink stream; the extension offers them on its source
// stream (and a dark card while the app sends nothing).
import Foundation
import CoreMediaIO

let providerSource = ProviderSource(clientQueue: nil)
CMIOExtensionProvider.startService(provider: providerSource.provider)
CFRunLoopRun()
