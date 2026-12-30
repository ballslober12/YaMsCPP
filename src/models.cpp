#include "yam/models.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace yam {

namespace jutil {

namespace {

std::string snakeToCamel(const std::string& key) {
    std::string out;
    out.reserve(key.size());
    bool upper = false;
    for (char c : key) {
        if (c == '_' || c == '-') {
            upper = true;
            continue;
        }
        if (upper) {
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
            upper = false;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string camelToSnake(const std::string& key) {
    std::string out;
    out.reserve(key.size() + 4);
    for (size_t i = 0; i < key.size(); ++i) {
        char c = key[i];
        if (c == '-') {
            out.push_back('_');
            continue;
        }
        if (std::isupper(static_cast<unsigned char>(c))) {
            if (i > 0) out.push_back('_');
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        } else {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace

const Json* find(const Json& j, const char* key) {
    if (!key || !j.is_object()) return nullptr;
    auto it = j.find(key);
    if (it != j.end() && !it->is_null()) return &*it;

    std::string k(key);
    std::string alt;
    if (k.find('_') != std::string::npos || k.find('-') != std::string::npos) alt = snakeToCamel(k);
    else alt = camelToSnake(k);
    if (!alt.empty() && alt != k) {
        it = j.find(alt);
        if (it != j.end() && !it->is_null()) return &*it;
    }
    // Some endpoints use kebab-case instead of snake_case.
    if (k.find('_') != std::string::npos) {
        std::replace(k.begin(), k.end(), '_', '-');
        it = j.find(k);
        if (it != j.end() && !it->is_null()) return &*it;
    }
    return nullptr;
}

std::string str(const Json& j, const char* key, const std::string& def) {
    const Json* v = find(j, key);
    if (!v) return def;
    if (v->is_string()) return v->get<std::string>();
    if (v->is_number_integer()) return std::to_string(v->get<long long>());
    if (v->is_number_unsigned()) return std::to_string(v->get<unsigned long long>());
    if (v->is_number_float()) return std::to_string(v->get<double>());
    return def;
}

long long integer(const Json& j, const char* key, long long def) {
    const Json* v = find(j, key);
    if (!v) return def;
    if (v->is_number_integer()) return v->get<long long>();
    if (v->is_number_unsigned()) return static_cast<long long>(v->get<unsigned long long>());
    if (v->is_number_float()) return static_cast<long long>(v->get<double>());
    if (v->is_string()) {
        try { return std::stoll(v->get<std::string>()); } catch (...) { return def; }
    }
    return def;
}

bool boolean(const Json& j, const char* key, bool def) {
    const Json* v = find(j, key);
    if (!v) return def;
    if (v->is_boolean()) return v->get<bool>();
    if (v->is_number_integer()) return v->get<long long>() != 0;
    return def;
}

const Json& arr(const Json& j, const char* key) {
    static const Json empty = Json::array();
    const Json* v = find(j, key);
    if (!v || !v->is_array()) return empty;
    return *v;
}

std::string firstString(const Json& j, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        auto v = str(j, key);
        if (!v.empty()) return v;
    }
    return {};
}

std::string idString(const Json& j) {
    if (j.is_number_integer()) return std::to_string(j.get<long long>());
    if (j.is_number_unsigned()) return std::to_string(j.get<unsigned long long>());
    if (j.is_string()) return j.get<std::string>();
    return {};
}

} // namespace jutil

namespace {

std::string makeCoverUrl(std::string uri, const std::string& size) {
    if (uri.empty()) return {};
    if (uri.rfind("http://", 0) == 0 || uri.rfind("https://", 0) == 0) return uri;
    auto pos = uri.find("%%");
    if (pos != std::string::npos) uri.replace(pos, 2, size);
    return "https://" + uri;
}

std::string nestedCover(const Json& j, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        const Json* value = jutil::find(j, key);
        if (!value) continue;
        if (value->is_string()) return value->get<std::string>();
        if (value->is_object()) {
            auto uri = jutil::str(*value, "uri");
            if (!uri.empty()) return uri;
        }
    }
    return {};
}

} // namespace

Artist Artist::fromJson(const Json& j) {
    Artist a;
    a.raw = j;
    a.id = jutil::integer(j, "id");
    a.name = jutil::str(j, "name");
    a.coverUri = nestedCover(j, {"cover", "cover_uri", "og_image", "op_image"});
    return a;
}

std::string Artist::coverUrl(const std::string& size) const { return makeCoverUrl(coverUri, size); }

Album Album::fromJson(const Json& j) {
    Album a;
    a.raw = j;
    a.id = jutil::integer(j, "id");
    a.title = jutil::str(j, "title");
    a.coverUri = nestedCover(j, {"cover_uri", "cover", "og_image"});
    a.genre = jutil::str(j, "genre");
    a.releaseDate = jutil::str(j, "release_date");
    a.version = jutil::str(j, "version");
    a.year = static_cast<int>(jutil::integer(j, "year"));
    a.trackCount = static_cast<int>(jutil::integer(j, "track_count", 0));
    a.available = jutil::boolean(j, "available", true);
    for (const auto& artist : jutil::arr(j, "artists")) a.artists.push_back(Artist::fromJson(artist));
    return a;
}

std::string Album::artistLine() const {
    std::string out;
    for (size_t i = 0; i < artists.size(); ++i) {
        if (i) out += ", ";
        out += artists[i].name;
    }
    return out;
}

std::string Album::coverUrl(const std::string& size) const { return makeCoverUrl(coverUri, size); }

Track Track::fromJson(const Json& j) {
    Track t;
    t.raw = j;
    t.id = jutil::integer(j, "id");
    t.title = jutil::str(j, "title");
    t.version = jutil::str(j, "version");
    t.coverUri = nestedCover(j, {"cover_uri", "og_image", "cutout_cover"});
    t.durationMs = static_cast<int>(jutil::integer(j, "duration_ms"));
    t.available = jutil::boolean(j, "available", true);
    t.explicitLyrics = jutil::boolean(j, "explicit", false);
    t.lyricsAvailable = jutil::boolean(j, "lyrics_available", false);
    for (const auto& artist : jutil::arr(j, "artists")) t.artists.push_back(Artist::fromJson(artist));
    for (const auto& album : jutil::arr(j, "albums")) t.albums.push_back(Album::fromJson(album));
    t.albumId = static_cast<int>(jutil::integer(j, "album_id"));
    if (t.albumId == 0 && !t.albums.empty()) t.albumId = static_cast<int>(t.albums.front().id);
    if (t.coverUri.empty() && !t.albums.empty()) t.coverUri = t.albums.front().coverUri;
    return t;
}

std::string Track::artistLine() const {
    std::string out;
    for (size_t i = 0; i < artists.size(); ++i) {
        if (i) out += ", ";
        out += artists[i].name;
    }
    return out;
}

std::string Track::displayTitle() const {
    if (version.empty()) return title;
    return title + " (" + version + ")";
}

std::string Track::coverUrl(const std::string& size) const { return makeCoverUrl(coverUri, size); }

std::string Track::fullId() const {
    if (albumId > 0) return std::to_string(id) + ":" + std::to_string(albumId);
    return std::to_string(id);
}

std::string Track::durationText() const {
    int total = durationMs / 1000;
    int minutes = total / 60;
    int seconds = total % 60;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d:%02d", minutes, seconds);
    return buf;
}

Playlist Playlist::fromJson(const Json& j) {
    Playlist p;
    p.raw = j;
    p.uid = jutil::integer(j, "uid");
    p.kind = jutil::integer(j, "kind");
    p.title = jutil::str(j, "title");
    p.description = jutil::str(j, "description");
    p.playlistUuid = jutil::str(j, "playlist_uuid");
    p.trackCount = static_cast<int>(jutil::integer(j, "track_count"));
    p.coverUri = nestedCover(j, {"cover", "dummy_cover", "og_image", "image"});
    auto owner = j.find("owner");
    if (owner != j.end() && owner->is_object())
        p.ownerName = jutil::firstString(*owner, {"display_name", "name", "login"});
    if (p.ownerName.empty()) {
        auto user = j.find("user");
        if (user != j.end() && user->is_object())
            p.ownerName = jutil::firstString(*user, {"display_name", "name", "login"});
    }
    for (const auto& entry : jutil::arr(j, "tracks")) {
        if (!entry.is_object()) continue;
        const Json* idValue = jutil::find(entry, "id");
        const Json* albumValue = jutil::find(entry, "album_id");
        std::string id = idValue ? jutil::idString(*idValue) : std::string{};
        std::string albumId = albumValue ? jutil::idString(*albumValue) : std::string{};
        if (id.empty()) continue;
        p.trackIds.push_back(albumId.empty() ? id : id + ":" + albumId);
    }
    if (p.trackCount == 0) p.trackCount = static_cast<int>(p.trackIds.size());
    return p;
}

std::string Playlist::coverUrl(const std::string& size) const { return makeCoverUrl(coverUri, size); }

DownloadInfo DownloadInfo::fromJson(const Json& j) {
    DownloadInfo d;
    d.raw = j;
    d.codec = jutil::str(j, "codec");
    d.downloadInfoUrl = jutil::firstString(j, {"download_info_url", "downloadInfoUrl"});
    d.bitrateKbps = static_cast<int>(jutil::integer(j, "bitrate_in_kbps", jutil::integer(j, "bitrateInKbps")));
    d.direct = jutil::boolean(j, "direct");
    d.preview = jutil::boolean(j, "preview");
    return d;
}

std::vector<LyricLine> parseLrc(const std::string& text) {
    std::vector<LyricLine> out;
    auto trimmed = [](const std::string& s) {
        size_t a = s.find_first_not_of(" \t\r\n");
        if (a == std::string::npos) return std::string{};
        size_t b = s.find_last_not_of(" \t\r\n");
        return s.substr(a, b - a + 1);
    };

    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();

        std::vector<long long> stamps;
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
            if (i >= line.size() || line[i] != '[') break;
            size_t close = line.find(']', i + 1);
            if (close == std::string::npos) break;
            std::string tag = line.substr(i + 1, close - i - 1);
            i = close + 1;
            // [mm:ss], [mm:ss.xx], [mm:ss.xxx] or [hh:mm:ss.xx]
            std::vector<std::string> parts;
            std::string frac;
            std::string cur;
            bool inFrac = false;
            bool numeric = !tag.empty();
            for (char c : tag) {
                if (c == ':' && !inFrac) {
                    parts.push_back(cur);
                    cur.clear();
                } else if (c == '.' && !inFrac) {
                    parts.push_back(cur);
                    cur.clear();
                    inFrac = true;
                } else if (std::isdigit(static_cast<unsigned char>(c))) {
                    cur.push_back(c);
                } else {
                    numeric = false;
                    break;
                }
            }
            if (numeric) {
                if (inFrac) frac = cur;
                else if (!cur.empty()) parts.push_back(cur);
            }
            if (!numeric || parts.empty() || parts.size() > 3) continue; // metadata tag
            for (const auto& piece : parts)
                if (piece.empty()) { numeric = false; break; }
            if (!numeric) continue;
            auto toInt = [](const std::string& s) { return std::stoi(s); };
            long long whole = 0;
            for (const auto& piece : parts) whole = whole * 60 + toInt(piece);
            long long ms = whole * 1000;
            if (!frac.empty()) {
                if (frac.size() == 1) ms += toInt(frac) * 100;
                else if (frac.size() == 2) ms += toInt(frac) * 10;
                else ms += toInt(frac);
            }
            stamps.push_back(ms);
        }
        if (stamps.empty()) continue;
        std::string body = trimmed(line.substr(i));
        if (body.empty()) continue;
        for (long long ms : stamps) out.push_back({ms, body});
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const LyricLine& a, const LyricLine& b) { return a.timeMs < b.timeMs; });
    return out;
}

std::vector<Track> parseTracks(const Json& array) {
    std::vector<Track> out;
    if (!array.is_array()) return out;
    for (const auto& item : array) {
        if (!item.is_object()) continue;
        const Json* track = jutil::find(item, "track");
        if (track && track->is_object()) out.push_back(Track::fromJson(*track));
        else out.push_back(Track::fromJson(item));
    }
    return out;
}

std::vector<Album> parseAlbums(const Json& array) {
    std::vector<Album> out;
    if (!array.is_array()) return out;
    for (const auto& item : array)
        if (item.is_object()) out.push_back(Album::fromJson(item));
    return out;
}

std::vector<Artist> parseArtists(const Json& array) {
    std::vector<Artist> out;
    if (!array.is_array()) return out;
    for (const auto& item : array)
        if (item.is_object()) out.push_back(Artist::fromJson(item));
    return out;
}

std::vector<Playlist> parsePlaylists(const Json& array) {
    std::vector<Playlist> out;
    if (!array.is_array()) return out;
    for (const auto& item : array)
        if (item.is_object()) out.push_back(Playlist::fromJson(item));
    return out;
}

} // namespace yam
