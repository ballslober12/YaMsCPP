#pragma once

#include <SDL.h>

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "async.hpp"
#include "audio.hpp"
#include "config.hpp"
#include "discord_rpc.hpp"
#include "image_cache.hpp"
#include "yam/client.hpp"

struct ImFont;

namespace yam {

enum class View {
    Login,
    Search,
    Liked,
    Playlists,
    Downloads,
    PlaylistDetail,
    AlbumDetail,
    ArtistDetail,
    Wave,
    Settings,
};

class App {
public:
    App();
    ~App();

    bool init(std::string* error);
    void run();
    void requestQuit() { running_ = false; }

private:
    struct LoginState {
        int tab = 0; // 0 device, 1 password, 2 token
        char phone[128] = {};
        char password[128] = {};
        char token[2048] = {};
        DeviceCode device;
        bool codeRequested = false;
        bool polling = false;
        bool pollInFlight = false;
        bool requestInFlight = false;
        double nextPoll = 0;
        std::string error;
        std::string info;
    };

    struct Detail {
        enum Kind { None, Playlist, Album, Artist } kind = None;
        long long uid = 0;
        long long albumId = 0;
        long long artistId = 0;
        std::string uuid;
        std::string title;
        std::string subtitle;
        std::string coverUrl;
        std::vector<Track> tracks;
        std::vector<yam::Album> albums;
        bool loading = false;
        bool loaded = false;
        std::string error;
        unsigned long long seq = 0;
    };

    // --- setup ---------------------------------------------------------
    void setupStyle();
    void loadFonts();
    void handleEvent(const SDL_Event& event);
    void updateGamepad();
    void drawGamepadCursor();
    void frame();

    // --- login ---------------------------------------------------------
    void drawLogin();
    void beginDeviceLogin();
    void pollDeviceLogin();
    void completeLogin(const std::string& token);
    void validateSession();
    void logout();

    // --- views ---------------------------------------------------------
    void drawSidebar(float height);
    void drawTopBar(float width);
    void drawContent();
    void drawSearch();
    void drawLiked();
    void drawPlaylists();
    void drawDownloads();
    void drawDetail();
    void drawWave();
    void drawSettings();
    void drawPlayer(float height);
    void drawNowPlaying();
    void drawLyricsWindow();
    void drawQueuePanel();

    void drawTrackList(const std::vector<Track>& tracks, const std::string& idPrefix, bool showHeader = true,
                       bool downloadsView = false);
    void drawCardGrid(const std::vector<Album>& albums, const std::string& idPrefix);
    void drawPlaylistGrid(const std::vector<Playlist>& playlists, const std::string& idPrefix);

    // --- actions -------------------------------------------------------
    void doSearch();
    void openAlbum(long long albumId, const std::string& title = {});
    void openPlaylist(long long uid, long long kind);
    void openPlaylistUuid(const std::string& uuid);
    void openArtist(long long artistId);
    void loadLiked();
    void loadPlaylists();

    // --- playback ------------------------------------------------------
    bool ensureAudio();
    void playTracks(const std::vector<Track>& tracks, int index);
    void playIndex(int index);
    void playCurrent();
    void togglePlayPause();
    void nextTrack(bool automatic = false);
    void prevTrack();
    void startWave();
    void waveMore();
    void toggleLike(const Track& track);
    void markLiked(const std::string& id, bool liked);
    bool isLiked(const Track& track) const;
    void handleTrackFinished();
    std::string cachePathFor(const Track& track) const;

    // --- offline downloads ---------------------------------------------
    void loadOffline();
    void saveOffline();
    void downloadForOffline(const Track& track);
    void removeOffline(const Track& track);
    bool isOffline(const Track& track) const;
    std::string offlineIndexPath() const;

    // --- export liked to mp3 --------------------------------------------
    void startExportLiked();
    void setExportDestDir(const std::string& dir);
    void beginExport();
    void exportNextTrack();
    void finishExport();
    bool isExporting() const { return exportRunning_; }
    std::string safeFileName(const std::string& artist, const std::string& title) const;
    static std::string pickFolder();

    // --- lyrics ---------------------------------------------------------
    void openLyrics(const Track& track);

    // --- discord rich presence -----------------------------------------
    void updateDiscordPresence(bool force = false);
    std::string discordCoverUrl(const Track& track) const;

    void setToast(const std::string& text, bool error = false);
    void drawToast();
    void setupDemo();
    void saveScreenshot(const std::string& path);

    // --- state ---------------------------------------------------------
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_GameController* controller_ = nullptr;
    bool padActive_ = false;
    bool padClickPending_ = false;
    bool padClickReleasePending_ = false;
    float padCursorX_ = -1.0f;
    float padCursorY_ = -1.0f;
    unsigned long long lastPadInput_ = 0;
    bool running_ = true;
    bool initialized_ = false;
    bool selfTest_ = false;
    bool demo_ = false;
    double demoLyricsStart_ = 0.0;
    double demoLyricsAtMs_ = -1.0;
    int selfTestFrames_ = 0;
    int screenshotFrame_ = 45;
    std::string screenshotPath_;

    ImFont* fontSmall_ = nullptr;
    ImFont* fontRegular_ = nullptr;
    ImFont* fontBig_ = nullptr;
    ImFont* fontHuge_ = nullptr;

    Config config_;
    Client client_;
    AsyncRunner async_;
    std::unique_ptr<ImageCache> images_;
    AudioPlayer audio_;
    bool audioReady_ = false;
    std::string audioError_;
    DiscordRpc discordRpc_;

    View view_ = View::Login;
    LoginState login_;
    bool loggedIn_ = false;
    bool sessionValidating_ = false;
    int sessionRetries_ = 0;
    std::string userName_;

    char searchBuf_[256] = {};
    SearchResults search_;
    bool searching_ = false;
    bool searchDone_ = false;
    std::string searchError_;
    int searchTab_ = 0;
    unsigned long long searchSeq_ = 0;

    std::vector<Track> liked_;
    bool likedLoading_ = false;
    bool likedLoaded_ = false;
    std::set<std::string> likedIds_;

    std::vector<Playlist> playlists_;
    bool playlistsLoading_ = false;
    bool playlistsLoaded_ = false;

    // Offline downloads
    std::vector<Track> offline_;
    std::set<std::string> offlineIds_;
    std::set<std::string> downloadingIds_;
    bool offlineLoaded_ = false;

    // Export liked tracks to MP3
    std::vector<Track> exportQueue_;
    bool exportRunning_ = false;
    bool exportCancel_ = false;
    bool exportConfirm_ = false;
    int exportDone_ = 0;
    int exportFailed_ = 0;
    std::string exportDest_;          // user-selected destination folder
    std::string exportStatus_;        // current file being written
    std::string exportError_;         // last error detail
    std::string exportLastFile_;      // most recent output path
    char exportDestBuf_[1024] = {};   // input buffer for the destination field
    std::string exportDestDefault_;   // prefill value shown before user edits

    // Now playing / lyrics windows
    bool showNowPlaying_ = false;
    bool showLyrics_ = false;
    bool lyricsLoading_ = false;
    std::string lyricsText_;
    std::vector<LyricLine> lyricsLines_;
    std::string lyricsTrackId_;
    int lyricsActiveLine_ = -1;
    float lyricsScrollY_ = 0.0f;
    std::string lyricsTitle_;
    std::string lyricsError_;
    unsigned long long lyricsSeq_ = 0;

    Detail detail_;
    unsigned long long detailSeq_ = 0;

    // Queue / player
    std::vector<Track> queue_;
    int queueIndex_ = -1;
    bool loadingTrack_ = false;
    unsigned long long playbackSeq_ = 0;
    bool showQueue_ = false;
    int repeatCount_ = 0;

    // Wave
    std::string waveSessionId_;
    std::string waveBatchId_;
    std::string waveSeed_ = "user:onyourwave";
    bool waveLoading_ = false;

    std::string toastText_;
    bool toastError_ = false;
    double toastUntil_ = 0;
};

} // namespace yam
