import SwiftUI

struct EditorView: View {
    @Bindable var model: EditorModel

    var body: some View {
        VStack(spacing: 0) {
            ZStack {
                Color.black
                if let preview = model.preview {
                    Image(decorative: preview, scale: 1)
                        .resizable()
                        .scaledToFit()
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)

            if let info = model.info {
                Text(info.summary)
                    .font(.caption).foregroundStyle(.secondary)
                    .padding(.top, 6)
            }

            ScrollView {
                VStack(spacing: 14) {
                    presetPicker
                    exposureRow
                    slider("Contrast", value: $model.adjustments.contrast, range: -1...1)
                    slider("Highlights", value: $model.adjustments.highlights, range: -1...1)
                    slider("Shadows", value: $model.adjustments.shadows, range: -1...1)
                    slider("Denoise", value: $model.denoise, range: 0...1, format: "%.0f%%", scale: 100)
                    Button("Reset all", role: .destructive) { model.resetAll() }
                        .font(.footnote)
                }
                .padding()
            }
            .frame(maxHeight: 300)
        }
    }

    private var presetPicker: some View {
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 8) {
                ForEach(RawCore.presets) { preset in
                    Button(preset.name) { model.presetID = preset.id }
                        .buttonStyle(.bordered)
                        .tint(model.presetID == preset.id ? .accentColor : .secondary)
                        .controlSize(.small)
                }
            }
        }
    }

    private var exposureRow: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack {
                Text("Exposure")
                Spacer()
                Text(String(format: "%+.2f EV", model.adjustments.exposure))
                    .monospacedDigit().foregroundStyle(.secondary)
                Button(model.isAutoExposure ? "Auto ✓" : "Auto") { model.resetExposureToAuto() }
                    .buttonStyle(.bordered).controlSize(.mini)
            }
            .font(.subheadline)
            Slider(value: $model.adjustments.exposure, in: -3...5)
        }
    }

    private func slider(_ title: String, value: Binding<Float>, range: ClosedRange<Float>,
                        format: String = "%+.2f", scale: Float = 1) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack {
                Text(title)
                Spacer()
                Text(String(format: format, value.wrappedValue * scale))
                    .monospacedDigit().foregroundStyle(.secondary)
            }
            .font(.subheadline)
            Slider(value: value, in: range)
        }
    }
}
