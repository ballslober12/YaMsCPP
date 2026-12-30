#include "image_cache.hpp"

#include <SDL_image.h>

#include <cmath>
#include <thread>

#include "yam/http.hpp"

namespace yam {

ImageCache::ImageCache(SDL_Renderer* renderer, int maxTextures) : renderer_(renderer), maxTextures_(maxTextures) {}

ImageCache::~ImageCache() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    {
        std::unique_lock<std::mutex> lock(waitMutex_);
        waitCv_.wait(lock, [this] { return inFlight_ == 0; });
    }
    for (auto& [url, entry] : entries_) {
        if (entry->texture) SDL_DestroyTexture(entry->texture);
    }
    entries_.clear();
}

void ImageCache::request(const std::string& url) {
    if (url.empty()) return;
    std::shared_ptr<Entry> entry;
    bool spawn = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stop_) return;
        auto it = entries_.find(url);
        if (it == entries_.end()) {
            entry = std::make_shared<Entry>();
            entry->url = url;
            entries_[url] = entry;
        } else {
            entry = it->second;
        }
        if (entry->status == 0 && !entry->started && inFlight_ < 4) {
            entry->started = true;
            ++inFlight_;
            spawn = true;
        }
    }
    if (!spawn) return;
    std::thread([this, entry] {
        HttpClient http("YaMusicCpp/1.0");
        auto response = http.get(entry->url);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (response.ok() && !response.body.empty()) {
                entry->bytes.assign(response.body.begin(), response.body.end());
                entry->status = 1;
            } else {
                entry->status = 2;
                entry->started = false;
            }
        }
        {
            std::lock_guard<std::mutex> lock(waitMutex_);
            --inFlight_;
        }
        waitCv_.notify_all();
    }).detach();
}

void ImageCache::update() {
    std::lock_guard<std::mutex> lock(mutex_);
    int textureCount = 0;
    for (auto& [url, entry] : entries_)
        if (entry->texture) ++textureCount;

    for (auto& [url, entry] : entries_) {
        if (entry->status != 1 || entry->texture || entry->bytes.empty()) continue;
        SDL_RWops* rw = SDL_RWFromConstMem(entry->bytes.data(), static_cast<int>(entry->bytes.size()));
        if (!rw) {
            entry->status = 2;
            continue;
        }
        SDL_Surface* surface = IMG_Load_RW(rw, 1);
        if (!surface) {
            entry->status = 2;
            continue;
        }
        entry->texture = SDL_CreateTextureFromSurface(renderer_, surface);
        entry->width = surface->w;
        entry->height = surface->h;
        SDL_FreeSurface(surface);
        entry->bytes.clear();
        entry->bytes.shrink_to_fit();
        if (!entry->texture) entry->status = 2;
        else ++textureCount;
    }

    // Evict least recently used textures if the cache grows too large.
    while (textureCount > maxTextures_) {
        Entry* oldest = nullptr;
        for (auto& [url, entry] : entries_) {
            if (!entry->texture) continue;
            if (!oldest || entry->lastUsed < oldest->lastUsed) oldest = entry.get();
        }
        if (!oldest) break;
        SDL_DestroyTexture(oldest->texture);
        oldest->texture = nullptr;
        oldest->status = 2;
        --textureCount;
    }
}

SDL_Texture* ImageCache::texture(const std::string& url, int* width, int* height) {
    if (url.empty()) return nullptr;
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = entries_.find(url);
    if (it == entries_.end() || it->second->status != 1 || !it->second->texture) return nullptr;
    it->second->lastUsed = static_cast<double>(SDL_GetTicks64());
    if (width) *width = it->second->width;
    if (height) *height = it->second->height;
    return it->second->texture;
}

void ImageCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& [url, entry] : entries_) {
        if (entry->texture) SDL_DestroyTexture(entry->texture);
    }
    entries_.clear();
}

} // namespace yam
