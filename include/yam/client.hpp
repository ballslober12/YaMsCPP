#pragma once

#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "yam/http.hpp"
#include "yam/models.hpp"

namespace yam {

class ApiError : public std::runtime_error {
public:
    ApiError(int status, const std::string& message) : std::runtime_error(message), status_(status) {}
    int status() const { return status_; }

private:
    int status_ = 0;
};

using Params = std::vector<std::pair<std::string, std::string>>;

std::string urlEncode(const std::string& value);
std::string joinIds(const std::vector<std::string>& ids);

// C++ port of the public Yandex Music API (https://github.com/MarshalX/yandex-music-api).
// The client is synchronous; call it from worker threads in UI applications.
class Client {
public:
    explicit Client(std::string token = {}, std::string baseUrl = "https://api.music.yandex.net",
                    std::string language = "en");

    // ---- low level -------------------------------------------------------
    Json get(const std::string& path, const Params& params = {}, const HttpHeaders& headers = {});
    Json post(const std::string& path, const Params& params = {}, const HttpHeaders& headers = {});
    Json postJson(const std::string& path, const Json& body, const HttpHeaders& headers = {});
    Json putJson(const std::string& path, const Json& body, const HttpHeaders& headers = {});
    Json deleteJson(const std::string& path, const Json& body = Json::object(), const HttpHeaders& headers = {});
    HttpResponse getRaw(const std::string& url, const HttpHeaders& headers = {});
    HttpResponse postRaw(const std::string& url, const std::string& body,
                         const std::string& contentType = "application/x-www-form-urlencoded",
                         const HttpHeaders& headers = {});
    bool downloadFile(const std::string& url, const std::string& path, std::string* error = nullptr,
                      const HttpHeaders& headers = {});

    // ---- auth ------------------------------------------------------------
    DeviceCode requestDeviceCode(const std::string& deviceId = {}, const std::string& deviceName = {},
                                 const std::string& clientId = {});
    // Returns nullopt while the user has not confirmed (authorization_pending).
    std::optional<OAuthToken> pollDeviceToken(const std::string& deviceCode, const std::string& clientId = {},
                                              const std::string& clientSecret = {});
    OAuthToken deviceAuth(const std::function<void(const DeviceCode&)>& onCode,
                          const std::function<bool()>& shouldCancel = {}, double pollInterval = 0,
                          double timeout = 0, const std::string& deviceName = {});
    OAuthToken signInWithPassword(const std::string& username, const std::string& password);

    void setToken(const std::string& token);
    const std::string& token() const { return token_; }
    void setLanguage(const std::string& lang);
    void setUid(long long uid) { uid_ = uid; }
    long long uid() const { return uid_; }
    void setBaseUrl(const std::string& url) { baseUrl_ = url; }
    const std::string& baseUrl() const { return baseUrl_; }

    // Non-Plus / ad-free playback: request streams with the web player's
    // anti-ad parameters and skip ad-insertion endpoints. Always active when
    // the account has no Plus permission, even if the toggle is off.
    void setNonPlusMode(bool enabled) { nonPlusMode_ = enabled; }
    bool nonPlusMode() const { return nonPlusMode_; }
    bool hasPlus() const { return hasPlus_; }
    bool effectiveNonPlus() const { return nonPlusMode_ || !hasPlus_; }

    // ---- account ---------------------------------------------------------
    Status init();
    Status accountStatus();
    Json accountSettings();
    Json accountSettingsSet(const Json& values);
    Json settings();
    Json permissionAlerts();
    Json accountExperiments();
    Json accountExperimentsDetails();
    Json consumePromoCode(const std::string& code);

    // ---- tracks ----------------------------------------------------------
    std::vector<Track> tracks(const std::vector<std::string>& ids, bool withPositions = true);
    std::optional<Track> track(const std::string& id);
    std::vector<DownloadInfo> downloadInfos(const std::string& trackId);
    std::string resolveDownloadUrl(const std::string& trackId, const std::string& quality = "hq",
                                   std::string* error = nullptr);
    std::string fileInfoUrl(const std::string& trackId, const std::string& quality = "lossless",
                            const std::vector<std::string>& codecs = {"flac", "flac-mp4", "aac-mp4", "he-aac-mp4",
                                                                      "aac", "he-aac", "mp3"},
                            const std::string& transport = "raw");
    bool downloadTrack(const std::string& trackId, const std::string& path, const std::string& quality = "hq",
                       std::string* error = nullptr);
    Lyrics lyrics(const std::string& trackId, const std::string& format = "TEXT");
    Json trackSupplement(const std::string& trackId);
    Json similarTracks(const std::string& trackId);
    Json trackFullInfo(const std::string& trackId);
    bool playAudio(const std::string& trackId, const std::string& from, const std::string& albumId,
                   const std::string& playlistId = {}, bool fromCache = false);
    Json afterTrack(const std::string& trackId, const std::string& from, const std::string& albumId,
                    double playedSeconds, double totalSeconds);

    // ---- albums ----------------------------------------------------------
    std::vector<Album> albums(const std::vector<std::string>& ids);
    std::optional<Album> albumWithTracks(const std::string& id);
    Json albumSimilarEntities(const std::string& id);

    // ---- artists ---------------------------------------------------------
    std::vector<Artist> artists(const std::vector<std::string>& ids);
    Json artistBriefInfo(const std::string& id);
    Json artistTracks(const std::string& id, int page = 0, int pageSize = 50);
    Json artistAlbums(const std::string& id, const std::string& sortBy = "year", int page = 0, int pageSize = 50);
    Json artistSimilar(const std::string& id);
    Json artistAbout(const std::string& id);
    Json artistDirectAlbums(const std::string& id, const std::string& sortBy = "year", int page = 0,
                            int pageSize = 50);
    Json artistSafeDirectAlbums(const std::string& id, const std::string& sortBy = "year",
                                const std::string& sortOrder = "desc", int limit = 20);

    // ---- playlists -------------------------------------------------------
    std::vector<Playlist> userPlaylists(long long uid = 0, int page = 0, int pageSize = 100);
    std::optional<Playlist> playlist(long long uid, long long kind);
    std::optional<Playlist> playlistByUuid(const std::string& uuid);
    Playlist createPlaylist(const std::string& title, const std::string& visibility = "private", long long uid = 0);
    bool deletePlaylist(long long kind, long long uid = 0);
    Playlist renamePlaylist(long long kind, const std::string& name, long long uid = 0);
    Playlist setPlaylistVisibility(long long kind, const std::string& visibility, long long uid = 0);
    Playlist insertTrackToPlaylist(long long kind, const std::string& trackId, int position = 0, long long uid = 0,
                                   const std::string& albumId = {});
    Playlist deleteTrackFromPlaylist(long long kind, const std::string& trackId, int position = 0, long long uid = 0,
                                     const std::string& albumId = {});
    Json playlistRecommendations(long long kind, long long uid = 0);

    // ---- likes -----------------------------------------------------------
    bool likeTrack(const std::string& id, bool like = true, long long uid = 0);
    bool likeAlbum(const std::string& id, bool like = true, long long uid = 0);
    bool likeArtist(const std::string& id, bool like = true, long long uid = 0);
    bool likePlaylist(const std::string& id, bool like = true, long long uid = 0);
    bool likeClip(const std::string& id, bool like = true, long long uid = 0);
    std::vector<Track> likedTracks(long long uid = 0, int page = 0, int pageSize = 1000);
    std::vector<Album> likedAlbums(long long uid = 0);
    std::vector<Artist> likedArtists(long long uid = 0);
    std::vector<Playlist> likedPlaylists(long long uid = 0);
    Json likedClips(long long uid = 0);
    bool dislikeTrack(const std::string& id, bool remove = false, long long uid = 0);

    // ---- search / landing ------------------------------------------------
    SearchResults search(const std::string& text, const std::string& type = "all", int page = 0,
                         bool nocorrect = false);
    Json suggestions(const std::string& part);
    Json searchSuggest(const std::string& part) { return suggestions(part); }
    Json feed();
    Json landing(const std::string& blocks);
    Json chart(const std::string& option = {});
    Json newReleases();
    Json newPlaylists();
    Json genres();

    // ---- rotor / radio / wave -------------------------------------------
    RotorSession rotorSessionNew(const std::string& seeds, const std::vector<std::string>& queue = {},
                                 bool includeWaveModel = true);
    RotorSession rotorSessionTracks(const std::string& sessionId, const std::vector<std::string>& queue = {});
    bool rotorSessionFeedback(const std::string& sessionId, const std::string& event,
                              const std::string& batchId = {}, const std::string& trackId = {},
                              double totalPlayedSeconds = -1, double positionSeconds = -1,
                              const std::string& from = {});
    Json rotorWaveLast();
    Json rotorWaveLastReset();
    Json rotorWaveSettings(const std::string& seeds = {});
    Json rotorStationsDashboard();
    Json rotorStationsList();
    Json rotorStationTracks(const std::string& station, const std::string& queue = {});
    Json rotorSessionClone(const std::string& sessionId, const Json& body = Json::object());
    Json rotorSessionFeedbacks(const std::string& sessionId, const Json& feedbacks);
    Json rotorSessionsFeedbacks(const Json& sessions);
    Json rotorCombinedSessionNew(const Json& body = Json::object());
    Json rotorCombinedSessionNext(const std::string& sessionId, const Json& body = Json::object());
    Json rotorCombinedSessionLanding(const Json& body = Json::object());

    // ---- misc ------------------------------------------------------------
    Json musicHistory(int fullModelsCount = 0);
    Json pins();
    Json musicHistoryItems(const Json& items);
    Json feedWizardIsPassed();
    Json podcasts();
    Json tags(const std::string& tagId);
    Json clips(const std::vector<std::string>& ids);
    Json clipsWillLike(int page = 0, int pageSize = 50);

    Json albumTrailer(const std::string& id);
    Json albumDisclaimer(const std::string& id);

    Json artistLinks(const std::string& id);
    Json artistAlsoAlbums(const std::string& id, const std::string& sortBy = "year", int page = 0, int pageSize = 50);
    Json artistDiscography(const std::string& id, const std::string& sortBy = "year", int page = 0,
                           int pageSize = 50);
    Json artistTrackIds(const std::string& id, int page = 0, int pageSize = 50);
    Json artistInfo(const std::string& id);
    Json artistSkeleton(const std::string& id, const std::string& skeletonId = "web-artist-default");
    Json artistClips(const std::string& id);
    Json artistDonation(const std::string& id);
    Json artistTrailer(const std::string& id);
    Json artistConcerts(const std::string& id);
    Json artistDisclaimer(const std::string& id);

    Json trackCredits(const std::string& id);
    Json trackDisclaimer(const std::string& id);
    Json trackTrailer(const std::string& id);
    Json clipCredits(const std::string& id);
    Json clipDisclaimer(const std::string& id);

    Json concertsFeed();
    Json concertsLocations();
    Json concertsTabConfig();
    Json concertInfo(const std::string& id);
    Json concertSkeleton(const std::string& id, const std::string& skeletonId);

    Json metatags();
    Json metatag(const std::string& id);
    Json metatagAlbums(const std::string& id, int page = 0, int pageSize = 50);
    Json metatagArtists(const std::string& id, int page = 0, int pageSize = 50);
    Json metatagPlaylists(const std::string& id, int page = 0, int pageSize = 50);

    Json label(const std::string& id);
    Json labelAlbums(const std::string& id, int page = 0, int pageSize = 50);
    Json labelArtists(const std::string& id, int page = 0, int pageSize = 50);
    Json credits(const std::string& entityType, const std::string& id);

    Json pinAlbum(const std::string& id);
    Json unpinAlbum(const std::string& id);
    Json pinArtist(const std::string& id);
    Json unpinArtist(const std::string& id);
    Json pinPlaylist(long long uid, long long kind);
    Json unpinPlaylist(long long uid, long long kind);
    Json pinWave(const std::string& seeds);
    Json unpinWave(const std::string& seeds);

    Json queuesList(const std::string& device = {});
    Json queue(const std::string& id);
    Json queueUpdatePosition(const std::string& id, int currentIndex, const std::string& device = {});
    Json queueCreate(const Json& queue, const std::string& device = {});

    Json playlistsByIds(const std::vector<std::string>& ids);
    Json playlistsKinds(long long uid = 0);
    Json playlistSimilarEntities(const std::string& uuid);
    Json playlistDescription(long long kind, const std::string& description, long long uid = 0);
    Json playlistTrailer(long long kind, long long uid = 0);
    Json playlistsPersonal(const std::string& id);
    Json playlistsCollectiveJoin(long long uid, const std::string& token);

    Json presaves(long long uid = 0, int page = 0, int pageSize = 50);
    Json presaveAdd(const std::string& albumId, long long uid = 0);
    Json presaveRemove(const std::string& albumId, long long uid = 0);
    Json userSettings(long long uid = 0);

    bool dislikeArtist(const std::string& id, bool remove = false, long long uid = 0);

    Json rotorAccountStatus();
    Json rotorStationFeedback(const std::string& station, const Json& event, const std::string& batchId = {});
    Json rotorStationInfo(const std::string& station);
    Json rotorStationStream(const std::string& station);
    Json rotorStationStreamFeedback(const std::string& station, const Json& event,
                                    const std::string& batchId = {});
    Json rotorStationSettings(const std::string& station, const std::string& type = "user",
                               const std::string& seed = {}, const Json& settings = Json::object());
    Json queues();
    Json raw = {}; // unused placeholder for future extensions

private:
    Json parse(const HttpResponse& response) const;
    std::string apiUrl(const std::string& path) const;
    HttpHeaders commonHeaders() const;
    std::string directLinkFromXml(const std::string& xml) const;
    std::string signTrack(const std::string& trackId) const;
    std::string signFileInfo(const std::string& trackId, const std::string& quality,
                             const std::vector<std::string>& codecs, const std::string& transport) const;

    std::string token_;
    std::string baseUrl_;
    std::string language_;
    long long uid_ = 0;
    bool nonPlusMode_ = true;
    bool hasPlus_ = false;
    HttpClient http_;
    std::string oauthBase_ = "https://oauth.yandex.ru";
};

} // namespace yam
