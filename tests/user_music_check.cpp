// Plays real files with the real decoders (tools/check_user_music.sh; the test without FFmpeg is user_music_test.cpp).
//   user_music_check files FILE...   each one alone: what it is, how long, how loud, its loudest tone, time of the decoder
//   user_music_check play FOLDER SECONDS SEED   the whole player into a mixer, as fast as it goes
#include "fuelgx/fuel_audio.h"
#include "fuelgx/user_music.h"
#include "user_music_files.h"
#include "user_music_module/user_music_module.h"
#include "user_music_sound.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <chrono>
#include <thread>
#include <vector>

using namespace fuelgx;
using namespace fuelgx::usermusic;

namespace
{
struct FileSource final : ByteSource
{
    std::vector<uint8_t> bytes;
    uint64_t read = 0u;
    int Read(uint64_t offset, void* out, uint32_t count) override
    {
        const uint64_t n = offset >= bytes.size() ? 0u : std::min<uint64_t>(count, bytes.size() - offset);
        if (n)
            memcpy(out, bytes.data() + offset, n);
        read += n;
        return static_cast<int>(n);
    }
    uint64_t Size() const override { return bytes.size(); }
};

double Cpu()
{
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return double(t.tv_sec) + double(t.tv_nsec) * 1e-9;
}

int OneFile(const char* path, UmModule* m)
{
    FileSource f;
    FILE* fp = fopen(path, "rb");
    if (!fp)
        return printf("%s: cannot be opened\n", path), 1;
    fseeko(fp, 0, SEEK_END);
    f.bytes.resize(static_cast<size_t>(ftello(fp)));
    fseeko(fp, 0, SEEK_SET);
    if (!f.bytes.empty() && fread(f.bytes.data(), 1, f.bytes.size(), fp) != f.bytes.size())
        return 1;
    fclose(fp);
    const char* name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;

    std::vector<uint8_t> window(Demuxer::kWindowBytes), extra(kMaxExtra + 64u), packet;
    std::vector<float> all;
    static Resampler resampler;
    Demuxer d(window.data());
    TrackFormat format;
    const double begin = Cpu();
    double decode = 0.0;
    if (const char* wrong = d.Open(&f, &format, extra.data(), kMaxExtra))
        return printf("%-34s left out: %s\n", name, wrong), 0;
    double t = Cpu();
    if (format.codec != 0)
    {
        const int r = m->Open(format.codec, extra.data(), int(format.extraBytes), int(format.rate), int(format.channels), int(format.bits));
        if (r != UM_OK)
            return printf("%-34s refused by the decoder: %d\n", name, r), 0;
    }
    decode += Cpu() - t;
    resampler.SetRate(format.rate);
    uint64_t frames = 0u, bytes = 0u;
    uint32_t bad = 0u, largest = 0u;
    int rate = int(format.rate), channels = int(format.channels);
    float stereo[Resampler::kIn * 2u], out[Resampler::kIn * 16u];
    while (uint32_t room = d.Room())
    {
        packet.assign(room + UM_PADDING, 0u); // Its exact size: the sanitizer sees one byte too many
        const uint32_t n = d.Next(packet.data());
        if (!n)
            break;
        memset(packet.data() + n, 0, UM_PADDING);
        bytes += n, largest = std::max(largest, n);
        t = Cpu();
        UmPcm pcm = {};
        const auto take = [&] {
            if (pcm.rate != rate)
                resampler.SetRate(uint32_t(pcm.rate));
            rate = pcm.rate, channels = pcm.channels;
            frames += uint32_t(pcm.frames);
            for (uint32_t i = 0u; i < uint32_t(pcm.frames); i += Resampler::kIn)
            {
                const uint32_t some = std::min(uint32_t(pcm.frames) - i, Resampler::kIn);
                ToStereo(pcm.plane, pcm.format, pcm.planar != 0, uint32_t(pcm.channels), i, some, stereo);
                const uint32_t made = resampler.Process(stereo, some, out);
                int16_t s16[Resampler::kIn * 16u];
                ToPcm16(out, made, s16);
                if (all.size() < 48000u * 2u * 20u)
                    for (uint32_t k = 0u; k < made * 2u; ++k)
                        all.push_back(float(s16[k]) / 32768.0f);
            }
        };
        if (format.codec == 0)
        {
            pcm.plane[0] = packet.data(), pcm.format = format.pcm, pcm.channels = channels, pcm.rate = rate;
            pcm.frames = int(n / (format.channels * format.bits / 8u));
            take();
        }
        else if (m->Packet(packet.data(), int(n)) != UM_OK)
            ++bad;
        else
            for (int r; (r = m->Pcm(&pcm)) != 0;)
            {
                if (r < 0)
                {
                    ++bad;
                    break;
                }
                take();
            }
        decode += Cpu() - t;
    }
    const double cpu = Cpu() - begin;
    uint32_t most = 0u;
    if (format.codec != 0)
        m->Used(&most), m->Close();
    // Loudness and the strongest tone of the middle, and what is there beside it
    double rms = 0.0, bestF = 0.0, best = 0.0;
    const size_t n = std::min<size_t>(all.size() / 2u, 24000u), from = (all.size() / 2u - n) / 2u;
    for (size_t i = 0; i < n; ++i)
        rms += all[(from + i) * 2u] * all[(from + i) * 2u];
    for (double hz = 100.0; n > 1000u && hz < 3000.0; hz += 20.0)
    {
        double re = 0.0, im = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double w = 0.5 - 0.5 * cos(2.0 * M_PI * double(i) / double(n));
            re += w * all[(from + i) * 2u] * cos(2.0 * M_PI * hz * double(i) / 48000.0);
            im += w * all[(from + i) * 2u] * sin(2.0 * M_PI * hz * double(i) / 48000.0);
        }
        const double a = 4.0 * sqrt(re * re + im * im) / double(n);
        if (a > best)
            best = a, bestF = hz;
    }
    rms = n ? sqrt(rms / double(n)) : 0.0;
    const double seconds = rate ? double(frames) / rate : 0.0;
    printf("%-34s codec %d %6d Hz %d ch %7.2f s %5.0f kbit/s bad %u rms %.3f tone %4.0f Hz %.3f most %4u KiB packet %5u | "
           "decode %.3f, all %.3f ms per s\n",
           name, format.codec, rate, channels, seconds, seconds > 0 ? double(bytes) * 0.008 / seconds : 0.0, bad, rms, bestF, best,
           most / 1024u, largest, seconds > 0 ? decode * 1000.0 / seconds : 0.0, seconds > 0 ? cpu * 1000.0 / seconds : 0.0);
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc >= 3 && strcmp(argv[1], "files") == 0)
    {
        static UmModule m;
        void* arena = nullptr;
        m.size = sizeof(m), m.version = UM_VERSION, m.arenaBytes = 272u * 1024u; // As in user_music.cpp
        m.More = [](void*, uint32_t* bytes) -> void* {
            void* p = nullptr;
            *bytes = 480u * 1024u;
            return getenv("USER_MUSIC_NO_MORE") || posix_memalign(&p, 64u, *bytes) != 0 ? nullptr : p;
        };
        m.Less = [](void*, void* p) { free(p); };
        if (getenv("USER_MUSIC_ARENA") && posix_memalign(&arena, 64u, m.arenaBytes) != 0)
            return 1;
        m.arena = arena;
        if (UmConnect(&m) != UM_OK)
            return printf("no decoders\n"), 1;
        for (int i = 2; i < argc; ++i)
            if (OneFile(argv[i], &m))
                return 1;
        const uint32_t left = m.Used(nullptr);
        free(arena);
        return left ? (printf("%u bytes were not given back\n", left), 1) : 0;
    }
    if (argc < 5)
        return 2;
    static AudioMixer mixer;
    UserMusicPlayer player;
    if (!player.Start(&mixer, argv[2], uint32_t(atoi(argv[4]))))
        return printf("does not start\n"), 1;
    static int16_t out[512 * 2];
    uint32_t track = 0u;
    const auto t0 = std::chrono::steady_clock::now();
    const auto since = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    uint64_t mixed = 0u;
    while (since() < atof(argv[3]) && player.Active())
    {
        player.Update();
        mixer.MixStereoFrames(out, 512u);
        mixed += 512u;
        char title[128];
        const uint32_t now = player.Title(title, sizeof(title));
        if (now != track && title[0])
            printf("%8.2f s: %u %s\n", double(mixed) / 48000.0, now, title), track = now;
        std::this_thread::sleep_for(std::chrono::microseconds(500));
    }
    const UserMusicStats s = player.Stats();
    printf("state %d, files %u, left out %u, tracks %u, underruns %u, card waits %u, codec %u KiB, block %u KiB, decode %u us, read %u us "
           "for %u ms\n",
           int(player.State()), s.files, s.skipped, s.tracks, player.Underruns(), s.cardWaits, s.codecBytes / 1024u,
           s.memoryBytes / 1024u, s.decodeMicros, s.readMicros, s.decodedMs);
    player.Stop(0.0f);
    return 0;
}
