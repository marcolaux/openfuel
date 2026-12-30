// Plays races with the race music without the game: RaceMusicPlayer and AudioMixer, as on the console.
//   race_pack_render PACK OUT.wav [--evening N] [--race SEED | --clock] [--each MS] [--stall MS] [--burst MS]   one race; without --race always the same one; --clock: alone against the time
//   race_pack_render PACK --many N [--each MS] [--stall MS] [--burst MS]                          N random races: what they need of card and memory
// --each: a read takes up to so long, half of it on average; --stall: one of forty takes that long; --burst: ten in a row do, about twice a minute. Build line: tools/run_host_tests.sh.
#include "../tests/race_story.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

using namespace fuelgx;

namespace
{

uint32_t g_each = 0u, g_stall = 0u, g_burst = 0u;

uint32_t SlowCard(uint32_t read)
{
    const uint32_t r = read * 2654435761u >> 16;
    if (g_burst > 0u && read % 150u < 10u) // A place is loaded while somebody drives
        return g_burst * 32u;
    return (g_stall > 0u && r % 40u == 0u ? g_stall : r % (g_each + 1u)) * 32u;
}

void Put(FILE* f, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; ++i)
        fputc(static_cast<int>((v >> (8 * i)) & 0xFFu), f);
}

void Say(const char* what, const RaceMusicStats& s, size_t heap)
{
    printf("%s: %.0f s, reads %u (%.0f KiB/s), latest %d ms ahead, misses %u, put off %u, failed %u, at once %u, pieces %u, heap %zu KiB\n", what,
           static_cast<double>(s.frames) / 32000.0, s.reads, static_cast<double>(s.readKiB) * 32000.0 / static_cast<double>(s.frames), s.leadMillisLeast,
           s.misses, s.delays, s.failedReads, s.voicesMost, s.piecesMost, heap / 1024u);
}

} // namespace

int main(int argc, char** argv)
{
    std::string pack, out;
    uint32_t race = 0u, many = 0u;
    int evening = -1;
    bool clock = false;
    for (int i = 1; i < argc; ++i)
    {
        const auto number = [&] { return i + 1 < argc ? static_cast<uint32_t>(strtoul(argv[++i], nullptr, 10)) : 0u; };
        if (!strcmp(argv[i], "--evening"))
            evening = static_cast<int>(number());
        else if (!strcmp(argv[i], "--race"))
            race = number();
        else if (!strcmp(argv[i], "--clock"))
            clock = true;
        else if (!strcmp(argv[i], "--many"))
            many = number();
        else if (!strcmp(argv[i], "--each"))
            g_each = number();
        else if (!strcmp(argv[i], "--stall"))
            g_stall = number();
        else if (!strcmp(argv[i], "--burst"))
            g_burst = number();
        else
            (pack.empty() ? pack : out) = argv[i];
    }
    if (pack.empty() || (out.empty() && many == 0u))
    {
        fprintf(stderr, "race_pack_render PACK OUT.wav [--evening N] [--race SEED | --clock] [--each MS] [--stall MS] [--burst MS] | PACK --many N [--each MS] [--stall MS] [--burst MS]\n");
        return 2;
    }
    AudioMixer mixer;
    mixer.SetMasterGain(1.0f);
    mixer.SetMusicGain(1.0f);
    RaceMusicPlayer player;
    if (g_each + g_stall + g_burst > 0u)
        player.SetSlowCard(SlowCard);
    if (many > 0u)
    {
        RaceMusicStats sum;
        sum.leadMillisLeast = 100000;
        uint32_t hurt = 0u;
        size_t heap = 0u;
        for (uint32_t n = 1u; n <= many; ++n)
        {
            if (player.Open(&mixer, pack.c_str(), n) != RaceMusicPlayer::Result::Open)
                return 1;
            heap = player.HeapBytesUsed();
            race_story::Play(race_story::Random(n), player, mixer, [](float, const int16_t*, uint32_t) {});
            const RaceMusicStats s = player.GetStats();
            sum.frames += s.frames, sum.reads += s.reads, sum.readKiB += s.readKiB;
            sum.misses += s.misses, sum.delays += s.delays, sum.failedReads += s.failedReads;
            hurt += s.misses > 0u ? 1u : 0u;
            sum.leadMillisLeast = s.leadMillisLeast < sum.leadMillisLeast ? s.leadMillisLeast : sum.leadMillisLeast;
            sum.voicesMost = s.voicesMost > sum.voicesMost ? s.voicesMost : sum.voicesMost;
            sum.piecesMost = s.piecesMost > sum.piecesMost ? s.piecesMost : sum.piecesMost;
        }
        Say(pack.c_str(), sum, heap);
        printf("%u of %u races with a miss\n", hurt, many);
        return 0;
    }

    uint32_t seed = 1u;
    for (;; ++seed) // The one wanted: whichever seed gives it
    {
        if (seed > 100000u || player.Open(&mixer, pack.c_str(), seed) != RaceMusicPlayer::Result::Open)
        {
            fprintf(stderr, "%s: no pack, or no such evening\n", pack.c_str());
            return 1;
        }
        player.Pump();
        if (evening < 0 || player.GetStats().evening == static_cast<uint32_t>(evening))
            break;
    }
    player.Close();
    RaceMusicPlayer fresh;
    fresh.SetSlowCard(g_each + g_stall + g_burst > 0u ? SlowCard : nullptr);
    fresh.Open(&mixer, pack.c_str(), seed);
    const race_story::Race r = clock ? race_story::Clock() : race > 0u ? race_story::Random(race) : race_story::Owner();
    FILE* wav = fopen(out.c_str(), "wb");
    if (!wav)
        return 1;
    constexpr uint32_t kRate = kAudioMixerSampleRate;
    const uint32_t frames = (static_cast<uint32_t>(r.end * static_cast<float>(kRate)) + kVitaAudioBlockFrames - 1u) / kVitaAudioBlockFrames * kVitaAudioBlockFrames;
    fwrite("RIFF", 1u, 4u, wav);
    Put(wav, 36u + frames * 4u, 4);
    fwrite("WAVEfmt ", 1u, 8u, wav);
    Put(wav, 16u, 4), Put(wav, 1u, 2), Put(wav, 2u, 2), Put(wav, kRate, 4), Put(wav, kRate * 4u, 4), Put(wav, 4u, 2), Put(wav, 16u, 2);
    fwrite("data", 1u, 4u, wav);
    Put(wav, frames * 4u, 4);
    uint32_t level = ~0u, form = 0u;
    race_story::Play(r, fresh, mixer, [&](float t, const int16_t* lr, uint32_t n) {
        fwrite(lr, 4u, n, wav);
        const RaceMusicStats s = fresh.GetStats();
        if (s.level != level || s.form != form)
            printf("%.2f\tlevel %u\tevening %u form %u slot %u\n", static_cast<double>(t), s.level, s.evening, s.form, s.slot);
        level = s.level, form = s.form;
    });
    fclose(wav);
    Say(out.c_str(), fresh.GetStats(), fresh.HeapBytesUsed());
    return 0;
}
