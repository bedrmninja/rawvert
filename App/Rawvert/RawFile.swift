import CoreTransferable
import Foundation
import UniformTypeIdentifiers

extension UTType {
    /// Panasonic RW2. iOS declares it, but fall back to the extension if not.
    static let panasonicRW2 = UTType("com.panasonic.rw2-raw-image")
        ?? UTType(filenameExtension: "rw2", conformingTo: .rawImage)
        ?? .rawImage
}

/// A RAW file picked from Photos, copied to a temporary location.
struct RawFile: Transferable {
    let url: URL

    static var transferRepresentation: some TransferRepresentation {
        FileRepresentation(importedContentType: .rawImage) { received in
            let dest = FileManager.default.temporaryDirectory
                .appendingPathComponent(UUID().uuidString)
                .appendingPathExtension(received.file.pathExtension)
            try FileManager.default.copyItem(at: received.file, to: dest)
            return RawFile(url: dest)
        }
    }
}
