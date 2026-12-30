// Console check of the decoders of the player's own music (docs/USER_MUSIC.md): loads the module, decodes the tones of the
// package in each format, unloads it, three times; then once more with little memory left, and the whole player for a while.
// No game data, no picture. The log goes to the console's output and to ux0:data/fuelgx/mymusic_probe.txt; the last line is
// "[probe] end: ...".
#include "fuelgx/fuel_audio.h"
#include "fuelgx/user_music.h"
#include "stack_use.h"
#include "user_music_files.h"
#include "user_music_module/user_music_module.h"
#include "user_music_sound.h"

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

#include <math.h>
#include <stdarg.h>
#include <string.h>

#include <algorithm>

using namespace fuelgx;
using namespace fuelgx::usermusic;

int _newlib_heap_size_user = 8 * 1024 * 1024;

namespace
{

constexpr uint32_t kArena = 272u * 1024u; // As in user_music.cpp
constexpr uint32_t kMore = 480u * 1024u;  // The same
constexpr uint32_t kStack = 48u * 1024u;
char g_log[48 * 1024];
uint32_t g_logBytes = 0u;
int g_wrong = 0;

void Log(const char* format, ...)
{
    char line[400];
    va_list args;
    va_start(args, format);
    const int n = sceClibVsnprintf(line, sizeof(line), format, args);
    va_end(args);
    sceClibPrintf("%s", line);
    const uint32_t bytes = static_cast<uint32_t>(std::min<int>(std::max(n, 0), sizeof(line) - 1));
    if (g_logBytes + bytes < sizeof(g_log))
    {
        memcpy(g_log + g_logBytes, line, bytes);
        g_logBytes += bytes;
    }
}

void Save()
{
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/fuelgx", 0777);
    const SceUID f = sceIoOpen("ux0:data/fuelgx/mymusic_probe.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (f < 0)
        return;
    sceIoWrite(f, g_log, g_logBytes);
    sceIoClose(f);
}

int FreeKiB()
{
    SceKernelFreeMemorySizeInfo m;
    memset(&m, 0, sizeof(m));
    m.size = sizeof(m);
    return sceKernelGetFreeMemorySize(&m) >= 0 ? m.size_user / 1024 : -1;
}

// Nothing else runs here, so this is also the time of the processor. The clock of a thread (runClocks) does not do: the console
// brings it up to date only when the thread changes
uint32_t RunMicros() { return static_cast<uint32_t>(sceKernelGetProcessTimeWide()); }

struct Card final : ByteSource
{
    SceUID fd = -1;
    uint64_t size = 0u;
    int Read(uint64_t offset, void* out, uint32_t count) override { return sceIoPread(fd, out, count, static_cast<SceOff>(offset)); }
    uint64_t Size() const override { return size; }
};

struct Tone
{
    const char* file;
    const char* what;
    double hz;
};
const Tone kTones[] = {
    {"mp3_320.mp3", "MP3 320 kbit/s", 440.0},      {"aac_320.m4a", "AAC 320 kbit/s", 440.0},
    {"heaac2_32.m4a", "HE-AAC v2 32 kbit/s", 440.0}, {"aac_51.m4a", "AAC 5.1", 440.0},
    {"alac.m4a", "ALAC 16/44.1", 440.0},           {"vorbis_q8.ogg", "Ogg Vorbis q8", 440.0},
    {"opus_256.opus", "Opus 256 kbit/s", 440.0},   {"flac_16_44.flac", "FLAC 16/44.1", 440.0},
    {"flac_24_96.flac", "FLAC 24/96", 440.0},      {"wav_16_44.wav", "WAV 16/44.1", 440.0},
};

// Everything large lies here, so that the free memory of the system is only changed by the module and the arena
uint8_t g_window[Demuxer::kWindowBytes];
uint8_t g_packet[kMaxPacket + UM_PADDING];
uint8_t g_extra[kMaxExtra + UM_PADDING];
float g_stereo[Resampler::kIn * 2u], g_out[Resampler::kIn * Resampler::kMostOut * 2u];
int16_t g_pcm[Resampler::kIn * Resampler::kMostOut * 2u];
Resampler g_resampler;
Demuxer g_demuxer(g_window);

SceUID g_more = -1;
bool g_hadMore = false; // The file needed the second piece
void* More(void*, uint32_t* bytes)
{
    void* piece = nullptr;
    g_more = sceKernelAllocMemBlock("probe_more", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, kMore, nullptr);
    if (g_more < 0 || sceKernelGetMemBlockBase(g_more, &piece) < 0)
        return nullptr;
    *bytes = kMore;
    g_hadMore = true;
    return piece;
}
void Less(void*, void*)
{
    sceKernelFreeMemBlock(g_more);
    g_more = -1;
}

void Decode(const Tone& tone, UmModule* m)
{
    char path[128];
    sceClibSnprintf(path, sizeof(path), "app0:tones/%s", tone.file);
    Card card;
    card.fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (card.fd < 0)
    {
        ++g_wrong;
        Log("[probe] %-20s cannot be opened: 0x%08X\n", tone.what, card.fd);
        return;
    }
    card.size = static_cast<uint64_t>(sceIoLseek(card.fd, 0, SCE_SEEK_END));
    TrackFormat format;
    const char* wrong = g_demuxer.Open(&card, &format, g_extra, kMaxExtra);
    memset(g_extra + format.extraBytes, 0, UM_PADDING);
    int r = UM_OK;
    g_hadMore = false;
    const uint32_t opened = RunMicros();
    if (!wrong && format.codec != 0)
        r = m->Open(format.codec, g_extra, static_cast<int>(format.extraBytes), static_cast<int>(format.rate),
                    static_cast<int>(format.channels), static_cast<int>(format.bits));
    const uint32_t openMicros = RunMicros() - opened;
    if (wrong || r != UM_OK)
    {
        ++g_wrong;
        Log("[probe] %-20s refused: %s %d\n", tone.what, wrong ? wrong : "decoder", r);
        sceIoClose(card.fd);
        return;
    }
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT); // Nobody touches the console meanwhile
    uint32_t cpu = 0u, resample = 0u, bad = 0u;
    uint64_t frames = 0u, bytes = 0u;
    uint32_t rate = format.rate, channels = format.channels, heard = 0u;
    double re = 0.0, im = 0.0, sum = 0.0; // Of the tone in the second second
    g_resampler.SetRate(rate);
    while (g_demuxer.Room() != 0u)
    {
        const uint32_t n = g_demuxer.Next(g_packet);
        if (n == 0u)
            break;
        memset(g_packet + n, 0, UM_PADDING);
        bytes += n;
        UmPcm pcm;
        memset(&pcm, 0, sizeof(pcm));
        const uint32_t c0 = RunMicros();
        bool there = true;
        if (format.codec == 0)
        {
            pcm.plane[0] = g_packet, pcm.format = format.pcm, pcm.channels = static_cast<int>(channels);
            pcm.rate = static_cast<int>(rate), pcm.frames = static_cast<int>(n / (channels * format.bits / 8u));
        }
        else
        {
            const int got = m->Packet(g_packet, static_cast<int>(n)) == UM_OK ? m->Pcm(&pcm) : static_cast<int>(UM_BAD);
            there = got == 1;
            bad += there || (got == 0 && frames == 0u) ? 0u : 1u; // The first packet of Vorbis has no sound yet
        }
        const uint32_t c1 = RunMicros();
        cpu += c1 - c0;
        if (!there)
            continue;
        if (static_cast<uint32_t>(pcm.rate) != rate)
        {
            rate = static_cast<uint32_t>(pcm.rate);
            g_resampler.SetRate(rate);
        }
        channels = static_cast<uint32_t>(pcm.channels);
        frames += static_cast<uint32_t>(pcm.frames);
        const uint32_t c2 = RunMicros();
        uint32_t check = 0u;
        for (uint32_t i = 0u; i < static_cast<uint32_t>(pcm.frames); i += Resampler::kIn)
        {
            const uint32_t some = std::min(static_cast<uint32_t>(pcm.frames) - i, Resampler::kIn);
            ToStereo(pcm.plane, pcm.format, pcm.planar != 0, channels, i, some, g_stereo);
            const uint32_t made = g_resampler.Process(g_stereo, some, g_out);
            ToPcm16(g_out, made, g_pcm);
            const uint32_t t = RunMicros();
            for (uint32_t k = 0u; k < made; ++k, ++heard)
                if (heard >= 48000u && heard < 96000u)
                {
                    const double v = g_pcm[k * 2u] / 32768.0, w = 6.283185307179586 * tone.hz * (heard - 48000u) / 48000.0;
                    re += v * cos(w), im += v * sin(w), sum += v * v;
                }
            check += RunMicros() - t;
        }
        resample += RunMicros() - c2 - check;
    }
    uint32_t most = 0u;
    if (format.codec != 0)
    {
        m->Used(&most);
        m->Close();
    }
    sceIoClose(card.fd);
    const uint32_t ms = rate ? static_cast<uint32_t>(frames * 1000u / rate) : 0u;
    const double level = 2.0 * sqrt(re * re + im * im) / 48000.0, share = sum > 0.0 ? level * level / 2.0 / (sum / 48000.0) : 0.0;
    const bool good = bad == 0u && ms >= 7000u && level > 0.1 && share > 0.8;
    g_wrong += good ? 0 : 1;
    // In thousandths of a second of the processor for a second of music, one digit behind the point
    const auto per = [ms](uint32_t micros) { return ms ? static_cast<unsigned>(static_cast<uint64_t>(micros) * 10u / ms) : 0u; };
    Log("[probe] %-20s %s %u Hz %u ch %u ms %u kbit/s | open %u us, decode %u.%u ms/s, to 48 kHz %u.%u ms/s | %u KiB%s, "
        "%u bad, tone %d %%\n",
        tone.what, good ? "ok" : "WRONG", static_cast<unsigned>(rate), static_cast<unsigned>(channels), static_cast<unsigned>(ms),
        ms ? static_cast<unsigned>(bytes * 8u / ms) : 0u, static_cast<unsigned>(openMicros), per(cpu) / 10u, per(cpu) % 10u,
        per(resample) / 10u, per(resample) % 10u, static_cast<unsigned>(most / 1024u),
        g_hadMore ? " with the second piece" : "", static_cast<unsigned>(bad), static_cast<int>(share * 100.0));
}

// Free memory before, loaded, after; false when it could not be loaded
bool Round(int number, bool decode)
{
    const char* const what = decode ? "round" : "little memory, KiB";
    const int before = FreeKiB();
    void* arena = nullptr;
    const SceUID block = sceKernelAllocMemBlock("probe_arena", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, (kArena + 4095u) & ~4095u, nullptr);
    if (block < 0 || sceKernelGetMemBlockBase(block, &arena) < 0)
    {
        Log("[probe] %s %d: no arena: 0x%08X, free %d KiB\n", what, number, static_cast<unsigned>(block), before);
        if (block >= 0)
            sceKernelFreeMemBlock(block);
        return false;
    }
    UmModule m;
    memset(&m, 0, sizeof(m));
    m.size = sizeof(m), m.version = UM_VERSION, m.arena = arena, m.arenaBytes = kArena;
    m.More = More, m.Less = Less;
    UmModule* table = &m;
    int status = 0;
    const int withArena = FreeKiB();
    uint64_t t = sceKernelGetProcessTimeWide();
    const SceUID id = sceKernelLoadStartModule("app0:user_music.suprx", sizeof(table), &table, 0, nullptr, &status);
    const uint32_t loadMicros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - t);
    const int loaded = FreeKiB();
    Log("[probe] %s %d: load 0x%08X status %d, %u us | free KiB: %d before, %d with the arena, %d loaded (module %d)\n", what, number,
        static_cast<unsigned>(id), status, static_cast<unsigned>(loadMicros), before, withArena, loaded, withArena - loaded);
    if (id >= 0 && m.Open && decode)
        for (const Tone& tone : kTones)
            Decode(tone, &m);
    int unload = 0;
    uint32_t unloadMicros = 0u;
    if (id >= 0)
    {
        t = sceKernelGetProcessTimeWide();
        unload = sceKernelStopUnloadModule(id, 0, nullptr, 0, nullptr, &status);
        unloadMicros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - t);
    }
    sceKernelFreeMemBlock(block);
    const int after = FreeKiB();
    const bool same = after == before && unload >= 0;
    g_wrong += same ? 0 : 1;
    Log("[probe] %s %d: unload 0x%08X status %d, %u us | free KiB: %d after, %s\n", what, number, static_cast<unsigned>(unload), status,
        static_cast<unsigned>(unloadMicros), after, same ? "as before" : "NOT as before");
    return id >= 0 && m.Open;
}

// Takes memory until about `keep` KiB are left; gives back how many blocks
uint32_t Fill(int keep, SceUID* blocks, uint32_t most)
{
    uint32_t n = 0u;
    for (int step : {16384, 4096, 1024, 256})
        while (n < most && FreeKiB() >= keep + step)
        {
            const SceUID id = sceKernelAllocMemBlock("probe_fill", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, static_cast<SceSize>(step) * 1024u, nullptr);
            if (id < 0)
                break;
            blocks[n++] = id;
        }
    return n;
}

void WithPlayer(double seconds)
{
    static AudioMixer mixer;
    static int16_t out[1024];
    UserMusicPlayer player;
    const int before = FreeKiB();
    uint64_t begin = sceKernelGetProcessTimeWide();
    const bool started = player.Start(&mixer, "app0:tones", 7u);
    Log("[probe] player: Start %d, free KiB %d -> %d\n", started, before, FreeKiB());
    uint32_t firstMs = 0u;
    int lowest = before;
    for (uint32_t mixed = 0u; started && mixed < static_cast<uint32_t>(seconds * 48000.0); mixed += 512u)
    {
        player.Update();
        mixer.MixStereoFrames(out, 512u);
        if (firstMs == 0u && player.State() == UserMusicState::Playing)
        {
            firstMs = static_cast<uint32_t>((sceKernelGetProcessTimeWide() - begin) / 1000u);
            lowest = FreeKiB();
        }
        if ((mixed / 512u) % 400u == 399u)
            player.Next();
        const uint64_t due = begin + static_cast<uint64_t>(mixed) * 1000u / 48u; // As fast as it is heard
        const uint64_t now = sceKernelGetProcessTimeWide();
        if (due > now)
            sceKernelDelayThread(static_cast<SceUInt>(due - now));
    }
    const UserMusicStats s = player.Stats();
    Log("[probe] player: state %d, first sound after %u ms, %u files, %u left out, %u tracks, %u gaps, %u waits for the card, %d KiB in use, "
        "decoder %u ms for %u ms\n",
        static_cast<int>(player.State()), static_cast<unsigned>(firstMs), static_cast<unsigned>(s.files),
        static_cast<unsigned>(s.skipped), static_cast<unsigned>(s.tracks), static_cast<unsigned>(player.Underruns()),
        static_cast<unsigned>(s.cardWaits), before - lowest, static_cast<unsigned>(s.decodeMicros / 1000u), static_cast<unsigned>(s.decodedMs));
    begin = sceKernelGetProcessTimeWide();
    player.Stop(0.0f);
    const int after = FreeKiB();
    g_wrong += started && s.tracks > 0u && after == before ? 0 : 1;
    Log("[probe] player: Stop %u ms, free KiB %d, %s\n", static_cast<unsigned>((sceKernelGetProcessTimeWide() - begin) / 1000u), after,
        after == before ? "as before" : "NOT as before");
}

int Main(SceSize, void*)
{
    StackUse stack;
    stack.Paint();
    for (int i = 1; i <= 3; ++i)
    {
        g_wrong += Round(i, true) ? 0 : 1;
        Save();
    }
    WithPlayer(20.0);
    Save();
    // As in a race, and less than it needs: it may be refused then, but nothing may stay behind and nothing may stop
    static SceUID blocks[256];
    for (int keep : {4096, 2048, 1024, 256})
    {
        const uint32_t n = Fill(keep, blocks, 256u);
        const int left = FreeKiB();
        const bool there = Round(keep, false);
        Log("[probe] with %d KiB free: the module %s\n", left, there ? "loads" : "is refused");
        if (keep >= 4096)
            g_wrong += there ? 0 : 1;
        static AudioMixer mixer;
        UserMusicPlayer player;
        const bool started = player.Start(&mixer, "app0:tones", 1u);
        for (int i = 0; started && i < 40; ++i)
        {
            player.Update();
            sceKernelDelayThread(50000);
        }
        Log("[probe] with %d KiB free: the player %s, state %d, %d KiB left while it plays\n", left, started ? "starts" : "is refused",
            static_cast<int>(player.State()), FreeKiB());
        player.Stop(0.0f);
        g_wrong += FreeKiB() == left ? 0 : 1;
        for (uint32_t i = 0u; i < n; ++i)
            sceKernelFreeMemBlock(blocks[i]);
        Save();
    }
    const uint32_t used = stack.Used();
    g_wrong += used == 0u || used > stack.Size() / 4u * 3u ? 1 : 0;
    Log("[probe] stack: %u of %u bytes were used (before the pattern the lowest word was 0x%08X)\n", static_cast<unsigned>(used),
        static_cast<unsigned>(stack.Size()), static_cast<unsigned>(stack.Found()));
    return 0;
}

} // namespace

int main()
{
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    Log("[probe] my music, " __DATE__ " " __TIME__ ", processor %d MHz, free %d KiB\n", scePowerGetArmClockFrequency(), FreeKiB());
    // A stack as large as the player's; Main measures how much of it is used
    const SceUID id = sceKernelCreateThread("probe", Main, 0x10000100 - 0x20, kStack, 0, 0, nullptr);
    int r = id >= 0 ? sceKernelStartThread(id, 0, nullptr) : id;
    if (r >= 0)
        r = sceKernelWaitThreadEnd(id, nullptr, nullptr);
    Log("[probe] end: %s, %d wrong (thread 0x%08X), free %d KiB\n", g_wrong == 0 && r >= 0 ? "ALL GOOD" : "NOT GOOD", g_wrong,
        static_cast<unsigned>(r), FreeKiB());
    Save();
    sceKernelDelayThread(3000000);
    sceKernelExitProcess(0);
    return 0;
}
