#include "yam/http.hpp"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <thread>

#include "httplib.h"

namespace yam {
namespace {

struct UrlParts {
    std::string scheme;
    std::string host;
    std::string port;
    std::string path;
    std::string origin() const {
        std::string o = scheme + "://" + host;
        if (!port.empty()) o += ":" + port;
        return o;
    }
};

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

UrlParts parseUrl(const std::string& url) {
    UrlParts p;
    auto schemeEnd = url.find("://");
    if (schemeEnd == std::string::npos) {
        p.scheme = "https";
        p.path = "/" + url;
        return p;
    }
    p.scheme = lower(url.substr(0, schemeEnd));
    size_t hostStart = schemeEnd + 3;
    size_t pathStart = url.find('/', hostStart);
    std::string authority = url.substr(hostStart, pathStart == std::string::npos ? std::string::npos : pathStart - hostStart);
    p.path = pathStart == std::string::npos ? "/" : url.substr(pathStart);
    if (!authority.empty() && authority.front() == '[') { // IPv6
        auto close = authority.find(']');
        p.host = authority.substr(0, close == std::string::npos ? authority.size() : close + 1);
        if (close != std::string::npos && close + 1 < authority.size() && authority[close + 1] == ':')
            p.port = authority.substr(close + 2);
    } else {
        auto colon = authority.rfind(':');
        if (colon != std::string::npos) {
            p.host = authority.substr(0, colon);
            p.port = authority.substr(colon + 1);
        } else {
            p.host = authority;
        }
    }
    return p;
}

HttpHeaders merge(const HttpHeaders& base, const HttpHeaders& extra) {
    HttpHeaders out = base;
    for (const auto& [k, v] : extra) {
        // case-insensitive replace
        for (auto it = out.begin(); it != out.end();) {
            if (lower(it->first) == lower(k)) it = out.erase(it);
            else ++it;
        }
        out[k] = v;
    }
    return out;
}

const std::string& caBundlePath() {
    static const std::string path = [] {
        if (const char* env = std::getenv("YAMUSIC_CA_BUNDLE"); env && *env) {
            if (std::filesystem::exists(env)) return std::string(env);
        }
        if (const char* env = std::getenv("SSL_CERT_FILE"); env && *env) {
            if (std::filesystem::exists(env)) return std::string(env);
        }
        if (const char* dir = std::getenv("YAMUSIC_ASSET_DIR"); dir && *dir) {
            std::string p = std::string(dir) + "/cacert.pem";
            if (std::filesystem::exists(p)) return p;
        }
        const char* candidates[] = {
            "assets/cacert.pem",                  // bundled Windows/desktop asset
            "/app0/assets/cacert.pem",            // packaged PS5 homebrew asset
            "/etc/ssl/certs/ca-certificates.crt", // Debian/Ubuntu/Arch
            "/etc/pki/tls/certs/ca-bundle.crt",   // Fedora/RHEL
            "/etc/ssl/ca-bundle.pem",             // openSUSE
            "/etc/ssl/cert.pem",                  // Alpine/macOS-style
        };
        for (const char* p : candidates) {
            if (std::filesystem::exists(p)) return std::string(p);
        }
        return std::string();
    }();
    return path;
}

} // namespace

HttpClient::HttpClient(std::string userAgent) {
    // OpenSSL writes can raise SIGPIPE on a reset connection; make them return
    // an error instead so the retry logic below can kick in.
#ifdef SIGPIPE
    std::signal(SIGPIPE, SIG_IGN);
#endif
    defaults_["User-Agent"] = std::move(userAgent);
    defaults_["Accept"] = "application/json, */*";
}

void HttpClient::setTimeout(int connectSeconds, int readSeconds) {
    connectTimeout_ = connectSeconds;
    readTimeout_ = readSeconds;
}

void HttpClient::setDefaultHeader(const std::string& key, const std::string& value) {
    defaults_[key] = value;
}

void HttpClient::removeDefaultHeader(const std::string& key) {
    defaults_.erase(key);
}

HttpResponse HttpClient::request(const std::string& method, const std::string& url,
                                 const std::string& body, const std::string& contentType,
                                 const HttpHeaders& headers) {
    HttpResponse out;
    UrlParts parts = parseUrl(url);
    if (parts.host.empty()) {
        out.error = "invalid URL: " + url;
        return out;
    }
    try {
        HttpHeaders h = merge(defaults_, headers);
        // httplib appends the Content-Type from the explicit argument below.
        // If the header map also carries a Content-Type, the request ends up
        // with two Content-Type headers, which Yandex rejects with HTTP 400.
        for (auto it = h.begin(); it != h.end();) {
            if (lower(it->first) == "content-type") it = h.erase(it);
            else ++it;
        }
        httplib::Headers hh;
        for (const auto& [k, v] : h) hh.emplace(k, v);

        httplib::Result res(nullptr, httplib::Error::Unknown);
        // TLS handshakes occasionally fail on flaky networks or after the
        // server drops a connection. Retry transport errors with a fresh
        // client each time (a half-closed client cannot always be reused).
        const int attempts = 5;
        for (int attempt = 0; attempt < attempts; ++attempt) {
            httplib::Client cli(parts.origin());
            cli.set_connection_timeout(connectTimeout_, 0);
            cli.set_read_timeout(readTimeout_, 0);
            cli.set_write_timeout(readTimeout_, 0);
            cli.set_follow_location(true);
            cli.set_keep_alive(false);
            if (!caBundlePath().empty()) cli.set_ca_cert_path(caBundlePath());

            if (method == "GET") {
                res = cli.Get(parts.path, hh);
            } else if (method == "POST") {
                res = cli.Post(parts.path, hh, body, contentType);
            } else if (method == "PUT") {
                res = cli.Put(parts.path, hh, body, contentType);
            } else if (method == "DELETE") {
                res = cli.Delete(parts.path, hh, body, contentType);
            } else {
                out.error = "unsupported method";
                return out;
            }
            if (res) break;
            if (attempt + 1 < attempts)
                std::this_thread::sleep_for(std::chrono::milliseconds(250 * (1 << attempt)));
        }
        if (!res) {
            out.error = httplib::to_string(res.error());
            std::fprintf(stderr, "yamusic: %s %s failed after retries: %s\n", method.c_str(), url.c_str(),
                         out.error.c_str());
            return out;
        }
        out.status = res->status;
        out.body = res->body;
        for (const auto& [k, v] : res->headers) out.headers[k] = v;
    } catch (const std::exception& e) {
        out.error = e.what();
    }
    return out;
}

HttpResponse HttpClient::get(const std::string& url, const HttpHeaders& headers) {
    return request("GET", url, "", "", headers);
}

HttpResponse HttpClient::post(const std::string& url, const std::string& body,
                              const std::string& contentType, const HttpHeaders& headers) {
    return request("POST", url, body, contentType, headers);
}

HttpResponse HttpClient::put(const std::string& url, const std::string& body, const std::string& contentType,
                             const HttpHeaders& headers) {
    return request("PUT", url, body, contentType, headers);
}

HttpResponse HttpClient::del(const std::string& url, const std::string& body, const std::string& contentType,
                             const HttpHeaders& headers) {
    return request("DELETE", url, body, contentType, headers);
}

bool HttpClient::download(const std::string& url, const std::string& path,
                          const HttpHeaders& headers, std::string* error) {
    UrlParts parts = parseUrl(url);
    if (parts.host.empty()) {
        if (error) *error = "invalid URL: " + url;
        return false;
    }
    try {
        std::filesystem::path p(path);
        if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path());

        HttpHeaders h = merge(defaults_, headers);
        httplib::Headers hh;
        for (const auto& [k, v] : h) hh.emplace(k, v);

        std::ofstream file(p, std::ios::binary | std::ios::trunc);
        if (!file) {
            if (error) *error = "cannot open file for writing: " + path;
            return false;
        }
        bool writeOk = true;
        httplib::Result res(nullptr, httplib::Error::Unknown);
        const int attempts = 5;
        for (int attempt = 0; attempt < attempts; ++attempt) {
            if (attempt > 0) {
                file.close();
                file.open(p, std::ios::binary | std::ios::trunc);
                writeOk = static_cast<bool>(file);
                if (!writeOk) break;
            }
            httplib::Client cli(parts.origin());
            cli.set_connection_timeout(connectTimeout_, 0);
            cli.set_read_timeout(std::max(readTimeout_, 120), 0);
            cli.set_write_timeout(readTimeout_, 0);
            cli.set_follow_location(true);
            cli.set_keep_alive(false);
            if (!caBundlePath().empty()) cli.set_ca_cert_path(caBundlePath());

            res = cli.Get(parts.path, hh, [&](const char* data, size_t len) {
                file.write(data, static_cast<std::streamsize>(len));
                if (!file) writeOk = false;
                return writeOk;
            });
            if (res) break;
            if (attempt + 1 < attempts)
                std::this_thread::sleep_for(std::chrono::milliseconds(250 * (1 << attempt)));
        }
        file.close();
        if (!res) {
            if (error) *error = httplib::to_string(res.error());
            std::fprintf(stderr, "yamusic: download %s failed after retries: %s\n", url.c_str(),
                         error ? error->c_str() : "");
            std::error_code ec;
            std::filesystem::remove(p, ec);
            return false;
        }
        if (res->status < 200 || res->status >= 300) {
            if (error) *error = "HTTP " + std::to_string(res->status);
            std::error_code ec;
            std::filesystem::remove(p, ec);
            return false;
        }
        if (!writeOk) {
            if (error) *error = "write failed";
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

} // namespace yam
