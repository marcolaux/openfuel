// Which music plays in free ride (MusicMix): the rules over 10,000 pieces, and an hour with the two real players.
#include "procedural_pack.h"
#include "race_pack.h"
#include "user_music_stand_in.h"

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/music_mix.h"
#include "fuelgx/music_packs.h"
#include "fuelgx/race_alone.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <algorithm>
#include <string>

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

namespace
{

constexpr float kSongs[6] = {113.0f, 119.0f, 65.0f, 117.0f, 92.0f, 130.0f}; // As long as those of freeride.wav

struct Dice
{
    uint32_t state;
    float operator()()
    {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) / 16777216.0f;
    }
};

// The rules with a model of all three. `cut`: seconds after which a race or a jump cuts in, on average; 0: never.
// `file`: mean length of the player's files, half to one and a half times that; 0: there are none. `damaged`: all of them are.
void TestDraws(float cut, uint32_t seed, bool packs = true, float file = 0.0f, bool damaged = false)
{
    constexpr float kDt = 0.1f;
    constexpr uint32_t kPieces = 10000u;
    MusicMix mix;
    mix.Seed(seed);
    Dice dice{seed};
    int song = 0;
    float songLeft = 0.0f, silent = 0.0f, restIn = 60.0f, rest = 0.0f, fileLeft = 0.0f;
    bool plays = false, open = false, files = file > 0.0f;
    double time[3] = {}, all = 0.0;
    std::vector<uint8_t> kinds; // 0 original, 1 procedural, 2 a file
    uint32_t pieces = 0u, abrupt = 0u, both = 0u;
    float gain = 1.0f, away = 0.0f, next = cut > 0.0f ? cut * 2.0f * dice() : 1.0e9f;
    while (kinds.size() < kPieces)
    {
        next -= kDt;
        if (next <= 0.0f)
        {
            next = cut * 2.0f * dice();
            away = 1.0f;
            open = plays = false;
            fileLeft = 0.0f;
        }
        MusicMix::Seen s;
        s.choice = MusicChoice::All;
        s.here = away <= 0.0f;
        away -= kDt;
        s.there = packs;
        s.files = files;
        s.open = open;
        s.songPlays = plays;
        s.songLeft = plays ? songLeft : 1.0e9f;
        s.rests = rest > 0.0f;
        s.light = s.rests;
        s.dt = kDt;
        if (fileLeft > 0.0f && (fileLeft -= kDt) <= 0.0f)
            mix.NewPiece(); // As Step does when the player has come to the end of the file
        const MusicMix::Do d = mix.Decide(s);
        if (mix.Pieces() != pieces)
        {
            pieces = mix.Pieces();
            kinds.push_back(d.procedural ? 1u : d.file ? 2u : 0u);
            if (d.file)
            {
                fileLeft = file * (0.5f + dice());
                files = !damaged;
            }
        }
        both += (d.procedural && d.file) || (d.file && plays && silent > kDt);
        if (s.here)
        {
            all += kDt;
            time[d.procedural ? 1 : d.file ? 2 : 0] += kDt;
        }
        if (open && !d.procedural && s.here)
            abrupt += gain > 0.05f;
        gain = d.gain;
        open = d.procedural;
        if (d.fadeSong > 0.0f)
            silent = d.fadeSong;
        if (silent > 0.0f && (silent -= kDt) <= 0.0f)
            plays = false;
        if (d.file)
            plays = false;
        else if (!open && !plays && silent <= 0.0f && s.here)
        {
            plays = true;
            song = static_cast<int>(dice() * 6.0f) % 6;
            songLeft = kSongs[song];
        }
        if (plays && (songLeft -= kDt) <= 0.0f)
            songLeft = kSongs[song = (song + 1) % 6];
        if (rest > 0.0f)
            rest -= kDt;
        else if ((restIn -= kDt) <= 0.0f)
        {
            rest = 9.0f;
            restIn = -110.0f * logf(1.0f - dice() * 0.999f);
        }
    }
    uint32_t runs[3][8] = {}, longest[3] = {}, count[3] = {}, after[3][3] = {};
    uint32_t run = 0u;
    for (size_t i = 0u; i < kinds.size(); ++i)
    {
        ++count[kinds[i]];
        if (i > 0u)
            ++after[kinds[i - 1u]][kinds[i]];
        ++run;
        if (i + 1u == kinds.size() || kinds[i + 1u] != kinds[i])
        {
            ++runs[kinds[i]][std::min(run, 7u)];
            longest[kinds[i]] = std::max(longest[kinds[i]], run);
            run = 0u;
        }
    }
    const MusicShares& want = kMusicShares[packs][file > 0.0f && !damaged];
    const double share[3] = {time[0] / all, time[1] / all, time[2] / all};
    printf("%s, packs %s, files of %.0f s%s: %.1f %% original, %.1f %% procedural, %.1f %% my music (pieces %u, %u, %u; longest run %u, %u, %u); "
           "mean piece %.0f s; ends in a rest %u, without %u\n",
           cut > 0.0f ? "with races and jumps" : "free ride alone", packs ? "yes" : "no", static_cast<double>(file), damaged ? ", damaged" : "", 100.0 * share[0], 100.0 * share[1], 100.0 * share[2],
           count[0], count[1], count[2], longest[0], longest[1], longest[2], all / kPieces, mix.Rested(), mix.Unrested());
    const float wants[3] = {want.original, want.procedural, want.mine};
    for (int k = 0; k < 3; ++k)
    {
        CHECK(fabs(share[k] - static_cast<double>(wants[k])) < 0.025, "share of the time of kind %d: %.3f, not %.2f", k, share[k], static_cast<double>(wants[k]));
        if (count[k] < 100u || count[k] + 100u > kPieces)
            continue;
        CHECK(runs[k][1] && runs[k][2] && runs[k][3], "runs of every length");
        const double usual = static_cast<double>(count[k]) / kPieces;
        for (int b = 0; b < 3; ++b)
            if (const double n = after[b][0] + after[b][1] + after[b][2]; n > 1000.0)
                CHECK(fabs(after[b][k] / n - usual) < 0.05, "a draw does not look at the last one: %d after %d %.2f, else %.2f", k, b, after[b][k] / n, usual);
    }
    CHECK(abrupt == 0u && both == 0u, "cut off %u times, two at once %u times", abrupt, both);
}

void Put(std::vector<uint8_t>* to, const char* tag) { to->insert(to->end(), tag, tag + 4); }

// A file like freeride.wav: six songs, each a tone of its own, between the markers 1 to 7.
constexpr uint32_t kWavRate = 8000u;
std::vector<uint8_t> SongsFile()
{
    std::vector<uint8_t> pcm;
    std::vector<uint32_t> marks;
    uint32_t at = 0u;
    for (int i = 0; i < 6; ++i)
    {
        marks.push_back(at);
        const uint32_t frames = static_cast<uint32_t>(kSongs[i]) * kWavRate;
        for (uint32_t k = 0u; k < frames; ++k)
            PutLe16(&pcm, static_cast<uint16_t>(static_cast<int16_t>(8000.0f * sinf(6.2831853f * static_cast<float>(200 + 50 * i) * static_cast<float>(k % kWavRate) / static_cast<float>(kWavRate)))));
        at += frames;
    }
    marks.push_back(at - 8u);
    std::vector<uint8_t> labels, cues, out;
    PutLe32(&cues, static_cast<uint32_t>(marks.size()));
    Put(&labels, "adtl");
    for (uint32_t i = 0u; i < marks.size(); ++i)
    {
        PutLe32(&cues, i + 1u);
        PutLe32(&cues, marks[i]);
        Put(&cues, "data");
        PutLe32(&cues, 0u);
        PutLe32(&cues, 0u);
        PutLe32(&cues, marks[i]);
        Put(&labels, "labl");
        PutLe32(&labels, 6u);
        PutLe32(&labels, i + 1u);
        labels.push_back(static_cast<uint8_t>('1' + i));
        labels.push_back(0u);
    }
    Put(&out, "RIFF");
    PutLe32(&out, static_cast<uint32_t>(4u + 24u + 8u + pcm.size() + 8u + cues.size() + 8u + labels.size()));
    Put(&out, "WAVE");
    Put(&out, "fmt ");
    PutLe32(&out, 16u);
    PutLe16(&out, 1u);
    PutLe16(&out, 1u);
    PutLe32(&out, kWavRate);
    PutLe32(&out, kWavRate * 2u);
    PutLe16(&out, 2u);
    PutLe16(&out, 16u);
    Put(&out, "data");
    PutLe32(&out, static_cast<uint32_t>(pcm.size()));
    out.insert(out.end(), pcm.begin(), pcm.end());
    Put(&out, "cue ");
    PutLe32(&out, static_cast<uint32_t>(cues.size()));
    out.insert(out.end(), cues.begin(), cues.end());
    Put(&out, "LIST");
    PutLe32(&out, static_cast<uint32_t>(labels.size()));
    out.insert(out.end(), labels.begin(), labels.end());
    return out;
}

bool WriteFile(const std::string& path, const std::vector<uint8_t>& bytes)
{
    FILE* f = fopen(path.c_str(), "wb");
    const bool ok = f && fwrite(bytes.data(), 1u, bytes.size(), f) == bytes.size();
    if (f)
        fclose(f);
    return ok;
}

// The two players as the game has them, 40 steps a second.
struct Game
{
    static constexpr uint32_t kBlock = 1200u;
    static constexpr float kDt = 0.025f;
    AudioMixer mixer;
    MusicPlayer songs;
    MusicManager manager;
    ProceduralMusicPlayer made;
    MyMusic mine;
    MusicMix mix;
    std::string pack;
    MusicMix::Input in;
    float silent = 0.0f, longest = 0.0f; // Seconds of silence
    float steepest = 0.0f;               // Fall of the loudest sample from one step to the next, as a part of what is usual
    float last = 0.0f;
    size_t heapOfSongs = 0u;
    float madeFor = 0.0f, ran = 0.0f;
    std::vector<int16_t> out = std::vector<int16_t>(kBlock * 2u);

    void Step(MusicChoice choice, bool here = true, float cover = 0.0f, bool race = false)
    {
        in.choice = choice;
        in.here = here;
        in.race = race;
        in.cover = cover;
        in.dt = kDt;
        mix.Step(in, &mixer, &songs, &manager, &made, &mine, pack.c_str(), nullptr);
        if (mix.Procedural())
        {
            made.Pump();
            madeFor += kDt;
        }
        else if (!mix.Taken())
        {
            songs.Update(kDt);
            MusicSituation at;
            at.race = here ? MusicRace::None : at.race;
            manager.Update(&songs, at, kDt);
            songs.Pump();
        }
        ran += kDt;
        mixer.MixStereoFrames(out.data(), kBlock);
        int peak = 0;
        for (const int16_t v : out)
            peak = std::max(peak, abs(static_cast<int>(v)));
        silent = peak < 40 ? silent + kDt : 0.0f; // -58 dB
        longest = std::max(longest, silent);
        steepest = std::max(steepest, last - static_cast<float>(peak));
        last = static_cast<float>(peak);
        CHECK(mix.Procedural() == made.IsOpen(), "the one that plays is open");
        CHECK(made.IsOpen() || made.HeapBytesUsed() == 0u, "memory given back");
    }
    void Run(MusicChoice choice, float seconds)
    {
        for (float t = 0.0f; t < seconds; t += kDt)
            Step(choice);
    }
    void Forget() { silent = longest = steepest = 0.0f; }
};

void TestPlayers()
{
    char root[] = "/tmp/fuelgx_mixXXXXXX";
    CHECK(mkdtemp(root) != nullptr, "temporary directory");
    const std::string songs = std::string(root) + "/freeride.wav", pack = std::string(root) + "/made.pack";
    CHECK(WriteFile(songs, SongsFile()) && WriteFile(pack, BuildTestPack()), "made up files");
    {
        Game g;
        CHECK(g.songs.Open(&g.mixer, root), "open");
        g.manager.Seed(5u);
        g.mix.Seed(11u);
        g.pack = pack;
        g.Run(MusicChoice::Original, 20.0f);
        CHECK(!g.made.IsOpen() && g.songs.Playing(), "the original music");
        CHECK(g.songs.SectionLeft() < 131.0f, "a song and its end are known: %.1f", static_cast<double>(g.songs.SectionLeft()));

        // Today's gap: the music begins anew
        g.Forget();
        g.manager.Restart(&g.songs);
        g.Run(MusicChoice::Original, 10.0f);
        const float today = g.longest;

        // The option while something plays, both ways
        g.Forget();
        g.Run(MusicChoice::Procedural, 2.0f);
        CHECK(!g.mix.Procedural() && g.songs.Playing(), "the song fades first");
        g.Run(MusicChoice::Procedural, 10.0f);
        CHECK(g.mix.Procedural() && !g.songs.Playing(), "then the other one plays");
        const float to = g.longest;
        g.Forget();
        g.Run(MusicChoice::Original, 2.0f);
        CHECK(g.mix.Procedural(), "it fades first");
        g.Run(MusicChoice::Original, 10.0f);
        CHECK(!g.mix.Procedural() && g.songs.Playing() && g.made.HeapBytesUsed() == 0u, "then a song");
        const float from = g.longest;
        // Changed one's mind within the fade
        g.Run(MusicChoice::Procedural, 12.0f);
        g.Run(MusicChoice::Original, 1.0f);
        g.Run(MusicChoice::Procedural, 5.0f);
        CHECK(g.mix.Procedural(), "it stays");
        g.Run(MusicChoice::Original, 12.0f);
        g.Run(MusicChoice::Procedural, 1.0f);
        g.Run(MusicChoice::Original, 12.0f);
        CHECK(!g.mix.Procedural() && g.songs.Playing(), "a song again");

        // Closed from outside for a jump, a film or a race
        g.Run(MusicChoice::Procedural, 12.0f);
        g.made.Close();
        g.Run(MusicChoice::Procedural, 5.0f);
        CHECK(g.mix.Procedural(), "it comes back by itself");
        g.Step(MusicChoice::Procedural, false);
        CHECK(!g.made.IsOpen(), "not in a race");
        for (int i = 0; i < 200; ++i)
            g.Step(MusicChoice::Procedural, false);
        CHECK(g.songs.Playing(), "which has the game's own");
        g.Run(MusicChoice::Procedural, 5.0f);
        CHECK(g.mix.Procedural(), "after it");

        // Two hours of both in turn
        g.Forget();
        const uint32_t before = g.mix.Pieces();
        g.madeFor = g.ran = 0.0f;
        uint32_t changes = 0u;
        bool was = g.mix.Procedural();
        for (float t = 0.0f; t < 7200.0f; t += Game::kDt)
        {
            g.Step(MusicChoice::All);
            changes += g.mix.Procedural() != was;
            was = g.mix.Procedural();
        }
        printf("both in turn, real players: %.0f minutes, %u pieces, %u changes, %.0f %% procedural; longest silence %.2f s; "
               "today's gap %.2f s, changing the option %.2f and %.2f s\n",
               static_cast<double>(g.ran / 60.0f), g.mix.Pieces() - before, changes, static_cast<double>(100.0f * g.madeFor / g.ran),
               static_cast<double>(g.longest), static_cast<double>(today), static_cast<double>(to), static_cast<double>(from));
        CHECK(changes >= 4u, "both kinds were heard");
        const float allowed = today + 0.75f; // The ends of the fades are below the limit of silence as well
        CHECK(g.longest <= allowed && to <= allowed && from <= allowed, "no silence longer than today's");

        // The files of the player
        namespace stand = user_music_stand_in;
        g.Run(MusicChoice::Original, 10.0f);
        g.Forget();
        stand::starts = stand::seeds = stand::seed = 0u;
        g.Run(MusicChoice::Mine, 2.0f);
        CHECK(!g.mix.Mine() && g.songs.Playing(), "the song fades first");
        g.Run(MusicChoice::Mine, 6.0f);
        CHECK(g.mix.Mine() && g.mine.player[0].State() == UserMusicState::Playing && !g.songs.Playing() && stand::starts == 1u, "then a file plays");
        for (int i = 0; i < 3; ++i) // Into a race, while something loads and behind it
            g.Step(MusicChoice::Mine, false, 1.0f, false);
        CHECK(!g.mix.Mine() && !g.mine.player[0].Active() && !g.mine.player[1].Active(), "nothing is held while something loads");
        for (int i = 0; i < 400; ++i)
            g.Step(MusicChoice::Mine, false, 0.0f, true);
        CHECK(g.mix.Mine() && stand::starts == 2u && stand::race, "a race plays from its own folder");
        g.Run(MusicChoice::Mine, 10.0f);
        CHECK(g.mix.Mine() && stand::starts == 3u && !stand::race, "and the free ride after it from the other one");
        g.mix.Close(&g.made, &g.mine);
        g.Run(MusicChoice::Mine, 10.0f);
        CHECK(g.mix.Mine() && stand::starts == 4u, "after a jump as well");
        CHECK(stand::seeds == 1u, "always the same seed, so that the order of the files goes on: %u", stand::seeds);
        CHECK(g.longest <= allowed, "no silence longer than today's: %.2f", static_cast<double>(g.longest));
        g.Run(MusicChoice::Procedural, 2.0f);
        CHECK(g.mix.Mine(), "it fades first");
        g.Run(MusicChoice::Procedural, 10.0f);
        CHECK(g.mix.Procedural() && !g.mine.player[0].Active(), "then the generated music");
        g.Run(MusicChoice::Mine, 2.0f);
        CHECK(g.mix.Procedural(), "which fades as well");
        g.Run(MusicChoice::Mine, 10.0f);
        CHECK(g.mix.Mine() && !g.made.IsOpen() && g.made.HeapBytesUsed() == 0u, "and a file again");
        g.Run(MusicChoice::All, 600.0f);
        CHECK(!g.mix.Mine() && stand::starts == 5u, "ALL without files is without them");
        CHECK(g.longest <= allowed && stand::fadesAsked == 0u, "no silence longer than today's: %.2f", static_cast<double>(g.longest));
        g.Run(MusicChoice::Original, 15.0f);
        for (const bool race : {true, false}) // Only one of the two folders is empty
        {
            (race ? stand::raceFiles : stand::files) = 0u;
            const auto go = [&](bool there) {
                for (float t = 0.0f; t < 15.0f; t += Game::kDt)
                    g.Step(MusicChoice::Mine, !there, 0.0f, there);
            };
            g.Forget();
            for (int i = 0; i < 2; ++i) // There and back, twice
            {
                go(race);
                CHECK(!g.mix.Taken() && g.songs.Playing() && g.mix.NoFiles(race ? 1u : 0u), "the original music where the folder is empty");
                go(!race);
                CHECK(g.mix.Mine() && stand::race == !race && !g.mix.NoFiles(race ? 0u : 1u), "the files in the other place");
            }
            CHECK(g.longest <= allowed, "no silence longer than today's: %.2f", static_cast<double>(g.longest));
            stand::files = stand::raceFiles = 3u;
            g.Run(MusicChoice::Original, 15.0f);
        }
        // All three in turn, an hour and a half, with jumps
        {
            g.Forget();
            g.in.files = true;
            stand::length = 4800u; // Two minutes
            uint32_t starts = stand::starts, changes = 0u, step = 0u;
            float t[3] = {};
            int was = -1;
            for (float at = 0.0f; at < 5400.0f; at += Game::kDt, ++step)
            {
                if (step % 60000u == 59999u) // A jump: black, closed, there again
                {
                    for (const float cover : {0.3f, 0.7f, 1.0f})
                        g.Step(MusicChoice::All, true, cover);
                    g.mix.Close(&g.made, &g.mine);
                }
                g.Step(MusicChoice::All);
                const int now = g.mix.Mine() ? 2 : g.mix.Procedural() ? 1 : 0;
                t[now] += Game::kDt;
                changes += now != was;
                was = now;
            }
            printf("all three, real players: %.0f, %.0f, %.0f minutes, %u changes, %u files; longest silence %.2f s\n", static_cast<double>(t[0] / 60.0f),
                   static_cast<double>(t[1] / 60.0f), static_cast<double>(t[2] / 60.0f), changes, stand::starts - starts, static_cast<double>(g.longest));
            CHECK(t[0] > 60.0f && t[1] > 60.0f && t[2] > 60.0f && stand::starts >= starts + 3u, "all of them were heard");
            CHECK(g.longest <= allowed + 0.3f, "no silence much longer than today's: %.2f", static_cast<double>(g.longest));
            stand::files = 0u; // Damaged files only: the folder has names, none can be played
            g.Run(MusicChoice::Original, 10.0f);
            starts = stand::starts;
            g.Run(MusicChoice::All, 1800.0f);
            CHECK(!g.mix.Mine() && stand::starts <= starts + 1u, "asked for once, then never again: %u", stand::starts - starts);
            stand::files = 3u;
            stand::length = 0u;
            g.in.files = false;
            g.Run(MusicChoice::Original, 15.0f);
        }
        CHECK(stand::overlaps == 0u, "never two of them at once: %u", stand::overlaps);
        // The volume of the player's files is for ALL alone
        for (int v = 0; v < kMineVolumeCount; ++v)
        {
            g.in.mineVolume = v;
            for (const bool race : {false, true})
                for (const MusicChoice choice : {MusicChoice::Mine, MusicChoice::All, MusicChoice::Procedural, MusicChoice::Original})
                {
                    g.Step(choice, !race, 0.0f, race);
                    CHECK(stand::volume == (choice == MusicChoice::All ? static_cast<float>(kMineVolumes[v]) / 100.0f : 1.0f), "%d: %f", v, static_cast<double>(stand::volume));
                }
        }
        g.in.mineVolume = 0;
        g.Run(MusicChoice::Original, 15.0f);
        for (const bool memory : {true, false}) // An empty folder, or no memory
        {
            stand::files = 0u;
            stand::memory = memory;
            const uint32_t starts = stand::starts;
            g.Forget();
            g.Run(MusicChoice::Mine, 30.0f);
            CHECK(!g.mix.Taken() && g.mix.NoFiles(0u) && g.songs.Playing() && stand::starts == starts + 1u, "the original music instead, asked for once");
            CHECK(g.longest <= allowed, "and soon: %.2f", static_cast<double>(g.longest));
            stand::files = 3u;
            stand::memory = true;
            g.Run(MusicChoice::Original, 3.0f);
            g.Run(MusicChoice::Mine, 10.0f);
            CHECK(g.mix.Mine(), "files that came later play when it is chosen again");
            g.Run(MusicChoice::Original, 10.0f);
            CHECK(!g.mix.Taken() && g.songs.Playing(), "a song again");
        }

        // No pack, and a damaged one
        g.Run(MusicChoice::Original, 10.0f);
        for (const char* bad : {"/none.pack", "/bad.pack"})
        {
            g.pack = std::string(root) + bad;
            CHECK(WriteFile(std::string(root) + "/bad.pack", std::vector<uint8_t>(5000u, 0x5Au)), "damaged file");
            for (const MusicChoice choice : {MusicChoice::Procedural, MusicChoice::All})
            {
                g.Run(choice, 30.0f);
                CHECK(!g.mix.Procedural() && g.songs.Playing() && g.made.HeapBytesUsed() == 0u, "the original music instead");
                g.Run(MusicChoice::Original, 3.0f);
            }
        }
        g.made.Close();
        g.songs.Close();
    }
    for (const char* name : {"/freeride.wav", "/made.pack", "/bad.pack"})
        unlink((std::string(root) + name).c_str());
    rmdir(root);
}

// The two kinds of release: with and without the packs, which the player can also copy to the card later.
void TestPacks()
{
    const auto look = [](std::initializer_list<const char*> files, bool onlyPackage = false) {
        return LookForMusicPacks([&](const char* path) {
            for (const char* f : files)
                if (strcmp(f, path) == 0)
                    return true;
            return false;
        }, onlyPackage);
    };
    const auto played = [](MusicChoice stored, const MusicPacks& p, bool race) { return MusicPlayed(stored, race ? !p.race.empty() : p.ride); };
    const MusicPacks none = look({}), tide = look({"app0:music/freeride_proc.pack"}), race = look({"ux0:data/fuel/MUSIC/race_diesel.pack"}),
                     all = look({"app0:music/freeride_proc.pack", "app0:music/race_motor.pack", "ux0:data/fuel/MUSIC/race_motor.pack", "app0:music/race_longroad.pack"});
    CHECK(!none.Any() && tide.Any() && race.Any() && all.Any(), "one pack is enough");
    CHECK(all.race.size() == 2u && all.race[0] == "ux0:data/fuel/MUSIC/race_motor.pack" && all.race[1] == "app0:music/race_longroad.pack", "the card's wins, one for each riff");
    CHECK(!look({"ux0:data/fuel/MUSIC/race_motor.pack"}, true).Any(), "a test of the package does not see the card");
    constexpr MusicChoice kP = MusicChoice::Procedural, kO = MusicChoice::Original;
    CHECK(MusicPlayed(kP, none.Any()) == kO && MusicPlayed(kP, tide.Any()) == kP, "shown as ORIGINAL without packs, back with them");
    CHECK(played(kP, none, false) == kO && played(kP, none, true) == kO, "none: the original music");
    CHECK(played(kP, tide, false) == kP && played(kP, tide, true) == kO, "only Tide: races play the original");
    CHECK(played(kP, race, false) == kO && played(kP, race, true) == kP, "only a race pack: free ride plays the original");
    for (const MusicChoice c : {kO, MusicChoice::Mine, MusicChoice::All})
        CHECK(MusicPlayed(c, false) == c && MusicPlayed(c, true) == c, "the others are there without a pack");
    const auto round = [](bool packs, int step) {
        std::vector<MusicChoice> all;
        MusicChoice c = MusicChoice::Original;
        do
            all.push_back(c), c = MusicBeside(c, step, packs);
        while (c != MusicChoice::Original && all.size() < 9u);
        return all;
    };
    using Row = std::vector<MusicChoice>;
    CHECK(round(true, 1) == (Row{kO, kP, MusicChoice::Mine, MusicChoice::All}) && round(true, -1) == (Row{kO, MusicChoice::All, MusicChoice::Mine, kP}), "ALL is the last one");
    CHECK(round(false, 1) == (Row{kO, MusicChoice::Mine, MusicChoice::All}) && round(false, -1) == (Row{kO, MusicChoice::All, MusicChoice::Mine}), "without PROCEDURAL");
    CHECK(MusicBeside(kP, 1, false) == MusicChoice::Mine && MusicBeside(kP, -1, false) == MusicChoice::All, "from what is shown, not from what is stored");
    for (const auto& packs : kMusicShares)
        for (const MusicShares& w : packs)
            CHECK(fabsf(w.original + w.procedural + w.mine - 1.0f) < 1.0e-6f, "all of the time");
}

// Races: one draw each, a riff by the number, soft changes, the game's own music when there is no pack.
void TestRaces()
{
    char root[] = "/tmp/fuelgx_mixrXXXXXX";
    CHECK(mkdtemp(root) != nullptr, "temporary directory");
    const std::string folder(root);
    const std::string names[3] = {folder + "/a.pack", folder + "/b.pack", folder + "/c.pack"};
    const std::vector<uint8_t> pack = race_pack::Tones();
    CHECK(WriteFile(folder + "/track1.wav", SongsFile()) && WriteFile(folder + "/freeride.wav", SongsFile()), "made up songs");
    for (const std::string& name : names)
        CHECK(WriteFile(name, pack), "made up pack");
    {
        constexpr float kDt = 0.025f;
        AudioMixer mixer;
        MusicPlayer songs;
        MusicManager manager;
        RaceMusicPlayer made;
        ProceduralMusicPlayer ride;
        MyMusic mine;
        MusicMix mix;
        namespace stand = user_music_stand_in;
        manager.Seed(4u);
        mix.Seed(77u);
        CHECK(songs.Open(&mixer, root), "open");
        const char* packs[3] = {names[0].c_str(), names[1].c_str(), names[2].c_str()};
        MusicMix::RaceInput in;
        in.dt = kDt;
        in.packs = packs;
        in.packCount = 3u;
        std::vector<int16_t> out(2400u);
        float silent = 0.0f, longest = 0.0f;
        int peak = 0;
        const auto run = [&](MusicChoice choice, float seconds, bool here = true) {
            in.choice = choice;
            in.here = here;
            for (float t = 0.0f; t < seconds; t += kDt)
            {
                if (mix.StepRace(in, &mixer, &songs, &manager, &made))
                {
                    RaceMusicState state;
                    state.phase = RaceMusicState::Racing;
                    state.heat = 2.0f;
                    state.down = in.down;
                    made.SetState(state);
                    made.Pump();
                }
                else
                {
                    MusicMix::Input at;
                    at.choice = choice;
                    at.race = here;
                    at.files = in.files;
                    at.dt = kDt;
                    mix.Step(at, &mixer, &songs, &manager, &ride, &mine, "", "");
                    if (!mix.Taken())
                    {
                        songs.Update(kDt);
                        manager.Update(&songs, MusicSituation(), kDt);
                        songs.Pump();
                    }
                }
                CHECK(!made.IsOpen() || stand::alive == 0u, "never the memory of both");
                mixer.MixStereoFrames(out.data(), 1200u);
                peak = 0;
                for (const int16_t v : out)
                    peak = std::max(peak, abs(static_cast<int>(v)));
                silent = peak < 40 ? silent + kDt : 0.0f;
                longest = std::max(longest, silent);
                CHECK(made.IsOpen() || made.HeapBytesUsed() == 0u, "memory given back");
            }
        };
        const auto next = [&](uint32_t race) { // As the game loads one
            made.Close();
            mix.Close(&ride, &mine);
            mix.NewRace();
            in.race = race;
        };
        next(4u);
        run(MusicChoice::Original, 6.0f);
        CHECK(!made.IsOpen() && songs.Playing(), "the game's own by default");
        run(MusicChoice::Procedural, 2.0f);
        CHECK(!made.IsOpen(), "a song fades first");
        run(MusicChoice::Procedural, 8.0f);
        CHECK(made.IsOpen() && !songs.Playing() && mix.Riff() == 1, "then ours, riff %d", mix.Riff());
        in.down = true;
        run(MusicChoice::Procedural, 0.25f);
        run(MusicChoice::Procedural, 1.0f);
        in.down = false;
        run(MusicChoice::Procedural, 8.0f);
        CHECK(made.IsOpen() && peak > 40, "the band is back after a crash");
        run(MusicChoice::Original, 1.0f);
        CHECK(made.IsOpen(), "it fades");
        run(MusicChoice::Original, 6.0f);
        CHECK(!made.IsOpen() && songs.Playing(), "a song again");
        for (uint32_t race = 5u; race < 9u; ++race)
        {
            const int before = mix.Riff();
            next(race);
            run(MusicChoice::Procedural, 1.5f);
            CHECK(made.IsOpen() && mix.Riff() == static_cast<int>(race % 3u) && mix.Riff() != before, "neighbours differ");
            next(race);
            run(MusicChoice::Procedural, 1.5f);
            CHECK(made.IsOpen() && mix.Riff() == static_cast<int>(race % 3u), "a restart keeps the riff");
        }
        run(MusicChoice::Procedural, 2.0f, false);
        CHECK(!made.IsOpen(), "the race was left");

        // Both in turn: one draw a race, restarts included, never the same riff twice in a row
        uint32_t ours = 0u, same = 0u, changed = 0u;
        int last = mix.Riff();
        for (uint32_t i = 0u; i < 2000u; ++i)
        {
            next(i % 7u == 0u ? 12u : i);
            run(MusicChoice::All, 0.025f);
            songs.Stop(0.0f);
            run(MusicChoice::All, 0.05f);
            const bool open = made.IsOpen();
            ours += open;
            same += open && mix.Riff() == last;
            last = open ? mix.Riff() : last;
            run(MusicChoice::All, 0.05f);
            changed += made.IsOpen() != open;
        }
        printf("races, both in turn: %u of 2000 procedural\n", ours);
        CHECK(ours > 1340u && ours < 1460u && same == 0u && changed == 0u, "%u ours, the same riff %u times, changed in the race %u times", ours, same, changed);

        // With files of the player, with and without packs
        for (const uint32_t count : {3u, 0u})
        {
            in.files = true;
            in.packCount = count;
            uint32_t kinds[3] = {};
            for (uint32_t i = 0u; i < 2000u; ++i)
            {
                next(i);
                run(MusicChoice::All, 0.025f);
                songs.Stop(0.0f);
                run(MusicChoice::All, 0.1f);
                ++kinds[made.IsOpen() ? 1 : mix.Mine() ? 2 : 0];
            }
            const MusicShares& want = kMusicShares[count > 0u][1];
            printf("races, files too, packs %u: %u original, %u procedural, %u my music\n", count, kinds[0], kinds[1], kinds[2]);
            CHECK(fabsf(static_cast<float>(kinds[0]) / 2000.0f - want.original) < 0.03f && fabsf(static_cast<float>(kinds[1]) / 2000.0f - want.procedural) < 0.03f, "the shares");
        }
        // The option changes in the middle of a race: every way, the memory of both never at once, no long silence
        in.packCount = 3u;
        next(20u);
        run(MusicChoice::Mine, 10.0f);
        CHECK(mix.Mine(), "a file");
        silent = longest = 0.0f;
        for (int i = 0; i < 3; ++i)
        {
            run(MusicChoice::Procedural, 12.0f);
            CHECK(made.IsOpen() && !mix.Mine(), "to the generated music");
            run(MusicChoice::Mine, 12.0f);
            CHECK(!made.IsOpen() && mix.Mine(), "and back");
            run(MusicChoice::All, 12.0f);
            run(MusicChoice::Original, 12.0f);
            CHECK(!made.IsOpen() && !mix.Mine() && songs.Playing(), "and to the song");
        }
        printf("option changed in a race: longest silence %.2f s\n", static_cast<double>(longest));
        CHECK(longest < 1.4f, "silence of %.2f s", static_cast<double>(longest));
        // Names in the folder, but none can be played: something else is drawn for the same race
        stand::raceFiles = 0u;
        uint32_t heard[3] = {};
        for (uint32_t i = 0u; i < 60u; ++i)
        {
            next(i);
            run(MusicChoice::Original, 0.05f); // Chosen anew, so the folder is looked at again
            next(i);
            run(MusicChoice::All, 12.0f);
            ++heard[made.IsOpen() ? 1 : mix.Mine() ? 2 : 0];
            CHECK(made.IsOpen() || songs.Playing(), "something plays");
        }
        CHECK(heard[2] == 0u && heard[1] > 30u && heard[1] < 54u, "%u original, %u procedural, %u files", heard[0], heard[1], heard[2]);
        stand::raceFiles = 3u;
        in.files = false;
        mix.Close(&ride, &mine);
        CHECK(stand::alive == 0u && stand::overlaps == 0u, "all given back");

        // No pack, a damaged one, none at all
        CHECK(WriteFile(names[0], std::vector<uint8_t>(9000u, 0x5Au)), "damaged file");
        for (const uint32_t race : {0u, 3u})
        {
            next(race);
            songs.Stop(0.0f);
            in.packCount = race == 0u ? 3u : 0u;
            run(MusicChoice::Procedural, 8.0f);
            CHECK(!made.IsOpen() && songs.Playing(), "the game's own instead");
        }
        made.Close();
        songs.Close();
    }
    for (const std::string& name : names)
        unlink(name.c_str());
    unlink((folder + "/track1.wav").c_str());
    unlink((folder + "/freeride.wav").c_str());
    rmdir(root);
}

// Without rivals the clock drives the music.
void TestAlone()
{
    const auto heat = [](float spare) {
        RaceHeat h;
        RaceSeen s;
        s.going = true;
        for (int i = 0; i < 600; ++i)
        {
            AgainstClock(&s, spare);
            h.Step(s, 0.1f);
        }
        return h.Heat();
    };
    const float far = heat(40.0f), near = heat(8.0f), last = heat(1.0f);
    CHECK(far > 0.8f && far < 1.5f && near > far + 0.3f && last > 2.55f, "heat with 40, 8 and 1 s to spare: %.2f %.2f %.2f", static_cast<double>(far),
          static_cast<double>(near), static_cast<double>(last));
    const float times[3] = {100.0f, 120.0f, 150.0f};
    CHECK(fabsf(SpareForMedal(times, 0.5f, 40.0f) - 10.0f) < 0.01f, "ahead of gold");
    CHECK(fabsf(SpareForMedal(times, 0.5f, 58.0f) - 2.0f) < 0.01f, "gold is lost, silver is not");
    CHECK(SpareForMedal(times, 0.5f, 90.0f) > 10.0f, "nothing left to win");
    CHECK(SpareForGate(20.0f, 300.0f, 30.0f) == 10.0f && SpareForGate(20.0f, 120.0f, 0.0f) == 10.0f, "until the next gate");
}

// Never the same song of the game twice in a row, however often the music begins anew.
struct Listener final : MusicOutput
{
    std::vector<uint32_t> queue;
    std::string file;
    bool playing = false;
    void Start(const char* name) override
    {
        file = name;
        playing = true;
        queue.clear();
    }
    void Stop(float) override { playing = false; }
    bool Playing() const override { return playing; }
    void Queue(const MusicSection& section, bool clear) override
    {
        if (clear)
            queue.clear();
        queue.push_back(section.startCrc);
    }
    int Queued() const override { return static_cast<int>(queue.size()); }
};

void TestNoSongTwice()
{
    MusicManager manager;
    manager.Seed(3u);
    manager.SetVaried(true);
    Listener out;
    uint32_t last = 0u, same = 0u;
    const MusicSituation free;
    Dice dice{9u};
    for (int turn = 0; turn < 500; ++turn)
    {
        manager.Restart(&out);
        uint32_t heard = 0u;
        const int songs = 1 + static_cast<int>(dice() * 5.0f);
        for (int i = 0; i < 100; ++i)
            manager.Update(&out, free, 0.1f);
        for (int k = 0; k < songs && !out.queue.empty(); ++k)
        {
            heard = out.queue.front();
            same += heard == last;
            last = heard;
            out.queue.erase(out.queue.begin());
            for (int i = 0; i < 10; ++i)
                manager.Update(&out, free, 0.1f);
        }
    }
    CHECK(last != 0u && same == 0u, "the same song twice in a row %u times", same);
}

} // namespace

int main()
{
    TestPacks();
    TestDraws(0.0f, 1u);
    TestDraws(400.0f, 2u);
    TestDraws(0.0f, 3u, true, 240.0f);
    TestDraws(0.0f, 4u, false, 240.0f);
    TestDraws(0.0f, 5u, false);
    TestDraws(400.0f, 6u, true, 200.0f);
    TestDraws(0.0f, 7u, true, 30.0f);
    TestDraws(0.0f, 8u, true, 1500.0f); // Whole records in one file
    TestDraws(0.0f, 9u, true, 240.0f, true);
    TestNoSongTwice();
    TestAlone();
    TestRaces();
    TestPlayers();
    printf("music_mix_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
