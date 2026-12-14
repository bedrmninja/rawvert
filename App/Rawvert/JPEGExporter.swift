import CoreGraphics
import Foundation
import ImageIO
import Photos
import UniformTypeIdentifiers

enum JPEGExporter {
    enum ExportError: LocalizedError {
        case encode
        case photosDenied
        var errorDescription: String? {
            switch self {
            case .encode: return "Could not encode the JPEG."
            case .photosDenied: return "Rawvert needs permission to add photos. Turn it on in Settings."
            }
        }
    }

    /// Encodes a CGImage as JPEG. quality is 0...1.
    static func encode(_ image: CGImage, quality: Double, info: RawCore.Info? = nil) throws -> Data {
        let data = NSMutableData()
        guard let dest = CGImageDestinationCreateWithData(data, UTType.jpeg.identifier as CFString, 1, nil)
        else { throw ExportError.encode }
        var props: [CFString: Any] = [kCGImageDestinationLossyCompressionQuality: quality]
        if let info {
            var exif: [CFString: Any] = [:]
            if info.iso > 0 { exif[kCGImagePropertyExifISOSpeedRatings] = [info.iso] }
            if info.shutter > 0 { exif[kCGImagePropertyExifExposureTime] = info.shutter }
            if info.aperture > 0 { exif[kCGImagePropertyExifFNumber] = info.aperture }
            if info.focalLength > 0 { exif[kCGImagePropertyExifFocalLength] = info.focalLength }
            props[kCGImagePropertyExifDictionary] = exif
            props[kCGImagePropertyTIFFDictionary] = [
                kCGImagePropertyTIFFMake: info.make,
                kCGImagePropertyTIFFModel: info.model,
                kCGImagePropertyTIFFSoftware: "Rawvert",
            ]
        }
        CGImageDestinationAddImage(dest, image, props as CFDictionary)
        guard CGImageDestinationFinalize(dest) else { throw ExportError.encode }
        return data as Data
    }

    static func saveToPhotos(_ jpeg: Data) async throws {
        let status = await PHPhotoLibrary.requestAuthorization(for: .addOnly)
        guard status == .authorized || status == .limited else { throw ExportError.photosDenied }
        try await PHPhotoLibrary.shared().performChanges {
            PHAssetCreationRequest.forAsset().addResource(with: .photo, data: jpeg, options: nil)
        }
    }
}
