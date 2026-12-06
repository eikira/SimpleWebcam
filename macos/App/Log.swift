import Foundation

/// Optional log file in ~/Library/Logs/SimpleWebcam/ (off by default, switched in Settings).
enum Log
{
    private static let queue = DispatchQueue(label: "simplewebcam.log")
    private static var handle: FileHandle?
    private static var path: URL?

    static var dir: URL
    {
        FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs/SimpleWebcam", isDirectory: true)
    }

    static func write(_ text: String)
    {
        guard Settings.shared.loggingEnabled else { return }
        queue.async {
            if handle == nil
            {
                try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
                let url = dir.appendingPathComponent("app-\(ProcessInfo.processInfo.processIdentifier).log")
                if !FileManager.default.fileExists(atPath: url.path) { FileManager.default.createFile(atPath: url.path, contents: nil) }
                handle = try? FileHandle(forWritingTo: url)
                _ = try? handle?.seekToEnd()
                path = url
            }
            let f = DateFormatter()
            f.dateFormat = "yyyy-MM-dd HH:mm:ss.SSS"
            let line = "\(f.string(from: Date())) \(text)\n"
            if let d = line.data(using: .utf8) { try? handle?.write(contentsOf: d) }
            if let h = handle, let size = try? h.offset(), size > 4 * 1024 * 1024, let p = path
            {
                try? h.close()
                handle = nil
                let old = p.appendingPathExtension("1")
                try? FileManager.default.removeItem(at: old)
                try? FileManager.default.moveItem(at: p, to: old)
            }
        }
    }

    /// Deletes log files older than `days` (0 = all of them except the one in use).
    static func cleanup(keepDays days: Int)
    {
        queue.async {
            guard let files = try? FileManager.default.contentsOfDirectory(at: dir, includingPropertiesForKeys: [.contentModificationDateKey]) else { return }
            let limit = Date().addingTimeInterval(-Double(days) * 86400)
            for f in files where f != path && f.lastPathComponent.hasPrefix("app-")
            {
                let m = (try? f.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? Date()
                if days == 0 || m < limit { try? FileManager.default.removeItem(at: f) }
            }
        }
    }
}
