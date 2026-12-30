// fuelgx/game_sound.h
//
// Sounds of the game that do not belong to a vehicle. See docs/GAME_AUDIO.md.
#pragma once

#include <fuelgx/sound_bank.h>

#include <memory>

namespace fuelgx
{

// The original's twelve menu sounds in its own order (table at 0x00A02E08).
enum class MenuSound : uint8_t
{
    Back,              // B
    Cancel,
    ChangeLetter,
    Confirm,           // A
    Invalid,           // Something that cannot be done
    MoveBackward,      // Previous tab
    MoveForward,       // Next tab
    NavigationOptions, // Up, down, left, right
    PopupClosed,
    PopupOpen,
    Start,             // Start button
    Gps,               // The map of the running game opens or closes
    Count,
};

struct SoundArchive
{
    const char* path = nullptr;
    const StreamIndexTable* index = nullptr;
};

class GameSoundSystem
{
public:
    GameSoundSystem();
    ~GameSoundSystem();
    GameSoundSystem(const GameSoundSystem&) = delete;
    GameSoundSystem& operator=(const GameSoundSystem&) = delete;

    // `shared`: DATAS/SHARED.DPC. Mixer, bank and archive must outlive Stop. A missing archive leaves its sounds out.
    void Start(AudioMixer* mixer, SoundBank* bank, const SoundArchive& shared);
    void Stop();

    // From the game's thread. Silent as long as the sample is not loaded. Repeated calls overlap (0x0055A1E0).
    void PlayMenuSound(MenuSound sound);
    // Leaves it alone while it still plays (0x0055A2A0).
    void PlayMenuSoundOnce(MenuSound sound);
    void StopMenuSound(MenuSound sound);
    bool MenuSoundsReady() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuelgx
