// Headless demo / debugging tool for the YaMusicC++ port.
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#include "yam/client.hpp"

using namespace yam;

static std::string envOr(const char* name, const std::string& def = {}) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : def;
}

static void printTrack(const Track& t) {
    std::cout << "  [" << t.fullId() << "] " << t.artistLine() << " - " << t.displayTitle();
    if (t.durationMs) std::cout << "  (" << t.durationText() << ")";
    if (!t.available) std::cout << "  [unavailable]";
    std::cout << "\n";
}

int main(int argc, char** argv) {
    std::string token = envOr("YAMUSIC_TOKEN");
    std::string cmd = argc > 1 ? argv[1] : "help";

    try {
        if (cmd == "login") {
            Client client;
            auto code = client.requestDeviceCode();
            std::cout << "Open " << code.verificationUrl << " and enter code: " << code.userCode << "\n";
            auto tokenResult = client.deviceAuth([&](const DeviceCode&) {});
            std::cout << "TOKEN=" << tokenResult.accessToken << "\n";
            return 0;
        }

        if (cmd == "password-login") {
            if (argc < 4) {
                std::cerr << "usage: yamusic-cli password-login <phone-or-email> <password>\n";
                return 2;
            }
            Client client;
            auto tokenResult = client.signInWithPassword(argv[2], argv[3]);
            std::cout << "TOKEN=" << tokenResult.accessToken << "\n";
            return 0;
        }

        if (token.empty() && cmd != "search" && cmd != "radio" && cmd != "download") {
            std::cerr << "Set YAMUSIC_TOKEN or run `yamusic-cli login`.\n";
            return 2;
        }

        Client client(token);
        if (cmd == "status") {
            auto status = client.init();
            if (status.account)
                std::cout << "Logged in as " << status.account->displayName << " (uid " << status.account->uid << "), plus="
                          << (status.hasPlus ? "yes" : "no") << "\n";
            else
                std::cout << "Token has no account info\n";
            return 0;
        }

        if (cmd == "search") {
            std::string query = argc > 2 ? argv[2] : "muse";
            std::string type = argc > 3 ? argv[3] : "all";
            if (type == "tracks") type = "track";
            else if (type == "albums") type = "album";
            else if (type == "artists") type = "artist";
            else if (type == "playlists") type = "playlist";
            auto res = client.search(query, type);
            std::cout << "Tracks:\n";
            for (const auto& t : res.tracks) printTrack(t);
            std::cout << "Albums:\n";
            for (const auto& a : res.albums)
                std::cout << "  [" << a.id << "] " << a.artistLine() << " - " << a.title << "\n";
            std::cout << "Artists:\n";
            for (const auto& a : res.artists) std::cout << "  [" << a.id << "] " << a.name << "\n";
            std::cout << "Playlists:\n";
            for (const auto& p : res.playlists)
                std::cout << "  [" << p.uid << ":" << p.kind << "] " << p.title << "\n";
            return 0;
        }

        if (cmd == "liked") {
            client.init();
            for (const auto& t : client.likedTracks()) printTrack(t);
            return 0;
        }

        if (cmd == "playlists") {
            client.init();
            for (const auto& p : client.userPlaylists())
                std::cout << "  [" << p.uid << ":" << p.kind << "] " << p.title << " (" << p.trackCount << " tracks)\n";
            return 0;
        }

        if (cmd == "download") {
            if (argc < 4) {
                std::cerr << "usage: yamusic-cli download <track-id[:album-id]> <out-file> [quality]\n";
                return 2;
            }
            std::string error;
            if (!client.downloadTrack(argv[2], argv[3], argc > 4 ? argv[4] : "hq", &error)) {
                std::cerr << "download failed: " << error << "\n";
                return 1;
            }
            std::cout << "Saved " << argv[3] << "\n";
            return 0;
        }

        if (cmd == "lyrics") {
            if (argc < 3) {
                std::cerr << "usage: yamusic-cli lyrics <track-id[:album-id]> [TEXT|LRC]\n";
                return 2;
            }
            auto lyrics = client.lyrics(argv[2], argc > 3 ? argv[3] : "LRC");
            if (lyrics.lines.empty()) {
                std::cout << lyrics.text;
            } else {
                for (const auto& line : lyrics.lines) {
                    long long totalSeconds = line.timeMs / 1000;
                    std::printf("[%02lld:%02lld.%03lld] %s\n", totalSeconds / 60, totalSeconds % 60,
                                line.timeMs % 1000, line.text.c_str());
                }
            }
            return 0;
        }

        if (cmd == "radio") {
            auto session = client.rotorSessionNew(argc > 2 ? argv[2] : "user:onyourwave");
            std::cout << "session " << session.radioSessionId << "\n";
            for (const auto& t : session.tracks) printTrack(t);
            return 0;
        }

        std::cout << "Commands:\n"
                     "  login                                  OAuth device flow (recommended)\n"
                     "  password-login <phone-or-email> <pass>  token via password grant\n"
                     "  status\n  search <text> [type]\n  liked\n  playlists\n"
                     "  lyrics <track-id[:album]> [TEXT|LRC]   print timed lyrics\n"
                     "  download <track-id[:album]> <file> [hq|nq|lossless]\n"
                     "  radio [seeds]\n";
        return 0;
    } catch (const ApiError& e) {
        std::cerr << "API error (" << e.status() << "): " << e.what() << "\n";
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
    }
    return 1;
}
