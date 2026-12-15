import SwiftUI
import UIKit

/// Pinch or double-tap to zoom, drag to pan. The content is laid out in
/// full-resolution pixels: the half-size preview is stretched to fill it, and
/// a sharp full-resolution `detail` render is placed over the visible area
/// once zoomed in.
struct ZoomableImageView: UIViewRepresentable {
    let preview: CGImage?
    let contentSize: CGSize          // full-resolution pixels
    let contentID: Int               // changes when a new photo is opened
    let detail: EditorModel.Detail?
    /// Visible rect in full-resolution pixels (nil when zoomed out to fit),
    /// and the screen's pixel size, to cap the detail render.
    var onVisibleRegion: (CGRect?, Int) -> Void
    var onZoomPercent: (Int) -> Void

    func makeCoordinator() -> Coordinator { Coordinator(self) }

    func makeUIView(context: Context) -> FitScrollView {
        let scroll = FitScrollView()
        scroll.delegate = context.coordinator
        scroll.backgroundColor = .black
        scroll.showsHorizontalScrollIndicator = false
        scroll.showsVerticalScrollIndicator = false
        scroll.decelerationRate = .fast
        scroll.contentInsetAdjustmentBehavior = .never
        scroll.bouncesZoom = true
        scroll.addSubview(scroll.content)
        scroll.content.addSubview(scroll.base)
        scroll.content.addSubview(scroll.sharp)
        scroll.base.contentMode = .scaleToFill
        scroll.sharp.contentMode = .scaleToFill
        // Interpolate smoothly when the stretched preview is magnified.
        scroll.base.layer.magnificationFilter = .linear
        // Show real pixels (not a blur) when the sharp render is magnified past 100%.
        scroll.sharp.layer.magnificationFilter = .nearest

        let doubleTap = UITapGestureRecognizer(target: context.coordinator,
                                               action: #selector(Coordinator.doubleTapped(_:)))
        doubleTap.numberOfTapsRequired = 2
        scroll.addGestureRecognizer(doubleTap)
        scroll.onLayout = { [weak coordinator = context.coordinator] in coordinator?.reportVisible() }
        context.coordinator.scrollView = scroll
        return scroll
    }

    func updateUIView(_ scroll: FitScrollView, context: Context) {
        let coordinator = context.coordinator
        coordinator.parent = self
        scroll.base.image = preview.map { UIImage(cgImage: $0) }

        if coordinator.contentID != contentID || scroll.content.bounds.size != contentSize {
            let newPhoto = coordinator.contentID != contentID
            coordinator.contentID = contentID
            scroll.setContent(size: contentSize, resetZoom: newPhoto)
        }

        if let detail, scroll.zoomScale > scroll.minimumZoomScale * 1.05 {
            scroll.sharp.image = UIImage(cgImage: detail.image)
            scroll.sharp.frame = detail.rect
            scroll.sharp.isHidden = false
        } else {
            scroll.sharp.isHidden = true
            scroll.sharp.image = nil
        }
    }

    final class Coordinator: NSObject, UIScrollViewDelegate {
        var parent: ZoomableImageView
        var contentID = -1
        private var lastReported: CGRect?

        init(_ parent: ZoomableImageView) { self.parent = parent }

        func viewForZooming(in scrollView: UIScrollView) -> UIView? {
            (scrollView as? FitScrollView)?.content
        }

        func scrollViewDidZoom(_ scrollView: UIScrollView) {
            (scrollView as? FitScrollView)?.centerContent()
            let percent = Int((scrollView.zoomScale * scrollView.traitCollection.displayScale * 100).rounded())
            let report = parent.onZoomPercent
            DispatchQueue.main.async { report(percent) }  // never mutate SwiftUI state mid-update
        }

        func scrollViewDidEndZooming(_ scrollView: UIScrollView, with view: UIView?, atScale scale: CGFloat) {
            reportVisible()
        }

        func scrollViewDidEndDecelerating(_ scrollView: UIScrollView) { reportVisible() }

        func scrollViewDidEndDragging(_ scrollView: UIScrollView, willDecelerate decelerate: Bool) {
            if !decelerate { reportVisible() }
        }

        func reportVisible() {
            guard let scroll = scrollView else { return }
            let zoomedIn = scroll.zoomScale > scroll.minimumZoomScale * 1.05
            let screenPixels = Int(max(scroll.bounds.width, scroll.bounds.height) *
                                   scroll.traitCollection.displayScale)
            if !zoomedIn {
                if lastReported != nil {
                    lastReported = nil
                    let report = parent.onVisibleRegion
                    DispatchQueue.main.async { report(nil, screenPixels) }
                }
                return
            }
            let visible = scroll.convert(scroll.bounds, to: scroll.content)
                .intersection(scroll.content.bounds)
            guard !visible.isNull, visible != lastReported else { return }
            lastReported = visible
            let report = parent.onVisibleRegion
            DispatchQueue.main.async { report(visible, screenPixels) }
        }

        weak var scrollView: FitScrollView?

        @objc func doubleTapped(_ gesture: UITapGestureRecognizer) {
            guard let scroll = gesture.view as? FitScrollView else { return }
            if scroll.zoomScale > scroll.minimumZoomScale * 1.05 {
                scroll.setZoomScale(scroll.minimumZoomScale, animated: true)
                return
            }
            // Zoom to 100%: one image pixel per screen pixel, centred on the tap.
            let target = max(1 / scroll.traitCollection.displayScale, scroll.minimumZoomScale * 2)
            let point = gesture.location(in: scroll.content)
            let size = CGSize(width: scroll.bounds.width / target, height: scroll.bounds.height / target)
            scroll.zoom(to: CGRect(x: point.x - size.width / 2, y: point.y - size.height / 2,
                                   width: size.width, height: size.height), animated: true)
        }
    }
}

/// Scroll view that keeps "fit to screen" as its minimum zoom and centres the
/// photo when it is smaller than the screen.
final class FitScrollView: UIScrollView {
    let content = UIView()
    let base = UIImageView()
    let sharp = UIImageView()
    var onLayout: (() -> Void)?
    private var lastBoundsSize: CGSize = .zero

    func setContent(size: CGSize, resetZoom: Bool) {
        guard size.width > 0, size.height > 0 else { return }
        let wasAtMin = zoomScale <= minimumZoomScale * 1.001
        zoomScale = 1
        content.frame = CGRect(origin: .zero, size: size)
        base.frame = content.bounds
        contentSize = size
        updateZoomLimits()
        if resetZoom || wasAtMin { zoomScale = minimumZoomScale }
        centerContent()
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        if bounds.size != lastBoundsSize {
            lastBoundsSize = bounds.size
            let wasAtMin = zoomScale <= minimumZoomScale * 1.001
            updateZoomLimits()
            if wasAtMin { zoomScale = minimumZoomScale }
            centerContent()
            onLayout?()
        }
    }

    private func updateZoomLimits() {
        let size = content.bounds.size
        guard size.width > 0, size.height > 0, bounds.width > 0, bounds.height > 0 else { return }
        let fit = min(bounds.width / size.width, bounds.height / size.height)
        minimumZoomScale = fit
        // Up to 400% (four screen pixels per image pixel).
        maximumZoomScale = max(fit * 2, 4 / traitCollection.displayScale)
    }

    func centerContent() {
        let w = content.frame.width, h = content.frame.height
        contentInset = UIEdgeInsets(top: max(0, (bounds.height - h) / 2),
                                    left: max(0, (bounds.width - w) / 2),
                                    bottom: 0, right: 0)
    }
}
