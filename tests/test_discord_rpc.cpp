// Diagnostic tool for Discord Rich Presence over local IPC.
// Usage: yamusic-discord-test <discord-application-id> [details] [state] [--large-image url] [--hold seconds]
#include "discord_rpc.hpp"

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char** argv) {
    double holdSeconds = 2.0;
    std::string largeImage;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--hold" && i + 1 < argc) {
            holdSeconds = std::stod(argv[++i]);
        } else if (std::string(argv[i]) == "--large-image" && i + 1 < argc) {
            largeImage = argv[++i];
        } else {
            args.emplace_back(argv[i]);
        }
    }
    if (args.empty()) {
        std::fprintf(stderr, "Usage: %s <discord-application-id> [details] [state] [--large-image url] [--hold seconds]\n", argv[0]);
        return 2;
    }

    yam::DiscordRpc rpc;
    rpc.setClientId(args[0]);
    rpc.setEnabled(true);

    yam::DiscordActivity activity;
    activity.details = args.size() > 1 ? args[1] : "YaMusic C++ Rich Presence test";
    activity.state = args.size() > 2 ? args[2] : "Testing Discord IPC";
    activity.largeImage = largeImage;
    activity.largeText = "YaMusic C++";
    activity.playing = true;
    const auto now = static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    activity.startTimestamp = now;
    rpc.update(activity, true);

    const int steps = static_cast<int>(holdSeconds * 10.0);
    for (int i = 0; i < steps; ++i) {
        rpc.tick(i * 0.1);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    const bool connected = rpc.connected();
    std::printf("connected=%d last_error=%s\n", connected ? 1 : 0, rpc.lastError().c_str());
    rpc.clear();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    rpc.shutdown();
    return connected ? 0 : 1;
}
