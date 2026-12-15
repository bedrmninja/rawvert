import CoreGraphics
import Foundation
import Observation

/// Holds the loaded RAW file, the current adjustments and the preview.
@Observable
@MainActor
final class EditorModel {
    enum Phase: Equatable { case empty, loading, ready, failed(String) }

    var phase: Phase = .empty
    var preview: CGImage?
    var info: RawCore.Info?
    var fileName = ""

    /// User adjustments. Exposure starts at the Auto value.
    var adjustments = RawCore.Adjustments() { didSet { scheduleRender() } }
    /// Selected film preset; new photos start on the default preset.
    var presetID: Int32 = RawCore.defaultPresetID { didSet { if presetID != oldValue { scheduleRender() } } }
    /// Denoise strength 0...1, on by default. Classical wavelet denoiser for now;
    /// the ML model replaces it later.
    var denoise: Float = EditorModel.defaultDenoise { didSet { if denoise != oldValue { scheduleRedecode() } } }
    private(set) var autoExposure: Float = 0
    var isAutoExposure: Bool { abs(adjustments.exposure - autoExposure) < 0.005 }

    nonisolated static let previewMaxDimension = 1600
    nonisolated static let defaultDenoise: Float = 0.6

    private var rawData: Data?
    private var previewRaw: RawImage?
    private var renderTask: Task<Void, Never>?
    private var decodeTask: Task<Void, Never>?

    func load(data: Data, name: String) {
        renderTask?.cancel()
        decodeTask?.cancel()
        rawData = data
        fileName = name
        phase = .loading
        preview = nil
        let denoise = self.denoise
        decodeTask = Task {
            do {
                let raw = try await Task.detached(priority: .userInitiated) {
                    try RawImage(data: data, halfSize: true, denoise: denoise)
                }.value
                guard !Task.isCancelled else { return }
                previewRaw = raw
                info = raw.info
                autoExposure = raw.autoExposure
                adjustments = RawCore.Adjustments(exposure: autoExposure)  // triggers render
                phase = .ready
            } catch {
                phase = .failed(error.localizedDescription)
            }
        }
    }

    func resetExposureToAuto() { adjustments.exposure = autoExposure }

    func resetAll() {
        adjustments = RawCore.Adjustments(exposure: autoExposure)
        denoise = EditorModel.defaultDenoise
        presetID = RawCore.defaultPresetID
    }

    private func scheduleRender() {
        guard let raw = previewRaw else { return }
        let adj = adjustments
        let look = RawCore.look(for: presetID)
        renderTask?.cancel()
        renderTask = Task {
            try? await Task.sleep(for: .milliseconds(15))  // coalesce slider events
            guard !Task.isCancelled else { return }
            let img = await Task.detached(priority: .userInitiated) {
                try? raw.render(adj, look: look, maxDimension: EditorModel.previewMaxDimension)
            }.value
            guard !Task.isCancelled, let img else { return }
            preview = img
        }
    }

    private func scheduleRedecode() {
        guard let data = rawData else { return }
        let denoise = self.denoise
        decodeTask?.cancel()
        decodeTask = Task {
            try? await Task.sleep(for: .milliseconds(300))
            guard !Task.isCancelled else { return }
            let raw = try? await Task.detached(priority: .userInitiated) {
                try RawImage(data: data, halfSize: true, denoise: denoise)
            }.value
            guard !Task.isCancelled, let raw else { return }
            previewRaw = raw
            scheduleRender()
        }
    }

    /// Full-resolution decode and render, then JPEG encode.
    /// scale 1.0 = full size, 0.5 = half the long edge.
    func exportJPEG(quality: Double, scale: Double) async throws -> Data {
        guard let data = rawData else { throw RawCore.CoreError.render }
        let adj = adjustments, denoise = self.denoise
        let look = RawCore.look(for: presetID)
        return try await Task.detached(priority: .userInitiated) {
            let full = try RawImage(data: data, halfSize: false, denoise: denoise)
            let longEdge = max(full.info.width, full.info.height)
            let maxDim = scale >= 0.999 ? 0 : Int(Double(longEdge) * scale)
            let image = try full.render(adj, look: look, maxDimension: maxDim)
            return try JPEGExporter.encode(image, quality: quality, info: full.info)
        }.value
    }
}
