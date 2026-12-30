import SwiftUI

/// Synced lyrics sheet. The highlighted line is derived from the player clock,
/// the list follows the active line automatically, and tapping a line seeks.
@MainActor
struct LyricsView: View {
    @EnvironmentObject private var model: AppModel
    @ObservedObject var player: PlayerController
    let track: Track

    @Environment(\.dismiss) private var dismiss
    @State private var lines: [LyricLine] = []
    @State private var plainText = ""
    @State private var loading = true
    @State private var failed = false

    private var activeIndex: Int {
        guard !lines.isEmpty else { return -1 }
        let position = player.currentTime + 0.18
        var active = -1
        for line in lines where line.seconds <= position { active = line.index }
        return active
    }

    var body: some View {
        NavigationStack {
            VStack(spacing: 0) {
                header
                Divider()
                content
                Divider()
                controls
            }
            .background(Color(red: 0.06, green: 0.06, blue: 0.08))
            .navigationTitle("Lyrics")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .navigationBarTrailing) {
                    Button("Done") { dismiss() }
                }
            }
            .task { await load() }
        }
    }

    private var header: some View {
        HStack(spacing: 14) {
            CoverImage(url: track.coverURL, size: 56)
            VStack(alignment: .leading, spacing: 3) {
                Text(track.displayTitle)
                    .font(.headline)
                    .lineLimit(1)
                Text(track.artistLine)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                if !lines.isEmpty {
                    Label("Synced", systemImage: "waveform")
                        .font(.caption2.weight(.semibold))
                        .foregroundStyle(.tint)
                }
            }
            Spacer()
        }
        .padding(.horizontal, 18)
        .padding(.vertical, 12)
    }

    @ViewBuilder
    private var content: some View {
        if loading {
            Spacer()
            ProgressView("Loading lyrics…")
            Spacer()
        } else if failed {
            Spacer()
            EmptyStateView("No lyrics", systemImage: "quote.bubble",
                                   message: "Lyrics are not available for this track.")
            Spacer()
        } else if lines.isEmpty {
            ScrollView {
                Text(plainText)
                    .font(.body)
                    .lineSpacing(6)
                    .multilineTextAlignment(.center)
                    .frame(maxWidth: .infinity)
                    .padding(28)
            }
        } else {
            syncedLines
        }
    }

    private var syncedLines: some View {
        ScrollViewReader { proxy in
            ScrollView {
                LazyVStack(spacing: 22) {
                    ForEach(lines) { line in
                        let isActive = line.index == activeIndex
                        Text(line.text)
                            .font(isActive ? .title3.weight(.bold) : .body)
                            .foregroundStyle(isActive ? Color.accentColor : Color.secondary)
                            .multilineTextAlignment(.center)
                            .frame(maxWidth: .infinity)
                            .padding(.horizontal, 8)
                            .padding(.vertical, 2)
                            .scaleEffect(isActive ? 1.02 : 1.0, anchor: .center)
                            .animation(.easeOut(duration: 0.25), value: isActive)
                            .contentShape(Rectangle())
                            .onTapGesture { player.seek(to: line.seconds) }
                            .id(line.index)
                    }
                }
                .padding(.horizontal, 26)
                .padding(.vertical, 150)
            }
            .onChange(of: activeIndex) { newValue in
                guard newValue >= 0 else { return }
                withAnimation(.easeInOut(duration: 0.40)) {
                    proxy.scrollTo(newValue, anchor: .center)
                }
            }
        }
    }

    private var controls: some View {
        HStack(spacing: 26) {
            Button { model.playPrevious() } label: {
                Image(systemName: "backward.fill")
            }
            Button { model.togglePlayback() } label: {
                Image(systemName: player.isPlaying ? "pause.circle.fill" : "play.circle.fill")
                    .font(.system(size: 42))
            }
            Button { model.playNext() } label: {
                Image(systemName: "forward.fill")
            }
        }
        .padding(.vertical, 12)
    }

    private func load() async {
        let payload = await model.loadLyrics(for: track)
        loading = false
        guard let payload else {
            failed = true
            return
        }
        lines = payload.lines
        plainText = payload.text
        if lines.isEmpty && plainText.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
            failed = true
        }
    }
}
