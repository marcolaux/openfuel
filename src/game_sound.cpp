#include <fuelgx/game_sound.h>

namespace fuelgx
{
namespace
{

constexpr int kMenuSounds = static_cast<int>(MenuSound::Count);
constexpr uint16_t kMono = kSoundZFlag16Bit, kStereo = kSoundZFlag16Bit | kSoundZFlagStereo;

struct SoundName
{
    uint32_t linkId;
    uint16_t flags;
};

// Link ids are the hashes of the names 0x004ECD40 builds, DB:>SOUNDS>SFX>MENU>BACK.WAV and so on.
constexpr SoundName kMenuNames[kMenuSounds] = {
    {0x7E7237DCu, kMono},   {0x15EE38D5u, kStereo}, {0xBA09A9EEu, kStereo}, {0xB97424B4u, kMono},
    {0xE30596AAu, kMono},   {0xDE1501ADu, kMono},   {0xCE34D090u, kMono},   {0xFF72997Au, kStereo},
    {0x0CD3B5DBu, kStereo}, {0x9A0A3A75u, kStereo}, {0xB5BFC607u, kStereo}, {0xF4D4D124u, kMono},
};
constexpr uint32_t kSampleRate = 44100u; // All of them

} // namespace

struct GameSoundSystem::Impl
{
    AudioMixer* mixer = nullptr;
    SoundBank* bank = nullptr;
    int menu[kMenuSounds];
    VoiceId menuVoices[kMenuSounds][2]; // Of the last call; left or both, right

    Impl()
    {
        for (int i = 0; i < kMenuSounds; ++i)
        {
            menu[i] = -1;
            menuVoices[i][0] = menuVoices[i][1] = kInvalidVoiceId;
        }
    }

    void PlayMenu(int i, bool once)
    {
        if (!mixer || i < 0 || i >= kMenuSounds)
            return;
        AudioMixer::Batch voices(mixer);
        if (!once || !voices.Playing(menuVoices[i][0]))
            menuVoices[i][0] = bank->Play(voices, menu[i], false, 1.0f, 1.0f, 0.0f, &menuVoices[i][1]);
    }
};

GameSoundSystem::GameSoundSystem() : impl_(new Impl()) {}
GameSoundSystem::~GameSoundSystem() { Stop(); }

void GameSoundSystem::Start(AudioMixer* mixer, SoundBank* bank, const SoundArchive& shared)
{
    Impl& s = *impl_;
    s.mixer = mixer;
    s.bank = bank;
    for (int i = 0; i < kMenuSounds; ++i)
        s.menu[i] = bank->Acquire({shared.path, shared.index, kMenuNames[i].linkId, 0u, kSampleRate, kMenuNames[i].flags},
                                  false);
    bank->LoadNow();
}

void GameSoundSystem::Stop()
{
    Impl& s = *impl_;
    if (!s.mixer)
        return;
    {
        AudioMixer::Batch voices(s.mixer);
        for (const VoiceId* pair : s.menuVoices)
        {
            voices.Stop(pair[0]);
            voices.Stop(pair[1]);
        }
    }
    for (int& sample : s.menu)
    {
        if (sample >= 0)
            s.bank->Release(sample);
        sample = -1;
    }
    s.bank->Sweep();
    s.mixer = nullptr;
}

void GameSoundSystem::PlayMenuSound(MenuSound sound) { impl_->PlayMenu(static_cast<int>(sound), false); }
void GameSoundSystem::PlayMenuSoundOnce(MenuSound sound) { impl_->PlayMenu(static_cast<int>(sound), true); }

void GameSoundSystem::StopMenuSound(MenuSound sound)
{
    Impl& s = *impl_;
    if (!s.mixer || sound >= MenuSound::Count)
        return;
    AudioMixer::Batch voices(s.mixer);
    for (const VoiceId id : s.menuVoices[static_cast<int>(sound)])
        voices.Stop(id);
}

bool GameSoundSystem::MenuSoundsReady() const
{
    for (const int sample : impl_->menu)
        if (!impl_->bank || !impl_->bank->Ready(sample))
            return false;
    return true;
}

} // namespace fuelgx
