import Combine
import Foundation

@MainActor
final class AppModel: ObservableObject {
    // Session
    @Published private(set) var token: String?
    @Published private(set) var account: AccountInfo?
    @Published private(set) var booting = false
    @Published private(set) var bootError: String?
    @Published var errorMessage: String?

    // Login
    @Published var loginBusy = false
    @Published var loginError: String?
    @Published var deviceCode: DeviceCode?
    @Published var deviceStatus: String?

    // Library
    @Published private(set) var likedTracks: [Track] = []
    @Published private(set) var likedLoading = false
    @Published private(set) var likedError: String?
    @Published private(set) var playlists: [Playlist] = []
    @Published private(set) var playlistsLoading = false
    @Published private(set) var playlistsError: String?
    @Published private(set) var searchResults: [Track] = []
    @Published private(set) var albumResults: [Album] = []
    @Published private(set) var artistResults: [Artist] = []
    @Published private(set) var searching = false
    @Published private(set) var searchError: String?

    /// The track currently shown in the player bar. Mirrored from the player
    /// so views that observe `AppModel` (rather than `PlayerController`) react
    /// as soon as playback starts instead of waiting for the next redraw.
    @Published private(set) var nowPlaying: Track?

    /// Stream quality preference, persisted across launches.
    @Published var quality: String = UserDefaults.standard.string(forKey: "streamQuality") ?? "hq" {
        didSet { UserDefaults.standard.set(quality, forKey: "streamQuality") }
    }

    /// Non-Plus / ad-free playback: ask for the web player's stream parameters
    /// (which avoid ad prerolls) and never request Yandex's ad-insertion
    /// endpoints. Always active for accounts without Plus.
    @Published var nonPlusMode: Bool = UserDefaults.standard.object(forKey: "nonPlusMode") as? Bool ?? true {
        didSet { UserDefaults.standard.set(nonPlusMode, forKey: "nonPlusMode") }
    }

    var effectiveNonPlus: Bool { nonPlusMode || !(account?.hasPlus ?? false) }

    // Playlist detail
    @Published private(set) var selectedPlaylist: Playlist?
    @Published private(set) var playlistTracks: [Track] = []
    @Published private(set) var playlistLoading = false
    @Published private(set) var playlistError: String?

    let player = PlayerController()
    let downloads = DownloadStore()

    private struct CachedStream {
        let url: URL
        let expires: Date
    }

    private var didBootstrap = false
    private var deviceTask: Task<Void, Never>?
    private var playGeneration = 0
    private var playlistGeneration = 0
    private var lyricsCache: [String: LyricsPayload] = [:]
    private var streamCache: [String: CachedStream] = [:]
    private var streamTasks: [String: Task<URL, Error>] = [:]

    init() {
        if !["nq", "hq", "lossless"].contains(quality) { quality = "hq" }
        token = TokenStore.load()
        player.onAdvance = { [weak self] delta in
            self?.advance(by: delta)
        }
        player.onError = { [weak self] message in
            self?.errorMessage = message
        }
        player.onTrackChange = { [weak self] track in
            self?.nowPlaying = track
        }
    }

    var isSignedIn: Bool { token != nil }
    var uid: Int64 { account?.uid ?? 0 }

    private var api: YandexMusicAPI { YandexMusicAPI(token: token, nonPlus: effectiveNonPlus) }

    // MARK: Session

    func bootstrap() async {
        guard !didBootstrap else { return }
        didBootstrap = true
        guard token != nil else { return }
        booting = true
        bootError = nil
        defer { booting = false }
        do {
            let info = try await api.accountStatus()
            account = info
            await refreshLibrary()
        } catch let error as APIError where error.status == 401 || error.status == 403 {
            // Only an authentication failure should discard the saved token;
            // a transient network outage keeps it for a retry.
            signOut()
            loginError = "Session expired — sign in again."
        } catch {
            bootError = error.localizedDescription
        }
    }

    func retryBootstrap() {
        guard token != nil else { return }
        didBootstrap = false
        Task { await bootstrap() }
    }

    func signIn(token rawToken: String) async throws {
        let value = rawToken.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !value.isEmpty else {
            throw APIError(status: 0, message: "Paste a Yandex Music OAuth token")
        }
        let candidate = YandexMusicAPI(token: value)
        let info = try await candidate.accountStatus()
        token = value
        account = info
        TokenStore.save(value)
        loginError = nil
        errorMessage = nil
        await refreshLibrary()
    }

    func signOut() {
        deviceTask?.cancel()
        deviceTask = nil
        deviceCode = nil
        deviceStatus = nil
        loginBusy = false
        didBootstrap = false
        bootError = nil
        TokenStore.clear()
        token = nil
        account = nil
        likedTracks = []
        playlists = []
        searchResults = []
        albumResults = []
        artistResults = []
        selectedPlaylist = nil
        playlistTracks = []
        lyricsCache = [:]
        streamCache = [:]
        player.queue = []
        player.queueIndex = -1
        player.stop()
    }

    // MARK: Device login

    func startDeviceLogin() {
        cancelDeviceLogin()
        loginError = nil
        loginBusy = true
        deviceStatus = "Requesting a code…"
        deviceTask = Task { [weak self] in
            guard let self else { return }
            do {
                let code = try await self.api.requestDeviceCode()
                self.deviceCode = code
                self.deviceStatus = "Open \(code.verificationURL) and enter the code."
                self.loginBusy = false
                let deadline = Date().addingTimeInterval(TimeInterval(code.expiresIn))
                while !Task.isCancelled, Date() < deadline {
                    try await Task.sleep(for: .seconds(Double(max(code.interval, 3))))
                    if let newToken = try await self.api.pollDeviceToken(deviceCode: code.deviceCode) {
                        try await self.signIn(token: newToken)
                        self.deviceCode = nil
                        self.deviceStatus = nil
                        return
                    }
                }
                if !Task.isCancelled {
                    self.deviceStatus = "The code expired. Generate a new one."
                    self.deviceCode = nil
                }
            } catch is CancellationError {
                // Expected when the sheet is dismissed.
            } catch {
                self.loginError = error.localizedDescription
                self.deviceStatus = nil
            }
            self.loginBusy = false
        }
    }

    func cancelDeviceLogin() {
        deviceTask?.cancel()
        deviceTask = nil
        deviceCode = nil
        deviceStatus = nil
        loginBusy = false
    }

    // MARK: Library

    func refreshLibrary() async {
        guard uid != 0 else { return }
        await loadLiked()
        await loadPlaylists()
    }

    func loadLiked() async {
        guard uid != 0 else { return }
        likedLoading = true
        likedError = nil
        defer { likedLoading = false }
        do {
            likedTracks = try await api.likedTracks(uid: uid)
        } catch {
            likedError = error.localizedDescription
        }
    }

    func loadPlaylists() async {
        guard uid != 0 else { return }
        playlistsLoading = true
        playlistsError = nil
        defer { playlistsLoading = false }
        do {
            playlists = try await api.userPlaylists(uid: uid)
        } catch {
            playlistsError = error.localizedDescription
        }
    }

    func search(_ text: String) async {
        let query = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !query.isEmpty else {
            searchResults = []
            albumResults = []
            artistResults = []
            return
        }
        searching = true
        searchError = nil
        defer { searching = false }
        do {
            let result = try await api.search(query)
            searchResults = result.tracks
            albumResults = result.albums
            artistResults = result.artists
        } catch {
            searchError = error.localizedDescription
        }
    }

    func albumTracks(albumId: Int64) async throws -> (album: Album?, tracks: [Track]) {
        try await api.albumWithTracks(albumId: albumId)
    }

    func artistTracks(artistId: Int64) async throws -> [Track] {
        try await api.artistTracks(artistId: artistId)
    }

    func artistAlbums(artistId: Int64) async throws -> [Album] {
        try await api.artistAlbums(artistId: artistId)
    }

    func openPlaylist(_ playlist: Playlist) {
        selectedPlaylist = playlist
        playlistTracks = []
        playlistLoading = true
        playlistError = nil
        playlistGeneration += 1
        let generation = playlistGeneration
        Task {
            do {
                let (detail, tracks) = try await api.playlistTracks(uid: playlist.uid, kind: playlist.kind)
                guard generation == playlistGeneration else { return }
                selectedPlaylist = detail ?? playlist
                playlistTracks = tracks
            } catch {
                guard generation == playlistGeneration else { return }
                playlistError = error.localizedDescription
            }
            playlistLoading = false
        }
    }

    func closePlaylist() {
        playlistGeneration += 1
        selectedPlaylist = nil
        playlistTracks = []
        playlistLoading = false
        playlistError = nil
    }

    // MARK: Playback

    func play(track: Track, from list: [Track]) {
        let queue = list.isEmpty ? [track] : list
        guard let index = queue.firstIndex(where: { $0.fullId == track.fullId }) else { return }
        player.queue = queue
        player.queueIndex = index
        startPlayback(queue[index])
    }

    func playNext() { advance(by: 1) }
    func playPrevious() { advance(by: -1) }

    func advance(by delta: Int) {
        guard !player.queue.isEmpty else { return }
        let count = player.queue.count
        let next = ((player.queueIndex + delta) % count + count) % count
        startPlayback(player.queue[next])
    }

    func togglePlayback() {
        if player.currentTrack == nil, !player.queue.isEmpty {
            startPlayback(player.queue[max(0, min(player.queueIndex, player.queue.count - 1))])
            return
        }
        player.toggle()
    }

    private func startPlayback(_ track: Track) {
        guard let index = player.queue.firstIndex(where: { $0.fullId == track.fullId }) else { return }
        player.queueIndex = index
        playGeneration += 1
        let generation = playGeneration

        // Show the player bar with a buffering spinner immediately, before the
        // network round-trips for the signed stream URL complete.
        player.prepare(track: track)

        if let local = downloads.localURL(for: track) {
            player.play(track: track, url: local)
            Task { _ = await loadLyrics(for: track) }
            prefetchUpcoming()
            return
        }

        Task {
            do {
                let url = try await streamURL(for: track)
                guard generation == playGeneration else { return }
                player.play(track: track, url: url)
                Task { _ = await loadLyrics(for: track) }
                prefetchUpcoming()
            } catch {
                guard generation == playGeneration else { return }
                player.pause()
                errorMessage = error.localizedDescription
            }
        }
    }

    // MARK: Stream resolution

    /// Resolves a signed stream URL at most once per track/quality and reuses
    /// it for a few minutes, so replaying a track or moving through the queue
    /// does not repeat the download-info → XML round-trips.
    private func streamURL(for track: Track) async throws -> URL {
        let key = "\(track.fullId)#\(quality)"
        if let cached = streamCache[key], cached.expires > Date() {
            return cached.url
        }
        if let existing = streamTasks[key] {
            return try await existing.value
        }

        let api = self.api
        let quality = self.quality
        let task = Task { try await api.streamURL(trackId: track.fullId, quality: quality) }
        streamTasks[key] = task
        do {
            let url = try await task.value
            streamTasks[key] = nil
            streamCache[key] = CachedStream(url: url, expires: Date().addingTimeInterval(600))
            return url
        } catch {
            streamTasks[key] = nil
            throw error
        }
    }

    /// Warms the URL for the next queue item while the current one plays.
    private func prefetchUpcoming() {
        let count = player.queue.count
        guard count > 1 else { return }
        let next = ((player.queueIndex + 1) % count + count) % count
        guard next != player.queueIndex else { return }
        let track = player.queue[next]
        guard !downloads.isDownloaded(track) else { return }
        Task { _ = try? await streamURL(for: track) }
    }

    // MARK: Downloads

    func download(track: Track, trackNumber: Int? = nil) {
        guard !downloads.isDownloaded(track), !downloads.isDownloading(track) else { return }
        Task {
            do {
                let url = try await streamURL(for: track)
                let ok = await downloads.download(track, from: url, trackNumber: trackNumber)
                if !ok, let message = downloads.lastError {
                    downloads.lastError = nil
                    errorMessage = message
                }
            } catch {
                errorMessage = error.localizedDescription
            }
        }
    }

    /// Downloads every missing track in a list (Liked, a playlist, an album).
    /// The DownloadStore exposes the batch progress so the triggering button
    /// can show `completed/total`.
    func downloadAll(_ tracks: [Track], title: String) {
        Task { await downloadBatch(tracks, title: title, numbers: nil) }
    }

    func downloadAlbum(containing track: Track) {
        guard downloads.batch == nil else { return }
        let albumId = track.albums.first?.id ?? track.albumId
        guard albumId != 0 else {
            errorMessage = "This track does not belong to an album."
            return
        }
        Task {
            do {
                let result = try await api.albumWithTracks(albumId: albumId)
                guard !result.tracks.isEmpty else {
                    errorMessage = "The album has no downloadable tracks."
                    return
                }
                let album = result.album ?? track.albums.first
                let tracks = album.map { album in
                    result.tracks.map { $0.attaching(album: album) }
                } ?? result.tracks
                await downloadBatch(tracks,
                                    title: album?.displayTitle ?? track.albumTitle,
                                    numbers: Self.trackNumbers(tracks))
            } catch {
                errorMessage = error.localizedDescription
            }
        }
    }

    /// Downloads an already-loaded album, preserving its track order so the
    /// Downloads tab can sort the release correctly.
    func downloadAlbum(_ album: Album, tracks: [Track]) {
        guard !tracks.isEmpty else { return }
        let tracks = tracks.map { $0.attaching(album: album) }
        let numbers = Self.trackNumbers(tracks)
        Task { await downloadBatch(tracks, title: album.displayTitle, numbers: numbers) }
    }

    private static func trackNumbers(_ tracks: [Track]) -> [String: Int] {
        var numbers: [String: Int] = [:]
        for (index, track) in tracks.enumerated() where numbers[track.fullId] == nil {
            numbers[track.fullId] = index + 1
        }
        return numbers
    }

    func downloadPlaylist(_ playlist: Playlist) {
        guard downloads.batch == nil else { return }
        Task {
            do {
                let (_, tracks) = try await api.playlistTracks(uid: playlist.uid, kind: playlist.kind)
                await downloadBatch(tracks, title: playlist.title, numbers: nil)
            } catch {
                errorMessage = error.localizedDescription
            }
        }
    }

    private func downloadBatch(_ tracks: [Track], title: String, numbers: [String: Int]?) async {
        guard downloads.batch == nil else { return }
        let missing = tracks.filter { !downloads.isDownloaded($0) && !downloads.isDownloading($0) }
        guard !missing.isEmpty else { return }

        downloads.beginBatch(title: title, total: missing.count)
        var failures = 0
        for track in missing {
            do {
                let url = try await streamURL(for: track)
                let ok = await downloads.download(track, from: url, trackNumber: numbers?[track.fullId])
                if !ok { failures += 1 }
            } catch {
                failures += 1
            }
            downloads.advanceBatch()
        }
        downloads.endBatch()

        if failures > 0 {
            errorMessage = "\(failures) of \(missing.count) tracks could not be downloaded."
        }
    }

    // MARK: Lyrics

    func loadLyrics(for track: Track) async -> LyricsPayload? {
        if let cached = lyricsCache[track.fullId] {
            return cached
        }
        do {
            let payload = try await api.lyrics(trackId: track.fullId)
            lyricsCache[track.fullId] = payload
            return payload
        } catch {
            return nil
        }
    }

    // MARK: Errors

    func report(_ error: Error) {
        errorMessage = error.localizedDescription
    }
}
