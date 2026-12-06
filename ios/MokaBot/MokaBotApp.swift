import SwiftUI

@main
struct MokaBotApp: App {
    @StateObject private var model = AppModel()

    var body: some Scene {
        WindowGroup {
            ContentView()
                .environmentObject(model)
                // A .mokabot brew file opened with the app.
                .onOpenURL { model.receiveBrewFile($0) }
        }
    }
}

/// The connection in use: the connection screen until there is one, then the pages.
final class AppModel: ObservableObject {
    @Published private(set) var transport: Transport?
    /// Shown on the connection screen (e.g. after a Bluetooth disconnection).
    @Published var message = ""
    /// A brew file opened with the app, waiting for the settings page to show
    /// it ready to import; `importSerial` changes with each new one.
    private(set) var pendingImport: (name: String, text: String)?
    @Published private(set) var importSerial = 0

    func receiveBrewFile(_ url: URL) {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        guard let data = try? Data(contentsOf: url), data.count < 1 << 20,
              let text = String(data: data, encoding: .utf8),
              text.trimmingCharacters(in: .whitespacesAndNewlines).hasPrefix("{") else {
            message = "Not a MokaBot brew file"
            return
        }
        pendingImport = (url.lastPathComponent, text)
        importSerial += 1
        if transport == nil { message = "Connect to your MokaBot to import \(url.lastPathComponent)." }
    }

    /// The waiting brew file, once (the settings page has loaded).
    func takePendingImport() -> (name: String, text: String)? {
        defer { pendingImport = nil }
        return pendingImport
    }

    var importWaiting: Bool { pendingImport != nil }

    func open(_ transport: Transport) {
        self.transport?.close()
        transport.onDisconnected = { [weak self] in
            self?.transport = nil
            self?.message = "MokaBot disconnected"
        }
        message = ""
        self.transport = transport
    }

    func disconnect() {
        transport?.onDisconnected = nil
        transport?.close()
        transport = nil
    }
}

struct ContentView: View {
    @EnvironmentObject private var model: AppModel

    var body: some View {
        if let transport = model.transport {
            BrowserScreen(transport: transport)
        } else {
            ConnectView()
        }
    }
}

/// The pages, with Brew / Settings / Disconnect in the navigation bar.
struct BrowserScreen: View {
    @EnvironmentObject private var model: AppModel
    let transport: Transport
    @State private var request = PageRequest(page: .brew, serial: 0)

    var body: some View {
        NavigationView {
            BrowserView(transport: transport, request: request, takeImport: { model.takePendingImport() })
                .ignoresSafeArea(edges: .bottom)
                .navigationTitle(transport.label)
                .navigationBarTitleDisplayMode(.inline)
                .toolbar {
                    ToolbarItemGroup(placement: .navigationBarTrailing) {
                        Button("Brew") { request = PageRequest(page: .brew, serial: request.serial + 1) }
                        Button("Settings") { request = PageRequest(page: .settings, serial: request.serial + 1) }
                    }
                    ToolbarItem(placement: .navigationBarLeading) {
                        Button("Disconnect") { model.disconnect() }
                    }
                }
        }
        .navigationViewStyle(.stack)   // full width on iPad too
        .tint(Color(Moka.accent))
        // A brew file opened with the app: the settings page, which shows it
        // ready to import (BrowserView passes it in once loaded).
        .onAppear { showPendingImport() }
        .onChange(of: model.importSerial) { _ in showPendingImport() }
    }

    private func showPendingImport() {
        if model.importWaiting { request = PageRequest(page: .settings, serial: request.serial + 1) }
    }
}
