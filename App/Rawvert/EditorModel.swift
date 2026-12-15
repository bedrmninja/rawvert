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
    /// Changes every time a new photo is opened (resets the zoom).
    private(set) var loadID = 0

    /// User adjustments. Exposure starts at the Auto value.
    var adjustments = RawCore.Adjustments() { didSet { scheduleRender(); scheduleDetail() } }
    /// Selected film preset; new photos start on the default preset.
    var presetID: Int32 = RawCore.defaultPresetID {
        didSet { if presetID != oldValue { scheduleRender(); scheduleDetail() } }
    }
    /// Denoise strength 0...1, on by default. Classical wavelet denoiser for now;
    /// the ML model replaces it later.
    var denoise: Float = EditorModel.defaultDenoise { didSet { if denoise != oldValue { scheduleRedecode() } } }
    private(set) var autoExposure: Float = 0
    var isAutoExposure: Bool { abs(adjustments.exposure - autoExposure) < 0.005 }

    nonisolated static let previewMaxDimension = 1600
    nonisolated static let defaultDenoise: Float = 0.6

    // MARK: Zoomed-in detail

    /// Size of the full-resolution image in pixels (the zoom view's coordinate space).
    var fullPixelSize: CGSize {
        if let full = fullRaw { return CGSize(width: full.info.width, height: full.info.height) }
        guard let info else { return .zero }
        return CGSize(width: info.width * 2, height: info.height * 2)  // preview is half size
    }
    /// A sharp full-resolution render of the visible part of the photo, and where it goes.
    struct Detail {
        let image: CGImage
        let rect: CGRect  // in full-resolution pixels
    }
    private(set) var detail: Detail?
    private(set) var isLoadingDetail = false

    private var fullRaw: RawImage?
    private var fullRawDenoise: Float = -1
    private var fullDecodeTask: Task<RawImage?, Never>?
    private var detailTask: Task<Void, Never>?
    private var detailRequest: (rect: CGRect, maxDimension: Int)?

    private var rawData: Data?
    private var previewRaw: RawImage?
    private var renderTask: Task<Void, Never>?
    private var decodeTask: Task<Void, Never>?

    func load(data: Data, name: String) {
        renderTask?.cancel()
        decodeTask?.cancel()
        rawData = data
        fileName = name
        loadID += 1
        clearDetail()
        fullRaw = nil
        fullDecodeTask?.cancel()
        fullDecodeTask = nil
        phase = .loading
        preview = nil
        let denoise = self.denoise
        decodeTask = Task {
            do {
                let (raw, auto) = try await Task.detached(priority: .userInitiated) {
                    let raw = try RawImage(data: data, halfSize: true, denoise: denoise)
                    // Find faces on a quick render, then expose for them.
                    var adj = RawCore.Adjustments()
                    adj.exposure = raw.autoExposure
                    let faces = (try? raw.render(adj, maxDimension: 1024)).map { FaceDetector.faces(in: $0) } ?? []
                    return (raw, raw.faceAutoExposure(faces: faces))
                }.value
                guard !Task.isCancelled else { return }
                previewRaw = raw
                info = raw.info
                autoExposure = auto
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
            // The full-resolution copy was denoised at the old strength.
            fullRaw = nil
            fullDecodeTask?.cancel()
            fullDecodeTask = nil
            scheduleDetail()
        }
    }

    /// Called by the zoom view. rect is the visible area in full-resolution
    /// pixels, or nil when zoomed out to fit. maxDimension caps the render at the
    /// screen's pixel size.
    func setVisibleRegion(_ rect: CGRect?, maxDimension: Int) {
        guard let rect, rect.width >= 1, rect.height >= 1 else {
            clearDetail()
            return
        }
        detailRequest = (rect, maxDimension)
        scheduleDetail()
    }

    private func clearDetail() {
        detailRequest = nil
        detailTask?.cancel()
        detail = nil
        isLoadingDetail = false
    }

    /// Decodes the full-resolution image once (kept for zooming and export).
    private func fullResolution() async -> RawImage? {
        if let full = fullRaw, fullRawDenoise == denoise { return full }
        if let task = fullDecodeTask { return await task.value }
        guard let data = rawData else { return nil }
        let denoise = self.denoise
        let task = Task.detached(priority: .userInitiated) {
            try? RawImage(data: data, halfSize: false, denoise: denoise)
        }
        fullDecodeTask = task
        let full = await task.value
        if fullDecodeTask == task {
            fullDecodeTask = nil
            if let full {
                fullRaw = full
                fullRawDenoise = denoise
            }
        }
        return full
    }

    private func scheduleDetail() {
        guard let request = detailRequest, rawData != nil else { return }
        let adj = adjustments
        let look = RawCore.look(for: presetID)
        detailTask?.cancel()
        detailTask = Task {
            try? await Task.sleep(for: .milliseconds(60))
            guard !Task.isCancelled else { return }
            isLoadingDetail = fullRaw == nil
            guard let full = await fullResolution(), !Task.isCancelled else { return }
            isLoadingDetail = false
            // Render a little beyond the visible area so small pans stay sharp.
            let bounds = CGRect(x: 0, y: 0, width: full.info.width, height: full.info.height)
            let rect = request.rect.insetBy(dx: -request.rect.width * 0.1, dy: -request.rect.height * 0.1)
                .intersection(bounds).integral
            guard !rect.isNull, rect.width >= 1, rect.height >= 1 else { return }
            let maxDim = Int(Double(request.maxDimension) * 1.2)
            let image = await Task.detached(priority: .userInitiated) {
                try? full.renderRegion(adj, look: look, rect: rect, maxDimension: maxDim)
            }.value
            guard !Task.isCancelled, let image else { return }
            detail = Detail(image: image, rect: rect)
        }
    }

    /// Full-resolution decode and render, then JPEG encode.
    /// scale 1.0 = full size, 0.5 = half the long edge.
    func exportJPEG(quality: Double, scale: Double) async throws -> Data {
        guard let data = rawData else { throw RawCore.CoreError.render }
        let adj = adjustments, denoise = self.denoise
        let look = RawCore.look(for: presetID)
        let cached = (fullRawDenoise == denoise) ? fullRaw : nil  // reuse the zoom decode
        return try await Task.detached(priority: .userInitiated) {
            let full = try cached ?? RawImage(data: data, halfSize: false, denoise: denoise)
            let longEdge = max(full.info.width, full.info.height)
            let maxDim = scale >= 0.999 ? 0 : Int(Double(longEdge) * scale)
            let image = try full.render(adj, look: look, maxDimension: maxDim)
            return try JPEGExporter.encode(image, quality: quality, info: full.info)
        }.value
    }
}
