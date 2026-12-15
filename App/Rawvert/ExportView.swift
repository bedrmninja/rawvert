import SwiftUI

struct ExportView: View {
    let model: EditorModel
    @Environment(\.dismiss) private var dismiss

    @AppStorage("exportQuality") private var quality: Double = 92
    @AppStorage("exportScale") private var scale: Double = 1.0
    @State private var busy = false
    @State private var result: String?
    @State private var shareURL: URL?

    private var pixelSize: String {
        guard let info = model.info else { return "" }
        // Preview info is half size; full size is double.
        let w = Int(Double(info.width * 2) * scale), h = Int(Double(info.height * 2) * scale)
        return "\(w) × \(h)"
    }

    var body: some View {
        NavigationStack {
            Form {
                Section("Quality") {
                    Picker("Preset", selection: $quality) {
                        Text("Small").tag(75.0)
                        Text("High").tag(92.0)
                        Text("Max").tag(100.0)
                        if ![75.0, 92.0, 100.0].contains(quality) { Text("Custom").tag(quality) }
                    }
                    .pickerStyle(.segmented)
                    HStack {
                        Slider(value: $quality, in: 60...100, step: 1)
                        Text("\(Int(quality))").monospacedDigit().frame(width: 36)
                    }
                }
                Section("Size") {
                    Picker("Size", selection: $scale) {
                        Text("Full").tag(1.0)
                        Text("Half").tag(0.5)
                    }
                    .pickerStyle(.segmented)
                    Text(pixelSize).font(.footnote).foregroundStyle(.secondary)
                }
                Section {
                    Button {
                        Task { await export(toPhotos: true) }
                    } label: { Label("Save to Photos", systemImage: "square.and.arrow.down") }
                    Button {
                        Task { await export(toPhotos: false) }
                    } label: { Label("Prepare to share", systemImage: "square.and.arrow.up") }
                    if let shareURL {
                        ShareLink(item: shareURL) { Label("Share JPEG", systemImage: "paperplane") }
                    }
                } footer: {
                    if busy { ProgressView("Processing full resolution…") }
                    if let result { Text(result) }
                }
                .disabled(busy)
            }
            .navigationTitle("Export JPEG")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { Button("Done") { dismiss() } }
        }
    }

    private func export(toPhotos: Bool) async {
        busy = true
        result = nil
        defer { busy = false }
        do {
            let jpeg = try await model.exportJPEG(quality: quality / 100, scale: scale)
            let mb = String(format: "%.1f MB", Double(jpeg.count) / 1_000_000)
            if toPhotos {
                try await JPEGExporter.saveToPhotos(jpeg)
                result = "Saved to Photos (\(mb))."
            } else {
                let base = (model.fileName as NSString).deletingPathExtension
                let url = FileManager.default.temporaryDirectory.appendingPathComponent("\(base).jpg")
                try jpeg.write(to: url, options: .atomic)
                shareURL = url
                result = "Ready to share (\(mb))."
            }
        } catch {
            result = error.localizedDescription
        }
    }
}
