import Foundation
#if canImport(FoundationNetworking)
import FoundationNetworking
#endif

struct APIError: LocalizedError {
    let status: Int
    let message: String
    var errorDescription: String? { message }
}

struct LyricsPayload {
    let text: String
    let lines: [LyricLine]
}

/// Minimal async client for the public Yandex Music API. It mirrors the
/// endpoints used by the C++ player (OAuth, search, likes, playlists,
/// download-info signing, and LRC lyrics).
struct YandexMusicAPI {
    static let apiBase = "https://api.music.yandex.net"
    static let oauthBase = "https://oauth.yandex.ru"
    static let clientId = "23cabbbdc6cd418abb4b39c32c41195d"
    static let clientSecret = "53bc75238f0c4d08a118e51fe9203300"
    static let androidClient = "YandexMusicAndroid/24023621"
    static let desktopClient = "YandexMusicDesktopAppWindows/5.95.0"

    private static let lyricSignKey = "p93jhgh689SBReK6ghtw62"
    private static let fileSignKey = "kzqU4XhfCaY6B6JTHODeq5"
    private static let signSalt = "XGRlBW9FXlekgbPrRHuSiA"

    var token: String?
    /// When true, request streams the way the web player does (no ad preroll
    /// substituted for the track) and skip any ad-insertion endpoints. Full
    /// track availability is still determined by the Yandex account.
    var nonPlus: Bool = false

    // MARK: Account

    func accountStatus() async throws -> AccountInfo {
        let json = try await apiRequest("/account/status")
        guard let root = J.dict(json) else {
            throw APIError(status: 0, message: "Unexpected account response")
        }
        let account = J.dict(root["account"]) ?? [:]
        let uid = J.firstInt64(account, "uid") ?? 0
        guard uid != 0 else {
            throw APIError(status: 0, message: "The token is not linked to a Yandex account")
        }
        let login = J.firstString(account, "login") ?? ""
        let display = J.firstString(account, "display_name", "displayName", "full_name", "fullName") ?? login
        let permissions = J.array(J.dict(root["permissions"])?["values"])
        let hasFullPermission = permissions.contains { J.string($0) == "play-full-tracks" }
        let hasPlus = hasFullPermission
            || J.dict(root["plus"]) != nil
            || J.dict(root["subscription"]) != nil
        return AccountInfo(uid: uid, login: login, displayName: display, hasPlus: hasPlus)
    }

    // MARK: Search

    func search(_ text: String) async throws -> (tracks: [Track], albums: [Album], artists: [Artist]) {
        let json = try await apiRequest("/search", query: [
            URLQueryItem(name: "text", value: text),
            URLQueryItem(name: "type", value: "all"),
            URLQueryItem(name: "page", value: "0"),
            URLQueryItem(name: "nocorrect", value: "false"),
            URLQueryItem(name: "playlist-in-best", value: "true"),
        ])
        let root = J.dict(json) ?? [:]
        let trackGroup = J.dict(root["tracks"]) ?? [:]
        let albumGroup = J.dict(root["albums"]) ?? [:]
        let artistGroup = J.dict(root["artists"]) ?? [:]
        return (
            Track.list(from: J.array(trackGroup["results"])),
            J.array(albumGroup["results"]).compactMap(Album.init(json:)),
            J.array(artistGroup["results"]).compactMap(Artist.init(json:)).filter { $0.id != 0 }
        )
    }

    // MARK: Albums

    func albumWithTracks(albumId: Int64) async throws -> (album: Album?, tracks: [Track]) {
        let json = try await apiRequest("/albums/\(albumId)/with-tracks", query: [
            URLQueryItem(name: "page", value: "0"),
            URLQueryItem(name: "page-size", value: "1000"),
        ])
        let root = J.dict(json) ?? [:]
        let album = Album(json: root["album"] ?? json)
        return (album, parseAlbumTracks(json))
    }

    // MARK: Artists

    func artistTracks(artistId: Int64, page: Int = 0, pageSize: Int = 50) async throws -> [Track] {
        let json = try await apiRequest("/artists/\(artistId)/tracks", query: [
            URLQueryItem(name: "page", value: String(page)),
            URLQueryItem(name: "page-size", value: String(pageSize)),
        ])
        return parseArtistTracks(json)
    }

    func artistAlbums(artistId: Int64, sortBy: String = "year",
                      page: Int = 0, pageSize: Int = 50) async throws -> [Album] {
        let json = try await apiRequest("/artists/\(artistId)/direct-albums", query: [
            URLQueryItem(name: "sort-by", value: sortBy),
            URLQueryItem(name: "page", value: String(page)),
            URLQueryItem(name: "page-size", value: String(pageSize)),
        ])
        return parseArtistAlbums(json)
    }

    // MARK: Library

    func likedTracks(uid: Int64) async throws -> [Track] {
        let json = try await apiRequest("/users/\(uid)/likes/tracks", query: [
            URLQueryItem(name: "page", value: "0"),
            URLQueryItem(name: "page-size", value: "100"),
        ])
        let root = J.dict(json) ?? [:]
        let library = J.dict(root["library"]) ?? [:]
        let entries = J.array(library["tracks"]).isEmpty ? J.array(root["tracks"]) : J.array(library["tracks"])
        var ids: [String] = []
        for entry in entries {
            guard let dictionary = J.dict(entry), let id = J.idString(dictionary["id"]) else { continue }
            if let album = J.idString(dictionary["albumId"] ?? dictionary["album_id"]) {
                ids.append("\(id):\(album)")
            } else {
                ids.append(id)
            }
        }
        return try await tracks(ids: ids)
    }

    func userPlaylists(uid: Int64) async throws -> [Playlist] {
        let json = try await apiRequest("/users/\(uid)/playlists/list")
        return J.array(json).compactMap(Playlist.init(json:))
    }

    func playlistTracks(uid: Int64, kind: Int64) async throws -> (Playlist?, [Track]) {
        let json = try await apiRequest("/users/\(uid)/playlists/\(kind)")
        guard let playlist = Playlist(json: json) else { return (nil, []) }
        return (playlist, try await tracks(ids: playlist.trackIds))
    }

    func tracks(ids: [String]) async throws -> [Track] {
        guard !ids.isEmpty else { return [] }
        let json = try await apiRequest("/tracks", method: "POST", form: [
            "track-ids": ids.joined(separator: ","),
            "with-positions": "false",
        ])
        return Track.list(from: json)
    }

    // MARK: Playback

    func streamURL(trackId: String, quality: String = "hq") async throws -> URL {
        let numericId = trackId.split(separator: ":").first.map(String.init) ?? trackId
        let infos = try await downloadInfos(trackId: numericId)
        // Full tracks take priority over 30-second preview variants.
        let full = infos.filter { !$0.preview }
        let ordered = (full.isEmpty ? infos : full).sorted { lhs, rhs in
            let leftMP3 = lhs.codec.contains("mp3")
            let rightMP3 = rhs.codec.contains("mp3")
            if leftMP3 != rightMP3 { return leftMP3 }
            return lhs.bitrateKbps > rhs.bitrateKbps
        }
        // Prefer a candidate that matches the requested quality, but never
        // skip every entry just because the catalogue only offers lower
        // bitrates for this track.
        var candidates = ordered
        if quality == "nq" {
            candidates = ordered.filter { $0.bitrateKbps <= 192 }
        } else if quality == "lossless" {
            candidates = ordered.filter { $0.codec.contains("flac") }
        } else {
            candidates = ordered.filter { $0.bitrateKbps >= 256 }
        }
        if candidates.isEmpty { candidates = ordered }
        for info in candidates {
            guard let infoURL = URL(string: info.url),
                  let xml = try? await rawText(infoURL),
                  let url = directLink(from: xml) else { continue }
            return url
        }
        if let fallback = try? await fileInfoURL(trackId: numericId,
                                                 quality: (quality == "lossless" && !nonPlus) ? "lossless" : "hq") {
            return fallback
        }
        if nonPlus {
            throw APIError(status: 403, message: "This track requires Yandex Plus; no ad-free stream is available")
        }
        throw APIError(status: 0, message: "No playable stream — the track may require an active subscription")
    }

    private func downloadInfos(trackId: String) async throws -> [DownloadInfo] {
        // Web-player parameters stop /download-info from substituting an ad
        // preroll in place of the track for non-Plus accounts.
        let json = try await apiRequest("/tracks/\(trackId)/download-info", antiAd: nonPlus)
        if let array = json as? [Any] {
            return array.compactMap(DownloadInfo.init(json:))
        }
        let root = J.dict(json) ?? [:]
        return J.array(root["download_infos"]).compactMap(DownloadInfo.init(json:))
    }

    private func fileInfoURL(trackId: String, quality: String) async throws -> URL {
        let timestamp = Int(Date().timeIntervalSince1970)
        let codecs = "flac,flac-mp4,aac-mp4,he-aac-mp4,aac,he-aac,mp3"
        let transport = "raw"
        var sign = hmacSHA256Base64(key: Self.fileSignKey,
                                    message: "\(timestamp)\(trackId)\(quality)\(codecs)\(transport)")
        if !sign.isEmpty { sign.removeLast() }
        let json = try await apiRequest("/get-file-info", query: [
            URLQueryItem(name: "ts", value: String(timestamp)),
            URLQueryItem(name: "trackId", value: trackId),
            URLQueryItem(name: "quality", value: quality),
            URLQueryItem(name: "codecs", value: codecs),
            URLQueryItem(name: "transports", value: transport),
            URLQueryItem(name: "sign", value: sign),
        ], client: Self.desktopClient)
        let root = J.dict(json) ?? [:]
        let info = J.dict(root["download_info"]) ?? J.dict(root["downloadInfo"]) ?? [:]
        if let url = J.firstString(info, "url"), let result = URL(string: url) { return result }
        if let urls = info["urls"] as? [Any], let first = urls.first as? String, let result = URL(string: first) {
            return result
        }
        throw APIError(status: 0, message: "The download endpoint returned no URL")
    }

    private func directLink(from xml: String) -> URL? {
        guard let host = xmlValue(xml, "host"),
              let path = xmlValue(xml, "path"),
              let timestamp = xmlValue(xml, "ts"),
              let signature = xmlValue(xml, "s"),
              path.hasPrefix("/") else { return nil }
        let digest = md5Hex(Self.signSalt + String(path.dropFirst()) + signature)
        return URL(string: "https://\(host)/get-mp3/\(digest)/\(timestamp)\(path)")
    }

    private func xmlValue(_ xml: String, _ tag: String) -> String? {
        guard let open = xml.range(of: "<\(tag)>"),
              let close = xml.range(of: "</\(tag)>", range: open.upperBound..<xml.endIndex) else { return nil }
        return String(xml[open.upperBound..<close.lowerBound])
    }

    // MARK: Lyrics

    func lyrics(trackId: String) async throws -> LyricsPayload {
        let numericId = trackId.split(separator: ":").first.map(String.init) ?? trackId
        let timestamp = Int(Date().timeIntervalSince1970)
        let sign = hmacSHA256Base64(key: Self.lyricSignKey, message: "\(numericId)\(timestamp)")
        let json = try await apiRequest("/tracks/\(numericId)/lyrics", query: [
            URLQueryItem(name: "format", value: "LRC"),
            URLQueryItem(name: "timeStamp", value: String(timestamp)),
            URLQueryItem(name: "sign", value: sign),
        ])
        let root = J.dict(json) ?? [:]
        guard let downloadURL = J.firstString(root, "download_url", "downloadUrl"),
              let url = URL(string: downloadURL) else {
            throw APIError(status: 0, message: "No lyrics for this track")
        }
        let text = try await rawText(url)
        return LyricsPayload(text: text, lines: parseLRC(text))
    }

    // MARK: OAuth

    func requestDeviceCode(deviceName: String = "YaMusicCpp iOS") async throws -> DeviceCode {
        let deviceId = UUID().uuidString
        let json = try await oauthRequest("/device/code", form: [
            "client_id": Self.clientId,
            "device_id": deviceId,
            "device_name": deviceName,
        ])
        let root = J.dict(json) ?? [:]
        if let error = J.firstString(root, "error", "error_description") {
            throw APIError(status: 0, message: error)
        }
        guard let code = J.firstString(root, "device_code"),
              let userCode = J.firstString(root, "user_code") else {
            throw APIError(status: 0, message: "Unexpected device-code response")
        }
        return DeviceCode(
            deviceCode: code,
            userCode: userCode,
            verificationURL: J.firstString(root, "verification_url") ?? "https://ya.ru/device",
            interval: Int(J.firstInt64(root, "interval") ?? 5),
            expiresIn: Int(J.firstInt64(root, "expires_in") ?? 300)
        )
    }

    /// Returns a token once the user confirms the code, or `nil` while the
    /// authorization is still pending.
    func pollDeviceToken(deviceCode: String) async throws -> String? {
        let json = try await oauthRequest("/token", form: [
            "grant_type": "device_code",
            "code": deviceCode,
            "client_id": Self.clientId,
            "client_secret": Self.clientSecret,
        ])
        let root = J.dict(json) ?? [:]
        if let token = J.firstString(root, "access_token") { return token }
        if let error = J.firstString(root, "error") {
            if error == "authorization_pending" || error == "slow_down" { return nil }
            throw APIError(status: 0, message: J.firstString(root, "error_description") ?? error)
        }
        return nil
    }

    // MARK: Transport

    private static func percentEncoded(_ value: String) -> String {
        value.addingPercentEncoding(withAllowedCharacters: .alphanumerics) ?? value
    }

    private func apiRequest(_ path: String, method: String = "GET",
                            query: [URLQueryItem] = [], form: [String: String]? = nil,
                            client: String? = nil, antiAd: Bool = false) async throws -> Any {
        guard let base = URL(string: Self.apiBase + path) else {
            throw APIError(status: 0, message: "Invalid API path: \(path)")
        }
        var allQuery = query
        if antiAd {
            allQuery.append(contentsOf: [
                URLQueryItem(name: "from", value: "web-main"),
                URLQueryItem(name: "external-domain", value: "music.yandex.ru"),
                URLQueryItem(name: "overloading", value: "false"),
            ])
        }
        var components = URLComponents(url: base, resolvingAgainstBaseURL: false)
        if !allQuery.isEmpty {
            // Foundation leaves "+" alone in query values, but Yandex decodes a
            // literal "+" as a space, which breaks the base64 HMAC signature.
            // Percent-encode every value strictly so the server sees the exact
            // bytes we signed.
            components?.percentEncodedQueryItems = allQuery.map { item in
                URLQueryItem(name: Self.percentEncoded(item.name),
                             value: Self.percentEncoded(item.value ?? ""))
            }
        }
        guard let url = components?.url else {
            throw APIError(status: 0, message: "Invalid API URL")
        }
        let effectiveClient = client ?? (antiAd ? "YandexMusicWeb/5.0" : Self.androidClient)
        var request = URLRequest(url: url)
        request.httpMethod = method
        request.timeoutInterval = 30
        request.setValue("application/json", forHTTPHeaderField: "Accept")
        request.setValue(effectiveClient, forHTTPHeaderField: "X-Yandex-Music-Client")
        request.setValue("en", forHTTPHeaderField: "Accept-Language")
        if antiAd {
            request.setValue("https://music.yandex.ru/", forHTTPHeaderField: "Referer")
            request.setValue("https://music.yandex.ru", forHTTPHeaderField: "Origin")
        }
        if let token, !token.isEmpty {
            request.setValue("OAuth \(token)", forHTTPHeaderField: "Authorization")
        }
        if let form {
            request.setValue("application/x-www-form-urlencoded", forHTTPHeaderField: "Content-Type")
            request.httpBody = formEncode(form).data(using: .utf8)
        }
        return try await send(request)
    }

    private func oauthRequest(_ path: String, form: [String: String]) async throws -> Any {
        guard let url = URL(string: Self.oauthBase + path) else {
            throw APIError(status: 0, message: "Invalid OAuth URL")
        }
        var request = URLRequest(url: url)
        request.httpMethod = "POST"
        request.timeoutInterval = 30
        request.setValue("application/x-www-form-urlencoded", forHTTPHeaderField: "Content-Type")
        request.setValue("application/json", forHTTPHeaderField: "Accept")
        request.httpBody = formEncode(form).data(using: .utf8)
        let (data, response) = try await URLSession.shared.data(for: request)
        let status = (response as? HTTPURLResponse)?.statusCode ?? 0
        if data.isEmpty { return [:] }
        let json = (try? JSONSerialization.jsonObject(with: data)) ?? [:]
        if status >= 400, let root = J.dict(json) {
            if J.firstString(root, "error") == "authorization_pending" { return json }
            throw APIError(status: status,
                           message: J.firstString(root, "error_description", "error") ?? "OAuth request failed")
        }
        return json
    }

    private func send(_ request: URLRequest) async throws -> Any {
        let (data, response) = try await URLSession.shared.data(for: request)
        let status = (response as? HTTPURLResponse)?.statusCode ?? 0
        if !(200..<300).contains(status) {
            let root = (try? JSONSerialization.jsonObject(with: data)).flatMap(J.dict)
            let nested = root.flatMap { J.dict($0["result"]) }
            let message = root.flatMap { J.firstString($0, "message", "error_description", "error") }
                ?? nested.flatMap { J.firstString($0, "message", "error_description", "error") }
            throw APIError(status: status, message: message ?? "Request failed with HTTP \(status)")
        }
        if data.isEmpty { return [:] }
        let parsed: Any
        do {
            parsed = try JSONSerialization.jsonObject(with: data)
        } catch {
            throw APIError(status: status, message: "Invalid JSON response")
        }
        // Every JSON endpoint wraps its payload in `result` alongside
        // `invocationInfo`; the C++ client unwraps it in the same place.
        if let root = J.dict(parsed), let result = root["result"] {
            return result
        }
        return parsed
    }

    private func rawText(_ url: URL) async throws -> String {
        var request = URLRequest(url: url)
        request.timeoutInterval = 30
        if let token, !token.isEmpty {
            request.setValue("OAuth \(token)", forHTTPHeaderField: "Authorization")
        }
        let (data, response) = try await URLSession.shared.data(for: request)
        let status = (response as? HTTPURLResponse)?.statusCode ?? 0
        guard (200..<300).contains(status) else {
            throw APIError(status: status, message: "Download failed with HTTP \(status)")
        }
        return String(decoding: data, as: UTF8.self)
    }

    private func formEncode(_ form: [String: String]) -> String {
        form.map { key, value in
            let allowed = CharacterSet(charactersIn:
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~")
            let encoded = value.addingPercentEncoding(withAllowedCharacters: allowed) ?? value
            return "\(key)=\(encoded)"
        }.joined(separator: "&")
    }
}

func hmacSHA256Base64(key: String, message: String) -> String {
    YandexCrypto.hmacSHA256Base64(key: key, message: message)
}

func md5Hex(_ string: String) -> String {
    YandexCrypto.md5Hex(string)
}
