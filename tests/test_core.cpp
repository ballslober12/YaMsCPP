#include <cassert>
#include <iostream>
#include <string>

#include "yam/client.hpp"
#include "yam/models.hpp"

using namespace yam;

static int failures = 0;
#define CHECK(cond)                                                                     \
    do {                                                                                \
        if (!(cond)) {                                                                  \
            std::cerr << "FAIL " << __LINE__ << ": " #cond "\n";                        \
            ++failures;                                                                 \
        }                                                                               \
    } while (0)

static void testUrlEncode() {
    CHECK(urlEncode("hello world") == "hello%20world");
    CHECK(urlEncode("Grüße") == "Gr%C3%BC%C3%9Fe");
    CHECK(urlEncode("a-b_c.d~e") == "a-b_c.d~e");
    CHECK(joinIds({"1:2", "3:4"}) == "1:2,3:4");
}

static void testModels() {
    Json trackJson = Json::parse(R"({
        "id": 123,
        "title": "Song",
        "version": "Live",
        "duration_ms": 185000,
        "available": true,
        "explicit": true,
        "lyrics_available": true,
        "cover_uri": "avatars.yandex.net/get-music-content/1/%%",
        "artists": [{"id": 7, "name": "Artist"}],
        "albums": [{"id": 55, "title": "Album", "cover_uri": "avatars.yandex.net/a/%%"}]
    })");
    Track t = Track::fromJson(trackJson);
    CHECK(t.id == 123);
    CHECK(t.title == "Song");
    CHECK(t.displayTitle() == "Song (Live)");
    CHECK(t.artistLine() == "Artist");
    CHECK(t.fullId() == "123:55");
    CHECK(t.durationText() == "3:05");
    CHECK(t.coverUrl("400x400") == "https://avatars.yandex.net/get-music-content/1/400x400");
    CHECK(t.explicitLyrics);

    Json playlistJson = Json::parse(R"({
        "uid": 5, "kind": 3, "title": "Mix", "track_count": 2,
        "cover": {"uri": "avatars.yandex.net/p/%%"},
        "owner": {"display_name": "Bob"},
        "tracks": [{"id": "10", "album_id": "20"}, {"id": 11}]
    })");
    Playlist p = Playlist::fromJson(playlistJson);
    CHECK(p.trackIds.size() == 2);
    CHECK(p.trackIds[0] == "10:20");
    CHECK(p.trackIds[1] == "11");
    CHECK(p.ownerName == "Bob");
    CHECK(p.coverUrl("200x200") == "https://avatars.yandex.net/p/200x200");

    Json artistJson = Json::parse(R"({"id": 9, "name": "A", "cover": {"uri": "avatars.yandex.net/a/%%"}})");
    Artist a = Artist::fromJson(artistJson);
    CHECK(a.id == 9);
    CHECK(a.coverUrl("100x100") == "https://avatars.yandex.net/a/100x100");

    Json albumJson = Json::parse(R"({"id": 2, "title": "T", "year": 2020, "track_count": 12,
        "artists": [{"id": 3, "name": "B"}], "cover_uri": "avatars.yandex.net/x/%%"})");
    Album al = Album::fromJson(albumJson);
    CHECK(al.year == 2020);
    CHECK(al.trackCount == 12);
    CHECK(al.artistLine() == "B");

    // The live API returns camelCase for many endpoints (tracks, likes,
    // search, rotor). Models describe snake_case names, so parsing must
    // accept and normalise both spellings.
    Json camelTrack = Json::parse(R"({
        "id": "123",
        "title": "Camel",
        "durationMs": 185000,
        "albumId": "55",
        "coverUri": "avatars.yandex.net/c/%%",
        "lyricsAvailable": true,
        "explicit": true,
        "artists": [{"id": 7, "name": "Artist"}],
        "albums": [{"id": 55, "title": "Album", "coverUri": "avatars.yandex.net/a/%%"}]
    })");
    Track ct = Track::fromJson(camelTrack);
    CHECK(ct.id == 123);
    CHECK(ct.durationMs == 185000);
    CHECK(ct.albumId == 55);
    CHECK(ct.fullId() == "123:55");
    CHECK(ct.durationText() == "3:05");
    CHECK(ct.coverUrl("100x100") == "https://avatars.yandex.net/c/100x100");
    CHECK(ct.lyricsAvailable);
    CHECK(ct.albums.size() == 1);
    CHECK(ct.albums[0].coverUrl("100x100") == "https://avatars.yandex.net/a/100x100");

    Json camelAlbum = Json::parse(R"({"id": 2, "title": "T", "year": 2020, "trackCount": 12,
        "releaseDate": "2020-01-01", "artists": [{"id": 3, "name": "B"}],
        "coverUri": "avatars.yandex.net/x/%%"})");
    Album ca = Album::fromJson(camelAlbum);
    CHECK(ca.trackCount == 12);
    CHECK(ca.releaseDate == "2020-01-01");
    CHECK(ca.coverUrl("100x100") == "https://avatars.yandex.net/x/100x100");

    Json camelPlaylist = Json::parse(R"({"uid": 5, "kind": 3, "title": "Mix", "trackCount": 2,
        "playlistUuid": "abc", "cover": {"uri": "avatars.yandex.net/p/%%"},
        "owner": {"displayName": "Bob"},
        "tracks": [{"id": "10", "albumId": "20"}, {"id": 11}]})");
    Playlist cp = Playlist::fromJson(camelPlaylist);
    CHECK(cp.trackCount == 2);
    CHECK(cp.playlistUuid == "abc");
    CHECK(cp.ownerName == "Bob");
    CHECK(cp.trackIds.size() == 2);
    CHECK(cp.trackIds[0] == "10:20");
}

static void testLrcParsing() {
    std::string lrc =
        "[ar:Daft Punk]\n"
        "[00:00.27] Get lucky\n"
        "[00:07.15] Like the legend of the phoenix\n"
        "[01:02.5] Half second\n"
        "[01:03.250][01:04.250] Repeated line\n";
    auto lines = parseLrc(lrc);
    CHECK(lines.size() == 5);
    CHECK(lines[0].timeMs == 270);
    CHECK(lines[0].text == "Get lucky");
    CHECK(lines[1].timeMs == 7150);
    CHECK(lines[2].timeMs == 62500);
    CHECK(lines[3].timeMs == 63250);
    CHECK(lines[4].timeMs == 64250);
    CHECK(lines[3].text == "Repeated line");
    CHECK(parseLrc("no timestamps here").empty());
}

static void testLikePathSanity() {
    // just make sure API methods are callable / signatures compile
    Client c;
    (void)&Client::likedTracks;
    (void)&Client::likeTrack;
    (void)&Client::search;
    (void)&Client::rotorSessionNew;
    (void)c;
}

static void testNonPlusMode() {
    Client c;
    // Non-Plus defaults on and stays on for accounts without a Plus permission.
    CHECK(c.nonPlusMode());
    CHECK(c.effectiveNonPlus());
    c.setNonPlusMode(false);
    CHECK(!c.nonPlusMode());
    CHECK(c.effectiveNonPlus()); // hasPlus() is false before account status loads
    c.setNonPlusMode(true);
    CHECK(c.effectiveNonPlus());

    Json full = Json::parse(R"({"codec": "mp3", "bitrateInKbps": 192,
        "downloadInfoUrl": "https://api.music.yandex.net/get-mp3/x", "preview": false})");
    Json preview = Json::parse(R"({"codec": "mp3", "bitrateInKbps": 128,
        "downloadInfoUrl": "https://api.music.yandex.net/get-mp3/y", "preview": true})");
    CHECK(!DownloadInfo::fromJson(full).preview);
    CHECK(DownloadInfo::fromJson(preview).preview);
}

int main() {
    testUrlEncode();
    testModels();
    testLrcParsing();
    testLikePathSanity();
    testNonPlusMode();
    if (failures == 0) std::cout << "All tests passed\n";
    return failures == 0 ? 0 : 1;
}
