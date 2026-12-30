#include "audio.hpp"

#include <SDL_mixer.h>

namespace yam {

AudioPlayer::~AudioPlayer() {
    unload();
    if (initialized_) {
        Mix_CloseAudio();
        Mix_Quit();
    }
}

bool AudioPlayer::init(std::string* error) {
    if (initialized_) return true;
    if (Mix_Init(MIX_INIT_MP3 | MIX_INIT_FLAC | MIX_INIT_OGG) == 0) {
        // Not fatal: some builds do not expose init flags but still decode.
    }
    // The PS5 audio output only accepts 48 kHz, and SDL does not resample when
    // the caller does not allow frequency changes.
#if defined(__PROSPERO__)
    constexpr int sampleRate = 48000;
#else
    constexpr int sampleRate = 44100;
#endif
    if (Mix_OpenAudio(sampleRate, AUDIO_S16SYS, 2, 4096) < 0) {
        if (error) *error = Mix_GetError();
        return false;
    }
    Mix_AllocateChannels(8);
    initialized_ = true;
    setVolume(volume_);
    return true;
}

bool AudioPlayer::load(const std::string& path, std::string* error) {
    unload();
    music_ = Mix_LoadMUS(path.c_str());
    if (!music_) {
        if (error) *error = Mix_GetError();
        return false;
    }
    paused_ = false;
    return true;
}

void AudioPlayer::unload() {
    if (music_) {
        Mix_HaltMusic();
        Mix_FreeMusic(music_);
        music_ = nullptr;
    }
    paused_ = false;
    wasPlaying_ = false;
}

void AudioPlayer::play() {
    if (!music_) return;
    Mix_PlayMusic(music_, 0);
    paused_ = false;
    wasPlaying_ = true;
}

void AudioPlayer::pause() {
    if (music_ && Mix_PlayingMusic()) {
        Mix_PauseMusic();
        paused_ = true;
    }
}

void AudioPlayer::resume() {
    if (music_ && paused_) {
        Mix_ResumeMusic();
        paused_ = false;
    }
}

void AudioPlayer::toggle() {
    if (!music_) return;
    if (paused_) resume();
    else if (Mix_PlayingMusic()) pause();
    else play();
}

void AudioPlayer::stop() {
    if (music_) Mix_HaltMusic();
    paused_ = false;
    wasPlaying_ = false;
}

bool AudioPlayer::playing() const { return music_ && Mix_PlayingMusic() != 0; }

bool AudioPlayer::justFinished() {
    if (!music_) return false;
    bool active = Mix_PlayingMusic() != 0;
    bool finished = wasPlaying_ && !active && !paused_;
    wasPlaying_ = active;
    return finished;
}

double AudioPlayer::position() const { return music_ ? Mix_GetMusicPosition(music_) : 0.0; }
double AudioPlayer::duration() const { return music_ ? Mix_MusicDuration(music_) : 0.0; }

bool AudioPlayer::seek(double seconds) {
    if (!music_) return false;
    return Mix_SetMusicPosition(seconds) == 0;
}

void AudioPlayer::setVolume(int volume0to100) {
    volume_ = volume0to100 < 0 ? 0 : (volume0to100 > 100 ? 100 : volume0to100);
    if (initialized_) Mix_VolumeMusic((volume_ * MIX_MAX_VOLUME) / 100);
}

} // namespace yam
