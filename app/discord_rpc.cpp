#include "discord_rpc.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#if defined(_WIN32)
#define YAM_DISCORD_RPC_SUPPORTED 1
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>
#if (defined(__linux__) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__)) && !defined(__PROSPERO__)
#define YAM_DISCORD_RPC_SUPPORTED 1
#endif
#endif

namespace yam {
namespace {
constexpr std::uint32_t kOpHandshake = 0;
constexpr std::uint32_t kOpFrame = 1;
constexpr std::uint32_t kOpClose = 2;
constexpr std::uint32_t kOpPing = 3;
constexpr std::uint32_t kOpPong = 4;
constexpr std::size_t kMaxFrameSize = 1024 * 1024;
constexpr double kMinUpdateIntervalSeconds = 5.0;
constexpr double kReconnectDelaySeconds = 15.0;
constexpr int kHandshakeTimeoutMs = 500;

std::int64_t nowUnixSeconds() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

void logDiscord(const char* message) {
    std::fprintf(stderr, "discord: %s\n", message);
}

std::string parseCloseMessage(const std::string& json) {
    auto code = json.find("\"code\"");
    auto msg = json.find("\"message\"");
    if (code == std::string::npos && msg == std::string::npos) return json;
    std::ostringstream out;
    if (code != std::string::npos) {
        auto colon = json.find(':', code);
        if (colon != std::string::npos) out << "code " << json.substr(colon + 1, 12);
    }
    if (msg != std::string::npos) {
        auto colon = json.find(':', msg);
        if (colon != std::string::npos) {
            auto start = json.find('"', colon + 1);
            auto end = start != std::string::npos ? json.find('"', start + 1) : std::string::npos;
            if (start != std::string::npos && end != std::string::npos) {
                if (out.tellp() > 0) out << ", ";
                out << json.substr(start + 1, end - start - 1);
            }
        }
    }
    return out.str().empty() ? json : out.str();
}

#if defined(YAM_DISCORD_RPC_SUPPORTED) && !defined(_WIN32)
void addUnique(std::vector<std::string>& list, const char* value) {
    if (!value || !*value) return;
    std::string v = value;
    if (std::find(list.begin(), list.end(), v) == list.end()) list.push_back(std::move(v));
}
void addUnique(std::vector<std::string>& list, const std::string& value) {
    addUnique(list, value.c_str());
}

std::vector<std::string> socketBases() {
    std::vector<std::string> bases;
    addUnique(bases, std::getenv("XDG_RUNTIME_DIR"));
    char uidBuf[64];
    std::snprintf(uidBuf, sizeof uidBuf, "/run/user/%u", static_cast<unsigned>(::getuid()));
    addUnique(bases, uidBuf);
    addUnique(bases, std::getenv("TMPDIR"));
    addUnique(bases, std::getenv("TMP"));
    addUnique(bases, std::getenv("TEMP"));
    addUnique(bases, "/tmp");

    // Flatpak exports the Discord IPC socket under $XDG_RUNTIME_DIR/app/<app-id>/.
    // Enumerate that directory so sandboxed Discord installs are found even if the
    // app id differs from com.discordapp.Discord.
    std::vector<std::string> expanded = bases;
    for (const auto& base : bases) {
        addUnique(expanded, base + "/snap.discord");
        addUnique(expanded, base + "/app/com.discordapp.Discord");
        std::string appDir = base + "/app";
        DIR* dir = ::opendir(appDir.c_str());
        if (!dir) continue;
        while (struct dirent* ent = ::readdir(dir)) {
            if (ent->d_name[0] == '.') continue;
            addUnique(expanded, appDir + "/" + ent->d_name);
        }
        ::closedir(dir);
    }
    return expanded;
}
#endif
} // namespace

DiscordRpc::~DiscordRpc() { shutdown(); }

void DiscordRpc::setEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    lastPayload_.clear();
    lastError_.clear();
    nextConnectAt_ = 0.0;
    if (!enabled_) disconnect();
}

void DiscordRpc::setClientId(std::string clientId) {
    if (clientId_ == clientId) return;
    clientId_ = std::move(clientId);
    lastPayload_.clear();
    lastError_.clear();
    disconnect();
}

std::string DiscordRpc::jsonEscape(const std::string& value) {
    std::string out;
    out.reserve(value.size() + 8);
    for (unsigned char c : value) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[7];
                std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out += static_cast<char>(c);
            }
            break;
        }
    }
    return out;
}

std::string DiscordRpc::nonce() {
    static std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<unsigned> dist(0, 0x7fffffff);
    return std::to_string(static_cast<unsigned long long>(nowUnixSeconds())) + "-" +
           std::to_string(dist(rng));
}

std::string DiscordRpc::activityJson(const DiscordActivity& activity, bool clear) const {
    std::ostringstream json;
    json << "{\"v\":1,\"client_id\":\"" << jsonEscape(clientId_) << "\"";
    if (clear) {
        json << ",\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":"
             << static_cast<long long>(
#if defined(_WIN32)
                    ::GetCurrentProcessId()
#else
                    ::getpid()
#endif
                )
             << "},\"nonce\":\"" << jsonEscape(nonce()) << "\"}";
        return json.str();
    }

    json << ",\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":"
         << static_cast<long long>(
#if defined(_WIN32)
                ::GetCurrentProcessId()
#else
                ::getpid()
#endif
            )
         << ",\"activity\":{";
    json << "\"details\":\"" << jsonEscape(activity.details.empty() ? "Listening to music" : activity.details) << "\"";
    if (!activity.state.empty()) json << ",\"state\":\"" << jsonEscape(activity.state) << "\"";

    if (!activity.largeImage.empty() || (!activity.smallImage.empty() && !activity.smallText.empty())) {
        json << ",\"assets\":{";
        bool first = true;
        auto add = [&](const char* key, const std::string& value) {
            if (value.empty()) return;
            if (!first) json << ',';
            first = false;
            json << "\"" << key << "\":\"" << jsonEscape(value) << "\"";
        };
        if (!activity.largeImage.empty()) {
            add("large_image", activity.largeImage);
            add("large_text", activity.largeText);
        }
        if (!activity.smallImage.empty()) {
            add("small_image", activity.smallImage);
            add("small_text", activity.smallText);
        }
        json << "}";
    }

    if (activity.startTimestamp > 0 || activity.endTimestamp > 0) {
        json << ",\"timestamps\":{";
        bool first = true;
        if (activity.startTimestamp > 0) {
            json << "\"start\":" << activity.startTimestamp;
            first = false;
        }
        if (activity.endTimestamp > 0) {
            if (!first) json << ',';
            json << "\"end\":" << activity.endTimestamp;
        }
        json << "}";
    }
    json << ",\"type\":2,\"instance\":false}}";
    json << ",\"nonce\":\"" << jsonEscape(nonce()) << "\"}";
    return json.str();
}

bool DiscordRpc::sendFrame(std::uint32_t opcode, const std::string& json) {
#if !defined(YAM_DISCORD_RPC_SUPPORTED)
    (void)opcode;
    (void)json;
    return false;
#else
    if (fd_ < 0) return false;
    std::string frame;
    frame.reserve(8 + json.size());
    std::uint32_t header[2] = {opcode, static_cast<std::uint32_t>(json.size())};
    frame.append(reinterpret_cast<const char*>(header), sizeof header);
    frame.append(json);

    const char* data = frame.data();
    std::size_t left = frame.size();
    while (left > 0) {
#if defined(_WIN32)
        DWORD written = 0;
        if (!WriteFile(reinterpret_cast<HANDLE>(fd_), data, static_cast<DWORD>(left), &written, nullptr) ||
            written == 0) {
            lastError_ = "failed to write IPC frame";
            return false;
        }
        data += written;
        left -= written;
#else
        ssize_t n = ::send(fd_, data, left,
#ifdef MSG_NOSIGNAL
                           MSG_NOSIGNAL
#else
                           0
#endif
        );
        if (n <= 0) {
            lastError_ = "failed to write IPC frame";
            return false;
        }
        data += n;
        left -= static_cast<std::size_t>(n);
#endif
    }
    return true;
#endif
}

bool DiscordRpc::pumpIncoming() {
#if !defined(YAM_DISCORD_RPC_SUPPORTED)
    return false;
#else
    if (fd_ < 0) return false;
    char buf[4096];
    for (;;) {
#if defined(_WIN32)
        DWORD available = 0;
        if (!PeekNamedPipe(reinterpret_cast<HANDLE>(fd_), nullptr, 0, nullptr, &available, nullptr)) {
            lastError_ = "IPC pipe closed";
            return false;
        }
        if (available == 0) return true;
        DWORD read = 0;
        if (!ReadFile(reinterpret_cast<HANDLE>(fd_), buf, sizeof buf, &read, nullptr) || read == 0) {
            lastError_ = "IPC pipe closed";
            return false;
        }
        inBuf_.append(buf, read);
#else
        ssize_t n = ::recv(fd_, buf, sizeof buf, MSG_DONTWAIT);
        if (n > 0) {
            inBuf_.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            lastError_ = "IPC socket closed";
            return false;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return true;
        lastError_ = "IPC read failed";
        return false;
#endif
    }
#endif
}

bool DiscordRpc::readFrame(std::uint32_t* opcode, std::string* json) {
    if (inBuf_.size() < 8) return false;
    std::uint32_t header[2] = {0, 0};
    std::memcpy(header, inBuf_.data(), sizeof header);
    if (header[1] > kMaxFrameSize) {
        lastError_ = "oversized IPC frame";
        inBuf_.clear();
        return false;
    }
    const std::size_t total = 8 + static_cast<std::size_t>(header[1]);
    if (inBuf_.size() < total) return false;
    if (opcode) *opcode = header[0];
    if (json) *json = inBuf_.substr(8, header[1]);
    inBuf_.erase(0, total);
    return true;
}

bool DiscordRpc::handshake() {
    if (clientId_.empty()) return false;
    std::string payload = std::string("{\"v\":1,\"client_id\":\"") + jsonEscape(clientId_) + "\"}";
    if (!sendFrame(kOpHandshake, payload)) return false;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kHandshakeTimeoutMs);
    for (;;) {
        std::uint32_t op = 0;
        std::string reply;
        if (pumpIncoming() && readFrame(&op, &reply)) {
            if (op == kOpClose) {
                lastError_ = parseCloseMessage(reply);
                logDiscord(lastError_.c_str());
                return false;
            }
            if (op == kOpPing) {
                sendFrame(kOpPong, reply);
            } else {
                // READY (DISPATCH) or any other non-close frame.
                lastError_.clear();
                handshook_ = true;
                logDiscord("handshake READY");
                return true;
            }
        }
        if (std::chrono::steady_clock::now() >= deadline) break;
#if defined(_WIN32)
        ::Sleep(10);
#else
        struct ::pollfd pfd = {fd_, POLLIN, 0};
        ::poll(&pfd, 1, 10);
#endif
    }
    // Discord may be slow to reply; allow SET_ACTIVITY to be sent anyway and
    // let tick() detect any subsequent CLOSE frame.
    lastError_.clear();
    handshook_ = true;
    return true;
}

bool DiscordRpc::ensureConnected() {
#if !defined(YAM_DISCORD_RPC_SUPPORTED)
    return false;
#else
    if (fd_ >= 0 && handshook_) return true;
    disconnect();
    if (clientId_.empty()) {
        lastError_ = "no application id configured";
        return false;
    }

#if defined(_WIN32)
    for (int i = 0; i < 10; ++i) {
        std::string path = "\\\\?\\pipe\\discord-ipc-" + std::to_string(i);
        HANDLE pipe = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) continue;
        DWORD mode = PIPE_READMODE_BYTE;
        SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);
        fd_ = reinterpret_cast<intptr_t>(pipe);
        if (handshake()) return true;
        disconnect();
    }
    lastError_ = "Discord IPC pipe not found (is Discord running?)";
    logDiscord(lastError_.c_str());
    return false;
#else
    for (const auto& base : socketBases()) {
        for (int i = 0; i < 10; ++i) {
            std::string path = base + "/discord-ipc-" + std::to_string(i);
            struct ::sockaddr_un addr;
            std::memset(&addr, 0, sizeof addr);
            addr.sun_family = AF_UNIX;
            if (path.size() >= sizeof addr.sun_path) continue;
            std::strncpy(addr.sun_path, path.c_str(), sizeof addr.sun_path - 1);

            int sock = ::socket(AF_UNIX, SOCK_STREAM, 0);
            if (sock < 0) continue;
            if (::connect(sock, reinterpret_cast<struct ::sockaddr*>(&addr), sizeof addr) != 0) {
                ::close(sock);
                continue;
            }
            int flags = ::fcntl(sock, F_GETFL, 0);
            if (flags >= 0) ::fcntl(sock, F_SETFL, flags | O_NONBLOCK);
            fd_ = sock;
            inBuf_.clear();
            if (handshake()) return true;
            disconnect();
            if (lastError_.find("Invalid Client ID") != std::string::npos ||
                lastError_.find("code 4000") != std::string::npos) {
                return false; // retrying with the same bad id will never succeed
            }
        }
    }
    if (lastError_.empty()) lastError_ = "Discord IPC socket not found (is Discord running?)";
    logDiscord(lastError_.c_str());
    return false;
#endif
#endif
}

void DiscordRpc::disconnect() {
#if defined(YAM_DISCORD_RPC_SUPPORTED)
    if (fd_ >= 0) {
#if defined(_WIN32)
        CloseHandle(reinterpret_cast<HANDLE>(static_cast<intptr_t>(fd_)));
#else
        ::close(fd_);
#endif
    }
#endif
    fd_ = -1;
    handshook_ = false;
    loggedActivityAck_ = false;
    loggedCoverAck_ = false;
    inBuf_.clear();
}

void DiscordRpc::shutdown() {
    if (fd_ >= 0 && handshook_ && !clientId_.empty()) {
        try {
            sendFrame(kOpFrame, activityJson({}, true));
        } catch (...) {
        }
    }
    disconnect();
    enabled_ = false;
}

void DiscordRpc::clear() {
    lastPayload_.clear();
    if (!enabled_ || !ensureConnected()) return;
    sendFrame(kOpFrame, activityJson({}, true));
}

void DiscordRpc::sendActivity(const DiscordActivity& activity, bool clear, bool force) {
    if (!enabled_ || clientId_.empty()) return;
    std::string payload = activityJson(activity, clear);
    if (!force && !clear && payload == lastPayload_) return;
    if (!ensureConnected()) return;
    if (!sendFrame(kOpFrame, payload)) {
        disconnect();
        nextConnectAt_ = 0.0;
        return;
    }
    lastPayload_ = std::move(payload);
}

void DiscordRpc::update(const DiscordActivity& activity, bool force) {
    if (!enabled_ || clientId_.empty()) return;
    const double now = static_cast<double>(nowUnixSeconds());
    if (!force && !lastPayload_.empty() && (now - lastSendAt_) < kMinUpdateIntervalSeconds) return;
    lastSendAt_ = now;
    sendActivity(activity, false, force);
}

void DiscordRpc::tick(double nowSeconds) {
#if !defined(YAM_DISCORD_RPC_SUPPORTED)
    (void)nowSeconds;
    return;
#else
    if (!enabled_ || clientId_.empty()) {
        if (fd_ >= 0) disconnect();
        return;
    }
    if (fd_ < 0) {
        if (nowSeconds < nextConnectAt_) return;
        if (!ensureConnected()) {
            nextConnectAt_ = nowSeconds + kReconnectDelaySeconds;
            return;
        }
        lastPayload_.clear();
        return;
    }

    if (!pumpIncoming()) {
        disconnect();
        nextConnectAt_ = nowSeconds + kReconnectDelaySeconds;
        return;
    }
    std::uint32_t op = 0;
    std::string payload;
    while (readFrame(&op, &payload)) {
        if (op == kOpPing) {
            sendFrame(kOpPong, payload);
        } else if (op == kOpClose) {
            lastError_ = parseCloseMessage(payload);
            logDiscord(lastError_.c_str());
            disconnect();
            nextConnectAt_ = nowSeconds + kReconnectDelaySeconds;
            return;
        } else if (op == kOpFrame) {
            if (payload.find("\"success\":false") != std::string::npos ||
                payload.find("\"code\":4") != std::string::npos) {
                lastError_ = parseCloseMessage(payload);
                logDiscord(lastError_.c_str());
            } else if (payload.find("\"evt\":\"READY\"") != std::string::npos) {
                logDiscord("handshake READY");
            } else if (payload.find("\"cmd\":\"SET_ACTIVITY\"") != std::string::npos) {
                if (!loggedActivityAck_) {
                    loggedActivityAck_ = true;
                    logDiscord("SET_ACTIVITY accepted by Discord");
                }
                if (!loggedCoverAck_ && payload.find("\"mp:external/") != std::string::npos) {
                    loggedCoverAck_ = true;
                    logDiscord("track cover accepted (mp:external)");
                }
            }
        }
    }
#endif
}

} // namespace yam
