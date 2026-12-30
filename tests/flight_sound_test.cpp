// The sound of the race start flight: found in an archive without a stream index, packed in pieces, played by the flight's
// time and gone with it. The archive here is made up; the game's own is checked when it is there.

#include "test_tmp.h"
#include "fuelgx/race_flight_sound.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace fuelgx;

namespace
{
int checks = 0, failures = 0;
void Check(bool ok, const char* what)
{
    ++checks;
    if (!ok)
        ++failures, std::printf("FAIL: %s\n", what);
}

void Put32(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(b.data() + at, &v, 4u); }

// A record: 24 bytes, the sound's 14 and its samples.
void Add(std::vector<uint8_t>& b, uint32_t link, uint32_t pcmBytes, uint16_t flags)
{
    const size_t at = b.size();
    b.resize(at + 24u + 14u + pcmBytes, 0u);
    Put32(b, at, 14u + pcmBytes);
    Put32(b, at + 4u, 14u);
    Put32(b, at + 8u, pcmBytes);
    Put32(b, at + 16u, 0x329ECCE8u);
    Put32(b, at + 20u, link);
    Put32(b, at + 24u, link);
    Put32(b, at + 28u, 44100u);
    Put32(b, at + 32u, pcmBytes);
    std::memcpy(b.data() + at + 36u, &flags, 2u);
}

void Run(const char* path, const char* what)
{
    SoundRef track, shot;
    Check(FindFlightSounds(path, &track, &shot), what);
    Check(track.sampleRate == 44100u && (track.flags & kSoundZFlagStereo) && !(shot.flags & kSoundZFlagStereo),
          "a stereo track and a mono shot");
    AudioMixer mixer;
    SoundBank bank;
    bank.Start();
    FlightSound sound;
    sound.Step(mixer, bank, true, 0.0f, path);
    bank.LoadNow();
    Check(sound.held() && !sound.trackPlayed() && bank.Stats().samples == 2u && bank.Stats().failed == 0u,
          "held and read, silent while the time stands");
    sound.Step(mixer, bank, true, 0.1f, path);
    Check(sound.trackPlayed(), "the track plays once the time runs");
    sound.Step(mixer, bank, true, 12.3f, path);
    sound.Step(mixer, bank, true, kFlightTrackEnd, path);
    sound.Step(mixer, bank, false, 0.0f, path);
    Check(!sound.held() && bank.Stats().samples == 0u && bank.Stats().adpcmBytes == 0u, "and everything goes with the flight");
}
} // namespace

int main()
{
    const std::string made = fuelgx::test::TmpFile("fuelgx_flight_sound.dpc");
    std::vector<uint8_t> b(0x800u, 0u);
    Put32(b, 0x104u, 1u);
    Add(b, kFlightTrackSound, 200000u, 5u);
    Add(b, kFlightShotSound, 9000u, 1u);
    Put32(b, 0x120u, 2u);
    Put32(b, 0x124u, static_cast<uint32_t>(b.size() - 0x800u));
    if (FILE* f = std::fopen(made.c_str(), "wb"))
    {
        std::fwrite(b.data(), 1u, b.size(), f);
        std::fclose(f);
    }
    Run(made.c_str(), "found in the made-up archive");
    std::remove(made.c_str());
    SoundRef track, shot;
    Check(!FindFlightSounds(made.c_str(), &track, &shot), "no file, no sounds");

    const char* home = std::getenv("HOME");
    const std::string game = std::string(home ? home : "") + "/Projects/fuel-game/RTC/TELEPORT_HELICO.DPC";
    if (FILE* f = std::fopen(game.c_str(), "rb"))
    {
        std::fclose(f);
        Run(game.c_str(), "found in the game's archive");
    }
    std::printf("flight_sound_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
