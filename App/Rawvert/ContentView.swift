import PhotosUI
import SwiftUI
import UniformTypeIdentifiers

struct ContentView: View {
    @State private var model = EditorModel()
    @State private var pickerItem: PhotosPickerItem?
    @State private var showFileImporter = false
    @State private var showExport = false
    @State private var message: String?

    var body: some View {
        NavigationStack {
            Group {
                switch model.phase {
                case .empty:
                    emptyState
                case .loading:
                    ProgressView("Decoding RAW…")
                case .failed(let msg):
                    ContentUnavailableView("Couldn't open file", systemImage: "exclamationmark.triangle",
                                           description: Text(msg))
                case .ready:
                    EditorView(model: model)
                }
            }
            .navigationTitle(model.phase == .ready ? model.fileName : "Rawvert")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .topBarLeading) { openMenu }
                if model.phase == .ready {
                    ToolbarItem(placement: .topBarTrailing) {
                        Button("Export") { showExport = true }
                    }
                }
            }
        }
        .onChange(of: pickerItem) { _, item in
            guard let item else { return }
            Task { await loadFromPhotos(item) }
        }
        .fileImporter(isPresented: $showFileImporter,
                      allowedContentTypes: [.rawImage, .panasonicRW2]) { result in
            loadFromFiles(result)
        }
        .sheet(isPresented: $showExport) {
            ExportView(model: model)
                .presentationDetents([.medium])
        }
        .alert("Rawvert", isPresented: Binding(get: { message != nil }, set: { if !$0 { message = nil } })) {
            Button("OK", role: .cancel) {}
        } message: {
            Text(message ?? "")
        }
    }

    private var emptyState: some View {
        VStack(spacing: 20) {
            Image(systemName: "camera.aperture").font(.system(size: 56)).foregroundStyle(.secondary)
            Text("Open a RAW file").font(.title2.bold())
            Text("Panasonic RW2 from the Lumix GF1 is supported first.")
                .font(.subheadline).foregroundStyle(.secondary).multilineTextAlignment(.center)
            PhotosPicker(selection: $pickerItem, matching: .images) {
                Label("Choose from Photos", systemImage: "photo.on.rectangle")
                    .frame(maxWidth: 260)
            }
            .buttonStyle(.borderedProminent)
            Button { showFileImporter = true } label: {
                Label("Choose from Files", systemImage: "folder").frame(maxWidth: 260)
            }
            .buttonStyle(.bordered)
            Text(RawCore.version).font(.caption2).foregroundStyle(.tertiary).padding(.top, 24)
        }
        .padding()
    }

    private var openMenu: some View {
        Menu {
            PhotosPicker(selection: $pickerItem, matching: .images) {
                Label("From Photos", systemImage: "photo.on.rectangle")
            }
            Button { showFileImporter = true } label: { Label("From Files", systemImage: "folder") }
        } label: {
            Image(systemName: "plus")
        }
    }

    private func loadFromPhotos(_ item: PhotosPickerItem) async {
        defer { pickerItem = nil }
        do {
            guard let file = try await item.loadTransferable(type: RawFile.self) else {
                message = "That photo has no RAW original. Pick a RAW photo, or use Files."
                return
            }
            let data = try Data(contentsOf: file.url)
            try? FileManager.default.removeItem(at: file.url)
            model.load(data: data, name: file.url.lastPathComponent)
        } catch {
            message = "That photo has no RAW original. Pick a RAW photo, or use Files."
        }
    }

    private func loadFromFiles(_ result: Result<URL, Error>) {
        switch result {
        case .success(let url):
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            do {
                let data = try Data(contentsOf: url)
                model.load(data: data, name: url.lastPathComponent)
            } catch {
                message = error.localizedDescription
            }
        case .failure(let error):
            message = error.localizedDescription
        }
    }
}

#Preview { ContentView() }
