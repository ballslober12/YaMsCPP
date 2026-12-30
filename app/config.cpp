#include "config.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "json.hpp"

namespace yam {
namespace {
std::string env(const char* name, const std::string& fallback) {
    const char* v = std::getenv(name);
    return v && *v ? std::string(v) : fallback;
}
} // namespace

std::string Config::configDir() {
    // PS5 homebrew titles have no desktop home directory. The ShadowMountPlus
    // fake-image layer maps the console's internal /data into the sandbox, so
    // keep the app's state there instead of the pkg-only /download0 mount.
    const std::string override = env("YAMUSIC_DATA_DIR", {});
    if (!override.empty()) return override;
#if defined(__PROSPERO__)
    return "/data/yamusic-cpp";
#elif defined(_WIN32)
    const char* appData = std::getenv("APPDATA");
    return env("YAMUSIC_CONFIG_DIR", std::string(appData ? appData : ".") + "\\YaMusicCpp");
#else
    const char* home = std::getenv("HOME");
    return env("XDG_CONFIG_HOME", std::string(home ? home : ".") + "/.config") + "/yamusic-cpp";
#endif
}

std::string Config::cacheDir() {
    const std::string override = env("YAMUSIC_DATA_DIR", {});
    if (!override.empty()) return override + "/cache";
#if defined(__PROSPERO__)
    return "/data/yamusic-cpp/cache";
#elif defined(_WIN32)
    const char* localAppData = std::getenv("LOCALAPPDATA");
    return env("YAMUSIC_CACHE_DIR", std::string(localAppData ? localAppData : ".") + "\\YaMusicCpp\\cache");
#else
    const char* home = std::getenv("HOME");
    return env("XDG_CACHE_HOME", std::string(home ? home : ".") + "/.cache") + "/yamusic-cpp";
#endif
}

std::string Config::defaultPath() { return (std::filesystem::path(configDir()) / "config.json").string(); }

Config Config::load(const std::string& path) {
    Config cfg;
    std::ifstream file(path.empty() ? defaultPath() : path);
    if (!file) return cfg;
    try {
        auto j = nlohmann::json::parse(file);
        cfg.token = j.value("token", std::string{});
        cfg.uid = j.value("uid", 0LL);
        cfg.userName = j.value("user_name", std::string{});
        cfg.audioQuality = j.value("audio_quality", std::string{"hq"});
        cfg.nonPlusMode = j.value("non_plus_mode", true);
        cfg.volume = j.value("volume", 80);
        cfg.shuffle = j.value("shuffle", false);
        // Older configs used a boolean "repeat" flag.
        cfg.repeatMode = j.value("repeat_mode", j.value("repeat", false) ? 3 : 0);
        cfg.discordRpcEnabled = j.value("discord_rpc_enabled", false);
        cfg.discordClientId = j.value("discord_client_id", std::string{});
        cfg.discordLargeImage = j.value("discord_large_image", std::string{});
        cfg.discordSmallImage = j.value("discord_small_image", std::string{});
        cfg.discordUseCoverUrl = j.value("discord_use_cover_url", true);
    } catch (...) {
    }
    return cfg;
}

bool Config::save(const std::string& path) const {
    try {
        std::filesystem::create_directories(configDir());
        std::ofstream file(path.empty() ? defaultPath() : path);
        if (!file) return false;
        nlohmann::json j;
        j["token"] = token;
        j["uid"] = uid;
        j["user_name"] = userName;
        j["audio_quality"] = audioQuality;
        j["non_plus_mode"] = nonPlusMode;
        j["volume"] = volume;
        j["shuffle"] = shuffle;
        j["repeat_mode"] = repeatMode;
        j["discord_rpc_enabled"] = discordRpcEnabled;
        j["discord_client_id"] = discordClientId;
        j["discord_large_image"] = discordLargeImage;
        j["discord_small_image"] = discordSmallImage;
        j["discord_use_cover_url"] = discordUseCoverUrl;
        file << j.dump(2);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace yam
