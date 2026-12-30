#pragma once

#include <optional>
#include <string>
#include <vector>

#include "json.hpp"

namespace yam {

using Json = nlohmann::json;

namespace jutil {
// Finds a key in an API object, accepting both snake_case and camelCase
// spellings. The Yandex Music API mostly returns camelCase, while the models
// are written against the snake_case names used by the Python reference
// library (which normalises keys while parsing).
const Json* find(const Json& j, const char* key);
std::string str(const Json& j, const char* key, const std::string& def = {});
long long integer(const Json& j, const char* key, long long def = 0);
bool boolean(const Json& j, const char* key, bool def = false);
const Json& arr(const Json& j, const char* key);
std::string firstString(const Json& j, std::initializer_list<const char*> keys);
std::string idString(const Json& j);
} // namespace jutil

struct Artist {
    long long id = 0;
    std::string name;
    std::string coverUri;
    Json raw;

    static Artist fromJson(const Json& j);
    std::string coverUrl(const std::string& size = "400x400") const;
};

struct Album {
    long long id = 0;
    std::string title;
    std::vector<Artist> artists;
    std::string coverUri;
    std::string genre;
    std::string releaseDate;
    std::string version;
    int year = 0;
    int trackCount = 0;
    bool available = true;
    Json raw;

    static Album fromJson(const Json& j);
    std::string artistLine() const;
    std::string coverUrl(const std::string& size = "400x400") const;
};

struct Track {
    long long id = 0;
    std::string title;
    std::string version;
    std::vector<Artist> artists;
    std::vector<Album> albums;
    std::string coverUri;
    int durationMs = 0;
    int albumId = 0;
    bool available = true;
    bool explicitLyrics = false;
    bool lyricsAvailable = false;
    Json raw;

    static Track fromJson(const Json& j);
    std::string artistLine() const;
    std::string displayTitle() const;
    std::string coverUrl(const std::string& size = "400x400") const;
    std::string fullId() const;
    std::string durationText() const;
};

struct Playlist {
    long long uid = 0;
    long long kind = 0;
    std::string title;
    std::string description;
    std::string ownerName;
    std::string coverUri;
    std::string playlistUuid;
    int trackCount = 0;
    std::vector<std::string> trackIds; // "id:albumId"
    Json raw;

    static Playlist fromJson(const Json& j);
    std::string coverUrl(const std::string& size = "400x400") const;
};

struct DownloadInfo {
    std::string codec;
    std::string downloadInfoUrl;
    int bitrateKbps = 0;
    bool direct = false;
    bool preview = false;
    Json raw;

    static DownloadInfo fromJson(const Json& j);
};

struct LyricLine {
    long long timeMs = 0;
    std::string text;
};

struct Lyrics {
    std::string text;
    std::vector<LyricLine> lines; // timestamped lines parsed from LRC
    long long id = 0;
    std::vector<std::string> writers;
    Json raw;
};

// Parses an LRC document (`[mm:ss.xx] line`). Returns an empty vector when the
// text has no timestamps. Multiple timestamps on one line are expanded.
std::vector<LyricLine> parseLrc(const std::string& text);

struct Account {
    long long uid = 0;
    std::string login;
    std::string displayName;
    std::string fullName;
};

struct Status {
    std::optional<Account> account;
    bool hasPlus = false;
    bool hasSubscription = false;
    std::string subscriptionName;
    Json raw;
};

struct SearchResults {
    std::string text;
    std::string misspell;
    std::vector<Track> tracks;
    std::vector<Album> albums;
    std::vector<Artist> artists;
    std::vector<Playlist> playlists;
    Json raw;
};

struct DeviceCode {
    std::string deviceCode;
    std::string userCode;
    std::string verificationUrl;
    int expiresIn = 0;
    int interval = 5;
};

struct OAuthToken {
    std::string accessToken;
    std::string refreshToken;
    std::string tokenType;
    int expiresIn = 0;
};

struct RotorSession {
    std::string radioSessionId;
    std::string batchId;
    bool terminated = false;
    std::vector<Track> tracks;
    Json raw;
};

std::vector<Track> parseTracks(const Json& array);
std::vector<Album> parseAlbums(const Json& array);
std::vector<Artist> parseArtists(const Json& array);
std::vector<Playlist> parsePlaylists(const Json& array);

} // namespace yam
