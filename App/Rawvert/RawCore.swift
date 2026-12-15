import CoreGraphics
import Foundation

/// Swift wrapper around the C++ core (Core/include/rawvert_core.h).
enum RawCore {
    static var version: String { String(cString: rv_version()) }

    struct Preset: Identifiable, Hashable {
        let id: Int32
        let name: String
    }

    /// Built-in film presets from the core. Index 0 is "None".
    static let presets: [Preset] = (0..<rv_preset_count()).map {
        Preset(id: $0, name: String(cString: rv_preset_name($0)))
    }
    static var defaultPresetID: Int32 { rv_preset_default() }

    static func look(for presetID: Int32) -> RVLook? {
        var look = RVLook()
        return rv_preset_look(presetID, &look) == 0 ? look : nil
    }

    struct Info {
        var width: Int
        var height: Int
        var iso: Int
        var shutter: Float
        var aperture: Float
        var focalLength: Float
        var make: String
        var model: String

        var summary: String {
            var parts = ["\(make) \(model)".trimmingCharacters(in: .whitespaces)]
            if iso > 0 { parts.append("ISO \(iso)") }
            if shutter > 0 {
                parts.append(shutter >= 1 ? String(format: "%.1fs", shutter)
                                          : "1/\(Int((1 / shutter).rounded()))s")
            }
            if aperture > 0 { parts.append(String(format: "f/%.1f", aperture)) }
            return parts.joined(separator: "  ")
        }
    }

    struct Adjustments: Equatable {
        var exposure: Float = 0      // EV, applied on top of nothing; Auto fills this in
        var contrast: Float = 0      // -1...1
        var highlights: Float = 0    // -1...1
        var shadows: Float = 0       // -1...1
    }

    enum CoreError: LocalizedError {
        case decode(String)
        case render
        var errorDescription: String? {
            switch self {
            case .decode(let msg): return "Could not read this RAW file (\(msg))."
            case .render: return "Could not render the image."
            }
        }
    }
}

/// A decoded RAW image held by the core. Thread-safe for concurrent renders
/// because rendering only reads the decoded buffer.
final class RawImage: @unchecked Sendable {
    private let handle: OpaquePointer
    let info: RawCore.Info

    init(data: Data, halfSize: Bool, denoise: Float) throws {
        var opts = RVDecodeOptions(half_size: halfSize ? 1 : 0, denoise: denoise)
        var err = [CChar](repeating: 0, count: 256)
        let ptr: OpaquePointer? = data.withUnsafeBytes { buf in
            rv_open_buffer(buf.baseAddress, buf.count, &opts, &err, Int32(err.count))
        }
        guard let ptr else { throw RawCore.CoreError.decode(String(cString: err)) }
        handle = ptr
        var i = RVInfo()
        rv_get_info(ptr, &i)
        info = RawCore.Info(
            width: Int(i.width), height: Int(i.height), iso: Int(i.iso),
            shutter: i.shutter, aperture: i.aperture, focalLength: i.focal_length,
            make: RawImage.string(from: i.make), model: RawImage.string(from: i.model))
    }

    deinit { rv_close(handle) }

    var autoExposure: Float { rv_auto_exposure(handle) }

    /// Auto exposure that puts faces (normalised, top-left origin) at a
    /// pleasant skin brightness. Falls back to the scene-wide value.
    func faceAutoExposure(faces: [CGRect]) -> Float {
        guard !faces.isEmpty else { return autoExposure }
        let boxes = faces.flatMap { [Float($0.minX), Float($0.minY), Float($0.width), Float($0.height)] }
        return rv_auto_exposure_faces(handle, boxes, Int32(faces.count))
    }

    /// Renders to an sRGB CGImage. maxDimension 0 = full size.
    func render(_ adj: RawCore.Adjustments, look: RVLook? = nil, maxDimension: Int = 0) throws -> CGImage {
        try renderRegion(adj, look: look,
                         rect: CGRect(x: 0, y: 0, width: info.width, height: info.height),
                         maxDimension: maxDimension)
    }

    /// Renders only `rect` (in this image's pixels). maxDimension 0 = 1:1 pixels.
    func renderRegion(_ adj: RawCore.Adjustments, look: RVLook?, rect: CGRect,
                      maxDimension: Int = 0) throws -> CGImage {
        var params = RVRenderParams(exposure_ev: adj.exposure, contrast: adj.contrast,
                                    highlights: adj.highlights, shadows: adj.shadows)
        var out = RVImage()
        let r = rect.integral
        let (x, y, w, h) = (Int32(r.minX), Int32(r.minY), Int32(r.width), Int32(r.height))
        let rc: Int32
        if var look {
            rc = rv_render_region(handle, &params, &look, x, y, w, h, Int32(maxDimension), &out)
        } else {
            rc = rv_render_region(handle, &params, nil, x, y, w, h, Int32(maxDimension), &out)
        }
        guard rc == 0, let px = out.rgba else {
            throw RawCore.CoreError.render
        }
        defer { rv_free_image(&out) }
        let bytes = Data(bytes: px, count: Int(out.stride) * Int(out.height))
        guard let provider = CGDataProvider(data: bytes as CFData),
              let space = CGColorSpace(name: CGColorSpace.sRGB),
              let image = CGImage(
                width: Int(out.width), height: Int(out.height),
                bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: Int(out.stride),
                space: space,
                bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                provider: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent)
        else { throw RawCore.CoreError.render }
        return image
    }

    private static func string<T>(from tuple: T) -> String {
        withUnsafeBytes(of: tuple) { raw in
            String(decoding: raw.prefix(while: { $0 != 0 }), as: UTF8.self)
        }
    }
}
