#pragma once

#include <cstdint>
#include <string>

namespace yam {

struct DiscordActivity {
    std::string details;    // track title
    std::string state;      // artist
    std::string largeImage; // image key or "mp:<https url>"
    std::string largeText;  // album / tooltip
    std::string smallImage; // "play" / "pause"
    std::string smallText;
    std::int64_t startTimestamp = 0; // unix seconds
    std::int64_t endTimestamp = 0;
    bool playing = false;
};

// Minimal Discord Rich Presence client over the local Discord IPC socket.
// No external discord-rpc dependency. Unsupported platforms become a no-op.
class DiscordRpc {
public:
    DiscordRpc() = default;
    ~DiscordRpc();

    DiscordRpc(const DiscordRpc&) = delete;
    DiscordRpc& operator=(const DiscordRpc&) = delete;

    void setEnabled(bool enabled);
    bool enabled() const { return enabled_; }
    bool connected() const { return fd_ >= 0 && handshook_; }
    const std::string& lastError() const { return lastError_; }

    void setClientId(std::string clientId);
    const std::string& clientId() const { return clientId_; }

    // Connect (lazy) and publish the current activity. Safe to call often;
    // updates are rate-limited and deduplicated unless force is true.
    void update(const DiscordActivity& activity, bool force = false);

    // Clears the activity but keeps the connection open.
    void clear();

    // Poll for incoming frames / reconnect when needed. Call from the main loop.
    void tick(double nowSeconds);

    void shutdown();

private:
    bool ensureConnected();
    void disconnect();
    bool sendFrame(std::uint32_t opcode, const std::string& json);
    bool pumpIncoming();
    bool readFrame(std::uint32_t* opcode, std::string* json);
    bool handshake();
    void sendActivity(const DiscordActivity& activity, bool clear, bool force = false);
    std::string activityJson(const DiscordActivity& activity, bool clear) const;
    static std::string jsonEscape(const std::string& value);
    static std::string nonce();

    bool enabled_ = false;
    std::string clientId_;
    std::string lastPayload_;
    std::string lastError_;
    std::string inBuf_;
    double lastSendAt_ = 0.0;
    double nextConnectAt_ = 0.0;
    bool handshook_ = false;
    bool loggedActivityAck_ = false;
    bool loggedCoverAck_ = false;

#if defined(_WIN32)
    intptr_t fd_ = -1;
#else
    int fd_ = -1;
#endif
};

} // namespace yam
