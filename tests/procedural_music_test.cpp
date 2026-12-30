// Host tests of ProceduralMusicPlayer: off costs nothing, the save bit, broken packs, what the arranger may and may not do,
// clips that start on the beat, a ring that runs dry, threads.
#include "procedural_pack.h"
#include "test_tmp.h"
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/procedural_music.h"
#include "procedural_mix.h"

#include <algorithm>
#include <atomic>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace fuelgx;

namespace
{

int g_checks = 0;
int g_failures = 0;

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

void TestOffIsSilentAndZeroAllocation()
{
    AudioMixer mixer;
    MusicRing fallbackRing;
    mixer.AttachMusic(&fallbackRing);

    ProceduralMusicPlayer proc;
    CHECK(!proc.IsOpen() && proc.HeapBytesUsed() == 0u, "default OFF owns zero heap bytes");

    // Pumping and setting telemetry while OFF must be a complete no-op and allocate nothing.
    ProceduralMusicTelemetry t;
    t.speedMps = 25.0f;
    proc.SetTelemetry(t);
    proc.Pump();
    CHECK(!proc.IsOpen() && proc.HeapBytesUsed() == 0u, "OFF Pump/SetTelemetry allocates zero bytes");

    int16_t stereo[512 * 2] = {};
    mixer.MixStereoFrames(stereo, 512u);
    const AudioTelemetry tel = mixer.GetTelemetry();
    CHECK(tel.peakAbsSample == 0 && tel.nonSilentFrames == 0u, "OFF produces complete silence");
    CHECK(mixer.AttachedMusic() == &fallbackRing, "OFF leaves existing MusicRing attached");

    // Missing pack file latches without allocating persistent heap and leaves fallbackRing intact.
    CHECK(!proc.SetActive(true, &mixer, "/tmp/fuelgx_nonexistent_proc_pack_12345.pack", 7u),
          "missing pack returns false");
    CHECK(!proc.IsOpen() && proc.MissingPackLatched() && proc.HeapBytesUsed() == 0u,
          "missing pack latches cleanly with zero heap");
    CHECK(mixer.AttachedMusic() == &fallbackRing, "missing pack keeps fallback MusicRing attached");

    // Turning option OFF resets the missing-pack latch.
    CHECK(!proc.SetActive(false, &mixer, nullptr, 7u) && !proc.MissingPackLatched() && proc.HeapBytesUsed() == 0u,
          "SetActive(false) clears missing-pack latch with zero heap");
}

void TestSaveBitPersistenceAndLegacyDefault()
{
    PlayerProfileSave fresh;
    CHECK(fresh.options.musicChoice == MusicChoice::Original, "new profile: the original music");

    // Craft an explicit legacy FSV1 v2 save with ext[12] = 0x5F (all lower bits + quality=1, bit 0x80 = 0).
    PlayerProfileSave legacySrc;
    legacySrc.options.useMph = true;
    legacySrc.options.hdrBloomEnabled = true;
    legacySrc.options.navigator3dEnabled = true;
    legacySrc.options.showControlsCard = true;
    legacySrc.options.performance = true;
    legacySrc.options.musicChoice = MusicChoice::Original;

    const char* path = fuelgx::test::TmpFile("fuelgx_proc_music_save_test.sav");
    CHECK(SavePlayerProfileToFile(path, legacySrc), "save without bit 0x80");
    PlayerProfileSave loadedOff;
    CHECK(LoadPlayerProfileFromFile(path, &loadedOff), "load profile without bit 0x80");
    CHECK(loadedOff.options.musicChoice == MusicChoice::Original && loadedOff.options.performance,
          "older save: the original music, while keeping neighbor bits");

    // Procedural (ext[12] bit 0x80) and verify round-trip without clobbering performance.
    legacySrc.options.musicChoice = MusicChoice::Procedural;
    CHECK(SavePlayerProfileToFile(path, legacySrc), "save with bit 0x80");
    PlayerProfileSave loadedOn;
    CHECK(LoadPlayerProfileFromFile(path, &loadedOn), "load profile with bit 0x80");
    CHECK(loadedOn.options.musicChoice == MusicChoice::Procedural &&
              loadedOn.options.performance && loadedOn.options.useMph &&
              loadedOn.options.hdrBloomEnabled && loadedOn.options.navigator3dEnabled &&
              loadedOn.options.showControlsCard,
          "ext[12] bit 0x80 persists cleanly alongside all neighbor flags");

    // Both in turn: a second bit beside those of the race display, which older builds do not read.
    legacySrc.options.musicChoice = MusicChoice::All;
    legacySrc.options.navigatorShown = false;
    CHECK(SavePlayerProfileToFile(path, legacySrc) && LoadPlayerProfileFromFile(path, &loadedOn) &&
              loadedOn.options.musicChoice == MusicChoice::All && !loadedOn.options.navigatorShown && loadedOn.options.raceInfo &&
              loadedOn.options.vibration && loadedOn.options.performance,
          "all is kept beside its neighbours");
    // The second bit alone: the files of the player; the original music to older builds.
    legacySrc.options.musicChoice = MusicChoice::Mine;
    CHECK(SavePlayerProfileToFile(path, legacySrc) && LoadPlayerProfileFromFile(path, &loadedOn) && loadedOn.options.musicChoice == MusicChoice::Mine &&
              !loadedOn.options.navigatorShown && loadedOn.options.performance,
          "my music is kept beside its neighbours");
    legacySrc.options.musicChoice = MusicChoice::Original;
    CHECK(SavePlayerProfileToFile(path, legacySrc) && LoadPlayerProfileFromFile(path, &loadedOn) && loadedOn.options.musicChoice == MusicChoice::Original,
          "back to the original music");
    unlink(path);
}

void TestPackValidationGuards()
{
    const std::vector<uint8_t> valid = BuildTestPack();
    ProceduralPackHeader hdr;
    std::vector<ProceduralClip> clips;
    CHECK(ParseProceduralPackDirectory(valid.data(), valid.size(), valid.size(), &hdr, &clips) && clips.size() == 14u &&
              clips[3].bars == 8u && clips[3].Fits(4u) && !clips[3].Fits(8u) && !clips[8].Fits(3u),
          "a good directory is read");

    AudioMixer mixer;
    ProceduralMusicPlayer proc;
    const auto refused = [&](std::vector<uint8_t> bytes) {
        return !proc.OpenMemory(&mixer, bytes.data(), bytes.size()) && proc.HeapBytesUsed() == 0u &&
               mixer.AttachedMusic() == nullptr;
    };
    std::vector<uint8_t> bad = valid;
    bad[0] = 'X';
    CHECK(refused(bad), "other magic");
    bad = valid;
    bad[4] = 1u;
    CHECK(refused(bad), "the older version");
    bad = valid;
    bad[60] ^= 0xFFu;
    CHECK(refused(bad), "wrong checksum");
    CHECK(refused(std::vector<uint8_t>(valid.begin(), valid.end() - 64)), "cut off");
    std::vector<TestClip> band = Band();
    band[4].bars = 3u;
    CHECK(refused(Pack(band)), "a clip shorter than a cell");
    CHECK(refused(Pack({Band()[0], Band()[11]})), "nothing that can play alone");
}

ProceduralMusicTelemetry Drive(float kmh)
{
    ProceduralMusicTelemetry t;
    t.speedMps = kmh / 3.6f;
    t.hourOfDay = 12.0f;
    return t;
}

// Plays and looks at every block whether what sounds together is allowed to. Returns the sound, mono at 48 kHz.
std::vector<int16_t> Play(ProceduralMusicPlayer& proc, AudioMixer& mixer, float kmh, float seconds,
                          const std::vector<ProceduralClip>& clips, int* wrong, uint32_t* highest = nullptr)
{
    std::vector<int16_t> out;
    int guitar = proc.GetStats().clip[1];
    proc.SetTelemetry(Drive(kmh));
    int16_t block[1024];
    for (uint32_t i = 0u; i < static_cast<uint32_t>(seconds * 48000.0f / 512.0f); ++i)
    {
        proc.Pump(1024u);
        mixer.MixStereoFrames(block, 512u);
        for (uint32_t f = 0u; f < 512u; ++f)
            out.push_back(block[f * 2u]);
        const ProceduralMusicStats s = proc.GetStats();
        if (highest)
            *highest = s.level > *highest ? s.level : *highest;
        if (s.clip[1] >= 0)
        {
            // Neither may a guitar come after one it does not go with, also after a rest
            const ProceduralClip& x = clips[static_cast<size_t>(s.clip[1])];
            if (guitar >= 0 && clips[static_cast<size_t>(guitar)].song == x.song && !x.Fits(static_cast<uint32_t>(guitar)))
                ++*wrong;
            guitar = s.clip[1];
        }
        for (uint32_t a = 0u; a < 4u; ++a)
        {
            for (uint32_t b = a + 1u; b < 4u; ++b)
            {
                if (s.clip[a] < 0 || s.clip[b] < 0)
                    continue;
                const ProceduralClip &x = clips[static_cast<size_t>(s.clip[a])], &y = clips[static_cast<size_t>(s.clip[b])];
                if (!x.Fits(static_cast<uint32_t>(s.clip[b])) || (a > 0u && x.song != y.song))
                    ++*wrong;
            }
        }
    }
    return out;
}

void TestArranger()
{
    const std::vector<uint8_t> pack = BuildTestPack();
    ProceduralPackHeader hdr;
    std::vector<ProceduralClip> clips;
    ParseProceduralPackDirectory(pack.data(), pack.size(), pack.size(), &hdr, &clips);
    AudioMixer mixer;
    MusicRing retail;
    mixer.AttachMusic(&retail);
    ProceduralMusicPlayer proc;
    int wrong = 0;
    CHECK(proc.OpenMemory(&mixer, pack.data(), pack.size(), 1337u), "opens");
    CHECK(mixer.AttachedMusic() != &retail, "takes over the music");
    CHECK(proc.HeapBytesUsed() > 0u && proc.HeapBytesUsed() < 192u * 1024u, "heap %zu", proc.HeapBytesUsed());

    uint32_t highest = 0u;
    Play(proc, mixer, 0.0f, 60.0f, clips, &wrong, &highest);
    ProceduralMusicStats s = proc.GetStats();
    CHECK(highest == 1u && s.clip[2] < 0 && s.clip[3] < 0, "no drums and no bass while parked (level %u)", highest);
    CHECK(mixer.GetTelemetry().peakAbsSample > 500, "but music");

    highest = 0u;
    Play(proc, mixer, 130.0f, 40.0f, clips, &wrong, &highest);
    CHECK(highest == 4u, "the whole band at speed (level %u)", highest);

    // Stopping: the band is gone two bars later at most
    for (int i = 0; i < 60 && proc.GetStats().clip[3] < 0; ++i)
        Play(proc, mixer, 130.0f, 1.0f, clips, &wrong);
    CHECK(proc.GetStats().clip[3] >= 0, "drums play");
    Play(proc, mixer, 0.0f, 3.2f, clips, &wrong);
    s = proc.GetStats();
    CHECK(s.clip[2] < 0 && s.clip[3] < 0 && s.level <= 1u, "band stops with the car");

    Play(proc, mixer, 110.0f, 900.0f, clips, &wrong);
    s = proc.GetStats();
    CHECK(s.sections >= 8u && s.clipsStarted > 60u, "goes on: %u sections, %u clips", s.sections, s.clipsStarted);
    CHECK(wrong == 0, "%d times two clips that do not fit", wrong);
    CHECK(mixer.GetTelemetry().musicUnderruns == 0u, "no gaps");

    proc.SetMuted(true);
    Play(proc, mixer, 110.0f, 2.0f, clips, &wrong);
    const std::vector<int16_t> quiet = Play(proc, mixer, 110.0f, 0.2f, clips, &wrong);
    int loudest = 0;
    for (const int16_t v : quiet)
        loudest = abs(v) > loudest ? abs(v) : loudest;
    CHECK(loudest <= 1, "mute (%d)", loudest);

    proc.Close();
    CHECK(!proc.IsOpen() && proc.HeapBytesUsed() == 0u && mixer.AttachedMusic() == &retail, "leaves nothing behind for the race");
}

// The drums of the pack click on every beat: over all changes of clips the clicks have to stay on the grid
void TestDrumsStayOnTheGrid()
{
    std::vector<TestClip> band = Band();
    for (TestClip& c : band)
        c.hz = c.layer == ProceduralLayer::Drums ? 0.0f : (c.layer == ProceduralLayer::Pad ? 20.0f : 25.0f);
    const std::vector<uint8_t> pack = Pack(band);
    ProceduralPackHeader hdr;
    std::vector<ProceduralClip> clips;
    ParseProceduralPackDirectory(pack.data(), pack.size(), pack.size(), &hdr, &clips);
    AudioMixer mixer;
    ProceduralMusicPlayer proc;
    proc.OpenMemory(&mixer, pack.data(), pack.size(), 5u);
    int wrong = 0;
    const std::vector<int16_t> x = Play(proc, mixer, 130.0f, 240.0f, clips, &wrong);
    std::vector<uint32_t> at;
    for (uint32_t i = 2u; i < x.size(); ++i)
    {
        if (abs(x[i] - x[i - 2u]) > 4000 && (at.empty() || i - at.back() > 4000u))
            at.push_back(i);
    }
    uint32_t on = 0u, off = 0u;
    for (size_t i = 1u; i < at.size(); ++i)
    {
        const int gap = static_cast<int>(at[i] - at[i - 1u]); // A beat is 12000 or 15000 frames at 48 kHz
        if (gap > 16000)
            continue; // A break or a new section
        abs(gap - 12000) <= 3 || abs(gap - 15000) <= 3 ? ++on : ++off;
    }
    CHECK(on > 300u && off == 0u, "%u beats on the grid, %u off it", on, off);
}

// Whatever changes, there is no hole in the music and no sudden step: neither while parked nor on the road, over many arcs
// and changes of the song
void TestFlow()
{
    std::vector<TestClip> band = Band();
    band[11].hz = band[12].hz = band[13].hz = 90.0f; // Even tones only
    const std::vector<uint8_t> pack = Pack(band);
    ProceduralPackHeader hdr;
    std::vector<ProceduralClip> clips;
    ParseProceduralPackDirectory(pack.data(), pack.size(), pack.size(), &hdr, &clips);
    for (const float kmh : {0.0f, 60.0f, 130.0f})
    {
        AudioMixer mixer;
        ProceduralMusicPlayer proc;
        proc.OpenMemory(&mixer, pack.data(), pack.size(), 21u);
        int wrong = 0;
        const std::vector<int16_t> x = Play(proc, mixer, kmh, 400.0f, clips, &wrong);
        double quietest = 1e9, step = 0.0, before = 0.0, all = 0.0;
        for (size_t i = 5u * 48000u; i + 24000u <= x.size(); i += 24000u) // Half seconds, after the start
        {
            double sum = 0.0;
            for (size_t k = i; k < i + 24000u; ++k)
                sum += static_cast<double>(x[k]) * x[k];
            const double rms = sqrt(sum / 24000.0);
            all += sum;
            quietest = rms < quietest ? rms : quietest;
            if (before > 0.0)
                step = fabs(20.0 * log10(rms / before)) > step ? fabs(20.0 * log10(rms / before)) : step;
            before = rms;
        }
        CHECK(proc.GetStats().sections >= 6u, "%.0f km/h: %u arcs", static_cast<double>(kmh), proc.GetStats().sections);
        const double loud = sqrt(all / static_cast<double>(x.size())); // 4581, 4954, 5277 as the pack has it; 3.2 dB more
        CHECK(loud > 6300.0 && loud < 8100.0, "%.0f km/h: as loud as it should be beside freeride.wav (%.0f)", static_cast<double>(kmh), loud);
        CHECK(quietest > 700.0, "%.0f km/h: a hole, only %.0f", static_cast<double>(kmh), quietest);
        CHECK(step < 7.0, "%.0f km/h: a step of %.1f dB", static_cast<double>(kmh), step);
        CHECK(mixer.GetTelemetry().peakAbsSample <= 31790, "%.0f km/h: never above the top (%d)", static_cast<double>(kmh),
              mixer.GetTelemetry().peakAbsSample);
        CHECK(wrong == 0, "%.0f km/h: %d that do not fit", static_cast<double>(kmh), wrong);
    }
}

// A guitar that belongs to the night is hardly heard at noon: only now and then for one that has just been played, or if it
// is all there is
void TestPlaces()
{
    using L = ProceduralLayer;
    std::vector<TestClip> band = {{L::Pad, 2u, 0u, 0u, 0u, true, 110.0f, {}}};
    for (uint32_t i = 0u; i < 4u; ++i)
        band.push_back({L::Harmony, 2u, 0u, 0u, 4u, true, 220.0f + 30.0f * static_cast<float>(i), {}});
    band[1].mood = band[2].mood = kProcMoodNight;
    const auto night = [&](uint32_t* started) {
        const std::vector<uint8_t> pack = Pack(band);
        AudioMixer mixer;
        ProceduralMusicPlayer proc;
        proc.OpenMemory(&mixer, pack.data(), pack.size(), 3u);
        proc.SetTelemetry(Drive(0.0f));
        int16_t block[1024];
        uint32_t heard = 0u, all = 0u;
        for (uint32_t i = 0u; i < 56000u; ++i) // Ten minutes
        {
            proc.Pump(1024u);
            mixer.MixStereoFrames(block, 512u);
            const int c = proc.GetStats().clip[1];
            all += c >= 0 ? 1u : 0u;
            heard += c == 1 || c == 2 ? 1u : 0u;
        }
        *started = all;
        return static_cast<float>(heard) / static_cast<float>(all > 0u ? all : 1u);
    };
    uint32_t all = 0u;
    const float free = night(&all);
    band[1].place = band[2].place = true;
    const float bound = night(&all);
    CHECK(free > 0.3f && bound < 0.15f, "at noon the night has %.2f, bound to its place %.2f", static_cast<double>(free),
          static_cast<double>(bound));
    band[3] = band[1];
    band[4] = band[2];
    night(&all);
    CHECK(all > 5000u, "better a guitar from elsewhere than none (%u)", all);
}

// Our own packs: before the other song comes the band leaves one after the other, bass first, and the drums play on without it.
// A pack that is cut from the game's songs stays as it was.
void TestEbb()
{
    std::vector<TestClip> band = Band();
    band[11].energy = 0u; // Calm drums for the first song
    for (const bool own : {false, true})
    {
        for (TestClip& c : band)
            c.place = own;
        const std::vector<uint8_t> pack = Pack(band);
        int changes = 0, sudden = 0, late = 0;
        for (uint32_t seed = 1u; seed <= 4u; ++seed)
        {
            AudioMixer mixer;
            ProceduralMusicPlayer proc;
            proc.OpenMemory(&mixer, pack.data(), pack.size(), seed);
            proc.SetTelemetry(Drive(130.0f));
            int16_t block[1024];
            float bassGone = -1.0f, drumsGone = -1.0f, guitarNew = -1.0f;
            int guitar = -1;
            ProceduralMusicStats before = proc.GetStats();
            for (uint32_t i = 0u; i < 56000u; ++i) // Ten minutes
            {
                proc.Pump(1024u);
                mixer.MixStereoFrames(block, 512u);
                const ProceduralMusicStats s = proc.GetStats();
                const float at = static_cast<float>(i) * 512.0f / 48000.0f;
                bassGone = s.clip[2] < 0 && before.clip[2] >= 0 ? at : bassGone;
                drumsGone = s.clip[3] < 0 && before.clip[3] >= 0 ? at : drumsGone;
                if (s.clip[1] >= 0 && s.clip[1] != guitar && s.song == before.song)
                    guitarNew = at;
                guitar = s.clip[1] >= 0 ? s.clip[1] : guitar;
                if (s.song != before.song && bassGone > 0.0f && drumsGone > 0.0f)
                {
                    const float bar = static_cast<float>(kBar[before.song]) / static_cast<float>(kRate);
                    ++changes;
                    sudden += drumsGone - bassGone < 3.5f * bar ? 1 : 0;
                    late += guitarNew > drumsGone - 3.5f * bar ? 1 : 0;
                }
                before = s;
            }
            CHECK(mixer.GetTelemetry().musicUnderruns == 0u, "no gaps");
        }
        CHECK(changes >= 8, "%d changes of the song", changes);
        if (own)
            CHECK(sudden == 0 && late == 0, "of %d changes %d with bass and drums gone at once, %d with a guitar that has just come", changes, sudden, late);
        else
            CHECK(sudden == changes, "the pack of the game's songs changes as before (%d of %d)", sudden, changes);
    }
}

void TestSeeds()
{
    const std::vector<uint8_t> pack = BuildTestPack();
    ProceduralPackHeader hdr;
    std::vector<ProceduralClip> clips;
    ParseProceduralPackDirectory(pack.data(), pack.size(), pack.size(), &hdr, &clips);
    uint32_t sum[3] = {};
    const uint32_t seeds[3] = {7u, 7u, 8u};
    for (int i = 0; i < 3; ++i)
    {
        AudioMixer mixer;
        ProceduralMusicPlayer proc;
        proc.OpenMemory(&mixer, pack.data(), pack.size(), seeds[i]);
        int wrong = 0;
        const std::vector<int16_t> x = Play(proc, mixer, 100.0f, 40.0f, clips, &wrong);
        sum[i] = ProceduralCrc32(reinterpret_cast<const uint8_t*>(x.data()), x.size() * 2u);
    }
    CHECK(sum[0] == sum[1] && sum[0] != sum[2], "a seed is a piece, another seed another one");
}

bool IsPack(const char* path)
{
    uint8_t head[6] = {};
    FILE* f = fopen(path, "rb");
    const bool read = f && fread(head, 1u, sizeof(head), f) == sizeof(head);
    if (f)
        fclose(f);
    return read && memcmp(head, "FPM2", 4u) == 0 && head[4] == kProceduralPackVersion;
}

// The faster decoder gives the samples of the one everything else uses, for any bytes.
void TestDecoder()
{
    uint32_t x = 12345u, wrong = 0u;
    for (int round = 0; round < 4000; ++round)
    {
        uint8_t block[kXboxAdpcmMonoBlockBytes * 2u];
        for (uint8_t& b : block)
        {
            x = x * 1664525u + 1013904223u;
            b = static_cast<uint8_t>(x >> 24);
        }
        if ((round & 1) != 0) // Real blocks keep to the table; loud ones reach both ends
            block[2] %= 89u, block[6] %= 89u;
        int16_t a[kXboxAdpcmSamplesPerBlock * 2u], b[kXboxAdpcmSamplesPerBlock * 2u];
        DecodeXboxImaAdpcmStereo(block, sizeof(block), a, kXboxAdpcmSamplesPerBlock);
        procmix::DecodeStereo(block, b);
        wrong += memcmp(a, b, sizeof(a)) != 0 ? 1u : 0u;
        DecodeXboxImaAdpcmMono(block, kXboxAdpcmMonoBlockBytes, a, kXboxAdpcmSamplesPerBlock);
        procmix::DecodeMono(block, b);
        wrong += memcmp(a, b, kXboxAdpcmSamplesPerBlock * 2u) != 0 ? 1u : 0u;
    }
    CHECK(wrong == 0u, "%u blocks differ", wrong);
}

// A thread that gets no time: the music goes and comes back without a click, once, and it is counted as its own.
void TestRunsDry()
{
    AudioMixer mixer;
    MusicRing ring;
    ring.Restart(32000u);
    ring.SetReserve(8192u);
    mixer.AttachMusic(&ring);
    std::vector<int16_t> tone(32768u * 2u);
    for (size_t i = 0u; i < tone.size(); ++i)
        tone[i] = static_cast<int16_t>(12000.0f * sinf(static_cast<float>(i / 2u) * 0.05f));
    std::vector<int16_t> heard;
    const auto mix = [&](int blocks) {
        int16_t out[512 * 2];
        for (int i = 0; i < blocks; ++i)
        {
            mixer.MixStereoFrames(out, 512u);
            heard.insert(heard.end(), out, out + 1024);
        }
    };
    ring.Write(tone.data(), 4096u);
    mix(4);
    CHECK(*std::max_element(heard.begin(), heard.end()) == 0 && mixer.GetTelemetry().musicUnderruns == 0u, "begins only with the reserve");
    ring.Write(tone.data() + 4096u * 2u, 8192u);
    mix(60); // 0.4 s of tone, 0.64 s of time
    const uint32_t dry = mixer.GetTelemetry().musicUnderruns;
    CHECK(dry > 20u, "the time without music is counted (%u)", dry);
    const auto turns = [&](size_t from) { // Between sound and silence, 2 ms and more of it
        int n = 0, still = 96;
        bool sound = false;
        for (size_t i = from; i < heard.size(); i += 2u)
        {
            still = heard[i] == 0 ? still + 1 : 0;
            const bool now = still < 96;
            n += now != sound ? 1 : 0;
            sound = now;
        }
        return n;
    };
    ring.Write(tone.data() + 12288u * 2u, 2048u); // Not enough yet: it does not stutter
    mix(10);
    const size_t before = heard.size();
    ring.Write(tone.data() + 14336u * 2u, 8192u);
    mix(12);
    CHECK(turns(before) == 1 && turns(0u) == 3, "one gap (%d, %d)", turns(before), turns(0u));
    MusicGap gap;
    CHECK(mixer.MusicGaps() == 1u && mixer.GetMusicGap(0u, &gap) && !mixer.GetMusicGap(1u, &gap) && gap.heard && !gap.closed &&
              gap.frames == mixer.GetTelemetry().musicUnderruns * 256u && gap.begin > 4u * 512u,
          "and noted as one, with its length (%u, %u frames)", mixer.MusicGaps(), gap.frames);
    int step = 0;
    for (size_t i = 2u; i < heard.size(); i += 2u)
        step = std::max(step, std::abs(heard[i] - heard[i - 2u]));
    CHECK(step < 900, "no click at either end of the gap (%d)", step); // The tone itself: 400
    mixer.AttachMusic(nullptr);

    const std::vector<uint8_t> pack = BuildTestPack();
    ProceduralMusicPlayer proc;
    const uint32_t others = mixer.GetTelemetry().musicUnderruns;
    CHECK(proc.OpenMemory(&mixer, pack.data(), pack.size(), 3u), "open");
    proc.Pump();
    mix(20);
    CHECK(proc.Underruns() == 0u, "none yet");
    mix(100);
    const uint32_t own = proc.Underruns();
    CHECK(own > 20u && others > 0u && own == mixer.GetTelemetry().musicUnderruns - others, "its own are told apart (%u)", own);
    const uint32_t gaps = mixer.MusicGaps();
    proc.Close();
    mix(20);
    CHECK(proc.Underruns() == own && mixer.AttachedMusic() == nullptr, "closed: nothing more is counted (%u)", proc.Underruns());
    CHECK(mixer.MusicGaps() == gaps + 1u && mixer.GetMusicGap(gaps, &gap) && gap.closed && gap.reserve > 0u && gap.frames == own * 256u,
          "a gap the music did not come back from (%u frames)", gap.frames);

    // The camp jump on the console (25 December 2026): three threads that build ground held every core for 1.2 s right after
    // the start of the music, and 139 pieces were missing in both runs
    CHECK(proc.OpenMemory(&mixer, pack.data(), pack.size(), 3u), "open again");
    const uint32_t jump = proc.Underruns();
    proc.Pump();
    mix(1);
    proc.Pump();
    mix(113); // 1.2 s of 10.7 ms each
    proc.Pump();
    mix(4);
    const uint32_t missing = proc.Underruns() - jump;
    CHECK(missing > 125u && missing < 145u, "a stall of 1.2 s gives what the console counted (%u)", missing);
    CHECK(mixer.MusicGaps() == gaps + 2u && proc.GetStats().lowestFrames < 1024u, "one gap, the ring was empty (%u)",
          proc.GetStats().lowestFrames);

    // Silence that nobody can miss
    mixer.SetMusicStreamGain(0.0f);
    mix(100);
    proc.Pump();
    mix(2);
    CHECK(mixer.GetMusicGap(mixer.MusicGaps() - 1u, &gap) && mixer.MusicGaps() == gaps + 3u && !gap.heard, "volume at zero");
    proc.Close();
}

void TestThreadsAndOptionalStagedPack()
{
    const std::vector<uint8_t> pack = BuildTestPack();
    AudioMixer mixer;
    ProceduralMusicPlayer proc;
    CHECK(proc.OpenMemory(&mixer, pack.data(), pack.size(), 99u), "thread test OpenMemory");

    std::atomic<bool> stop{false};
    std::thread worker([&] {
        while (!stop.load())
        {
            proc.Pump(512u);
            std::this_thread::yield();
        }
    });
    std::thread audio([&] {
        int16_t block[512 * 2];
        while (!stop.load())
            mixer.MixStereoFrames(block, 512u);
    });

    for (int i = 0; i < 120; ++i)
    {
        ProceduralMusicTelemetry t;
        t.speedMps = static_cast<float>((i * 3) % 45);
        t.altitudeMeters = static_cast<float>((i * 40) % 2800);
        t.hourOfDay = static_cast<float>(i % 24);
        t.trees = (i & 1) ? 0.6f : 0.0f;
        proc.SetTelemetry(t);
        proc.SetMuted((i % 25) == 0);
        (void)proc.GetStats();
        std::this_thread::yield();
    }
    stop.store(true);
    worker.join();
    audio.join();
    proc.Close();
    CHECK(proc.HeapBytesUsed() == 0u, "thread stress test closes to zero heap");

    // If the developer staged freeride_proc.pack locally outside git, smoke-test streaming from disk too.
    const char* home = getenv("HOME");
    if (home && home[0])
    {
        const std::string staged = std::string(home) + "/Projects/vita3k/runs/procedural-music/freeride_proc.pack";
        if (IsPack(staged.c_str())) // One of an older version is not opened
        {
            mixer.ResetTelemetry();
            CHECK(proc.Open(&mixer, staged.c_str(), 2026u), "open staged freeride_proc.pack");
            CHECK(proc.HeapBytesUsed() < 256u * 1024u, "staged pack heap %zu < 256 KiB", proc.HeapBytesUsed());
            ProceduralMusicTelemetry cruise;
            cruise.speedMps = 22.0f;
            cruise.altitudeMeters = 900.0f;
            cruise.hourOfDay = 17.5f;
            proc.SetTelemetry(cruise);
            int16_t out[800 * 2];
            for (int i = 0; i < 60 * 6; ++i)
            {
                proc.Pump(1024u);
                mixer.MixStereoFrames(out, 800u);
            }
            const AudioTelemetry tel = mixer.GetTelemetry();
            CHECK(tel.musicUnderruns == 0u && tel.nonSilentFrames > 100000u && tel.peakAbsSample > 500,
                  "staged freeride_proc.pack streams 0 underruns (peak=%d)", tel.peakAbsSample);
            proc.Close();
            CHECK(proc.HeapBytesUsed() == 0u, "staged pack closes cleanly to zero heap");
        }
    }
}

} // namespace

int main()
{
    TestOffIsSilentAndZeroAllocation();
    TestSaveBitPersistenceAndLegacyDefault();
    TestPackValidationGuards();
    TestArranger();
    TestDrumsStayOnTheGrid();
    TestFlow();
    TestPlaces();
    TestEbb();
    TestSeeds();
    TestDecoder();
    TestRunsDry();
    TestThreadsAndOptionalStagedPack();
    printf("procedural_music_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
