import CoreGraphics
import Vision

/// Finds faces with Apple's Vision framework, for face-based auto exposure.
enum FaceDetector {
    /// Face rectangles normalised to 0...1 with the origin at the top left
    /// (the core's convention). Empty if none are found or detection fails.
    static func faces(in image: CGImage) -> [CGRect] {
        let request = VNDetectFaceRectanglesRequest()
        let handler = VNImageRequestHandler(cgImage: image, options: [:])
        do {
            try handler.perform([request])
        } catch {
            return []
        }
        return (request.results ?? [])
            .filter { $0.confidence > 0.5 }
            .map { face in
                let b = face.boundingBox  // Vision: origin bottom left
                return CGRect(x: b.minX, y: 1 - b.maxY, width: b.width, height: b.height)
            }
    }
}
