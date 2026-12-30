// MUSIC on ALL without the game: a drive and a race with the players of the game, cut down to the places where one source of music follows another.
//   music_all_render FOLDER OUT.wav [SEED]        writes OUT.wav and prints what is heard when
// FOLDER, which has to be the current directory too, holds: game/freeride.wav (markers 1 to 7) and game/TrackLoading.wav in place of the game's files; ride.pack; race_1.pack, race_2.pack ...;
// "ux0:data/fuel/mymusic/freeride" and ".../race" with files. The player's files are decoded by threads, so this waits for them. Build (LIB: tools/build_user_music.sh --host-fast):
//   c++ -std=c++17 -O2 -Iinclude -Isrc tools/music_all_render.cpp src/{music_mix,race_music,game_music,procedural_music,world_sound,user_music,user_music_files,user_music_sound,fuel_audio,dpc_mesh,vita_platform}.cpp
//       -Wl,-undefined,dynamic_lookup $LIB/*.o $LIB/*.a -o music_all_render
#include "../tests/race_story.h"

#include "fuelgx/music_mix.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace fuelgx;

namespace
{

constexpr uint32_t kBlock = 1200u; // 40 steps a second
constexpr float kDt = 0.025f;

struct Change
{
    float at;
    std::string from, to;
};

struct Drive
{
    AudioMixer mixer;
    MusicPlayer songs;
    MusicManager manager;
    ProceduralMusicPlayer made;
    RaceMusicPlayer raceMade;
    MyMusic mine;
    MusicMix mix;
    std::vector<std::string> packs;
    std::vector<int16_t> heard;
    std::vector<Change> changes;
    std::string source, next;
    float since = 0.0f;

    float Now() const { return static_cast<float>(heard.size() / 2u) / static_cast<float>(kAudioMixerSampleRate); }

    void Hear(const std::string& what)
    {
        if (what != next)
            next = what, since = Now();
        if (next != source && Now() - since > 1.0f) // What lasts less is a step on the way
        {
            changes.push_back({since, source, next});
            source = next;
        }
        // The threads of the player's files run by the clock of this computer. While one begins, ends or has too little ready, so does the drive
        const bool busy = !mine.player[0].Released() || !mine.player[1].Released() || (mix.Taken() && !mix.Procedural() && !mix.Mine());
        MusicRing* ring = mix.Mine() ? mixer.AttachedMusic() : nullptr;
        for (int i = 0; busy && i < 25 && !(ring && MusicRing::kFrames - ring->Free() > 4096u); ++i)
            usleep(1000);
        heard.resize(heard.size() + kBlock * 2u);
        mixer.MixStereoFrames(heard.data() + heard.size() - kBlock * 2u, kBlock);
    }

    // A moment of free ride (`ride`) or of a race that has no music of ours
    void Step(bool ride, bool race, float cover)
    {
        MusicMix::Input in;
        in.choice = MusicChoice::All;
        in.here = ride, in.race = race, in.files = true, in.cover = cover, in.dt = kDt;
        mix.Step(in, &mixer, &songs, &manager, &made, &mine, "ride.pack", nullptr);
        if (mix.Procedural())
        {
            ProceduralMusicTelemetry t; // Now fast, now slow, and a stop every four minutes
            const float at = Now();
            t.speedMps = fmodf(at, 240.0f) > 215.0f ? 0.0f : 22.0f + 9.0f * sinf(at * 0.07f);
            t.altitudeMeters = 300.0f;
            made.SetTelemetry(t);
            made.Pump();
        }
        else if (!mix.Taken())
        {
            songs.Update(kDt);
            MusicSituation at;
            manager.Update(&songs, at, kDt);
            songs.Pump();
        }
        char title[96] = "";
        if (mix.Mine())
            mine.player[mix.Place()].Title(title, sizeof(title));
        Hear(mix.Procedural() ? "procedural" : mix.Mine() ? std::string("a file of yours: ") + title : "the game's own (stand-in)");
    }

    // Black screen, while the game's thread does nothing else. Away from a race the game plays TrackLoading; towards one a song of the game goes on
    void Load(float seconds, bool race)
    {
        const bool song = !race && !mix.Taken();
        mix.Close(&made, &mine);
        raceMade.Close();
        if (song)
            manager.Loading(&songs);
        for (float t = 0.0f; t < seconds; t += kDt)
        {
            songs.Pump();
            Hear("loading");
        }
        if (song)
            mix.NewPiece();
        manager.Restart(&songs);
    }
};

bool Save(const char* path, const std::vector<int16_t>& lr)
{
    FILE* f = fopen(path, "wb");
    if (!f)
        return false;
    const auto put = [f](uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i)
            fputc(static_cast<int>((v >> (8 * i)) & 0xFFu), f);
    };
    const uint32_t bytes = static_cast<uint32_t>(lr.size() * 2u);
    fwrite("RIFF", 1u, 4u, f), put(36u + bytes, 4), fwrite("WAVEfmt ", 1u, 8u, f);
    put(16u, 4), put(1u, 2), put(2u, 2), put(kAudioMixerSampleRate, 4), put(kAudioMixerSampleRate * 4u, 4), put(4u, 2), put(16u, 2);
    fwrite("data", 1u, 4u, f), put(bytes, 4);
    const bool ok = fwrite(lr.data(), 2u, lr.size(), f) == lr.size();
    return fclose(f) == 0 && ok;
}

std::string Kind(const std::string& what) { return what.substr(0u, what.find(':')); }

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3 || chdir(argv[1]) != 0)
        return fprintf(stderr, "music_all_render FOLDER OUT.wav [SEED]\n"), 2;
    const uint32_t seed = argc > 3 ? static_cast<uint32_t>(strtoul(argv[3], nullptr, 10)) : 1u;
    static Drive d;
    d.mixer.SetMasterGain(1.0f);
    d.mixer.SetMusicGain(1.0f);
    if (!d.songs.Open(&d.mixer, "game"))
        return fprintf(stderr, "no folder game\n"), 1;
    for (int i = 1; i < 9; ++i)
        if (const std::string p = "race_" + std::to_string(i) + ".pack"; access(p.c_str(), R_OK) == 0)
            d.packs.push_back(p);
    d.manager.Seed(seed);
    d.mix.Seed(seed);

    // Free ride until each kind has followed each other one, 100 minutes at most
    struct Cut
    {
        float from, to;
    };
    std::vector<Cut> cuts;
    std::vector<std::string> pairs;
    size_t looked = 0u;
    while (pairs.size() < 6u && d.Now() < 6000.0f)
    {
        d.Step(true, false, 0.0f);
        for (; looked < d.changes.size(); ++looked)
        {
            const Change& c = d.changes[looked];
            const std::string pair = Kind(c.from) + ">" + Kind(c.to);
            if (c.from.empty() || Kind(c.from) == Kind(c.to) || std::find(pairs.begin(), pairs.end(), pair) != pairs.end())
                continue;
            pairs.push_back(pair);
            cuts.push_back({c.at - 14.0f, c.at + 11.0f});
        }
    }
    for (float t = 0.0f; t < 20.0f; t += kDt)
        d.Step(true, false, 0.0f);

    // Into a race. Whether it has our music is drawn as in the game: race after race until one does
    const race_story::Race r = race_story::Owner();
    for (uint32_t race = seed;; ++race)
    {
        const float leaves = d.Now();
        for (float t = 0.0f; t < 1.0f; t += kDt)
            d.Step(true, false, t);
        d.Load(5.0f, true);
        d.mix.NewRace();
        RaceHeat heat;
        uint32_t tenth = 0u;
        const float begin = d.Now();
        std::vector<const char*> packs;
        for (const std::string& p : d.packs)
            packs.push_back(p.c_str());
        bool ours = false;
        for (float t = 0.0f; t < r.end; t += kDt)
        {
            const RaceSeen seen = race_story::Seen(r, t);
            for (; static_cast<float>(tenth) * 0.1f <= t; ++tenth)
                heat.Step(race_story::Seen(r, static_cast<float>(tenth) * 0.1f), 0.1f);
            MusicMix::RaceInput in;
            in.choice = MusicChoice::All;
            in.here = in.files = true;
            in.race = race, in.down = seen.down, in.cover = std::max(0.0f, 1.0f - t), in.dt = kDt;
            in.packs = packs.data(), in.packCount = static_cast<uint32_t>(packs.size());
            if (!d.mix.StepRace(in, &d.mixer, &d.songs, &d.manager, &d.raceMade))
            {
                d.Step(false, true, 0.0f);
                if (t > 3.0f)
                    break;
                continue;
            }
            if (!d.raceMade.IsOpen())
            {
                d.songs.Pump(); // The song of the game fades out; on the console its own thread makes the rest of it
                d.Hear("loading");
                continue;
            }
            ours = true;
            RaceMusicState s;
            s.phase = seen.over ? RaceMusicState::Finished : seen.going ? RaceMusicState::Racing : t >= r.go - r.count ? RaceMusicState::Countdown : RaceMusicState::Before;
            s.countdown = r.go - t, s.heat = heat.Heat(), s.down = seen.down, s.lastPart = seen.lastPart && seen.going, s.hits = heat.Hits();
            d.raceMade.SetState(s);
            d.raceMade.Pump();
            d.Hear("race music, " + d.packs[static_cast<size_t>(d.mix.Riff())]);
        }
        const float over = d.Now();
        d.Load(5.0f, false);
        for (float t = 0.0f; t < 16.0f; t += kDt)
            d.Step(true, false, std::max(0.0f, 1.0f - t));
        if (ours)
        {
            cuts.push_back({leaves - 8.0f, begin + r.go + 26.0f});
            cuts.push_back({over - 26.0f, d.Now()});
            break;
        }
        if (race > seed + 20u)
            break;
    }

    std::vector<int16_t> out;
    constexpr float kRate = static_cast<float>(kAudioMixerSampleRate);
    for (const Cut& c : cuts)
    {
        const size_t a = static_cast<size_t>(std::max(0.0f, c.from) * kRate), b = std::min(d.heard.size() / 2u, static_cast<size_t>(c.to * kRate)), n = b - a;
        const float at = static_cast<float>(out.size() / 2u) / kRate;
        printf("\n%d:%04.1f  a new passage, %.0f minutes into the drive\n", static_cast<int>(at) / 60, static_cast<double>(fmodf(at, 60.0f)), static_cast<double>(c.from / 60.0f));
        for (const Change& x : d.changes)
            if (x.at > c.from && x.at < c.to)
            {
                const float when = at + x.at - static_cast<float>(a) / kRate;
                printf("%d:%04.1f  %s -> %s\n", static_cast<int>(when) / 60, static_cast<double>(fmodf(when, 60.0f)), x.from.c_str(), x.to.c_str());
            }
        const size_t fade = static_cast<size_t>(0.8f * kRate);
        for (size_t i = 0u; i < n; ++i)
        {
            const float g = std::min(1.0f, static_cast<float>(std::min(i, n - i)) / static_cast<float>(fade));
            for (size_t k = 0u; k < 2u; ++k)
                out.push_back(static_cast<int16_t>(static_cast<float>(d.heard[(a + i) * 2u + k]) * g));
        }
        out.resize(out.size() + static_cast<size_t>(1.2f * kRate) * 2u);
    }
    printf("\n%zu of 6 kinds of change; gaps in the mixer: %u\n", pairs.size(), d.mixer.MusicGaps());
    for (uint32_t n = 0u; n < d.mixer.MusicGaps(); ++n)
    {
        MusicGap gap;
        if (!d.mixer.GetMusicGap(n, &gap))
            continue;
        const float at = static_cast<float>(gap.begin) / kRate;
        const Change* before = nullptr;
        for (const Change& x : d.changes)
            before = x.at <= at + 0.05f ? &x : before;
        printf("  at %.2f s of the drive for %.0f ms, %s, %s; %.2f s after %s -> %s\n", static_cast<double>(at), static_cast<double>(gap.frames) * 1000.0 / static_cast<double>(kRate),
               gap.heard ? "heard" : "volume at zero", gap.closed ? "until the music was ended" : "then it went on", before ? static_cast<double>(at - before->at) : 0.0,
               before ? before->from.c_str() : "", before ? before->to.c_str() : "");
    }
    return Save(argv[2], out) ? 0 : 1;
}
