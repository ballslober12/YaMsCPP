#pragma once

#include <SDL_mixer.h>

#include <string>

namespace yam {

class AudioPlayer {
public:
    ~AudioPlayer();

    bool init(std::string* error = nullptr);
    bool load(const std::string& path, std::string* error = nullptr);
    void unload();

    void play();
    void pause();
    void resume();
    void toggle();
    void stop();

    bool ready() const { return initialized_; }
    bool hasTrack() const { return music_ != nullptr; }
    bool playing() const;
    bool paused() const { return paused_; }
    bool justFinished();

    double position() const;
    double duration() const;
    bool seek(double seconds);

    int volume() const { return volume_; }
    void setVolume(int volume0to100);

private:
    bool initialized_ = false;
    bool paused_ = false;
    bool wasPlaying_ = false;
    int volume_ = 80;
    Mix_Music* music_ = nullptr;
};

} // namespace yam
