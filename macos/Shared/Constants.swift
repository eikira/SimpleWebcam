// Names shared by the app and the camera extension.
import Foundation

enum Const
{
    static let appBundleID = "io.github.eikira.simplewebcam"
    static let extensionBundleID = "io.github.eikira.simplewebcam.camera"
    static let cameraName = "SimpleWebcam"

    // Output formats offered by the virtual camera (all 30 fps, BGRA). Programs pick one; the app sends any size
    // and the extension scales the picture to the chosen format.
    static let formats: [(width: Int32, height: Int32)] = [(1920, 1080), (1280, 720), (640, 480)]
    static let fps: Int32 = 30
}
