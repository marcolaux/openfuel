// In place of src/user_music.cpp in tests of the callers: a tone instead of files, and every state on demand.
#pragma once

#include "fuelgx/fuel_audio.h"
#include "fuelgx/user_music.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace user_music_stand_in
{
inline uint32_t files = 3u, raceFiles = 3u; // In the folder for free ride and in the one for races
inline bool race = false;        // The last Start was in the latter
inline uint32_t alive = 0u;      // Objects with memory, threads and module
inline uint32_t length = 0u;     // Updates a file lasts; 0: for ever
inline uint32_t overlaps = 0u;   // Starts while another one had them
inline bool memory = true;       // Start gets its memory
inline uint32_t starts = 0u;
inline uint32_t seed = 0u, seeds = 0u; // Of the last Start, and how often it was another one
inline float volume = 1.0f; // The last SetVolume
inline uint32_t fadesAsked = 0u; // Stops with a fade while one was running
} // namespace user_music_stand_in

namespace fuelgx
{

struct UserMusicPlayer::Impl
{
    AudioMixer* mixer = nullptr;
    MusicRing* before = nullptr;
    MusicRing ring;
    uint32_t files = 0u, at = 0u, updates = 0u;
    int stopIn = -1; // Updates
    bool last = false;
    int goes = -1;   // Out of the mixer; its memory goes after so many Updates
};

UserMusicPlayer::UserMusicPlayer() = default;
UserMusicPlayer::~UserMusicPlayer() { Stop(0.0f); }
bool UserMusicPlayer::MakeFolder(const char*) { return true; }
uint32_t UserMusicPlayer::Count(const char* folder) { return strstr(folder, "/race") ? user_music_stand_in::raceFiles : user_music_stand_in::files; }

bool UserMusicPlayer::Start(AudioMixer* mixer, const char* folder, uint32_t seed)
{
    user_music_stand_in::race = strstr(folder, "/race") != nullptr;
    ++user_music_stand_in::starts;
    user_music_stand_in::seeds += seed != user_music_stand_in::seed;
    user_music_stand_in::seed = seed;
    if (!user_music_stand_in::memory)
        return false;
    if (impl_)
        Stop(0.0f);
    user_music_stand_in::overlaps += user_music_stand_in::alive++ > 0u;
    impl_.reset(new Impl);
    impl_->mixer = mixer;
    impl_->files = Count(folder);
    impl_->before = mixer->AttachedMusic();
    mixer->AttachMusic(&impl_->ring);
    mixer->SetMusicStreamGain(volume_);
    impl_->ring.Restart(32000u);
    last_ = UserMusicState::Starting;
    return true;
}

void UserMusicPlayer::Stop(float fadeSeconds)
{
    if (!impl_)
        return;
    if (fadeSeconds > 0.0f)
    {
        if (impl_->goes >= 0)
            return;
        user_music_stand_in::fadesAsked += impl_->stopIn >= 0;
        impl_->stopIn = static_cast<int>(fadeSeconds * 40.0f);
        return;
    }
    if (impl_->goes < 0)
    {
        impl_->mixer->AttachMusic(impl_->before);
        last_ = UserMusicState::Off;
    }
    impl_.reset();
    --user_music_stand_in::alive;
}

void UserMusicPlayer::Update()
{
    if (!impl_)
        return;
    Impl& s = *impl_;
    const auto leave = [&](UserMusicState state) {
        s.mixer->AttachMusic(s.before);
        last_ = state;
        s.goes = 5;
    };
    if (s.goes >= 0)
    {
        if (s.goes-- == 0)
        {
            impl_.reset();
            --user_music_stand_in::alive;
        }
        return;
    }
    if (s.stopIn >= 0 && s.stopIn-- == 0)
        return leave(UserMusicState::Off);
    if (++s.updates < 8u)
        return;
    if (s.files == 0u)
        return leave(UserMusicState::Nothing);
    last_ = UserMusicState::Playing;
    if (s.last && user_music_stand_in::length > 0u && s.updates >= user_music_stand_in::length)
        return leave(UserMusicState::Off);
    for (uint32_t free = s.ring.Free(); free > 0u; --free, ++s.at)
    {
        const int16_t v = static_cast<int16_t>(6000.0f * sinf(static_cast<float>(s.at % 32000u) * 6.2831853f * 700.0f / 32000.0f));
        const int16_t lr[2] = {v, v};
        s.ring.Write(lr, 1u);
    }
}

void UserMusicPlayer::Free::operator()(Impl* impl) const { delete impl; }
void UserMusicPlayer::Detach() {}
void UserMusicPlayer::Close() {}

bool UserMusicPlayer::Active() const { return impl_ && impl_->goes < 0; }
bool UserMusicPlayer::Released() const { return impl_ == nullptr; }
UserMusicState UserMusicPlayer::State() const { return last_; }
void UserMusicPlayer::SetPaused(bool paused) { paused_ = paused; }
void UserMusicPlayer::SetVolume(float volume)
{
    user_music_stand_in::volume = volume_ = volume;
    if (impl_ && impl_->goes < 0)
        impl_->mixer->SetMusicStreamGain(volume);
}
void UserMusicPlayer::Next() {}
void UserMusicPlayer::LastFile()
{
    if (impl_)
        impl_->last = true;
}
uint32_t UserMusicPlayer::Title(char* out, size_t outBytes) const
{
    snprintf(out, outBytes, "%s", impl_ ? "tone" : "");
    return user_music_stand_in::starts;
}
UserMusicStats UserMusicPlayer::Stats() const { return UserMusicStats(); }
uint32_t UserMusicPlayer::Underruns() const { return underruns_ + 0u * (rememberedSeed_ + remembered_.turn + rememberedList_); }

} // namespace fuelgx
