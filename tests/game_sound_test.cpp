// Sounds of the game outside the vehicles, with an archive made up here.
#include "fuelgx/game_sound.h"
#include "fuelgx/world_sound.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>

using namespace fuelgx;

static int g_failures = 0, g_checks = 0;

#define CHECK(cond, ...)                                    \
    do                                                      \
    {                                                       \
        ++g_checks;                                         \
        if (!(cond))                                        \
        {                                                   \
            ++g_failures;                                   \
            printf("FAIL [%s:%d]: ", __FILE__, __LINE__);   \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
        }                                                   \
    } while (0)

// One record per sector run, as ReadStreamedObjectRecord expects them
struct MadeUpArchive
{
    std::string path, data = std::string(2048, '\0');
    StreamIndexTable index;

    MadeUpArchive(const char* dir, const char* name) : path(std::string(dir) + "/" + name)
    {
        index.clusters.resize(1u);
    }

    void Add(uint32_t link, const std::vector<int16_t>& pcm, uint32_t cls = kClassCrcSoundZ)
    {
        const uint32_t bytes = static_cast<uint32_t>(pcm.size() * 2u);
        const uint32_t header[6] = {bytes, 0u, bytes, 0u, cls, link};
        const uint32_t at = static_cast<uint32_t>(data.size() / 2048u);
        data.append(reinterpret_cast<const char*>(header), sizeof(header));
        data.append(reinterpret_cast<const char*>(pcm.data()), bytes);
        data.resize((data.size() + 2047u) / 2048u * 2048u);
        index.linkToIndex[link] = static_cast<uint32_t>(index.streamedLinkIds.size());
        index.streamedLinkIds.push_back(link);
        index.resolvedObjectSectors.push_back(at);
        index.objSectorCounts.push_back(static_cast<uint32_t>(data.size() / 2048u) - at);
    }

    void Write() const
    {
        FILE* f = fopen(path.c_str(), "wb");
        CHECK(f && fwrite(data.data(), 1u, data.size(), f) == data.size(), "cannot write %s", path.c_str());
        if (f)
            fclose(f);
    }
};

// Interleaved when `right` is not 0
static std::vector<int16_t> Tone(uint32_t frames, float left, float right = 0.0f)
{
    std::vector<int16_t> out;
    for (uint32_t i = 0u; i < frames; ++i)
    {
        const float s = sinf(static_cast<float>(i) * 0.05f);
        out.push_back(static_cast<int16_t>(s * left));
        if (right != 0.0f)
            out.push_back(static_cast<int16_t>(s * right));
    }
    return out;
}

static void Loudness(AudioMixer* mixer, uint32_t frames, float out[2])
{
    std::vector<int16_t> lr(frames * 2u);
    mixer->MixStereoFrames(lr.data(), frames);
    out[0] = out[1] = 0.0f;
    for (uint32_t i = 0u; i < frames * 2u; ++i)
        out[i & 1u] = fmaxf(out[i & 1u], fabsf(static_cast<float>(lr[i])));
}

static void TestBank(const char* dir)
{
    MadeUpArchive archive(dir, "bank.dpc");
    archive.Add(10u, Tone(1000u, 8000.0f));
    archive.Add(11u, Tone(1000u, 8000.0f, 2000.0f));
    archive.Add(12u, Tone(1000u, 8000.0f), 0x12345678u);
    archive.Write();
    const auto ref = [&](uint32_t link, uint16_t flags) {
        return SoundRef{archive.path.c_str(), &archive.index, link, 0u, 44100u, flags};
    };

    AudioMixer mixer;
    SoundBank bank;
    CHECK(bank.Start(), "start");
    const int mono = bank.Acquire(ref(10u, kSoundZFlag16Bit | kSoundZFlagLooping), false);
    const int stereo = bank.Acquire(ref(11u, kSoundZFlag16Bit | kSoundZFlagStereo), false);
    const int other = bank.Acquire(ref(12u, kSoundZFlag16Bit), false);
    const int missing = bank.Acquire(ref(13u, kSoundZFlag16Bit), false);
    CHECK(!bank.Ready(mono) && bank.Stats().loading == 4u, "nothing is ready before it has been read");
    bank.LoadNow();
    CHECK(bank.Ready(mono) && bank.Ready(stereo) && !bank.Ready(other) && !bank.Ready(missing), "what is no sound fails");
    CHECK(bank.Stats().failed == 2u && bank.Stats().adpcmBytes == 3u * 16u * 36u, "%u bytes", bank.Stats().adpcmBytes);
    CHECK(bank.Looping(mono) && !bank.Looping(stereo) && fabsf(bank.Seconds(mono) - 1000.0f / 44100.0f) < 1e-6f, "header");
    CHECK(bank.Acquire(ref(10u, kSoundZFlag16Bit), false) == mono, "the same sound is there once");
    const int exact = bank.Acquire(ref(10u, kSoundZFlag16Bit), true);
    CHECK(exact != mono, "but PCM is another copy");
    bank.LoadNow();
    CHECK(bank.Stats().pcmBytes == 2000u, "%u", bank.Stats().pcmBytes);

    VoiceId left = kInvalidVoiceId, right = kInvalidVoiceId;
    {
        AudioMixer::Batch voices(&mixer);
        left = bank.Play(voices, stereo, false, 1.0f, 1.0f, 0.0f, &right);
        CHECK(voices.Playing(left) && voices.Playing(right), "two voices");
        CHECK(bank.Play(voices, missing, false, 1.0f, 1.0f, 0.0f) == kInvalidVoiceId, "nothing to play");
    }
    float level[2];
    Loudness(&mixer, 800u, level);
    CHECK(fabsf(level[0] - 8000.0f) < 400.0f && fabsf(level[1] - 2000.0f) < 100.0f, "sides %f %f", level[0], level[1]);

    bank.Release(mono);
    bank.Sweep();
    CHECK(bank.Ready(mono), "still used once");
    mixer.StopAllVoices();
    for (const int sample : {mono, stereo, other, missing, exact})
        bank.Release(sample);
    bank.Sweep();
    CHECK(bank.Stats().samples == 0u, "all are free again");
    bank.Stop();
}

static void TestMenu(const char* dir)
{
    // Links of BACK (mono) and START (stereo)
    MadeUpArchive archive(dir, "shared.dpc");
    archive.Add(0x7E7237DCu, Tone(4000u, 6000.0f));
    archive.Add(0xB5BFC607u, Tone(4000u, 9000.0f, 3000.0f));
    archive.Write();

    AudioMixer mixer;
    SoundBank bank;
    GameSoundSystem game;
    game.PlayMenuSound(MenuSound::Back); // Before the start: nothing happens
    bank.Start();
    game.Start(&mixer, &bank, {archive.path.c_str(), &archive.index});
    CHECK(!game.MenuSoundsReady() && bank.Stats().samples == 12u && bank.Stats().failed == 10u, "%u failed",
          bank.Stats().failed);
    const auto voices = [&] { return mixer.GetTelemetry().activeVoiceCount; };
    game.PlayMenuSound(MenuSound::Confirm);
    CHECK(voices() == 0u, "a missing sound is silent");
    game.PlayMenuSound(MenuSound::Back);
    game.PlayMenuSound(MenuSound::Back);
    CHECK(voices() == 2u, "repeated calls overlap");
    game.PlayMenuSoundOnce(MenuSound::Back);
    CHECK(voices() == 2u, "unless asked not to");
    game.PlayMenuSoundOnce(MenuSound::Start);
    CHECK(voices() == 4u, "stereo takes two voices");
    game.StopMenuSound(MenuSound::Start);
    CHECK(voices() == 2u, "stop");
    float level[2];
    Loudness(&mixer, 6000u, level);
    CHECK(voices() == 0u && level[0] > 5000.0f && level[0] == level[1], "they end by themselves");
    game.Stop();
    CHECK(bank.Stats().samples == 0u, "nothing stays");
    bank.Stop();

    GameSoundSystem without;
    bank.Start();
    without.Start(&mixer, &bank, SoundArchive());
    without.PlayMenuSound(MenuSound::Back);
    CHECK(!without.MenuSoundsReady() && voices() == 0u, "no archive, no sounds");
}

static bool Near(float a, float b) { return fabsf(a - b) < 1e-4f; }

static void TestWorldLevels()
{
    CHECK(SoundDaylight(5.0f) == 0.0f && SoundDaylight(6.0f) == 0.5f && SoundDaylight(6.5f) == 1.0f, "morning");
    CHECK(SoundDaylight(17.5f) == 1.0f && SoundDaylight(18.0f) == 0.5f && SoundDaylight(23.0f) == 0.0f, "evening");

    // Standing at noon in a meadow without trees
    WorldSoundInput in;
    in.meadow = 0.5f;
    WorldSoundLevels l = ReadWorldSoundLevels(in);
    CHECK(Near(l.wind[0], 0.8f) && Near(l.wind[1], 0.2f) && l.wind[2] == 0.0f && l.wind[3] == 0.0f, "calm: weak wind");
    CHECK(Near(l.insects[0], 0.1f) && l.insects[1] == 0.0f, "insects of the day %f", l.insects[0]);
    CHECK(l.rain[0] == 0.0f && l.rain[1] == 0.0f && l.thunder == 0.0f, "no weather");
    in.hour = 22.0f;
    l = ReadWorldSoundLevels(in);
    CHECK(l.insects[0] == 0.0f && Near(l.insects[1], 0.1f), "crickets at night");
    in.trees = 1.0f;
    CHECK(ReadWorldSoundLevels(in).insects[1] == 0.0f, "none in the forest");
    in.trees = 0.0f;
    in.rain = 0.1f;
    CHECK(ReadWorldSoundLevels(in).insects[1] == 0.0f, "none in the rain");
    in.rain = 0.0f;
    in.listener.eye[1] = 3500.0f;
    l = ReadWorldSoundLevels(in);
    CHECK(l.insects[1] == 0.0f && Near(l.wind[3], 0.5f), "above 2500 m the wind of the height");
    in.listener.eye[1] = 0.0f;
    in.speed = 30.0f;
    l = ReadWorldSoundLevels(in);
    CHECK(l.wind[0] == 0.0f && l.insects[1] == 0.0f, "speed drowns wind and insects");
    in.speed = 0.0f;
    in.wind = 0.75f * 27.0f;
    l = ReadWorldSoundLevels(in);
    CHECK(l.wind[0] == 0.0f && Near(l.wind[1], 0.5f) && Near(l.wind[2], 0.5f), "strong wind");
    in.rain = 0.25f;
    in.cloud = 1.0f;
    l = ReadWorldSoundLevels(in);
    CHECK(Near(l.rain[0], 0.3f) && Near(l.rain[1], 0.1f) && Near(l.thunder, 0.08f), "rain %f %f thunder %f", l.rain[0],
          l.rain[1], l.thunder);
    in.speed = 30.0f;
    l = ReadWorldSoundLevels(in);
    CHECK(Near(l.rain[0], 0.15f) && Near(l.thunder, 0.056f), "half of the rain is left at speed");
}

static void TestWorld(const char* dir)
{
    MadeUpArchive archive(dir, "world.dpc");
    const std::vector<int16_t> tone = Tone(4410u, 8000.0f);
    // Loops, birds, frogs, checkpoint, bolts, both tornados; countdown and start in stereo
    for (const uint32_t link : {0xE57DEAE4u, 0x18334842u, 0x173E0310u, 0x98FAE742u, 0x0724680Bu, 0xFA6ACAADu, 0x24C9DAC7u,
                                0xE370FB0Bu, 0x1E3E59ADu, 0x90A42228u, 0xBA45ABF9u, 0x34DFD07Cu, 0x636CF8F6u, 0x422A91B8u,
                                0xCCB0EA3Du, 0xE65163ECu, 0x4E00AE4Bu, 0x2D585A17u, 0xD016F8B1u, 0x5E8C8334u, 0x746D0AE5u,
                                0x63EB8487u, 0x35718954u, 0x6AF28191u, 0x1144EA5Du, 0x4D7889EAu,
                                0xEFE65BEBu, 0x321C67B8u})
        archive.Add(link, tone);
    for (const uint32_t link : {0x8F3EFA56u, 0x3844E71Fu, 0x148D4275u})
        archive.Add(link, Tone(4410u, 8000.0f, 8000.0f));
    archive.Write();

    AudioMixer mixer;
    SoundBank bank;
    WorldSoundSystem world;
    const float dt = 1.0f / 30.0f;
    const auto voices = [&] { return mixer.GetTelemetry().activeVoiceCount; };
    const auto run = [&](const WorldSoundInput& in, float seconds) {
        float level[2] = {};
        for (int i = 0; i < static_cast<int>(seconds / dt + 0.5f); ++i)
        {
            world.Step(in, dt);
            Loudness(&mixer, 1600u, level);
        }
        return fmaxf(level[0], level[1]);
    };
    WorldSoundInput in;
    world.Step(in, dt); // Before the start: nothing happens
    bank.Start();
    world.Start(&mixer, &bank, {archive.path.c_str(), &archive.index}, 7u);
    CHECK(bank.Stats().samples == 27u, "%u samples", bank.Stats().samples);

    run(in, 1.0f);
    CHECK(world.Stats().loops == 2u, "weak and medium wind, %u", world.Stats().loops);
    world.Mute();
    float level[2];
    Loudness(&mixer, 1600u, level);
    Loudness(&mixer, 1600u, level);
    CHECK(level[0] == 0.0f && world.Stats().loops == 2u, "the pause is silent and stops nothing");
    CHECK(run(in, 0.2f) > 4000.0f, "and goes on afterwards");
    in.speed = 30.0f;
    run(in, 1.1f);
    CHECK(world.Stats().loops == 0u && voices() == 0u, "fast: the loops end");

    // Birds: five of them, each with at most 6 s of waiting and 5 s of singing
    in = WorldSoundInput();
    in.trees = 1.0f;
    run(in, 60.0f);
    const uint32_t birds = world.Stats().birds;
    CHECK(birds >= 5u * 5u && birds <= 5u * 10u, "%u birds in a minute", birds);
    CHECK(world.Stats().frogs == 0u, "frogs want rain");
    in.racing = true;
    run(in, 12.0f);
    const uint32_t before = world.Stats().birds;
    run(in, 20.0f);
    CHECK(world.Stats().birds == before, "no birds in a race");
    in.racing = false;
    in.hour = 23.0f;
    in.rain = 1.0f;
    run(in, 30.0f);
    CHECK(world.Stats().birds == before && world.Stats().frogs > 0u, "frogs in the rain of the night");

    in = WorldSoundInput();
    in.cloud = 1.0f;
    run(in, 10.0f);
    CHECK(world.Stats().strikes == 0u, "thunder only with a strike of lightning.h");
    in.strike = true;
    in.strikeAt[0] = 2000.0f;
    run(in, dt);
    in.strike = false;
    run(in, 10.0f);
    CHECK(world.Stats().strikes == 1u, "%u strikes", world.Stats().strikes);

    // A race: 3, 2, 1, go, two gates, a restart
    in = WorldSoundInput();
    in.speed = 30.0f;
    run(in, 12.0f);
    in.countdown = true;
    for (float left = 5.0f; left > 0.0f; left -= dt)
    {
        in.remaining = left;
        run(in, dt);
    }
    CHECK(world.Stats().countdowns == 3u, "%u numbers", world.Stats().countdowns);
    run(in, 0.0f);
    in.countdown = false;
    in.racing = true;
    run(in, dt);
    CHECK(voices() >= 2u && world.Stats().checkpoints == 0u && world.VehicleDuck() == 1.0f, "go");
    in.gates = 1u;
    run(in, dt);
    CHECK(world.Stats().checkpoints == 1u && Near(world.VehicleDuck(), 0.15f), "the vehicles step back");
    run(in, 0.5f);
    CHECK(fabsf(world.VehicleDuck() - 0.65f) < 0.01f, "and return, %f", world.VehicleDuck());
    in.gates = 0u;
    run(in, 1.0f);
    in.silentGates = true;
    in.gates = 1u;
    run(in, dt);
    CHECK(world.Stats().checkpoints == 1u && world.VehicleDuck() == 1.0f, "nothing on a restart or without gate sounds");
    run(in, 1.0f);
    CHECK(voices() == 0u, "all over, %u", voices());

    // Things that come and go with their samples
    in.tornado = true;
    in.tornadoAt[2] = 300.0f;
    CHECK(run(in, 0.2f) > 8000.0f && bank.Stats().samples == 29u && voices() == 2u, "small tornado, %u", voices());
    in.motherTornado = true;
    run(in, 0.2f);
    CHECK(bank.Stats().samples == 29u && voices() == 3u, "the big one has a stereo sound, %u", voices());
    in.tornadoAt[2] = 2000.0f;
    run(in, 0.2f);
    CHECK(voices() == 2u, "out of range only that is left, %u", voices());
    in.tornado = false;
    in.helicopter = true;
    in.helicopterAt[0] = 150.0f;
    run(in, 0.2f);
    CHECK(bank.Stats().samples == 28u && voices() == 1u, "helicopter, %u", voices());
    in.helicopter = false;
    in.f14 = true;
    in.f14At[1] = 1100.0f;
    run(in, 0.2f);
    CHECK(bank.Stats().samples == 28u && voices() == 1u, "F14, %u", voices());
    in.f14At[1] = 1300.0f;
    run(in, 0.2f);
    CHECK(voices() == 0u, "too far away, %u", voices());
    in.f14 = false;
    run(in, dt);
    CHECK(bank.Stats().samples == 27u && voices() == 0u, "gone");

    // Burnt trunks: full to 5 m, gone at 50 m
    in.speed = 30.0f;
    in.fires = 1;
    in.fireAt[0][2] = 4.0f;
    const float near = run(in, 0.3f);
    CHECK(bank.Stats().samples == 28u && voices() == 1u && near > 6000.0f, "a fire at 4 m, %f", near);
    in.fireAt[0][2] = 40.0f;
    run(in, 0.3f);
    const float far = run(in, 0.3f);
    CHECK(far < 0.5f * near && voices() == 1u, "quieter at 40 m, %f", far);
    in.fireAt[0][2] = 60.0f;
    run(in, 0.2f);
    CHECK(voices() == 0u, "gone at 60 m");
    in.fires = 2;
    in.fireAt[0][2] = 3.0f;
    in.fireAt[1][2] = 8.0f;
    run(in, 0.2f);
    CHECK(voices() == 2u && bank.Stats().samples == 28u && world.Stats().fires == 2u, "two of them share the sample");
    in.fires = 0;
    run(in, dt);
    CHECK(bank.Stats().samples == 27u && voices() == 0u, "out");

    // Hits of loose objects: heard once their sample is there, not twice over itself, and the sample is held
    in.hits = 1;
    in.hit[0].object = 1u;
    in.hit[0].soundLinkId = 0x321C67B8u;
    in.hit[0].at[2] = 3.0f;
    in.hit[0].speed = 10.0f;
    run(in, dt);
    in.hits = 0;
    run(in, dt);
    CHECK(world.Stats().hits == 1u && voices() == 1u && bank.Stats().samples == 28u, "a hit, %u", world.Stats().hits);
    in.hits = 1;
    run(in, dt); // Still sounding
    in.hits = 0;
    run(in, 0.3f);
    CHECK(world.Stats().hits == 1u && voices() == 0u, "once, %u", world.Stats().hits);
    in.hits = 1;
    in.hit[0].at[2] = 200.0f;
    run(in, dt);
    in.hits = 0;
    run(in, 0.3f);
    CHECK(world.Stats().hits == 1u && voices() == 0u, "too far away");
    in.hits = 1;
    in.hit[0].thrown = true;
    run(in, dt);
    in.hits = 0;
    run(in, 0.3f);
    CHECK(world.Stats().hits == 2u, "thrown by the tornado it carries farther");
    CHECK(ObjectHitPitch(10.0f) == 1.0f, "the pitch of a hit");

    world.Stop();
    CHECK(bank.Stats().samples == 0u, "nothing stays");
    bank.Stop();
}

int main()
{
    char dir[] = "/tmp/fuelgx_game_sound_XXXXXX";
    if (!mkdtemp(dir))
        return 1;
    TestBank(dir);
    TestMenu(dir);
    TestWorldLevels();
    TestWorld(dir);
    for (const char* name : {"/bank.dpc", "/shared.dpc", "/world.dpc"})
        remove((std::string(dir) + name).c_str());
    remove(dir);
    printf("game_sound_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
