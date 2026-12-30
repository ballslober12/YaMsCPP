#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <direct.h>
#include <io.h>
#include <windows.h>
#define YAM_DUP2 _dup2
#define YAM_FILENO _fileno
#define YAM_STDOUT_FILENO _fileno(stdout)
#define YAM_STDERR_FILENO _fileno(stderr)
#define YAM_GETPID _getpid
#define YAM_GETCWD _getcwd
#else
#include <sys/stat.h>
#include <unistd.h>
#define YAM_DUP2 ::dup2
#define YAM_FILENO ::fileno
#define YAM_STDOUT_FILENO STDOUT_FILENO
#define YAM_STDERR_FILENO STDERR_FILENO
#define YAM_GETPID ::getpid
#define YAM_GETCWD ::getcwd
#endif

#include "app.hpp"

namespace {
// PS5 homebrew titles have no visible stderr; the console only shows a generic
// launch error. Keep a plain-text startup log in the writable data directory so
// an init failure can be diagnosed over FTP.
FILE* openStartupLog(std::string* chosenDir) {
    std::vector<std::string> dirs;
    if (const char* override = std::getenv("YAMUSIC_DATA_DIR"); override && *override) {
        dirs.emplace_back(override);
    }
#if defined(__PROSPERO__)
    dirs.emplace_back("/data/yamusic-cpp");
    dirs.emplace_back("/download0/yamusic-cpp");
#elif defined(_WIN32)
    std::error_code tempEc;
    auto tempDir = std::filesystem::temp_directory_path(tempEc);
    if (!tempEc) dirs.emplace_back((tempDir / "yamusic-cpp").string());
    if (const char* local = std::getenv("LOCALAPPDATA"); local && *local)
        dirs.emplace_back(std::string(local) + "\\YaMusicCpp");
#endif
#if !defined(_WIN32)
    dirs.emplace_back("/tmp/yamusic-cpp");
#endif

    for (const auto& dir : dirs) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) continue;
        std::string path = (std::filesystem::path(dir) / "startup.log").string();
        FILE* file = std::fopen(path.c_str(), "a");
        if (file) {
            if (chosenDir) *chosenDir = dir;
            return file;
        }
    }
    return nullptr;
}

// On Windows the bundled assets live next to the executable; tell both the
// HTTP CA-bundle lookup and the font lookup where to find them.
void setupWindowsAssets() {
#if defined(_WIN32)
    if (std::getenv("YAMUSIC_ASSET_DIR")) return;
    char exe[MAX_PATH] = {};
    DWORD len = GetModuleFileNameA(nullptr, exe, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return;
    std::filesystem::path assets = std::filesystem::path(exe).parent_path() / "assets";
    if (std::filesystem::is_directory(assets)) {
        std::string value = assets.string();
        _putenv_s("YAMUSIC_ASSET_DIR", value.c_str());
    }
#endif
}

void stamp(const char* what) {
    std::time_t now = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof buffer, "%Y-%m-%d %H:%M:%S", &tm);
    std::fprintf(stderr, "[%s] %s\n", buffer, what);
    std::fflush(stderr);
}
} // namespace

int main(int argc, char** argv) {
    setupWindowsAssets();
    std::string logDir;
    FILE* log = openStartupLog(&logDir);
    if (log) {
        // Both streams must be unbuffered and point at the log: everything in
        // the app writes diagnostics with fprintf(stderr, ...).
        std::setvbuf(log, nullptr, _IONBF, 0);
        YAM_DUP2(YAM_FILENO(log), YAM_STDOUT_FILENO);
        YAM_DUP2(YAM_FILENO(log), YAM_STDERR_FILENO);
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::setvbuf(stderr, nullptr, _IONBF, 0);
        stamp("===== YaMusic C++ starting =====");
        std::fprintf(stderr, "pid=%ld argc=%d\n", static_cast<long>(YAM_GETPID()), argc);
        for (int i = 0; i < argc; ++i) {
            std::fprintf(stderr, "argv[%d]=%s\n", i, argv[i] ? argv[i] : "(null)");
        }
        char cwd[1024] = {};
        if (YAM_GETCWD(cwd, sizeof cwd)) std::fprintf(stderr, "cwd=%s\n", cwd);
        std::fprintf(stderr, "data dir: %s\n", std::getenv("YAMUSIC_DATA_DIR") ? std::getenv("YAMUSIC_DATA_DIR") : "(default)");
        std::fflush(stderr);
    }

    try {
        yam::App app;
        std::string error;
        if (!app.init(&error)) {
            stamp(("init failed: " + error).c_str());
            return 1;
        }
        stamp("init complete, entering main loop");
        app.run();
        stamp("main loop ended");
        return 0;
    } catch (const std::exception& error) {
        stamp((std::string("fatal exception: ") + error.what()).c_str());
    } catch (...) {
        stamp("fatal unknown exception");
    }
    return 1;
}
