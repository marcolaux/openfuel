// Music rules, with markers and tracks made up here.
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/game_music.h"
#include "fuelgx/music_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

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

static WavCueTable Cues(std::initializer_list<std::pair<const char*, uint32_t>> list)
{
    WavCueTable cues;
    for (const auto& cue : list)
    {
        WavCueMarker marker;
        marker.nameCrc = DpcNameId(cue.first);
        marker.sampleFrame = cue.second;
        cues.markers.push_back(marker);
    }
    return cues;
}

static MusicSection Section(const char* first, const char* last, MusicSwitch when)
{
    return {DpcNameId(first), DpcNameId(last), when};
}

// Plays `total` frames in pieces of `piece`; the joints as "from>to" in frames.
static std::string Joints(MusicSequencer& sequencer, uint32_t total, uint32_t piece, uint32_t position)
{
    std::string joints;
    int empty = 0;
    while (total > 0u)
    {
        uint32_t at = 0u, frames = 0u;
        if (!sequencer.Next(piece < total ? piece : total, &at, &frames))
            return joints + " end";
        if (frames == 0u)
        {
            if (++empty > 20)
                return joints + " stuck";
            continue;
        }
        empty = 0;
        if (at != position)
            joints += (joints.empty() ? "" : " ") + std::to_string(position) + ">" + std::to_string(at);
        position = at + frames;
        total -= frames;
    }
    return joints;
}

static void TestSequencer()
{
    const WavCueTable cues = Cues({{"a", 0}, {"x", 100}, {"x", 200}, {"x", 300}, {"NOD", 400}, {"x", 500}, {"x", 600},
                                   {"x", 700}, {"x", 800}, {"aend", 1000}, {"b", 2000}, {"x", 2100}, {"bend", 2300}});
    for (uint32_t piece : {7u, 64u, 1000u, 5000u}) // The size of a piece must not matter
    {
        MusicSequencer s;
        s.Start(&cues, 3000u, true);
        CHECK(Joints(s, 7000u, piece, 0u) == "3000>0 3000>0", "whole file loops");

        s = MusicSequencer();
        s.Start(&cues, 3000u, true);
        s.Queue(Section("b", "bend", MusicSwitch::Immediate), false);
        CHECK(Joints(s, 900u, piece, 0u) == "0>2000 2300>2000 2300>2000", "at the next marker, then loops");
        CHECK(s.Queued() == 0, "queue used up");

        s = MusicSequencer();
        s.Start(&cues, 3000u, true);
        s.Queue(Section("a", "aend", MusicSwitch::Immediate), false);
        s.Queue(Section("b", "bend", MusicSwitch::Bar), false);
        // The fourth marker behind the start is NOD, so four more
        const std::string bar = Joints(s, 1000u, piece, 0u);
        CHECK(bar == "800>2000", "bar: %s", bar.c_str());

        s = MusicSequencer();
        s.Start(&cues, 3000u, true);
        s.Queue(Section("a", "aend", MusicSwitch::Immediate), false);
        s.Queue(Section("none", "nend", MusicSwitch::End), false);
        s.Queue(Section("b", "bend", MusicSwitch::End), false);
        s.Queue(Section("a", "aend", MusicSwitch::End), false);
        const std::string end = Joints(s, 1500u, piece, 0u);
        CHECK(end == "1000>2000 2300>0", "end, section that is not there: %s", end.c_str());

        s.Start(nullptr, 100u, false);
        CHECK(Joints(s, 500u, piece, 0u) == " end", "no loop");
    }
    MusicSequencer s;
    for (int i = 0; i < 40; ++i)
        s.Queue(Section("a", "aend", MusicSwitch::End), false);
    CHECK(s.Queued() == 16, "queue is bounded");
    s.Queue(Section("a", "aend", MusicSwitch::End), true);
    CHECK(s.Queued() == 1, "cleared");
}

struct FakeOutput final : MusicOutput
{
    std::string file;
    std::vector<MusicSection> queue;
    std::vector<MusicSection> all;
    int starts = 0;
    float fade = -1.0f;

    void Start(const char* name) override { file = name, ++starts, queue.clear(); }
    void Stop(float seconds) override { fade = seconds, file.clear(), queue.clear(); }
    bool Playing() const override { return !file.empty(); }
    void Queue(const MusicSection& section, bool clear) override
    {
        if (clear)
            queue.clear();
        queue.push_back(section);
        all.push_back(section);
    }
    int Queued() const override { return static_cast<int>(queue.size()); }
    void Play() { queue.erase(queue.begin()); } // The next section starts
};

static bool Is(const MusicSection& s, const char* first, const char* last)
{
    return s.startCrc == DpcNameId(first) && s.endCrc == DpcNameId(last);
}

static void Run(MusicManager& m, FakeOutput& out, const MusicSituation& s, float seconds)
{
    for (float t = 0.0f; t < seconds; t += 1.0f / 30.0f)
        m.Update(&out, s, 1.0f / 30.0f);
}

static void TestManager()
{
    std::vector<MusicManager::Track> tracks;
    const char text[] = "Foo\r\n  AddMUSIC trackA 3 9\r\nAddMUSIC trackB 1 2\nAddMUSIC broken\n AddMUSIC trackC 0 1";
    MusicManager::ParseTracks(text, sizeof(text) - 1u, &tracks);
    CHECK(tracks.size() == 2u && tracks[0].file == "trackA" && tracks[0].variations == 3u && tracks[1].variations == 1u,
          "%zu tracks", tracks.size());

    MusicManager m;
    FakeOutput out;
    MusicSituation s;
    s.menu = true;
    m.Seed(5u);
    m.SetTracks({{"trackA", 3u}});
    Run(m, out, s, 3.0f);
    CHECK(out.file == "MENU" && out.starts == 1 && out.queue.empty(), "menu: %s", out.file.c_str());

    // Free ride: sections 1 to 6 in turn
    s.menu = false;
    Run(m, out, s, 1.0f);
    CHECK(out.file == "MENU", "a menu that closes does not change the music");
    m.Restart(&out);
    CHECK(out.fade == 0.5f, "fade %f", out.fade);
    Run(m, out, s, 0.9f);
    CHECK(out.file.empty(), "a second of silence");
    Run(m, out, s, 0.3f);
    CHECK(out.file == "freeride", "free ride: %s", out.file.c_str());
    for (int i = 0; i < 12; ++i)
    {
        Run(m, out, s, 0.5f);
        CHECK(out.Queued() >= 4, "%d queued", out.Queued());
        out.Play();
    }
    for (size_t i = 0; i + 1u < out.all.size(); ++i)
        CHECK(out.all[i].endCrc == out.all[i + 1u].startCrc || Is(out.all[i], "6", "7"), "free ride order at %zu", i);

    // Race: standard, then extreme at a bar
    s.race = MusicRace::Circuit;
    m.Restart(&out);
    out.all.clear();
    Run(m, out, s, 1.5f);
    CHECK(out.file == "trackA", "race: %s", out.file.c_str());
    for (int i = 0; i < 12; ++i)
    {
        Run(m, out, s, 1.0f);
        out.Play();
    }
    CHECK(m.Level() == 0, "level %d", m.Level());
    for (size_t i = 0; i + 1u < out.all.size(); ++i)
        CHECK(out.all[i].startCrc != out.all[i + 1u].startCrc, "the same variation twice at %zu", i);
    s.running = true;
    s.length = 3000.0f;
    s.remaining = 100.0f;
    out.all.clear();
    Run(m, out, s, 0.5f);
    CHECK(!out.all.empty() && Is(out.all[0], "extremevar1", "extremevar1end") && out.all[0].when == MusicSwitch::Bar,
          "extreme at the next bar");
    CHECK(m.Level() == 0, "not yet playing");
    out.Play();
    m.Update(&out, s, 0.03f);
    CHECK(m.Level() == 2, "level %d", m.Level());

    // A player that cannot open the file is asked again after 15 s
    // A move: TrackLoading at once, whatever played; arrival fades it and the place's music follows
    MusicSituation there; // free ride
    m.Loading(&out);
    CHECK(out.file == "TrackLoading", "loading: %s", out.file.c_str());
    m.Restart(&out);
    CHECK(out.fade == 0.5f, "fade %f", out.fade);
    out.file.clear();
    for (int i = 0; i < 15; ++i)
        m.Update(&out, there, 0.1f);
    CHECK(out.file == "freeride", "after loading: %s", out.file.c_str());

    struct Deaf final : MusicOutput
    {
        int starts = 0;
        void Start(const char*) override { ++starts; }
        void Stop(float) override {}
        bool Playing() const override { return false; }
        void Queue(const MusicSection&, bool) override {}
        int Queued() const override { return 0; }
    } deaf;
    MusicManager n;
    for (int i = 0; i < 30 * 40; ++i)
        n.Update(&deaf, s, 1.0f / 30.0f);
    CHECK(deaf.starts == 3, "%d attempts in 40 s", deaf.starts);
}

static void TestLevels()
{
    MusicSituation s;
    s.race = MusicRace::Career;
    CHECK(MusicLevel(s) == 0, "countdown");
    s.running = true;
    s.length = 10000.0f;
    s.remaining = 9000.0f;
    s.place = 5;
    s.racers = 8;
    CHECK(MusicLevel(s) == 0, "alone at the start");
    s.rival = 20.0f;
    CHECK(MusicLevel(s) == 1, "a rival near");
    s.rival = 100.0f;
    s.remaining = 2900.0f;
    CHECK(MusicLevel(s) == 0, "last third, behind");
    s.place = 3;
    CHECK(MusicLevel(s) == 1, "last third, third");
    s.remaining = 900.0f;
    CHECK(MusicLevel(s) == 2, "last kilometre, third");
    s.race = MusicRace::OnTime;
    s.remaining = 9000.0f;
    s.timeLeft = 80.0f;
    CHECK(MusicLevel(s) == 1, "80 s left");
    s.timeLeft = 20.0f;
    CHECK(MusicLevel(s) == 2, "20 s left");
    s.finished = true;
    s.running = false;
    CHECK(MusicLevel(s) == 2, "finished");

    CHECK(MusicRaceOf(4u, 0u, false, false) == MusicRace::OnTime, "on time");
    CHECK(MusicRaceOf(4u, 0u, true, false) == MusicRace::CheckpointTime, "checkpoints");
    CHECK(MusicRaceOf(9u, 3u, true, true) == MusicRace::CheckpointBonus, "checkpoints with bonus");
    CHECK(MusicRaceOf(99u, 0u, false, false) == MusicRace::None && MusicRaceOf(9u, 99u, false, false) == MusicRace::None,
          "unknown");
}

// The three threads of the game: one asks for music and plays sounds, one reads the files, one mixes. Run it with
// -fsanitize=thread or address.
static void TestThreads()
{
    constexpr uint32_t kFrames = 30000u, kRate = 32000u;
    std::vector<uint8_t> wav;
    const auto text = [&](const char* s) { wav.insert(wav.end(), s, s + 4); };
    const auto put = [&](uint32_t v) { for (int i = 0; i < 4; ++i) wav.push_back(static_cast<uint8_t>(v >> (8 * i))); };
    text("RIFF");
    put(36u + kFrames * 4u);
    text("WAVE");
    text("fmt ");
    put(16u);
    put(1u | (2u << 16));
    put(kRate);
    put(kRate * 4u);
    put(4u | (16u << 16));
    text("data");
    put(kFrames * 4u);
    wav.resize(wav.size() + kFrames * 4u, 7u);
    char root[] = "/tmp/fuelgx_musicXXXXXX";
    CHECK(mkdtemp(root) != nullptr, "temporary directory");
    const std::string names[2] = {std::string(root) + "/MENU.wav", std::string(root) + "/freeride.wav"};
    for (const std::string& name : names)
    {
        FILE* f = fopen(name.c_str(), "wb");
        CHECK(f && fwrite(wav.data(), 1u, wav.size(), f) == wav.size(), "synthetic track");
        if (f)
            fclose(f);
    }

    AudioMixer mixer;
    MusicPlayer player;
    CHECK(player.Open(&mixer, root), "open");
    std::atomic<bool> stop{false};
    std::thread reader([&] {
        while (!stop.load())
        {
            player.Pump();
            std::this_thread::yield();
        }
    });
    std::thread audio([&] {
        int16_t block[800 * 2];
        while (!stop.load())
            mixer.MixStereoFrames(block, 800u);
    });
    bool started = true;
    for (int i = 0; i < 100; ++i)
    {
        player.Start((i & 1) ? "MENU" : "freeride");
        started = player.Playing() && started;
        std::vector<int16_t> clip(500u, 100);
        const VoiceId voice = mixer.PlayPcm(clip.data(), 500u, 1u, 48000u, true);
        for (int k = 0; k < 20; ++k)
        {
            player.Queue({DpcNameId("a"), DpcNameId("b"), MusicSwitch::Immediate}, (k & 3) == 0);
            player.Update(0.01f);
            mixer.SetVoiceGain(voice, 0.1f * static_cast<float>(k % 10));
            (void)player.Queued();
            (void)player.Jumps();
            std::this_thread::yield();
        }
        mixer.StopVoice(voice); // the samples go now
        player.Stop((i & 2) ? 0.02f : 0.0f);
    }
    stop.store(true);
    reader.join();
    audio.join();
    player.Close();
    CHECK(started, "every request counts as playing until the file fails");
    for (const std::string& name : names)
        unlink(name.c_str());
    rmdir(root);
}

// A track of 60 s in memory whose frames tell where they are, played through the store and compared with what the
// sequencer asked for. `fill(second)`: whether the card gives anything at that time.
struct StorePlay
{
    static constexpr uint32_t kRate = 32000u, kFrames = 60u * kRate;
    std::vector<uint8_t> wav;
    WavStream stream;
    MusicStore store;
    MusicSequencer sequencer;
    uint32_t dataAt = 0u;
    int misses = 0, wrong = 0;
    bool blocked = false;

    StorePlay()
    {
        const auto text = [&](const char* s) { wav.insert(wav.end(), s, s + 4); };
        const auto put = [&](uint32_t v) { for (int i = 0; i < 4; ++i) wav.push_back(static_cast<uint8_t>(v >> (8 * i))); };
        text("RIFF");
        put(36u + kFrames * 4u);
        text("WAVE");
        text("fmt ");
        put(16u);
        put(1u | (2u << 16));
        put(kRate);
        put(kRate * 4u);
        put(4u | (16u << 16));
        text("data");
        put(kFrames * 4u);
        dataAt = static_cast<uint32_t>(wav.size());
        for (uint32_t i = 0u; i < kFrames; ++i)
            put(i);
        CHECK(stream.OpenMemory(wav.data(), wav.size(), true), "track");
        stream.SetSource(Source, this);
        store.Allocate();
        store.Reset(kFrames * 4u);
    }
    bool Fill()
    {
        uint8_t* to = nullptr;
        uint32_t offset = 0u, bytes = 0u;
        const uint32_t file = store.File();
        const int page = store.Next(&to, &offset, &bytes);
        if (page < 0)
            return false;
        memcpy(to, wav.data() + dataAt + offset, bytes);
        store.Done(page, file, true);
        return true;
    }
    static uint32_t Source(void* user, uint32_t offset, uint8_t* to, uint32_t least, uint32_t most)
    {
        StorePlay& p = *static_cast<StorePlay*>(user);
        uint32_t got = 0u;
        while (p.store.Read(offset, to, least, most, &got) != MusicStore::Result::Read)
        {
            ++p.misses;
            if (p.blocked)
                return 0u;
            p.Fill();
        }
        return got;
    }
    // Plays until `seconds` are over or the card would have to be waited for while it is blocked. Returns the seconds.
    float Play(float seconds, bool block)
    {
        blocked = block;
        uint32_t played = 0u;
        for (int step = 0; static_cast<float>(played) < seconds * kRate; ++step)
        {
            if (step % 8 == 0)
            {
                int pages[MusicStore::kPages];
                store.Plan(pages, PlanMusicPages(sequencer, stream.Info(), pages, MusicStore::kPages));
            }
            if (!block)
                while (Fill())
                {
                }
            uint32_t at = 0u, frames = 0u;
            if (!sequencer.Next(1024u, &at, &frames))
                break;
            if (frames == 0u)
                continue;
            if (at != stream.CurrentSampleFrame())
                stream.SeekToSampleFrame(at);
            uint32_t piece[1024];
            const uint32_t got = stream.ReadStereoFrames(reinterpret_cast<int16_t*>(piece), frames);
            for (uint32_t i = 0u; i < got; ++i)
                wrong += piece[i] != at + i;
            played += got;
            if (got < frames)
                break;
        }
        return static_cast<float>(played) / kRate;
    }
};

static void TestStore()
{
    {
        StorePlay p;
        p.sequencer.Start(nullptr, StorePlay::kFrames, true);
        const float all = p.Play(130.0f, false); // twice round
        CHECK(all >= 130.0f && p.wrong == 0 && p.misses == 0, "%.1f s, %d wrong, %d misses", all, p.wrong, p.misses);
        const float alone = p.Play(60.0f, true);
        CHECK(alone > 15.0f && alone < 17.0f && p.wrong == 0, "%.2f s without the card, %d wrong", alone, p.wrong);
        p.misses = 0;
        const float again = p.Play(20.0f, false);
        CHECK(again >= 20.0f && p.wrong == 0 && p.misses == 0, "goes on: %.1f s, %d wrong", again, p.wrong);
    }
    {
        // The end of the file and its beginning are held together
        StorePlay p;
        p.sequencer.Start(nullptr, StorePlay::kFrames, true);
        p.Play(55.0f, false);
        const float alone = p.Play(60.0f, true);
        CHECK(alone > 15.0f && p.wrong == 0, "over the end: %.2f s, %d wrong", alone, p.wrong);
    }
    const uint32_t s = StorePlay::kRate;
    const WavCueTable cues = Cues({{"a", 0u}, {"x", 2u * s}, {"x", 4u * s}, {"aend", 6u * s}, {"b", 40u * s + 123u}, {"x", 43u * s}, {"bend", 45u * s + 77u}});
    {
        // A short section goes on for ever, and one that is queued is there before it begins
        StorePlay p;
        p.sequencer.Start(&cues, StorePlay::kFrames, true);
        p.sequencer.Queue(Section("a", "aend", MusicSwitch::Immediate), false);
        p.Play(8.0f, false);
        const float loop = p.Play(100.0f, true);
        CHECK(loop >= 100.0f && p.wrong == 0, "loop %.1f s, %d wrong", loop, p.wrong);
        p.sequencer.Queue(Section("b", "bend", MusicSwitch::End), false);
        p.Play(0.3f, false);
        p.misses = 0;
        const float jump = p.Play(100.0f, true);
        CHECK(jump >= 100.0f && p.wrong == 0 && p.misses == 0, "jump %.1f s, %d wrong, %d misses", jump, p.wrong, p.misses);
    }
    {
        // Another file while a page is on its way: what arrives late is not taken for the new one's
        MusicStore store;
        store.Allocate();
        store.Reset(MusicStore::kPageBytes * 3u);
        const int pages[2] = {0, 1};
        store.Plan(pages, 2);
        uint8_t* to = nullptr;
        uint32_t offset = 0u, bytes = 0u, got = 0u;
        const uint32_t old = store.File();
        CHECK(store.Next(&to, &offset, &bytes) == 0 && bytes == MusicStore::kPageBytes, "first page");
        store.Reset(100u);
        store.Plan(pages, 1);
        uint8_t* other = nullptr;
        CHECK(store.Next(&other, &offset, &bytes) == -1, "one at a time");
        store.Done(0, old, true);
        uint8_t out[128];
        CHECK(store.Read(0u, out, 4u, 128u, &got) == MusicStore::Result::Missing, "the old page is not the new one");
        CHECK(store.Next(&other, &offset, &bytes) == 0 && bytes == 100u, "short file");
        store.Done(0, store.File(), true);
        CHECK(store.Read(0u, out, 4u, 128u, &got) == MusicStore::Result::Read && got == 100u, "to its end");
        store.Reset(100u);
        store.Plan(pages, 1);
        CHECK(store.Next(&other, &offset, &bytes) == 0, "again");
        store.Done(0, store.File(), false);
        CHECK(store.Read(0u, out, 4u, 128u, &got) == MusicStore::Result::Failed, "a card that fails");
    }
}

int main()
{
    TestSequencer();
    TestStore();
    TestManager();
    TestLevels();
    TestThreads();
    printf("game_music_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
