import Foundation

// Yandex Music responses mix numbers and strings for the same identifier and
// expose both snake_case and camelCase keys. These helpers mirror the tolerant
// parsing used by the C++ client so the iOS app can share the same behaviour.

enum J {
    static func dict(_ value: Any?) -> [String: Any]? {
        if let value = value as? [String: Any] { return value }
        if let value = value as? NSDictionary { return value as? [String: Any] }
        return nil
    }

    static func array(_ value: Any?) -> [Any] {
        value as? [Any] ?? []
    }

    static func string(_ value: Any?) -> String? {
        switch value {
        case let value as String: return value
        case let value as NSNumber: return value.stringValue
        default: return nil
        }
    }

    static func int64(_ value: Any?) -> Int64? {
        switch value {
        case let value as NSNumber: return value.int64Value
        case let value as String: return Int64(value)
        default: return nil
        }
    }

    static func bool(_ value: Any?) -> Bool? {
        switch value {
        case let value as Bool: return value
        case let value as NSNumber: return value.boolValue
        case let value as String: return value == "true" || value == "1"
        default: return nil
        }
    }

    static func firstString(_ dictionary: [String: Any], _ keys: String...) -> String? {
        for key in keys {
            if let value = string(dictionary[key]) { return value }
        }
        return nil
    }

    static func firstInt64(_ dictionary: [String: Any], _ keys: String...) -> Int64? {
        for key in keys {
            if let value = int64(dictionary[key]) { return value }
        }
        return nil
    }

    static func firstBool(_ dictionary: [String: Any], _ keys: String...) -> Bool? {
        for key in keys {
            if let value = bool(dictionary[key]) { return value }
        }
        return nil
    }

    /// Cover values can be a plain URI string or an object with a `uri` field.
    static func cover(_ dictionary: [String: Any], _ keys: String...) -> String? {
        for key in keys {
            guard let value = dictionary[key] else { continue }
            if let string = string(value), !string.isEmpty { return string }
            if let object = dict(value) {
                if let uri = string(object["uri"]), !uri.isEmpty { return uri }
                if let items = object["itemsUri"] as? [Any],
                   let first = items.first.flatMap(string), !first.isEmpty { return first }
                if let items = object["items"] as? [Any],
                   let first = items.first.flatMap(dict),
                   let uri = string(first["uri"]), !uri.isEmpty { return uri }
            }
        }
        return nil
    }

    static func idString(_ value: Any?) -> String? {
        if let value = string(value), !value.isEmpty { return value }
        if let value = int64(value) { return String(value) }
        return nil
    }
}

func makeCoverURL(_ uri: String?, size: String = "400x400") -> URL? {
    guard var uri, !uri.isEmpty else { return nil }
    if uri.hasPrefix("http://") || uri.hasPrefix("https://") { return URL(string: uri) }
    if let range = uri.range(of: "%%") { uri.replaceSubrange(range, with: size) }
    return URL(string: "https://" + uri)
}

struct Artist: Identifiable, Hashable, Codable {
    let id: Int64
    let name: String
    let coverUri: String?

    init?(json: Any) {
        // Liked-artist and some search entries wrap the artist in an `artist`
        // key, while `artists` endpoints return it directly.
        let value: Any
        if let dictionary = J.dict(json), let wrapped = dictionary["artist"], J.dict(wrapped) != nil {
            value = wrapped
        } else {
            value = json
        }
        guard let dictionary = J.dict(value) else { return nil }
        id = J.firstInt64(dictionary, "id") ?? 0
        name = J.firstString(dictionary, "name") ?? ""
        coverUri = J.cover(dictionary, "cover", "cover_uri", "coverUri", "og_image", "op_image")
    }

    var displayName: String { name.isEmpty ? "Artist" : name }
    var coverURL: URL? { makeCoverURL(coverUri, size: "400x400") }
}

struct Album: Identifiable, Hashable, Codable {
    let id: Int64
    let title: String
    let artists: [Artist]
    let coverUri: String?
    let year: Int

    init?(json: Any) {
        // Search and album endpoints often wrap the album in an `album` key,
        // and raw responses may still be inside a `result` object.
        var value = json
        if let dictionary = J.dict(json) {
            if let wrapped = dictionary["result"], J.dict(wrapped) != nil {
                value = wrapped
            } else if let wrapped = dictionary["album"], J.dict(wrapped) != nil {
                value = wrapped
            }
        }
        guard let dictionary = J.dict(value) else { return nil }
        id = J.firstInt64(dictionary, "id") ?? 0
        title = J.firstString(dictionary, "title") ?? ""
        artists = J.array(dictionary["artists"]).compactMap(Artist.init(json:))
        coverUri = J.cover(dictionary, "cover_uri", "coverUri", "cover", "og_image")
        year = Int(J.firstInt64(dictionary, "year") ?? 0)
    }

    var artistLine: String { artists.map(\.name).joined(separator: ", ") }
    var coverURL: URL? { makeCoverURL(coverUri, size: "400x400") }
    var displayTitle: String { title.isEmpty ? "Album" : title }
}

struct Track: Identifiable, Hashable, Codable {
    let id: Int64
    let title: String
    let version: String
    let artists: [Artist]
    let albums: [Album]
    let albumId: Int64
    let durationMs: Int
    let coverUri: String?
    let available: Bool

    init?(json: Any) {
        // Search results and playlist entries wrap the track in a `track` key.
        let value: Any
        if let dictionary = J.dict(json), let wrapped = dictionary["track"], J.dict(wrapped) != nil {
            value = wrapped
        } else {
            value = json
        }
        guard let dictionary = J.dict(value), let id = J.firstInt64(dictionary, "id") else { return nil }
        self.id = id
        title = J.firstString(dictionary, "title") ?? ""
        version = J.firstString(dictionary, "version") ?? ""
        artists = J.array(dictionary["artists"]).compactMap(Artist.init(json:))
        albums = J.array(dictionary["albums"]).compactMap(Album.init(json:))
        var albumId = J.firstInt64(dictionary, "album_id", "albumId") ?? 0
        if albumId == 0, let first = albums.first { albumId = first.id }
        self.albumId = albumId
        durationMs = Int(J.firstInt64(dictionary, "duration_ms", "durationMs") ?? 0)
        var coverUri = J.cover(dictionary, "cover_uri", "coverUri", "cover", "og_image", "cutout_cover")
        if coverUri == nil, let first = albums.first { coverUri = first.coverUri }
        self.coverUri = coverUri
        available = J.firstBool(dictionary, "available") ?? true
    }

    init(id: Int64, title: String, version: String, artists: [Artist],
         albums: [Album], albumId: Int64, durationMs: Int, coverUri: String?,
         available: Bool) {
        self.id = id
        self.title = title
        self.version = version
        self.artists = artists
        self.albums = albums
        self.albumId = albumId
        self.durationMs = durationMs
        self.coverUri = coverUri
        self.available = available
    }

    var artistLine: String { artists.map(\.name).joined(separator: ", ") }
    var displayTitle: String { version.isEmpty ? title : "\(title) (\(version))" }
    var fullId: String { albumId > 0 ? "\(id):\(albumId)" : "\(id)" }
    var coverURL: URL? { makeCoverURL(coverUri) }
    var albumTitle: String {
        let title = albums.first?.displayTitle ?? ""
        return title.isEmpty ? "Singles" : title
    }
    var albumArtistLine: String {
        let line = albums.first?.artistLine ?? ""
        return line.isEmpty ? artistLine : line
    }

    /// Some album endpoints return tracks without their `albums` array. Attach
    /// the release we already loaded so downloads still group correctly.
    func attaching(album: Album) -> Track {
        guard albums.isEmpty, album.id != 0 else { return self }
        return Track(id: id, title: title, version: version, artists: artists,
                     albums: [album], albumId: album.id, durationMs: durationMs,
                     coverUri: coverUri ?? album.coverUri, available: available)
    }

    var durationText: String {
        let total = durationMs / 1000
        return String(format: "%d:%02d", total / 60, total % 60)
    }

    static func list(from value: Any) -> [Track] {
        J.array(value).compactMap(Track.init(json:))
    }
}

/// `/albums/{id}/with-tracks` returns `volumes` either as an array of arrays
/// of tracks or as objects with a `tracks` key, depending on the endpoint
/// version. Accept both, and fall back to a flat `tracks` array.
func parseAlbumTracks(_ json: Any) -> [Track] {
    guard var root = J.dict(json) else { return Track.list(from: json) }
    // `send()` unwraps `result`, but keep this tolerant in case a raw response
    // is ever passed through.
    if let unwrapped = root["result"], let result = J.dict(unwrapped) {
        root = result
    }

    var groups = J.array(root["volumes"])
    if groups.isEmpty, let album = J.dict(root["album"]) {
        groups = J.array(album["volumes"])
    }

    var tracks: [Track] = []
    for group in groups {
        if let volume = J.dict(group) {
            tracks.append(contentsOf: Track.list(from: J.array(volume["tracks"])))
        } else {
            tracks.append(contentsOf: Track.list(from: J.array(group)))
        }
    }
    if tracks.isEmpty {
        var flat = J.array(root["tracks"])
        if flat.isEmpty, let album = J.dict(root["album"]) {
            flat = J.array(album["tracks"])
        }
        tracks = Track.list(from: flat)
    }
    return tracks
}

/// `/artists/{id}/tracks` wraps the list in a `tracks` key. Older responses
/// returned a bare array, so support that as well.
func parseArtistTracks(_ json: Any) -> [Track] {
    guard let root = J.dict(json) else { return Track.list(from: json) }
    let values = J.array(root["tracks"]).isEmpty ? J.array(root["result"]) : J.array(root["tracks"])
    return Track.list(from: values)
}

/// `/artists/{id}/direct-albums` returns an `albums` array (occasionally under
/// `directAlbums`); accept a bare array too.
func parseArtistAlbums(_ json: Any) -> [Album] {
    guard let root = J.dict(json) else {
        return J.array(json).compactMap(Album.init(json:))
    }
    for key in ["albums", "directAlbums", "result"] {
        let values = J.array(root[key])
        if !values.isEmpty {
            return values.compactMap(Album.init(json:))
        }
    }
    return []
}

struct Playlist: Identifiable, Hashable {
    let uid: Int64
    let kind: Int64
    let title: String
    let description: String
    let ownerName: String
    let coverUri: String?
    let trackCount: Int
    let trackIds: [String]

    var id: String { "\(uid):\(kind)" }
    var coverURL: URL? { makeCoverURL(coverUri, size: "500x500") }

    init?(json: Any) {
        guard let dictionary = J.dict(json) else { return nil }
        uid = J.firstInt64(dictionary, "uid") ?? 0
        kind = J.firstInt64(dictionary, "kind") ?? 0
        title = J.firstString(dictionary, "title") ?? "Playlist"
        description = J.firstString(dictionary, "description") ?? ""
        var owner = ""
        if let value = J.dict(dictionary["owner"]) ?? J.dict(dictionary["user"]) {
            owner = J.firstString(value, "display_name", "displayName", "name", "login") ?? ""
        }
        ownerName = owner
        coverUri = J.cover(dictionary, "cover", "coverUri", "cover_uri", "dummy_cover", "dummyCover", "ogImage", "og_image", "image")
        var ids: [String] = []
        for entry in J.array(dictionary["tracks"]) {
            guard let entry = J.dict(entry) else { continue }
            guard let trackId = J.idString(entry["id"]) else { continue }
            if let albumId = J.idString(entry["album_id"] ?? entry["albumId"]) {
                ids.append("\(trackId):\(albumId)")
            } else {
                ids.append(trackId)
            }
        }
        trackIds = ids
        let count = Int(J.firstInt64(dictionary, "track_count", "trackCount") ?? 0)
        trackCount = count > 0 ? count : ids.count
    }
}

struct LyricLine: Identifiable, Hashable {
    let index: Int
    let timeMs: Int
    let text: String
    var id: Int { index }
    var seconds: Double { Double(timeMs) / 1000.0 }
}

struct DeviceCode {
    let deviceCode: String
    let userCode: String
    let verificationURL: String
    let interval: Int
    let expiresIn: Int
}

struct AccountInfo {
    let uid: Int64
    let login: String
    let displayName: String
    let hasPlus: Bool
}

struct DownloadInfo {
    let codec: String
    let url: String
    let bitrateKbps: Int
    let preview: Bool

    init?(json: Any) {
        guard let dictionary = J.dict(json) else { return nil }
        codec = J.firstString(dictionary, "codec") ?? ""
        url = J.firstString(dictionary, "download_info_url", "downloadInfoUrl") ?? ""
        bitrateKbps = Int(J.firstInt64(dictionary, "bitrate_in_kbps", "bitrateInKbps") ?? 0)
        preview = J.firstBool(dictionary, "preview") ?? false
        if url.isEmpty { return nil }
    }
}

// Parses the LRC documents returned with `format=LRC`. Lines may have several
// timestamps and both `[mm:ss.xx]` and `[hh:mm:ss.xxx]` are accepted.
func parseLRC(_ text: String) -> [LyricLine] {
    var parsed: [(Int, String)] = []
    for rawLine in text.split(separator: "\n", omittingEmptySubsequences: false) {
        var line = String(rawLine)
        if line.hasSuffix("\r") { line.removeLast() }

        var stamps: [Int] = []
        var cursor = line.startIndex
        while cursor < line.endIndex {
            while cursor < line.endIndex, line[cursor] == " " || line[cursor] == "\t" {
                cursor = line.index(after: cursor)
            }
            guard cursor < line.endIndex, line[cursor] == "[" else { break }
            guard let close = line[cursor...].firstIndex(of: "]") else { break }
            let tag = String(line[line.index(after: cursor)..<close])
            cursor = line.index(after: close)

            var parts: [String] = []
            var fraction = ""
            var current = ""
            var inFraction = false
            var numeric = !tag.isEmpty
            for character in tag {
                if character == ":", !inFraction {
                    parts.append(current)
                    current = ""
                } else if character == ".", !inFraction {
                    parts.append(current)
                    current = ""
                    inFraction = true
                } else if character.isNumber {
                    current.append(character)
                } else {
                    numeric = false
                    break
                }
            }
            guard numeric else { continue }
            if inFraction { fraction = current } else if !current.isEmpty { parts.append(current) }
            guard !parts.isEmpty, parts.count <= 3, !parts.contains(where: \.isEmpty) else { continue }

            var whole = 0
            for part in parts {
                guard let value = Int(part) else { numeric = false; break }
                whole = whole * 60 + value
            }
            guard numeric else { continue }
            var milliseconds = whole * 1000
            if !fraction.isEmpty, let value = Int(fraction) {
                switch fraction.count {
                case 1: milliseconds += value * 100
                case 2: milliseconds += value * 10
                default: milliseconds += value
                }
            }
            stamps.append(milliseconds)
        }

        guard !stamps.isEmpty else { continue }
        let body = String(line[cursor...]).trimmingCharacters(in: .whitespaces)
        guard !body.isEmpty else { continue }
        for stamp in stamps { parsed.append((stamp, body)) }
    }

    let sorted = parsed.enumerated().sorted { lhs, rhs in
        lhs.element.0 == rhs.element.0 ? lhs.offset < rhs.offset : lhs.element.0 < rhs.element.0
    }
    return sorted.enumerated().map { index, entry in
        LyricLine(index: index, timeMs: entry.element.0, text: entry.element.1)
    }
}
