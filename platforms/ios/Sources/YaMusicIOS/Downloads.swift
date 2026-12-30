import Combine
import Foundation
#if canImport(FoundationNetworking)
import FoundationNetworking
#endif

/// A track that has been saved to the app's Documents directory. The track
/// metadata is persisted next to the audio file so the Downloads list and
/// offline playback survive a relaunch without any network access.
struct DownloadedTrack: Codable, Identifiable {
    let track: Track
    let fileName: String
    let downloadedAt: Date
    /// Position inside the album when the track came from an album download.
    /// Optional so indexes written by older versions still decode.
    var trackNumber: Int? = nil

    var id: String { track.fullId }
}

/// Progress for a "download all" operation (album, playlist or Liked).
struct DownloadBatch: Equatable {
    let title: String
    let total: Int
    var completed: Int
}

/// Downloaded tracks grouped by their release, so the Downloads tab shows
/// albums instead of one flat list in download order.
struct DownloadAlbumGroup: Identifiable {
    let id: String
    let title: String
    let artist: String
    let coverURL: URL?
    let entries: [DownloadedTrack]

    var tracks: [Track] { entries.map(\.track) }
}

enum DownloadError: LocalizedError {
    case http(Int)

    var errorDescription: String? {
        switch self {
        case .http(let status): return "Download failed with HTTP \(status)"
        }
    }
}

/// Stores downloaded tracks and their metadata. Downloads live in
/// `Documents/Downloads`; the index is a small JSON file next to them.
@MainActor
final class DownloadStore: ObservableObject {
    @Published private(set) var entries: [DownloadedTrack] = []
    @Published private(set) var downloading: Set<String> = []
    @Published private(set) var batch: DownloadBatch?
    @Published var lastError: String?

    let directory: URL
    private let indexURL: URL
    private let fm = FileManager.default
    private let encoder = JSONEncoder()
    private let decoder = JSONDecoder()

    init() {
        let docs = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first
            ?? FileManager.default.temporaryDirectory
        directory = docs.appendingPathComponent("Downloads", isDirectory: true)
        indexURL = docs.appendingPathComponent("downloads.json")
        encoder.dateEncodingStrategy = .iso8601
        decoder.dateDecodingStrategy = .iso8601
        try? fm.createDirectory(at: directory, withIntermediateDirectories: true)
        load()
    }

    // MARK: Queries

    func isDownloaded(_ track: Track) -> Bool {
        localURL(for: track) != nil
    }

    func isDownloading(_ track: Track) -> Bool {
        downloading.contains(track.fullId)
    }

    func localURL(for track: Track) -> URL? {
        guard let entry = entries.first(where: { $0.track.fullId == track.fullId }) else { return nil }
        let url = directory.appendingPathComponent(entry.fileName)
        return fm.fileExists(atPath: url.path) ? url : nil
    }

    func entry(for track: Track) -> DownloadedTrack? {
        entries.first { $0.track.fullId == track.fullId }
    }

    var totalBytes: Int64 {
        entries.reduce(0) { total, entry in
            let url = directory.appendingPathComponent(entry.fileName)
            let size = (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
            return total + Int64(size)
        }
    }

    var totalSizeText: String {
        ByteCountFormatter.string(fromByteCount: totalBytes, countStyle: .file)
    }

    /// Groups downloads by album, sorts albums by title and tracks by their
    /// position on the release. Tracks without album metadata (for example
    /// from search results) fall back to a "Singles" group.
    var albumGroups: [DownloadAlbumGroup] {
        var buckets: [String: [DownloadedTrack]] = [:]
        for entry in entries {
            let album = entry.track.albums.first
            let title = entry.track.albumTitle
            let artist = entry.track.albumArtistLine
            let key = album.map { "\($0.id)" } ?? "single:\(title):\(artist)"
            buckets[key, default: []].append(entry)
        }

        return buckets.map { key, entries in
            let first = entries[0].track
            let album = first.albums.first
            let sorted = entries.sorted { lhs, rhs in
                let left = lhs.trackNumber ?? Int.max
                let right = rhs.trackNumber ?? Int.max
                if left != right { return left < right }
                if lhs.track.title != rhs.track.title {
                    return lhs.track.title.localizedCaseInsensitiveCompare(rhs.track.title) == .orderedAscending
                }
                return lhs.downloadedAt < rhs.downloadedAt
            }
            return DownloadAlbumGroup(
                id: key,
                title: first.albumTitle,
                artist: first.albumArtistLine,
                coverURL: album?.coverURL ?? first.coverURL,
                entries: sorted
            )
        }
        .sorted { $0.title.localizedCaseInsensitiveCompare($1.title) == .orderedAscending }
    }

    // MARK: Batch progress

    func beginBatch(title: String, total: Int) {
        batch = DownloadBatch(title: title, total: total, completed: 0)
    }

    func advanceBatch() {
        guard var current = batch else { return }
        current.completed = min(current.completed + 1, current.total)
        batch = current
    }

    func endBatch() {
        batch = nil
    }

    // MARK: Downloading

    @discardableResult
    func download(_ track: Track, from url: URL, trackNumber: Int? = nil) async -> Bool {
        guard !isDownloaded(track), !isDownloading(track) else { return false }
        downloading.insert(track.fullId)
        defer { downloading.remove(track.fullId) }

        do {
            let (temporary, response) = try await URLSession.shared.download(from: url)
            let status = (response as? HTTPURLResponse)?.statusCode ?? 200
            guard (200..<300).contains(status) else {
                try? fm.removeItem(at: temporary)
                throw DownloadError.http(status)
            }
            let name = fileName(for: track, url: url)
            let destination = directory.appendingPathComponent(name)
            try? fm.removeItem(at: destination)
            try fm.moveItem(at: temporary, to: destination)
            entries.removeAll { $0.track.fullId == track.fullId }
            entries.insert(DownloadedTrack(track: track, fileName: name,
                                           downloadedAt: Date(), trackNumber: trackNumber), at: 0)
            save()
            return true
        } catch {
            lastError = error.localizedDescription
            return false
        }
    }

    func remove(_ entry: DownloadedTrack) {
        try? fm.removeItem(at: directory.appendingPathComponent(entry.fileName))
        entries.removeAll { $0.id == entry.id }
        save()
    }

    func remove(track: Track) {
        guard let entry = entry(for: track) else { return }
        remove(entry)
    }

    func removeAll() {
        for entry in entries {
            try? fm.removeItem(at: directory.appendingPathComponent(entry.fileName))
        }
        entries = []
        save()
    }

    // MARK: Persistence

    private func fileName(for track: Track, url: URL) -> String {
        let known: Set<String> = ["mp3", "flac", "m4a", "aac", "opus", "ogg"]
        let ext = known.contains(url.pathExtension.lowercased()) ? url.pathExtension.lowercased() : "mp3"
        let base = track.fullId.replacingOccurrences(of: ":", with: "_")
        return "\(base).\(ext)"
    }

    private func load() {
        guard let data = try? Data(contentsOf: indexURL) else { return }
        let decoded = (try? decoder.decode([DownloadedTrack].self, from: data)) ?? []
        entries = decoded.filter {
            fm.fileExists(atPath: directory.appendingPathComponent($0.fileName).path)
        }
    }

    private func save() {
        guard let data = try? encoder.encode(entries) else { return }
        try? data.write(to: indexURL, options: .atomic)
    }
}
