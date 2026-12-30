// Host tests of RaceMusicPlayer and RaceHeat: broken packs, "GO!" on the beat, the band's beats without a gap, changes of level without a
// click, a crash, the last lap, a restart with another evening, a slow card and a dead one, memory, and how loud it leaves the player.
#include "race_pack.h"
#include "race_story.h"

#include "fuelgx/race_heat.h"
#include "fuelgx/race_music.h"
#include "music_loudness.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

using namespace fuelgx;
using namespace race_pack;

namespace
{

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond, ...)                                  \
    do                                                    \
    {                                                     \
        ++g_checks;                                       \
        if (!(cond))                                      \
        {                                                 \
            ++g_failures;                                 \
            printf("FAIL [%s:%d]: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                          \
            printf("\n");                                 \
        }                                                 \
    } while (0)

struct Heard
{
    std::vector<int16_t> left;
    RaceMusicStats stats;
    std::vector<uint32_t> levels; // Every tenth of a second or so
    std::vector<uint32_t> forms;
    float Loudest(float from, float to) const
    {
        int most = 0;
        for (size_t i = static_cast<size_t>(from * 48000.0f); i < left.size() && i < static_cast<size_t>(to * 48000.0f); ++i)
            most = abs(left[i]) > most ? abs(left[i]) : most;
        return static_cast<float>(most) / 32768.0f;
    }
    float Rms(float from, float to) const
    {
        double sum = 0.0;
        const size_t a = static_cast<size_t>(from * 48000.0f), b = static_cast<size_t>(to * 48000.0f);
        for (size_t i = a; i < b && i < left.size(); ++i)
            sum += static_cast<double>(left[i]) * left[i];
        return static_cast<float>(sqrt(sum / static_cast<double>(b - a))) / 32768.0f;
    }
    int Jump() const // The steepest step: a click is far above what the tones themselves do
    {
        int most = 0;
        for (size_t i = 1u; i < left.size(); ++i)
            most = abs(left[i] - left[i - 1u]) > most ? abs(left[i] - left[i - 1u]) : most;
        return most;
    }
};

Heard Listen(const Bytes& pack, const race_story::Race& race, uint32_t (*slow)(uint32_t) = nullptr, uint32_t seed = 1u)
{
    Heard h;
    AudioMixer mixer;
    mixer.SetMasterGain(1.0f);
    mixer.SetMusicGain(1.0f);
    RaceMusicPlayer player;
    player.SetSlowCard(slow);
    CHECK(player.OpenMemory(&mixer, pack.data(), pack.size(), seed) == RaceMusicPlayer::Result::Open, "a good pack opens");
    race_story::Play(race, player, mixer, [&](float, const int16_t* lr, uint32_t n) {
        for (uint32_t i = 0u; i < n; ++i)
            h.left.push_back(lr[i * 2u]);
        const RaceMusicStats s = player.GetStats();
        h.levels.push_back(s.level);
        h.forms.push_back(s.form);
    });
    h.stats = player.GetStats();
    player.Close();
    CHECK(mixer.AttachedMusic() == nullptr, "nothing stays with the mixer");
    return h;
}

race_story::Race Plain(float go, float count, float seconds)
{
    race_story::Race r;
    r.go = go, r.count = count, r.finish = go + seconds, r.end = r.finish + 4.0f;
    r.keys = {{0, 4, 40, 40, false, false}, {r.end, 4, 40, 40, false, false}};
    return r;
}

// Tones of at most 260 Hz, together up to full scale, with the fades of 4 ms and what the coding adds
constexpr int kSmooth = 2600;

// MusicLoudness by itself: `x` has one channel, left; right is half of it
std::vector<int16_t> Louder(const std::vector<float>& x, float makeup, float* lowest = nullptr)
{
    MusicLoudness loud;
    std::vector<int16_t> all;
    float none[1024] = {}, in[1024];
    int16_t out[1024];
    for (size_t at = 0u; at + 512u <= x.size(); at += 512u)
    {
        for (uint32_t i = 0u; i < 512u; ++i)
            in[i * 2u] = x[at + i], in[i * 2u + 1u] = 0.5f * x[at + i];
        loud.Run(in, none, nullptr, makeup, 1.0f, 0.0f, 512u, out);
        if (lowest)
            *lowest = loud.Gain() < *lowest ? loud.Gain() : *lowest;
        for (uint32_t i = 0u; i < 512u; ++i)
            all.push_back(out[i * 2u]);
    }
    return all;
}

void TestLoudness()
{
    constexpr uint32_t kDelay = MusicLoudness::kDelay;
    CHECK(kDelay <= 160u, "at most 5 ms later (%u frames)", kDelay);
    // What fits is only louder, and comes out exactly kDelay later
    std::vector<float> quiet(32000u);
    for (size_t i = 0u; i < quiet.size(); ++i)
        quiet[i] = 0.2f * sinf(static_cast<float>(i) * 0.05f);
    const std::vector<int16_t> up = Louder(quiet, 2.75f);
    int off = 0;
    for (size_t i = kDelay; i < up.size(); ++i)
    {
        const int d = abs(up[i] - static_cast<int>(quiet[i - kDelay] * 2.75f * 32767.0f));
        off = d > off ? d : off;
    }
    CHECK(off <= 1, "only louder, nothing else (%d)", off);
    // Strokes far too loud out of nowhere, at every place within a piece: never above the top, and no sudden step of what lies under them
    race_story::Dice d = {5u};
    std::vector<float> wild(320000u);
    for (size_t i = 0u; i < wild.size(); ++i)
        wild[i] = 0.1f * sinf(static_cast<float>(i) * 0.02f);
    for (uint32_t n = 0u; n < 400u; ++n)
    {
        const size_t at = d.Next() % (wild.size() - 300u);
        const float size = d.Between(-3.0f, 3.0f);
        for (size_t i = 0u; i < 300u; ++i)
            wild[at + i] += size * expf(-static_cast<float>(i) * 0.03f);
    }
    int most = 0;
    float lowest = 1.0f;
    for (const int16_t v : Louder(wild, 2.75f, &lowest))
        most = abs(v) > most ? abs(v) : most;
    CHECK(most <= static_cast<int>(MusicLoudness::kTop * 32767.0f) + 1 && most > 30000, "never above the top (%d)", most);
    CHECK(lowest < 0.5f, "though there was much to turn down (%.2f)", static_cast<double>(lowest));
    // After one stroke it is back within a second and a half, and stays there
    std::vector<float> once = quiet;
    once.resize(64000u);
    for (size_t i = 32000u; i < once.size(); ++i)
        once[i] = 0.2f * sinf(static_cast<float>(i) * 0.05f);
    once[8000u] = 1.2f;
    const std::vector<int16_t> after = Louder(once, 2.75f);
    int late = 0;
    for (size_t i = 60000u; i < after.size(); ++i)
        late = abs(after[i]) > late ? abs(after[i]) : late;
    CHECK(late > static_cast<int>(0.55f * 32767.0f * 0.97f), "and the volume comes back after a stroke (%d)", late);
}

void TestDamage()
{
    const Bytes& good = Tones();
    AudioMixer mixer;
    RaceMusicPlayer player;
    const auto open = [&](const Bytes& b) { return player.OpenMemory(&mixer, b.data(), b.size(), 1u); };
    CHECK(player.Open(&mixer, "/nowhere/race.pack", 1u) == RaceMusicPlayer::Result::NoFile, "no file");
    CHECK(!player.IsOpen() && player.HeapBytesUsed() == 0u, "and nothing taken");
    player.SetState(RaceMusicState()); // Closed: nothing happens
    player.SetMuted(true);
    player.Pump();
    for (const size_t size : {size_t(0), size_t(1), size_t(127), size_t(128), size_t(500), good.size() / 2u, good.size() - 1u})
    {
        CHECK(open(Bytes(good.begin(), good.begin() + static_cast<long>(size))) != RaceMusicPlayer::Result::Open, "cut off at %zu", size);
        CHECK(!player.IsOpen() && mixer.AttachedMusic() == nullptr, "nothing stays");
    }
    const uint32_t tableEnd = kRacePackHeaderBytes + kClips * kRaceClipBytes, all = tableEnd + 4u + kEvenings * kRaceEveningBytes;
    race_story::Dice d = {77u};
    uint32_t opened = 0u;
    for (uint32_t n = 0u; n < 600u; ++n)
    {
        Bytes b = good;
        const uint32_t where = n % 3u; // Header, table, evenings; two of three times with a sum that agrees with the damage
        const uint32_t from = where == 0u ? 0u : (where == 1u ? kRacePackHeaderBytes : tableEnd + 4u), to = where == 0u ? 124u : (where == 1u ? tableEnd : all);
        for (uint32_t k = 0u; k <= d.Next() % 3u; ++k)
            b[from + d.Next() % (to - from)] = static_cast<uint8_t>(d.Next());
        if (n % 9u < 6u)
        {
            PutCrc(&b, 0u, kRacePackHeaderBytes - 4u);
            PutCrc(&b, kRacePackHeaderBytes, kClips * kRaceClipBytes);
            for (uint32_t e = 0u; e < kEvenings; ++e)
                PutCrc(&b, tableEnd + 4u + e * kRaceEveningBytes, kRaceEveningBytes - 8u);
        }
        if (player.OpenMemory(&mixer, b.data(), b.size(), n) != RaceMusicPlayer::Result::Open)
            continue;
        ++opened;
        if (n % 4u == 0u)
            race_story::Play(race_story::Random(n + 1u, 8.0f, 20.0f), player, mixer, [](float, const int16_t*, uint32_t) {});
    }
    player.Close();
    CHECK(opened > 100u && opened < 600u, "some of the damage is harmless, some is found (%u of 600 opened)", opened);
}

void TestBeats()
{
    static const Bytes pack = Pack(true);
    for (const float go : {5.0f, 7.77f})
    {
        const Heard h = Listen(pack, Plain(go, 4.0f, 60.0f));
        std::vector<double> ticks;
        for (size_t i = 1u; i < h.left.size(); ++i)
        {
            if (h.left[i] > 4000 && h.left[i - 1u] <= 4000 && (ticks.empty() || static_cast<double>(i) / 48000.0 - ticks.back() > 0.05))
                ticks.push_back(static_cast<double>(i) / 48000.0);
        }
        const double beat = kBar / 4.0 / 32000.0;
        uint32_t wrong = 0u, before = 0u;
        double worst = 0.0;
        for (const double t : ticks)
        {
            if (t > static_cast<double>(go) + 59.0)
                break;
            const double n = (t - static_cast<double>(go)) / beat, off = fabs(n - round(n)) * beat;
            worst = off > worst ? off : worst;
            wrong += off > 0.02 ? 1u : 0u;
            before += t < static_cast<double>(go) - 0.02 ? 1u : 0u;
        }
        uint32_t gaps = 0u;
        for (size_t i = 1u; i < ticks.size() && ticks[i] < static_cast<double>(go) + 59.0; ++i)
            gaps += ticks[i] - ticks[i - 1u] > beat * 1.1 ? 1u : 0u;
        CHECK(wrong == 0u, "every tick is on a beat counted from GO! (%u are not, worst %.1f ms)", wrong, worst * 1000.0);
        CHECK(gaps == 0u, "and none is missing (%u gaps)", gaps);
        CHECK(before >= 5u && before <= 8u, "the drummer counts in before GO! (%u)", before);
        CHECK(h.stats.misses == 0u, "nothing came late (%u)", h.stats.misses);
    }
}

// The chord steps back at the kick, also when the drums swing
void TestSwing()
{
    for (const uint32_t held : {1u, 2u})
    {
        const Heard h = Listen(Pack(false, held), Plain(5.0f, 4.0f, 60.0f));
        constexpr size_t kMilli = 48u;
        std::vector<int> loud; // Of every millisecond, one swing of the tone
        for (size_t i = 0u; i + kMilli <= h.left.size(); i += kMilli)
        {
            int most = 0;
            for (size_t k = 0u; k < kMilli; ++k)
                most = abs(h.left[i + k]) > most ? abs(h.left[i + k]) : most;
            loud.push_back(most);
        }
        const double two = 2.0 * kBar / 32000.0, part = two / 96.0;
        uint32_t found[4] = {}, wrong = 0u;
        for (size_t i = 25000u; i < 60000u; ++i)
        {
            if (loud[i] * 100 > loud[i - 4u] * 86 || loud[i - 1u] * 100 <= loud[i - 5u] * 86)
                continue;
            const double t = fmod(static_cast<double>(i) / 1000.0 - 5.0, two);
            uint32_t n = 0u, which = 4u;
            for (const uint32_t bit : {9u, 14u, 19u, 25u})
            {
                const double want = part * (3.0 * bit + (held == 2u && (bit & 1u) != 0u ? 1.0 : 0.0));
                which = fabs(t - want) < 0.008 ? n : which;
                ++n;
            }
            if (which < 4u)
                ++found[which];
            else
                ++wrong;
        }
        CHECK(wrong == 0u, "the chord steps back nowhere else (%u, %s)", wrong, held == 2u ? "swung" : "straight");
        for (const uint32_t n : found)
            CHECK(n >= 9u && n <= 12u, "and at every kick (%u of about 10, %s)", n, held == 2u ? "swung" : "straight");
    }
    Bytes b = Tones(); // A number that means nothing yet
    b[kRacePackHeaderBytes + 14u] = 2u;
    PutCrc(&b, kRacePackHeaderBytes, kClips * kRaceClipBytes);
    AudioMixer mixer;
    RaceMusicPlayer player;
    CHECK(player.OpenMemory(&mixer, b.data(), b.size(), 1u) == RaceMusicPlayer::Result::BadPack, "neither straight nor swung: not a pack");
}

void TestRace()
{
    const Heard h = Listen(Tones(), race_story::Owner());
    CHECK(h.stats.misses == 0u && h.stats.failedReads == 0u, "nothing missing (%u, %u)", h.stats.misses, h.stats.failedReads);
    CHECK(h.Jump() < kSmooth, "no click (%d)", h.Jump());
    const auto at = [&](float t) { return static_cast<size_t>(t * 48000.0f / static_cast<float>(kVitaAudioBlockFrames)); };
    CHECK(h.levels[at(8.5f)] == 2u, "the start is level 2, not the calm one (%u)", h.levels[at(8.5f)]);
    CHECK(h.levels[at(25.0f)] == 1u, "nobody near: calm");
    CHECK(h.levels[at(58.0f)] == 3u, "wheel to wheel: the peak (%u)", h.levels[at(58.0f)]);
    // As loud as the game's race tracks: the same tones gave 0.146 when our music was too quiet beside them
    const float calm = h.Rms(22.0f, 30.0f);
    CHECK(calm > 0.36f && calm < 0.44f, "calm driving is 8.8 dB louder than the pack (%.3f)", static_cast<double>(calm));
    CHECK(h.levels[at(69.0f)] == 0u, "overturned: nothing but air");
    CHECK(h.Loudest(68.0f, 70.0f) < 0.25f && h.Loudest(68.0f, 70.0f) > 0.03f, "and it is heard (%.3f)", static_cast<double>(h.Loudest(68.0f, 70.0f)));
    CHECK(h.Loudest(0.0f, 163.0f) > 0.6f && h.Loudest(0.0f, 163.0f) < 0.975f, "the band is loud, and nothing is above the top (%.3f)", static_cast<double>(h.Loudest(0.0f, 163.0f)));
    CHECK(h.levels[at(120.0f)] == 1u, "alone in front: easy");
    CHECK(h.forms[at(135.0f)] == kRaceForms - 1u, "the last lap has its own form");
    CHECK(h.levels[at(152.0f)] == 3u, "the final metres");
    CHECK(h.Loudest(158.0f, 163.0f) < 0.25f && h.Loudest(158.0f, 163.0f) > 0.03f, "after the finish only air (%.3f)", static_cast<double>(h.Loudest(158.0f, 163.0f)));
}

void TestStarts()
{
    // Without a count, a count that begins late, and one that stands still for a while
    for (const float count : {0.0f, 0.3f, 0.35f, 0.4f, 0.45f, 0.5f, 2.0f})
    {
        const Heard h = Listen(Tones(), Plain(6.0f, count, 20.0f));
        CHECK(h.stats.misses == 0u && h.Jump() < kSmooth, "count %.1f: nothing missing, no click (%u, %d)", static_cast<double>(count), h.stats.misses, h.Jump());
        CHECK(h.Loudest(8.0f, 10.0f) > 0.2f, "count %.1f: the band plays (%.2f)", static_cast<double>(count), static_cast<double>(h.Loudest(8.0f, 10.0f)));
    }
    AudioMixer mixer;
    mixer.SetMasterGain(1.0f);
    mixer.SetMusicGain(1.0f);
    RaceMusicPlayer player;
    CHECK(player.OpenMemory(&mixer, Tones().data(), Tones().size(), 5u) == RaceMusicPlayer::Result::Open, "opens");
    CHECK(player.HeapBytesUsed() < 3u * 1024u * 1024u, "all of it below 3 MiB (%zu)", player.HeapBytesUsed());
    int16_t block[kVitaAudioBlockFrames * 2u];
    int last = 0, jump = 0;
    RaceMusicState s;
    s.phase = RaceMusicState::Countdown;
    float left = 5.0f;
    for (uint32_t i = 0u; i < 48000u * 20u / kVitaAudioBlockFrames; ++i)
    {
        const float t = static_cast<float>(i * kVitaAudioBlockFrames) / 48000.0f;
        const bool paused = t > 2.0f && t < 6.0f;
        left -= paused ? 0.0f : static_cast<float>(kVitaAudioBlockFrames) / 48000.0f;
        s.countdown = left;
        s.phase = left > 0.0f ? RaceMusicState::Countdown : RaceMusicState::Racing;
        s.heat = left > 0.0f ? 0.0f : 2.2f;
        player.SetState(s);
        player.SetMuted(paused);
        player.Pump();
        mixer.MixStereoFrames(block, kVitaAudioBlockFrames);
        for (uint32_t k = 0u; k < kVitaAudioBlockFrames; ++k)
        {
            jump = abs(block[k * 2u] - last) > jump ? abs(block[k * 2u] - last) : jump;
            last = block[k * 2u];
        }
    }
    CHECK(jump < kSmooth, "a pause in the count: no click (%d)", jump);
    CHECK(player.GetStats().level == 2u, "and the race begins");
}

void TestEvenings()
{
    AudioMixer mixer;
    RaceMusicPlayer player;
    std::vector<uint32_t> seen;
    for (uint32_t i = 0u; i < 3u * RaceMusicPlayer::kRemembered; ++i) // Retry: the same race, the same seed
    {
        CHECK(player.OpenMemory(&mixer, Tones().data(), Tones().size(), 3u) == RaceMusicPlayer::Result::Open, "opens");
        player.Pump();
        seen.push_back(player.GetStats().evening);
        for (size_t k = seen.size() > 32u ? seen.size() - 32u : 0u; k + 1u < seen.size(); ++k)
            CHECK(seen[k] != seen.back(), "a restart has another evening (%u again after %zu)", seen.back(), seen.size() - 1u - k);
    }
    // Longer than an evening of six middle forms: another one follows
    const Heard h = Listen(Tones(), Plain(4.0f, 3.0f, 500.0f));
    CHECK(h.stats.misses == 0u, "a race of eight minutes: nothing missing (%u)", h.stats.misses);
}

uint32_t Slow(uint32_t read) // Up to 60 ms, and one of forty takes a whole second because the ground reads
{
    const uint32_t r = read * 2654435761u >> 16;
    return r % 40u == 0u ? 32000u : r % 1920u;
}
uint32_t Awful(uint32_t read) { return (read * 2654435761u >> 16) % 4u == 0u ? 96000u : 16000u; }
uint32_t Dead(uint32_t read) { return read < 12u ? 0u : 0x7FFFFFFFu; }

void TestSlowCard()
{
    uint32_t misses = 0u, seconds = 0u;
    for (uint32_t n = 1u; n <= 40u; ++n)
    {
        const Heard h = Listen(Tones(), race_story::Random(n), Slow, n);
        misses += h.stats.misses;
        seconds += static_cast<uint32_t>(h.stats.frames / 32000u);
        CHECK(h.Jump() < kSmooth, "random race %u: no click (%d)", n, h.Jump());
    }
    CHECK(misses == 0u, "a read may take a second (%u parts missing in %u s)", misses, seconds);
}

void TestAwfulCard()
{
    uint32_t misses = 0u;
    for (uint32_t n = 1u; n <= 20u; ++n)
    {
        const Heard h = Listen(Tones(), race_story::Random(n), Awful, n);
        misses += h.stats.misses;
        CHECK(h.Jump() < kSmooth, "far too slow a card, race %u: no click (%d)", n, h.Jump());
    }
    CHECK(misses > 0u, "that card was slow enough to be a test");
    const Heard h = Listen(Tones(), Plain(6.0f, 4.0f, 30.0f), Dead);
    CHECK(h.Jump() < kSmooth, "a card that stops: no click (%d)", h.Jump());
CHECK(h.stats.misses > 0u && h.Loudest(8.0f, 20.0f) > 0.05f, "and what is there goes on (%u, %.2f)", h.stats.misses, static_cast<double>(h.Loudest(8.0f, 20.0f)));
}

void TestHeat()
{
    race_story::Race r = race_story::Owner();
    RaceHeat heat;
    uint32_t hits = 0u;
    for (uint32_t i = 0u; i < 1600u; ++i)
    {
        const float t = static_cast<float>(i) * 0.1f;
        const RaceSeen s = race_story::Seen(r, t);
        heat.Step(s, 0.1f);
        CHECK(heat.Heat() >= 0.0f && heat.Heat() <= 3.0f, "0 to 3 (%f)", static_cast<double>(heat.Heat()));
        CHECK(t < 9.0f || t > 18.0f || heat.Heat() < 2.55f, "the start is not the peak (%.2f at %.1f)", static_cast<double>(heat.Heat()), static_cast<double>(t));
        CHECK(!s.down || heat.Heat() == 0.0f, "nothing while the car lies on its roof");
        hits = heat.Hits();
    }
    CHECK(hits == 5u, "five times a place or more won (%u)", hits);
}

} // namespace

// Without an argument everything; `race_music_test cards` only that part, so that several may run side by side
int main(int argc, char** argv)
{
    struct Part
    {
        const char* name;
        void (*run)();
    };
    for (const Part& p : {Part{"heat", TestHeat}, Part{"loud", TestLoudness}, Part{"damage", TestDamage}, Part{"beats", TestBeats}, Part{"swing", TestSwing}, Part{"race", TestRace}, Part{"starts", TestStarts},
                          Part{"evenings", TestEvenings}, Part{"slow", TestSlowCard}, Part{"awful", TestAwfulCard}})
    {
        bool wanted = argc < 2;
        for (int i = 1; i < argc; ++i)
            wanted = wanted || !strcmp(argv[i], p.name);
        if (wanted)
            p.run();
    }
    printf("race_music_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
