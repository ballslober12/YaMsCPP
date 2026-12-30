import Foundation

// Platform-independent checks for the iOS model layer. They run with the
// Linux Swift toolchain, no Apple SDK required:
//
//   platforms/ios/test.sh

var failures = 0

@MainActor
func check(_ condition: Bool, _ name: String) {
    if condition {
        print("ok   \(name)")
    } else {
        failures += 1
        print("FAIL \(name)")
    }
}

// MARK: LRC parser

let lrc = """
[ar:Artist]
[00:12.34]First line
[00:15.5]Second line
[01:02.999]Third line
[00:00.00][00:20.00]Repeated chorus
[03:04]No fraction
[bad]Ignored
[00:30.00]
"""

let lines = parseLRC(lrc)
check(lines.count == 6, "line count == 6 (got \(lines.count))")
check(lines[0].timeMs == 0 && lines[0].text == "Repeated chorus", "first stamp 0 ms")
check(lines[1].timeMs == 12340 && lines[1].text == "First line", "12.34 -> 12340 ms")
check(lines[2].timeMs == 15500, "15.5 -> 15500 ms")
check(lines[3].timeMs == 20000, "multi-stamp second time")
check(lines[4].timeMs == 62999, "01:02.999 -> 62999 ms")
check(lines[5].timeMs == 184000, "03:04 -> 184000 ms")
check(lines[5].text == "No fraction", "body without fraction")
check(lines.map(\.index) == Array(0..<lines.count), "stable indices")
check(lines.allSatisfy { !$0.text.isEmpty }, "no empty lyric lines")
check(zip(lines, lines.dropFirst()).allSatisfy { $0.timeMs <= $1.timeMs }, "sorted by time")

// MARK: Tolerant JSON models

let trackJSON: [String: Any] = [
    "id": 14574063,
    "title": "Song",
    "version": "Remix",
    "duration_ms": 185000,
    "album_id": 987,
    "coverUri": "avatars.yandex.net/get-music-content/1/cover/%%",
    "artists": [["id": 1, "name": "Artist"]],
    "albums": [["id": 987, "title": "Album", "year": 2020]],
]
let track = Track(json: trackJSON)
check(track?.fullId == "14574063:987", "fullId uses album id")
check(track?.displayTitle == "Song (Remix)", "displayTitle includes version")
check(track?.durationText == "3:05", "duration text")
check(track?.coverURL?.absoluteString == "https://avatars.yandex.net/get-music-content/1/cover/400x400",
      "camelCase cover URI with size substitution")

let wrapped: [String: Any] = ["track": ["id": "42", "title": "Wrapped", "artists": [["name": "A"]]]]
check(Track(json: wrapped)?.fullId == "42", "wrapped search entry")

let wrappedAlbum: [String: Any] = [
    "album": ["id": "987", "title": "Album", "year": 2020,
              "artists": [["id": 1, "name": "Artist"]],
              "coverUri": "avatars.yandex.net/get-music-content/1/cover/%%"],
]
let album = Album(json: wrappedAlbum)
check(album?.id == 987, "wrapped album id")
check(Album(json: ["result": ["id": 988, "title": "Result album"]])?.id == 988,
      "album inside result wrapper")
check(album?.displayTitle == "Album", "album title")
check(album?.artistLine == "Artist", "album artist line")
check(album?.coverURL?.absoluteString == "https://avatars.yandex.net/get-music-content/1/cover/400x400",
      "album cover URL")
check(track?.albumTitle == "Album", "track album title")
check(track?.albumArtistLine == "Artist", "track album artist")

// `/albums/{id}/with-tracks` returns `volumes` as an array of arrays. Older
// wrappers used objects with a `tracks` key; both must load.
let albumWithTracks: [String: Any] = [
    "id": 1,
    "title": "Record",
    "trackCount": 3,
    "volumes": [
        [
            ["id": "10", "title": "One", "album_id": 1],
            ["id": "11", "title": "Two", "album_id": 1],
        ],
        [
            ["id": "12", "title": "Three", "album_id": 1],
        ],
    ],
]
let albumTracks = parseAlbumTracks(albumWithTracks)
check(albumTracks.count == 3, "album volumes are arrays of tracks")
check(parseAlbumTracks(["result": albumWithTracks]).count == 3,
      "album tracks unwrap result wrapper")
check(albumTracks.map(\.title) == ["One", "Two", "Three"], "album track order")
check(parseAlbumTracks(["volumes": [["tracks": [["id": 21, "title": "Nested"]]]]]).first?.title == "Nested",
      "album volumes with tracks key")
check(parseAlbumTracks(["tracks": [["id": 22, "title": "Flat"]]]).first?.title == "Flat",
      "flat album tracks fallback")

let artistTracksJSON: [String: Any] = ["tracks": [["id": 31, "title": "Artist track"]]]
check(parseArtistTracks(artistTracksJSON).first?.title == "Artist track", "artist tracks wrapper")
check(parseArtistTracks([["id": 32, "title": "Bare"]]).first?.title == "Bare", "artist tracks bare array")
let artistAlbumsJSON: [String: Any] = ["albums": [["id": 40, "title": "Record"]]]
check(parseArtistAlbums(artistAlbumsJSON).first?.title == "Record", "artist albums wrapper")

if let track, let data = try? JSONEncoder().encode(track),
   let decoded = try? JSONDecoder().decode(Track.self, from: data) {
    check(decoded == track, "track Codable round-trip")
    check(decoded.coverURL == track.coverURL, "download metadata keeps cover URL")
} else {
    check(false, "track Codable round-trip")
}

let playlistJSON: [String: Any] = [
    "uid": 1,
    "kind": 3,
    "title": "Mix",
    "tracks": [["id": 5, "albumId": 6], ["id": 7]],
    "trackCount": 2,
    "owner": ["displayName": "Owner"],
    "cover": ["type": "mosaic", "itemsUri": ["music-avatars.example/cover/%%"]],
]
let playlist = Playlist(json: playlistJSON)
check(playlist?.trackIds == ["5:6", "7"], "playlist track ids")
check(playlist?.id == "1:3", "playlist id")
check(playlist?.trackCount == 2, "playlist track count")
check(playlist?.ownerName == "Owner", "playlist owner")
check(playlist?.coverURL?.absoluteString == "https://music-avatars.example/cover/500x500",
      "mosaic cover picks the first item")

let info = DownloadInfo(json: ["codec": "mp3", "bitrateInKbps": 320,
                               "downloadInfoUrl": "https://api.music.yandex.net/get-mp3/x"])
check(info?.bitrateKbps == 320, "download info bitrate")
check(info?.codec == "mp3", "download info codec")
check(info?.preview == false, "download info defaults to full stream")
let previewInfo = DownloadInfo(json: ["codec": "mp3", "preview": true,
                                      "downloadInfoUrl": "https://api.music.yandex.net/get-mp3/y"])
check(previewInfo?.preview == true, "download info detects 30s preview")

// MARK: Crypto (standard test vectors)

func hex(_ bytes: [UInt8]) -> String {
    bytes.map { String(format: "%02x", $0) }.joined()
}

check(hex(YandexCrypto.sha256(Array("abc".utf8)))
        == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
      "SHA-256 test vector")
check(hex(YandexCrypto.sha256([]))
        == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
      "SHA-256 empty message")
check(YandexCrypto.hmacSHA256Base64(key: "key", message: "The quick brown fox jumps over the lazy dog")
        == "97yD9DBThCSxMpjmqm+xQ+9NWaFJRhdZl0edvC0aPNg=",
      "HMAC-SHA256 test vector")
check(hex(YandexCrypto.md5(Array("abc".utf8))) == "900150983cd24fb0d6963f7d28e17f72",
      "MD5 test vector")
check(hex(YandexCrypto.md5([])) == "d41d8cd98f00b204e9800998ecf8427e",
      "MD5 empty message")
check(YandexCrypto.md5Hex("abc") == "900150983cd24fb0d6963f7d28e17f72", "MD5 hex")

print(failures == 0 ? "All iOS model tests passed" : "\(failures) failures")
exit(failures == 0 ? 0 : 1)
