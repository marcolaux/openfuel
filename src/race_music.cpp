// fuelgx/race_music.cpp
#include "fuelgx/race_music.h"

#include "music_loudness.h"
#include "procedural_mix.h"

#include <math.h>
#include <new>
#include <string.h>

#ifdef __vita__
#include "fuelgx/card_priority.h"
#include "fuelgx/io_probe.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/perf_probe.h"
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <stdio.h>
#endif

namespace fuelgx
{

namespace
{

constexpr uint32_t kStereoBlock = kXboxAdpcmMonoBlockBytes * 2u;

uint16_t Le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t Le32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint32_t Crc32(const uint8_t* data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0u; i < size; ++i)
    {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

class PackFile
{
public:
    PackFile() = default;
    ~PackFile() { Close(); }
    PackFile(const PackFile&) = delete;
    PackFile& operator=(const PackFile&) = delete;

    bool Open(const char* path)
    {
        Close();
#ifdef __vita__
        fd_ = sceIoOpen(path, SCE_O_RDONLY, 0);
        const SceOff end = fd_ >= 0 ? sceIoLseek(fd_, 0, SCE_SEEK_END) : 0;
#else
        fp_ = fopen(path, "rb");
        const long end = fp_ && fseek(fp_, 0, SEEK_END) == 0 ? ftell(fp_) : 0;
#endif
        size_ = end > 0 ? static_cast<uint64_t>(end) : 0u;
        return size_ != 0u;
    }
    void Open(const uint8_t* bytes, size_t size) { mem_ = bytes, size_ = size; }
    void Close()
    {
#ifdef __vita__
        if (fd_ >= 0)
            sceIoClose(fd_);
        fd_ = -1;
#else
        if (fp_)
            fclose(fp_);
        fp_ = nullptr;
#endif
        mem_ = nullptr;
        size_ = 0u;
    }
    uint64_t Size() const { return size_; }

    bool Read(uint64_t offset, uint8_t* to, uint32_t bytes)
    {
        if (offset > size_ || bytes > size_ - offset)
            return false;
        if (mem_)
        {
            memcpy(to, mem_ + offset, bytes);
            return true;
        }
#ifdef __vita__
        for (uint32_t done = 0u; done < bytes;)
        {
            const card_priority::Hold hold;
            const int got = ioprobe::Timed(ioprobe::kMusic, ioprobe::kRead, "race music pack", [&] {
                return sceIoPread(fd_, to + done, bytes - done, static_cast<SceOff>(offset + done));
            });
            if (got <= 0)
                return false;
            done += static_cast<uint32_t>(got);
        }
        return true;
#else
        return fp_ && fseek(fp_, static_cast<long>(offset), SEEK_SET) == 0 && fread(to, 1u, bytes, fp_) == bytes;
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

uint32_t Micros()
{
#ifdef __vita__
    return static_cast<uint32_t>(sceKernelGetProcessTimeWide());
#else
    return 0u;
#endif
}

float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

} // namespace

// ---- The file --------------------------------------------------------------------------------------------------------------

bool ParseRacePack(const uint8_t* b, size_t byteCount, uint64_t total, RacePackHeader* out)
{
    if (!b || !out || byteCount < kRacePackHeaderBytes || Le32(b) != kRacePackMagic || Le16(b + 4) != kRacePackVersion ||
        Le16(b + 6) != kRacePackHeaderBytes || Crc32(b, kRacePackHeaderBytes - 4u) != Le32(b + kRacePackHeaderBytes - 4u))
        return false;
    RacePackHeader h;
    h.sampleRate = Le32(b + 8);
    h.totalFileBytes = Le32(b + 12);
    h.clipCount = Le32(b + 16);
    h.clipOffset = Le32(b + 20);
    h.eveningCount = Le32(b + 24);
    h.eveningOffset = Le32(b + 28);
    h.barFramesQ8 = Le32(b + 32);
    h.chords = Le16(b + 36);
    h.home = Le16(b + 38);
    h.sky = Le16(b + 40);
    h.start = Le16(b + 42);
    h.roll[0] = Le16(b + 44);
    h.roll[1] = Le16(b + 46);
    h.pickup = Le16(b + 48);
    h.crash = Le16(b + 50);
    h.hit = Le16(b + 52);
    h.fall = Le16(b + 54);
    h.crashGain[0] = static_cast<float>(Le16(b + 56)) / 4096.0f;
    h.crashGain[1] = static_cast<float>(Le16(b + 58)) / 4096.0f;
    h.duck = static_cast<float>(Le16(b + 60)) / 4096.0f;
    h.dip = static_cast<float>(Le16(b + 62)) / 4096.0f;
    // 60 to 240 beats a minute at this rate; more evenings than a number of 16 bits can hold make no sense
    if (h.sampleRate != 32000u || h.totalFileBytes != total || h.clipCount == 0u || h.clipCount > kRaceMaxClips || h.eveningCount == 0u ||
        h.eveningCount > 0xFFF0u || h.barFramesQ8 < 32000u * 256u || h.barFramesQ8 > 128000u * 256u || h.chords == 0u ||
        h.chords > kRaceMaxChords || h.home >= h.chords || h.duck > 1.0f || h.dip > 1.0f)
        return false;
    const uint64_t tableEnd = static_cast<uint64_t>(h.clipOffset) + h.clipCount * kRaceClipBytes + 4u;
    const uint64_t eveningsEnd = static_cast<uint64_t>(h.eveningOffset) + static_cast<uint64_t>(h.eveningCount) * kRaceEveningBytes;
    if (h.clipOffset < kRacePackHeaderBytes || h.eveningOffset < tableEnd || eveningsEnd > total)
        return false;
    const uint32_t single[] = {h.start, h.roll[0], h.roll[1], h.pickup, h.crash, h.hit, h.fall, h.sky + h.chords * 4u - 1u};
    for (const uint32_t c : single)
    {
        if (c >= h.clipCount)
            return false;
    }
    *out = h;
    return true;
}

bool ParseRaceClips(const uint8_t* b, size_t byteCount, const RacePackHeader& h, RaceClip* clips)
{
    const uint32_t bytes = h.clipCount * kRaceClipBytes;
    if (!b || !clips || h.clipCount > kRaceMaxClips || byteCount < bytes + 4u || Crc32(b, bytes) != Le32(b + bytes))
        return false;
    const uint64_t from = static_cast<uint64_t>(h.eveningOffset) + static_cast<uint64_t>(h.eveningCount) * kRaceEveningBytes;
    for (uint32_t i = 0u; i < h.clipCount; ++i, b += kRaceClipBytes)
    {
        RaceClip& c = clips[i];
        c.offset = Le32(b);
        c.blocks = Le32(b + 4);
        c.beats = Le32(b + 8);
        c.firstBeat = Le16(b + 12);
        c.swung = Le16(b + 14);
        // Up to half a minute, and the beat not later than a tenth of a second
        if (c.blocks == 0u || c.blocks > 15000u || c.firstBeat > 3200u || c.swung > 1u || c.offset < from ||
            static_cast<uint64_t>(c.offset) + static_cast<uint64_t>(c.blocks) * kStereoBlock > h.totalFileBytes)
            return false;
    }
    return true;
}

bool ParseRaceEvening(const uint8_t* b, size_t byteCount, const RacePackHeader& h, RaceSlot (*forms)[kRaceSlots])
{
    if (!b || !forms || byteCount < kRaceEveningBytes || Crc32(b, kRaceEveningBytes - 8u) != Le32(b + kRaceEveningBytes - 8u))
        return false;
    const auto clip = [&](const uint8_t* p, bool* good) {
        const uint16_t c = Le16(p);
        *good = *good && (c == kRaceNoClip || c < h.clipCount);
        return c;
    };
    bool good = true;
    for (uint32_t f = 0u; f < kRaceForms; ++f)
    {
        for (uint32_t i = 0u; i < kRaceSlots; ++i)
        {
            RaceSlot& s = forms[f][i];
            s.chord = b[0];
            good = good && s.chord < h.chords;
            s.bass = clip(b + 4, &good);
            b += 8;
            for (RacePart& part : s.level)
            {
                part.guitars = clip(b, &good);
                part.rhythm = clip(b + 2, &good);
                b += 4;
                for (RacePart::Line& line : part.lines)
                {
                    line.clip = clip(b, &good);
                    line.down = b[2];
                    b += 4;
                }
            }
        }
    }
    return good;
}

// ---- The player ------------------------------------------------------------------------------------------------------------

struct RaceMusicPlayer::Impl
{
    using Frame = int64_t; // Of the music, counted from when it was opened
    static constexpr uint32_t kBlock = 512u;               // 16 ms
    static constexpr uint32_t kPieceBlocks = 896u;         // Of ADPCM: 63 KiB, 1.8 s
    static constexpr uint32_t kPieceBytes = kPieceBlocks * kStereoBlock;
    static constexpr uint32_t kPieceFrames = kPieceBlocks * kXboxAdpcmSamplesPerBlock;
    static constexpr uint32_t kPieces = 40u;               // 2.5 MiB
    static constexpr uint32_t kVoices = 24u;
    static constexpr uint32_t kWishes = 128u;
    static constexpr Frame kAhead = 4096 - MusicLoudness::kDelay; // A half bar is planned so long before it begins
    static constexpr Frame kLead = 80000;                  // 2.5 s: what will be heard so soon is read
    static constexpr Frame kSure = 32000;                  // So much of a part has to be there before it begins
    static constexpr Frame kNever = INT64_MAX / 4;
    static constexpr float kMakeup = 2.75f;                // 8.8 dB: about -10 LUFS, the game's own race tracks have -8.7
    static constexpr uint32_t kReserve = MusicRing::kFrames / 2u;

    enum Kind : uint8_t { Guitars, Rhythm, Tune, Roll, Sky, Once };

    struct Voice
    {
        bool on = false, waiting = false;
        Kind kind = Once;
        uint16_t clip = 0u;
        float gain = 1.0f;
        Frame beat = 0;                 // When beat one of the recording is heard
        Frame zero = 0;                 // and its first frame
        Frame in = 0, inFor = 0;        // Begins, is fully there
        Frame out = kNever, outFor = 1; // Begins to leave, takes so long
        uint32_t block = ~0u;
        int16_t pcm[kXboxAdpcmSamplesPerBlock * 2u] = {};
    };

    struct Piece
    {
        enum State : uint8_t { Free, Asked, Ready };
        State state = Free;
        uint16_t clip = kRaceNoClip, index = 0u;
        Frame due = kNever;
        bool counted = false; // Its lead goes into the statistics
        bool wished = false;
    };
    struct Wish
    {
        uint16_t clip, index;
        Frame due, order; // When it is needed; what the queue goes by
        bool counted;
    };

    struct Evening
    {
        uint16_t number = 0u;
        bool there = false;
        RaceSlot forms[kRaceForms][kRaceSlots];
    };

    AudioMixer* mixer = nullptr;
    MusicRing* previousRing = nullptr;
    PackFile file;
    RacePackHeader head;
    uint32_t (*slowCard)(uint32_t) = nullptr;

    // From the game
    std::atomic<uint32_t> phase{0u}, hits{0u};
    std::atomic<float> countdown{0.0f}, heat{0.0f};
    std::atomic<bool> down{false}, lastPart{false}, muted{false};

    // Time
    Frame now = 0;                // Frames made so far
    Frame go = kNever;            // "GO!"
    int64_t half = 0;             // The next half bar to be planned, counted from there
    Frame airNext = 1024;         // While there is no beat: the next chord

    // Where the evening is
    uint32_t at = 0u, form = 0u, slot = 0u;
    int32_t pos = -1;             // Half bar of the slot that sounds; -1 = none
    uint32_t level = 0u;          // That sounds, 0 to 3
    bool led = false;             // The drummer leads into level 3
    bool silent = false;          // From a crash to the bar line after the car is back
    bool finished = false, went = false, rolled = false;
    uint32_t rollLeft = 0u;
    uint32_t hitsSeen = 0u;
    uint32_t rng = 1u;

    float master = 0.0f, gate = 1.0f, muffled = 0.0f, soft = 0.0f;
    Frame endGate = kNever;       // The finish
    Frame hitNext = 0;
    float lp[2][2][2] = {};

    // One request at a time goes to the thread that reads: 0 = none, 1 = asked, 2 = done, 3 = failed. Without a lock, because
    // that thread is the last to get the processor, and nobody may wait for it.
    std::atomic<uint32_t> request{0u};
    uint64_t askOffset = 0u;
    uint32_t askBytes = 0u;
    uint8_t* askTo = nullptr;
    int32_t askPiece = -1;        // -1: an evening
    Frame askReady = 0;           // For tests
    Frame notBefore = 0;          // After a read that failed
    Frame lookAgain = 0;          // At the wishes, when no read is under way
    uint32_t readMicros = 0u;

    RaceMusicStats stats;
    std::atomic<uint32_t> statsTurn{0u}; // Odd while they are written
    RaceMusicStats shown;
    bool wasFull = false;

    float song[kBlock * 2u], near[kBlock * 2u], bed[kBlock * 2u], rest[kBlock * 2u], still[kBlock * 2u], send[kBlock];
    int16_t output[kBlock * 2u];
    MusicLoudness loudness;
    Voice voices[kVoices];
    Piece pieces[kPieces];
    Evening evenings[2];
    RaceClip clips[kRaceMaxClips];
    MusicRing ring;
    uint8_t eveningBytes[kRaceEveningBytes];
    uint8_t data[kPieces][kPieceBytes];

#ifdef __vita__
    SceUID mixThread = -1, readThread = -1;
    std::atomic<uint32_t> quit{0u};
#endif

    uint32_t Random()
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    }
    Frame HalfBar(int64_t n) const // Of the grid that has "GO!" at 0
    {
        return go + (n * static_cast<int64_t>(head.barFramesQ8) + (n >= 0 ? 256 : -256)) / 512;
    }
    Frame Bars(uint32_t n) const { return static_cast<Frame>(n) * head.barFramesQ8 / 256; }
    Frame Length(uint16_t clip) const { return static_cast<Frame>(clips[clip].blocks) * kXboxAdpcmSamplesPerBlock; }

    // ---- What has to be in memory --------------------------------------------------------------------------------------

    Wish wishes[kWishes];
    uint32_t wishCount = 0u;

    int32_t Find(uint16_t clip, uint32_t index) const
    {
        for (uint32_t i = 0u; i < kPieces; ++i)
        {
            if (pieces[i].state != Piece::Free && pieces[i].clip == clip && pieces[i].index == index)
                return static_cast<int32_t>(i);
        }
        return -1;
    }

    // Frames `from` to `to` of a clip, the first of them heard at `due`. `later`: how far back it stands in the queue.
    void Need(uint16_t clip, Frame from, Frame to, Frame due, Frame later = 0)
    {
        if (clip == kRaceNoClip)
            return;
        const Frame length = Length(clip);
        from = from < 0 ? 0 : from;
        to = to > length ? length : to;
        for (Frame i = from / kPieceFrames; from < to && i <= (to - 1) / kPieceFrames; ++i)
        {
            const Frame first = i * kPieceFrames;
            const Frame when = due + (first > from ? first - from : 0);
            uint32_t w = 0u;
            while (w < wishCount && (wishes[w].clip != clip || wishes[w].index != i))
                ++w;
            if (w == kWishes)
                return;
            if (w == wishCount)
                wishes[wishCount++] = {clip, static_cast<uint16_t>(i), when, when + later, later == 0};
            wishes[w].due = when < wishes[w].due ? when : wishes[w].due;
            wishes[w].order = when + later < wishes[w].order ? when + later : wishes[w].order;
            wishes[w].counted = wishes[w].counted || later == 0;
        }
    }

    bool There(uint16_t clip, Frame from, Frame to) const
    {
        if (clip == kRaceNoClip)
            return true;
        const Frame length = Length(clip);
        from = from < 0 ? 0 : from;
        to = to > length ? length : to;
        for (Frame i = from / kPieceFrames; from < to && i <= (to - 1) / kPieceFrames; ++i)
        {
            const int32_t p = Find(clip, static_cast<uint32_t>(i));
            if (p < 0 || pieces[p].state != Piece::Ready)
                return false;
        }
        return true;
    }

    void NeedPart(const RaceSlot& s, uint32_t wanted, Frame from, Frame to, Frame due, Frame later)
    {
        const RacePart& part = s.level[wanted - 1u];
        Need(static_cast<uint16_t>(head.sky + s.chord * 4u + wanted), from, to, due, later);
        Need(part.guitars, from, to, due, later);
        Need(part.rhythm, from, to, due, later);
        for (const RacePart::Line& line : part.lines)
            Need(line.clip, from, to, due, later);
    }
    bool PartThere(const RaceSlot& s, uint32_t wanted, Frame from, Frame to, bool leads) const
    {
        const RacePart& part = s.level[wanted - 1u];
        bool there = There(static_cast<uint16_t>(head.sky + s.chord * 4u + wanted), from, to) && There(part.guitars, from, to) &&
                     (leads ? There(s.bass, from, to) && There(head.pickup, 0, Length(head.pickup)) : There(part.rhythm, from, to));
        for (const RacePart::Line& line : part.lines)
            there = there && There(line.clip, from, to);
        return there;
    }

    struct Place
    {
        uint32_t at, form, slot;
    };
    Place Next(Place p) const
    {
        if (++p.slot < kRaceSlots)
            return p;
        return NextForm(p);
    }
    Place NextForm(Place p) const // The middle ones, and then those of another evening
    {
        p.slot = 0u;
        if (++p.form >= kRaceForms - 1u)
        {
            p.form = 1u;
            p.at = evenings[p.at ^ 1u].there ? p.at ^ 1u : p.at;
        }
        return p;
    }
    const RaceSlot& At(const Place& p) const { return evenings[p.at].forms[p.form][p.slot]; }

    void GatherWishes()
    {
        wishCount = 0u;
        for (const Voice& v : voices)
        {
            if (!v.on)
                continue;
            const Frame from = now > v.in ? now : v.in;
            const Frame end = v.out < kNever ? v.out + v.outFor : kNever;
            const Frame to = from + kLead < end ? from + kLead : end;
            Need(v.clip, from - v.zero, to - v.zero, from);
        }
        if (finished)
            return;
        // At hand at any moment
        const Frame soon = now + kSure;
        Need(head.crash, 0, kNever, soon, kSure);
        Need(head.hit, 0, 2 * kSure, soon, kSure);
        Need(head.fall, 0, 2 * kSure, soon, kSure);
        Need(head.pickup, 0, kNever, soon, kSure);
        Need(static_cast<uint16_t>(head.sky + head.home * 4u), 0, kSure, soon, kSure); // The air after a crash
        const Place here = {at, form, slot};
        const uint32_t first = clips[head.sky].firstBeat;
        if (!went)
        {
            const Frame begin = go < kNever ? go : now + 3 * kSure;
            if (go >= kNever)
                Need(head.start, 0, kNever, soon);
            Need(head.hit, 0, 2 * kSure, begin);
            NeedPart(At(here), 2u, 0, 2 * kSure, begin, 0);
            return;
        }
        if (lastPart.load(std::memory_order_relaxed) && !rolled)
        {
            Need(head.roll[0], 0, kNever, soon);
            Need(head.roll[1], 0, kNever, soon);
        }
        if (rollLeft > 0u || (lastPart.load(std::memory_order_relaxed) && !rolled))
        {
            const Place last = {at, kRaceForms - 1u, 0u};
            for (const Place& p : {here, Next(here)}) // Held under the roll
                Need(static_cast<uint16_t>(head.sky + At(p).chord * 4u + 2u), 0, kSure, soon, kSure);
            NeedPart(At(last), 2u, 0, 2 * kSure, HalfBar(half + (rollLeft > 0u ? rollLeft - 1u : 2)), 0);
            NeedPart(At(last), 3u, 0, kSure, HalfBar(half + (rollLeft > 0u ? rollLeft - 1u : 2)), kSure);
            Need(At(last).bass, 0, kSure, HalfBar(half + (rollLeft > 0u ? rollLeft - 1u : 2)), 0); // At the peak the drummer leads in
            if (rollLeft > 0u)
                return;
        }
        if (silent)
        {
            const Place next = NextForm(here);
            NeedPart(At(next), 1u, 0, 2 * kSure, soon, 0);
            NeedPart(At(next), 2u, 0, kSure, soon + kSure, kSure);
            Need(At(next).bass, 0, kSure, soon + kSure, kSure);
            return;
        }
        if (pos < 0)
            return;
        // The next slot, and what a change of level would need: at the next half bar, and at the beginning of the next slot
        const uint32_t now_ = level < 1u ? 1u : level;
        const uint32_t lower = now_ > 1u ? now_ - 1u : 0u, upper = now_ < 3u ? now_ + 1u : 0u;
        const Frame nextSlot = HalfBar(half + 3 - pos), begin = nextSlot - first;
        if (begin < now + kLead)
        {
            const RaceSlot& next = At(Next(here));
            const uint32_t likely = led ? 3u : now_;
            NeedPart(next, likely, 0, kLead - (begin - now), begin, 0);
            for (const uint32_t other : {lower, upper})
            {
                if (other != 0u && other != likely)
                    NeedPart(next, other, 0, kSure, begin, kSure);
            }
            if (now_ == 2u && !led)
                Need(next.bass, 0, kSure, begin, kSure);
        }
        if (pos < 3)
        {
            const Frame change = HalfBar(half);
            const Frame from = change - HalfBar(half - 1 - pos) + first; // Position in the recordings
            const RaceSlot& s = At(here);
            for (const uint32_t other : {lower, upper})
            {
                if (other != 0u)
                    NeedPart(s, other, from, from + kSure, change, kSure);
            }
            if (led) // Should the heat fall while the drummer leads
                Need(s.level[1].rhythm, from, from + kSure, change, 0);
            if (now_ != 3u)
                Need(s.bass, from, from + kSure, change, kSure);
        }
    }

    // Finds a place for the most urgent wishes and hands the first of them to the thread that reads.
    void Service()
    {
        const uint32_t r = request.load(std::memory_order_acquire);
        if (r == 1u)
        {
#ifndef __vita__
            if (now < askReady)
                return;
            DoRead();
            Service();
#endif
            return;
        }
        if (r != 0u)
        {
            const bool good = r == 2u;
            stats.failedReads += good ? 0u : 1u;
            ++stats.reads;
            stats.readKiB += askBytes / 1024u;
            stats.readMicrosMax = readMicros > stats.readMicrosMax ? readMicros : stats.readMicrosMax;
            notBefore = good ? 0 : now + kSure / 2;
            if (askPiece >= 0)
            {
                Piece& p = pieces[askPiece];
                p.state = good ? Piece::Ready : Piece::Free;
                if (good && p.counted && now > 2 * kSure)
                {
                    const int32_t lead = static_cast<int32_t>(Clamp(static_cast<float>(p.due - now), -3.2e6f, 3.2e6f)) / 32;
                    stats.leadMillisLeast = lead < stats.leadMillisLeast ? lead : stats.leadMillisLeast;
                }
            }
            else
            {
                Evening& e = evenings[at ^ 1u];
                e.there = good && ParseRaceEvening(eveningBytes, sizeof(eveningBytes), head, e.forms);
                notBefore = e.there ? notBefore : now + 10 * kSure;
            }
            request.store(0u, std::memory_order_relaxed);
        }
        else if (now < lookAgain) // Nothing was missing a moment ago
            return;
        lookAgain = now + 4 * kBlock;

        GatherWishes();
        for (Piece& p : pieces)
            p.wished = false;
        // By insertion: there are a few dozen, and they are nearly in order
        for (uint32_t i = 1u; i < wishCount; ++i)
        {
            const Wish w = wishes[i];
            uint32_t k = i;
            for (; k > 0u && wishes[k - 1u].order > w.order; --k)
                wishes[k] = wishes[k - 1u];
            wishes[k] = w;
        }
        uint32_t held = 0u;
        const Wish* first = nullptr;
        for (uint32_t i = 0u; i < wishCount && held < kPieces; ++i)
        {
            const Wish& w = wishes[i];
            const int32_t p = Find(w.clip, w.index);
            ++held;
            if (p >= 0)
            {
                pieces[p].wished = true;
                pieces[p].due = w.due;
                pieces[p].counted = pieces[p].counted || w.counted;
            }
            else if (!first)
                first = &w;
        }
        stats.piecesMost = held > stats.piecesMost ? held : stats.piecesMost;
        if (now < notBefore)
            return;
        // An evening is small and in no hurry
        const bool another = went && !evenings[at ^ 1u].there;
        if (first && !(another && first->due > now + 2 * kSure))
        {
            int32_t best = -1;
            for (uint32_t i = 0u; i < kPieces; ++i)
            {
                if (pieces[i].wished)
                    continue;
                if (best < 0 || pieces[i].state == Piece::Free || pieces[i].due < pieces[best].due)
                    best = static_cast<int32_t>(i);
                if (pieces[i].state == Piece::Free)
                    break;
            }
            if (best < 0)
                return;
            Piece& p = pieces[best];
            p.state = Piece::Asked;
            p.clip = first->clip;
            p.index = first->index;
            p.due = first->due;
            p.counted = first->counted;
            const uint32_t from = first->index * kPieceBlocks, left = clips[first->clip].blocks - from;
            Ask(clips[first->clip].offset + static_cast<uint64_t>(from) * kStereoBlock, data[best], (left < kPieceBlocks ? left : kPieceBlocks) * kStereoBlock, best);
        }
        else if (another)
        {
            Evening& e = evenings[at ^ 1u];
            e.number = static_cast<uint16_t>(Random() % head.eveningCount);
            if (e.number == evenings[at].number)
                e.number = static_cast<uint16_t>((e.number + 1u) % head.eveningCount);
            Ask(head.eveningOffset + static_cast<uint64_t>(e.number) * kRaceEveningBytes, eveningBytes, kRaceEveningBytes, -1);
        }
    }

    void Ask(uint64_t offset, uint8_t* to, uint32_t bytes, int32_t piece)
    {
        askOffset = offset;
        askTo = to;
        askBytes = bytes;
        askPiece = piece;
        askReady = now + (slowCard ? static_cast<Frame>(slowCard(stats.reads)) : 0);
        request.store(1u, std::memory_order_release);
    }

    void DoRead()
    {
        const uint32_t since = Micros();
        const bool good = file.Read(askOffset, askTo, askBytes);
        readMicros = Micros() - since;
        request.store(good ? 2u : 3u, std::memory_order_release);
    }

    // ---- What sounds ---------------------------------------------------------------------------------------------------

    Voice* Start(Kind kind, uint32_t clip, Frame beat, float gain, Frame from, Frame inFor)
    {
        if (clip >= head.clipCount)
            return nullptr;
        Voice* v = nullptr;
        for (Voice& o : voices)
        {
            if (!o.on)
            {
                v = &o;
                break;
            }
            if (!v || o.out < v->out) // None is free: the one that has been leaving for the longest
                v = &o;
        }
        v->on = true;
        v->kind = kind;
        v->clip = static_cast<uint16_t>(clip);
        v->gain = gain;
        v->beat = beat;
        v->zero = beat - clips[clip].firstBeat;
        v->in = from > v->zero ? from : v->zero;
        v->inFor = inFor;
        if (v->in < now) // The count came too late for its beginning
            v->in = now, v->inFor = inFor > Seconds(0.004f) ? inFor : Seconds(0.004f);
        v->out = kNever;
        v->outFor = 1;
        v->block = ~0u;
        v->waiting = false;
        return v;
    }

    void Cut(uint32_t kinds, Frame from, Frame takes)
    {
        for (Voice& v : voices)
        {
            if (v.on && ((kinds >> v.kind) & 1u) != 0u && v.zero < from && (v.out >= kNever || v.out > from))
                v.out = from, v.outFor = takes;
        }
    }
    static constexpr uint32_t Bit(Kind k) { return 1u << k; }

    void StartSky(uint32_t chord, uint32_t skyLevel, Frame beat, Frame from, Frame inFor)
    {
        Voice* v = Start(Sky, head.sky + chord * 4u + skyLevel, beat, 1.0f, from, inFor);
        if (v)
            v->out = beat + Bars(2u), v->outFor = Seconds(0.8f);
    }
    static Frame Seconds(float s) { return static_cast<Frame>(s * 32000.0f); }

    // A slot at a level, from its beginning or from half bar `from` on
    void StartPart(const RaceSlot& s, uint32_t wanted, bool leads, Frame beat, Frame from)
    {
        const RacePart& part = s.level[wanted - 1u];
        const Frame in = Seconds(0.004f);
        Start(Guitars, part.guitars, beat, 1.0f, from, in);
        Start(Rhythm, leads ? s.bass : part.rhythm, beat, 1.0f, from, in);
        if (leads)
            Start(Rhythm, head.pickup, HalfBar(half), 1.0f, 0, in);
        for (const RacePart::Line& line : part.lines)
            Start(Tune, line.clip, beat, powf(10.0f, -0.005f * static_cast<float>(line.down)), from, in);
    }

    uint32_t Wanted(float h, uint32_t from) const // With a gap between up and down
    {
        static constexpr float kUp[3] = {0.6f, 1.6f, 2.55f}, kDown[3] = {0.35f, 1.35f, 2.2f};
        for (uint32_t n = 1u; n <= 3u; ++n)
        {
            if (h >= kUp[n - 1u] && from < n)
                from = n;
            else if (h < kDown[n - 1u] && from >= n)
                from = n - 1u;
        }
        return from < 1u ? 1u : from;
    }

    void Take(const Place& p)
    {
        if (p.at != at)
        {
            // Its place is for the next one; but the last lap brings back the tune of the start, however long the race
            memcpy(evenings[p.at].forms[kRaceForms - 1u], evenings[at].forms[kRaceForms - 1u], sizeof(evenings[at].forms[0]));
            evenings[at].there = false;
        }
        at = p.at;
        form = p.form;
        slot = p.slot;
    }

    void PlanHalfBar()
    {
        const Frame t = HalfBar(half);
        const bool barLine = (half & 1) == 0;
        float h = heat.load(std::memory_order_relaxed);
        if (barLine)
        {
            for (Voice& v : voices) // What had to pause comes back
            {
                if (v.on && v.waiting && t < v.out && There(v.clip, t - v.zero, t - v.zero + kSure))
                    v.waiting = false, v.in = t > v.zero ? t : v.zero, v.inFor = Seconds(0.05f);
            }
        }
        if (half < 0)
        {
            if (half % 4 == 0)
                StartSky(head.home, 0u, t, 0, Seconds(0.004f));
            return;
        }
        bool fresh = false;
        if (silent)
        {
            if (!barLine || down.load(std::memory_order_relaxed))
            {
                pos = (pos + 1) & 3;
                if (pos == 0)
                    StartSky(head.home, 0u, t, 0, Seconds(0.004f));
                return;
            }
            silent = false;
            fresh = true;
            Take(NextForm({at, form, slot}));
        }
        else if (rollLeft > 0u)
        {
            if (--rollLeft > 0u)
            {
                pos = (pos + 1) & 3;
                if (pos == 0)
                    StartSky(At({at, form, slot}).chord, 2u, t, 0, Seconds(0.004f));
                return;
            }
            fresh = true;
            Take({at, kRaceForms - 1u, 0u});
        }
        else if (!went)
        {
            went = true;
            fresh = true;
            h = h > 2.15f ? h : 2.15f; // The heat rises from "GO!" on, but this was planned before it
            Start(Once, head.hit, t, 1.0f, 0, 1);
        }
        else if (lastPart.load(std::memory_order_relaxed) && !rolled && There(head.roll[barLine ? 0 : 1], 0, 2 * kSure) &&
                 PartThere(At({at, kRaceForms - 1u, 0u}), 2u, 0, kSure, false))
        {
            rolled = true;
            rollLeft = barLine ? 2u : 3u;
            Cut(Bit(Guitars) | Bit(Rhythm), t, Seconds(0.06f));
            Cut(Bit(Tune), t, Seconds(0.35f));
            Start(Roll, head.roll[rollLeft - 2u], t, 1.0f, 0, 1);
            pos = (pos + 1) & 3;
            if (pos == 0)
                StartSky(At(Next({at, form, slot})).chord, 2u, t, 0, Seconds(0.004f));
            return;
        }

        if (fresh)
        {
            pos = 0;
            led = false;
            level = 0u;
            Cut(Bit(Sky), t, Seconds(0.8f));
        }
        else if (++pos == 4)
        {
            pos = 0;
            Take(Next({at, form, slot}));
        }
        const RaceSlot& s = At({at, form, slot});
        const Frame beat = HalfBar(half - pos), offset = t - beat + clips[head.sky].firstBeat;
        uint32_t next = Wanted(h, level);
        if (!fresh && level != 0u) // One step at a time: only the neighbours are at hand
            next = next > level + 1u ? level + 1u : (next + 1u < level ? level - 1u : next);
        bool leads = false;
        if (next == 3u && level != 3u && !led)
            next = 2u, leads = true;
        if (pos > 0 && next == level && !leads && !led)
            return;
        if (pos > 0 && !PartThere(s, next, offset, offset + kSure / 2, leads))
        {
            ++stats.delays; // Another half bar as it was. After the drummer's lead that is level 2 with its own drums
            leads = false;
            if (!led)
                return;
            next = 2u;
        }
        const uint32_t before = level;
        const bool same = pos > 0 && next == before; // Only the drums change
        if (pos == 0)
        {
            StartPart(s, next, leads, beat, 0);
            StartSky(s.chord, next, beat, 0, Seconds(0.004f));
        }
        else
        {
            const Frame in = Seconds(0.004f);
            Cut(Bit(Rhythm), t, Seconds(0.06f));
            if (same)
            {
                Start(Rhythm, leads ? s.bass : s.level[next - 1u].rhythm, beat, 1.0f, t, in);
                if (leads)
                    Start(Rhythm, head.pickup, t, 1.0f, 0, in);
            }
            else
            {
                Cut(Bit(Guitars), t, Seconds(0.06f));
                Cut(Bit(Tune), t, Seconds(0.35f));
                Cut(Bit(Sky), t, Seconds(next > before ? 0.8f : 1.6f));
                StartPart(s, next, leads, beat, t);
                StartSky(s.chord, next, beat, t, Seconds(next > before ? 0.8f : 1.6f));
            }
        }
        // A cymbal where a new form begins, where the level changes within a line, and over the gap where the band draws back
        const bool within = pos > 0 && next != before, back = next < before && slot % 4u != 0u;
        if (fresh ? next > 1u : within || back)
            Start(Once, head.crash, t, head.crashGain[fresh ? 1 : 0], 0, 1);
        level = next;
        led = leads;
    }

    // What does not wait for a half bar
    void Watch(uint32_t filled)
    {
        const uint32_t p = phase.load(std::memory_order_relaxed);
        if (!went && !finished)
        {
            if (p == RaceMusicState::Countdown)
            {
                // What is made now is heard when the ring has been played, and what is still in `loudness`
                const Frame wanted = now - static_cast<Frame>(filled + MusicLoudness::kDelay) + Seconds(Clamp(countdown.load(std::memory_order_relaxed), 0.0f, 60.0f));
                const Frame off = go < kNever ? wanted - go : kNever;
                if (off > Seconds(0.25f) || off < -Seconds(0.25f)) // The first time, or the count stood still
                {
                    Cut(~0u, now, Seconds(0.3f));
                    go = wanted;
                    half = 0;
                    while (half > -400 && HalfBar(half - 1) > now + kAhead)
                        --half;
                    Start(Roll, head.start, go - Bars(2u), 1.0f, now, Seconds(0.05f));
                    int64_t chord = half - 1; // The one that sounds already
                    while (chord % 4 != 0)
                        --chord;
                    StartSky(head.home, 0u, HalfBar(chord), now, Seconds(0.3f));
                }
            }
            else if (p == RaceMusicState::Racing && go >= kNever && PartThere(At({at, form, slot}), 2u, 0, kSure, false))
            {
                go = now + kAhead + Seconds(0.02f); // A race without a count
                half = 0;
            }
        }
        if (p == RaceMusicState::Finished && !finished)
        {
            finished = true;
            endGate = now + Seconds(0.3f);
            Cut(Bit(Sky), now, Seconds(1.6f));
            StartSky(head.home, 0u, now, now, Seconds(0.8f));
            airNext = now + Bars(2u);
            Start(Once, head.hit, NextBeat(), 1.0f, 0, 1);
        }
        const bool lies = down.load(std::memory_order_relaxed);
        if (went && !finished && lies && !silent && gate >= 1.0f)
        {
            silent = true;
            rollLeft = 0u;
            level = 0u;
            led = false;
            Start(Once, head.fall, now + clips[head.fall].firstBeat, 1.0f, 0, 1);
            Cut(Bit(Sky), now, Seconds(0.8f));
            pos = 3; // The next half bar begins with air
        }
        const uint32_t n = hits.load(std::memory_order_relaxed);
        if (n != hitsSeen)
        {
            hitsSeen = n;
            if (went && !finished && !silent && now >= hitNext) // Two places at once, or two cars that change places all the time: one stroke
            {
                Start(Once, head.hit, NextBeat(), 1.0f, 0, 1);
                hitNext = now + Bars(2u);
            }
        }
    }

    Frame NextBeat() const
    {
        if (go >= kNever)
            return now + kBlock;
        const Frame beat = static_cast<Frame>(head.barFramesQ8) / 1024;
        const Frame since = now + kBlock - go;
        return go + (since / beat + 1) * beat;
    }

    static float Envelope(const Voice& v, Frame t)
    {
        float e = 1.0f;
        if (t < v.in + v.inFor)
            e = t <= v.in ? 0.0f : static_cast<float>(static_cast<int32_t>(t - v.in)) / static_cast<float>(static_cast<int32_t>(v.inFor));
        if (t > v.out)
        {
            const float left = 1.0f - static_cast<float>(static_cast<int32_t>(t - v.out)) / static_cast<float>(static_cast<int32_t>(v.outFor));
            e *= left <= 0.0f ? 0.0f : left * sqrtf(left);
        }
        return e;
    }

    void MixVoice(Voice& v, float* mix)
    {
        const Frame length = Length(v.clip), end = v.out + v.outFor < v.zero + length ? v.out + v.outFor : v.zero + length;
        if (now >= end)
        {
            v.on = false;
            return;
        }
        if (v.waiting && v.kind == Sky && There(v.clip, now - v.zero, now - v.zero + kSure)) // Has no beat to wait for
            v.waiting = false, v.in = now, v.inFor = Seconds(0.3f);
        if (v.waiting || v.in >= now + kBlock)
            return;
        Frame t = v.in > now ? v.in : now;
        const Frame to = end < now + kBlock ? end : now + kBlock;
        // Too late: it leaves within this block, whose sound is still there, and comes back at a bar line
        const bool here = There(v.clip, t - v.zero, to - v.zero);
        const bool leaves = here && !There(v.clip, to - v.zero, to - v.zero + (end - to < kBlock ? end - to : kBlock));
        if (!here || leaves)
        {
            v.waiting = true;
            stats.misses += now > 2 * kSure ? 1u : 0u; // In the first two seconds there cannot be anything yet
            v.on = here || v.kind != Once;         // Half a stroke later is no stroke
            if (!here)
                return;
        }
        const float scale = v.gain * (1.0f / 32768.0f);
        const auto envelope = [&](Frame f) {
            return Envelope(v, f) * (leaves ? 1.0f - static_cast<float>(static_cast<int32_t>(f - now)) / static_cast<float>(kBlock) : 1.0f);
        };
        while (t < to)
        {
            const uint32_t place = static_cast<uint32_t>(t - v.zero);
            const uint32_t block = place / kXboxAdpcmSamplesPerBlock, inside = place % kXboxAdpcmSamplesPerBlock;
            if (block != v.block)
            {
                const int32_t p = Find(v.clip, block / kPieceBlocks);
                procmix::DecodeStereo(data[p] + (block % kPieceBlocks) * kStereoBlock, v.pcm);
                v.block = block;
            }
            uint32_t n = kXboxAdpcmSamplesPerBlock - inside;
            n = to - t < static_cast<Frame>(n) ? static_cast<uint32_t>(to - t) : n;
            float g = scale, step = 0.0f;
            if (leaves || t < v.in + v.inFor || t + n > v.out)
            {
                n = n < procmix::kRampFrames ? n : procmix::kRampFrames;
                g = scale * envelope(t);
                step = (scale * envelope(t + n) - g) / static_cast<float>(n);
            }
            procmix::AddStereo(v.pcm + inside * 2u, n, g, step, 0.0f, mix + (t - now) * 2, send + (t - now));
            t += n;
        }
    }

    // The latest beat of a recording that has been heard at `t`, in frames before it; kNever = none.
    Frame SinceBeat(const Voice& v, Frame t) const
    {
        const uint32_t beats = clips[v.clip].beats, swung = clips[v.clip].swung;
        if (beats == 0u || t < v.beat || v.waiting)
            return kNever;
        const Frame sixteenth = Bars(1u) / 16;
        int64_t i = (t - v.beat) / sixteenth;
        for (i = i > 31 ? 31 : i; i >= 0; --i)
        {
            const Frame b = v.beat + (3 * i + (swung & i & 1)) * Bars(1u) / 48;
            if (((beats >> i) & 1u) != 0u && b <= t)
                return b >= v.in - Seconds(0.01f) && b < v.out ? t - b : kNever;
        }
        return kNever;
    }

    // Kick, tune, crash and finish turn the parts up and down: worked out every 32 frames
    void Balance()
    {
        constexpr uint32_t kStep = 32u;
        const bool lies = silent && down.load(std::memory_order_relaxed);
        for (uint32_t f = 0u; f < kBlock; f += kStep)
        {
            const Frame t = now + f;
            float kick = 0.0f, tune = 0.0f;
            for (const Voice& v : voices)
            {
                if (!v.on || (v.kind != Rhythm && v.kind != Tune && v.kind != Roll))
                    continue;
                const Frame since = SinceBeat(v, t);
                if (v.kind == Tune)
                    tune = since < Seconds(0.45f) ? 1.0f : tune;
                else if (since < Seconds(0.16f))
                {
                    const float k = expf(static_cast<float>(static_cast<int32_t>(since)) * (-1.0f / 1600.0f));
                    kick = k > kick ? k : kick;
                }
            }
            soft += (tune - soft) * (static_cast<float>(kStep) / 3840.0f);
            const float guitars = 1.0f - head.duck * soft, sky = 1.0f - head.dip * kick;
            gate = silent ? (gate > 0.0f ? gate - static_cast<float>(kStep) / 6400.0f : 0.0f) : 1.0f;
            gate = gate < 0.0f ? 0.0f : gate;
            const float over = t <= endGate ? 1.0f : Clamp(1.0f - static_cast<float>(static_cast<int32_t>(t - endGate)) / 38400.0f, 0.0f, 1.0f);
            const float band = gate * over;
            for (uint32_t i = f * 2u; i < (f + kStep) * 2u; ++i)
                song[i] = (song[i] + near[i] * guitars) * band + bed[i] * sky;
        }
        if (silent && gate <= 0.0f)
        {
            for (Voice& v : voices)
            {
                if (v.on && v.kind != Sky && v.kind != Once)
                    v.on = false;
            }
        }
        // Behind a wall while the car lies on its roof
        const float goal = lies ? 1.0f : 0.0f;
        if (goal > 0.0f || muffled > 0.0f)
        {
            if (muffled <= 0.0f)
                memset(lp, 0, sizeof(lp));
            static const procmix::LowPass kWall[2] = {Low(320.0f), Low(420.0f)};
            memcpy(still, song, sizeof(still));
            procmix::Filter(kWall[0], lp[0], still, kBlock);
            procmix::Filter(kWall[1], lp[1], still, kBlock);
            const float step = goal > muffled ? 1.0f / 8000.0f : -1.0f / 51200.0f;
            for (uint32_t i = 0u; i < kBlock; ++i)
            {
                muffled = Clamp(muffled + step, 0.0f, 1.0f);
                for (uint32_t c = i * 2u; c < i * 2u + 2u; ++c)
                    song[c] += (still[c] - song[c]) * muffled;
            }
        }
    }

    static procmix::LowPass Low(float hz) // Butterworth
    {
        const float w = 2.0f * 3.14159265f * hz / 32000.0f, cw = cosf(w), alpha = sinf(w) * 0.70710678f, inv = 1.0f / (1.0f + alpha);
        return {0.5f * (1.0f - cw) * inv, -2.0f * cw * inv, (1.0f - alpha) * inv};
    }

    bool Step()
    {
        const uint32_t space = ring.Free(), there = MusicRing::kFrames - space;
        if (space < kBlock)
        {
            wasFull = true;
            Service();
            return false;
        }
        const uint32_t since = Micros();
        stats.lowestFrames = wasFull && there < stats.lowestFrames ? there : stats.lowestFrames;
        Service();
        Watch(there);
        if (go >= kNever || finished)
        {
            if (airNext <= now + kAhead)
            {
                StartSky(head.home, 0u, airNext, 0, Seconds(0.8f));
                airNext += Bars(2u);
            }
        }
        else
        {
            while (HalfBar(half) <= now + kAhead)
            {
                PlanHalfBar();
                ++half;
                lookAgain = 0;
            }
        }
        memset(song, 0, sizeof(song));
        memset(near, 0, sizeof(near));
        memset(bed, 0, sizeof(bed));
        memset(rest, 0, sizeof(rest));
        uint32_t sounding = 0u;
        for (Voice& v : voices)
        {
            if (!v.on)
                continue;
            MixVoice(v, v.kind == Guitars ? near : (v.kind == Sky ? bed : (v.kind == Once ? rest : song)));
            sounding += v.on && !v.waiting && v.in < now + kBlock ? 1u : 0u;
        }
        Balance();
        const float to = muted.load(std::memory_order_relaxed) ? 0.0f : 1.0f;
        const float slope = Clamp(to - master, -1.0f / 16.0f, 1.0f / 16.0f) / static_cast<float>(kBlock);
        master = loudness.Run(song, rest, nullptr, kMakeup, master, slope, kBlock, output);
        ring.Write(output, kBlock);
        now += kBlock;

        stats.frames = static_cast<uint64_t>(now);
        stats.voices = sounding;
        stats.voicesMost = sounding > stats.voicesMost ? sounding : stats.voicesMost;
        stats.level = level;
        stats.evening = evenings[at].number;
        stats.form = form;
        stats.slot = slot;
        const uint32_t took = Micros() - since;
        stats.mixMicros += took;
        stats.heldMicrosMax = took > stats.heldMicrosMax ? took : stats.heldMicrosMax;
        statsTurn.fetch_add(1u, std::memory_order_acq_rel);
        shown = stats;
        statsTurn.fetch_add(1u, std::memory_order_release);
        return true;
    }

#ifdef __vita__
    static int Mixing(SceSize, void* argument)
    {
        Impl* self = *static_cast<Impl**>(argument);
        while (self->quit.load(std::memory_order_acquire) == 0u)
        {
            if (!self->Step())
                sceKernelDelayThread(12000);
        }
        return 0;
    }
    static int Reading(SceSize, void* argument)
    {
        Impl* self = *static_cast<Impl**>(argument);
        while (self->quit.load(std::memory_order_acquire) == 0u)
        {
            if (self->request.load(std::memory_order_acquire) == 1u)
                self->DoRead();
            else
                sceKernelDelayThread(8000);
        }
        return 0;
    }
#endif
};

RaceMusicPlayer::RaceMusicPlayer() = default;
RaceMusicPlayer::~RaceMusicPlayer() { Close(); }

RaceMusicPlayer::Result RaceMusicPlayer::Open(AudioMixer* mixer, const char* path, uint32_t seed)
{
    Close();
    if (!mixer || !path || !path[0])
        return Result::NoFile;
    {
        PackFile probe; // Before the memory is taken
        uint8_t bytes[kRacePackHeaderBytes];
        RacePackHeader h;
        if (!probe.Open(path))
            return Result::NoFile;
        if (!probe.Read(0u, bytes, sizeof(bytes)) || !ParseRacePack(bytes, sizeof(bytes), probe.Size(), &h))
            return Result::BadPack;
    }
    impl_.reset(new (std::nothrow) Impl());
    if (!impl_)
        return Result::NoMemory;
    if (!impl_->file.Open(path))
    {
        impl_.reset();
        return Result::NoFile;
    }
    return Begin(mixer, seed);
}

RaceMusicPlayer::Result RaceMusicPlayer::OpenMemory(AudioMixer* mixer, const uint8_t* bytes, size_t size, uint32_t seed)
{
    Close();
    if (!mixer || !bytes)
        return Result::NoFile;
    impl_.reset(new (std::nothrow) Impl());
    if (!impl_)
        return Result::NoMemory;
    impl_->file.Open(bytes, size);
    return Begin(mixer, seed);
}

RaceMusicPlayer::Result RaceMusicPlayer::Begin(AudioMixer* mixer, uint32_t seed)
{
    Impl& s = *impl_;
    s.slowCard = slowCard_;
    const auto fail = [&](Result r) {
        Close();
        return r;
    };
    if (!s.file.Read(0u, s.data[0], kRacePackHeaderBytes) || !ParseRacePack(s.data[0], kRacePackHeaderBytes, s.file.Size(), &s.head))
        return fail(Result::BadPack);
    const uint32_t table = s.head.clipCount * kRaceClipBytes + 4u;
    if (!s.file.Read(s.head.clipOffset, s.data[0], table) || !ParseRaceClips(s.data[0], table, s.head, s.clips))
        return fail(Result::BadPack);

    s.rng = seed * 2654435761u ^ (seed >> 15) ^ 0x9E3779B9u; // Neighbouring seeds should not begin alike
    s.rng = s.rng != 0u ? s.rng : 1u;
    for (uint32_t i = 0u; i < 4u; ++i)
        s.Random();
    uint32_t number = s.Random() % s.head.eveningCount;
    for (uint32_t tries = 0u; tries < s.head.eveningCount; ++tries, number = (number + 1u) % s.head.eveningCount)
    {
        bool known = false;
        for (const uint16_t r : recent_)
            known = known || r == number + 1u;
        if (!known)
            break;
    }
    recent_[recentAt_++ % kRemembered] = static_cast<uint16_t>(number + 1u);
    s.evenings[0].number = static_cast<uint16_t>(number);
    if (!s.file.Read(s.head.eveningOffset + static_cast<uint64_t>(number) * kRaceEveningBytes, s.eveningBytes, kRaceEveningBytes) ||
        !ParseRaceEvening(s.eveningBytes, kRaceEveningBytes, s.head, s.evenings[0].forms))
        return fail(Result::BadPack);
    s.evenings[0].there = true;
    s.stats.lowestFrames = MusicRing::kFrames;
    s.stats.leadMillisLeast = 100000;

    s.mixer = mixer;
    s.previousRing = mixer->AttachedMusic();
    s.ring.Restart(s.head.sampleRate);
    s.ring.SetReserve(Impl::kReserve);
    mixer->AttachMusic(&s.ring);
    mixer->SetMusicStreamGain(1.0f);
#ifdef __vita__
    // The one that mixes as ProceduralMusicPlayer's: below the game, above those who build ground. The one that reads is below
    // all of them, and takes the card at the priority of the music only for the moment of the read (card_priority.h).
    const int own = load_turn::LoadPriority(sceKernelGetThreadCurrentPriority());
    Impl* self = impl_.get();
    s.mixThread = sceKernelCreateThread("fuelgx_racemus", Impl::Mixing, own + 5, 32 * 1024, 0, 0, nullptr);
    s.readThread = sceKernelCreateThread("fuelgx_raceread", Impl::Reading, own + 9, 16 * 1024, 0, 0, nullptr);
    perf::PlaceWorker(s.mixThread, "racemusic");
    perf::PlaceWorker(s.readThread, "raceread");
    if (s.mixThread < 0 || s.readThread < 0 || sceKernelStartThread(s.readThread, sizeof(self), &self) < 0 ||
        sceKernelStartThread(s.mixThread, sizeof(self), &self) < 0)
        return fail(Result::NoThread);
#endif
    return Result::Open;
}

void RaceMusicPlayer::Close()
{
    if (!impl_)
        return;
    Impl& s = *impl_;
    if (s.mixer && s.mixer->AttachedMusic() == &s.ring)
        s.mixer->AttachMusic(s.previousRing);
#ifdef __vita__
    s.quit.store(1u, std::memory_order_release);
    for (SceUID* t : {&s.mixThread, &s.readThread})
    {
        if (*t >= 0)
        {
            sceKernelWaitThreadEnd(*t, nullptr, nullptr);
            sceKernelDeleteThread(*t);
            *t = -1;
        }
    }
#endif
    impl_.reset();
}

void RaceMusicPlayer::SetState(const RaceMusicState& state)
{
    if (!impl_)
        return;
    impl_->countdown.store(state.countdown, std::memory_order_relaxed);
    impl_->heat.store(state.heat, std::memory_order_relaxed);
    impl_->down.store(state.down, std::memory_order_relaxed);
    impl_->lastPart.store(state.lastPart, std::memory_order_relaxed);
    impl_->hits.store(state.hits, std::memory_order_relaxed);
    impl_->phase.store(state.phase, std::memory_order_release);
}

void RaceMusicPlayer::SetMuted(bool muted)
{
    if (impl_)
        impl_->muted.store(muted, std::memory_order_relaxed);
}

void RaceMusicPlayer::Pump()
{
#ifndef __vita__
    while (impl_ && impl_->Step())
    {
    }
#endif
}

size_t RaceMusicPlayer::HeapBytesUsed() const { return impl_ ? sizeof(Impl) : 0u; }

RaceMusicStats RaceMusicPlayer::GetStats() const
{
    RaceMusicStats copy;
    for (int tries = 0; impl_ && tries < 8; ++tries)
    {
        const uint32_t before = impl_->statsTurn.load(std::memory_order_acquire);
        copy = impl_->shown;
        std::atomic_thread_fence(std::memory_order_acquire);
        if ((before & 1u) == 0u && impl_->statsTurn.load(std::memory_order_relaxed) == before)
            break;
    }
    return copy;
}

} // namespace fuelgx
