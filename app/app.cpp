#include "app.hpp"

#include <SDL_image.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "async.hpp"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_sdlrenderer2.h"
#include "imgui.h"
#include "yam/id3.hpp"

namespace yam {
namespace {

constexpr float kSidebarW = 232.0f;
constexpr float kPlayerH = 124.0f;

bool validDiscordClientId(const std::string& id) {
    if (id.size() < 15 || id.size() > 25) return false;
    for (char c : id) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

// When the app is launched outside a full desktop session (for example from a
// remote shell), SDL cannot find the user's PipeWire/PulseAudio server and
// falls back to ALSA, which is usually busy. Reconstruct the standard session
// environment so audio still works.
void ensureAudioSessionEnv() {
#if defined(_WIN32) || defined(__PROSPERO__)
    return;
#else
    std::string runtimeDir;
    if (const char* existing = std::getenv("XDG_RUNTIME_DIR"); existing && *existing) {
        runtimeDir = existing;
    } else {
        runtimeDir = "/run/user/" + std::to_string(static_cast<long>(::getuid()));
        if (::access(runtimeDir.c_str(), W_OK) == 0) {
            ::setenv("XDG_RUNTIME_DIR", runtimeDir.c_str(), 1);
        } else {
            runtimeDir.clear();
        }
    }
    if (runtimeDir.empty()) return;

    if (!std::getenv("DBUS_SESSION_BUS_ADDRESS")) {
        std::string bus = runtimeDir + "/bus";
        if (std::filesystem::exists(bus)) {
            std::string address = "unix:path=" + bus;
            ::setenv("DBUS_SESSION_BUS_ADDRESS", address.c_str(), 1);
        }
    }
    if (!std::getenv("PULSE_SERVER")) {
        std::string socket = runtimeDir + "/pulse/native";
        if (std::filesystem::exists(socket)) {
            std::string address = "unix:" + socket;
            ::setenv("PULSE_SERVER", address.c_str(), 1);
        }
    }
#endif
}

// Packaged assets live next to the executable on desktop builds and under
// /app0/assets on PS5 homebrew titles.
std::string assetPath(const std::string& relative) {
    std::vector<std::string> roots;
    if (const char* dir = std::getenv("YAMUSIC_ASSET_DIR"); dir && *dir) roots.emplace_back(dir);
    if (char* base = SDL_GetBasePath()) {
        roots.emplace_back(std::string(base) + "assets");
        SDL_free(base);
    }
    roots.emplace_back("/app0/assets");
    roots.emplace_back("assets");
    for (const auto& root : roots) {
        std::string candidate = root + "/" + relative;
        if (std::filesystem::exists(candidate)) return candidate;
    }
    return {};
}

const ImVec4 kAccent(1.0f, 0.80f, 0.05f, 1.0f);
const ImVec4 kAccentDim(0.75f, 0.60f, 0.05f, 1.0f);
const ImU32 kAccentU32 = IM_COL32(255, 204, 13, 255);
const ImU32 kAccentHotU32 = IM_COL32(255, 224, 92, 255);
const ImU32 kMutedU32 = IM_COL32(150, 156, 172, 255);
const ImU32 kTextU32 = IM_COL32(236, 238, 245, 255);
const ImU32 kInkU32 = IM_COL32(22, 22, 26, 255);

std::string fmtTime(double seconds) {
    if (seconds < 0) seconds = 0;
    int total = static_cast<int>(seconds);
    int h = total / 3600;
    int m = (total % 3600) / 60;
    int s = total % 60;
    char buf[32];
    if (h > 0) std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, s);
    else std::snprintf(buf, sizeof(buf), "%d:%02d", m, s);
    return buf;
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

// ------------------------------------------------------------------ icons
// Tiny vector icons drawn with ImDrawList. Keeping them vector-based means the
// UI does not depend on an icon font being installed on the user's machine.

enum class Icon {
    Play,
    Pause,
    Prev,
    Next,
    Heart,
    Shuffle,
    Repeat,
    Download,
    Downloaded,
    Lyrics,
    Queue,
    Volume,
    Search,
    Check,
    Trash,
    Close,
    Plus,
    MusicNote,
};

void drawIcon(ImDrawList* dl, Icon icon, ImVec2 c, float s, ImU32 col, bool filled = false,
              const char* badge = nullptr) {
    const float t = std::max(1.5f, s * 0.09f);
    switch (icon) {
        case Icon::Play:
            dl->AddTriangleFilled(ImVec2(c.x - s * 0.30f, c.y - s * 0.42f), ImVec2(c.x - s * 0.30f, c.y + s * 0.42f),
                                  ImVec2(c.x + s * 0.44f, c.y), col);
            break;
        case Icon::Pause:
            dl->AddRectFilled(ImVec2(c.x - s * 0.28f, c.y - s * 0.38f), ImVec2(c.x - s * 0.08f, c.y + s * 0.38f), col, 2.0f);
            dl->AddRectFilled(ImVec2(c.x + s * 0.08f, c.y - s * 0.38f), ImVec2(c.x + s * 0.28f, c.y + s * 0.38f), col, 2.0f);
            break;
        case Icon::Prev:
            dl->AddRectFilled(ImVec2(c.x - s * 0.40f, c.y - s * 0.38f), ImVec2(c.x - s * 0.27f, c.y + s * 0.38f), col, 2.0f);
            dl->AddTriangleFilled(ImVec2(c.x + s * 0.36f, c.y - s * 0.40f), ImVec2(c.x + s * 0.36f, c.y + s * 0.40f),
                                  ImVec2(c.x - s * 0.18f, c.y), col);
            break;
        case Icon::Next:
            dl->AddRectFilled(ImVec2(c.x + s * 0.27f, c.y - s * 0.38f), ImVec2(c.x + s * 0.40f, c.y + s * 0.38f), col, 2.0f);
            dl->AddTriangleFilled(ImVec2(c.x - s * 0.36f, c.y - s * 0.40f), ImVec2(c.x - s * 0.36f, c.y + s * 0.40f),
                                  ImVec2(c.x + s * 0.18f, c.y), col);
            break;
        case Icon::Heart:
        case Icon::Shuffle:
        case Icon::Repeat:
        case Icon::Download:
        case Icon::Downloaded:
        case Icon::Lyrics:
        case Icon::Queue:
        case Icon::Volume:
        case Icon::Search:
        case Icon::Check:
        case Icon::Trash:
        case Icon::Close:
        case Icon::Plus:
        case Icon::MusicNote:
            break;
    }

    if (icon == Icon::Heart) {
        dl->PathClear();
        dl->PathLineTo(ImVec2(c.x, c.y + s * 0.44f));
        dl->PathBezierCubicCurveTo(ImVec2(c.x - s * 0.70f, c.y + s * 0.04f),
                                   ImVec2(c.x - s * 0.54f, c.y - s * 0.54f),
                                   ImVec2(c.x - s * 0.20f, c.y - s * 0.30f));
        dl->PathBezierCubicCurveTo(ImVec2(c.x - s * 0.07f, c.y - s * 0.21f),
                                   ImVec2(c.x, c.y - s * 0.13f), ImVec2(c.x, c.y - s * 0.05f));
        dl->PathBezierCubicCurveTo(ImVec2(c.x, c.y - s * 0.13f), ImVec2(c.x + s * 0.07f, c.y - s * 0.21f),
                                   ImVec2(c.x + s * 0.20f, c.y - s * 0.30f));
        dl->PathBezierCubicCurveTo(ImVec2(c.x + s * 0.54f, c.y - s * 0.54f),
                                   ImVec2(c.x + s * 0.70f, c.y + s * 0.04f),
                                   ImVec2(c.x, c.y + s * 0.44f));
        if (filled) dl->PathFillConvex(col);
        else dl->PathStroke(col, t, ImDrawFlags_Closed);
    } else if (icon == Icon::Shuffle) {
        auto arrow = [&](ImVec2 tip, float dx, float dy) {
            float len = std::sqrt(dx * dx + dy * dy);
            if (len < 0.001f) return;
            dx /= len;
            dy /= len;
            ImVec2 back(tip.x - dx * s * 0.22f, tip.y - dy * s * 0.22f);
            ImVec2 n(-dy * s * 0.12f, dx * s * 0.12f);
            dl->AddTriangleFilled(tip, ImVec2(back.x + n.x, back.y + n.y), ImVec2(back.x - n.x, back.y - n.y), col);
        };
        dl->AddLine(ImVec2(c.x - s * 0.40f, c.y + s * 0.26f), ImVec2(c.x + s * 0.25f, c.y - s * 0.24f), col, t);
        dl->AddLine(ImVec2(c.x - s * 0.40f, c.y - s * 0.26f), ImVec2(c.x + s * 0.25f, c.y + s * 0.24f), col, t);
        arrow(ImVec2(c.x + s * 0.42f, c.y - s * 0.30f), 1.0f, -0.7f);
        arrow(ImVec2(c.x + s * 0.42f, c.y + s * 0.30f), 1.0f, 0.7f);
    } else if (icon == Icon::Repeat) {
        dl->AddCircle(c, s * 0.32f, col, 28, t);
        ImVec2 tip(c.x + s * 0.34f, c.y - s * 0.02f);
        dl->AddTriangleFilled(ImVec2(c.x + s * 0.24f, c.y - s * 0.13f), ImVec2(c.x + s * 0.24f, c.y + s * 0.09f),
                              ImVec2(c.x + s * 0.44f, c.y - s * 0.02f), col);
        if (badge && *badge) {
            ImFont* font = ImGui::GetFont();
            float fs = ImGui::GetFontSize() * 0.60f;
            ImVec2 ts = font->CalcTextSizeA(fs, 1e9f, 0.0f, badge);
            dl->AddText(font, fs, ImVec2(c.x - ts.x * 0.5f, c.y + s * 0.05f), col, badge);
        }
    } else if (icon == Icon::Download || icon == Icon::Downloaded) {
        if (icon == Icon::Downloaded) {
            dl->AddLine(ImVec2(c.x - s * 0.34f, c.y + s * 0.02f), ImVec2(c.x - s * 0.10f, c.y + s * 0.26f), col, t);
            dl->AddLine(ImVec2(c.x - s * 0.10f, c.y + s * 0.26f), ImVec2(c.x + s * 0.38f, c.y - s * 0.30f), col, t);
        } else {
            dl->AddLine(ImVec2(c.x, c.y - s * 0.38f), ImVec2(c.x, c.y + s * 0.16f), col, t);
            dl->AddTriangleFilled(ImVec2(c.x, c.y + s * 0.38f), ImVec2(c.x - s * 0.20f, c.y + s * 0.13f),
                                  ImVec2(c.x + s * 0.20f, c.y + s * 0.13f), col);
            dl->PathClear();
            dl->PathLineTo(ImVec2(c.x - s * 0.34f, c.y + s * 0.18f));
            dl->PathLineTo(ImVec2(c.x - s * 0.34f, c.y + s * 0.36f));
            dl->PathLineTo(ImVec2(c.x + s * 0.34f, c.y + s * 0.36f));
            dl->PathLineTo(ImVec2(c.x + s * 0.34f, c.y + s * 0.18f));
            dl->PathStroke(col, t);
        }
    } else if (icon == Icon::Lyrics) {
        dl->AddRect(ImVec2(c.x - s * 0.30f, c.y - s * 0.36f), ImVec2(c.x + s * 0.30f, c.y + s * 0.36f), col, 3.0f, 0, t);
        dl->AddLine(ImVec2(c.x - s * 0.16f, c.y - s * 0.12f), ImVec2(c.x + s * 0.16f, c.y - s * 0.12f), col, t * 0.8f);
        dl->AddLine(ImVec2(c.x - s * 0.16f, c.y + s * 0.04f), ImVec2(c.x + s * 0.10f, c.y + s * 0.04f), col, t * 0.8f);
        dl->AddLine(ImVec2(c.x - s * 0.16f, c.y + s * 0.20f), ImVec2(c.x + s * 0.04f, c.y + s * 0.20f), col, t * 0.8f);
    } else if (icon == Icon::Queue) {
        for (int i = -1; i <= 1; ++i) {
            float y = c.y + i * s * 0.24f;
            dl->AddCircleFilled(ImVec2(c.x - s * 0.30f, y), s * 0.07f, col);
            dl->AddLine(ImVec2(c.x - s * 0.14f, y), ImVec2(c.x + s * 0.34f, y), col, t);
        }
    } else if (icon == Icon::Volume) {
        dl->AddRectFilled(ImVec2(c.x - s * 0.36f, c.y - s * 0.14f), ImVec2(c.x - s * 0.18f, c.y + s * 0.14f), col, 2.0f);
        dl->AddTriangleFilled(ImVec2(c.x - s * 0.06f, c.y - s * 0.34f), ImVec2(c.x - s * 0.06f, c.y + s * 0.34f),
                              ImVec2(c.x + s * 0.16f, c.y), col);
        dl->PathClear();
        dl->PathArcTo(ImVec2(c.x + s * 0.12f, c.y), s * 0.30f, -0.9f, 0.9f, 12);
        dl->PathStroke(col, 0, t);
        dl->PathClear();
        dl->PathArcTo(ImVec2(c.x + s * 0.12f, c.y), s * 0.46f, -0.75f, 0.75f, 16);
        dl->PathStroke(col, 0, t);
    } else if (icon == Icon::Search) {
        dl->AddCircle(ImVec2(c.x - s * 0.08f, c.y - s * 0.08f), s * 0.28f, col, 24, t);
        dl->AddLine(ImVec2(c.x + s * 0.12f, c.y + s * 0.12f), ImVec2(c.x + s * 0.38f, c.y + s * 0.38f), col, t);
    } else if (icon == Icon::Check) {
        dl->AddLine(ImVec2(c.x - s * 0.36f, c.y), ImVec2(c.x - s * 0.10f, c.y + s * 0.28f), col, t);
        dl->AddLine(ImVec2(c.x - s * 0.10f, c.y + s * 0.28f), ImVec2(c.x + s * 0.38f, c.y - s * 0.30f), col, t);
    } else if (icon == Icon::Trash) {
        dl->AddLine(ImVec2(c.x - s * 0.36f, c.y - s * 0.28f), ImVec2(c.x + s * 0.36f, c.y - s * 0.28f), col, t);
        dl->AddLine(ImVec2(c.x - s * 0.16f, c.y - s * 0.38f), ImVec2(c.x + s * 0.16f, c.y - s * 0.38f), col, t);
        dl->AddRect(ImVec2(c.x - s * 0.26f, c.y - s * 0.18f), ImVec2(c.x + s * 0.26f, c.y + s * 0.38f), col, 2.0f, 0, t);
        dl->AddLine(ImVec2(c.x - s * 0.08f, c.y - s * 0.06f), ImVec2(c.x - s * 0.08f, c.y + s * 0.26f), col, t * 0.8f);
        dl->AddLine(ImVec2(c.x + s * 0.08f, c.y - s * 0.06f), ImVec2(c.x + s * 0.08f, c.y + s * 0.26f), col, t * 0.8f);
    } else if (icon == Icon::Close) {
        dl->AddLine(ImVec2(c.x - s * 0.28f, c.y - s * 0.28f), ImVec2(c.x + s * 0.28f, c.y + s * 0.28f), col, t);
        dl->AddLine(ImVec2(c.x + s * 0.28f, c.y - s * 0.28f), ImVec2(c.x - s * 0.28f, c.y + s * 0.28f), col, t);
    } else if (icon == Icon::Plus) {
        dl->AddLine(ImVec2(c.x - s * 0.30f, c.y), ImVec2(c.x + s * 0.30f, c.y), col, t);
        dl->AddLine(ImVec2(c.x, c.y - s * 0.30f), ImVec2(c.x, c.y + s * 0.30f), col, t);
    } else if (icon == Icon::MusicNote) {
        dl->AddCircleFilled(ImVec2(c.x - s * 0.16f, c.y + s * 0.24f), s * 0.16f, col, 16);
        dl->AddLine(ImVec2(c.x - s * 0.00f, c.y + s * 0.24f), ImVec2(c.x - s * 0.00f, c.y - s * 0.34f), col, t);
        dl->AddLine(ImVec2(c.x - s * 0.00f, c.y - s * 0.34f), ImVec2(c.x + s * 0.30f, c.y - s * 0.22f), col, t);
        dl->AddLine(ImVec2(c.x + s * 0.30f, c.y - s * 0.22f), ImVec2(c.x + s * 0.30f, c.y + s * 0.06f), col, t);
    }
}

bool iconButton(const char* id, Icon icon, float size, const char* tooltip, bool active = false,
                const char* badge = nullptr, bool filled = false) {
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton("##ib", ImVec2(size, size));
    bool hovered = ImGui::IsItemHovered();
    bool held = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 c(p.x + size * 0.5f, p.y + size * 0.5f);
    if (active || hovered || held) {
        ImU32 bg = active ? IM_COL32(255, 204, 13, 38)
                          : (held ? IM_COL32(255, 255, 255, 30) : IM_COL32(255, 255, 255, 16));
        dl->AddCircleFilled(c, size * 0.45f, bg, 24);
    }
    ImU32 col = active ? kAccentU32 : (hovered ? kTextU32 : kMutedU32);
    drawIcon(dl, icon, c, size * 0.52f, col, filled, badge);
    if (hovered && tooltip && *tooltip) ImGui::SetTooltip("%s", tooltip);
    ImGui::PopID();
    return clicked;
}

bool primaryIconButton(const char* id, Icon icon, float size, const char* tooltip) {
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton("##pib", ImVec2(size, size));
    bool hovered = ImGui::IsItemHovered();
    bool held = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 c(p.x + size * 0.5f, p.y + size * 0.5f);
    dl->AddCircleFilled(ImVec2(c.x, c.y + 2.0f), size * 0.5f, IM_COL32(0, 0, 0, 90), 32);
    dl->AddCircleFilled(c, size * (held ? 0.45f : 0.48f), hovered ? kAccentHotU32 : kAccentU32, 32);
    drawIcon(dl, icon, c, size * 0.44f, kInkU32);
    if (hovered && tooltip && *tooltip) ImGui::SetTooltip("%s", tooltip);
    ImGui::PopID();
    return clicked;
}

void drawCoverImage(ImageCache& cache, const std::string& url, ImVec2 p, float size, float rounding = 8.0f,
                    bool allowLoad = true) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (allowLoad && !url.empty()) cache.request(url);
    SDL_Texture* tex = url.empty() ? nullptr : cache.texture(url);
    ImVec2 b(p.x + size, p.y + size);
    if (tex) {
        dl->AddImageRounded(reinterpret_cast<ImTextureID>(tex), p, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE,
                            rounding);
    } else {
        dl->AddRectFilled(p, b, IM_COL32(30, 33, 42, 255), rounding);
        drawIcon(dl, Icon::MusicNote, ImVec2(p.x + size * 0.5f, p.y + size * 0.5f), size * 0.40f,
                 IM_COL32(92, 98, 116, 255));
    }
}

// Draws a clickable cover image with a placeholder while it downloads.
bool drawCover(ImageCache& cache, const std::string& url, float size, const char* id, float rounding = 8.0f,
               bool allowLoad = true) {
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##cover", ImVec2(size, size));
    bool clicked = ImGui::IsItemClicked();
    bool hovered = ImGui::IsItemHovered();
    drawCoverImage(cache, url, p, size, rounding, allowLoad);
    if (hovered)
        ImGui::GetWindowDrawList()->AddRect(p, ImVec2(p.x + size, p.y + size), kAccentU32, rounding, 0, 2.0f);
    ImGui::PopID();
    return clicked;
}

void drawPanelBg(ImVec2 a, ImVec2 b, float rounding = 12.0f) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilledMultiColor(a, b, IM_COL32(28, 30, 40, 255), IM_COL32(24, 26, 35, 255),
                                IM_COL32(18, 20, 28, 255), IM_COL32(21, 23, 31, 255));
    dl->AddRect(a, b, IM_COL32(255, 255, 255, 16), rounding, 0, 1.0f);
}

} // namespace

App::App() = default;

App::~App() {
    if (audio_.ready()) audio_.unload();
    images_.reset();
    if (controller_) SDL_GameControllerClose(controller_);
    if (renderer_) {
        ImGui_ImplSDLRenderer2_Shutdown();
        ImGui_ImplSDL2_Shutdown();
        ImGui::DestroyContext();
        SDL_DestroyRenderer(renderer_);
    }
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
}

bool App::init(std::string* error) {
    std::fprintf(stderr, "init: SDL %d.%d.%d\n", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_PATCHLEVEL);
    if (char* base = SDL_GetBasePath()) {
        std::fprintf(stderr, "init: base path %s\n", base);
        SDL_free(base);
    } else {
        std::fprintf(stderr, "init: base path unavailable\n");
    }
    ensureAudioSessionEnv();

    // Video and the timer are mandatory; audio and the gamepad are optional.
    // Folding everything into one SDL_Init makes a missing audio device abort
    // the whole app.
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        std::fprintf(stderr, "init: SDL_Init(video) failed: %s\n", SDL_GetError());
        if (error) *error = SDL_GetError();
        return false;
    }
    std::fprintf(stderr, "init: video subsystem ready\n");
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "init: gamecontroller unavailable: %s\n", SDL_GetError());
    } else {
        std::fprintf(stderr, "init: gamecontroller ready\n");
    }
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        std::fprintf(stderr, "init: audio subsystem unavailable: %s\n", SDL_GetError());
    } else {
        std::fprintf(stderr, "init: audio subsystem ready\n");
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    window_ = SDL_CreateWindow("YaMusic C++", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 840,
                               SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window_) {
        std::fprintf(stderr, "init: SDL_CreateWindow failed: %s\n", SDL_GetError());
        if (error) *error = SDL_GetError();
        return false;
    }
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window_, &width, &height);
    std::fprintf(stderr, "init: window %dx%d\n", width, height);
    renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer_) {
        std::fprintf(stderr, "init: accelerated renderer failed (%s), trying software\n", SDL_GetError());
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer_) {
        std::fprintf(stderr, "init: SDL_CreateRenderer failed: %s\n", SDL_GetError());
        if (error) *error = SDL_GetError();
        return false;
    }
    SDL_RendererInfo info{};
    if (SDL_GetRendererInfo(renderer_, &info) == 0) {
        std::fprintf(stderr, "init: renderer %s\n", info.name ? info.name : "?");
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
#if defined(__PROSPERO__)
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
#endif
    io.IniFilename = nullptr;
    ImGui_ImplSDL2_InitForSDLRenderer(window_, renderer_);
    ImGui_ImplSDLRenderer2_Init(renderer_);

    // Open the first available controller so the PS5 build can be driven with
    // the DualSense without a mouse or keyboard.
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (!SDL_IsGameController(i)) continue;
        controller_ = SDL_GameControllerOpen(i);
        if (controller_) break;
    }
    padCursorX_ = 640.0f;
    padCursorY_ = 420.0f;
#if defined(__PROSPERO__)
    SDL_ShowCursor(SDL_DISABLE);
#endif

    setupStyle();
    loadFonts();
    std::fprintf(stderr, "init: fonts loaded\n");

    images_ = std::make_unique<ImageCache>(renderer_);
    std::fprintf(stderr, "init: image cache ready\n");
    config_ = Config::load();
    std::fprintf(stderr, "init: config loaded, token %s\n", config_.token.empty() ? "missing" : "present");
    if (const char* envToken = std::getenv("YAMUSIC_TOKEN"); envToken && *envToken) config_.token = envToken;
    client_.setToken(config_.token);
    client_.setUid(config_.uid);
    client_.setNonPlusMode(config_.nonPlusMode);
    userName_ = config_.userName;
    std::strncpy(login_.token, config_.token.c_str(), sizeof(login_.token) - 1);

    audioReady_ = audio_.init(&audioError_);
    audio_.setVolume(config_.volume);
    std::fprintf(stderr, "init: audio %s%s%s\n", audioReady_ ? "ready" : "unavailable",
                 audioReady_ ? "" : ": ", audioReady_ ? "" : audioError_.c_str());
    loadOffline();

    const char* envDiscord = std::getenv("YAMUSIC_DISCORD_CLIENT_ID");
    std::string discordId = config_.discordClientId;
    if (discordId.empty() && envDiscord && *envDiscord) discordId = envDiscord;
    if (config_.discordRpcEnabled && validDiscordClientId(discordId)) {
        discordRpc_.setClientId(discordId);
        discordRpc_.setEnabled(true);
        std::fprintf(stderr, "init: discord rich presence enabled (app id %s)\n", discordId.c_str());
        updateDiscordPresence(true);
    } else if (config_.discordRpcEnabled) {
        std::fprintf(stderr, "init: discord rich presence requested but no valid application id is configured\n");
    }
    std::fprintf(stderr, "init: offline library loaded (%zu tracks)\n", offline_.size());
    if (audioReady_) {
        std::fprintf(stderr, "yamusic: audio ready\n");
    } else {
        std::fprintf(stderr, "yamusic: audio unavailable: %s\n", audioError_.c_str());
    }

    if (const char* shot = std::getenv("YAMUSIC_SCREENSHOT"); shot && *shot) screenshotPath_ = shot;
    if (const char* frame = std::getenv("YAMUSIC_SCREENSHOT_FRAME"); frame && *frame) {
        int value = std::atoi(frame);
        if (value > 0) screenshotFrame_ = value;
    }
    if (const char* at = std::getenv("YAMUSIC_DEMO_LYRICS_AT"); at && *at) {
        double value = std::atof(at);
        if (value >= 0.0) demoLyricsAtMs_ = value * 1000.0;
    }

    if (std::getenv("YAMUSIC_SELF_TEST")) {
        selfTest_ = true;
        selfTestFrames_ = 0;
    }

    if (const char* demo = std::getenv("YAMUSIC_DEMO"); demo && *demo) {
        setupDemo();
        initialized_ = true;
        return true;
    }

    if (!config_.token.empty()) {
        loggedIn_ = true;
        view_ = View::Search;
        validateSession();
    } else {
        view_ = View::Login;
    }
    initialized_ = true;
    return true;
}

void App::setupStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 10.0f;
    style.FrameRounding = 8.0f;
    style.PopupRounding = 10.0f;
    style.ScrollbarRounding = 8.0f;
    style.GrabRounding = 8.0f;
    style.TabRounding = 8.0f;
    style.WindowPadding = ImVec2(14, 14);
    style.FramePadding = ImVec2(12, 8);
    style.ItemSpacing = ImVec2(10, 8);
    style.ItemInnerSpacing = ImVec2(8, 6);
    style.ScrollbarSize = 11.0f;
    style.GrabMinSize = 10.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 0.0f;
    style.FrameBorderSize = 0.0f;
    style.PopupBorderSize = 1.0f;
    style.AntiAliasedLines = true;
    style.AntiAliasedFill = true;

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = ImVec4(0.92f, 0.93f, 0.96f, 1.0f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.58f, 0.65f, 1.0f);
    c[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.062f, 0.082f, 1.0f);
    c[ImGuiCol_ChildBg] = ImVec4(0.075f, 0.083f, 0.108f, 1.0f);
    c[ImGuiCol_PopupBg] = ImVec4(0.10f, 0.11f, 0.14f, 0.98f);
    c[ImGuiCol_Border] = ImVec4(1.0f, 1.0f, 1.0f, 0.06f);
    c[ImGuiCol_FrameBg] = ImVec4(0.13f, 0.14f, 0.18f, 1.0f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.18f, 0.19f, 0.24f, 1.0f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.22f, 0.23f, 0.29f, 1.0f);
    c[ImGuiCol_TitleBg] = ImVec4(0.05f, 0.06f, 0.08f, 1.0f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.07f, 0.08f, 0.10f, 1.0f);
    c[ImGuiCol_Button] = ImVec4(0.15f, 0.16f, 0.20f, 1.0f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.24f, 0.25f, 0.31f, 1.0f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.30f, 0.31f, 0.38f, 1.0f);
    c[ImGuiCol_Header] = ImVec4(1.0f, 0.80f, 0.05f, 0.20f);
    c[ImGuiCol_HeaderHovered] = ImVec4(1.0f, 0.80f, 0.05f, 0.28f);
    c[ImGuiCol_HeaderActive] = ImVec4(1.0f, 0.80f, 0.05f, 0.36f);
    c[ImGuiCol_SliderGrab] = kAccent;
    c[ImGuiCol_SliderGrabActive] = kAccentDim;
    c[ImGuiCol_CheckMark] = kAccent;
    c[ImGuiCol_Separator] = ImVec4(1.0f, 1.0f, 1.0f, 0.08f);
    c[ImGuiCol_Tab] = ImVec4(0.12f, 0.13f, 0.17f, 1.0f);
    c[ImGuiCol_TabHovered] = ImVec4(1.0f, 0.80f, 0.05f, 0.35f);
    c[ImGuiCol_TabSelected] = ImVec4(1.0f, 0.80f, 0.05f, 0.25f);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(1.0f, 1.0f, 1.0f, 0.15f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1.0f, 1.0f, 1.0f, 0.25f);
    c[ImGuiCol_NavHighlight] = kAccent;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.02f, 0.02f, 0.03f, 0.72f);
}

void App::loadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    std::string packaged = assetPath("fonts/DejaVuSans.ttf");
    std::fprintf(stderr, "init: font asset '%s'\n", packaged.empty() ? "(not found)" : packaged.c_str());
    std::vector<std::string> candidates;
    if (!packaged.empty()) candidates.push_back(packaged);
    candidates.push_back("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    candidates.push_back("/usr/share/fonts/truetype/lato/Lato-Regular.ttf");
    candidates.push_back("/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf");
    std::string fontPath;
    for (const auto& p : candidates) {
        if (std::filesystem::exists(p)) {
            fontPath = p;
            break;
        }
    }
    std::fprintf(stderr, "init: using font '%s'\n", fontPath.empty() ? "(default)" : fontPath.c_str());
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.PixelSnapH = true;
    const ImWchar* ranges = io.Fonts->GetGlyphRangesCyrillic();
    if (!fontPath.empty()) {
        fontSmall_ = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), 15.0f, &cfg, ranges);
        fontRegular_ = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), 18.0f, &cfg, ranges);
        fontBig_ = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), 24.0f, &cfg, ranges);
        fontHuge_ = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), 36.0f, &cfg, ranges);
    }
    if (!fontRegular_) fontRegular_ = io.Fonts->AddFontDefault();
    if (!fontSmall_) fontSmall_ = fontRegular_;
    if (!fontBig_) fontBig_ = fontRegular_;
    if (!fontHuge_) fontHuge_ = fontBig_;
}

void App::run() {
    while (running_) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) handleEvent(event);

        async_.poll();
        images_->update();
        if (audio_.justFinished() && !queue_.empty()) handleTrackFinished();

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        updateGamepad();
        ImGui::NewFrame();

        frame();
        drawGamepadCursor();

        ImGui::Render();
        SDL_SetRenderDrawColor(renderer_, 14, 16, 21, 255);
        SDL_RenderClear(renderer_);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer_);
        SDL_RenderPresent(renderer_);

        if (!screenshotPath_.empty() && selfTestFrames_ == screenshotFrame_) saveScreenshot(screenshotPath_);
        if (selfTest_ && ++selfTestFrames_ > 120) running_ = false;
    }
}

void App::setupDemo() {
    demo_ = true;
    demoLyricsStart_ = ImGui::GetTime();
    loggedIn_ = true;
    userName_ = "Demo Listener";
    view_ = View::Search;

    auto artist = [](long long id, const std::string& name) {
        Artist a;
        a.id = id;
        a.name = name;
        return a;
    };
    auto album = [&](long long id, const std::string& title, const std::string& artistName, int year) {
        Album a;
        a.id = id;
        a.title = title;
        a.year = year;
        a.artists = {artist(id * 10, artistName)};
        a.trackCount = 10;
        return a;
    };
    auto track = [&](long long id, const std::string& title, const std::string& artistName, int seconds,
                     long long albumId, const std::string& albumTitle) {
        Track t;
        t.id = id;
        t.title = title;
        t.artists = {artist(id * 10 + 1, artistName)};
        t.albums = {album(albumId, albumTitle, artistName, 2013)};
        t.albumId = static_cast<int>(albumId);
        t.durationMs = seconds * 1000;
        t.available = true;
        return t;
    };

    std::vector<Track> tracks = {
        track(1, "Get Lucky", "Daft Punk", 369, 101, "Random Access Memories"),
        track(2, "Instant Crush", "Daft Punk", 337, 101, "Random Access Memories"),
        track(3, "Lose Yourself to Dance", "Daft Punk", 353, 101, "Random Access Memories"),
        track(4, "Doin' It Right", "Daft Punk", 251, 101, "Random Access Memories"),
        track(5, "Harder, Better, Faster, Stronger", "Daft Punk", 224, 102, "Discovery"),
        track(6, "One More Time", "Daft Punk", 320, 102, "Discovery"),
        track(7, "Digital Love", "Daft Punk", 301, 102, "Discovery"),
        track(8, "Around the World", "Daft Punk", 429, 103, "Homework"),
    };
    search_.text = "daft punk";
    search_.tracks = tracks;
    auto ram = album(101, "Random Access Memories", "Daft Punk", 2013);
    auto discovery = album(102, "Discovery", "Daft Punk", 2001);
    auto homework = album(103, "Homework", "Daft Punk", 1997);
    search_.albums = {ram, discovery, homework};
    search_.artists = {artist(10, "Daft Punk"), artist(11, "Daft Punk Tribute"), artist(12, "Justice")};
    for (int i = 1; i <= 6; ++i) {
        Playlist p;
        p.uid = 1;
        p.kind = i;
        p.title = i == 1 ? "Late night drive" : i == 2 ? "French house" : "Playlist " + std::to_string(i);
        p.ownerName = "Demo Listener";
        p.trackCount = 12 + i;
        p.description = "A demo playlist used to preview the interface.";
        search_.playlists.push_back(p);
        playlists_.push_back(p);
    }
    searchDone_ = true;
    searchTab_ = 0;
    liked_ = tracks;
    likedLoaded_ = true;
    for (const auto& t : liked_) likedIds_.insert(std::to_string(t.id));
    playlistsLoaded_ = true;

    queue_ = tracks;
    queueIndex_ = 0;
    waveSessionId_ = "demo-session";
    waveBatchId_ = "demo-batch";

    detail_.kind = Detail::Album;
    detail_.albumId = 101;
    detail_.title = ram.title;
    detail_.subtitle = "Daft Punk  ·  2013";
    detail_.tracks = tracks;
    detail_.albums = {ram, discovery, homework};
    detail_.loaded = true;

    const char* viewName = std::getenv("YAMUSIC_DEMO_VIEW");
    std::string v = viewName ? viewName : "search";
    if (v == "liked") view_ = View::Liked;
    else if (v == "playlists") view_ = View::Playlists;
    else if (v == "album") view_ = View::AlbumDetail;
    else if (v == "artist") {
        detail_.kind = Detail::Artist;
        detail_.title = "Daft Punk";
        detail_.subtitle = "Artist";
        view_ = View::ArtistDetail;
    } else if (v == "wave") view_ = View::Wave;
    else if (v == "settings") view_ = View::Settings;
    else if (v == "downloads") {
        offline_ = tracks;
        for (const auto& t : offline_) offlineIds_.insert(std::to_string(t.id));
        view_ = View::Downloads;
    }

    if (const char* open = std::getenv("YAMUSIC_DEMO_OPEN"); open && *open) {
        std::string panel = open;
        if (panel == "nowplaying") showNowPlaying_ = true;
        else if (panel == "queue") showQueue_ = true;
        else if (panel == "lyrics") {
            showLyrics_ = true;
            lyricsTitle_ = "Daft Punk  ·  Get Lucky";
            lyricsText_ = "Like the legend of the phoenix\nAll ends with beginnings\nWhat keeps the planet spinning\nThe force from the beginning\n\nWe've come too far\nTo give up who we are\nSo let's raise the bar\nAnd our cups to the stars";
            lyricsLines_ = {
                {270, "Get lucky, to get lucky, to get lucky"},
                {7150, "Like the legend of the phoenix"},
                {11340, "All ends with beginnings"},
                {15310, "What keeps the planet spinning?"},
                {19550, "The force of love beginning"},
                {24200, "We've come too far"},
                {27800, "To give up who we are"},
                {31400, "So let's raise the bar"},
                {35000, "And our cups to the stars"},
            };
        }
    }
}

void App::saveScreenshot(const std::string& path) {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    if (w <= 0 || h <= 0) return;
    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!surface) return;
    if (SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_ARGB8888, surface->pixels, surface->pitch) == 0)
        SDL_SaveBMP(surface, path.c_str());
    SDL_FreeSurface(surface);
}

void App::handleEvent(const SDL_Event& event) {
    ImGui_ImplSDL2_ProcessEvent(&event);
    if (event.type == SDL_QUIT) running_ = false;
    if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE &&
        event.window.windowID == SDL_GetWindowID(window_))
        running_ = false;
    if (event.type == SDL_MOUSEMOTION) padActive_ = false;
    if (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE) {
        if (showLyrics_) showLyrics_ = false;
        else if (showNowPlaying_) showNowPlaying_ = false;
        else if (showQueue_) showQueue_ = false;
    }

    if (event.type == SDL_CONTROLLERDEVICEADDED && !controller_) {
        controller_ = SDL_GameControllerOpen(event.cdevice.which);
        if (controller_) {
            SDL_GameControllerEventState(SDL_ENABLE);
            lastPadInput_ = SDL_GetTicks64();
            padActive_ = true;
        }
    } else if (event.type == SDL_CONTROLLERDEVICEREMOVED && controller_) {
        SDL_Joystick* joystick = SDL_GameControllerGetJoystick(controller_);
        if (SDL_JoystickInstanceID(joystick) == event.cdevice.which) {
            SDL_GameControllerClose(controller_);
            controller_ = nullptr;
            padActive_ = false;
        }
    } else if (event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_CONTROLLERBUTTONUP) {
        const bool down = event.type == SDL_CONTROLLERBUTTONDOWN;
        lastPadInput_ = SDL_GetTicks64();
        padActive_ = true;
        switch (event.cbutton.button) {
        case SDL_CONTROLLER_BUTTON_A:
            if (down) padClickPending_ = true;
            else padClickReleasePending_ = true;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            if (down) padCursorX_ -= 28.0f;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            if (down) padCursorX_ += 28.0f;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            if (down) padCursorY_ -= 28.0f;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            if (down) padCursorY_ += 28.0f;
            break;
        case SDL_CONTROLLER_BUTTON_B:
            if (!down) break;
            if (showLyrics_) showLyrics_ = false;
            else if (showNowPlaying_) showNowPlaying_ = false;
            else if (showQueue_) showQueue_ = false;
            else if (view_ != View::Search && view_ != View::Login) view_ = View::Search;
            break;
        case SDL_CONTROLLER_BUTTON_X:
            if (!down) break;
            if (showLyrics_) {
                showLyrics_ = false;
            } else if (queueIndex_ >= 0 && queueIndex_ < static_cast<int>(queue_.size())) {
                openLyrics(queue_[queueIndex_]);
            } else {
                showLyrics_ = true;
            }
            break;
        case SDL_CONTROLLER_BUTTON_Y:
            if (down) showQueue_ = !showQueue_;
            break;
        case SDL_CONTROLLER_BUTTON_START:
            if (down) togglePlayPause();
            break;
        case SDL_CONTROLLER_BUTTON_BACK:
            if (down) view_ = View::Settings;
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
            if (down) prevTrack();
            break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
            if (down) nextTrack();
            break;
        default:
            break;
        }
    }
}

void App::updateGamepad() {
    ImGuiIO& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return;
    if (padCursorX_ < 0) padCursorX_ = io.DisplaySize.x * 0.5f;
    if (padCursorY_ < 0) padCursorY_ = io.DisplaySize.y * 0.5f;

    if (controller_) {
        auto axis = [&](SDL_GameControllerAxis a) {
            return SDL_GameControllerGetAxis(controller_, a) / 32767.0f;
        };
        float dt = io.DeltaTime;
        if (dt <= 0.0f || dt > 0.1f) dt = 1.0f / 60.0f;
        const float lx = axis(SDL_CONTROLLER_AXIS_LEFTX);
        const float ly = axis(SDL_CONTROLLER_AXIS_LEFTY);
        const float rx = axis(SDL_CONTROLLER_AXIS_RIGHTX);
        const float ry = axis(SDL_CONTROLLER_AXIS_RIGHTY);
        const float dead = 0.18f;
        if (std::fabs(lx) > dead || std::fabs(ly) > dead) {
            padCursorX_ += lx * 760.0f * dt;
            padCursorY_ += ly * 760.0f * dt;
            lastPadInput_ = SDL_GetTicks64();
            padActive_ = true;
        }
        if (std::fabs(rx) > 0.35f || std::fabs(ry) > 0.35f) {
            io.AddMouseWheelEvent(std::fabs(rx) > 0.35f ? -rx * 0.6f : 0.0f, -ry * 0.6f);
            lastPadInput_ = SDL_GetTicks64();
            padActive_ = true;
        }
    }

    padCursorX_ = std::clamp(padCursorX_, 0.0f, io.DisplaySize.x - 1.0f);
    padCursorY_ = std::clamp(padCursorY_, 0.0f, io.DisplaySize.y - 1.0f);

    const bool recent = SDL_GetTicks64() - lastPadInput_ < 5000;
    if (!padActive_ || !recent) return;

    // Feed the virtual pointer into ImGui only after the SDL backend has
    // published its own mouse position, so the controller wins on PS5.
    io.AddMousePosEvent(padCursorX_, padCursorY_);
    if (padClickPending_) {
        io.AddMouseButtonEvent(0, true);
        padClickPending_ = false;
    }
    if (padClickReleasePending_) {
        io.AddMouseButtonEvent(0, false);
        padClickReleasePending_ = false;
    }
}

void App::drawGamepadCursor() {
    if (!padActive_ || SDL_GetTicks64() - lastPadInput_ >= 5000) return;
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const ImVec2 p(padCursorX_, padCursorY_);
    draw->AddCircleFilled(p, 6.0f, IM_COL32(255, 255, 255, 235), 24);
    draw->AddCircle(p, 11.0f, kAccentU32, 28, 2.0f);
}

void App::frame() {
    ImGuiIO& io = ImGui::GetIO();
    if (!loggedIn_) {
        pollDeviceLogin();
        drawLogin();
        drawToast();
        return;
    }

    if (!io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) togglePlayPause();
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false) && (io.KeyCtrl)) nextTrack();
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false) && (io.KeyCtrl)) prevTrack();
    }

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##root", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();

    const float playerH = kPlayerH;
    float contentH = ImGui::GetContentRegionAvail().y - playerH;
    if (contentH < 100) contentH = 100;

    drawSidebar(contentH);
    ImGui::SameLine(kSidebarW, 0);
    ImGui::BeginChild("##content", ImVec2(0, contentH), 0, ImGuiWindowFlags_NoScrollbar);
    drawContent();
    ImGui::EndChild();

    drawPlayer(playerH);
    ImGui::End();

    if (showNowPlaying_) drawNowPlaying();
    if (showLyrics_) drawLyricsWindow();
    if (showQueue_) drawQueuePanel();
    drawToast();
    discordRpc_.tick(static_cast<double>(SDL_GetTicks64()) / 1000.0);
    static double nextDiscordRefresh = 0.0;
    const double nowSec = static_cast<double>(SDL_GetTicks64()) / 1000.0;
    if (nowSec >= nextDiscordRefresh) {
        nextDiscordRefresh = nowSec + 15.0;
        if (config_.discordRpcEnabled) updateDiscordPresence(false);
    }
}

// ------------------------------------------------------------------ login

void App::drawLogin() {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##loginRoot", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoSavedSettings);
    float cardW = 540.0f;
    float cardH = 560.0f;
    ImGui::SetCursorPos(ImVec2((io.DisplaySize.x - cardW) * 0.5f, (io.DisplaySize.y - cardH) * 0.5f));
    ImGui::BeginChild("##card", ImVec2(cardW, cardH), 0, ImGuiWindowFlags_NoScrollbar);

    ImGui::PushFont(fontHuge_);
    ImGui::TextColored(kAccent, "YaMusic");
    ImGui::SameLine(0, 8);
    ImGui::TextUnformatted("C++");
    ImGui::PopFont();
    ImGui::TextDisabled("Unofficial Yandex Music client, ported to pure C++");
    ImGui::Dummy(ImVec2(0, 12));

    auto tabButton = [&](const char* label, int index) {
        if (login_.tab == index) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.0f, 0.80f, 0.05f, 0.22f));
            ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
        }
        if (ImGui::Button(label)) login_.tab = index;
        if (login_.tab == index) ImGui::PopStyleColor(2);
    };
    tabButton("Device code", 0);
    ImGui::SameLine();
    tabButton("Phone & password", 1);
    ImGui::SameLine();
    tabButton("Paste token", 2);
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 6));

    if (login_.tab == 0) {
        ImGui::TextWrapped("Sign in on Yandex using your phone number. We will give you a short code: open the "
                           "link below, confirm the login, and this window will finish automatically.");
        ImGui::Dummy(ImVec2(0, 8));
        if (!login_.codeRequested) {
            if (login_.requestInFlight) {
                ImGui::TextDisabled("Requesting code...");
            } else if (ImGui::Button("Get login code", ImVec2(220, 38))) {
                beginDeviceLogin();
            }
        } else {
            ImGui::TextDisabled("Your code:");
            ImGui::PushFont(fontHuge_);
            ImGui::TextColored(kAccent, "%s", login_.device.userCode.c_str());
            ImGui::PopFont();
            ImGui::TextWrapped("%s", login_.device.verificationUrl.c_str());
            if (ImGui::Button("Open browser")) SDL_OpenURL(login_.device.verificationUrl.c_str());
            ImGui::SameLine();
            if (ImGui::Button("Copy code")) ImGui::SetClipboardText(login_.device.userCode.c_str());
            ImGui::SameLine();
            if (ImGui::Button("Copy link")) ImGui::SetClipboardText(login_.device.verificationUrl.c_str());
            ImGui::Dummy(ImVec2(0, 8));
            if (login_.polling) {
                ImGui::TextDisabled("Waiting for confirmation...");
                if (ImGui::Button("Cancel")) {
                    login_.polling = false;
                    login_.info = "Login cancelled";
                }
            } else {
                if (ImGui::Button("Request a new code")) beginDeviceLogin();
            }
        }
    } else if (login_.tab == 1) {
        ImGui::TextWrapped("Use the phone number linked to your Yandex account (or an email) and your password. "
                           "If Yandex rejects password login, use the device code flow instead.");
        ImGui::Dummy(ImVec2(0, 6));
        ImGui::TextDisabled("Phone or email");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##phone", login_.phone, sizeof(login_.phone));
        ImGui::TextDisabled("Password");
        ImGui::SetNextItemWidth(-1);
        bool passwordEnter = ImGui::InputText("##password", login_.password, sizeof(login_.password),
                                              ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(0, 6));
        if (ImGui::Button("Sign in", ImVec2(160, 38)) || passwordEnter) {
            std::string phone = trim(login_.phone);
            std::string password = login_.password;
            if (phone.empty() || password.empty()) {
                login_.error = "Enter both phone/email and password";
            } else {
                login_.error.clear();
                login_.info = "Signing in...";
                auto token = std::make_shared<OAuthToken>();
                auto errorText = std::make_shared<std::string>();
                async_.run(
                    [this, phone, password, token, errorText] {
                        try {
                            *token = client_.signInWithPassword(phone, password);
                        } catch (const std::exception& e) {
                            *errorText = e.what();
                        }
                    },
                    [this, token, errorText] {
                        if (!errorText->empty()) {
                            login_.error = "Sign in failed: " + *errorText;
                            login_.info.clear();
                            return;
                        }
                        login_.info.clear();
                        completeLogin(token->accessToken);
                    });
            }
        }
    } else {
        ImGui::TextWrapped("Already have an OAuth token? Paste it here. You can obtain one with the device code "
                           "flow or the official Yandex Music app.");
        ImGui::Dummy(ImVec2(0, 6));
        ImGui::SetNextItemWidth(-1);
        bool tokenEnter = ImGui::InputText("##token", login_.token, sizeof(login_.token),
                                           ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(0, 6));
        if (ImGui::Button("Use token", ImVec2(160, 38)) || tokenEnter) {
            std::string t = trim(login_.token);
            if (t.empty()) login_.error = "Token is empty";
            else {
                login_.error.clear();
                completeLogin(t);
            }
        }
    }

    if (!login_.error.empty()) {
        ImGui::Dummy(ImVec2(0, 8));
        ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.42f, 1.0f), "%s", login_.error.c_str());
    } else if (!login_.info.empty()) {
        ImGui::Dummy(ImVec2(0, 8));
        ImGui::TextDisabled("%s", login_.info.c_str());
    }

    ImGui::Dummy(ImVec2(0, 10));
    ImGui::Separator();
    ImGui::TextDisabled("Token is stored locally in %s", Config::defaultPath().c_str());

    ImGui::EndChild();
    ImGui::End();
}

void App::beginDeviceLogin() {
    if (login_.requestInFlight) return;
    login_.requestInFlight = true;
    login_.error.clear();
    login_.info = "Requesting code...";
    // The generic runner cannot propagate values, so pass a shared pointer through.
    auto shared = std::make_shared<DeviceCode>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, shared, errorText] {
            try {
                *shared = client_.requestDeviceCode();
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, shared, errorText] {
            login_.requestInFlight = false;
            if (!errorText->empty()) {
                login_.error = "Could not get code: " + *errorText;
                login_.info.clear();
                return;
            }
            login_.device = *shared;
            login_.codeRequested = true;
            login_.polling = true;
            login_.nextPoll = ImGui::GetTime() + std::max(1, login_.device.interval);
            login_.info = "Waiting for confirmation...";
        });
}

void App::pollDeviceLogin() {
    if (!login_.polling || login_.pollInFlight || !login_.codeRequested) return;
    double now = ImGui::GetTime();
    if (now < login_.nextPoll) return;
    login_.pollInFlight = true;
    std::string deviceCode = login_.device.deviceCode;
    auto token = std::make_shared<std::optional<OAuthToken>>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, deviceCode, token, errorText] {
            try {
                *token = client_.pollDeviceToken(deviceCode);
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, token, errorText] {
            login_.pollInFlight = false;
            if (!errorText->empty()) {
                login_.polling = false;
                login_.error = "Login failed: " + *errorText;
                return;
            }
            if (*token) {
                login_.polling = false;
                login_.info.clear();
                completeLogin((*token)->accessToken);
            } else {
                login_.nextPoll = ImGui::GetTime() + std::max(1, login_.device.interval);
            }
        });
}

void App::completeLogin(const std::string& token) {
    config_.token = token;
    config_.save();
    client_.setToken(token);
    loggedIn_ = true;
    view_ = View::Search;
    searchDone_ = false;
    detail_ = Detail{};
    queue_.clear();
    queueIndex_ = -1;
    likedLoaded_ = false;
    playlistsLoaded_ = false;
    sessionRetries_ = 0;
    validateSession();
}

void App::validateSession() {
    if (sessionValidating_) return;
    sessionValidating_ = true;
    auto status = std::make_shared<Status>();
    auto errorText = std::make_shared<std::string>();
    auto errorStatus = std::make_shared<int>(0);
    async_.run(
        [this, status, errorText, errorStatus] {
            try {
                *status = client_.init();
            } catch (const ApiError& e) {
                *errorText = e.what();
                *errorStatus = e.status();
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, status, errorText, errorStatus] {
            sessionValidating_ = false;
            if (!errorText->empty()) {
                if (*errorStatus == 401 || *errorStatus == 403) {
                    sessionRetries_ = 0;
                    logout();
                    setToast("Session expired, please log in again", true);
                } else if (*errorStatus == 0 && sessionRetries_ < 3) {
                    // The token is fine but the network/TLS handshake failed.
                    // Retry a few times before bothering the user.
                    ++sessionRetries_;
                    setToast("Connection problem, retrying...");
                    validateSession();
                } else {
                    setToast("Could not contact Yandex Music: " + *errorText, true);
                }
                return;
            }
            sessionRetries_ = 0;
            // accountStatus updates hasPlus(); Non-Plus is always effective for
            // accounts without a full-tracks permission.
            client_.setNonPlusMode(config_.nonPlusMode);
            if (status->account) {
                userName_ = status->account->displayName;
                if (userName_.empty()) userName_ = status->account->login;
            }
            if (client_.uid() != 0) config_.uid = client_.uid();
            config_.userName = userName_;
            config_.save();
            setToast("Signed in" + (userName_.empty() ? std::string() : " as " + userName_));
            if (!likedLoaded_ && !likedLoading_) loadLiked();
            if (!playlistsLoaded_ && !playlistsLoading_) loadPlaylists();
        });
}

void App::logout() {
    config_.token.clear();
    config_.uid = 0;
    config_.userName.clear();
    config_.save();
    client_.setToken({});
    client_.setUid(0);
    loggedIn_ = false;
    sessionValidating_ = false;
    sessionRetries_ = 0;
    view_ = View::Login;
    login_.codeRequested = false;
    login_.polling = false;
    login_.device = DeviceCode{};
    login_.error.clear();
    login_.info.clear();
    queue_.clear();
    queueIndex_ = -1;
    liked_.clear();
    likedIds_.clear();
    playlists_.clear();
    likedLoaded_ = playlistsLoaded_ = false;
    detail_ = Detail{};
    showNowPlaying_ = false;
    showLyrics_ = false;
    lyricsText_.clear();
    lyricsError_.clear();
    repeatCount_ = 0;
    audio_.unload();
    if (images_) images_->clear();
}

// ------------------------------------------------------------------- shell

void App::drawSidebar(float height) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.045f, 0.050f, 0.068f, 1.0f));
    ImGui::BeginChild("##sidebar", ImVec2(kSidebarW, height), 0, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::Dummy(ImVec2(0, 6));
    ImVec2 brand = ImGui::GetCursorScreenPos();
    ImVec2 logo(brand.x + 16, brand.y + 2);
    dl->AddRectFilled(logo, ImVec2(logo.x + 38, logo.y + 38), kAccentU32, 12.0f);
    drawIcon(dl, Icon::MusicNote, ImVec2(logo.x + 19, logo.y + 19), 22.0f, kInkU32);
    dl->AddText(fontBig_, fontBig_->LegacySize, ImVec2(logo.x + 50, logo.y - 1), kTextU32, "YaMusic");
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 0.86f, ImVec2(logo.x + 50, logo.y + 27),
                IM_COL32(122, 128, 145, 255), "C++ edition");
    ImGui::Dummy(ImVec2(0, 52));

    ImGui::SetCursorPosX(18);
    ImGui::TextDisabled("LIBRARY");
    ImGui::Dummy(ImVec2(0, 2));

    auto nav = [&](Icon icon, const char* label, View view) {
        ImGui::PushID(label);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        bool selected = view_ == view;
        bool clicked = ImGui::InvisibleButton("##nav", ImVec2(w, 38));
        bool hovered = ImGui::IsItemHovered();
        ImDrawList* list = ImGui::GetWindowDrawList();
        if (selected)
            list->AddRectFilled(p, ImVec2(p.x + w, p.y + 38), IM_COL32(255, 204, 13, 26), 9.0f);
        else if (hovered)
            list->AddRectFilled(p, ImVec2(p.x + w, p.y + 38), IM_COL32(255, 255, 255, 12), 9.0f);
        if (selected)
            list->AddRectFilled(ImVec2(p.x + 2, p.y + 10), ImVec2(p.x + 5, p.y + 28), kAccentU32, 2.0f);
        drawIcon(list, icon, ImVec2(p.x + 22, p.y + 19), 19.0f, selected || hovered ? kAccentU32 : kMutedU32);
        float textY = p.y + (38.0f - ImGui::GetFontSize()) * 0.5f;
        list->AddText(ImVec2(p.x + 44, textY), selected ? kAccentU32 : (hovered ? kTextU32 : kMutedU32), label);
        if (clicked) {
            view_ = view;
            if (view == View::Liked && !likedLoaded_ && !likedLoading_) loadLiked();
            if (view == View::Playlists && !playlistsLoaded_ && !playlistsLoading_) loadPlaylists();
            if (view == View::Downloads) loadOffline();
        }
        ImGui::PopID();
    };

    nav(Icon::Search, "Search", View::Search);
    nav(Icon::Heart, "Liked tracks", View::Liked);
    nav(Icon::Queue, "My playlists", View::Playlists);
    std::string downloadsLabel = "Downloads";
    if (!offline_.empty()) downloadsLabel += " (" + std::to_string(offline_.size()) + ")";
    nav(Icon::Download, downloadsLabel.c_str(), View::Downloads);
    nav(Icon::MusicNote, "My Wave", View::Wave);
    nav(Icon::Volume, "Settings", View::Settings);

    float bottomY = std::max(ImGui::GetCursorPosY() + 12.0f, height - 128.0f);
    ImGui::SetCursorPosY(bottomY);
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::SetCursorPosX(18);
    ImGui::TextDisabled("SIGNED IN AS");
    ImGui::SetCursorPosX(18);
    ImGui::PushTextWrapPos(kSidebarW - 18.0f);
    ImGui::TextUnformatted(userName_.empty() ? "Yandex Music user" : userName_.c_str());
    ImGui::PopTextWrapPos();

    ImGui::SetCursorPosX(18);
    if (!audioReady_) {
        ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.5f, 1.0f), "Audio unavailable");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", audioError_.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Retry")) ensureAudio();
    } else {
        ImGui::TextDisabled("Audio ready");
    }
    ImGui::SetCursorPosX(18);
    if (ImGui::SmallButton("Log out")) logout();

    ImGui::EndChild();
}

void App::drawContent() {
    drawTopBar(ImGui::GetContentRegionAvail().x);
    ImGui::Dummy(ImVec2(0, 2));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::BeginChild("##scroll", ImVec2(0, 0), 0, ImGuiWindowFlags_None);
    switch (view_) {
        case View::Search: drawSearch(); break;
        case View::Liked: drawLiked(); break;
        case View::Playlists: drawPlaylists(); break;
        case View::Downloads: drawDownloads(); break;
        case View::PlaylistDetail:
        case View::AlbumDetail:
        case View::ArtistDetail: drawDetail(); break;
        case View::Wave: drawWave(); break;
        case View::Settings: drawSettings(); break;
        default: break;
    }
    ImGui::EndChild();
}

void App::drawTopBar(float width) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.0f);
    float buttonW = 42.0f;
    ImGui::SetNextItemWidth(std::max(140.0f, width - buttonW - ImGui::GetStyle().ItemSpacing.x));
    bool enter = ImGui::InputTextWithHint("##searchInput", "Search tracks, artists, albums, playlists...", searchBuf_,
                                          sizeof(searchBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopStyleVar();
    ImGui::SameLine();
    if (iconButton("##searchGo", Icon::Search, 36.0f, "Search")) enter = true;
    if (enter) doSearch();
    if (searching_) {
        ImGui::SameLine();
        ImGui::TextDisabled("searching...");
    }
}

// ------------------------------------------------------------------ search

void App::doSearch() {
    std::string text = trim(searchBuf_);
    if (text.empty()) return;
    view_ = View::Search;
    searchTab_ = 0;
    searching_ = true;
    searchDone_ = false;
    searchError_.clear();
    unsigned long long seq = ++searchSeq_;
    auto results = std::make_shared<SearchResults>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, text, results, errorText] {
            try {
                *results = client_.search(text, "all");
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, seq, results, errorText] {
            if (seq != searchSeq_) return;
            searching_ = false;
            searchDone_ = true;
            if (!errorText->empty()) searchError_ = *errorText;
            else search_ = *results;
        });
}

void App::drawSearch() {
    if (searching_ && !searchDone_) {
        ImGui::Dummy(ImVec2(0, 20));
        ImGui::TextDisabled("Searching Yandex Music...");
        return;
    }
    if (!searchError_.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "Search failed: %s", searchError_.c_str());
        return;
    }
    if (!searchDone_ && search_.tracks.empty()) {
        ImGui::Dummy(ImVec2(0, 12));
        ImGui::TextDisabled("Type something in the search box and press Enter.");
        ImGui::Dummy(ImVec2(0, 24));
        ImGui::TextColored(kAccent, "Tips");
        ImGui::BulletText("Search works for tracks, albums, artists and playlists.");
        ImGui::BulletText("Click a track row to start playing.");
        ImGui::BulletText("Click the cover in the player to open the now playing panel.");
        ImGui::BulletText("Right-click a row for like / play next / download actions.");
        return;
    }
    if (!search_.misspell.empty()) {
        ImGui::TextDisabled("Showing results for \"%s\"", search_.misspell.c_str());
    }

    auto tab = [&](const char* label, int index, size_t count) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%s (%zu)", label, count);
        if (searchTab_ == index) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.0f, 0.80f, 0.05f, 0.22f));
            ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
        }
        if (ImGui::Button(buf)) searchTab_ = index;
        if (searchTab_ == index) ImGui::PopStyleColor(2);
        ImGui::SameLine();
    };
    tab("Tracks", 0, search_.tracks.size());
    tab("Albums", 1, search_.albums.size());
    tab("Artists", 2, search_.artists.size());
    tab("Playlists", 3, search_.playlists.size());
    ImGui::NewLine();
    ImGui::Dummy(ImVec2(0, 4));

    if (searchTab_ == 0) {
        drawTrackList(search_.tracks, "searchTracks");
    } else if (searchTab_ == 1) {
        drawCardGrid(search_.albums, "searchAlbums");
    } else if (searchTab_ == 2) {
        if (search_.artists.empty()) ImGui::TextDisabled("No artists found.");
        for (size_t i = 0; i < search_.artists.size(); ++i) {
            const auto& artist = search_.artists[i];
            ImGui::PushID(static_cast<int>(i));
            ImVec2 start = ImGui::GetCursorScreenPos();
            float width = ImGui::GetContentRegionAvail().x;
            ImGui::InvisibleButton("##artistRow", ImVec2(width, 46));
            bool hovered = ImGui::IsItemHovered();
            bool clicked = ImGui::IsItemClicked();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (hovered) dl->AddRectFilled(start, ImVec2(start.x + width, start.y + 46), IM_COL32(255, 255, 255, 12), 6);
            dl->AddText(ImVec2(start.x + 12, start.y + 13), kTextU32, artist.name.c_str());
            const char* hint = "open artist  >";
            float tw = ImGui::CalcTextSize(hint).x;
            dl->AddText(ImVec2(start.x + width - tw - 12, start.y + 13), kMutedU32, hint);
            if (clicked) openArtist(artist.id);
            ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + 46));
            ImGui::PopID();
        }
    } else {
        drawPlaylistGrid(search_.playlists, "searchPlaylists");
    }
}

// ------------------------------------------------------------------- liked

void App::loadLiked() {
    if (likedLoading_) return;
    likedLoading_ = true;
    auto tracks = std::make_shared<std::vector<Track>>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, tracks, errorText] {
            try {
                *tracks = client_.likedTracks();
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, tracks, errorText] {
            likedLoading_ = false;
            if (!errorText->empty()) {
                setToast("Could not load liked tracks: " + *errorText, true);
                return;
            }
            liked_ = *tracks;
            likedLoaded_ = true;
            likedIds_.clear();
            for (const auto& t : liked_) likedIds_.insert(std::to_string(t.id));
        });
}

void App::drawLiked() {
    ImGui::PushFont(fontBig_);
    ImGui::TextUnformatted("Liked tracks");
    ImGui::PopFont();
    ImGui::SameLine();
    if (likedLoading_) {
        ImGui::TextDisabled("loading...");
    } else if (ImGui::SmallButton("Refresh")) {
        loadLiked();
    }
    ImGui::Dummy(ImVec2(0, 6));

    // ---- export liked to mp3 -------------------------------------------
    if (!liked_.empty()) {
        float availW = ImGui::GetContentRegionAvail().x;
        float browseW = 116.0f;
        float exportW = 186.0f;
        float gap = 8.0f;
        float fieldW = availW - browseW - exportW - gap * 2.0f;
        if (fieldW < 120.0f) fieldW = 120.0f;
        ImGui::BeginGroup();
        ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 0.85f), "Export liked tracks to MP3");
        ImGui::SameLine();
        ImGui::TextDisabled(isExporting() ? "(exporting...)" : "(%zu tracks)", liked_.size());
        ImGui::Dummy(ImVec2(0, 4));
        ImGui::SetNextItemWidth(fieldW);
        ImGui::InputText("##dest", exportDestBuf_, sizeof(exportDestBuf_));
        ImGui::SameLine();
        if (ImGui::Button("Browse...", ImVec2(browseW, 0))) {
            std::string chosen = pickFolder();
            if (!chosen.empty()) setExportDestDir(chosen);
        }
        ImGui::SameLine();
        if (isExporting()) {
            if (ImGui::Button("Cancel", ImVec2(exportW, 0))) exportCancel_ = true;
        } else {
            if (ImGui::Button(exportConfirm_ ? "Start export" : "Export liked to MP3", ImVec2(exportW, 0)))
                startExportLiked();
        }
        if (isExporting()) {
            ImGui::Dummy(ImVec2(0, 4));
            ImGui::Text("Progress: %d done, %d failed  ·  %s", exportDone_, exportFailed_, exportStatus_.c_str());
            ImGui::TextDisabled("Destination: %s", exportDest_.c_str());
            if (exportFailed_ > 0)
                ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "Last error: %s", exportError_.c_str());
        } else if (!exportLastFile_.empty()) {
            ImGui::TextDisabled("Destination: %s", exportDest_.c_str());
            ImGui::TextDisabled("Last saved: %s", exportLastFile_.c_str());
        } else {
            ImGui::TextDisabled("Destination: %s", exportDest_.empty() ? "(not set)" : exportDest_.c_str());
            if (exportFailed_ > 0)
                ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%d failed (last: %s)", exportFailed_,
                                   exportError_.c_str());
        }
        ImGui::Dummy(ImVec2(0, 4));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 6));
        ImGui::EndGroup();
        if (ImGui::Button("Play all", ImVec2(110, 34))) playTracks(liked_, 0);
        ImGui::SameLine();
        if (ImGui::Button("Shuffle play", ImVec2(130, 34))) {
            config_.shuffle = true;
            config_.save();
            auto shuffled = liked_;
            std::shuffle(shuffled.begin(), shuffled.end(), std::mt19937(std::random_device{}()));
            playTracks(shuffled, 0);
        }
        ImGui::Dummy(ImVec2(0, 8));
    } else {
        if (likedLoading_) ImGui::TextDisabled("Fetching your collection...");
        else ImGui::TextDisabled("No liked tracks yet. Like tracks with the heart button in the player.");
        return;
    }
    drawTrackList(liked_, "likedTracks");
}

// --------------------------------------------------------------- playlists

void App::loadPlaylists() {
    if (playlistsLoading_) return;
    playlistsLoading_ = true;
    auto playlists = std::make_shared<std::vector<Playlist>>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, playlists, errorText] {
            try {
                *playlists = client_.userPlaylists();
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, playlists, errorText] {
            playlistsLoading_ = false;
            if (!errorText->empty()) {
                setToast("Could not load playlists: " + *errorText, true);
                return;
            }
            playlists_ = *playlists;
            playlistsLoaded_ = true;
        });
}

void App::drawPlaylists() {
    ImGui::PushFont(fontBig_);
    ImGui::TextUnformatted("My playlists");
    ImGui::PopFont();
    ImGui::SameLine();
    if (playlistsLoading_) ImGui::TextDisabled("loading...");
    else if (ImGui::SmallButton("Refresh")) loadPlaylists();
    ImGui::Dummy(ImVec2(0, 6));
    if (playlists_.empty()) {
        if (playlistsLoading_) ImGui::TextDisabled("Fetching playlists...");
        else ImGui::TextDisabled("You have no playlists.");
        return;
    }
    drawPlaylistGrid(playlists_, "myPlaylists");
}

void App::drawDownloads() {
    ImGui::PushFont(fontBig_);
    ImGui::TextUnformatted("Downloads");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextDisabled("%zu saved for offline listening", offline_.size());
    ImGui::Dummy(ImVec2(0, 6));
    if (offline_.empty()) {
        ImGui::TextWrapped("Nothing saved yet. Use the download button on a track (or in the now playing panel) to "
                           "keep it on this device. Downloaded tracks play without a network connection.");
        ImGui::Dummy(ImVec2(0, 6));
        ImGui::TextDisabled("Storage: %s", (Config::cacheDir() + "/tracks").c_str());
        return;
    }
    if (ImGui::Button("Play all", ImVec2(110, 34))) playTracks(offline_, 0);
    ImGui::SameLine();
    if (ImGui::Button("Shuffle play", ImVec2(130, 34))) {
        config_.shuffle = true;
        config_.save();
        auto shuffled = offline_;
        std::shuffle(shuffled.begin(), shuffled.end(), std::mt19937(std::random_device{}()));
        playTracks(shuffled, 0);
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear all downloads", ImVec2(180, 34))) {
        std::error_code ec;
        for (const auto& track : offline_) std::filesystem::remove(cachePathFor(track), ec);
        offline_.clear();
        offlineIds_.clear();
        saveOffline();
        setToast("Removed all offline downloads");
    }
    ImGui::Dummy(ImVec2(0, 8));
    drawTrackList(offline_, "offlineTracks", true, true);
}

// ------------------------------------------------------------------ detail

void App::openAlbum(long long albumId, const std::string& title) {
    view_ = View::AlbumDetail;
    detail_ = Detail{};
    detail_.kind = Detail::Album;
    detail_.albumId = albumId;
    detail_.title = title;
    detail_.loading = true;
    unsigned long long seq = ++detailSeq_;
    detail_.seq = seq;
    auto album = std::make_shared<Album>();
    auto tracks = std::make_shared<std::vector<Track>>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, albumId, album, tracks, errorText] {
            try {
                auto result = client_.albumWithTracks(std::to_string(albumId));
                if (!result) {
                    *errorText = "Album not found";
                    return;
                }
                *album = *result;
                const Json& raw = result->raw;
                if (raw.contains("volumes") && raw["volumes"].is_array()) {
                    for (const auto& volume : raw["volumes"]) {
                        auto parsed = parseTracks(volume);
                        tracks->insert(tracks->end(), parsed.begin(), parsed.end());
                    }
                } else if (raw.contains("tracks") && raw["tracks"].is_array()) {
                    *tracks = parseTracks(raw["tracks"]);
                }
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, seq, album, tracks, errorText] {
            if (seq != detailSeq_) return;
            detail_.loading = false;
            detail_.loaded = true;
            if (!errorText->empty()) {
                detail_.error = *errorText;
                return;
            }
            detail_.title = album->title;
            detail_.subtitle = album->artistLine() + (album->year ? "  ·  " + std::to_string(album->year) : "");
            detail_.coverUrl = album->coverUrl("500x500");
            detail_.tracks = *tracks;
            detail_.albums = {*album};
        });
}

void App::openPlaylist(long long uid, long long kind) {
    view_ = View::PlaylistDetail;
    detail_ = Detail{};
    detail_.kind = Detail::Playlist;
    detail_.uid = uid;
    detail_.albumId = kind;
    detail_.loading = true;
    unsigned long long seq = ++detailSeq_;
    detail_.seq = seq;
    auto playlist = std::make_shared<Playlist>();
    auto tracks = std::make_shared<std::vector<Track>>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, uid, kind, playlist, tracks, errorText] {
            try {
                auto result = client_.playlist(uid, kind);
                if (!result) {
                    *errorText = "Playlist not found";
                    return;
                }
                *playlist = *result;
                if (!result->trackIds.empty()) *tracks = client_.tracks(result->trackIds, false);
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, seq, playlist, tracks, errorText] {
            if (seq != detailSeq_) return;
            detail_.loading = false;
            detail_.loaded = true;
            if (!errorText->empty()) {
                detail_.error = *errorText;
                return;
            }
            detail_.title = playlist->title;
            detail_.subtitle = playlist->ownerName + "  ·  " + std::to_string(playlist->trackCount) + " tracks";
            detail_.coverUrl = playlist->coverUrl("500x500");
            detail_.tracks = *tracks;
            if (detail_.title.empty()) detail_.title = "Playlist";
        });
}

void App::openPlaylistUuid(const std::string& uuid) {
    view_ = View::PlaylistDetail;
    detail_ = Detail{};
    detail_.kind = Detail::Playlist;
    detail_.uuid = uuid;
    detail_.loading = true;
    unsigned long long seq = ++detailSeq_;
    detail_.seq = seq;
    auto playlist = std::make_shared<Playlist>();
    auto tracks = std::make_shared<std::vector<Track>>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, uuid, playlist, tracks, errorText] {
            try {
                auto result = client_.playlistByUuid(uuid);
                if (!result) {
                    *errorText = "Playlist not found";
                    return;
                }
                *playlist = *result;
                if (!result->trackIds.empty()) *tracks = client_.tracks(result->trackIds, false);
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, seq, playlist, tracks, errorText] {
            if (seq != detailSeq_) return;
            detail_.loading = false;
            detail_.loaded = true;
            if (!errorText->empty()) {
                detail_.error = *errorText;
                return;
            }
            detail_.title = playlist->title;
            detail_.subtitle = playlist->ownerName + "  ·  " + std::to_string(playlist->trackCount) + " tracks";
            detail_.coverUrl = playlist->coverUrl("500x500");
            detail_.tracks = *tracks;
        });
}

void App::openArtist(long long artistId) {
    view_ = View::ArtistDetail;
    detail_ = Detail{};
    detail_.kind = Detail::Artist;
    detail_.artistId = artistId;
    detail_.loading = true;
    unsigned long long seq = ++detailSeq_;
    detail_.seq = seq;
    auto title = std::make_shared<std::string>();
    auto tracks = std::make_shared<std::vector<Track>>();
    auto albums = std::make_shared<std::vector<Album>>();
    auto cover = std::make_shared<std::string>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, artistId, title, tracks, albums, cover, errorText] {
            try {
                Json brief = client_.artistBriefInfo(std::to_string(artistId));
                if (brief.contains("artist") && brief["artist"].is_object()) {
                    Artist a = Artist::fromJson(brief["artist"]);
                    *title = a.name;
                    *cover = a.coverUrl("500x500");
                }
                if (brief.contains("popular_tracks") && brief["popular_tracks"].is_array())
                    *tracks = parseTracks(brief["popular_tracks"]);
                if (tracks->empty()) {
                    Json artistTracks = client_.artistTracks(std::to_string(artistId), 0, 50);
                    if (artistTracks.contains("tracks")) *tracks = parseTracks(artistTracks["tracks"]);
                }
                if (brief.contains("albums") && brief["albums"].is_array()) *albums = parseAlbums(brief["albums"]);
                else {
                    Json artistAlbums = client_.artistAlbums(std::to_string(artistId), "year", 0, 24);
                    if (artistAlbums.contains("albums")) *albums = parseAlbums(artistAlbums["albums"]);
                }
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, seq, title, tracks, albums, cover, errorText] {
            if (seq != detailSeq_) return;
            detail_.loading = false;
            detail_.loaded = true;
            if (!errorText->empty()) {
                detail_.error = *errorText;
                return;
            }
            detail_.title = *title;
            detail_.subtitle = "Artist";
            detail_.coverUrl = *cover;
            detail_.tracks = *tracks;
            detail_.albums = *albums;
        });
}

void App::drawDetail() {
    if (detail_.loading) {
        ImGui::Dummy(ImVec2(0, 24));
        ImGui::TextDisabled("Loading...");
        return;
    }
    if (!detail_.error.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "Could not load: %s", detail_.error.c_str());
        if (ImGui::Button("Back to search")) view_ = View::Search;
        return;
    }

    ImVec2 start = ImGui::GetCursorScreenPos();
    drawCover(*images_, detail_.coverUrl, 150.0f, "detailCover");
    ImGui::SetCursorScreenPos(ImVec2(start.x + 172, start.y + 4));
    ImGui::BeginGroup();
    ImGui::TextDisabled(detail_.kind == Detail::Album ? "ALBUM"
                         : detail_.kind == Detail::Artist ? "ARTIST"
                                                          : "PLAYLIST");
    ImGui::PushFont(fontHuge_);
    ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
    ImGui::TextUnformatted(detail_.title.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    ImGui::TextDisabled("%s", detail_.subtitle.c_str());
    ImGui::Dummy(ImVec2(0, 8));
    if (!detail_.tracks.empty()) {
        if (ImGui::Button("Play all", ImVec2(120, 36))) playTracks(detail_.tracks, 0);
        ImGui::SameLine();
        if (ImGui::Button("Shuffle play", ImVec2(130, 36))) {
            config_.shuffle = true;
            config_.save();
            auto shuffled = detail_.tracks;
            std::shuffle(shuffled.begin(), shuffled.end(), std::mt19937(std::random_device{}()));
            playTracks(shuffled, 0);
        }
        ImGui::SameLine();
        if (ImGui::Button("Download all", ImVec2(140, 36))) {
            int queued = 0;
            for (const auto& track : detail_.tracks) {
                if (isOffline(track) || downloadingIds_.count(std::to_string(track.id))) continue;
                downloadForOffline(track);
                ++queued;
            }
            if (queued == 0) setToast("All tracks are already downloaded");
            else setToast("Downloading " + std::to_string(queued) + " tracks for offline use...");
        }
    }
    ImGui::EndGroup();
    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + 162));
    ImGui::Dummy(ImVec2(0, 6));

    if (!detail_.tracks.empty()) drawTrackList(detail_.tracks, "detailTracks");
    else ImGui::TextDisabled("No playable tracks in this collection.");

    if (!detail_.albums.empty()) {
        ImGui::Dummy(ImVec2(0, 16));
        ImGui::PushFont(fontBig_);
        ImGui::TextUnformatted("Albums");
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, 4));
        drawCardGrid(detail_.albums, "detailAlbums");
    }
}

// -------------------------------------------------------------------- wave

void App::startWave() {
    if (waveLoading_) return;
    waveLoading_ = true;
    auto session = std::make_shared<RotorSession>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, session, errorText] {
            try {
                *session = client_.rotorSessionNew(waveSeed_);
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, session, errorText] {
            waveLoading_ = false;
            if (!errorText->empty()) {
                setToast("Could not start My Wave: " + *errorText, true);
                return;
            }
            waveSessionId_ = session->radioSessionId;
            waveBatchId_ = session->batchId;
            if (session->tracks.empty()) {
                setToast("My Wave returned no tracks", true);
                return;
            }
            playTracks(session->tracks, 0);
            async_.run([this, id = waveSessionId_, batch = waveBatchId_] {
                try {
                    client_.rotorSessionFeedback(id, "radioStarted", batch);
                } catch (...) {
                }
            });
            setToast("My Wave started");
        });
}

void App::waveMore() {
    if (waveSessionId_.empty() || waveLoading_) return;
    waveLoading_ = true;
    std::vector<std::string> queueIds;
    for (const auto& t : queue_) queueIds.push_back(t.fullId());
    auto session = std::make_shared<RotorSession>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, queueIds, session, errorText] {
            try {
                *session = client_.rotorSessionTracks(waveSessionId_, queueIds);
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, session, errorText] {
            waveLoading_ = false;
            if (!errorText->empty()) {
                setToast("Could not get more wave tracks: " + *errorText, true);
                return;
            }
            if (session->batchId.size()) waveBatchId_ = session->batchId;
            size_t added = session->tracks.size();
            queue_.insert(queue_.end(), session->tracks.begin(), session->tracks.end());
            setToast("Added " + std::to_string(added) + " tracks to the wave");
        });
}

void App::drawWave() {
    ImGui::PushFont(fontHuge_);
    ImGui::TextColored(kAccent, "My Wave");
    ImGui::PopFont();
    ImGui::TextWrapped("A personal endless radio stream powered by Yandex rotor. Start it and the player will keep "
                       "adding tracks that match your taste.");
    ImGui::Dummy(ImVec2(0, 8));
    if (ImGui::Button("Start / restart My Wave", ImVec2(220, 38))) startWave();
    ImGui::SameLine();
    if (ImGui::Button("Add more tracks", ImVec2(160, 38))) waveMore();
    if (waveLoading_) {
        ImGui::SameLine();
        ImGui::TextDisabled("working...");
    }
    ImGui::Dummy(ImVec2(0, 12));
    if (waveSessionId_.empty()) {
        ImGui::TextDisabled("No active wave yet.");
        return;
    }
    ImGui::TextDisabled("Session %s  ·  %zu tracks in queue", waveSessionId_.c_str(), queue_.size());
    ImGui::Dummy(ImVec2(0, 6));
    ImGui::PushFont(fontBig_);
    ImGui::TextUnformatted("Wave queue");
    ImGui::PopFont();
    drawTrackList(queue_, "waveTracks");
}

// ---------------------------------------------------------------- settings

void App::drawSettings() {
    ImGui::PushFont(fontBig_);
    ImGui::TextUnformatted("Settings");
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, 8));

    const char* qualities[] = {"nq (192 kbps)", "hq (320 kbps)", "lossless (needs Plus)"};
    const char* values[] = {"nq", "hq", "lossless"};
    int current = 1;
    for (int i = 0; i < 3; ++i)
        if (config_.audioQuality == values[i]) current = i;
    ImGui::SetNextItemWidth(260);
    if (ImGui::Combo("Audio quality", &current, qualities, 3)) {
        config_.audioQuality = values[current];
        config_.save();
    }
    ImGui::TextDisabled("Higher quality may require an active Yandex Music subscription.");

    bool nonPlus = config_.nonPlusMode;
    if (ImGui::Checkbox("Non-Plus / ad-free playback", &nonPlus)) {
        config_.nonPlusMode = nonPlus;
        client_.setNonPlusMode(nonPlus);
        config_.save();
    }
    ImGui::TextWrapped("Uses web-player streams without ad prerolls and never requests ad insertions. "
                       "Always active on accounts without Yandex Plus. Full-length streams for Plus-only "
                       "tracks are still controlled by Yandex.");

    int volume = config_.volume;
    ImGui::SetNextItemWidth(260);
    if (ImGui::SliderInt("Volume", &volume, 0, 100)) {
        config_.volume = volume;
        audio_.setVolume(volume);
        config_.save();
    }

    ImGui::Dummy(ImVec2(0, 8));
    bool shuffle = config_.shuffle;
    if (ImGui::Checkbox("Shuffle playback", &shuffle)) {
        config_.shuffle = shuffle;
        config_.save();
    }
    const char* repeatModes[] = {"Off", "Repeat track once", "Repeat track twice", "Repeat queue"};
    ImGui::SetNextItemWidth(260);
    if (ImGui::Combo("Repeat", &config_.repeatMode, repeatModes, 4)) config_.save();
    ImGui::TextDisabled("Repeat track twice plays the current song three times before moving on.");

    ImGui::Dummy(ImVec2(0, 12));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 8));
    ImGui::PushFont(fontBig_);
    ImGui::TextUnformatted("Discord");
    ImGui::PopFont();
    bool discord = config_.discordRpcEnabled;
    if (ImGui::Checkbox("Show what I'm listening to in Discord", &discord)) {
        config_.discordRpcEnabled = discord;
        discordRpc_.setEnabled(discord);
        config_.save();
        if (discord) {
            updateDiscordPresence(true);
            setToast("Discord Rich Presence enabled");
        } else {
            discordRpc_.clear();
            setToast("Discord Rich Presence disabled");
        }
    }
    ImGui::TextDisabled("Uses the local Discord desktop client (Rich Presence over IPC). No bot token needed.");
    if (config_.discordRpcEnabled) {
        if (discordRpc_.connected()) {
            ImGui::TextColored(ImVec4(0.35f, 0.9f, 0.5f, 1.0f), "Status: connected to Discord");
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.35f, 1.0f), "Status: not connected");
            if (!discordRpc_.lastError().empty())
                ImGui::TextWrapped("Reason: %s", discordRpc_.lastError().c_str());
        }
    }
    static char discordClientIdBuf[128] = {};
    static bool discordClientIdLoaded = false;
    if (!discordClientIdLoaded) {
        std::strncpy(discordClientIdBuf, config_.discordClientId.c_str(), sizeof(discordClientIdBuf) - 1);
        discordClientIdLoaded = true;
    }
    ImGui::SetNextItemWidth(320);
    if (ImGui::InputText("Discord application ID", discordClientIdBuf, sizeof(discordClientIdBuf))) {
        config_.discordClientId = discordClientIdBuf;
        discordRpc_.setClientId(config_.discordClientId);
        config_.save();
        if (validDiscordClientId(config_.discordClientId) && !config_.discordRpcEnabled) {
            config_.discordRpcEnabled = true;
            discordRpc_.setEnabled(true);
            config_.save();
        }
        updateDiscordPresence(true);
    }
    ImGui::TextDisabled("Required: create an app at discord.com/developers/applications and paste its Application ID.");
    ImGui::TextDisabled("You can also set YAMUSIC_DISCORD_CLIENT_ID in the environment.");
    ImGui::Dummy(ImVec2(0, 6));
    static char discordLargeBuf[128] = {};
    static char discordSmallBuf[128] = {};
    static bool discordAssetsLoaded = false;
    if (!discordAssetsLoaded) {
        std::strncpy(discordLargeBuf, config_.discordLargeImage.c_str(), sizeof(discordLargeBuf) - 1);
        std::strncpy(discordSmallBuf, config_.discordSmallImage.c_str(), sizeof(discordSmallBuf) - 1);
        discordAssetsLoaded = true;
    }
    ImGui::SetNextItemWidth(240);
    if (ImGui::InputText("Large icon asset key", discordLargeBuf, sizeof(discordLargeBuf))) {
        config_.discordLargeImage = discordLargeBuf;
        config_.save();
        updateDiscordPresence(true);
    }
    ImGui::SetNextItemWidth(240);
    if (ImGui::InputText("Small icon asset key (optional)", discordSmallBuf, sizeof(discordSmallBuf))) {
        config_.discordSmallImage = discordSmallBuf;
        config_.save();
        updateDiscordPresence(true);
    }
    bool useCoverUrl = config_.discordUseCoverUrl;
    if (ImGui::Checkbox("Use track cover URL instead of asset key", &useCoverUrl)) {
        config_.discordUseCoverUrl = useCoverUrl;
        config_.save();
        updateDiscordPresence(true);
    }
    ImGui::TextWrapped("With 'Use track cover URL' enabled, Discord displays the current track's Yandex Music "
                       "cover automatically. You can also upload an image in the Discord Developer Portal -> "
                       "Rich Presence -> Art Assets and paste its name into 'Large icon asset key' as a fallback.");

    ImGui::Dummy(ImVec2(0, 8));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 6));
    ImGui::Text("Offline downloads: %zu tracks", offline_.size());
    if (ImGui::Button("Open downloads")) view_ = View::Downloads;
    ImGui::SameLine();
    if (ImGui::Button("Open cache folder")) {
        std::string cmd = "xdg-open \"" + Config::cacheDir() + "\" >/dev/null 2>&1 &";
        (void)std::system(cmd.c_str());
    }

    ImGui::Dummy(ImVec2(0, 12));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 8));
    ImGui::Text("Account: %s", userName_.empty() ? "(unknown)" : userName_.c_str());
    ImGui::TextDisabled("User id: %lld", static_cast<long long>(client_.uid()));
    ImGui::Dummy(ImVec2(0, 8));
    if (ImGui::Button("Open config folder")) {
        std::string cmd = "xdg-open \"" + Config::configDir() + "\" >/dev/null 2>&1 &";
        (void)std::system(cmd.c_str());
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear cover cache")) {
        if (images_) images_->clear();
        setToast("Cover cache cleared");
    }
    ImGui::SameLine();
    if (ImGui::Button("Log out")) logout();

    ImGui::Dummy(ImVec2(0, 16));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 8));
    ImGui::TextDisabled("YaMusic C++ v1.0.0");
    ImGui::TextWrapped("A from-scratch C++ port of the public Yandex Music API with an SDL2 + Dear ImGui player. "
                       "Not affiliated with Yandex. Use with your own account.");
}

// ------------------------------------------------------------------ player

void App::drawPlayer(float height) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::BeginChild("##player", ImVec2(0, height), 0, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor();

    ImVec2 wp = ImGui::GetWindowPos();
    ImVec2 ws = ImGui::GetWindowSize();
    drawPanelBg(ImVec2(wp.x + 6, wp.y + 6), ImVec2(wp.x + ws.x - 6, wp.y + ws.y - 6), 14.0f);

    Track* current = (queueIndex_ >= 0 && queueIndex_ < static_cast<int>(queue_.size())) ? &queue_[queueIndex_]
                                                                                        : nullptr;
    double duration = current ? (audio_.duration() > 0 ? audio_.duration() : current->durationMs / 1000.0) : 0.0;
    double position = audio_.hasTrack() ? audio_.position() : 0.0;

    // --- progress row: current time | seek bar | duration -------------------
    std::string posText = fmtTime(position);
    std::string durText = fmtTime(duration);
    float timeW = std::max(ImGui::CalcTextSize(posText.c_str()).x, ImGui::CalcTextSize(durText.c_str()).x) + 4.0f;
    float barWidth = ImGui::GetContentRegionAvail().x - timeW * 2.0f - 24.0f;
    if (barWidth < 80.0f) barWidth = 80.0f;
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 2.0f);
    ImGui::TextDisabled("%s", posText.c_str());
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 5.0f);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##seekBar", ImVec2(barWidth, 12));
    bool active = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + barWidth, p.y + 5), IM_COL32(255, 255, 255, 25), 3.0f);
    float ratio = duration > 0 ? static_cast<float>(position / duration) : 0.0f;
    ratio = std::clamp(ratio, 0.0f, 1.0f);
    dl->AddRectFilled(p, ImVec2(p.x + barWidth * ratio, p.y + 5), kAccentU32, 3.0f);
    if (ImGui::IsItemHovered() || active)
        dl->AddCircleFilled(ImVec2(p.x + barWidth * ratio, p.y + 2.5f), 5.0f, kAccentU32);
    if (active && duration > 0) {
        float mouseX = ImGui::GetIO().MousePos.x;
        float r = std::clamp((mouseX - p.x) / barWidth, 0.0f, 1.0f);
        audio_.seek(r * duration);
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 5.0f);
    ImGui::TextDisabled("%s", durText.c_str());

    // --- main row: track info | transport controls | extra actions --------
    float availW = ImGui::GetContentRegionAvail().x;
    float rightW = std::clamp(availW * 0.27f, 216.0f, 278.0f);
    float infoW = std::clamp(availW * 0.34f, 240.0f, 390.0f);
    if (ImGui::BeginTable("##playerRow", 3, ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("info", ImGuiTableColumnFlags_WidthFixed, infoW);
        ImGui::TableSetupColumn("controls", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("right", ImGuiTableColumnFlags_WidthFixed, rightW);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        bool coverClicked =
            drawCover(*images_, current ? current->coverUrl("120x120") : std::string(), 58.0f, "playerCover", 10.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open now playing");
        if (coverClicked) showNowPlaying_ = !showNowPlaying_;
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::Dummy(ImVec2(0, 4));
        if (current) {
            float wrap = ImGui::GetContentRegionAvail().x - 4.0f;
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(80.0f, wrap));
            ImGui::PushFont(fontBig_);
            ImGui::TextUnformatted(current->displayTitle().c_str());
            ImGui::PopFont();
            ImGui::PopTextWrapPos();
            ImGui::TextDisabled("%s", current->artistLine().c_str());
            if (loadingTrack_) {
                ImGui::SameLine();
                ImGui::TextColored(kAccent, "buffering...");
            } else if (isOffline(*current)) {
                ImGui::SameLine();
                ImGui::TextDisabled("  ·  offline");
            }
        } else {
            ImGui::PushFont(fontBig_);
            ImGui::TextDisabled("Nothing playing");
            ImGui::PopFont();
            ImGui::TextDisabled("Pick a track or start My Wave");
        }
        ImGui::EndGroup();

        ImGui::TableSetColumnIndex(1);
        float cellW = ImGui::GetContentRegionAvail().x;
        const float sShuffle = 34.0f, sSide = 40.0f, sPlay = 54.0f, sRepeat = 34.0f;
        float spacing = ImGui::GetStyle().ItemSpacing.x;
        float total = sShuffle + sSide + sPlay + sSide + sRepeat + spacing * 4.0f;
        float offset = std::max(0.0f, (cellW - total) * 0.5f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offset);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 12.0f);

        if (iconButton("shuffleBtn", Icon::Shuffle, sShuffle,
                       config_.shuffle ? "Shuffle: on (click to turn off)" : "Shuffle: off", config_.shuffle)) {
            config_.shuffle = !config_.shuffle;
            config_.save();
        }
        ImGui::SameLine(0, spacing);
        if (iconButton("prevBtn", Icon::Prev, sSide, "Previous track")) prevTrack();
        ImGui::SameLine(0, spacing);
        if (loadingTrack_) {
            ImGui::BeginDisabled();
            primaryIconButton("playBtn", Icon::Play, sPlay, "Loading...");
            ImGui::EndDisabled();
        } else {
            Icon playIcon = audio_.paused() ? Icon::Play : (audio_.playing() ? Icon::Pause : Icon::Play);
            const char* playTip = audio_.paused() ? "Resume" : (audio_.playing() ? "Pause" : "Play");
            if (primaryIconButton("playBtn", playIcon, sPlay, playTip)) togglePlayPause();
        }
        ImGui::SameLine(0, spacing);
        if (iconButton("nextBtn", Icon::Next, sSide, "Next track")) nextTrack();
        ImGui::SameLine(0, spacing);
        const char* badge = config_.repeatMode == 1 ? "1" : (config_.repeatMode == 2 ? "2" : nullptr);
        const char* repeatTip = config_.repeatMode == 0 ? "Repeat: off"
                                : config_.repeatMode == 1 ? "Repeat track once"
                                : config_.repeatMode == 2 ? "Repeat track twice"
                                                          : "Repeat queue";
        if (iconButton("repeatBtn", Icon::Repeat, sRepeat, repeatTip, config_.repeatMode != 0, badge)) {
            config_.repeatMode = (config_.repeatMode + 1) % 4;
            config_.save();
        }

        ImGui::TableSetColumnIndex(2);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6.0f);
        if (current) {
            bool liked = isLiked(*current);
            if (iconButton("likeBtn", Icon::Heart, 32.0f, liked ? "Remove from liked" : "Like", liked, nullptr,
                           liked))
                toggleLike(*current);
        } else {
            ImGui::BeginDisabled();
            iconButton("likeBtn", Icon::Heart, 32.0f, "Like");
            ImGui::EndDisabled();
        }
        ImGui::SameLine();
        if (iconButton("lyricsBtn", Icon::Lyrics, 32.0f, "Lyrics", showLyrics_)) {
            if (current) openLyrics(*current);
        }
        ImGui::SameLine();
        if (current) {
            bool saved = isOffline(*current);
            bool busy = downloadingIds_.count(std::to_string(current->id)) > 0;
            if (iconButton("downloadBtn", saved ? Icon::Downloaded : Icon::Download, 32.0f,
                           busy ? "Downloading..." : (saved ? "Downloaded - click to remove" : "Download for offline"),
                           saved)) {
                if (saved) removeOffline(*current);
                else downloadForOffline(*current);
            }
        } else {
            ImGui::BeginDisabled();
            iconButton("downloadBtn", Icon::Download, 32.0f, "Download");
            ImGui::EndDisabled();
        }
        ImGui::SameLine();
        if (iconButton("queueBtn", Icon::Queue, 32.0f, showQueue_ ? "Hide queue" : "Show queue", showQueue_))
            showQueue_ = !showQueue_;

        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 1.0f);
        ImVec2 vp = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(24, 22));
        drawIcon(ImGui::GetWindowDrawList(), Icon::Volume, ImVec2(vp.x + 12, vp.y + 11), 15.0f, kMutedU32);
        ImGui::SameLine(0, 4);
        int volume = config_.volume;
        ImGui::SetNextItemWidth(std::max(80.0f, rightW - 62.0f));
        if (ImGui::SliderInt("##vol", &volume, 0, 100, "%d%%")) {
            config_.volume = volume;
            audio_.setVolume(volume);
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) config_.save();

        ImGui::EndTable();
    }

    ImGui::EndChild();
}

void App::drawNowPlaying() {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(410, 600), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::Begin("Now playing", &showNowPlaying_,
                      ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoResize)) {
        ImGui::End();
        return;
    }

    Track* current = (queueIndex_ >= 0 && queueIndex_ < static_cast<int>(queue_.size())) ? &queue_[queueIndex_]
                                                                                        : nullptr;
    float avail = ImGui::GetContentRegionAvail().x;
    float cover = std::min(avail, 286.0f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - cover) * 0.5f));
    ImVec2 coverPos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(cover, cover));
    drawCoverImage(*images_, current ? current->coverUrl("600x600") : std::string(), coverPos, cover, 16.0f);
    ImGui::Dummy(ImVec2(0, 10));

    auto centered = [&](const std::string& text, ImFont* font) {
        ImGui::PushFont(font);
        float w = ImGui::CalcTextSize(text.c_str()).x;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x - w) * 0.5f));
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopFont();
    };
    if (current) {
        centered(current->displayTitle(), fontBig_);
        centered(current->artistLine(), ImGui::GetFont());
        if (isOffline(*current)) {
            ImGui::Dummy(ImVec2(0, 2));
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                                 std::max(0.0f, (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("offline").x) *
                                                    0.5f));
            ImGui::TextDisabled("offline");
        }
    } else {
        centered("Nothing playing", fontBig_);
    }
    ImGui::Dummy(ImVec2(0, 12));

    // transport
    const float sShuffle = 40.0f, sSide = 44.0f, sPlay = 62.0f, sRepeat = 40.0f;
    float spacing = ImGui::GetStyle().ItemSpacing.x;
    float total = sShuffle + sSide + sPlay + sSide + sRepeat + spacing * 4.0f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x - total) * 0.5f));
    if (iconButton("npShuffle", Icon::Shuffle, sShuffle, config_.shuffle ? "Shuffle: on" : "Shuffle: off",
                   config_.shuffle)) {
        config_.shuffle = !config_.shuffle;
        config_.save();
    }
    ImGui::SameLine(0, spacing);
    if (iconButton("npPrev", Icon::Prev, sSide, "Previous track")) prevTrack();
    ImGui::SameLine(0, spacing);
    if (loadingTrack_) {
        ImGui::BeginDisabled();
        primaryIconButton("npPlay", Icon::Play, sPlay, "Loading...");
        ImGui::EndDisabled();
    } else {
        Icon playIcon = audio_.paused() ? Icon::Play : (audio_.playing() ? Icon::Pause : Icon::Play);
        if (primaryIconButton("npPlay", playIcon, sPlay, audio_.paused() ? "Resume" : "Play / pause"))
            togglePlayPause();
    }
    ImGui::SameLine(0, spacing);
    if (iconButton("npNext", Icon::Next, sSide, "Next track")) nextTrack();
    ImGui::SameLine(0, spacing);
    const char* badge = config_.repeatMode == 1 ? "1" : (config_.repeatMode == 2 ? "2" : nullptr);
    if (iconButton("npRepeat", Icon::Repeat, sRepeat, "Repeat mode", config_.repeatMode != 0, badge)) {
        config_.repeatMode = (config_.repeatMode + 1) % 4;
        config_.save();
    }

    ImGui::Dummy(ImVec2(0, 8));
    // like / lyrics / download
    const float sAction = 40.0f;
    float actionTotal = sAction * 3.0f + spacing * 2.0f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                         std::max(0.0f, (ImGui::GetContentRegionAvail().x - actionTotal) * 0.5f));
    if (current) {
        bool liked = isLiked(*current);
        if (iconButton("npLike", Icon::Heart, sAction, liked ? "Remove from liked" : "Like", liked, nullptr, liked))
            toggleLike(*current);
    } else {
        ImGui::BeginDisabled();
        iconButton("npLike", Icon::Heart, sAction, "Like");
        ImGui::EndDisabled();
    }
    ImGui::SameLine(0, spacing);
    if (iconButton("npLyrics", Icon::Lyrics, sAction, "Lyrics")) {
        if (current) openLyrics(*current);
    }
    ImGui::SameLine(0, spacing);
    if (current) {
        bool saved = isOffline(*current);
        bool busy = downloadingIds_.count(std::to_string(current->id)) > 0;
        if (iconButton("npDownload", saved ? Icon::Downloaded : Icon::Download, sAction,
                       busy ? "Downloading..." : (saved ? "Downloaded" : "Download for offline"), saved)) {
            if (saved) removeOffline(*current);
            else downloadForOffline(*current);
        }
    } else {
        ImGui::BeginDisabled();
        iconButton("npDownload", Icon::Download, sAction, "Download");
        ImGui::EndDisabled();
    }

    ImGui::Dummy(ImVec2(0, 10));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 6));
    ImGui::TextDisabled("Volume");
    int volume = config_.volume;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderInt("##npVol", &volume, 0, 100, "%d%%")) {
        config_.volume = volume;
        audio_.setVolume(volume);
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) config_.save();

    ImGui::End();
}

void App::drawLyricsWindow() {
    if (!showLyrics_) return;
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(560, 640), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::Begin("Lyrics", &showLyrics_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }
    ImGui::TextDisabled("%s", lyricsTitle_.c_str());
    if (!lyricsLines_.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(kAccent, "· synced");
    }
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 4));
    if (lyricsLoading_) {
        ImGui::TextDisabled("Fetching lyrics...");
    } else if (!lyricsError_.empty()) {
        ImGui::TextWrapped("%s", lyricsError_.c_str());
    } else if (lyricsLines_.empty() && lyricsText_.empty()) {
        ImGui::TextDisabled("No lyrics for this track.");
    } else if (lyricsLines_.empty()) {
        // Unsynced lyrics: plain scrollable text.
        ImGui::BeginChild("##lyricsScroll", ImVec2(0, 0));
        ImGui::PushFont(fontRegular_);
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
        ImGui::TextUnformatted(lyricsText_.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
        ImGui::EndChild();
    } else {
        // Synced lyrics: highlight the line matching the current playback
        // position and keep it centred while the track plays.
        const Track* current = (queueIndex_ >= 0 && queueIndex_ < static_cast<int>(queue_.size()))
                                   ? &queue_[queueIndex_]
                                   : nullptr;
        bool followsPlayback = current && current->fullId() == lyricsTrackId_ && audio_.hasTrack();
        double posMs = followsPlayback ? audio_.position() * 1000.0 : -1.0;
        // Demo data has no real audio stream; drive the highlight from the
        // wall clock so the synced view can be exercised headlessly.
        if (!followsPlayback && demo_ && !lyricsLines_.empty()) {
            posMs = demoLyricsAtMs_ >= 0.0 ? demoLyricsAtMs_
                                           : (ImGui::GetTime() - demoLyricsStart_) * 1000.0;
        }
        // A small lead makes lines land closer to when they are sung.
        posMs += 180.0;
        int active = -1;
        if (posMs >= 0.0) {
            for (size_t i = 0; i < lyricsLines_.size(); ++i) {
                if (static_cast<double>(lyricsLines_[i].timeMs) <= posMs) active = static_cast<int>(i);
                else break;
            }
        }
        lyricsActiveLine_ = active;

        const float rowH = 46.0f;
        float viewH = ImGui::GetContentRegionAvail().y;
        float target = active >= 0 ? active * rowH - viewH * 0.36f : 0.0f;
        if (target > 0.0f) {
            float dt = io.DeltaTime > 0.0f ? io.DeltaTime : 0.016f;
            float k = 1.0f - std::exp(-10.0f * dt);
            lyricsScrollY_ += (target - lyricsScrollY_) * k;
        } else {
            lyricsScrollY_ = 0.0f;
        }

        ImGui::BeginChild("##lyricsScroll", ImVec2(0, 0), 0,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        // The scroll offset is driven by playback, but the mouse wheel can
        // still nudge it when the user wants to read ahead.
        float wheel = io.MouseWheel;
        if (wheel != 0.0f && ImGui::IsWindowHovered()) lyricsScrollY_ -= wheel * 60.0f;
        lyricsScrollY_ = std::clamp(lyricsScrollY_, 0.0f, std::max(0.0f, lyricsLines_.size() * rowH - viewH));
        ImGui::SetScrollY(lyricsScrollY_);

        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 origin = ImGui::GetCursorScreenPos();
        float width = ImGui::GetContentRegionAvail().x;
        for (size_t i = 0; i < lyricsLines_.size(); ++i) {
            const LyricLine& line = lyricsLines_[i];
            ImVec2 rowPos(origin.x, origin.y + static_cast<float>(i) * rowH);
            ImGui::SetCursorScreenPos(rowPos);
            ImGui::PushID(static_cast<int>(i));
            ImGui::InvisibleButton("##line", ImVec2(width, rowH));
            bool hovered = ImGui::IsItemHovered();
            bool clicked = ImGui::IsItemClicked();
            ImGui::PopID();
            if (clicked && audio_.hasTrack()) {
                audio_.seek(static_cast<double>(line.timeMs) / 1000.0);
                lyricsScrollY_ = target;
            }

            bool isActive = static_cast<int>(i) == active;
            ImFont* font = isActive ? fontBig_ : fontRegular_;
            float size = font->LegacySize;
            ImVec2 textSize = font->CalcTextSizeA(size, FLT_MAX, width - 24.0f, line.text.c_str());
            float tx = rowPos.x + (width - textSize.x) * 0.5f;
            float ty = rowPos.y + (rowH - textSize.y) * 0.5f;
            ImU32 col;
            if (isActive) {
                col = ImGui::GetColorU32(kAccent);
                dl->AddRectFilled(ImVec2(rowPos.x + 18.0f, rowPos.y + 4.0f),
                                  ImVec2(rowPos.x + width - 18.0f, rowPos.y + rowH - 4.0f),
                                  ImGui::GetColorU32(ImVec4(1.0f, 0.80f, 0.05f, 0.10f)), 10.0f);
            } else {
                float alpha = hovered ? 0.95f : 0.52f;
                col = ImGui::GetColorU32(ImVec4(0.82f, 0.84f, 0.90f, alpha));
            }
            dl->AddText(font, size, ImVec2(tx, ty), col, line.text.c_str());
        }
        // Give the list some breathing room at the end so the last line can
        // sit in the middle of the window.
        ImGui::Dummy(ImVec2(0, viewH * 0.5f));
        ImGui::EndChild();
    }
    ImGui::End();
}

void App::drawQueuePanel() {
    ImGuiIO& io = ImGui::GetIO();
    float panelW = 380.0f;
    float panelH = io.DisplaySize.y - kPlayerH - 24.0f;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - panelW - 16, 12));
    ImGui::SetNextWindowSize(ImVec2(panelW, panelH));
    ImGui::Begin("Queue", &showQueue_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextDisabled("%zu tracks", queue_.size());
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) {
        queue_.clear();
        queueIndex_ = -1;
        audio_.unload();
    }
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - 28.0f);
    if (iconButton("qClose", Icon::Close, 28.0f, "Close queue")) showQueue_ = false;
    ImGui::Separator();
    ImGui::BeginChild("##queueList", ImVec2(0, 0));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 clipMin = dl->GetClipRectMin();
    ImVec2 clipMax = dl->GetClipRectMax();
    for (size_t i = 0; i < queue_.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        float h = 42.0f;
        bool current = static_cast<int>(i) == queueIndex_;
        bool clicked = ImGui::InvisibleButton("##qrow", ImVec2(w, h));
        bool hovered = ImGui::IsItemHovered();
        ImDrawList* list = ImGui::GetWindowDrawList();
        if (current)
            list->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(255, 204, 13, 26), 7.0f);
        else if (hovered)
            list->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(255, 255, 255, 12), 7.0f);
        bool visible = p.y + h >= clipMin.y && p.y <= clipMax.y;
        drawCoverImage(*images_, queue_[i].coverUrl("100x100"), ImVec2(p.x + 5, p.y + 5), 32.0f, 6.0f, visible);
        std::string label = queue_[i].displayTitle();
        std::string artist = queue_[i].artistLine();
        list->AddText(ImVec2(p.x + 46, p.y + 4), current ? kAccentU32 : kTextU32, label.c_str());
        list->AddText(ImVec2(p.x + 46, p.y + 22), kMutedU32, artist.c_str());
        std::string duration = queue_[i].durationText();
        float tw = ImGui::CalcTextSize(duration.c_str()).x;
        list->AddText(ImVec2(p.x + w - tw - 8, p.y + 13), kMutedU32, duration.c_str());
        if (clicked) playIndex(static_cast<int>(i));
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::End();
}

// ------------------------------------------------------------- lists/cards

void App::drawTrackList(const std::vector<Track>& tracks, const std::string& idPrefix, bool showHeader,
                        bool downloadsView) {
    if (tracks.empty()) {
        ImGui::TextDisabled("No tracks here.");
        return;
    }
    if (showHeader) {
        ImGui::TextDisabled("%zu tracks", tracks.size());
        ImGui::Dummy(ImVec2(0, 2));
    }
    ImGui::PushID(idPrefix.c_str());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 clipMin = dl->GetClipRectMin();
    ImVec2 clipMax = dl->GetClipRectMax();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));

    int playRow = -1;
    bool openNowPlaying = false;
    int queueNextRow = -1;
    std::optional<Track> likeTrack;
    std::optional<Track> lyricsTrack;
    std::optional<Track> downloadTrack;
    std::optional<Track> removeTrack;

    for (size_t i = 0; i < tracks.size(); ++i) {
        const Track& track = tracks[i];
        ImGui::PushID(static_cast<int>(i));
        ImVec2 start = ImGui::GetCursorScreenPos();
        float width = ImGui::GetContentRegionAvail().x;
        float rowH = 56.0f;
        float rowW = std::max(90.0f, width - 150.0f);
        bool clicked = ImGui::InvisibleButton("##row", ImVec2(rowW, rowH));
        bool hovered = ImGui::IsItemHovered();
        bool isCurrent = queueIndex_ >= 0 && queueIndex_ < static_cast<int>(queue_.size()) &&
                         queue_[queueIndex_].id == track.id;
        bool visible = start.y + rowH >= clipMin.y && start.y <= clipMax.y;

        if (visible) {
            if (isCurrent)
                dl->AddRectFilled(start, ImVec2(start.x + width, start.y + rowH), IM_COL32(255, 204, 13, 28), 7.0f);
            else if (hovered)
                dl->AddRectFilled(start, ImVec2(start.x + width, start.y + rowH), IM_COL32(255, 255, 255, 12), 7.0f);
            if (isCurrent)
                dl->AddRectFilled(ImVec2(start.x + 2, start.y + 10), ImVec2(start.x + 5, start.y + rowH - 10),
                                  kAccentU32, 2.0f);

            drawCoverImage(*images_, track.coverUrl("100x100"), ImVec2(start.x + 9, start.y + 8), 40.0f, 7.0f,
                           true);
            if (hovered || isCurrent) {
                ImVec2 cc(start.x + 29, start.y + 28);
                dl->AddCircleFilled(cc, 13.0f, IM_COL32(0, 0, 0, isCurrent ? 130 : 100), 24);
                Icon overlay = (isCurrent && audio_.playing()) ? Icon::Pause : Icon::Play;
                drawIcon(dl, overlay, cc, 12.0f, IM_COL32_WHITE);
            }

            dl->PushClipRect(ImVec2(start.x + 58, start.y), ImVec2(start.x + width - 146, start.y + rowH), true);
            std::string title = track.displayTitle();
            if (title.empty()) title = "(untitled)";
            dl->AddText(ImVec2(start.x + 58, start.y + 8), isCurrent ? kAccentU32 : kTextU32, title.c_str());
            std::string artists = track.artistLine();
            if (artists.empty()) artists = "Unknown artist";
            if (!track.available) artists += "  ·  unavailable";
            dl->AddText(ImVec2(start.x + 58, start.y + 30), kMutedU32, artists.c_str());
            dl->PopClipRect();

            std::string duration = track.durationText();
            float tw = ImGui::CalcTextSize(duration.c_str()).x;
            dl->AddText(ImVec2(start.x + width - 22 - tw, start.y + 20), kMutedU32, duration.c_str());
        }

        if (clicked) {
            playRow = static_cast<int>(i);
            ImVec2 mouse = ImGui::GetIO().MousePos;
            if (mouse.x >= start.x + 7 && mouse.x <= start.x + 52 && mouse.y >= start.y + 6 &&
                mouse.y <= start.y + 52)
                openNowPlaying = true;
        }
        if (ImGui::BeginPopupContextItem("##trackCtx")) {
            if (ImGui::MenuItem("Play now")) playRow = static_cast<int>(i);
            if (ImGui::MenuItem("Play next")) queueNextRow = static_cast<int>(i);
            ImGui::Separator();
            if (ImGui::MenuItem(isLiked(track) ? "Remove from liked" : "Like")) likeTrack = track;
            if (ImGui::MenuItem("Show lyrics")) lyricsTrack = track;
            bool saved = isOffline(track);
            if (ImGui::MenuItem(saved ? "Remove download" : "Download for offline")) {
                if (saved) removeTrack = track;
                else downloadTrack = track;
            }
            ImGui::EndPopup();
        }

        float iconY = start.y + (rowH - 30.0f) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(start.x + width - 134.0f, iconY));
        bool liked = isLiked(track);
        if (iconButton("likeRow", Icon::Heart, 30.0f, liked ? "Remove from liked" : "Like", liked, nullptr, liked))
            likeTrack = track;
        ImGui::SetCursorScreenPos(ImVec2(start.x + width - 100.0f, iconY));
        bool saved = isOffline(track);
        bool busy = downloadingIds_.count(std::to_string(track.id)) > 0;
        if (iconButton("downloadRow", saved ? Icon::Downloaded : Icon::Download, 30.0f,
                       busy ? "Downloading..." : (saved ? "Downloaded - click to remove" : "Download for offline"),
                       saved)) {
            if (saved) removeTrack = track;
            else downloadTrack = track;
        }
        ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + rowH));
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();

    if (playRow >= 0) {
        playTracks(tracks, playRow);
        if (openNowPlaying) showNowPlaying_ = true;
    }
    if (queueNextRow >= 0) {
        Track track = tracks[queueNextRow];
        auto it = queue_.begin() + std::min<int>(std::max(0, queueIndex_ + 1), static_cast<int>(queue_.size()));
        queue_.insert(it, track);
        setToast("Queued next: " + track.displayTitle());
    }
    if (lyricsTrack) openLyrics(*lyricsTrack);
    if (downloadTrack) downloadForOffline(*downloadTrack);
    if (removeTrack) removeOffline(*removeTrack);
    if (likeTrack) toggleLike(*likeTrack);

    (void)downloadsView;
}

void App::drawCardGrid(const std::vector<Album>& albums, const std::string& idPrefix) {
    if (albums.empty()) {
        ImGui::TextDisabled("Nothing here.");
        return;
    }
    int columns = std::clamp(static_cast<int>(ImGui::GetContentRegionAvail().x / 180.0f), 2, 6);
    if (ImGui::BeginTable(idPrefix.c_str(), columns, ImGuiTableFlags_SizingStretchSame)) {
        for (size_t i = 0; i < albums.size(); ++i) {
            const Album& album = albums[i];
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(i));
            if (drawCover(*images_, album.coverUrl("300x300"), 146.0f, "albumCover")) openAlbum(album.id, album.title);
            ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + 160);
            ImGui::TextUnformatted(album.title.empty() ? "(untitled)" : album.title.c_str());
            ImGui::PopTextWrapPos();
            ImGui::TextDisabled("%s", album.artistLine().c_str());
            ImGui::Dummy(ImVec2(0, 8));
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void App::drawPlaylistGrid(const std::vector<Playlist>& playlists, const std::string& idPrefix) {
    if (playlists.empty()) {
        ImGui::TextDisabled("Nothing here.");
        return;
    }
    int columns = std::clamp(static_cast<int>(ImGui::GetContentRegionAvail().x / 180.0f), 2, 6);
    if (ImGui::BeginTable(idPrefix.c_str(), columns, ImGuiTableFlags_SizingStretchSame)) {
        for (size_t i = 0; i < playlists.size(); ++i) {
            const Playlist& playlist = playlists[i];
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(i));
            if (drawCover(*images_, playlist.coverUrl("300x300"), 146.0f, "playlistCover"))
                openPlaylist(playlist.uid, playlist.kind);
            ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + 160);
            ImGui::TextUnformatted(playlist.title.empty() ? "(untitled)" : playlist.title.c_str());
            ImGui::PopTextWrapPos();
            ImGui::TextDisabled("%d tracks", playlist.trackCount);
            ImGui::Dummy(ImVec2(0, 8));
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

// --------------------------------------------------------------- playback

std::string App::cachePathFor(const Track& track) const {
    std::string id = std::to_string(track.id);
    return Config::cacheDir() + "/tracks/" + id + ".mp3";
}

void App::playTracks(const std::vector<Track>& tracks, int index) {
    if (tracks.empty()) return;
    queue_ = tracks;
    playIndex(index);
}

bool App::ensureAudio() {
    if (audioReady_) return true;
    // Audio can fail to open at startup when the process has no desktop
    // session environment (missing XDG_RUNTIME_DIR/PulseAudio socket). Retry
    // lazily so a transient failure does not disable sound for the whole run.
    ensureAudioSessionEnv();
    SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (audio_.init(&audioError_)) {
        audioReady_ = true;
        audio_.setVolume(config_.volume);
        std::fprintf(stderr, "yamusic: audio ready after retry\n");
    } else {
        std::fprintf(stderr, "yamusic: audio retry failed: %s\n", audioError_.c_str());
    }
    return audioReady_;
}

void App::playIndex(int index) {
    if (index < 0 || index >= static_cast<int>(queue_.size())) return;
    queueIndex_ = index;
    repeatCount_ = 0;
    playCurrent();
}

void App::updateDiscordPresence(bool force) {
    if (!config_.discordRpcEnabled) return;
    const char* envId = std::getenv("YAMUSIC_DISCORD_CLIENT_ID");
    std::string clientId = config_.discordClientId;
    if (clientId.empty() && envId && *envId) clientId = envId;
    if (!validDiscordClientId(clientId)) {
        // Discord rejects placeholder/zero ids with "Invalid Client ID".
        return;
    }
    discordRpc_.setClientId(clientId);
    discordRpc_.setEnabled(true);

    const Track* track = (queueIndex_ >= 0 && queueIndex_ < static_cast<int>(queue_.size())) ? &queue_[queueIndex_] : nullptr;
    const bool hasTrack = track != nullptr;
    const bool playing = audio_.playing();
    if (!hasTrack) {
        // No track selected: don't show an "Idle" activity that could mask or
        // conflict with other apps' Rich Presence.
        discordRpc_.clear();
        return;
    }

    DiscordActivity activity;
    if (hasTrack) {
        activity.details = track->displayTitle();
        activity.state = track->artistLine();
        if (activity.state.empty()) activity.state = "YaMusic C++";
        if (config_.discordUseCoverUrl) {
            // Send the raw https URL; Discord proxies it into "mp:external/..."
            // automatically. Prefixing "mp:" ourselves makes Discord drop it.
            activity.largeImage = discordCoverUrl(*track);
        }
        if (activity.largeImage.empty()) {
            // Fallback to a key uploaded under Developer Portal -> Rich Presence Assets.
            activity.largeImage = config_.discordLargeImage;
        }
        std::string album;
        if (!track->albums.empty()) album = track->albums.front().title;
        activity.largeText = album.empty() ? "YaMusic C++" : album;
        activity.playing = playing;
        activity.smallImage = config_.discordSmallImage;
        activity.smallText = config_.discordSmallImage.empty() ? std::string{} : (playing ? "Playing" : "Paused");
        const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
        const double pos = audio_.position();
        const double dur = audio_.duration();
        if (playing && dur > 1.0 && pos >= 0.0 && pos <= dur + 5.0) {
            activity.startTimestamp = now - static_cast<std::int64_t>(pos);
            activity.endTimestamp = now + static_cast<std::int64_t>(dur - pos);
        }
        // When paused, omit timestamps so Discord doesn't show a moving timer.
    }
    discordRpc_.update(activity, force);
}

std::string App::discordCoverUrl(const Track& track) const {
    std::string url = track.coverUrl("300x300");
    // Send the raw http(s) URL: Discord proxies it into "mp:external/..." itself.
    if (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0) return url;
    return {};
}

void App::playCurrent() {
    if (queueIndex_ < 0 || queueIndex_ >= static_cast<int>(queue_.size())) return;
    Track track = queue_[queueIndex_];
    if (waveSessionId_.size()) {
        async_.run([this, id = waveSessionId_, batch = waveBatchId_, trackId = track.fullId()] {
            try {
                client_.rotorSessionFeedback(id, "trackStarted", batch, trackId);
            } catch (...) {
            }
        });
    }
    unsigned long long seq = ++playbackSeq_;
    std::string path = cachePathFor(track);
    std::error_code ec;
    loadingTrack_ = true;
    audio_.stop();
    audio_.unload();

    if (std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > 1024) {
        loadingTrack_ = false;
        if (ensureAudio() && audio_.load(path, &audioError_)) {
            audio_.setVolume(config_.volume);
            audio_.play();
            updateDiscordPresence(true);
        } else {
            setToast("Cannot play audio: " + audioError_, true);
        }
        return;
    }

    auto result = std::make_shared<std::pair<bool, std::string>>(false, std::string{});
    async_.run(
        [this, track, path, result] {
            std::string error;
            result->first = client_.downloadTrack(track.fullId(), path, config_.audioQuality, &error);
            result->second = error;
        },
        [this, seq, track, path, result] {
            if (seq != playbackSeq_) return;
            loadingTrack_ = false;
            if (!result->first) {
                setToast("Could not load \"" + track.displayTitle() + "\": " + result->second, true);
                return;
            }
            if (ensureAudio() && audio_.load(path, &audioError_)) {
                audio_.setVolume(config_.volume);
                audio_.play();
                setToast("Playing: " + track.artistLine() + " - " + track.displayTitle());
                updateDiscordPresence(true);
            } else {
                setToast("Track downloaded, but audio playback failed: " + audioError_, true);
            }
        });
}

void App::togglePlayPause() {
    if (!audio_.hasTrack()) {
        if (!queue_.empty()) playIndex(queueIndex_ >= 0 ? queueIndex_ : 0);
        return;
    }
    audio_.toggle();
    updateDiscordPresence(true);
}

void App::handleTrackFinished() {
    if (queue_.empty()) return;
    if (config_.repeatMode == 1 || config_.repeatMode == 2) {
        if (repeatCount_ < config_.repeatMode) {
            ++repeatCount_;
            // Reloading is more reliable than seeking a finished SDL_mixer
            // stream back to the start.
            playCurrent();
            return;
        }
        repeatCount_ = 0;
    }
    nextTrack(true);
}

void App::nextTrack(bool automatic) {
    if (queue_.empty()) return;
    if (config_.shuffle) {
        int count = static_cast<int>(queue_.size());
        if (count <= 1) {
            playIndex(0);
            return;
        }
        std::mt19937 rng(std::random_device{}());
        std::uniform_int_distribution<int> dist(0, count - 1);
        int next = queueIndex_;
        for (int guard = 0; guard < 16 && next == queueIndex_; ++guard) next = dist(rng);
        playIndex(next);
        return;
    }
    if (queueIndex_ + 1 < static_cast<int>(queue_.size())) playIndex(queueIndex_ + 1);
    else if (config_.repeatMode == 3) playIndex(0);
    else if (!automatic) {
        audio_.stop();
        audio_.unload();
    }
}

void App::prevTrack() {
    if (queue_.empty()) return;
    if (audio_.position() > 4.0) {
        audio_.seek(0);
        return;
    }
    if (config_.shuffle && queue_.size() > 1) {
        std::mt19937 rng(std::random_device{}());
        std::uniform_int_distribution<int> dist(0, static_cast<int>(queue_.size()) - 1);
        int previous = queueIndex_;
        for (int guard = 0; guard < 16 && previous == queueIndex_; ++guard) previous = dist(rng);
        playIndex(previous);
        return;
    }
    if (queueIndex_ > 0) playIndex(queueIndex_ - 1);
    else playIndex(0);
}

void App::toggleLike(const Track& track) {
    std::string id = std::to_string(track.id);
    bool wasLiked = likedIds_.count(id) > 0;
    bool nowLiked = !wasLiked;
    markLiked(id, nowLiked);
    if (nowLiked) {
        liked_.insert(liked_.begin(), track);
    } else {
        liked_.erase(std::remove_if(liked_.begin(), liked_.end(),
                                    [&](const Track& t) { return std::to_string(t.id) == id; }),
                     liked_.end());
    }
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, id, nowLiked, errorText] {
            try {
                client_.likeTrack(id, nowLiked);
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, id, track, nowLiked, errorText] {
            if (errorText->empty()) return;
            // Roll the optimistic UI change back if the server rejected it.
            markLiked(id, !nowLiked);
            if (nowLiked) {
                liked_.erase(std::remove_if(liked_.begin(), liked_.end(),
                                            [&](const Track& t) { return std::to_string(t.id) == id; }),
                             liked_.end());
            } else {
                liked_.insert(liked_.begin(), track);
            }
            setToast("Could not update like: " + *errorText, true);
        });
}

void App::markLiked(const std::string& id, bool liked) {
    if (liked) likedIds_.insert(id);
    else likedIds_.erase(id);
}

bool App::isLiked(const Track& track) const { return likedIds_.count(std::to_string(track.id)) > 0; }

// -------------------------------------------------------------- offline

std::string App::offlineIndexPath() const { return Config::cacheDir() + "/offline.json"; }

bool App::isOffline(const Track& track) const { return offlineIds_.count(std::to_string(track.id)) > 0; }

void App::loadOffline() {
    offline_.clear();
    offlineIds_.clear();
    std::ifstream file(offlineIndexPath());
    if (file) {
        try {
            Json j;
            file >> j;
            if (j.is_array()) {
                for (const auto& item : j) {
                    if (!item.is_object()) continue;
                    Track track = Track::fromJson(item);
                    if (track.id == 0) continue;
                    std::string path = item.value("path", std::string{});
                    if (path.empty()) path = cachePathFor(track);
                    std::error_code ec;
                    if (!std::filesystem::exists(path, ec)) continue;
                    offlineIds_.insert(std::to_string(track.id));
                    offline_.push_back(track);
                }
            }
        } catch (...) {
        }
    }
    offlineLoaded_ = true;
}

void App::saveOffline() {
    try {
        std::filesystem::create_directories(Config::cacheDir());
        Json list = Json::array();
        for (const auto& track : offline_) {
            Json artists = Json::array();
            for (const auto& artist : track.artists)
                artists.push_back({{"id", artist.id}, {"name", artist.name}, {"cover_uri", artist.coverUri}});
            Json albums = Json::array();
            for (const auto& album : track.albums)
                albums.push_back({{"id", album.id},
                                  {"title", album.title},
                                  {"cover_uri", album.coverUri},
                                  {"year", album.year},
                                  {"track_count", album.trackCount}});
            Json item = {{"id", track.id},
                         {"album_id", track.albumId},
                         {"title", track.title},
                         {"version", track.version},
                         {"duration_ms", track.durationMs},
                         {"cover_uri", track.coverUri},
                         {"available", track.available},
                         {"explicit", track.explicitLyrics},
                         {"lyrics_available", track.lyricsAvailable},
                         {"path", cachePathFor(track)},
                         {"artists", artists},
                         {"albums", albums}};
            list.push_back(item);
        }
        std::ofstream file(offlineIndexPath());
        if (file) file << list.dump(2);
    } catch (...) {
    }
}

void App::downloadForOffline(const Track& track) {
    if (track.id == 0) return;
    std::string key = std::to_string(track.id);
    if (offlineIds_.count(key)) {
        setToast("Already available offline");
        return;
    }
    if (downloadingIds_.count(key)) {
        setToast("Already downloading this track");
        return;
    }
    downloadingIds_.insert(key);
    Track copy = track;
    std::string path = cachePathFor(track);
    std::string quality = config_.audioQuality;
    auto result = std::make_shared<std::pair<bool, std::string>>(false, std::string{});
    async_.run(
        [this, copy, path, quality, result] {
            std::error_code ec;
            if (std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > 1024) {
                result->first = true;
                return;
            }
            result->first = client_.downloadTrack(copy.fullId(), path, quality, &result->second);
        },
        [this, copy, key, result] {
            downloadingIds_.erase(key);
            if (!result->first) {
                setToast("Download failed: " + result->second, true);
                return;
            }
            if (!offlineIds_.count(key)) {
                offline_.insert(offline_.begin(), copy);
                offlineIds_.insert(key);
                saveOffline();
            }
            setToast("Saved offline: " + copy.displayTitle());
        });
}

void App::removeOffline(const Track& track) {
    std::string key = std::to_string(track.id);
    if (!offlineIds_.count(key)) return;
    offlineIds_.erase(key);
    offline_.erase(std::remove_if(offline_.begin(), offline_.end(),
                                  [&](const Track& item) { return std::to_string(item.id) == key; }),
                   offline_.end());
    saveOffline();
    std::error_code ec;
    std::filesystem::remove(cachePathFor(track), ec);
    setToast("Removed download: " + track.displayTitle());
}

// --------------------------------------------------------------- export liked

std::string App::safeFileName(const std::string& artist, const std::string& title) const {
    std::string out = artist;
    if (!out.empty()) out += " - ";
    out += title;
    // Replace characters that are invalid or problematic on filesystems.
    for (auto& c : out) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            c = '_';
    }
    // Collapse whitespace and trim.
    std::string result;
    bool prevSpace = false;
    for (char c : out) {
        if (c == ' ' || c == '\t') {
            if (!prevSpace && !result.empty()) result.push_back(' ');
            prevSpace = true;
        } else {
            result.push_back(c);
            prevSpace = false;
        }
    }
    while (!result.empty() && result.back() == '.') result.pop_back();
    if (result.empty()) result = "untitled";
    return result;
}

std::string App::pickFolder() {
    char buf[1024] = {};
    std::string cmd = "zenity --file-selection --directory --title=\"Select MP3 export folder\"";
    FILE* pipe = ::popen((cmd + " 2>/dev/null").c_str(), "r");
    if (!pipe) return {};
    std::string s;
    if (std::fgets(buf, sizeof(buf), pipe)) {
        s = buf;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    }
    ::pclose(pipe);
    return s;
}

void App::setExportDestDir(const std::string& dir) {
    exportDest_ = dir;
    std::memset(exportDestBuf_, 0, sizeof(exportDestBuf_));
    std::snprintf(exportDestBuf_, sizeof(exportDestBuf_), "%s", dir.c_str());
    exportConfirm_ = false;
}

void App::startExportLiked() {
    if (liked_.empty()) {
        setToast("No liked tracks to export", true);
        return;
    }
    // Sync the typed destination with our state.
    if (std::string(exportDestBuf_) != exportDest_) setExportDestDir(exportDestBuf_);
    if (exportDest_.empty()) {
        setToast("Choose a destination folder first", true);
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(exportDest_, ec);
    if (ec) {
        setToast("Cannot create export folder: " + ec.message(), true);
        return;
    }
    // Warn (once) when this could overwrite existing files. Track files are
    // named "Artist - Title.mp3", so re-exporting replaces prior runs.
    if (exportConfirm_) {
        beginExport();
        return;
    }
    exportConfirm_ = true;
    setToast("Destination ready: " + exportDest_);
}

void App::beginExport() {
    if (liked_.empty()) return;
    exportQueue_ = liked_;
    exportRunning_ = true;
    exportCancel_ = false;
    exportDone_ = 0;
    exportFailed_ = 0;
    exportError_.clear();
    exportLastFile_.clear();
    exportStatus_.clear();
    exportNextTrack();
}

void App::exportNextTrack() {
    if (!exportRunning_) return;
    if (exportQueue_.empty() || exportCancel_) {
        finishExport();
        return;
    }
    Track track = exportQueue_.front();
    exportQueue_.erase(exportQueue_.begin());
    std::string artist = track.artistLine();
    std::string title = track.displayTitle();
    std::string dest = exportDest_;
    std::string fileName = safeFileName(artist, title) + ".mp3";
    std::string outPath = (dest.empty() ? fileName : dest + "/" + fileName);

    if (exportDone_ == 0 && exportFailed_ == 0) {
        exportStatus_ = artist + " - " + title;
        setToast("Exporting liked tracks to " + dest);
    } else {
        exportStatus_ = artist + " - " + title;
    }

    // For the track number, prefer the album track count when available.
    std::string trackNo, year, albumTitle, albumArtist;
    if (!track.albums.empty()) {
        const Album& a = track.albums.front();
        albumTitle = a.title;
        albumArtist = a.artistLine();
        if (a.year > 0) year = std::to_string(a.year);
        if (a.trackCount > 0) trackNo = std::to_string(a.trackCount);
    }
    // Yandex reports the track's position inside its album; prefer that number.
    if (track.raw.is_object()) {
        long long pos = 0;
        if (track.raw.contains("trackPosition") && track.raw["trackPosition"].is_number_integer())
            pos = track.raw["trackPosition"].get<long long>();
        else if (track.raw.contains("track_position") && track.raw["track_position"].is_number_integer())
            pos = track.raw["track_position"].get<long long>();
        if (pos > 0) {
            std::string denom = trackNo;
            trackNo = std::to_string(pos);
            if (!denom.empty()) trackNo += "/" + denom;
        }
    }

    auto quality = config_.audioQuality;
    auto result = std::make_shared<std::pair<bool, std::string>>(false, std::string{});
    auto cachePath = cachePathFor(track);
    std::string coverUrl = track.coverUrl("600x600");
    auto coverBytes = std::make_shared<std::vector<unsigned char>>();
    std::string outPathNo = outPath;

    async_.run(
        [this, track, outPathNo, cachePath, quality, coverUrl, coverBytes, result, artist, albumTitle, albumArtist,
         year, trackNo] {
            bool ok = false;
            std::string err;
            if (!coverUrl.empty()) { // fetch cover best-effort
                auto response = client_.getRaw(coverUrl);
                if (response.ok() && !response.body.empty())
                    coverBytes->assign(response.body.begin(), response.body.end());
            }
            // Download the track MP3 into the cache, then copy+tag into dest.
            std::error_code ec;
            if (!(std::filesystem::exists(cachePath, ec) && std::filesystem::file_size(cachePath, ec) > 1024)) {
                ok = client_.downloadTrack(track.fullId(), cachePath, quality, &err);
            } else {
                ok = true; // already cached
            }
            if (ok) {
                try {
                    std::filesystem::copy_file(cachePath, outPathNo,
                                               std::filesystem::copy_options::overwrite_existing, ec);
                    if (ec) {
                        err = "copy: " + ec.message();
                        ok = false;
                    }
                } catch (...) {
                    err = "copy failed";
                    ok = false;
                }
            }
            if (ok) {
                TrackTags tags;
                tags.title = track.title;
                tags.artist = artist;
                tags.albumArtist = albumArtist;
                tags.album = albumTitle;
                tags.year = year;
                tags.track = trackNo;
                tags.genre = track.albums.empty() ? "" : track.albums.front().genre;
                tags.comment = "Exported by YaMusicC++";
                tags.cover = *coverBytes;
                std::string e2;
                if (!writeId3Tags(outPathNo, tags, &e2)) {
                    err = "tags: " + e2;
                    ok = false;
                }
            }
            result->first = ok;
            result->second = err;
        },
        [this, outPath, result] {
            if (exportCancel_) return;
            if (result->first) {
                ++exportDone_;
                exportLastFile_ = outPath;
            } else {
                ++exportFailed_;
                exportError_ = result->second.empty() ? "unknown error" : result->second;
            }
            exportNextTrack();
        });
}

void App::finishExport() {
    exportRunning_ = false;
    exportCancel_ = false;
    exportStatus_.clear();
    exportQueue_.clear();
    if (exportFailed_ == 0) {
        setToast(exportDone_ == 1 ? "Exported 1 liked track" : "Exported " + std::to_string(exportDone_) + " liked tracks");
        exportDest_.clear();
        exportConfirm_ = false;
    } else {
        setToast(exportDone_ > 0
                     ? "Exported " + std::to_string(exportDone_) + ", " + std::to_string(exportFailed_) + " failed"
                     : "Export failed (" + std::to_string(exportFailed_) + " tracks)",
                 true);
    }
}

// --------------------------------------------------------------- lyrics

void App::openLyrics(const Track& track) {
    showLyrics_ = true;
    lyricsLoading_ = true;
    lyricsText_.clear();
    lyricsLines_.clear();
    lyricsTrackId_ = track.fullId();
    lyricsActiveLine_ = -1;
    lyricsScrollY_ = 0.0f;
    lyricsError_.clear();
    lyricsTitle_ = track.artistLine() + "  ·  " + track.displayTitle();
    unsigned long long seq = ++lyricsSeq_;
    std::string id = track.fullId();
    auto lyrics = std::make_shared<Lyrics>();
    auto errorText = std::make_shared<std::string>();
    async_.run(
        [this, id, lyrics, errorText] {
            try {
                *lyrics = client_.lyrics(id, "LRC");
            } catch (const std::exception& e) {
                *errorText = e.what();
            }
        },
        [this, seq, lyrics, errorText] {
            if (seq != lyricsSeq_) return;
            lyricsLoading_ = false;
            if (!errorText->empty()) {
                lyricsError_ = "Could not load lyrics: " + *errorText;
                return;
            }
            lyricsText_ = lyrics->text;
            lyricsLines_ = lyrics->lines;
            if (lyricsText_.empty() && lyricsLines_.empty()) {
                lyricsError_ = "No lyrics available for this track.";
            }
        });
}

// ------------------------------------------------------------------- misc

void App::setToast(const std::string& text, bool error) {
    toastText_ = text;
    toastError_ = error;
    toastUntil_ = ImGui::GetTime() + 4.0;
}

void App::drawToast() {
    double now = ImGui::GetTime();
    if (toastText_.empty() || now > toastUntil_) return;
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowBgAlpha(0.94f);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y - kPlayerH - 26.0f), ImGuiCond_Always,
                            ImVec2(0.5f, 1.0f));
    ImGui::Begin("##toast", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    if (toastError_) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", toastText_.c_str());
    else ImGui::TextColored(kAccent, "%s", toastText_.c_str());
    ImGui::End();
}

} // namespace yam
