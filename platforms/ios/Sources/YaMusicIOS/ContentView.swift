import SwiftUI

@main
@MainActor
struct YaMusicApp: App {
    @StateObject private var model = AppModel()

    var body: some Scene {
        WindowGroup {
            RootView()
                .environmentObject(model)
                .environmentObject(model.downloads)
                .tint(Color(red: 1.0, green: 0.80, blue: 0.05))
                .preferredColorScheme(.dark)
        }
    }
}

@MainActor
struct RootView: View {
    @EnvironmentObject private var model: AppModel

    var body: some View {
        Group {
            if !model.isSignedIn {
                LoginView()
            } else if model.account == nil {
                if let error = model.bootError {
                    VStack(spacing: 16) {
                        Image(systemName: "wifi.exclamationmark")
                            .font(.largeTitle)
                            .foregroundStyle(.tint)
                        Text("Could not reach Yandex Music")
                            .font(.headline)
                        Text(error)
                            .font(.footnote)
                            .foregroundStyle(.secondary)
                            .multilineTextAlignment(.center)
                        Button("Try again") { model.retryBootstrap() }
                            .buttonStyle(.borderedProminent)
                        Button("Sign out", role: .destructive) { model.signOut() }
                            .font(.footnote)
                    }
                    .padding(32)
                } else {
                    ProgressView("Loading your library…")
                }
            } else {
                MainView()
            }
        }
        .task { await model.bootstrap() }
        .alert("Something went wrong", isPresented: Binding(
            get: { model.errorMessage != nil },
            set: { if !$0 { model.errorMessage = nil } }
        )) {
            Button("OK") { model.errorMessage = nil }
        } message: {
            Text(model.errorMessage ?? "")
        }
    }
}

// MARK: - Login

@MainActor
struct LoginView: View {
    @EnvironmentObject private var model: AppModel
    @State private var tokenText = ""
    @State private var tokenBusy = false

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(spacing: 26) {
                    VStack(spacing: 10) {
                        Image(systemName: "waveform.circle.fill")
                            .font(.system(size: 62))
                            .foregroundStyle(.tint)
                        Text("YaMusic C++")
                            .font(.largeTitle.bold())
                        Text("An unofficial Yandex Music client")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                    }
                    .padding(.top, 24)

                    deviceCard
                    tokenCard

                    if let error = model.loginError {
                        Text(error)
                            .font(.footnote)
                            .foregroundStyle(.red)
                            .multilineTextAlignment(.center)
                    }

                    Text("Full-length playback requires a Yandex Music subscription. The client talks directly to api.music.yandex.net; nothing is proxied through a third party.")
                        .font(.caption2)
                        .foregroundStyle(.tertiary)
                        .multilineTextAlignment(.center)
                }
                .padding(24)
            }
            .navigationTitle("Sign in")
            .navigationBarTitleDisplayMode(.inline)
        }
    }

    private var deviceCard: some View {
        VStack(alignment: .leading, spacing: 14) {
            Label("Sign in with a code", systemImage: "number.square")
                .font(.headline)
            Text("Request a device code, open the link and confirm it. The app receives a token automatically.")
                .font(.footnote)
                .foregroundStyle(.secondary)

            if let code = model.deviceCode {
                VStack(alignment: .leading, spacing: 8) {
                    Text(code.userCode)
                        .font(.system(size: 38, weight: .bold, design: .monospaced))
                        .foregroundStyle(.tint)
                        .textSelection(.enabled)
                    if let url = URL(string: code.verificationURL) {
                        Link("Open \(code.verificationURL)", destination: url)
                            .font(.callout)
                    }
                }
            }

            if let status = model.deviceStatus {
                Text(status)
                    .font(.footnote)
                    .foregroundStyle(.secondary)
            }

            HStack {
                if model.deviceCode == nil {
                    Button {
                        model.startDeviceLogin()
                    } label: {
                        Label(model.loginBusy ? "Requesting…" : "Get a code", systemImage: "arrow.right.circle")
                    }
                    .buttonStyle(.borderedProminent)
                    .disabled(model.loginBusy)
                } else {
                    ProgressView()
                        .controlSize(.small)
                    Text("Waiting for confirmation…")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                    Spacer()
                    Button("Cancel", role: .cancel) { model.cancelDeviceLogin() }
                        .buttonStyle(.bordered)
                }
            }
        }
        .padding(18)
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 18, style: .continuous))
    }

    private var tokenCard: some View {
        VStack(alignment: .leading, spacing: 14) {
            Label("Paste an OAuth token", systemImage: "key")
                .font(.headline)
            Text("Useful when you already have a token from another Yandex Music client.")
                .font(.footnote)
                .foregroundStyle(.secondary)
            SecureField("OAuth token", text: $tokenText)
                .textInputAutocapitalization(.never)
                .autocorrectionDisabled()
                .textFieldStyle(.roundedBorder)
            Button {
                submitToken()
            } label: {
                if tokenBusy {
                    ProgressView().controlSize(.small)
                } else {
                    Label("Sign in", systemImage: "arrow.right.to.line")
                }
            }
            .buttonStyle(.borderedProminent)
            .disabled(tokenBusy || tokenText.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
        }
        .padding(18)
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 18, style: .continuous))
    }

    private func submitToken() {
        tokenBusy = true
        Task {
            defer { tokenBusy = false }
            do {
                try await model.signIn(token: tokenText)
                tokenText = ""
            } catch {
                model.loginError = error.localizedDescription
            }
        }
    }
}

// MARK: - Main shell

@MainActor
struct MainView: View {
    @EnvironmentObject private var model: AppModel
    @State private var lyricsTrack: Track?

    var body: some View {
        TabView {
            tab(SearchView())
                .tabItem { Label("Search", systemImage: "magnifyingglass") }
            tab(LikedView())
                .tabItem { Label("Liked", systemImage: "heart") }
            tab(PlaylistsView())
                .tabItem { Label("Playlists", systemImage: "music.note.list") }
            tab(DownloadsView())
                .tabItem { Label("Downloads", systemImage: "arrow.down.circle") }
            tab(SettingsView())
                .tabItem { Label("Settings", systemImage: "gearshape") }
        }
        .sheet(item: $lyricsTrack) { track in
            LyricsView(player: model.player, track: track)
                .environmentObject(model)
                .environmentObject(model.downloads)
                .presentationDragIndicator(.visible)
        }
    }

    /// Insets the player bar *inside* each tab so it sits above the tab bar.
    /// Insetting the TabView itself makes iOS draw the bar over the tabs,
    /// which hides Search/Liked/Playlists/Downloads/Settings on first play.
    @ViewBuilder
    private func tab<Content: View>(_ content: Content) -> some View {
        content.safeAreaInset(edge: .bottom, spacing: 0) {
            if model.nowPlaying != nil {
                PlayerBar(player: model.player) {
                    lyricsTrack = model.nowPlaying
                }
            }
        }
    }
}

// MARK: - Search

@MainActor
struct SearchView: View {
    @EnvironmentObject private var model: AppModel
    @State private var query = ""
    @State private var scope: SearchScope = .all

    private enum SearchScope: String, CaseIterable, Identifiable {
        case all = "All"
        case tracks = "Tracks"
        case albums = "Albums"
        case artists = "Artists"
        var id: String { rawValue }
    }

    var body: some View {
        NavigationStack {
            VStack(spacing: 0) {
                Picker("Search results", selection: $scope) {
                    ForEach(SearchScope.allCases) { scope in
                        Text(scope.rawValue).tag(scope)
                    }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .padding(.horizontal)
                .padding(.bottom, 8)

                Group {
                    if model.searching {
                        ProgressView("Searching…")
                    } else if let error = model.searchError {
                        EmptyStateView("Search failed", systemImage: "wifi.exclamationmark", message: error)
                    } else {
                        switch scope {
                        case .all:
                            if model.searchResults.isEmpty,
                               model.albumResults.isEmpty,
                               model.artistResults.isEmpty {
                                EmptyStateView("Find something to play", systemImage: "magnifyingglass",
                                               message: "Search for tracks, albums or artists.")
                            } else {
                                List {
                                    if !model.artistResults.isEmpty {
                                        Section("Artists") {
                                            ForEach(model.artistResults) { artist in
                                                NavigationLink(value: artist) {
                                                    ArtistRow(artist: artist)
                                                }
                                            }
                                        }
                                    }
                                    if !model.albumResults.isEmpty {
                                        Section("Albums") {
                                            ForEach(model.albumResults) { album in
                                                NavigationLink(value: album) {
                                                    AlbumRow(album: album)
                                                }
                                            }
                                        }
                                    }
                                    if !model.searchResults.isEmpty {
                                        Section("Tracks") {
                                            ForEach(model.searchResults) { track in
                                                TrackRow(track: track,
                                                         isCurrent: model.nowPlaying?.fullId == track.fullId) {
                                                    model.play(track: track, from: model.searchResults)
                                                }
                                            }
                                        }
                                    }
                                }
                                .listStyle(.plain)
                            }
                        case .tracks:
                            if model.searchResults.isEmpty {
                                EmptyStateView("Find something to play", systemImage: "magnifyingglass",
                                               message: "Search the Yandex Music catalogue for tracks.")
                            } else {
                                List {
                                    ForEach(model.searchResults) { track in
                                        TrackRow(track: track,
                                                 isCurrent: model.nowPlaying?.fullId == track.fullId) {
                                            model.play(track: track, from: model.searchResults)
                                        }
                                    }
                                }
                                .listStyle(.plain)
                            }
                        case .albums:
                            if model.albumResults.isEmpty {
                                EmptyStateView("No albums found", systemImage: "square.stack",
                                               message: "Search for an artist or album to download a whole release.")
                            } else {
                                List(model.albumResults) { album in
                                    NavigationLink(value: album) {
                                        AlbumRow(album: album)
                                    }
                                }
                                .listStyle(.plain)
                            }
                        case .artists:
                            if model.artistResults.isEmpty {
                                EmptyStateView("No artists found", systemImage: "person.2",
                                               message: "Search for an artist to see their tracks and albums.")
                            } else {
                                List(model.artistResults) { artist in
                                    NavigationLink(value: artist) {
                                        ArtistRow(artist: artist)
                                    }
                                }
                                .listStyle(.plain)
                            }
                        }
                    }
                }
            }
            .navigationTitle("YaMusic")
            .searchable(text: $query, placement: .navigationBarDrawer(displayMode: .always),
                        prompt: "Tracks, artists, albums")
            .onSubmit(of: .search) {
                Task { await model.search(query) }
            }
            .navigationDestination(for: Album.self) { album in
                AlbumDetailView(album: album)
            }
            .navigationDestination(for: Artist.self) { artist in
                ArtistDetailView(artist: artist)
            }
        }
    }
}

// MARK: - Liked

@MainActor
struct LikedView: View {
    @EnvironmentObject private var model: AppModel

    var body: some View {
        NavigationStack {
            Group {
                if model.likedLoading && model.likedTracks.isEmpty {
                    ProgressView("Loading liked tracks…")
                } else if let error = model.likedError, model.likedTracks.isEmpty {
                    EmptyStateView("Could not load likes", systemImage: "heart.slash", message: error)
                } else if model.likedTracks.isEmpty {
                    EmptyStateView("No liked tracks yet", systemImage: "heart",
                                               message: "Tracks you like in Yandex Music appear here.")
                } else {
                    List {
                        ForEach(model.likedTracks) { track in
                            TrackRow(track: track,
                                     isCurrent: model.nowPlaying?.fullId == track.fullId) {
                                model.play(track: track, from: model.likedTracks)
                            }
                        }
                    }
                    .listStyle(.plain)
                }
            }
            .navigationTitle("Liked")
            .toolbar {
                ToolbarItem(placement: .navigationBarTrailing) {
                    DownloadAllButton(tracks: model.likedTracks,
                                      title: "Liked tracks",
                                      compact: true)
                }
            }
            .refreshable { await model.loadLiked() }
            .task {
                if model.likedTracks.isEmpty { await model.loadLiked() }
            }
        }
    }
}

// MARK: - Playlists

@MainActor
struct PlaylistsView: View {
    @EnvironmentObject private var model: AppModel

    var body: some View {
        NavigationStack {
            Group {
                if model.playlistsLoading && model.playlists.isEmpty {
                    ProgressView("Loading playlists…")
                } else if let error = model.playlistsError, model.playlists.isEmpty {
                    EmptyStateView("Could not load playlists", systemImage: "music.note.list", message: error)
                } else if model.playlists.isEmpty {
                    EmptyStateView("No playlists", systemImage: "music.note.list",
                                               message: "Your Yandex Music playlists appear here.")
                } else {
                    List(model.playlists) { playlist in
                        HStack(spacing: 8) {
                            NavigationLink(value: playlist) {
                                PlaylistRow(playlist: playlist)
                            }
                            DownloadPlaylistButton(playlist: playlist)
                        }
                        .swipeActions(edge: .trailing, allowsFullSwipe: false) {
                            Button {
                                model.downloadPlaylist(playlist)
                            } label: {
                                Label("Download", systemImage: "arrow.down.circle")
                            }
                            .tint(.accentColor)
                        }
                    }
                    .listStyle(.plain)
                }
            }
            .navigationTitle("Playlists")
            .navigationDestination(for: Playlist.self) { playlist in
                PlaylistDetailView(playlist: playlist)
            }
            .refreshable { await model.loadPlaylists() }
            .task {
                if model.playlists.isEmpty { await model.loadPlaylists() }
            }
        }
    }
}

@MainActor
struct PlaylistRow: View {
    let playlist: Playlist

    var body: some View {
        HStack(spacing: 12) {
            CoverImage(url: playlist.coverURL, size: 52)
            VStack(alignment: .leading, spacing: 3) {
                Text(playlist.title)
                    .font(.body.weight(.medium))
                    .lineLimit(1)
                Text("\(playlist.ownerName.isEmpty ? "Yandex Music" : playlist.ownerName) · \(playlist.trackCount) tracks")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
        }
        .padding(.vertical, 2)
    }
}

@MainActor
struct PlaylistDetailView: View {
    @EnvironmentObject private var model: AppModel
    let playlist: Playlist

    private var current: Playlist { model.selectedPlaylist ?? playlist }

    var body: some View {
        List {
            Section {
                VStack(alignment: .leading, spacing: 14) {
                    HStack(spacing: 16) {
                        CoverImage(url: current.coverURL, size: 104)
                        VStack(alignment: .leading, spacing: 6) {
                            Text(current.title)
                                .font(.title3.bold())
                                .lineLimit(2)
                            Text(current.ownerName.isEmpty ? "Yandex Music" : current.ownerName)
                                .font(.subheadline)
                                .foregroundStyle(.secondary)
                            Text("\(current.trackCount) tracks")
                                .font(.caption)
                                .foregroundStyle(.tertiary)
                        }
                    }
                    if !current.description.isEmpty {
                        Text(current.description)
                            .font(.footnote)
                            .foregroundStyle(.secondary)
                            .lineLimit(4)
                    }
                    HStack(spacing: 10) {
                        Button {
                            guard let first = model.playlistTracks.first else { return }
                            model.play(track: first, from: model.playlistTracks)
                        } label: {
                            Label("Play", systemImage: "play.fill").frame(maxWidth: .infinity)
                        }
                        .buttonStyle(.borderedProminent)
                        .disabled(model.playlistTracks.isEmpty)

                        DownloadAllButton(tracks: model.playlistTracks,
                                          title: current.title,
                                          compact: true)
                            .buttonStyle(.bordered)
                            .disabled(model.playlistTracks.isEmpty)
                    }
                }
                .padding(.vertical, 8)
            }
            .listRowInsets(EdgeInsets(top: 8, leading: 16, bottom: 8, trailing: 16))

            Section {
                if model.playlistLoading {
                    HStack { Spacer(); ProgressView(); Spacer() }
                } else if let error = model.playlistError {
                    Text(error).font(.footnote).foregroundStyle(.red)
                } else {
                    ForEach(model.playlistTracks) { track in
                        TrackRow(track: track,
                                 isCurrent: model.nowPlaying?.fullId == track.fullId) {
                            model.play(track: track, from: model.playlistTracks)
                        }
                    }
                }
            }
        }
        .listStyle(.plain)
        .navigationTitle(current.title)
        .navigationBarTitleDisplayMode(.inline)
        .task { model.openPlaylist(playlist) }
        .onDisappear { model.closePlaylist() }
    }
}

// MARK: - Albums

@MainActor
struct AlbumRow: View {
    let album: Album

    var body: some View {
        HStack(spacing: 12) {
            CoverImage(url: album.coverURL, size: 52)
            VStack(alignment: .leading, spacing: 3) {
                Text(album.displayTitle)
                    .font(.body.weight(.medium))
                    .lineLimit(1)
                Text(album.artistLine.isEmpty ? "Various artists" : album.artistLine)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                if album.year > 0 {
                    Text(String(album.year))
                        .font(.caption2)
                        .foregroundStyle(.tertiary)
                }
            }
        }
        .padding(.vertical, 2)
    }
}

@MainActor
struct AlbumDetailView: View {
    @EnvironmentObject private var model: AppModel
    @State private var album: Album
    @State private var tracks: [Track] = []
    @State private var loading = true
    @State private var error: String?

    init(album: Album) {
        _album = State(initialValue: album)
    }

    var body: some View {
        List {
            Section {
                VStack(alignment: .leading, spacing: 14) {
                    HStack(spacing: 16) {
                        CoverImage(url: album.coverURL, size: 104)
                        VStack(alignment: .leading, spacing: 6) {
                            Text(album.displayTitle)
                                .font(.title3.bold())
                                .lineLimit(2)
                            Text(album.artistLine.isEmpty ? "Various artists" : album.artistLine)
                                .font(.subheadline)
                                .foregroundStyle(.secondary)
                                .lineLimit(2)
                            if album.year > 0 {
                                Text(String(album.year))
                                    .font(.caption)
                                    .foregroundStyle(.tertiary)
                            }
                            Text(tracks.isEmpty ? "Album" : "\(tracks.count) tracks")
                                .font(.caption)
                                .foregroundStyle(.tertiary)
                        }
                    }
                    HStack(spacing: 10) {
                        Button {
                            guard let first = tracks.first else { return }
                            model.play(track: first, from: tracks)
                        } label: {
                            Label("Play", systemImage: "play.fill").frame(maxWidth: .infinity)
                        }
                        .buttonStyle(.borderedProminent)
                        .disabled(tracks.isEmpty)

                        DownloadAllButton(tracks: tracks,
                                          title: album.displayTitle,
                                          compact: true) {
                            model.downloadAlbum(album, tracks: tracks)
                        }
                        .buttonStyle(.bordered)
                        .disabled(tracks.isEmpty)
                    }
                }
                .padding(.vertical, 8)
            }
            .listRowInsets(EdgeInsets(top: 8, leading: 16, bottom: 8, trailing: 16))

            Section {
                if loading {
                    HStack { Spacer(); ProgressView(); Spacer() }
                } else if let error {
                    VStack(alignment: .leading, spacing: 8) {
                        Text(error).font(.footnote).foregroundStyle(.red)
                        Button("Try again") {
                            Task { await load(force: true) }
                        }
                        .buttonStyle(.bordered)
                    }
                } else {
                    ForEach(tracks) { track in
                        TrackRow(track: track,
                                 isCurrent: model.nowPlaying?.fullId == track.fullId) {
                            model.play(track: track, from: tracks)
                        }
                    }
                }
            }
        }
        .listStyle(.plain)
        .navigationTitle(album.displayTitle)
        .navigationBarTitleDisplayMode(.inline)
        .task { await load() }
    }

    private func load(force: Bool = false) async {
        guard force || tracks.isEmpty else { return }
        guard album.id != 0 else {
            loading = false
            error = "This album has no id, so its tracks cannot be loaded."
            return
        }
        loading = true
        error = nil
        defer { loading = false }
        do {
            let result = try await model.albumTracks(albumId: album.id)
            if let loaded = result.album { album = loaded }
            tracks = result.tracks
            if tracks.isEmpty {
                error = "This album returned no tracks. Tap Try again, or open it from Search → Albums."
            }
        } catch {
            self.error = error.localizedDescription
        }
    }
}

// MARK: - Artists

@MainActor
struct ArtistRow: View {
    let artist: Artist

    var body: some View {
        HStack(spacing: 12) {
            CoverImage(url: artist.coverURL, size: 52)
            VStack(alignment: .leading, spacing: 3) {
                Text(artist.displayName)
                    .font(.body.weight(.medium))
                    .lineLimit(1)
                Text("Artist")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
        }
        .padding(.vertical, 2)
    }
}

@MainActor
struct ArtistDetailView: View {
    @EnvironmentObject private var model: AppModel
    let artist: Artist

    @State private var tracks: [Track] = []
    @State private var albums: [Album] = []
    @State private var loading = true
    @State private var error: String?
    @State private var section: ArtistSection = .tracks

    private enum ArtistSection: String, CaseIterable, Identifiable {
        case tracks = "Music"
        case albums = "Albums"
        var id: String { rawValue }
    }

    private var summary: String {
        var parts: [String] = []
        if !tracks.isEmpty { parts.append("\(tracks.count) tracks") }
        if !albums.isEmpty { parts.append("\(albums.count) albums") }
        return parts.isEmpty ? "Loading…" : parts.joined(separator: " · ")
    }

    var body: some View {
        List {
            Section {
                VStack(alignment: .leading, spacing: 14) {
                    HStack(spacing: 16) {
                        CoverImage(url: artist.coverURL, size: 104)
                        VStack(alignment: .leading, spacing: 6) {
                            Text(artist.displayName)
                                .font(.title3.bold())
                                .lineLimit(2)
                            Text("Artist")
                                .font(.subheadline)
                                .foregroundStyle(.secondary)
                            Text(summary)
                                .font(.caption)
                                .foregroundStyle(.tertiary)
                        }
                    }
                    HStack(spacing: 10) {
                        Button {
                            guard let first = tracks.first else { return }
                            model.play(track: first, from: tracks)
                        } label: {
                            Label("Play", systemImage: "play.fill").frame(maxWidth: .infinity)
                        }
                        .buttonStyle(.borderedProminent)
                        .disabled(tracks.isEmpty)

                        DownloadAllButton(tracks: tracks,
                                          title: artist.displayName,
                                          compact: true)
                            .buttonStyle(.bordered)
                            .disabled(tracks.isEmpty)
                    }
                    Picker("Artist section", selection: $section) {
                        ForEach(ArtistSection.allCases) { section in
                            Text(section.rawValue).tag(section)
                        }
                    }
                    .pickerStyle(.segmented)
                    .labelsHidden()
                }
                .padding(.vertical, 8)
            }
            .listRowInsets(EdgeInsets(top: 8, leading: 16, bottom: 8, trailing: 16))

            Section {
                if loading {
                    HStack { Spacer(); ProgressView(); Spacer() }
                } else if let error {
                    Text(error).font(.footnote).foregroundStyle(.red)
                } else if section == .tracks {
                    if tracks.isEmpty {
                        Text("No tracks found for this artist.")
                            .font(.footnote)
                            .foregroundStyle(.secondary)
                    } else {
                        ForEach(tracks) { track in
                            TrackRow(track: track,
                                     isCurrent: model.nowPlaying?.fullId == track.fullId) {
                                model.play(track: track, from: tracks)
                            }
                        }
                    }
                } else {
                    if albums.isEmpty {
                        Text("No albums found for this artist.")
                            .font(.footnote)
                            .foregroundStyle(.secondary)
                    } else {
                        ForEach(albums) { album in
                            NavigationLink(value: album) {
                                AlbumRow(album: album)
                            }
                        }
                    }
                }
            }
        }
        .listStyle(.plain)
        .navigationTitle(artist.displayName)
        .navigationBarTitleDisplayMode(.inline)
        .task { await load() }
    }

    private func load() async {
        guard tracks.isEmpty, albums.isEmpty else { return }
        loading = true
        error = nil
        var firstError: String?
        do {
            tracks = try await model.artistTracks(artistId: artist.id)
        } catch {
            firstError = error.localizedDescription
        }
        do {
            albums = try await model.artistAlbums(artistId: artist.id)
        } catch {
            if firstError == nil { firstError = error.localizedDescription }
        }
        if tracks.isEmpty, albums.isEmpty {
            error = firstError ?? "This artist has no tracks or albums."
        }
        loading = false
    }
}

// MARK: - Downloads

@MainActor
struct DownloadsView: View {
    @EnvironmentObject private var model: AppModel
    @EnvironmentObject private var downloads: DownloadStore

    private var groups: [DownloadAlbumGroup] { downloads.albumGroups }

    var body: some View {
        NavigationStack {
            Group {
                if downloads.entries.isEmpty {
                    EmptyStateView("Nothing downloaded", systemImage: "arrow.down.circle",
                                   message: "Tap the download icon next to a track, or download a whole album, playlist or your liked tracks.")
                } else {
                    List {
                        ForEach(groups) { group in
                            Section {
                                ForEach(group.entries) { entry in
                                    TrackRow(track: entry.track,
                                             isCurrent: model.nowPlaying?.fullId == entry.track.fullId) {
                                        model.play(track: entry.track, from: group.tracks)
                                    }
                                }
                                .onDelete { offsets in
                                    offsets.map { group.entries[$0] }.forEach(downloads.remove)
                                }
                            } header: {
                                HStack(spacing: 10) {
                                    CoverImage(url: group.coverURL, size: 34)
                                    VStack(alignment: .leading, spacing: 2) {
                                        Text(group.title)
                                            .font(.subheadline.weight(.semibold))
                                            .textCase(nil)
                                            .lineLimit(1)
                                        Text(group.artist)
                                            .font(.caption2)
                                            .foregroundStyle(.secondary)
                                            .textCase(nil)
                                            .lineLimit(1)
                                    }
                                    Spacer(minLength: 4)
                                    Text("\(group.entries.count)")
                                        .font(.caption.monospacedDigit())
                                        .foregroundStyle(.secondary)
                                }
                                .padding(.vertical, 2)
                            } footer: {
                                if let batch = downloads.batch, batch.title == group.title {
                                    Text("Downloading \(batch.completed)/\(batch.total)…")
                                }
                            }
                        }
                    }
                    .listStyle(.plain)
                    .safeAreaInset(edge: .bottom, spacing: 0) {
                        Text("\(downloads.entries.count) tracks · \(groups.count) albums · \(downloads.totalSizeText) · plays without a connection")
                            .font(.caption2)
                            .foregroundStyle(.secondary)
                            .frame(maxWidth: .infinity)
                            .padding(.vertical, 6)
                            .background(.bar)
                    }
                }
            }
            .navigationTitle("Downloads")
            .toolbar {
                if !downloads.entries.isEmpty {
                    ToolbarItem(placement: .navigationBarTrailing) {
                        EditButton()
                    }
                }
            }
        }
    }
}

// MARK: - Rows

@MainActor
struct TrackRow: View {
    @EnvironmentObject private var model: AppModel
    @EnvironmentObject private var downloads: DownloadStore

    let track: Track
    let isCurrent: Bool
    let onPlay: () -> Void

    var body: some View {
        HStack(spacing: 8) {
            Button(action: onPlay) {
                HStack(spacing: 12) {
                    CoverImage(url: track.coverURL, size: 46)
                    VStack(alignment: .leading, spacing: 3) {
                        Text(track.displayTitle)
                            .font(.body.weight(isCurrent ? .semibold : .regular))
                            .foregroundStyle(isCurrent ? Color.accentColor : .primary)
                            .lineLimit(1)
                        Text(track.artistLine)
                            .font(.caption)
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                    }
                    Spacer(minLength: 8)
                    if isCurrent {
                        Image(systemName: "waveform")
                            .font(.caption)
                            .foregroundStyle(.tint)
                    }
                    Text(track.durationText)
                        .font(.caption.monospacedDigit())
                        .foregroundStyle(.secondary)
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)

            downloadControl
        }
        .padding(.vertical, 2)
        .contextMenu {
            Button {
                model.download(track: track)
            } label: {
                Label("Download track", systemImage: "arrow.down.circle")
            }
            .disabled(downloads.isDownloaded(track) || downloads.isDownloading(track))

            Button {
                model.downloadAlbum(containing: track)
            } label: {
                Label("Download album", systemImage: "square.stack")
            }
            .disabled(track.albumId == 0)
        }
    }

    @ViewBuilder
    private var downloadControl: some View {
        if downloads.isDownloaded(track) {
            Image(systemName: "arrow.down.circle.fill")
                .foregroundStyle(.tint)
                .frame(width: 30, height: 30)
                .accessibilityLabel("Downloaded")
        } else if downloads.isDownloading(track) {
            ProgressView()
                .controlSize(.mini)
                .frame(width: 30, height: 30)
                .accessibilityLabel("Downloading")
        } else {
            Button {
                model.download(track: track)
            } label: {
                Image(systemName: "arrow.down.circle")
                    .frame(width: 30, height: 30)
            }
            .buttonStyle(.plain)
            .foregroundStyle(.secondary)
            .accessibilityLabel("Download \(track.displayTitle)")
        }
    }
}

/// Toolbar/header control that downloads every missing track in a list
/// (an album, a playlist or the liked tracks) and shows the batch progress.
@MainActor
struct DownloadAllButton: View {
    @EnvironmentObject private var model: AppModel
    @EnvironmentObject private var downloads: DownloadStore

    let tracks: [Track]
    let title: String
    var compact = false
    var action: (() -> Void)?

    private var pending: [Track] {
        tracks.filter { !downloads.isDownloaded($0) && !downloads.isDownloading($0) }
    }

    private var running: DownloadBatch? {
        guard let batch = downloads.batch, batch.title == title else { return nil }
        return batch
    }

    var body: some View {
        Button {
            if let action {
                action()
            } else {
                model.downloadAll(tracks, title: title)
            }
        } label: {
            if let running {
                HStack(spacing: 6) {
                    ProgressView().controlSize(.mini)
                    if !compact {
                        Text("\(running.completed)/\(running.total)")
                            .font(.caption.monospacedDigit())
                    }
                }
            } else if pending.isEmpty {
                Image(systemName: "arrow.down.circle.fill")
                    .foregroundStyle(.tint)
                    .accessibilityLabel("All tracks downloaded")
            } else if compact {
                Image(systemName: "arrow.down.circle")
                    .accessibilityLabel("Download all \(pending.count) tracks")
            } else {
                Label("Download all", systemImage: "arrow.down.circle")
            }
        }
        .disabled(running != nil || pending.isEmpty)
    }
}

/// A playlist row's trailing button: fetches the track list and downloads it.
@MainActor
struct DownloadPlaylistButton: View {
    @EnvironmentObject private var model: AppModel
    @EnvironmentObject private var downloads: DownloadStore
    let playlist: Playlist

    private var running: DownloadBatch? {
        guard let batch = downloads.batch, batch.title == playlist.title else { return nil }
        return batch
    }

    var body: some View {
        if let running {
            HStack(spacing: 4) {
                ProgressView().controlSize(.mini)
                Text("\(running.completed)/\(running.total)")
                    .font(.caption2.monospacedDigit())
            }
            .frame(minWidth: 30)
        } else {
            Button {
                model.downloadPlaylist(playlist)
            } label: {
                Image(systemName: "arrow.down.circle")
                    .frame(width: 30, height: 30)
            }
            .buttonStyle(.plain)
            .foregroundStyle(.secondary)
            .disabled(downloads.batch != nil)
            .accessibilityLabel("Download \(playlist.title)")
        }
    }
}

@MainActor
struct CoverImage: View {
    let url: URL?
    let size: CGFloat

    var body: some View {
        AsyncImage(url: url, transaction: Transaction(animation: .easeOut(duration: 0.2))) { phase in
            switch phase {
            case .success(let image):
                image.resizable().scaledToFill()
            case .failure:
                placeholder
            case .empty:
                placeholder.overlay(ProgressView().controlSize(.mini))
            @unknown default:
                placeholder
            }
        }
        .frame(width: size, height: size)
        .background(Color.white.opacity(0.08))
        .clipShape(RoundedRectangle(cornerRadius: size > 60 ? 12 : 7, style: .continuous))
    }

    private var placeholder: some View {
        Image(systemName: "music.note")
            .font(.system(size: size * 0.34))
            .foregroundStyle(.secondary)
    }
}

// MARK: - Player bar

@MainActor
struct PlayerBar: View {
    @EnvironmentObject private var model: AppModel
    @ObservedObject var player: PlayerController
    let onShowLyrics: () -> Void

    var body: some View {
        VStack(spacing: 6) {
            HStack(spacing: 12) {
                if let track = player.currentTrack {
                    ZStack {
                        CoverImage(url: track.coverURL, size: 46)
                        if player.isBuffering {
                            RoundedRectangle(cornerRadius: 7, style: .continuous)
                                .fill(Color.black.opacity(0.5))
                                .frame(width: 46, height: 46)
                            ProgressView()
                                .controlSize(.small)
                                .tint(.white)
                        }
                    }
                    VStack(alignment: .leading, spacing: 2) {
                        Text(track.displayTitle)
                            .font(.subheadline.weight(.semibold))
                            .lineLimit(1)
                        Text(player.isBuffering ? "Buffering…" : track.artistLine)
                            .font(.caption)
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                    }
                }
                Spacer(minLength: 4)
                Button { player.seek(to: max(0, player.currentTime - 10)) } label: {
                    Image(systemName: "gobackward.10")
                }
                Button { model.playPrevious() } label: {
                    Image(systemName: "backward.fill")
                }
                Button { model.togglePlayback() } label: {
                    Image(systemName: player.isPlaying ? "pause.circle.fill" : "play.circle.fill")
                        .font(.system(size: 34))
                }
                Button { model.playNext() } label: {
                    Image(systemName: "forward.fill")
                }
                Button { player.seek(to: min(player.currentTime + 10, max(player.duration, 0))) } label: {
                    Image(systemName: "goforward.10")
                }
                Button(action: onShowLyrics) {
                    Image(systemName: "quote.bubble")
                }
            }
            HStack(spacing: 8) {
                Text(timeText(player.currentTime))
                    .font(.caption2.monospacedDigit())
                    .foregroundStyle(.secondary)
                Slider(value: Binding(
                    get: { player.currentTime },
                    set: { player.seek(to: $0) }
                ), in: 0...max(player.duration, 1))
                .tint(.accentColor)
                Text(timeText(player.duration))
                    .font(.caption2.monospacedDigit())
                    .foregroundStyle(.secondary)
            }
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 8)
        .background(.ultraThinMaterial)
        .overlay(alignment: .top) { Divider() }
    }

    private func timeText(_ seconds: Double) -> String {
        guard seconds.isFinite, seconds >= 0 else { return "0:00" }
        let total = Int(seconds)
        return String(format: "%d:%02d", total / 60, total % 60)
    }
}

/// iOS 16-compatible stand-in for `ContentUnavailableView` (iOS 17).
@MainActor
struct EmptyStateView: View {
    let title: String
    let systemImage: String
    var message: String?

    init(_ title: String, systemImage: String, message: String? = nil) {
        self.title = title
        self.systemImage = systemImage
        self.message = message
    }

    var body: some View {
        VStack(spacing: 12) {
            Image(systemName: systemImage)
                .font(.system(size: 46, weight: .regular))
                .foregroundStyle(.secondary)
            Text(title)
                .font(.headline)
            if let message {
                Text(message)
                    .font(.subheadline)
                    .foregroundStyle(.secondary)
                    .multilineTextAlignment(.center)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .padding(32)
    }
}
