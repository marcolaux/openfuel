// fuelgx/user_music.h
//
// The player's own music: the files of one folder on the memory card, in random order, in place of the game's music.
// MP3, AAC (.aac, .m4a), ALAC (.m4a), Ogg Vorbis, Opus, FLAC and WAV (docs/USER_MUSIC.md). The decoders are FFmpeg's and lie
// in a module of their own in the VPK (user_music.suprx), which is loaded by Start and unloaded by Stop: while the option is
// off, it has no memory, no thread and no open file. While it plays it owns 1.2 MiB,
// 1.7 MiB during a file with HE-AAC or more than two channels.
//
// All of it is called from the game's thread. Nothing here waits for the card but MakeFolder and Count, which belong into a
// menu, and Stop(0) and the destructor, which wait for a read of at most 64 KiB to end.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <memory>

namespace fuelgx
{

class AudioMixer;

// What a hint shows; the game makes the folder. Files may also lie one folder deeper (an album each).
constexpr const char* kUserMusicFolder = "ux0:data/fuel/mymusic";
constexpr const char* kUserMusicFormats = "MP3, AAC, M4A, OGG, OPUS, FLAC, WAV";
constexpr uint32_t kUserMusicMaxFiles = 2000u; // of a folder; the others are left out, with a line in the log

enum class UserMusicState : uint8_t
{
    Off,      // Not started, or stopped
    Starting, // Reads the folder and the first file; silence
    Playing,
    Nothing,  // There is no file it can play: it has given the music back. Also after the last one turned out to be broken
    Failed,   // No memory, or the VPK has no decoders: it has given the music back
};

struct UserMusicStats
{
    uint32_t files = 0u;         // Found in the folder
    uint32_t skipped = 0u;       // Left out since Start because they cannot be played
    uint32_t tracks = 0u;        // Begun since Start: a new number is a new title
    uint32_t playedMs = 0u;      // Of the current one
    uint32_t sampleRate = 0u;    // Of the current one
    uint32_t channels = 0u;
    uint32_t bitRate = 0u;       // Of the last second or so, bits per second
    uint32_t aheadMs = 0u;       // Read from the card and not yet decoded
    uint32_t aheadLowestMs = 0u; // The least since the first full store, 0 before
    uint32_t cardWaits = 0u;     // Times the decoder had to wait for the card inside a file
    uint32_t decodeMicros = 0u, decodedMs = 0u; // Processor time of the decoder, and how much music it made in it
    uint32_t readMicros = 0u;    // Processor time of the thread that reads, up to the last whole file
    uint32_t memoryBytes = 0u;   // Owned now, module and stack included
    uint32_t codecBytes = 0u;    // The most the decoders of a file took
};

class UserMusicPlayer
{
public:
    UserMusicPlayer();
    ~UserMusicPlayer(); // Stop(0)
    UserMusicPlayer(const UserMusicPlayer&) = delete;
    UserMusicPlayer& operator=(const UserMusicPlayer&) = delete;

    // Makes the folder when it is missing, so that the player finds it. True: it is there.
    static bool MakeFolder(const char* folder = kUserMusicFolder);
    // Files by their names alone, none is opened; at most kUserMusicMaxFiles. For the option row: "MY MUSIC (12)".
    static uint32_t Count(const char* folder = kUserMusicFolder);

    // Takes the mixer's music (its MusicRing) and begins with a file of the folder. The order is random by `seed`, none comes
    // twice before all had their turn, and never one twice in a row; after Stop the same object goes on with the next one.
    // False when it cannot have its memory: nothing has changed then, the original music plays on.
    // True does not promise a sound: State says later whether there was anything to play.
    bool Start(AudioMixer* mixer, const char* folder = kUserMusicFolder, uint32_t seed = 1u);
    // Fades out and then gives everything back, music and memory, in an Update after that. 0: at once.
    void Stop(float fadeSeconds = 0.25f);
    // Once a frame, also in a menu and while the game is paused.
    void Update();

    // It has the mixer's music. False again after Stop and its fade, and on its own in the states Nothing and Failed: the
    // caller lets the original music play then and does not call Start again before the player chooses the option anew.
    bool Active() const;
    // No memory, thread or decoder module is left. After a fading Stop, and after Nothing and Failed, that comes a few Updates
    // later than Active turning false. The module exists once: with two players, Start one only when the other is Released.
    bool Released() const;
    UserMusicState State() const;

    // Fades out within a quarter of a second and in again; the song goes on where it was. For the mute option, a film,
    // whatever silences the other players. It may be set before Start.
    void SetPaused(bool paused);
    // How loud, 0 to 1; 1 at the start. A change glides, a quarter of a second at most, a file that begins has it at once. It stays after Stop.
    void SetVolume(float volume);
    void Next(); // The next file; after LastFile it is Stop
    // The file that is heard now, or right after Start the first one it can play, is the last one: it plays to its end, with
    // no fade and nothing of the next one. Then it is as after Stop: Active() is false, State() Off, Released() a few Updates
    // later, and the next Start with the same seed goes on with the file after it. Start clears it.
    void LastFile();

    // Name of the file without folder and ending, UTF-8, cut to fit; "" when nothing plays. Returns UserMusicStats::tracks, so
    // that a caller sees a new one.
    uint32_t Title(char* out, size_t outBytes) const;

    UserMusicStats Stats() const;
    // Pieces of the mixer in which this music was not there in time, since the program began
    uint32_t Underruns() const;

private:
    struct Impl;
    struct Free
    {
        void operator()(Impl* impl) const;
    };
    void Detach();
    void Close();

    std::unique_ptr<Impl, Free> impl_;
    struct Place // In the random order, behind a file
    {
        uint32_t turn = 0u;
        int32_t file = -1; // That file
        int32_t held = -1; // One that comes a turn later than it should, or it would be heard twice in a row
    };
    uint32_t rememberedSeed_ = 0u, rememberedList_ = 0u; // To go on after Stop
    Place remembered_;
    uint32_t underruns_ = 0u;
    UserMusicState last_ = UserMusicState::Off;
    bool paused_ = false;
    float volume_ = 1.0f;
};

} // namespace fuelgx
