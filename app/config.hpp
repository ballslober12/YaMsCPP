#pragma once

#include <string>

namespace yam {

struct Config {
    std::string token;
    long long uid = 0;
    std::string userName;
    std::string audioQuality = "hq"; // nq | hq | lossless
    bool nonPlusMode = true; // web-style ad-free streams, auto for accounts without Plus
    int volume = 80;
    bool shuffle = false;
    // 0 = off, 1 = repeat current once, 2 = repeat current twice, 3 = repeat queue
    int repeatMode = 0;
    bool discordRpcEnabled = false;
    std::string discordClientId; // Discord application ID
    std::string discordLargeImage; // key of an asset uploaded in Developer Portal
    std::string discordSmallImage; // optional small asset key
    bool discordUseCoverUrl = true; // send raw https <track cover>; Discord proxies it

    static std::string configDir();
    static std::string cacheDir();
    static std::string defaultPath();

    static Config load(const std::string& path = {});
    bool save(const std::string& path = {}) const;
};

} // namespace yam
