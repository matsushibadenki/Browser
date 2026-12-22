import SafariServices
import SwiftUI

private let extensionIdentifier = "com.webshield.safari.Extension"

@main
struct WebShieldApp: App {
    var body: some Scene {
        WindowGroup("WebShield") {
            SetupView()
        }
        .defaultSize(width: 440, height: 320)
        .windowResizability(.contentSize)
    }
}

@MainActor
private final class SetupState: ObservableObject {
    @Published var enabled: Bool?
    @Published var openingFailed = false
}

struct SetupView: View {
    @Environment(\.appearsActive) private var appearsActive
    @StateObject private var state = SetupState()

    var body: some View {
        VStack(spacing: 17) {
            Image(systemName: "checkmark.shield.fill")
                .font(.system(size: 41, weight: .medium))
                .foregroundStyle(Color.accentColor)
                .accessibilityHidden(true)

            VStack(spacing: 6) {
                Text("WebShield")
                    .font(.largeTitle.weight(.semibold))
                if let enabled = state.enabled {
                    Label(enabled ? "Enabled in Safari" : "Ready to enable",
                          systemImage: enabled ? "checkmark.circle" : "circle")
                        .foregroundStyle(.secondary)
                } else {
                    Text("Safari extension")
                        .foregroundStyle(.secondary)
                }
            }

            Button {
                Task {
                    state.openingFailed = false
                    do {
                        try await SFSafariApplication.showPreferencesForExtension(withIdentifier: extensionIdentifier)
                    } catch {
                        state.openingFailed = true
                    }
                }
            } label: {
                Label("Open Safari Extensions", systemImage: "safari")
            }
            .buttonStyle(.borderedProminent)
            .controlSize(.large)

            if state.openingFailed {
                Text("Choose Safari → Settings → Extensions → WebShield.")
                    .font(.footnote)
                    .foregroundStyle(.secondary)
            }
        }
        .multilineTextAlignment(.center)
        .padding(.horizontal, 24)
        .padding(.vertical, 26)
        .frame(minWidth: 330, idealWidth: 440, minHeight: 260, idealHeight: 320)
        .task(id: appearsActive) {
            guard appearsActive else { return }
            state.enabled = (try? await SFSafariExtensionManager.stateOfSafariExtension(withIdentifier: extensionIdentifier))?.isEnabled
        }
    }
}
