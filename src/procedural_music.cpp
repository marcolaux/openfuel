#include <fuelgx/card_priority.h>
#include <fuelgx/load_turn.h>
#include <fuelgx/procedural_music.h>

#include <fuelgx/world_sound.h>

#include "music_loudness.h"
#include "procedural_mix.h"

#include <atomic>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <fuelgx/perf_probe.h>
#include <fuelgx/io_probe.h>
#else
#include <mutex>
#endif

namespace fuelgx
{

namespace
{

constexpr float kPi = 3.14159265358979323846f;

uint16_t ReadLe16(const uint8_t* p)
{
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

uint32_t ReadLe32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

float ClampF(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

class PackReader
{
public:
    PackReader() = default;
    ~PackReader() { Close(); }

    PackReader(const PackReader&) = delete;
    PackReader& operator=(const PackReader&) = delete;

    bool OpenFile(const char* path, uint64_t* outSize)
    {
        Close();
        if (!path || !path[0] || !outSize)
            return false;
#ifdef __vita__
        fd_ = sceIoOpen(path, SCE_O_RDONLY, 0);
        if (fd_ < 0)
            return false;
        const SceOff end = sceIoLseek(fd_, 0, SCE_SEEK_END);
        if (end < 32 || sceIoLseek(fd_, 0, SCE_SEEK_SET) < 0)
        {
            Close();
            return false;
        }
        size_ = static_cast<uint64_t>(end);
#else
        fp_ = fopen(path, "rb");
        if (!fp_)
            return false;
        if (fseeko(fp_, 0, SEEK_END) != 0)
        {
            Close();
            return false;
        }
        const off_t end = ftello(fp_);
        if (end < 32 || fseeko(fp_, 0, SEEK_SET) != 0)
        {
            Close();
            return false;
        }
        size_ = static_cast<uint64_t>(end);
#endif
        *outSize = size_;
        return true;
    }

    bool OpenMemory(const uint8_t* bytes, size_t size)
    {
        Close();
        if (!bytes || size < 32u)
            return false;
        mem_ = bytes;
        size_ = static_cast<uint64_t>(size);
        return true;
    }

    void Close()
    {
#ifdef __vita__
        if (fd_ >= 0)
        {
            sceIoClose(fd_);
            fd_ = -1;
        }
#else
        if (fp_)
        {
            fclose(fp_);
            fp_ = nullptr;
        }
#endif
        mem_ = nullptr;
        size_ = 0u;
    }

    bool ReadAt(uint64_t offset, void* dst, size_t byteCount)
    {
        if (!dst || byteCount == 0u || offset + byteCount > size_)
            return false;
        if (mem_)
        {
            memcpy(dst, mem_ + static_cast<size_t>(offset), byteCount);
            return true;
        }
#ifdef __vita__
        if (fd_ < 0)
            return false;
        uint8_t* p = static_cast<uint8_t*>(dst);
        size_t done = 0u;
        while (done < byteCount)
        {
            const card_priority::Hold hold;
            const int got = ioprobe::Timed(ioprobe::kMusic, ioprobe::kRead, "procedural music pack", [&] {
                return sceIoPread(fd_, p + done, static_cast<SceSize>(byteCount - done), static_cast<SceOff>(offset + done));
            });
            if (got <= 0)
                return false;
            done += static_cast<size_t>(got);
        }
        return true;
#else
        if (!fp_)
            return false;
        if (fseeko(fp_, static_cast<off_t>(offset), SEEK_SET) != 0)
            return false;
        return fread(dst, 1u, byteCount, fp_) == byteCount;
#endif
    }

private:
#ifdef __vita__
    SceUID fd_ = -1;
#else
    FILE* fp_ = nullptr;
#endif
    const uint8_t* mem_ = nullptr;
    uint64_t size_ = 0u;
};

} // namespace

uint32_t ProceduralCrc32(const uint8_t* data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0u; i < size; ++i)
    {
        crc ^= static_cast<uint32_t>(data[i]);
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

bool ParseProceduralPackDirectory(const uint8_t* bytes, size_t byteCount, uint64_t totalFileBytes,
                                  ProceduralPackHeader* outHeader, std::vector<ProceduralClip>* outClips)
{
    if (!bytes || byteCount < kProceduralHeaderBytes || !outHeader || !outClips)
        return false;

    ProceduralPackHeader h;
    h.magic = ReadLe32(bytes + 0);
    h.version = ReadLe16(bytes + 4);
    h.clipCount = ReadLe16(bytes + 6);
    h.sampleRate = ReadLe32(bytes + 8);
    h.totalFileBytes = ReadLe32(bytes + 12);
    h.directoryCrc32 = ReadLe32(bytes + 16);
    h.barFramesQ8[0] = ReadLe32(bytes + 20);
    h.barFramesQ8[1] = ReadLe32(bytes + 24);
    if (h.magic != kProceduralPackMagic || h.version != kProceduralPackVersion)
        return false;
    if (h.clipCount == 0u || h.clipCount > kProceduralMaxClips || h.sampleRate < 8000u || h.sampleRate > 48000u)
        return false;
    for (const uint32_t bar : h.barFramesQ8)
    {
        if (bar / 256u < h.sampleRate || bar / 256u > h.sampleRate * 8u) // 30 to 240 beats per minute
            return false;
    }
    const size_t tableBytes = static_cast<size_t>(h.clipCount) * kProceduralEntryBytes;
    const size_t dataBegin = kProceduralHeaderBytes + tableBytes;
    if (dataBegin > byteCount || h.totalFileBytes < dataBegin || h.totalFileBytes > totalFileBytes)
        return false;
    if (ProceduralCrc32(bytes + kProceduralHeaderBytes, tableBytes) != h.directoryCrc32)
        return false;

    outClips->clear();
    outClips->reserve(h.clipCount);
    for (uint32_t i = 0u; i < h.clipCount; ++i)
    {
        const uint8_t* p = bytes + kProceduralHeaderBytes + i * kProceduralEntryBytes;
        ProceduralClip c;
        c.nameCrc = ReadLe32(p + 0);
        if (p[4] >= static_cast<uint8_t>(ProceduralLayer::Count))
            return false;
        c.layer = static_cast<ProceduralLayer>(p[4]);
        c.channels = p[5];
        c.song = p[6];
        c.energy = p[7];
        c.moodMask = ReadLe16(p + 8);
        c.gainQ8 = ReadLe16(p + 10);
        c.dataOffset = ReadLe32(p + 12);
        c.dataBytes = ReadLe32(p + 16);
        c.frameCount = ReadLe32(p + 20);
        c.firstBar = ReadLe32(p + 24);
        c.bars = ReadLe16(p + 28);
        c.flags = ReadLe16(p + 30);
        for (uint32_t w = 0u; w < 4u; ++w)
            c.fits[w] = ReadLe32(p + 32 + w * 4u);

        if ((c.channels != 1u && c.channels != 2u) || c.song > 1u)
            return false;
        if (c.frameCount == 0u || (c.frameCount % kXboxAdpcmSamplesPerBlock) != 0u ||
            c.dataBytes != static_cast<uint64_t>(c.frameCount / kXboxAdpcmSamplesPerBlock) * kXboxAdpcmMonoBlockBytes * c.channels)
            return false;
        if (c.dataOffset < dataBegin || static_cast<uint64_t>(c.dataOffset) + c.dataBytes > h.totalFileBytes)
            return false;
        if (c.layer != ProceduralLayer::Pad &&
            (c.bars < 4u ||
             c.firstBar + static_cast<uint64_t>(c.bars) * h.barFramesQ8[c.song] / 256u > c.frameCount))
            return false;
        outClips->push_back(c);
    }
    *outHeader = h;
    return true;
}

struct ProceduralMusicPlayer::Impl
{
    static constexpr uint32_t kBlockFrames = 512u;        // 16 ms at 32 kHz
    static_assert(kBlockFrames == 2u * procmix::Room::kSteps, "the room runs at half rate");
    static constexpr uint32_t kChunkBlocks = 64u;         // 4,096 stereo frames for each read from the card
    static constexpr uint32_t kLayers      = static_cast<uint32_t>(ProceduralLayer::Count);
    static constexpr uint32_t kWays        = 3u;          // For each layer: one plays, two may still fade out
    static constexpr uint32_t kSlots       = kLayers * kWays;
    static constexpr uint32_t kEbbBars     = 12u;         // How long a band takes to leave before the other song, see `ebbs`
    static constexpr uint32_t kCell        = 4u;          // Bars; the chords of both songs go round in 1, 2 or 4
    static constexpr uint32_t kPad = 0u, kHarmony = 1u, kBass = 2u, kDrums = 3u;
    static constexpr uint64_t kNever = ~0ull;
    static constexpr float kMakeup = 1.45f; // 3.2 dB: about -13.5 LUFS; freeride.wav has -15.1, and more where it is loud
    static constexpr uint32_t kReserve = MusicRing::kFrames / 2u; // A quarter of a second before it is heard

    struct Slot
    {
        int32_t clip = -1; // -1 = free
        bool loop = false;
        uint32_t pos = 0u;         // Next frame of the clip
        uint32_t block = ~0u;      // The decoded one
        uint32_t chunkFirst = 0u, chunkCount = 0u;
        uint64_t begin = 0u;       // Song time at which it starts, and at which it is fully in
        uint64_t in = 0u;
        uint64_t out = kNever;     // Starts to leave, is gone
        uint64_t end = kNever;
        uint64_t last = kNever;    // The clip has no more sound from here on
        uint64_t over = kNever;    // Its last bar ends; what follows only rings out, or is silence
        float gain = 1.0f;
        uint8_t raw[kChunkBlocks * kXboxAdpcmMonoBlockBytes * 2u] = {};
        int16_t pcm[kXboxAdpcmSamplesPerBlock * 2u] = {};
    };

    // What a layer is doing, in bars
    struct Part
    {
        int32_t clip = -1;
        int32_t last = -1;       // The one before, or the same
        uint32_t slot = 0u;      // Which of its slots
        uint32_t clipBar = 0u;   // The bar of the clip at the next bar line
        uint32_t held = 0u;      // Bars since the clip came in
        uint32_t hold = 0u;      // It stays about this long, and goes round if it is shorter
        uint64_t since = 0u;     // Song time of that
    };

    AudioMixer* mixer = nullptr;
    MusicRing* previousRing = nullptr;
    MusicRing ring;
    PackReader reader;
    ProceduralPackHeader header = {};
    std::vector<ProceduralClip> clips;
    uint64_t lastHeard[kProceduralMaxClips] = {}; // Song time, 0 = not yet

    Slot slots[kSlots];
    Part parts[kLayers];
    uint32_t rng = 1u;
    uint64_t now = 0u; // Song time: frames made so far

    // One song and one tempo
    uint32_t song = 0u;
    double nextBar = 0.0;        // Song time of the next bar line
    uint32_t bar = 0u;           // Its number since the song came in
    uint32_t level = 0u;

    // The arc: calm, building up, the height, letting go. One after the other, without a gap in the beat
    uint32_t arcBar = 0u, arcBars = 32u;
    uint32_t songArcs = 0u;      // Whole ones of this song
    bool arcBreak = false;       // Begins with the guitar alone
    bool arcLast = false;        // Ends with the change to the other song
    bool ebbs = false;           // Our own packs: before the change of the song the band leaves one after the other
    uint32_t loudBars = 0u;      // Since the last break
    bool driving = false;
    float tension = 0.0f;        // 0 to 1, follows the arc slowly
    uint32_t breathBars = 0u;    // Until the next guitar comes in, while parked
    int32_t opening = -1;        // The harmony the section begins with
    int32_t lastGuitar = -1;     // What the next one has to go with, also after a rest

    float padGain = 0.0f, bandGain = 0.88f, guitarGain = 1.0f;
    float cutoff = 6000.0f;
    float lp[2][2] = {};         // Of the filter on pads and harmony
    float master = 0.0f;

    procmix::Room room; // So that a phrase that leaves has somewhere to go

    ProceduralMusicTelemetry telemetry = {};
    bool muted = false;
    ProceduralMusicStats stats = {};
    uint32_t reads = 0u, readMicros = 0u, clipMicros = 0u, mixMicros = 0u;
    uint32_t readMicrosMax = 0u, heldMicrosMax = 0u;
    uint32_t lowest = MusicRing::kFrames;
    bool wasFull = false;
    uint32_t underrunsBefore = 0u; // Of the mixer, when this music began

    float beds[kBlockFrames * 2u] = {}; // Pads and harmony; left and right in turn, like all of these but `send`
    float band[kBlockFrames * 2u] = {}; // Bass and drums
    float wet[kBlockFrames * 2u] = {};
    float send[kBlockFrames] = {};
    int16_t output[kBlockFrames * 2u] = {};
    MusicLoudness loudness;

#ifdef __vita__
    SceKernelLwMutexWork mutex = {};
    bool mutexCreated = false;
    SceUID thread = -1;
    uint32_t quit = 0u;
    void Lock() { sceKernelLockLwMutex(&mutex, 1, nullptr); }
    void Unlock() { sceKernelUnlockLwMutex(&mutex, 1); }
#else
    mutable std::mutex mutex;
    void Lock() const { mutex.lock(); }
    void Unlock() const { mutex.unlock(); }
#endif

    float Seconds(float s) const { return s * static_cast<float>(header.sampleRate); }
    double BarFrames() const { return static_cast<double>(header.barFramesQ8[song]) * (1.0 / 256.0); }

    float Random(float lo, float hi)
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return lo + (hi - lo) * static_cast<float>(rng >> 8) * (1.0f / 16777216.0f);
    }
    uint32_t RandomInt(uint32_t lo, uint32_t hi) // Both included
    {
        const uint32_t v = lo + static_cast<uint32_t>(Random(0.0f, static_cast<float>(hi - lo + 1u)));
        return v > hi ? hi : v;
    }

    static uint16_t Mood(const ProceduralMusicTelemetry& t)
    {
        const float day = SoundDaylight(t.hourOfDay);
        uint16_t m = day >= 0.72f ? kProcMoodDay : (day <= 0.25f ? kProcMoodNight : kProcMoodDawnDusk);
        if (t.altitudeMeters >= 1150.0f)
            m |= kProcMoodHighAlt;
        if (t.trees >= 0.14f || t.meadow >= 0.35f)
            m |= kProcMoodForest;
        if (t.tornado || t.rain >= 0.10f || t.cloud >= 0.68f)
            m |= kProcMoodStorm;
        if (t.snow >= 0.10f)
            m |= kProcMoodSnow;
        return m;
    }

    static uint32_t Micros()
    {
#ifdef __vita__
        return static_cast<uint32_t>(sceKernelGetProcessTimeWide());
#else
        return 0u;
#endif
    }

    // How much of the band the drive asks for
    static uint32_t WantedLevel(const ProceduralMusicTelemetry& t)
    {
        const float speed = t.speedMps * (t.offRoad ? 1.15f : 1.0f) + (t.tornado ? 12.0f : 0.0f);
        return speed < 3.5f ? 1u : (speed < 12.0f ? 2u : (speed < 26.0f ? 3u : 4u));
    }

    // ---- Clips -----------------------------------------------------------------------------------------------------

    // Fits what the other layers will be playing from the next bar line on
    bool FitsAll(uint32_t clip, uint32_t layer) const
    {
        for (uint32_t l = 0u; l < kLayers; ++l)
        {
            if (l != layer && parts[l].clip >= 0 && !clips[clip].Fits(static_cast<uint32_t>(parts[l].clip)))
                return false;
        }
        return true;
    }

    // By chance, but rather one that suits the place and has not been heard for long. -1 = there is none.
    int32_t Pick(uint32_t layer, uint32_t energy, uint16_t mood, bool solo)
    {
        float weight[kProceduralMaxClips];
        float total = 0.0f;
        for (uint32_t i = 0u; i < clips.size(); ++i)
        {
            const ProceduralClip& c = clips[i];
            weight[i] = 0.0f;
            if (static_cast<uint32_t>(c.layer) != layer || (layer != kPad && c.song != song) ||
                static_cast<int32_t>(i) == parts[layer].clip || (solo && (c.flags & kProcClipSolo) == 0u) || !FitsAll(i, layer))
                continue;
            if (layer == kHarmony && lastGuitar >= 0 &&
                (static_cast<int32_t>(i) == lastGuitar || !c.Fits(static_cast<uint32_t>(lastGuitar))))
                continue;
            float w = 1.0f;
            for (uint32_t bits = static_cast<uint32_t>(c.moodMask & mood); bits != 0u; bits &= bits - 1u)
                w += 0.8f;
            if ((c.flags & kProcClipPlace) != 0u && (c.moodMask & mood) == 0u)
                w *= 0.02f; // Only if its own have just been heard, or there are none
            const uint32_t off = c.energy > energy ? c.energy - energy : energy - c.energy;
            w *= off == 0u ? 1.0f : (off == 1u ? 0.35f : 0.06f);
            if (layer == kHarmony && energy > 0u && c.energy == 0u)
                w *= 0.05f; // It is made to be alone, and the bass would have to go
            if (lastHeard[i] != 0u)
            {
                const float age = static_cast<float>(now - lastHeard[i]) / Seconds(300.0f);
                w *= age >= 1.0f ? 1.0f : 0.02f + 0.98f * age * age;
            }
            weight[i] = w;
            total += w;
        }
        float at = Random(0.0f, total);
        int32_t last = -1;
        for (uint32_t i = 0u; i < clips.size() && total > 0.0f; ++i)
        {
            if (weight[i] <= 0.0f)
                continue;
            last = static_cast<int32_t>(i);
            at -= weight[i];
            if (at <= 0.0f)
                break;
        }
        return last;
    }

    // ---- Coming and going. `line` is the bar line; a new clip is there on it, an old one gone just after it. --------

    // `before` and `after` the line in seconds
    void Leave(uint32_t layer, uint64_t line, float before, float after)
    {
        Part& p = parts[layer];
        if (p.clip < 0)
            return;
        Slot& s = slots[layer * kWays + p.slot];
        lastHeard[p.clip] = line;
        const uint64_t lead = static_cast<uint64_t>(Seconds(before));
        s.out = line > lead ? line - lead : 0u;
        s.end = line + static_cast<uint64_t>(Seconds(after));
        const uint64_t most = line + 64u < s.over ? s.over : s.last; // A long fade has to be through before the clip is
        if (s.end > most)
            s.end = most;
        if (s.out >= s.end)
            s.out = s.end > 160u ? s.end - 160u : 0u;
        p.clip = -1;
    }

    // Free, or the one that is nearest to its end
    uint32_t FreeWay(uint32_t layer) const
    {
        uint32_t best = (parts[layer].slot + 1u) % kWays;
        for (uint32_t i = 1u; i < kWays; ++i)
        {
            const uint32_t w = (parts[layer].slot + i) % kWays;
            const Slot &s = slots[layer * kWays + w], &b = slots[layer * kWays + best];
            if (b.clip >= 0 && (s.clip < 0 || s.end < b.end))
                best = w;
        }
        return best;
    }

    // Comes in `lead` seconds before the line, or takes `rise` seconds after it
    void Enter(uint32_t layer, int32_t clip, uint32_t clipBar, uint64_t line, float fade, float rise = 0.0f)
    {
        const ProceduralClip& c = clips[static_cast<size_t>(clip)];
        Part& p = parts[layer];
        p.slot = FreeWay(layer);
        Slot& s = slots[layer * kWays + p.slot];
        uint64_t lead = static_cast<uint64_t>(Seconds(fade));
        uint32_t from = 0u;
        if (c.layer == ProceduralLayer::Pad)
        {
            from = static_cast<uint32_t>(Random(0.0f, static_cast<float>(c.frameCount - 1u)));
        }
        else
        {
            const uint32_t downbeat = c.firstBar + static_cast<uint32_t>(clipBar * BarFrames() + 0.5);
            lead = lead < downbeat ? lead : downbeat;
            lead = lead < line - now ? lead : line - now; // The bar line stays where it is, whatever happens
            from = downbeat - static_cast<uint32_t>(lead);
        }
        s.clip = clip;
        s.loop = c.layer == ProceduralLayer::Pad;
        s.pos = from;
        s.block = ~0u;
        s.chunkCount = 0u;
        s.begin = s.loop ? line : line - lead;
        s.in = s.begin + (lead > 0u ? lead : 1u) + static_cast<uint64_t>(Seconds(rise));
        s.out = s.end = kNever;
        s.last = s.loop ? kNever : s.begin + (c.frameCount - from);
        s.over = s.loop ? kNever : line + static_cast<uint64_t>((c.bars - clipBar) * BarFrames());
        s.gain = static_cast<float>(c.gainQ8) * (1.0f / 256.0f);
        p.clip = clip;
        p.clipBar = clipBar;
        if (p.last != clip)
        {
            p.held = 0u;
            p.hold = kCell * (layer == kHarmony ? RandomInt(2u, 6u) : (layer == kBass ? RandomInt(3u, 7u) : RandomInt(4u, 8u)));
        }
        p.last = clip;
        p.since = line;
        if (layer == kHarmony)
            lastGuitar = clip;
        lastHeard[clip] = line;
        Lock();
        ++stats.clipsStarted;
        stats.clip[layer] = static_cast<int16_t>(clip);
        stats.clipBar[layer] = clipBar;
        Unlock();
    }

    // From one clip to the next on the bar line, or round again
    void Change(uint32_t layer, int32_t clip, uint32_t clipBar, uint64_t line)
    {
        const bool drums = layer == kDrums;
        Leave(layer, line, drums ? 0.012f : 0.16f, drums ? 0.002f : 0.03f);
        Enter(layer, clip, clipBar, line, drums ? 0.004f : (layer == kBass ? 0.02f : 0.06f));
    }

    float BarSeconds() const { return static_cast<float>(BarFrames()) / static_cast<float>(header.sampleRate); }

    // Goes on under what comes, and gets quieter for so many bars
    void FadeAway(uint32_t layer, uint64_t line, float bars)
    {
        if (Ended(parts[layer])) // Nothing left of it to fade: once more from the same place of the four bars
            Change(layer, parts[layer].clip, bar % kCell, line);
        Leave(layer, line, 0.0f, bars * BarSeconds());
    }

    // A place to begin in the clip that keeps the four-bar cycle, in its first half
    uint32_t BeginBar(int32_t clip)
    {
        const uint32_t cells = clips[static_cast<size_t>(clip)].bars / kCell;
        return RandomInt(0u, (cells - 1u) / 2u) * kCell + bar % kCell;
    }

    // A guitar that goes with the last one, else any
    int32_t PickGuitar(uint32_t energy, uint16_t mood, bool solo)
    {
        const int32_t clip = Pick(kHarmony, energy, mood, solo);
        if (clip >= 0 || lastGuitar < 0)
            return clip;
        lastGuitar = -1;
        return Pick(kHarmony, energy, mood, solo);
    }

    bool Ended(const Part& p) const { return p.clip >= 0 && p.clipBar >= clips[static_cast<size_t>(p.clip)].bars; }

    void ChangePad(uint16_t mood, uint64_t at, float fade)
    {
        const int32_t old = parts[kPad].clip;
        if (slots[kPad * kWays + FreeWay(kPad)].clip >= 0) // Still fading out from the last times
            return;
        const int32_t next = Pick(kPad, 0u, mood, false);
        if (next < 0)
        {
            if (old >= 0 && !FitsAll(static_cast<uint32_t>(old), kPad))
                Leave(kPad, at, 0.0f, 1.2f);
            return;
        }
        Leave(kPad, at, 0.0f, fade);
        Enter(kPad, next, 0u, at, fade);
    }

    // ---- The arranger ----------------------------------------------------------------------------------------------

    bool Have(uint32_t which) const
    {
        for (const ProceduralClip& c : clips)
        {
            if (c.song == which && c.layer == ProceduralLayer::Harmony && (c.flags & kProcClipSolo) != 0u)
                return true;
        }
        return false;
    }

    // From bar `from` of a new arc on, which is on the count of the song
    void BeginArc(uint16_t mood, bool drive, uint32_t from)
    {
        arcBar = from;
        arcBars = RandomInt(7u, 11u) * kCell;
        arcBreak = from < kCell && loudBars >= 3u * kCell && Random(0.0f, 1.0f) < 0.75f;
        // Mostly Free Ride, the other song rather by night and in a storm; never one of them for too long
        const float other = (mood & (kProcMoodNight | kProcMoodStorm)) ? 0.6f : 0.4f;
        if (song == 0u)
            arcLast = songArcs >= 1u && (songArcs >= 3u || Random(0.0f, 1.0f) < other);
        else
            arcLast = !drive || songArcs >= 1u || Random(0.0f, 1.0f) < 0.5f;
        if (song == 1u && !drive)
            arcBars = 6u * kCell; // It has only two guitars that can be alone
        arcLast = arcLast && Have(song ^ 1u);
        Lock();
        ++stats.sections;
        stats.song = static_cast<uint8_t>(song);
        Unlock();
    }

    // The song comes in with the guitar chosen before
    void BeginSong(uint32_t which, uint16_t mood, bool drive, uint64_t line)
    {
        song = which;
        nextBar = static_cast<double>(line);
        bar = 0u;
        level = 1u;
        songArcs = loudBars = breathBars = 0u;
        for (uint32_t l = kHarmony; l < kLayers; ++l)
            parts[l].clip = -1;
        BeginArc(mood, drive, 0u);
    }

    // The pad between two songs already belongs to the guitar that follows, if possible also to the one that leaves
    void OpeningPad(uint32_t which, uint16_t mood, uint64_t at, float fade)
    {
        const uint32_t was = song;
        const int32_t leaving = parts[kHarmony].clip, old = parts[kPad].clip;
        song = which;
        parts[kHarmony].clip = parts[kPad].clip = -1;
        opening = PickGuitar(0u, mood, true);
        song = was;
        parts[kHarmony].clip = opening;
        parts[kPad].clip = -1;
        const int32_t pad = old >= 0 && FitsAll(static_cast<uint32_t>(old), kPad) ? old : Pick(kPad, 0u, mood, false);
        parts[kHarmony].clip = leaving;
        parts[kPad].clip = old;
        if (pad >= 0 && pad != old)
        {
            Leave(kPad, at, 0.0f, fade);
            Enter(kPad, pad, 0u, at, fade);
        }
    }

    // Where the arc is, 0 to 1
    float ArcTension() const
    {
        const float u = static_cast<float>(arcBar) / static_cast<float>(arcBars);
        const float up = ClampF(u * (1.0f / 0.6f), 0.0f, 1.0f);
        const float down = ebbs && arcLast && driving
                               ? ClampF(1.0f - static_cast<float>(arcBars - arcBar) * (1.0f / static_cast<float>(kEbbBars)), 0.0f, 1.0f)
                               : ClampF((u - 0.85f) * (1.0f / 0.15f), 0.0f, 1.0f);
        return up * up * (3.0f - 2.0f * up) * (1.0f - 0.7f * down);
    }

    // Decides what happens at the bar line `line`, shortly before it
    void PlanBar(const ProceduralMusicTelemetry& t, uint64_t line)
    {
        const uint16_t mood = Mood(t);
        const uint32_t wanted = WantedLevel(t);
        const bool cell = bar % kCell == 0u;
        const bool drive = wanted > 1u;

        if (arcBar >= arcBars)
        {
            if (arcLast)
            {
                BeginSong(song ^ 1u, mood, drive, line);
            }
            else
            {
                ++songArcs;
                BeginArc(mood, drive, 0u);
            }
        }
        // The change to the other song takes the last four bars and is not called off
        bool outro = arcLast && arcBar + kCell >= arcBars;
        if (drive != driving && !outro)
            BeginArc(mood, drive, drive ? kCell + bar % kCell : bar % kCell); // Off we go, or time to rest
        outro = arcLast && arcBar + kCell >= arcBars;
        driving = drive;

        if (outro)
        {
            // The band leaves, the guitar slowly after it, and the pad of the next song is there before its guitar
            level = 1u;
            FadeAway(kDrums, line, ebbs ? 3.0f : 1.0f);
            FadeAway(kBass, line, 1.0f);
            if (arcBar + kCell == arcBars)
            {
                OpeningPad(song ^ 1u, mood, line, 1.5f * BarSeconds());
                FadeAway(kHarmony, line, 4.0f);
            }
            CountBar();
            return;
        }

        // How much of the band the arc allows: the guitar, the hats, the band, and only then everything
        uint32_t most = wanted;
        if (drive && arcBar < kCell && (arcBreak || bar < kCell))
            most = 1u;
        else if (drive && arcBar < 2u * kCell && (arcBreak || bar < 2u * kCell))
            most = 2u;
        else if (drive && static_cast<float>(arcBar) < 0.4f * static_cast<float>(arcBars))
            most = wanted > 3u ? wanted - 1u : wanted;
        // The ebb: calmer drums for four bars, then the bass goes and a guitar that can be alone takes over, then the drums go too
        const uint32_t left = arcBars - arcBar;
        const bool ebb = ebbs && drive && arcLast && left <= kEbbBars;
        if (ebb)
        {
            const uint32_t still = left > 2u * kCell ? 3u : 2u;
            most = most < still ? most : still;
            most = most < level ? most : level;
        }
        const uint32_t before = level;
        if (most < level)
            level = !drive || cell ? most : level;
        else if (cell || (bar % 2u == 0u && level < 3u))
            level = most > level ? level + 1u : most;
        loudBars = level >= 3u ? loudBars + 1u : (level <= 1u ? 0u : loudBars);

        const bool drums = level >= 2u, bass = level >= 3u, alone = !drums && !bass;
        const uint32_t energy = level >= 4u ? 2u : (level >= 2u ? 1u : 0u);
        const bool height = level >= 4u && before < 4u; // Everything is new at once here

        // Harmony first: the others go by it
        Part& h = parts[kHarmony];
        if (h.clip < 0)
        {
            if (breathBars > 0u && !drive)
                --breathBars;
            else
                NextGuitar(energy, mood, alone, line, 0.0f, alone ? 1.5f : 0.5f);
        }
        else
        {
            const ProceduralClip& c = clips[static_cast<size_t>(h.clip)];
            if (Ended(h))
                Change(kHarmony, h.clip, bar % kCell, line);
            const bool solo = (c.flags & kProcClipSolo) != 0u;
            if (!drive && !solo)
            {
                NextGuitar(0u, mood, true, line, 2.0f, 1.0f); // The car has stopped: one that can be alone
            }
            else if (!drive)
            {
                // In the last four bars of a phrase the next one grows out of it, now and then after a breath
                const bool enough = h.held + kCell >= h.hold || h.held + kCell >= 2u * c.bars;
                const bool soonOver = arcLast && arcBar + 3u * kCell > arcBars; // No new one for a few seconds only
                if (cell && h.clipBar + kCell == c.bars && h.held >= kCell && enough && !soonOver)
                {
                    if (Random(0.0f, 1.0f) < 0.25f)
                    {
                        FadeAway(kHarmony, line, 4.0f);
                        breathBars = kCell - 1u; // Its first bar is on the next group of four
                    }
                    else
                    {
                        NextGuitar(0u, mood, true, line, 4.0f, 2.0f);
                    }
                }
            }
            else if (ebb)
            {
                if (left == 2u * kCell && !solo)
                    NextGuitar(0u, mood, true, line, 3.0f, 2.0f);
            }
            else if (cell && !alone && (h.held >= h.hold || (height && c.energy < 2u && h.held >= kCell)))
            {
                NextGuitar(energy, mood, false, line, 1.0f, 0.5f);
            }
        }

        Part& b = parts[kBass];
        if (!bass)
        {
            FadeAway(kBass, line, ebb ? 4.0f : 1.0f);
        }
        else
        {
            const bool ended = Ended(b);
            const bool wrong = b.clip >= 0 && !FitsAll(static_cast<uint32_t>(b.clip), kBass);
            const bool stale = b.clip >= 0 && cell && b.held >= b.hold && !ebb;
            if (ended && !wrong && !stale)
            {
                Change(kBass, b.clip, bar % kCell, line);
            }
            else if (wrong || stale || (b.clip < 0 && cell))
            {
                const int32_t keepPad = parts[kPad].clip;
                parts[kPad].clip = -1;
                const int32_t clip = Pick(kBass, energy, mood, false);
                if (clip >= 0 && b.clip < 0)
                    Enter(kBass, clip, BeginBar(clip), line, 0.02f, 0.5f * BarSeconds());
                else if (clip >= 0)
                    Change(kBass, clip, BeginBar(clip), line);
                else if (wrong)
                    FadeAway(kBass, line, 0.25f);
                else if (ended)
                    Change(kBass, b.clip, bar % kCell, line);
                parts[kPad].clip = keepPad;
            }
        }

        Part& d = parts[kDrums];
        if (!drums)
        {
            FadeAway(kDrums, line, 1.0f);
        }
        else
        {
            const bool ended = Ended(d);
            const bool calm = ebb && left == kEbbBars && d.clip >= 0;
            const bool dull = !ebb && d.clip >= 0 && cell && clips[static_cast<size_t>(d.clip)].energy < energy &&
                              (height || d.held >= 2u * kCell);
            const bool stale = d.clip >= 0 && cell && d.held >= d.hold && !ebb;
            if (calm)
            {
                const int32_t clip = Pick(kDrums, 0u, mood, false);
                if (clip >= 0 && clips[static_cast<size_t>(clip)].energy < clips[static_cast<size_t>(d.clip)].energy)
                    Change(kDrums, clip, BeginBar(clip), line);
                else if (ended)
                    Change(kDrums, d.clip, bar % kCell, line);
            }
            else if (ended && !dull && !stale)
            {
                Change(kDrums, d.clip, bar % kCell, line);
            }
            else if (d.clip < 0 || dull || stale)
            {
                const int32_t clip = Pick(kDrums, level == 2u ? 0u : energy, mood, false);
                if (clip >= 0 && d.clip < 0)
                    Enter(kDrums, clip, BeginBar(clip), line, 0.004f, BarSeconds());
                else if (clip >= 0)
                    Change(kDrums, clip, BeginBar(clip), line);
                else if (ended)
                    Change(kDrums, d.clip, bar % kCell, line);
            }
        }

        const Part& p = parts[kPad];
        if (p.clip < 0 || !FitsAll(static_cast<uint32_t>(p.clip), kPad) ||
            (cell && static_cast<float>(line - p.since) > Seconds(48.0f)))
            ChangePad(mood, line, 4.0f);
        CountBar();
    }

    // The old one fades for `out` bars under the new one, which takes `rise` bars. The rhythm section goes by the new harmony,
    // not the other way round
    void NextGuitar(uint32_t energy, uint16_t mood, bool alone, uint64_t line, float out, float rise)
    {
        const int32_t keepBass = parts[kBass].clip, keepPad = parts[kPad].clip;
        parts[kBass].clip = parts[kPad].clip = -1;
        const int32_t clip = opening >= 0 ? opening : PickGuitar(energy, mood, alone);
        opening = -1;
        parts[kBass].clip = keepBass;
        parts[kPad].clip = keepPad;
        if (clip < 0)
            return;
        FadeAway(kHarmony, line, out);
        Enter(kHarmony, clip, alone ? bar % kCell : BeginBar(clip), line, 0.06f, rise * BarSeconds());
    }

    void CountBar()
    {
        for (uint32_t l = kHarmony; l < kLayers; ++l)
        {
            ++parts[l].clipBar;
            ++parts[l].held;
        }
        ++bar;
        ++arcBar;
        nextBar += BarFrames();
    }

    // ---- Sound -----------------------------------------------------------------------------------------------------

    bool Decode(Slot& s, uint32_t block)
    {
        const ProceduralClip& c = clips[static_cast<size_t>(s.clip)];
        const uint32_t bytes = kXboxAdpcmMonoBlockBytes * c.channels;
        if (s.chunkCount == 0u || block < s.chunkFirst || block >= s.chunkFirst + s.chunkCount)
        {
            const uint32_t left = c.frameCount / kXboxAdpcmSamplesPerBlock - block;
            const uint32_t most = static_cast<uint32_t>(sizeof(s.raw)) / bytes; // Twice as long for one channel
            const uint32_t count = left < most ? left : most;
            s.chunkCount = 0u;
            const uint32_t since = Micros();
            if (!reader.ReadAt(c.dataOffset + static_cast<uint64_t>(block) * bytes, s.raw, static_cast<size_t>(count) * bytes))
                return false;
            const uint32_t took = Micros() - since;
            readMicros += took;
            readMicrosMax = took > readMicrosMax ? took : readMicrosMax;
            ++reads;
            s.chunkFirst = block;
            s.chunkCount = count;
        }
        const uint8_t* src = s.raw + static_cast<size_t>(block - s.chunkFirst) * bytes;
        if (c.channels == 2u)
            procmix::DecodeStereo(src, s.pcm);
        else
            procmix::DecodeMono(src, s.pcm);
        s.block = block;
        return true;
    }

    // Fades take seconds; a float from 64 bits would be a call of the library
    static float Span(uint64_t from, uint64_t to) { return static_cast<float>(static_cast<uint32_t>(to - from)); }

    static float Envelope(const Slot& s, uint64_t at)
    {
        float e = 1.0f;
        if (at < s.in)
            e = at <= s.begin ? 0.0f : sinf(0.5f * kPi * Span(s.begin, at) / Span(s.begin, s.in));
        if (at > s.out)
            e *= at >= s.end ? 0.0f : cosf(0.5f * kPi * Span(s.out, at) / Span(s.out, s.end));
        return e;
    }

    void MixSlot(Slot& s, float gain, float sendGain, float* mix)
    {
        if (s.clip < 0)
            return;
        const ProceduralClip& c = clips[static_cast<size_t>(s.clip)];
        uint32_t f = s.begin > now ? (s.begin - now < kBlockFrames ? static_cast<uint32_t>(s.begin - now) : kBlockFrames) : 0u;
        const float scale = gain * s.gain * (1.0f / 32768.0f);
        uint64_t rampAt = kNever; // The end of one straight piece of a fade is the beginning of the next
        float ramp = 0.0f;
        while (f < kBlockFrames)
        {
            if (now + f >= s.end || (s.pos >= c.frameCount && !s.loop))
            {
                s.clip = -1;
                return;
            }
            if (s.pos >= c.frameCount)
                s.pos = 0u;
            const uint32_t block = s.pos / kXboxAdpcmSamplesPerBlock;
            if (block != s.block && !Decode(s, block))
            {
                s.clip = -1;
                return;
            }
            const uint32_t inside = s.pos % kXboxAdpcmSamplesPerBlock;
            uint32_t n = kXboxAdpcmSamplesPerBlock - inside;
            n = n < kBlockFrames - f ? n : kBlockFrames - f;
            float g = scale, step = 0.0f;
            if (now + f < s.in || now + f + n > s.out)
            {
                n = n < procmix::kRampFrames ? n : procmix::kRampFrames;
                g = scale * (rampAt == now + f ? ramp : Envelope(s, now + f));
                rampAt = now + f + n;
                ramp = Envelope(s, rampAt);
                step = (scale * ramp - g) / static_cast<float>(n);
            }
            const int16_t* pcm = s.pcm + inside * c.channels;
            if (c.channels == 2u)
                procmix::AddStereo(pcm, n, g, step, sendGain, mix + f * 2u, send + f);
            else
                procmix::AddMono(pcm, n, g, step, sendGain, mix + f * 2u, send + f);
            f += n;
            s.pos += n;
        }
    }

    void Held(uint32_t micros) { heldMicrosMax = micros > heldMicrosMax ? micros : heldMicrosMax; }

    bool StepBlock()
    {
        const uint32_t space = ring.Free();
        if (space < kBlockFrames)
        {
            wasFull = true;
            return false;
        }
        const uint32_t there = MusicRing::kFrames - space;
        lowest = wasFull && there < lowest ? there : lowest;
        const uint32_t from = Micros(), readFrom = readMicros;
        Lock();
        const ProceduralMusicTelemetry t = telemetry;
        const bool quiet = muted;
        Unlock();

        // Early enough for the longest way in and out around a bar line
        while (static_cast<double>(now + kBlockFrames) + static_cast<double>(Seconds(0.3f)) >= nextBar)
            PlanBar(t, static_cast<uint64_t>(nextBar + 0.5));

        memset(beds, 0, sizeof(beds));
        memset(band, 0, sizeof(band));
        memset(send, 0, sizeof(send));

        // The arc is in everything: more of the pad and of the guitar, and more light on them
        tension += 0.005f * (ArcTension() - tension);
        const float padTarget = level <= 1u ? (parts[kHarmony].clip >= 0 ? 0.75f + 0.45f * tension : 1.7f) : 0.40f + 0.30f * tension;
        padGain += 0.006f * (padTarget - padGain);
        guitarGain = 0.76f + 0.38f * tension;
        const float bandTarget = (level >= 4u ? 0.94f : 0.82f) + 0.10f * tension;
        bandGain += 0.02f * (bandTarget - bandGain);
        uint32_t voices = 0u;
        const uint32_t clipsFrom = Micros(), readBefore = readMicros;
        for (uint32_t i = 0u; i < kSlots; ++i)
        {
            const uint32_t layer = i / kWays;
            const float gain = layer == kPad ? padGain : (layer == kHarmony ? guitarGain : bandGain);
            const float room_ = layer == kHarmony ? 0.10f : (layer == kDrums ? 0.05f : 0.0f);
            MixSlot(slots[i], gain, room_, layer <= kHarmony ? beds : band);
            voices += slots[i].clip >= 0 ? 1u : 0u;
        }

        const uint32_t clipsTo = Micros();
        clipMicros += clipsTo - clipsFrom - (readMicros - readBefore);

        // Air by day and up high, less of it by night and in a storm. Never so little that the guitars go dull.
        const float height = ClampF((t.altitudeMeters - 180.0f) * (1.0f / 2200.0f), 0.0f, 1.0f);
        const float dark = ClampF(t.rain + 0.5f * t.cloud, 0.0f, 1.0f) + (t.tornado ? 0.5f : 0.0f);
        const float target = ClampF(6200.0f + 3000.0f * SoundDaylight(t.hourOfDay) + 1800.0f * height - 2600.0f * dark, 3600.0f, 10500.0f) * (0.42f + 0.58f * tension);
        cutoff += 0.008f * (target - cutoff);
        const float w = 2.0f * kPi * cutoff / static_cast<float>(header.sampleRate);
        const float cw = cosf(w), alpha = sinf(w) * 0.7071f, inv = 1.0f / (1.0f + alpha);
        const procmix::LowPass light = {0.5f * (1.0f - cw) * inv, -2.0f * cw * inv, (1.0f - alpha) * inv};
        procmix::Filter(light, lp, beds, kBlockFrames);
        room.Run(send, wet);

        const float to = quiet ? 0.0f : 1.0f;
        const float slope = ClampF(to - master, -1.0f / 16.0f, 1.0f / 16.0f) / static_cast<float>(kBlockFrames);
        master = loudness.Run(beds, band, wet, kMakeup, master, slope, kBlockFrames, output);
        ring.Write(output, kBlockFrames);
        now += kBlockFrames;
        const uint32_t done = Micros();
        mixMicros += done - clipsTo;
        Held(done - from - (readMicros - readFrom));

        Lock();
        stats.reads = reads;
        stats.readMicros = readMicros;
        stats.clipMicros = clipMicros;
        stats.mixMicros = mixMicros;
        stats.readMicrosMax = readMicrosMax;
        stats.heldMicrosMax = heldMicrosMax;
        stats.lowestFrames = lowest;
        stats.framesGenerated = now;
        stats.activeVoices = voices;
        stats.filterCutoffHz = cutoff;
        stats.level = static_cast<uint8_t>(level);
        for (uint32_t l = 0u; l < kLayers; ++l)
            stats.clip[l] = static_cast<int16_t>(parts[l].clip);
        Unlock();
        return true;
    }

#ifdef __vita__
    static int Main(SceSize, void* argument)
    {
        Impl* self = *static_cast<Impl**>(argument);
        while (!__atomic_load_n(&self->quit, __ATOMIC_ACQUIRE))
        {
            if (self->StepBlock())
                continue;
            constexpr uint32_t kPause = 12000u;
            const uint32_t since = Micros();
            sceKernelDelayThread(kPause);
            const uint32_t took = Micros() - since;
            self->Held(took > kPause ? took - kPause : 0u);
        }
        return 0;
    }
#endif

    bool Start(AudioMixer* targetMixer, uint32_t seed)
    {
        bool harmony = false;
        for (const ProceduralClip& c : clips)
        {
            ebbs = ebbs || (c.flags & kProcClipPlace) != 0u;
            harmony = harmony || (c.layer == ProceduralLayer::Harmony && (c.flags & kProcClipSolo) != 0u);
        }
        if (!harmony)
            return false;

        // Neighbouring seeds should not begin alike
        rng = seed * 2654435761u ^ (seed >> 15) ^ 0x9E3779B9u;
        rng = rng != 0u ? rng : 1u;
        for (uint32_t i = 0u; i < 4u; ++i)
            Random(0.0f, 1.0f);
#ifdef __vita__
        if (sceKernelCreateLwMutex(&mutex, "fuelgx_procmus", 0, 0, nullptr) < 0)
            return false;
        mutexCreated = true;
#endif
        // A pad opens, the first guitar follows
        const uint16_t mood = Mood(telemetry);
        const uint32_t first = !Have(0u) || (Have(1u) && Random(0.0f, 1.0f) < 0.34f) ? 1u : 0u;
        driving = WantedLevel(telemetry) > 1u;
        OpeningPad(first, mood, 0u, 2.0f);
        BeginSong(first, mood, driving, static_cast<uint64_t>(Seconds(Random(2.0f, 4.0f))));

        mixer = targetMixer;
        previousRing = targetMixer->AttachedMusic();
        ring.Restart(header.sampleRate);
        ring.SetReserve(kReserve);
        underrunsBefore = targetMixer->GetTelemetry().musicUnderruns;
        targetMixer->AttachMusic(&ring);
        targetMixer->SetMusicStreamGain(1.0f);
#ifdef __vita__
        // Below the game and the sound, but above the threads that build ground (+6) and plants (+8): after a jump the
        // game waits for those, they take every core for more than a second, and the ring holds half of one
        thread = sceKernelCreateThread("fuelgx_procmus", Impl::Main,
                                       fuelgx::load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) + 5, 32 * 1024, 0, 0, nullptr);
        fuelgx::perf::PlaceWorker(thread, "procmusic");
        Impl* self = this;
        if (thread < 0 || sceKernelStartThread(thread, sizeof(self), &self) < 0)
            return false;
#endif
        return true;
    }
};

ProceduralMusicPlayer::ProceduralMusicPlayer() = default;
ProceduralMusicPlayer::~ProceduralMusicPlayer() { Close(); }

bool ProceduralMusicPlayer::Open(AudioMixer* mixer, const char* packPath, uint32_t seed)
{
    Close();
    if (!mixer || !packPath || !packPath[0])
        return false;

    // Checked before the player is allocated: a missing or a wrong file costs nothing
    PackReader probe;
    uint64_t fileSize = 0u;
    uint8_t head[kProceduralHeaderBytes];
    if (!probe.OpenFile(packPath, &fileSize) || !probe.ReadAt(0u, head, sizeof(head)))
        return false;
    const uint32_t count = ReadLe16(head + 6);
    if (ReadLe32(head) != kProceduralPackMagic || count == 0u || count > kProceduralMaxClips)
        return false;
    std::vector<uint8_t> table(kProceduralHeaderBytes + static_cast<size_t>(count) * kProceduralEntryBytes);
    ProceduralPackHeader parsedHeader;
    std::vector<ProceduralClip> parsedClips;
    if (!probe.ReadAt(0u, table.data(), table.size()) ||
        !ParseProceduralPackDirectory(table.data(), table.size(), fileSize, &parsedHeader, &parsedClips))
        return false;
    probe.Close();

    std::unique_ptr<Impl> next(new Impl());
    uint64_t reopenedSize = 0u;
    if (!next->reader.OpenFile(packPath, &reopenedSize) || reopenedSize != fileSize)
        return false;
    next->header = parsedHeader;
    next->clips = static_cast<std::vector<ProceduralClip>&&>(parsedClips);

    impl_ = static_cast<std::unique_ptr<Impl>&&>(next);
    if (!impl_->Start(mixer, seed))
    {
        Close();
        return false;
    }
    missingPack_ = false;
    return true;
}

bool ProceduralMusicPlayer::OpenMemory(AudioMixer* mixer, const uint8_t* packBytes, size_t packSize, uint32_t seed)
{
    Close();
    if (!mixer || !packBytes || packSize < 64u)
        return false;

    ProceduralPackHeader parsedHeader;
    std::vector<ProceduralClip> parsedClips;
    if (!ParseProceduralPackDirectory(packBytes, packSize, static_cast<uint64_t>(packSize), &parsedHeader, &parsedClips))
        return false;

    std::unique_ptr<Impl> next(new Impl());
    if (!next->reader.OpenMemory(packBytes, packSize))
        return false;
    next->header = parsedHeader;
    next->clips = static_cast<std::vector<ProceduralClip>&&>(parsedClips);

    impl_ = static_cast<std::unique_ptr<Impl>&&>(next);
    if (!impl_->Start(mixer, seed))
    {
        Close();
        return false;
    }
    missingPack_ = false;
    return true;
}

void ProceduralMusicPlayer::Close()
{
    if (!impl_)
        return;

    // Out of the mixer first: the thread may take its time to end while the game loads, and the ring would run dry
    underruns_ = Underruns();
    Impl& s = *impl_;
    if (s.mixer && s.mixer->AttachedMusic() == &s.ring)
        s.mixer->AttachMusic(s.previousRing);
#ifdef __vita__
    __atomic_store_n(&s.quit, 1u, __ATOMIC_RELEASE);
    if (s.thread >= 0)
    {
        sceKernelWaitThreadEnd(s.thread, nullptr, nullptr);
        sceKernelDeleteThread(s.thread);
        s.thread = -1;
    }
    if (s.mutexCreated)
    {
        sceKernelDeleteLwMutex(&s.mutex);
        s.mutexCreated = false;
    }
#endif
    s.reader.Close();
    impl_.reset();
}

bool ProceduralMusicPlayer::SetActive(bool wantActive, AudioMixer* mixer, const char* packPath, uint32_t seed, const char* otherPath)
{
    if (!wantActive)
    {
        Close();
        missingPack_ = false;
        return false;
    }
    if (impl_)
        return true;
    if (missingPack_)
        return false;
    if (!Open(mixer, packPath, seed) && !(otherPath && Open(mixer, otherPath, seed)))
    {
        missingPack_ = true;
        return false;
    }
    return true;
}

void ProceduralMusicPlayer::SetTelemetry(const ProceduralMusicTelemetry& telemetry)
{
    if (!impl_)
        return;
    impl_->Lock();
    impl_->telemetry = telemetry;
    impl_->Unlock();
}

void ProceduralMusicPlayer::SetMuted(bool muted)
{
    if (!impl_)
        return;
    impl_->Lock();
    impl_->muted = muted;
    impl_->Unlock();
}

void ProceduralMusicPlayer::Pump(uint32_t maxFrames)
{
#ifndef __vita__
    if (!impl_)
        return;
    uint32_t generated = 0u;
    while (impl_->StepBlock())
    {
        generated += Impl::kBlockFrames;
        if (maxFrames > 0u && generated >= maxFrames)
            break;
    }
#else
    (void)maxFrames;
#endif
}

size_t ProceduralMusicPlayer::HeapBytesUsed() const
{
    if (!impl_)
        return 0u;
    const Impl& s = *impl_;
    return sizeof(Impl) + s.clips.capacity() * sizeof(ProceduralClip);
}

uint32_t ProceduralMusicPlayer::Underruns() const
{
    if (!impl_ || !impl_->mixer || impl_->mixer->AttachedMusic() != &impl_->ring)
        return underruns_;
    const uint32_t all = impl_->mixer->GetTelemetry().musicUnderruns;
    return underruns_ + (all > impl_->underrunsBefore ? all - impl_->underrunsBefore : 0u); // The mixer's may be set to 0
}

ProceduralMusicStats ProceduralMusicPlayer::GetStats() const
{
    if (!impl_)
        return ProceduralMusicStats();
    impl_->Lock();
    const ProceduralMusicStats copy = impl_->stats;
    impl_->Unlock();
    return copy;
}

} // namespace fuelgx
