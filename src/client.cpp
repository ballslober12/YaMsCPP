#include "yam/client.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/md5.h>
#include <system_error>
#include <thread>

namespace yam {
namespace {

constexpr const char* kClientId = "23cabbbdc6cd418abb4b39c32c41195d";
constexpr const char* kClientSecret = "53bc75238f0c4d08a118e51fe9203300";
constexpr const char* kDefaultSignKey = "p93jhgh689SBReK6ghtw62";
constexpr const char* kDesktopSignKey = "kzqU4XhfCaY6B6JTHODeq5";
constexpr const char* kDesktopClient = "YandexMusicDesktopAppWindows/5.95.0";
constexpr const char* kAndroidClient = "YandexMusicAndroid/24023621";
constexpr const char* kSignSalt = "XGRlBW9FXlekgbPrRHuSiA";

std::string base64(const unsigned char* data, size_t len) {
    std::string out;
    out.resize(4 * ((len + 2) / 3) + 1);
    int n = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), data, static_cast<int>(len));
    out.resize(n > 0 ? static_cast<size_t>(n) : 0);
    return out;
}

std::string hmacSha256Base64(const std::string& key, const std::string& message) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digestLen = 0;
    HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
         reinterpret_cast<const unsigned char*>(message.data()), message.size(), digest, &digestLen);
    return base64(digest, digestLen);
}

std::string md5Hex(const std::string& input) {
    unsigned char digest[MD5_DIGEST_LENGTH];
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_md5(), nullptr);
    EVP_DigestUpdate(ctx, input.data(), input.size());
    unsigned int len = 0;
    EVP_DigestFinal_ex(ctx, digest, &len);
    EVP_MD_CTX_free(ctx);
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (unsigned int i = 0; i < len; ++i) {
        out += hex[digest[i] >> 4];
        out += hex[digest[i] & 0xF];
    }
    return out;
}

std::string isoNow() {
    using namespace std::chrono;
    auto now = system_clock::now();
    auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
    std::time_t t = system_clock::to_time_t(now);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms.count()));
    return buf;
}

std::string xmlTag(const std::string& xml, const std::string& tag) {
    std::string open = "<" + tag + ">";
    std::string close = "</" + tag + ">";
    auto start = xml.find(open);
    if (start == std::string::npos) return {};
    start += open.size();
    auto end = xml.find(close, start);
    if (end == std::string::npos) return {};
    return xml.substr(start, end - start);
}

std::string errorMessage(const Json& j, const std::string& fallback) {
    if (j.is_object()) {
        auto desc = jutil::firstString(j, {"error_description", "errorDescription", "message", "error"});
        if (!desc.empty()) return desc;
    }
    return fallback;
}

} // namespace

std::string urlEncode(const std::string& value) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 3);
    for (unsigned char c : value) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0xF];
        }
    }
    return out;
}

std::string joinIds(const std::vector<std::string>& ids) {
    std::string out;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (i) out += ',';
        out += ids[i];
    }
    return out;
}

Client::Client(std::string token, std::string baseUrl, std::string language)
    : token_(std::move(token)), baseUrl_(std::move(baseUrl)), language_(std::move(language)),
      http_("YaMusicCpp/1.0 (Linux)") {
    http_.setDefaultHeader("Accept-Language", language_);
}

HttpHeaders Client::commonHeaders() const {
    HttpHeaders h;
    h["X-Yandex-Music-Client"] = kAndroidClient;
    if (!token_.empty()) h["Authorization"] = "OAuth " + token_;
    return h;
}

void Client::setToken(const std::string& token) { token_ = token; }

void Client::setLanguage(const std::string& lang) {
    language_ = lang;
    http_.setDefaultHeader("Accept-Language", lang);
}

std::string Client::apiUrl(const std::string& path) const {
    if (path.rfind("http://", 0) == 0 || path.rfind("https://", 0) == 0) return path;
    return baseUrl_ + (path.empty() || path.front() == '/' ? path : "/" + path);
}

Json Client::parse(const HttpResponse& response) const {
    if (response.networkError())
        throw ApiError(0, "network error: " + response.error);
    Json body;
    if (!response.body.empty()) {
        try {
            body = Json::parse(response.body);
        } catch (const std::exception&) {
            if (response.status >= 200 && response.status < 300) return response.body;
        }
    }
    if (response.status < 200 || response.status >= 300) {
        std::string msg = errorMessage(body, response.body.substr(0, 300));
        throw ApiError(response.status, "HTTP " + std::to_string(response.status) + ": " + msg);
    }
    if (body.is_object() && body.contains("result")) return body["result"];
    return body;
}

Json Client::get(const std::string& path, const Params& params, const HttpHeaders& headers) {
    std::string url = apiUrl(path);
    if (!params.empty()) {
        std::string query;
        for (const auto& [k, v] : params) {
            query += (query.empty() ? "?" : "&");
            query += urlEncode(k) + "=" + urlEncode(v);
        }
        url += query;
    }
    HttpHeaders h = commonHeaders();
    for (const auto& [k, v] : headers) h[k] = v;
    return parse(http_.get(url, h));
}

Json Client::post(const std::string& path, const Params& params, const HttpHeaders& headers) {
    std::string body;
    for (const auto& [k, v] : params) {
        if (!body.empty()) body += "&";
        body += urlEncode(k) + "=" + urlEncode(v);
    }
    HttpHeaders h = commonHeaders();
    for (const auto& [k, v] : headers) h[k] = v;
    return parse(http_.post(apiUrl(path), body, "application/x-www-form-urlencoded", h));
}

Json Client::postJson(const std::string& path, const Json& body, const HttpHeaders& headers) {
    HttpHeaders h = commonHeaders();
    for (const auto& [k, v] : headers) h[k] = v;
    return parse(http_.post(apiUrl(path), body.dump(), "application/json", h));
}

Json Client::putJson(const std::string& path, const Json& body, const HttpHeaders& headers) {
    HttpHeaders h = commonHeaders();
    for (const auto& [k, v] : headers) h[k] = v;
    return parse(http_.put(apiUrl(path), body.dump(), "application/json", h));
}

Json Client::deleteJson(const std::string& path, const Json& body, const HttpHeaders& headers) {
    HttpHeaders h = commonHeaders();
    for (const auto& [k, v] : headers) h[k] = v;
    return parse(http_.del(apiUrl(path), body.dump(), "application/json", h));
}

HttpResponse Client::getRaw(const std::string& url, const HttpHeaders& headers) {
    HttpHeaders h = commonHeaders();
    for (const auto& [k, v] : headers) h[k] = v;
    return http_.get(url, h);
}

HttpResponse Client::postRaw(const std::string& url, const std::string& body, const std::string& contentType,
                             const HttpHeaders& headers) {
    HttpHeaders h = commonHeaders();
    for (const auto& [k, v] : headers) h[k] = v;
    return http_.post(url, body, contentType, h);
}

bool Client::downloadFile(const std::string& url, const std::string& path, std::string* error,
                          const HttpHeaders& headers) {
    return http_.download(url, path, headers, error);
}

// ------------------------------------------------------------------ auth

DeviceCode Client::requestDeviceCode(const std::string& deviceId, const std::string& deviceName,
                                     const std::string& clientId) {
    std::string id = deviceId.empty() ? std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) : deviceId;
    std::string name = deviceName.empty() ? "YaMusicCpp" : deviceName;
    std::string cid = clientId.empty() ? kClientId : clientId;
    std::string body = "client_id=" + urlEncode(cid) + "&device_id=" + urlEncode(id) +
                       "&device_name=" + urlEncode(name);
    auto response = postRaw(oauthBase_ + "/device/code", body, "application/x-www-form-urlencoded");
    if (response.networkError()) throw ApiError(0, "network error: " + response.error);
    Json j;
    try {
        j = Json::parse(response.body);
    } catch (...) {
        throw ApiError(response.status, "invalid device code response");
    }
    if (response.status < 200 || response.status >= 300 || j.contains("error"))
        throw ApiError(response.status, errorMessage(j, "device code request failed"));
    DeviceCode code;
    code.deviceCode = jutil::str(j, "device_code");
    code.userCode = jutil::str(j, "user_code");
    code.verificationUrl = jutil::str(j, "verification_url");
    code.expiresIn = static_cast<int>(jutil::integer(j, "expires_in", 300));
    code.interval = static_cast<int>(jutil::integer(j, "interval", 5));
    return code;
}

std::optional<OAuthToken> Client::pollDeviceToken(const std::string& deviceCode, const std::string& clientId,
                                                  const std::string& clientSecret) {
    std::string body = "grant_type=device_code&code=" + urlEncode(deviceCode) +
                       "&client_id=" + urlEncode(clientId.empty() ? kClientId : clientId) +
                       "&client_secret=" + urlEncode(clientSecret.empty() ? kClientSecret : clientSecret);
    auto response = postRaw(oauthBase_ + "/token", body, "application/x-www-form-urlencoded");
    if (response.networkError()) throw ApiError(0, "network error: " + response.error);
    if (response.body.find("authorization_pending") != std::string::npos) return std::nullopt;
    Json j;
    try {
        j = Json::parse(response.body);
    } catch (...) {
        throw ApiError(response.status, "invalid OAuth response");
    }
    if (j.contains("access_token")) {
        OAuthToken token;
        token.accessToken = jutil::str(j, "access_token");
        token.refreshToken = jutil::str(j, "refresh_token");
        token.tokenType = jutil::str(j, "token_type");
        token.expiresIn = static_cast<int>(jutil::integer(j, "expires_in", 0));
        setToken(token.accessToken);
        return token;
    }
    std::string error = jutil::firstString(j, {"error", "error_description"});
    if (error == "authorization_pending") return std::nullopt;
    throw ApiError(response.status, error.empty() ? response.body : error);
}

OAuthToken Client::deviceAuth(const std::function<void(const DeviceCode&)>& onCode,
                              const std::function<bool()>& shouldCancel, double pollInterval, double timeout,
                              const std::string& deviceName) {
    DeviceCode code = requestDeviceCode({}, deviceName);
    if (onCode) onCode(code);
    double interval = pollInterval > 0 ? pollInterval : code.interval;
    double total = timeout > 0 ? timeout : code.expiresIn;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<long long>(total * 1000));
    while (true) {
        if (shouldCancel && shouldCancel()) throw ApiError(0, "cancelled");
        auto token = pollDeviceToken(code.deviceCode);
        if (token) return *token;
        if (std::chrono::steady_clock::now() >= deadline) throw ApiError(0, "device auth timed out");
        std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<long long>(interval * 1000)));
    }
}

OAuthToken Client::signInWithPassword(const std::string& username, const std::string& password) {
    std::string body = "grant_type=password&username=" + urlEncode(username) +
                       "&password=" + urlEncode(password) + "&client_id=" + kClientId +
                       "&client_secret=" + kClientSecret;
    auto response = postRaw(oauthBase_ + "/token", body);
    if (response.networkError()) throw ApiError(0, "network error: " + response.error);
    Json j;
    try {
        j = Json::parse(response.body);
    } catch (...) {
        throw ApiError(response.status, "invalid OAuth response");
    }
    if (!j.contains("access_token"))
        throw ApiError(response.status, errorMessage(j, "password login failed (use device code login)"));
    OAuthToken token;
    token.accessToken = jutil::str(j, "access_token");
    token.refreshToken = jutil::str(j, "refresh_token");
    token.tokenType = jutil::str(j, "token_type");
    token.expiresIn = static_cast<int>(jutil::integer(j, "expires_in", 0));
    setToken(token.accessToken);
    return token;
}

// --------------------------------------------------------------- account

Status Client::init() {
    Status status = accountStatus();
    if (status.account) uid_ = status.account->uid;
    return status;
}

Status Client::accountStatus() {
    Json j = get("/account/status");
    Status s;
    s.raw = j;
    // Newer account responses omit "plus" and report the active subscription
    // through permissions.values instead (e.g. "play-full-tracks").
    bool hasFullPermission = false;
    if (j.contains("permissions") && j["permissions"].is_object()) {
        for (const auto& value : jutil::arr(j["permissions"], "values")) {
            if (value.is_string() && value.get<std::string>() == "play-full-tracks") {
                hasFullPermission = true;
                break;
            }
        }
    }
    s.hasPlus = hasFullPermission || (j.contains("plus") && !j["plus"].is_null());
    s.hasSubscription = j.contains("subscription") && !j["subscription"].is_null();
    if (s.hasSubscription) s.subscriptionName = jutil::str(j["subscription"], "name");
    hasPlus_ = s.hasPlus || s.hasSubscription;
    auto acc = j.find("account");
    if (acc != j.end() && acc->is_object()) {
        Account a;
        a.uid = jutil::integer(*acc, "uid");
        a.login = jutil::str(*acc, "login");
        a.displayName = jutil::str(*acc, "display_name");
        a.fullName = jutil::str(*acc, "full_name");
        if (a.displayName.empty()) a.displayName = a.login;
        s.account = a;
        if (uid_ == 0) uid_ = a.uid;
    }
    return s;
}

Json Client::accountSettings() { return get("/account/settings"); }

Json Client::accountSettingsSet(const Json& values) {
    Params params;
    for (auto it = values.begin(); it != values.end(); ++it) {
        if (it.value().is_string()) params.emplace_back(it.key(), it.value().get<std::string>());
        else params.emplace_back(it.key(), it.value().dump());
    }
    return post("/account/settings", params);
}

Json Client::settings() { return get("/settings"); }
Json Client::permissionAlerts() { return get("/permission-alerts"); }
Json Client::accountExperiments() { return get("/account/experiments"); }
Json Client::accountExperimentsDetails() { return get("/account/experiments/details"); }
Json Client::consumePromoCode(const std::string& code) {
    return post("/account/consume-promo-code", {{"code", code}, {"language", language_}});
}

// ---------------------------------------------------------------- tracks

std::vector<Track> Client::tracks(const std::vector<std::string>& ids, bool withPositions) {
    if (ids.empty()) return {};
    Json j = post("/tracks", {{"track-ids", joinIds(ids)}, {"with-positions", withPositions ? "true" : "false"}});
    return parseTracks(j);
}

std::optional<Track> Client::track(const std::string& id) {
    auto list = tracks({id});
    if (list.empty()) return std::nullopt;
    return list.front();
}

std::vector<DownloadInfo> Client::downloadInfos(const std::string& trackId) {
    // These are the web player's anti-ad parameters: /download-info returns the
    // track itself instead of substituting an ad preroll for non-Plus accounts.
    Params params;
    HttpHeaders headers;
    if (effectiveNonPlus()) {
        params = {{"from", "web-main"},
                  {"external-domain", "music.yandex.ru"},
                  {"overloading", "false"}};
        headers["X-Yandex-Music-Client"] = "YandexMusicWeb/5.0";
        headers["Referer"] = "https://music.yandex.ru/";
        headers["Origin"] = "https://music.yandex.ru";
    }
    Json j = get("/tracks/" + urlEncode(trackId) + "/download-info", params, headers);
    std::vector<DownloadInfo> out;
    if (j.is_array()) {
        for (const auto& item : j) out.push_back(DownloadInfo::fromJson(item));
    } else if (j.is_object()) {
        const Json* infos = jutil::find(j, "download_infos");
        if (infos && infos->is_array()) {
            for (const auto& item : *infos) out.push_back(DownloadInfo::fromJson(item));
        }
    }
    return out;
}

std::string Client::signTrack(const std::string& trackId) const {
    auto now = std::chrono::system_clock::now();
    auto ts = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    return hmacSha256Base64(kDefaultSignKey, trackId + std::to_string(ts));
}

std::string Client::signFileInfo(const std::string& trackId, const std::string& quality,
                                 const std::vector<std::string>& codecs, const std::string& transport) const {
    auto now = std::chrono::system_clock::now();
    auto ts = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    std::string message = std::to_string(ts) + trackId + quality + joinIds(codecs) + transport;
    std::string sign = hmacSha256Base64(kDesktopSignKey, message);
    if (!sign.empty()) sign.pop_back();
    return sign;
}

std::string Client::directLinkFromXml(const std::string& xml) const {
    std::string host = xmlTag(xml, "host");
    std::string path = xmlTag(xml, "path");
    std::string ts = xmlTag(xml, "ts");
    std::string s = xmlTag(xml, "s");
    if (host.empty() || path.empty() || s.empty()) return {};
    std::string sign = md5Hex(std::string(kSignSalt) + path.substr(1) + s);
    return "https://" + host + "/get-mp3/" + sign + "/" + ts + path;
}

std::string Client::resolveDownloadUrl(const std::string& trackId, const std::string& quality, std::string* error) {
    try {
        auto infos = downloadInfos(trackId);
        // Full tracks take priority over 30-second preview variants.
        auto full = infos;
        full.erase(std::remove_if(full.begin(), full.end(), [](const DownloadInfo& i) { return i.preview; }),
                   full.end());
        if (!full.empty()) infos = std::move(full);
        // Prefer mp3, best bitrate for hq, modest for nq.
        std::sort(infos.begin(), infos.end(), [&](const DownloadInfo& a, const DownloadInfo& b) {
            bool amp3 = a.codec.find("mp3") != std::string::npos;
            bool bmp3 = b.codec.find("mp3") != std::string::npos;
            if (amp3 != bmp3) return amp3;
            return a.bitrateKbps > b.bitrateKbps;
        });
        for (const auto& info : infos) {
            if (info.downloadInfoUrl.empty()) continue;
            if (quality == "nq" && info.bitrateKbps > 192) continue;
            if (quality == "hq" && info.bitrateKbps < 256 && infos.size() > 1) continue;
            auto xml = getRaw(info.downloadInfoUrl);
            if (!xml.ok()) continue;
            auto link = directLinkFromXml(xml.body);
            if (!link.empty()) return link;
        }
    } catch (const std::exception& e) {
        if (error && error->empty()) *error = e.what();
    }
    // Fallback: file-info endpoint (premium, Plus accounts with Non-Plus off).
    if (!effectiveNonPlus()) {
        try {
            std::string url = fileInfoUrl(trackId, quality == "lossless" ? "lossless" : "hq");
            if (!url.empty()) return url;
        } catch (const std::exception&) {
        }
    }
    if (effectiveNonPlus() && error && error->empty()) {
        *error = "This track requires Yandex Plus; no ad-free stream is available";
    }
    return {};
}

std::string Client::fileInfoUrl(const std::string& trackId, const std::string& quality,
                                const std::vector<std::string>& codecs, const std::string& transport) {
    auto now = std::chrono::system_clock::now();
    auto ts = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    std::string sign = signFileInfo(trackId, quality, codecs, transport);
    Params params = {{"ts", std::to_string(ts)},
                     {"trackId", trackId},
                     {"quality", quality},
                     {"codecs", joinIds(codecs)},
                     {"transports", transport},
                     {"sign", sign}};
    Json j = get("/get-file-info", params, {{"X-Yandex-Music-Client", kDesktopClient}});
    const Json* info = jutil::find(j, "download_info");
    if (info && info->is_object()) {
        const Json* urls = jutil::find(*info, "urls");
        if (urls && urls->is_array() && !urls->empty()) return urls->front().get<std::string>();
        auto url = jutil::str(*info, "url");
        if (!url.empty()) return url;
    }
    return {};
}

bool Client::downloadTrack(const std::string& trackId, const std::string& path, const std::string& quality,
                           std::string* error) {
    std::string url;
    try {
        url = resolveDownloadUrl(trackId, quality, error);
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
    if (url.empty()) {
        if (error) *error = "no download link for track " + trackId;
        return false;
    }
    std::error_code dirEc;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), dirEc);
    std::string tmp = path + ".part";
    if (!downloadFile(url, tmp, error)) return false;
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        if (error) *error = "cannot move downloaded file";
        return false;
    }
    return true;
}

Lyrics Client::lyrics(const std::string& trackId, const std::string& format) {
    // The lyrics endpoint expects the numeric track id and an HMAC over
    // "<numeric id><timestamp>"; a full "id:albumId" pair is rejected.
    std::string numericId = trackId;
    auto colon = numericId.find(':');
    if (colon != std::string::npos) numericId = numericId.substr(0, colon);
    auto now = std::chrono::system_clock::now();
    auto ts = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    std::string message = numericId + std::to_string(ts);
    std::string sign = hmacSha256Base64(kDefaultSignKey, message);
    Json j = get("/tracks/" + urlEncode(numericId) + "/lyrics",
                 {{"format", format}, {"timeStamp", std::to_string(ts)}, {"sign", sign}});
    Lyrics out;
    out.raw = j;
    out.id = jutil::integer(j, "lyric_id", jutil::integer(j, "lyrics_id"));
    for (const auto& w : jutil::arr(j, "writers"))
        if (w.is_string()) out.writers.push_back(w.get<std::string>());
    std::string downloadUrl = jutil::str(j, "download_url");
    if (!downloadUrl.empty()) {
        auto response = getRaw(downloadUrl);
        if (response.ok()) {
            out.text = response.body;
            out.lines = parseLrc(out.text);
        }
    }
    return out;
}

Json Client::trackSupplement(const std::string& trackId) {
    return get("/tracks/" + urlEncode(trackId) + "/supplement");
}
Json Client::similarTracks(const std::string& trackId) {
    return get("/tracks/" + urlEncode(trackId) + "/similar");
}
Json Client::trackFullInfo(const std::string& trackId) {
    return get("/tracks/" + urlEncode(trackId) + "/full-info");
}

bool Client::playAudio(const std::string& trackId, const std::string& from, const std::string& albumId,
                       const std::string& playlistId, bool fromCache) {
    Json body = {{"trackId", trackId}, {"from", from}, {"albumId", albumId}, {"fromCache", fromCache}};
    if (!playlistId.empty()) body["playlistId"] = playlistId;
    Json j = postJson("/play-audio", body);
    return j.is_string() && j.get<std::string>() == "ok";
}

Json Client::afterTrack(const std::string& trackId, const std::string& from, const std::string& albumId,
                        double playedSeconds, double totalSeconds) {
    // /after-track is the ad-insertion endpoint; never call it in Non-Plus mode.
    if (effectiveNonPlus()) return Json::object();
    return get("/after-track", {{"track-id", trackId},
                               {"from", from},
                               {"album-id", albumId},
                               {"played-seconds", std::to_string(static_cast<long long>(playedSeconds))},
                               {"total-seconds", std::to_string(static_cast<long long>(totalSeconds))}});
}

// ---------------------------------------------------------------- albums

std::vector<Album> Client::albums(const std::vector<std::string>& ids) {
    if (ids.empty()) return {};
    return parseAlbums(post("/albums", {{"album-ids", joinIds(ids)}}));
}

std::optional<Album> Client::albumWithTracks(const std::string& id) {
    Json j = get("/albums/" + urlEncode(id) + "/with-tracks");
    if (!j.is_object()) return std::nullopt;
    return Album::fromJson(j);
}

Json Client::albumSimilarEntities(const std::string& id) {
    return get("/albums/" + urlEncode(id) + "/similar-entities");
}

// --------------------------------------------------------------- artists

std::vector<Artist> Client::artists(const std::vector<std::string>& ids) {
    if (ids.empty()) return {};
    return parseArtists(post("/artists", {{"artist-ids", joinIds(ids)}}));
}

Json Client::artistBriefInfo(const std::string& id) { return get("/artists/" + urlEncode(id) + "/brief-info"); }

Json Client::artistTracks(const std::string& id, int page, int pageSize) {
    return get("/artists/" + urlEncode(id) + "/tracks",
               {{"page", std::to_string(page)}, {"page-size", std::to_string(pageSize)}});
}

Json Client::artistAlbums(const std::string& id, const std::string& sortBy, int page, int pageSize) {
    return get("/artists/" + urlEncode(id) + "/direct-albums",
               {{"sort-by", sortBy}, {"page", std::to_string(page)}, {"page-size", std::to_string(pageSize)}});
}

Json Client::artistSimilar(const std::string& id) { return get("/artists/" + urlEncode(id) + "/similar"); }
Json Client::artistAbout(const std::string& id) { return get("/artists/" + urlEncode(id) + "/about-artist"); }
Json Client::artistDirectAlbums(const std::string& id, const std::string& sortBy, int page, int pageSize) {
    return get("/artists/" + urlEncode(id) + "/direct-albums",
               {{"sort-by", sortBy}, {"page", std::to_string(page)}, {"page-size", std::to_string(pageSize)}});
}
Json Client::artistSafeDirectAlbums(const std::string& id, const std::string& sortBy, const std::string& sortOrder,
                                    int limit) {
    return get("/artists/" + urlEncode(id) + "/safe-direct-albums",
               {{"sort-by", sortBy}, {"sort-order", sortOrder}, {"limit", std::to_string(limit)}});
}

// ------------------------------------------------------------- playlists

std::vector<Playlist> Client::userPlaylists(long long uid, int page, int pageSize) {
    (void)page;
    (void)pageSize;
    long long id = uid != 0 ? uid : uid_;
    if (id == 0) throw ApiError(0, "user id is unknown; call init() first");
    // The bare /playlists endpoint requires an explicit `kinds` list and
    // returns 400 otherwise. /playlists/list returns all of the user's
    // playlists, which is what callers actually want here.
    Json j = get("/users/" + std::to_string(id) + "/playlists/list");
    return parsePlaylists(j);
}

std::optional<Playlist> Client::playlist(long long uid, long long kind) {
    Json j = get("/users/" + std::to_string(uid) + "/playlists/" + std::to_string(kind));
    if (!j.is_object()) return std::nullopt;
    return Playlist::fromJson(j);
}

std::optional<Playlist> Client::playlistByUuid(const std::string& uuid) {
    Json j = get("/playlist/" + urlEncode(uuid));
    if (!j.is_object()) return std::nullopt;
    return Playlist::fromJson(j);
}

Playlist Client::createPlaylist(const std::string& title, const std::string& visibility, long long uid) {
    long long id = uid != 0 ? uid : uid_;
    Json j = post("/users/" + std::to_string(id) + "/playlists/create",
                  {{"title", title}, {"visibility", visibility}});
    return Playlist::fromJson(j);
}

bool Client::deletePlaylist(long long kind, long long uid) {
    long long id = uid != 0 ? uid : uid_;
    Json j = post("/users/" + std::to_string(id) + "/playlists/" + std::to_string(kind) + "/delete");
    return j.is_string() && j.get<std::string>() == "ok";
}

Playlist Client::renamePlaylist(long long kind, const std::string& name, long long uid) {
    long long id = uid != 0 ? uid : uid_;
    Json j = post("/users/" + std::to_string(id) + "/playlists/" + std::to_string(kind) + "/name", {{"value", name}});
    return Playlist::fromJson(j);
}

Playlist Client::setPlaylistVisibility(long long kind, const std::string& visibility, long long uid) {
    long long id = uid != 0 ? uid : uid_;
    Json j = post("/users/" + std::to_string(id) + "/playlists/" + std::to_string(kind) + "/visibility",
                  {{"value", visibility}});
    return Playlist::fromJson(j);
}

Playlist Client::insertTrackToPlaylist(long long kind, const std::string& trackId, int position, long long uid,
                                       const std::string& albumId) {
    long long id = uid != 0 ? uid : uid_;
    Json revision = {{"diff", Json::array()}};
    Json item = {{"op", "insert"}, {"at", position}, {"track", {{"id", trackId}}}};
    if (!albumId.empty()) item["track"]["album_id"] = albumId;
    Json body = {{"kind", kind}, {"revision", 1}, {"diff", Json::array({item})}};
    Json j = postJson("/users/" + std::to_string(id) + "/playlists/" + std::to_string(kind) + "/change", body);
    return Playlist::fromJson(j);
}

Playlist Client::deleteTrackFromPlaylist(long long kind, const std::string& trackId, int position, long long uid,
                                         const std::string& albumId) {
    long long id = uid != 0 ? uid : uid_;
    Json track = {{"id", trackId}};
    if (!albumId.empty()) track["album_id"] = albumId;
    Json item = {{"op", "delete"}, {"at", position}, {"track", track}};
    Json body = {{"kind", kind}, {"revision", 1}, {"diff", Json::array({item})}};
    Json j = postJson("/users/" + std::to_string(id) + "/playlists/" + std::to_string(kind) + "/change", body);
    return Playlist::fromJson(j);
}

Json Client::playlistRecommendations(long long kind, long long uid) {
    long long id = uid != 0 ? uid : uid_;
    return get("/users/" + std::to_string(id) + "/playlists/" + std::to_string(kind) + "/recommendations");
}

// ----------------------------------------------------------------- likes

namespace {
std::string likePath(const char* type, bool add) {
    return std::string("/likes/") + type + "s/" + (add ? "add-multiple" : "remove");
}
} // namespace

bool Client::likeTrack(const std::string& id, bool like, long long uid) {
    long long u = uid != 0 ? uid : uid_;
    Json j = post("/users/" + std::to_string(u) + likePath("track", like), {{"track-ids", id}});
    return j.is_object() || (j.is_string() && j.get<std::string>() == "ok");
}
bool Client::likeAlbum(const std::string& id, bool like, long long uid) {
    long long u = uid != 0 ? uid : uid_;
    Json j = post("/users/" + std::to_string(u) + likePath("album", like), {{"album-ids", id}});
    return j.is_object() || (j.is_string() && j.get<std::string>() == "ok");
}
bool Client::likeArtist(const std::string& id, bool like, long long uid) {
    long long u = uid != 0 ? uid : uid_;
    Json j = post("/users/" + std::to_string(u) + likePath("artist", like), {{"artist-ids", id}});
    return j.is_object() || (j.is_string() && j.get<std::string>() == "ok");
}
bool Client::likePlaylist(const std::string& id, bool like, long long uid) {
    long long u = uid != 0 ? uid : uid_;
    Json j = post("/users/" + std::to_string(u) + likePath("playlist", like), {{"playlist-ids", id}});
    return j.is_object() || (j.is_string() && j.get<std::string>() == "ok");
}
bool Client::likeClip(const std::string& id, bool like, long long uid) {
    long long u = uid != 0 ? uid : uid_;
    Json j = like ? post("/users/" + std::to_string(u) + "/likes/clips/add", {{"clip-id", id}})
                  : post("/users/" + std::to_string(u) + "/likes/clips/" + urlEncode(id) + "/remove");
    return j.is_object() || (j.is_string() && j.get<std::string>() == "ok");
}

std::vector<Track> Client::likedTracks(long long uid, int page, int pageSize) {
    long long u = uid != 0 ? uid : uid_;
    Json j = get("/users/" + std::to_string(u) + "/likes/tracks",
                 {{"page", std::to_string(page)}, {"page-size", std::to_string(pageSize)}});
    const Json* library = nullptr;
    if (j.is_object()) {
        auto it = j.find("library");
        if (it != j.end()) library = &*it;
    }
    const Json& tracksArray = (library && library->is_object()) ? jutil::arr(*library, "tracks") : jutil::arr(j, "tracks");
    std::vector<std::string> ids;
    for (const auto& item : tracksArray) {
        if (!item.is_object()) continue;
        std::string id = jutil::idString(item.contains("id") ? item["id"] : Json());
        std::string albumId;
        if (item.contains("albumId")) albumId = jutil::idString(item["albumId"]);
        else if (item.contains("album_id")) albumId = jutil::idString(item["album_id"]);
        if (!id.empty()) ids.push_back(albumId.empty() ? id : id + ":" + albumId);
    }
    return tracks(ids, false);
}

std::vector<Album> Client::likedAlbums(long long uid) {
    long long u = uid != 0 ? uid : uid_;
    Json j = get("/users/" + std::to_string(u) + "/likes/albums", {{"rich", "true"}});
    std::vector<Album> out;
    for (const auto& item : j) {
        if (item.is_object()) {
            if (item.contains("album") && item["album"].is_object()) out.push_back(Album::fromJson(item["album"]));
            else out.push_back(Album::fromJson(item));
        }
    }
    return out;
}

std::vector<Artist> Client::likedArtists(long long uid) {
    long long u = uid != 0 ? uid : uid_;
    Json j = get("/users/" + std::to_string(u) + "/likes/artists");
    std::vector<Artist> out;
    for (const auto& item : j) {
        if (item.is_object()) {
            if (item.contains("artist") && item["artist"].is_object()) out.push_back(Artist::fromJson(item["artist"]));
            else out.push_back(Artist::fromJson(item));
        }
    }
    return out;
}

std::vector<Playlist> Client::likedPlaylists(long long uid) {
    long long u = uid != 0 ? uid : uid_;
    Json j = get("/users/" + std::to_string(u) + "/likes/playlists");
    std::vector<Playlist> out;
    for (const auto& item : j) {
        if (item.is_object()) {
            if (item.contains("playlist") && item["playlist"].is_object())
                out.push_back(Playlist::fromJson(item["playlist"]));
        }
    }
    return out;
}

Json Client::likedClips(long long uid) {
    long long u = uid != 0 ? uid : uid_;
    return get("/users/" + std::to_string(u) + "/likes/clips");
}

bool Client::dislikeTrack(const std::string& id, bool remove, long long uid) {
    long long u = uid != 0 ? uid : uid_;
    Json j = post("/users/" + std::to_string(u) + "/dislikes/tracks/" + (remove ? "remove" : "add-multiple"),
                  {{"track-ids", id}});
    return j.is_object() || (j.is_string() && j.get<std::string>() == "ok");
}

// -------------------------------------------------------- search/landing

SearchResults Client::search(const std::string& text, const std::string& type, int page, bool nocorrect) {
    Json j = get("/search", {{"text", text},
                             {"nocorrect", nocorrect ? "true" : "false"},
                             {"type", type},
                             {"page", std::to_string(page)},
                             {"playlist-in-best", "true"}});
    SearchResults r;
    r.raw = j;
    r.text = jutil::str(j, "text", text);
    r.misspell = jutil::str(j, "misspell_result");
    auto parseGroup = [&](const char* key, auto parseFn) {
        auto it = j.find(key);
        if (it != j.end() && it->is_object()) return parseFn(jutil::arr(*it, "results"));
        return decltype(parseFn(Json::array())){};
    };
    r.tracks = parseGroup("tracks", [](const Json& a) { return parseTracks(a); });
    r.albums = parseGroup("albums", [](const Json& a) { return parseAlbums(a); });
    r.artists = parseGroup("artists", [](const Json& a) { return parseArtists(a); });
    r.playlists = parseGroup("playlists", [](const Json& a) { return parsePlaylists(a); });
    return r;
}

Json Client::suggestions(const std::string& part) { return get("/search/suggest", {{"part", part}}); }
Json Client::feed() { return get("/feed"); }
Json Client::landing(const std::string& blocks) {
    return get("/landing3", {{"blocks", blocks}, {"eitherUserId", "10254713668400548221"}});
}
Json Client::chart(const std::string& option) {
    return get(option.empty() ? "/landing3/chart" : "/landing3/chart/" + option);
}
Json Client::newReleases() { return get("/landing3/new-releases"); }
Json Client::newPlaylists() { return get("/landing3/new-playlists"); }
Json Client::genres() { return get("/genres"); }

// ------------------------------------------------------------ rotor/wave

RotorSession Client::rotorSessionNew(const std::string& seeds, const std::vector<std::string>& queue,
                                     bool includeWaveModel) {
    Json body = {{"seeds", Json::array({seeds})}, {"includeWaveModel", includeWaveModel}, {"queue", queue}};
    Json j = postJson("/rotor/session/new", body);
    RotorSession session;
    session.raw = j;
    session.radioSessionId = jutil::str(j, "radio_session_id");
    session.batchId = jutil::str(j, "batch_id");
    session.terminated = jutil::boolean(j, "terminated", false);
    for (const auto& item : jutil::arr(j, "sequence")) {
        if (item.is_object() && item.contains("track") && item["track"].is_object())
            session.tracks.push_back(Track::fromJson(item["track"]));
    }
    return session;
}

RotorSession Client::rotorSessionTracks(const std::string& sessionId, const std::vector<std::string>& queue) {
    Json body = {{"queue", queue}};
    Json j = postJson("/rotor/session/" + urlEncode(sessionId) + "/tracks", body);
    RotorSession session;
    session.raw = j;
    session.batchId = jutil::str(j, "batch_id");
    session.terminated = jutil::boolean(j, "terminated", false);
    for (const auto& item : jutil::arr(j, "sequence")) {
        if (item.is_object() && item.contains("track") && item["track"].is_object())
            session.tracks.push_back(Track::fromJson(item["track"]));
    }
    return session;
}

bool Client::rotorSessionFeedback(const std::string& sessionId, const std::string& event,
                                  const std::string& batchId, const std::string& trackId,
                                  double totalPlayedSeconds, double positionSeconds, const std::string& from) {
    Json ev = {{"type", event}, {"timestamp", isoNow()}};
    if (!trackId.empty()) ev["trackId"] = trackId;
    if (totalPlayedSeconds >= 0) ev["totalPlayedSeconds"] = totalPlayedSeconds;
    Json body = {{"event", ev}};
    if (!batchId.empty()) body["batchId"] = batchId;
    if (!from.empty()) body["from"] = from;
    Json j = postJson("/rotor/session/" + urlEncode(sessionId) + "/feedback", body);
    return j.is_object();
}

Json Client::rotorWaveLast() { return get("/rotor/wave/last"); }
Json Client::rotorWaveLastReset() { return post("/rotor/wave/last/reset"); }
Json Client::rotorWaveSettings(const std::string& seeds) {
    Params p;
    if (!seeds.empty()) p.emplace_back("seeds", seeds);
    return get("/rotor/wave/settings", p);
}
Json Client::rotorStationsDashboard() { return get("/rotor/stations/dashboard"); }
Json Client::rotorStationsList() { return get("/rotor/stations/list"); }
Json Client::rotorStationTracks(const std::string& station, const std::string& queue) {
    Params p;
    if (!queue.empty()) p.emplace_back("queue", queue);
    return get("/rotor/station/" + urlEncode(station) + "/tracks", p);
}
Json Client::rotorSessionClone(const std::string& sessionId, const Json& body) {
    return postJson("/rotor/session/" + urlEncode(sessionId) + "/clone", body);
}
Json Client::rotorSessionFeedbacks(const std::string& sessionId, const Json& feedbacks) {
    return postJson("/rotor/session/" + urlEncode(sessionId) + "/feedbacks",
                    Json{{"feedbacks", feedbacks}});
}
Json Client::rotorSessionsFeedbacks(const Json& sessions) {
    return postJson("/rotor/sessions/feedbacks", Json{{"sessions", sessions}});
}
Json Client::rotorCombinedSessionNew(const Json& body) {
    return postJson("/rotor/combined/session/new", body);
}
Json Client::rotorCombinedSessionNext(const std::string& sessionId, const Json& body) {
    return postJson("/rotor/combined/session/" + urlEncode(sessionId) + "/next", body);
}
Json Client::rotorCombinedSessionLanding(const Json& body) {
    return postJson("/rotor/combined/session/landing", body);
}

// ------------------------------------------------------------------ misc

Json Client::musicHistory(int fullModelsCount) {
    return get("/music-history", {{"fullModelsCount", std::to_string(fullModelsCount)}});
}
Json Client::pins() { return get("/pins"); }
Json Client::queues() { return get("/queues"); }

// ------------------------------------------------- extended API surface

namespace {
long long uidOrDefault(long long uid, long long fallback) { return uid != 0 ? uid : fallback; }
std::string userPath(long long id) { return "/users/" + std::to_string(id); }
} // namespace

Json Client::musicHistoryItems(const Json& items) {
    return postJson("/music-history/items", {{"items", items}});
}
Json Client::feedWizardIsPassed() { return get("/feed/wizard/is-passed"); }
Json Client::podcasts() { return get("/landing3/podcasts"); }
Json Client::tags(const std::string& tagId) {
    return get("/tags/" + urlEncode(tagId) + "/playlist-ids");
}
Json Client::clips(const std::vector<std::string>& ids) {
    return get("/clips", {{"clipIds", joinIds(ids)}});
}
Json Client::clipsWillLike(int page, int pageSize) {
    return get("/clips/will/like",
               {{"page", std::to_string(page)}, {"pageSize", std::to_string(pageSize)}});
}

Json Client::albumTrailer(const std::string& id) {
    return get("/albums/" + urlEncode(id) + "/trailer");
}
Json Client::albumDisclaimer(const std::string& id) {
    return get("/albums/" + urlEncode(id) + "/disclaimer");
}

Json Client::artistLinks(const std::string& id) {
    return get("/artists/" + urlEncode(id) + "/artist-links");
}
Json Client::artistAlsoAlbums(const std::string& id, const std::string& sortBy, int page, int pageSize) {
    return get("/artists/" + urlEncode(id) + "/also-albums",
               {{"sort-by", sortBy}, {"page", std::to_string(page)}, {"page-size", std::to_string(pageSize)}});
}
Json Client::artistDiscography(const std::string& id, const std::string& sortBy, int page, int pageSize) {
    return get("/artists/" + urlEncode(id) + "/discography-albums",
               {{"sort-by", sortBy}, {"page", std::to_string(page)}, {"page-size", std::to_string(pageSize)}});
}
Json Client::artistTrackIds(const std::string& id, int page, int pageSize) {
    return get("/artists/" + urlEncode(id) + "/track-ids",
               {{"page", std::to_string(page)}, {"page-size", std::to_string(pageSize)}});
}
Json Client::artistInfo(const std::string& id) { return get("/artists/" + urlEncode(id) + "/info"); }
Json Client::artistSkeleton(const std::string& id, const std::string& skeletonId) {
    return get("/artists/" + urlEncode(id) + "/skeletons/" + urlEncode(skeletonId));
}
Json Client::artistClips(const std::string& id) {
    return get("/artists/" + urlEncode(id) + "/blocks/artist-clips");
}
Json Client::artistDonation(const std::string& id) {
    return get("/artists/" + urlEncode(id) + "/blocks/artist-donation");
}
Json Client::artistTrailer(const std::string& id) { return get("/artists/" + urlEncode(id) + "/trailer"); }
Json Client::artistConcerts(const std::string& id) {
    return get("/artists/" + urlEncode(id) + "/concerts");
}
Json Client::artistDisclaimer(const std::string& id) {
    return get("/artists/" + urlEncode(id) + "/disclaimer");
}

Json Client::trackCredits(const std::string& id) { return get("/tracks/" + urlEncode(id) + "/credits"); }
Json Client::trackDisclaimer(const std::string& id) { return get("/tracks/" + urlEncode(id) + "/disclaimer"); }
Json Client::trackTrailer(const std::string& id) { return get("/tracks/" + urlEncode(id) + "/trailer"); }
Json Client::clipCredits(const std::string& id) { return get("/clips/" + urlEncode(id) + "/credits"); }
Json Client::clipDisclaimer(const std::string& id) { return get("/clips/" + urlEncode(id) + "/disclaimer"); }

Json Client::concertsFeed() { return get("/concerts/feed"); }
Json Client::concertsLocations() { return get("/concerts/locations"); }
Json Client::concertsTabConfig() { return get("/concerts/tab-config"); }
Json Client::concertInfo(const std::string& id) { return get("/concerts/" + urlEncode(id) + "/info"); }
Json Client::concertSkeleton(const std::string& id, const std::string& skeletonId) {
    return get("/concerts/" + urlEncode(id) + "/skeletons/" + urlEncode(skeletonId));
}

Json Client::metatags() { return get("/landing3/metatags"); }
Json Client::metatag(const std::string& id) { return get("/metatags/" + urlEncode(id)); }
Json Client::metatagAlbums(const std::string& id, int page, int pageSize) {
    return get("/metatags/" + urlEncode(id) + "/albums",
               {{"offset", std::to_string(page * pageSize)}, {"limit", std::to_string(pageSize)}});
}
Json Client::metatagArtists(const std::string& id, int page, int pageSize) {
    return get("/metatags/" + urlEncode(id) + "/artists",
               {{"offset", std::to_string(page * pageSize)}, {"limit", std::to_string(pageSize)}});
}
Json Client::metatagPlaylists(const std::string& id, int page, int pageSize) {
    return get("/metatags/" + urlEncode(id) + "/playlists",
               {{"offset", std::to_string(page * pageSize)}, {"limit", std::to_string(pageSize)}});
}

Json Client::label(const std::string& id) { return get("/labels/" + urlEncode(id)); }
Json Client::labelAlbums(const std::string& id, int page, int pageSize) {
    return get("/labels/" + urlEncode(id) + "/albums",
               {{"page", std::to_string(page)}, {"page-size", std::to_string(pageSize)}});
}
Json Client::labelArtists(const std::string& id, int page, int pageSize) {
    return get("/labels/" + urlEncode(id) + "/artists",
               {{"page", std::to_string(page)}, {"page-size", std::to_string(pageSize)}});
}
Json Client::credits(const std::string& entityType, const std::string& id) {
    return get("/" + urlEncode(entityType) + "/" + urlEncode(id) + "/credits");
}

Json Client::pinAlbum(const std::string& id) { return putJson("/pin/album", {{"id", id}}); }
Json Client::unpinAlbum(const std::string& id) { return deleteJson("/pin/album", {{"id", id}}); }
Json Client::pinArtist(const std::string& id) { return putJson("/pin/artist", {{"id", id}}); }
Json Client::unpinArtist(const std::string& id) { return deleteJson("/pin/artist", {{"id", id}}); }
Json Client::pinPlaylist(long long uid, long long kind) {
    return putJson("/pin/playlist", {{"uid", uid}, {"kind", kind}});
}
Json Client::unpinPlaylist(long long uid, long long kind) {
    return deleteJson("/pin/playlist", {{"uid", uid}, {"kind", kind}});
}
Json Client::pinWave(const std::string& seeds) { return putJson("/pin/wave", {{"seeds", seeds}}); }
Json Client::unpinWave(const std::string& seeds) { return deleteJson("/pin/wave", {{"seeds", seeds}}); }

Json Client::queuesList(const std::string& device) {
    Params p;
    if (!device.empty()) p.emplace_back("device", device);
    return get("/queues", p);
}
Json Client::queue(const std::string& id) { return get("/queues/" + urlEncode(id)); }
Json Client::queueUpdatePosition(const std::string& id, int currentIndex, const std::string& device) {
    HttpHeaders h;
    if (!device.empty()) h["X-Yandex-Music-Device"] = device;
    return post("/queues/" + urlEncode(id) + "/update-position?currentIndex=" + std::to_string(currentIndex),
                {{"isInteractive", "false"}}, h);
}
Json Client::queueCreate(const Json& queue, const std::string& device) {
    HttpHeaders h;
    if (!device.empty()) h["X-Yandex-Music-Device"] = device;
    return postJson("/queues", queue, h);
}

Json Client::playlistsByIds(const std::vector<std::string>& ids) {
    return get("/playlists", {{"playlistIds", joinIds(ids)}});
}
Json Client::playlistsKinds(long long uid) {
    return get(userPath(uidOrDefault(uid, uid_)) + "/playlists/list/kinds");
}
Json Client::playlistSimilarEntities(const std::string& uuid) {
    return get("/playlist/" + urlEncode(uuid) + "/similar-entities");
}
Json Client::playlistDescription(long long kind, const std::string& description, long long uid) {
    return post(userPath(uidOrDefault(uid, uid_)) + "/playlists/" + std::to_string(kind) + "/description",
                {{"value", description}});
}
Json Client::playlistTrailer(long long kind, long long uid) {
    return get(userPath(uidOrDefault(uid, uid_)) + "/playlists/" + std::to_string(kind) + "/trailer");
}
Json Client::playlistsPersonal(const std::string& id) {
    return get("/playlists/personal/" + urlEncode(id));
}
Json Client::playlistsCollectiveJoin(long long uid, const std::string& token) {
    return post("/playlists/collective/join", {{"uid", std::to_string(uid)}, {"token", token}});
}

Json Client::presaves(long long uid, int page, int pageSize) {
    return get(userPath(uidOrDefault(uid, uid_)) + "/presaves",
               {{"includeReleased", "false"},
                {"includeUpcoming", "true"},
                {"page", std::to_string(page)},
                {"page-size", std::to_string(pageSize)}});
}
Json Client::presaveAdd(const std::string& albumId, long long uid) {
    return post(userPath(uidOrDefault(uid, uid_)) + "/presaves/add", {{"albumId", albumId}});
}
Json Client::presaveRemove(const std::string& albumId, long long uid) {
    return post(userPath(uidOrDefault(uid, uid_)) + "/presaves/remove", {{"albumId", albumId}});
}
Json Client::userSettings(long long uid) {
    return get(userPath(uidOrDefault(uid, uid_)) + "/settings");
}

bool Client::dislikeArtist(const std::string& id, bool remove, long long uid) {
    long long u = uidOrDefault(uid, uid_);
    Json j = post(userPath(u) + "/dislikes/artists/" + (remove ? "remove" : "add-multiple"), {{"artist-ids", id}});
    return j.is_object() || (j.is_string() && j.get<std::string>() == "ok");
}

Json Client::rotorAccountStatus() { return get("/rotor/account/status"); }
Json Client::rotorStationFeedback(const std::string& station, const Json& event, const std::string& batchId) {
    Json body = {{"event", event}};
    if (!batchId.empty()) body["batchId"] = batchId;
    return postJson("/rotor/station/" + urlEncode(station) + "/feedback", body);
}
Json Client::rotorStationInfo(const std::string& station) {
    return get("/rotor/station/" + urlEncode(station) + "/info");
}
Json Client::rotorStationStream(const std::string& station) {
    return get("/rotor/station/" + urlEncode(station) + "/stream");
}
Json Client::rotorStationStreamFeedback(const std::string& station, const Json& event,
                                        const std::string& batchId) {
    Json body = event.is_object() ? event : Json::object();
    if (!body.contains("event")) body["event"] = event;
    if (!batchId.empty()) body["batchId"] = batchId;
    return postJson("/rotor/station/" + urlEncode(station) + "/feedback", body);
}
Json Client::rotorStationSettings(const std::string& station, const std::string& type, const std::string& seed,
                                  const Json& settings) {
    Json body = settings.is_object() ? settings : Json::object();
    if (!type.empty()) body["type"] = type;
    if (!seed.empty()) body["seed"] = seed;
    return postJson("/rotor/station/" + urlEncode(station) + "/settings3", body);
}

} // namespace yam
