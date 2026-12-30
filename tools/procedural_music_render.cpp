// Makes the procedural Free-Ride music without the game: ProceduralMusicPlayer and AudioMixer, as on the console, driven
// by an invented drive. Run it through tools/procedural_music.sh, which explains the options.
#include "fuelgx/procedural_music.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

using namespace fuelgx;

namespace
{

struct Key // The drive between two keys is a straight line
{
    float t, kmh, height, hour, cloud, rain, trees;
    bool offRoad, tornado;
};

struct Drive
{
    const char* name;
    std::vector<Key> keys; // t in parts of the whole length
};

const std::vector<Drive>& Drives()
{
    static const std::vector<Drive> drives = {
        // Look around, set off, race along the road, through the woods, rest at night, storm
        {"tour",
         {{0.00f, 0, 2200, 6.8f, 0.1f, 0, 0, false, false}, {0.12f, 0, 2200, 7.2f, 0.1f, 0, 0, false, false},
          {0.15f, 60, 2000, 7.6f, 0.1f, 0, 0, false, false}, {0.30f, 85, 1200, 11.0f, 0, 0, 0, false, false},
          {0.38f, 130, 700, 13.0f, 0, 0, 0, false, false}, {0.55f, 120, 600, 16.5f, 0.2f, 0, 0.5f, true, false},
          {0.60f, 40, 900, 18.0f, 0.3f, 0, 0.6f, true, false}, {0.64f, 0, 1000, 20.0f, 0.3f, 0, 0.3f, false, false},
          {0.76f, 0, 1000, 21.5f, 0.4f, 0, 0.3f, false, false}, {0.80f, 90, 800, 23.0f, 0.9f, 0.3f, 0, false, false},
          {0.97f, 130, 500, 24.0f, 1.0f, 0.8f, 0, true, true}, {1.00f, 20, 500, 24.0f, 1.0f, 0.8f, 0, false, false}}},
        {"parked", {{0, 0, 1800, 10, 0.1f, 0, 0.1f, false, false}, {1, 0, 1800, 14, 0.1f, 0, 0.1f, false, false}}},
        {"cruise", {{0, 70, 900, 9, 0.1f, 0, 0.1f, false, false}, {1, 85, 900, 15, 0.2f, 0, 0.1f, false, false}}},
        {"sprint", {{0, 130, 500, 12, 0, 0, 0, false, false}, {1, 140, 500, 16, 0, 0, 0, true, false}}},
        {"night", {{0, 60, 900, 22, 0.3f, 0, 0.3f, false, false}, {1, 100, 1300, 27, 0.4f, 0, 0.3f, false, false}}},
        {"storm", {{0, 90, 400, 17, 0.9f, 0.4f, 0, true, false}, {1, 130, 400, 19, 1, 0.9f, 0, true, true}}},
        // Free ride as it is: standing, going, crashing, turning round, every few seconds something else
        {"restless", {{0, 0, 900, 9, 0, 0, 0, false, false},    {0.05f, 90, 900, 9, 0, 0, 0, false, false},
                      {0.10f, 0, 900, 9, 0, 0, 0, true, false},  {0.13f, 110, 900, 9, 0, 0, 0, false, false},
                      {0.30f, 130, 900, 9, 0, 0, 0, true, false}, {0.32f, 0, 900, 9, 0, 0, 0, true, false},
                      {0.36f, 0, 900, 9, 0, 0, 0, true, false},  {0.40f, 120, 900, 9, 0, 0, 0, false, false},
                      {0.55f, 15, 900, 9, 0, 0, 0, false, false}, {0.60f, 60, 900, 9, 0, 0, 0, true, false},
                      {0.80f, 140, 900, 9, 0, 0, 0, false, false}, {1, 0, 900, 9, 0, 0, 0, false, false}}},
    };
    return drives;
}

ProceduralMusicTelemetry At(const Drive& d, float u)
{
    size_t i = 0u;
    while (i + 2u < d.keys.size() && d.keys[i + 1u].t <= u)
        ++i;
    const Key &a = d.keys[i], &b = d.keys[i + 1u];
    float f = (u - a.t) / (b.t - a.t);
    f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
    const auto mix = [f](float x, float y) { return x + (y - x) * f; };
    ProceduralMusicTelemetry t;
    t.speedMps = mix(a.kmh, b.kmh) / 3.6f;
    t.altitudeMeters = mix(a.height, b.height);
    t.hourOfDay = fmodf(mix(a.hour, b.hour), 24.0f);
    t.cloud = mix(a.cloud, b.cloud);
    t.rain = mix(a.rain, b.rain);
    t.trees = mix(a.trees, b.trees);
    t.offRoad = a.offRoad;
    t.tornado = a.tornado;
    return t;
}

void Put(FILE* f, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; ++i)
        fputc(static_cast<int>((v >> (8 * i)) & 0xFFu), f);
}

} // namespace

int main(int argc, char** argv)
{
    std::string pack, out, log, driveName = "tour";
    uint32_t seconds = 300u, seed = 1u;
    for (int i = 1; i + 1 < argc; i += 2)
    {
        const std::string key = argv[i], value = argv[i + 1];
        if (key == "--pack")
            pack = value;
        else if (key == "--out")
            out = value;
        else if (key == "--log")
            log = value;
        else if (key == "--drive")
            driveName = value;
        else if (key == "--seconds")
            seconds = static_cast<uint32_t>(strtoul(value.c_str(), nullptr, 10));
        else if (key == "--seed")
            seed = static_cast<uint32_t>(strtoul(value.c_str(), nullptr, 10));
    }
    const Drive* drive = nullptr;
    for (const Drive& d : Drives())
        drive = driveName == d.name ? &d : drive;
    if (!drive || pack.empty() || out.empty() || seconds < 5u || seconds > 7200u)
    {
        fprintf(stderr, "bad options; drives:");
        for (const Drive& d : Drives())
            fprintf(stderr, " %s", d.name);
        fprintf(stderr, "\n");
        return 2;
    }
    std::vector<std::string> names;
    if (FILE* f = fopen((pack.substr(0u, pack.rfind('.')) + ".names").c_str(), "r"))
    {
        char line[128];
        while (fgets(line, sizeof(line), f))
        {
            line[strcspn(line, "\r\n")] = 0;
            names.push_back(line);
        }
        fclose(f);
    }

    AudioMixer mixer;
    mixer.SetMasterGain(1.0f);
    mixer.SetMusicGain(1.0f);
    ProceduralMusicPlayer player;
    if (!player.Open(&mixer, pack.c_str(), seed))
    {
        fprintf(stderr, "%s: not there or not a pack of this version\n", pack.c_str());
        return 1;
    }
    FILE* wav = fopen(out.c_str(), "wb");
    FILE* text = log.empty() ? nullptr : fopen(log.c_str(), "w");
    if (!wav || (!log.empty() && !text))
    {
        fprintf(stderr, "cannot write %s\n", out.c_str());
        return 1;
    }
    constexpr uint32_t kRate = kAudioMixerSampleRate;
    const uint32_t frames = seconds * kRate, bytes = frames * 4u;
    fwrite("RIFF", 1u, 4u, wav);
    Put(wav, 36u + bytes, 4);
    fwrite("WAVEfmt ", 1u, 8u, wav);
    Put(wav, 16u, 4);
    Put(wav, 1u, 2);
    Put(wav, 2u, 2);
    Put(wav, kRate, 4);
    Put(wav, kRate * 4u, 4);
    Put(wav, 4u, 2);
    Put(wav, 16u, 2);
    fwrite("data", 1u, 4u, wav);
    Put(wav, bytes, 4);

    static const char* const kLayer[] = {"pad", "harmony", "bass", "drums"};
    if (text)
        fprintf(text, "seconds\twhat\tvalue\tbar\tkmh\n");
    ProceduralMusicStats before;
    before.level = 255u;
    uint32_t mostVoices = 0u;
    double voiceSum = 0.0;
    int16_t block[kVitaAudioBlockFrames * 2u];
    for (uint32_t at = 0u; at < frames; at += kVitaAudioBlockFrames)
    {
        const float u = static_cast<float>(at) / static_cast<float>(frames);
        const ProceduralMusicTelemetry t = At(*drive, u);
        player.SetTelemetry(t);
        player.Pump(1024u);
        const uint32_t n = frames - at < kVitaAudioBlockFrames ? frames - at : kVitaAudioBlockFrames;
        const uint32_t left = frames - at;
        mixer.SetMusicStreamGain(left < kRate * 2u ? static_cast<float>(left) / static_cast<float>(kRate * 2u) : 1.0f);
        mixer.MixStereoFrames(block, n);
        fwrite(block, 4u, n, wav);

        const ProceduralMusicStats s = player.GetStats();
        mostVoices = s.activeVoices > mostVoices ? s.activeVoices : mostVoices;
        voiceSum += s.activeVoices;
        if (text)
        {
            const double sec = static_cast<double>(s.framesGenerated) / 32000.0;
            const double kmh = static_cast<double>(t.speedMps) * 3.6;
            if (s.sections != before.sections)
                fprintf(text, "%.2f\tsection\t%s\t0\t%.0f\n", sec, s.song == 0u ? "freeride" : "burn_my_shadow", kmh);
            if (s.level != before.level)
                fprintf(text, "%.2f\tlevel\t%u\t0\t%.0f\n", sec, s.level, kmh);
            for (size_t l = 0u; l < 4u; ++l)
            {
                if (s.clip[l] == before.clip[l] && (s.clip[l] < 0 || s.clipBar[l] == before.clipBar[l]))
                    continue;
                const size_t c = static_cast<size_t>(s.clip[l]);
                fprintf(text, "%.2f\t%s\t%s\t%u\t%.0f\n", sec, kLayer[l],
                        s.clip[l] < 0 ? "-" : (c < names.size() ? names[c].c_str() : std::to_string(c).c_str()), s.clipBar[l], kmh);
            }
        }
        before = s;
    }
    fclose(wav);
    if (text)
        fclose(text);
    const AudioTelemetry a = mixer.GetTelemetry();
    printf("%s: %u s, drive %s, seed %u, %u sections, %u clips, voices %.1f (most %u), peak %d, underruns %u, heap %zu KiB\n",
           out.c_str(), seconds, driveName.c_str(), seed, before.sections, before.clipsStarted,
           voiceSum * kVitaAudioBlockFrames / frames, mostVoices, a.peakAbsSample, a.musicUnderruns, player.HeapBytesUsed() / 1024u);
    return a.musicUnderruns == 0u ? 0 : 1;
}
