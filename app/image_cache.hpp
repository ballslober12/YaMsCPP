#pragma once

#include <SDL_render.h>

#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace yam {

// Asynchronously downloads cover images and turns them into SDL textures.
// SDL texture creation happens in update(), i.e. on the render thread.
class ImageCache {
public:
    explicit ImageCache(SDL_Renderer* renderer, int maxTextures = 160);
    ~ImageCache();

    // Ask for an image. Safe to call every frame.
    void request(const std::string& url);
    // Creates pending textures. Call once per frame on the render thread.
    void update();
    // Returns nullptr until the image is ready.
    SDL_Texture* texture(const std::string& url, int* width = nullptr, int* height = nullptr);

    void clear();

private:
    struct Entry {
        std::string url;
        int status = 0; // 0 pending, 1 downloaded, 2 failed
        bool started = false;
        std::vector<unsigned char> bytes;
        SDL_Texture* texture = nullptr;
        int width = 0;
        int height = 0;
        double lastUsed = 0;
    };

    SDL_Renderer* renderer_;
    int maxTextures_;
    std::mutex mutex_;
    std::map<std::string, std::shared_ptr<Entry>> entries_;
    int inFlight_ = 0;
    bool stop_ = false;

    std::mutex waitMutex_;
    std::condition_variable waitCv_;
};

} // namespace yam
