import SwiftUI

/// Account details, stream quality and sign-out. Kept deliberately small: the
/// player has no hidden settings, everything else is driven by the account.
@MainActor
struct SettingsView: View {
    @EnvironmentObject private var model: AppModel
    @State private var confirmingSignOut = false

    var body: some View {
        NavigationStack {
            Form {
                Section("Account") {
                    if let account = model.account {
                        LabeledContent("Name", value: account.displayName.isEmpty ? account.login : account.displayName)
                        LabeledContent("Login", value: account.login)
                        LabeledContent("User ID", value: String(account.uid))
                        LabeledContent("Subscription", value: account.hasPlus ? "Plus / active" : "Not detected")
                    } else {
                        Text("Not signed in")
                            .foregroundStyle(.secondary)
                    }
                }

                Section {
                    Picker("Quality", selection: $model.quality) {
                        Text("Economy (up to 192 kbps)").tag("nq")
                        Text("High (256 kbps and up)").tag("hq")
                        Text("Lossless (when available)").tag("lossless")
                    }
                    Toggle("Non-Plus / ad-free", isOn: $model.nonPlusMode)
                } header: {
                    Text("Playback")
                } footer: {
                    Text("The quality is a preference. If a track is not offered at that level, the best available stream is used. "
                         + "Non-Plus mode requests web-player streams without ad prerolls and never loads ads; "
                         + "it is always active on accounts without Yandex Plus. Full-length streams are still "
                         + "subject to what Yandex serves for your account.")
                }

                Section("Background playback") {
                    Text("Audio continues when the app is backgrounded or the phone is locked. Lock-screen and Control Center controls are available.")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }

                Section {
                    Button(role: .destructive) {
                        confirmingSignOut = true
                    } label: {
                        Label("Sign out", systemImage: "rectangle.portrait.and.arrow.right")
                    }
                }
            }
            .navigationTitle("Settings")
            .confirmationDialog("Sign out of this account?", isPresented: $confirmingSignOut) {
                Button("Sign out", role: .destructive) { model.signOut() }
                Button("Cancel", role: .cancel) {}
            } message: {
                Text("The OAuth token is removed from the Keychain.")
            }
        }
    }
}
