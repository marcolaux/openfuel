// The player of the player's own music. Two threads: the reader has the card alone and puts whole packets into a store of
// half a minute of MP3; the decoder never waits for the card while there is something in it, which may well take seconds in a
// race. Then the MusicRing, as for the other music. docs/USER_MUSIC.md
#include "fuelgx/user_music.h"

#include "fuelgx/fuel_audio.h"
#include "user_music_files.h"
#include "user_music_module/user_music_module.h"
#include "user_music_sound.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <new>

#ifdef __vita__
#include "fuelgx/card_priority.h"
#include "fuelgx/io_probe.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/perf_probe.h"
#include "stack_use.h"
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <stdlib.h>
#include <time.h>
#include <chrono>
#include <mutex>
#include <thread>
#endif

namespace fuelgx
{

using namespace usermusic;

namespace
{

constexpr uint32_t kStoreBytes = 320u * 1024u;  // 8 s at 320 kbit/s, 3 s of FLAC
constexpr uint32_t kArenaBytes = 272u * 1024u;  // For the decoder of one file, if it is an ordinary one
constexpr uint32_t kMoreBytes = 480u * 1024u;   // And this in addition while one with HE-AAC or more than two channels plays
constexpr uint32_t kModuleBytes = 384u * 1024u; // About, for the check before
constexpr uint32_t kReaderStack = 16u * 1024u, kDecoderStack = 48u * 1024u;
constexpr uint32_t kMostErrors = 300u; // Packets in a row that cannot be decoded
constexpr float kVolumeGlide = 0.25f; // Seconds from silent to full
constexpr float kFade = 0.25f;
constexpr uint32_t kMostLines = 60u; // In the log about files that are left out

#ifdef __vita__
constexpr uint32_t kLeaveFree = 512u * 1024u;
constexpr const char* kModulePath = "app0:user_music.suprx";
#define UM_LOG(...) sceClibPrintf("[mymusic] " __VA_ARGS__)
uint64_t Micros() { return sceKernelGetProcessTimeWide(); }
uint32_t FreeKiB() // Of main memory
{
    SceKernelFreeMemorySizeInfo info;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    return sceKernelGetFreeMemorySize(&info) < 0 ? 0xffffffffu : static_cast<uint32_t>(info.size_user) / 1024u;
}
void Sleep(uint32_t micros) { sceKernelDelayThread(micros); }
uint64_t ThreadMicros() // That this thread had the processor
{
    SceKernelThreadInfo info;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    return sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) >= 0 ? static_cast<uint64_t>(info.runClocks) : 0u;
}
#else
bool Loud()
{
    static const bool loud = getenv("USER_MUSIC_LOG") != nullptr;
    return loud;
}
#define UM_LOG(...) (Loud() ? static_cast<void>(fprintf(stderr, "[mymusic] " __VA_ARGS__)) : static_cast<void>(0))
uint64_t Micros()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch()).count());
}
void Sleep(uint32_t) { std::this_thread::sleep_for(std::chrono::microseconds(500)); }
uint64_t ThreadMicros()
{
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<uint64_t>(t.tv_sec) * 1000000u + static_cast<uint64_t>(t.tv_nsec) / 1000u;
}
#endif

const char* CodecName(int codec)
{
    static const char* const names[] = {"WAV", "MP3", "AAC", "ALAC", "Ogg Vorbis", "Opus", "FLAC"};
    return codec >= 0 && codec <= UM_FLAC ? names[codec] : "?";
}

} // namespace

bool UserMusicPlayer::MakeFolder(const char* folder) { return MakeFolders(folder); }

uint32_t UserMusicPlayer::Count(const char* folder)
{
    return folder ? ScanFolder(folder, kUserMusicMaxFiles, -1, nullptr, 0u, nullptr, nullptr) : 0u;
}

// All of it lies in one block of memory, with the store and the arena behind it
struct UserMusicPlayer::Impl final : ByteSource
{
    enum Kind : uint32_t { kWrap = 1, kTrack, kPacket, kEnd };

    struct Record
    {
        uint32_t kind, bytes; // `bytes`: with this head, up to the next one
        uint32_t payload, track;
    };
    struct TrackHead
    {
        TrackFormat format;
        uint32_t file;
        Place place; // To go on behind it
        char title[256];
    };
    static_assert(sizeof(Record) == 16u, "records begin at multiples of 16");

    // Set before the threads begin
    AudioMixer* mixer = nullptr;
    MusicRing* previous = nullptr;
    uint32_t underrunsBefore = 0u;
    uint32_t seed = 1u, listBefore = 0u;
    Place placeBefore;
    uint32_t blockBytes = 0u;
    char folder[256] = {};
    char againFolder[256] = {};
    uint8_t* store = nullptr;
    uint8_t* arena = nullptr;

    // Between the threads
    volatile uint32_t quit = 0u; // Also read by ScanFolder
    std::atomic<uint32_t> head{0u}, tail{0u}; // Bytes, ever
    std::atomic<uint32_t> abandon{0u};        // A track that is not to be read further
    std::atomic<uint32_t> skips{0u};
    std::atomic<bool> noneLeft{false}, readerEnded{false}, decoderEnded{false};
    std::atomic<UserMusicState> state{UserMusicState::Starting};
    std::atomic<uint32_t> files{0u}, skipped{0u}, lines{0u};
    std::atomic<uint32_t> tracks{0u}, playedMs{0u}, rate{0u}, channels{0u}, bitRate{0u}, lowest{0u}, waits{0u}, codecBytes{0u};
    std::atomic<uint32_t> decodeMicros{0u}, readMicros{0u}, decodedMs{0u};
    std::atomic<bool> full{false};
    std::atomic<uint32_t> moreBytes{0u}; // The second piece for the decoder, while there is one

    // Under the lock
    uint8_t bad[(kUserMusicMaxFiles + 7u) / 8u] = {};
    uint32_t badCount = 0u;
    char title[256] = {};
    bool last = false;                       // LastFile
    Place playPlace, borderPlace;            // Behind the file that is being decoded, and the one before it
    uint32_t border = 0u;                    // Where that one ends in the ring
    bool hasBorder = false;

    // The game's thread alone
    float gain = 0.0f, fade = kFade;
    float volume = 1.0f; // On its way to volume_
    uint64_t lastUpdate = 0u;
    bool stopping = false, closing = false, next = false, again = false, againLast = false;
    AudioMixer* againMixer = nullptr;
    uint32_t againSeed = 0u;

    // The decoder's
    UmModule module = {};
    Resampler resampler;
    float stereo[Resampler::kIn * 2u];
    float ready[Resampler::kIn * Resampler::kMostOut * 2u];
    int16_t pcm[Resampler::kIn * Resampler::kMostOut * 2u];
    uint32_t seenSkips = 0u;
    uint32_t refusals = 0u; // Of memory, in this file

    // The reader's
    char path[512] = {};
    uint64_t size = 0u;
    uint8_t window[Demuxer::kWindowBytes] = {};
    Demuxer demuxer;

    MusicRing ring;

#ifdef __vita__
    SceUID block = -1, reader = -1, decoder = -1, moduleId = -1, moreId = -1, fd = -1;
    SceKernelLwMutexWork mutex;
    bool mutexMade = false;
    void Lock() { sceKernelLockLwMutex(&mutex, 1, nullptr); }
    void Unlock() { sceKernelUnlockLwMutex(&mutex, 1); }
#else
    FILE* fd = nullptr;
    std::mutex mutex;
    std::thread reader, decoder;
    void Lock() { mutex.lock(); }
    void Unlock() { mutex.unlock(); }
#endif

    Impl() : demuxer(window) {}

    bool Quit() const { return __atomic_load_n(&quit, __ATOMIC_ACQUIRE) != 0u; }

    // ---- The files ----

    void CloseFile()
    {
#ifdef __vita__
        if (fd >= 0)
            sceIoClose(fd);
        fd = -1;
#else
        if (fd)
            fclose(fd);
        fd = nullptr;
#endif
    }

    bool OpenFile()
    {
        CloseFile();
#ifdef __vita__
        {
            const card_priority::Hold hold;
            fd = ioprobe::Timed(ioprobe::kMusic, ioprobe::kOpen, "my music", [&] { return sceIoOpen(path, SCE_O_RDONLY, 0); });
        }
        const SceOff end = fd >= 0 ? sceIoLseek(fd, 0, SCE_SEEK_END) : -1;
#else
        fd = fopen(path, "rb");
        const off_t end = fd && fseeko(fd, 0, SEEK_END) == 0 ? ftello(fd) : -1;
#endif
        size = end >= 0 ? static_cast<uint64_t>(end) : 0u;
        return end >= 0;
    }

    uint64_t Size() const override { return size; }

    int Read(uint64_t offset, void* out, uint32_t count) override
    {
        const uint64_t was = size;
        for (int attempt = 0; attempt < 3 && !Quit(); ++attempt)
        {
            // After the console was asleep a file that was open cannot be read any more
            if (attempt > 0 && (!OpenFile() || size != was))
                break;
            uint32_t done = 0u;
            int got = 1;
            while (done < count && got > 0)
            {
#ifdef __vita__
                const card_priority::Hold hold;
                got = ioprobe::Timed(ioprobe::kMusic, ioprobe::kRead, "my music", [&] {
                    return sceIoPread(fd, static_cast<uint8_t*>(out) + done, count - done, static_cast<SceOff>(offset + done));
                });
#else
                got = fseeko(fd, static_cast<off_t>(offset + done), SEEK_SET) != 0
                          ? -1 : static_cast<int>(fread(static_cast<uint8_t*>(out) + done, 1u, count - done, fd));
                got = got == 0 && ferror(fd) ? -1 : got;
#endif
                done += got > 0 ? static_cast<uint32_t>(got) : 0u;
            }
            if (got >= 0)
                return static_cast<int>(done);
        }
        size = was;
        return -1;
    }

    // ---- The store ----

    // Room for a record with `payload` bytes, all in one piece; waits for it. nullptr: not wanted any more
    uint8_t* Reserve(uint32_t payload, uint32_t track)
    {
        const uint32_t bytes = (static_cast<uint32_t>(sizeof(Record)) + payload + UM_PADDING + 15u) & ~15u;
        for (;;)
        {
            if (Quit() || abandon.load(std::memory_order_acquire) == track)
                return nullptr;
            const uint32_t h = head.load(std::memory_order_relaxed);
            const uint32_t room = kStoreBytes - (h - tail.load(std::memory_order_acquire));
            const uint32_t piece = kStoreBytes - h % kStoreBytes;
            if (piece < bytes && room >= piece + bytes)
            {
                const Record wrap = {kWrap, piece, 0u, 0u};
                memcpy(store + h % kStoreBytes, &wrap, sizeof(wrap));
                head.store(h + piece, std::memory_order_release);
                continue;
            }
            if (piece >= bytes && room >= bytes)
                return store + h % kStoreBytes + sizeof(Record);
            full.store(true, std::memory_order_relaxed);
            Sleep(20000u);
        }
    }

    void Commit(Kind kind, uint32_t payload, uint32_t track)
    {
        const uint32_t h = head.load(std::memory_order_relaxed);
        const uint32_t bytes = (static_cast<uint32_t>(sizeof(Record)) + payload + UM_PADDING + 15u) & ~15u;
        const Record record = {kind, bytes, payload, track};
        uint8_t* at = store + h % kStoreBytes;
        memcpy(at, &record, sizeof(record));
        memset(at + sizeof(Record) + payload, 0, bytes - sizeof(Record) - payload);
        head.store(h + bytes, std::memory_order_release);
    }

    const uint8_t* Front(Record* record)
    {
        for (;;)
        {
            const uint32_t t = tail.load(std::memory_order_relaxed);
            if (head.load(std::memory_order_acquire) == t)
                return nullptr;
            memcpy(record, store + t % kStoreBytes, sizeof(*record));
            if (record->kind != kWrap)
                return store + t % kStoreBytes + sizeof(Record);
            tail.store(t + record->bytes, std::memory_order_release);
        }
    }

    void Pop(const Record& record) { tail.store(tail.load(std::memory_order_relaxed) + record.bytes, std::memory_order_release); }

    // ---- The reader ----

    void LeaveOut(uint32_t file, const char* name, const char* why)
    {
        Lock();
        const bool fresh = (bad[file / 8u] & (1u << (file % 8u))) == 0u;
        bad[file / 8u] = static_cast<uint8_t>(bad[file / 8u] | (1u << (file % 8u)));
        badCount += fresh ? 1u : 0u;
        Unlock();
        if (!fresh)
            return;
        skipped.fetch_add(1u, std::memory_order_relaxed);
        const uint32_t line = lines.fetch_add(1u, std::memory_order_relaxed);
        if (line < kMostLines)
            UM_LOG("left out: %s: %s\n", name, why);
        else if (line == kMostLines)
            UM_LOG("more files are left out\n");
    }

    void ReadAll()
    {
        uint32_t others = 0u;
        const uint32_t count = ScanFolder(folder, kUserMusicMaxFiles, -1, nullptr, 0u, &others, &quit);
        files.store(count, std::memory_order_relaxed);
        if (!Quit())
            UM_LOG("%s: %u files of music, %u others\n", folder, count, others);
        if (count == kUserMusicMaxFiles)
            UM_LOG("more than %u files are not looked at\n", count);
        Place place = count == listBefore ? placeBefore : Place();
        uint32_t track = 0u;
        while (!Quit())
        {
            Lock();
            const uint32_t gone = badCount;
            Unlock();
            if (gone >= count)
                break;
            // One that would come twice in a row, because those between are left out, comes after the next one
            const bool wasHeld = place.held >= 0 && place.file != place.held;
            const uint32_t file = wasHeld ? static_cast<uint32_t>(place.held) : InOrder(seed, place.turn, count);
            if (wasHeld)
                place.held = -1;
            else
                ++place.turn;
            Lock();
            const bool isBad = (bad[file / 8u] >> (file % 8u)) & 1u;
            Unlock();
            if (isBad)
                continue;
            if (static_cast<int32_t>(file) == place.file && gone + 1u < count)
            {
                place.held = place.file;
                continue;
            }
            ++track;
            ReadFile(file, track, place);
            Lock();
            if (((bad[file / 8u] >> (file % 8u)) & 1u) == 0u)
                place.file = static_cast<int32_t>(file);
            Unlock();
            CloseFile();
            readMicros.store(static_cast<uint32_t>(ThreadMicros()), std::memory_order_relaxed);
        }
        noneLeft.store(true, std::memory_order_release);
    }

    void ReadFile(uint32_t file, uint32_t track, const Place& before)
    {
        ScanFolder(folder, kUserMusicMaxFiles, static_cast<int32_t>(file), path, sizeof(path), nullptr, &quit);
        if (Quit())
            return;
        uint8_t* room = Reserve(sizeof(TrackHead) + kMaxExtra, track);
        if (!room)
            return;
        TrackHead info;
        memset(static_cast<void*>(&info), 0, sizeof(info));
        info.file = file;
        info.place = before;
        info.place.file = static_cast<int32_t>(file);
        TitleOf(path, info.title, sizeof(info.title));
        if (!path[0] || !OpenFile())
        {
            if (!Quit())
                LeaveOut(file, path[0] ? info.title : "?", "it cannot be opened");
            return;
        }
        TrackFormat format;
        const char* wrong = demuxer.Open(this, &format, room + sizeof(TrackHead), kMaxExtra);
        info.format = format;
        if (Quit())
            return;
        // The first packet belongs to the question whether there is any music. It is read behind the head
        if (!wrong && demuxer.Room() == 0u)
            wrong = "no music in it";
        if (wrong)
        {
            LeaveOut(file, info.title, wrong);
            return;
        }
        memcpy(room, &info, sizeof(info));
        Commit(kTrack, sizeof(TrackHead) + format.extraBytes, track);
        for (;;)
        {
            const uint32_t most = demuxer.Room();
            if (most == 0u)
                break;
            uint8_t* out = Reserve(most, track);
            const uint32_t n = out ? demuxer.Next(out) : 0u;
            if (n == 0u)
                break;
            Commit(kPacket, n, track);
        }
        // Also of one that was given up: the decoder steps over it
        while (!Quit())
        {
            if (Reserve(0u, 0xffffffffu))
            {
                Commit(kEnd, 0u, track);
                break;
            }
        }
    }

    // ---- The decoder ----

    // Memory that only a few files need, on the decoder's thread. Without it such a file is left out
    void* More(uint32_t* bytes)
    {
        void* piece = nullptr;
#ifdef __vita__
        if (FreeKiB() < (kMoreBytes + kLeaveFree) / 1024u)
        {
            UM_LOG("no second piece of memory: %u KiB free\n", FreeKiB());
            return nullptr;
        }
        moreId = sceKernelAllocMemBlock("fuelgx_mymusic2", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, kMoreBytes, nullptr);
        if (moreId < 0 || sceKernelGetMemBlockBase(moreId, &piece) < 0 || !piece)
        {
            UM_LOG("no second piece of memory: 0x%08X\n", static_cast<unsigned>(moreId));
            if (moreId >= 0)
                sceKernelFreeMemBlock(moreId);
            moreId = -1;
            return nullptr;
        }
#else
        if (getenv("USER_MUSIC_NO_MORE") || posix_memalign(&piece, 64u, kMoreBytes) != 0)
            return nullptr;
#endif
        *bytes = kMoreBytes;
        moreBytes.store(kMoreBytes, std::memory_order_relaxed);
        return piece;
    }

    void Less(void* piece)
    {
#ifdef __vita__
        (void)piece;
        sceKernelFreeMemBlock(moreId);
        moreId = -1;
#else
        free(piece);
#endif
        moreBytes.store(0u, std::memory_order_relaxed);
    }

    bool Connect()
    {
        module.size = sizeof(module);
        module.version = UM_VERSION;
        module.arena = arena;
        module.arenaBytes = kArenaBytes;
        module.More = [](void* user, uint32_t* bytes) { return static_cast<Impl*>(user)->More(bytes); };
        module.Less = [](void* user, void* piece) { static_cast<Impl*>(user)->Less(piece); };
        module.user = this;
#ifdef __vita__
        UmModule* table = &module;
        int status = 0;
        const uint64_t before = Micros();
        moduleId = sceKernelLoadStartModule(kModulePath, sizeof(table), &table, 0, nullptr, &status);
        UM_LOG("the decoders: 0x%08X, status %d, %u ms\n", static_cast<unsigned>(moduleId), status,
               static_cast<unsigned>((Micros() - before) / 1000u));
        if (moduleId >= 0 && module.Open != nullptr)
            return true;
        SceIoStat there;
        if (sceIoGetstat(kModulePath, &there) < 0)
            UM_LOG("FAIL: the VPK has no user_music.suprx\n");
        else
            UM_LOG("FAIL: user_music.suprx does not start with this program (its table has version %u): is it from another build?\n", UM_VERSION);
        return false;
#else
        return UmConnect(&module) == UM_OK;
#endif
    }

    void Disconnect()
    {
        if (module.Close)
            module.Close();
        module.Close = nullptr;
#ifdef __vita__
        if (moduleId >= 0)
        {
            int status = 0;
            const int r = sceKernelStopUnloadModule(moduleId, 0, nullptr, 0, nullptr, &status);
            if (r < 0)
                UM_LOG("the decoders stay in memory: 0x%08X, status %d\n", static_cast<unsigned>(r), status);
        }
        moduleId = -1;
#endif
    }

    // Waits for room in the ring. False: this track is not wanted any more
    bool Give(const int16_t* lr, uint32_t frames)
    {
        while (ring.Free() < frames)
        {
            if (Quit() || skips.load(std::memory_order_acquire) != seenSkips)
                return false;
            Sleep(10000u);
        }
        ring.Write(lr, frames);
        return true;
    }

    bool GivePiece(const UmPcm& piece, uint32_t* skip)
    {
        const uint32_t count = static_cast<uint32_t>(piece.frames), n = static_cast<uint32_t>(piece.channels);
        uint32_t from = std::min(*skip, count);
        *skip -= from;
        while (from < count)
        {
            const uint32_t some = std::min(count - from, Resampler::kIn);
            ToStereo(piece.plane, piece.format, piece.planar != 0, n, from, some, stereo);
            const uint32_t made = resampler.Process(stereo, some, ready);
            ToPcm16(ready, made, pcm);
            if (!Give(pcm, made))
                return false;
            from += some;
        }
        return true;
    }

    // Behind a file that was heard. After LastFile there is nothing more to do, unless Start thinks better of it. False: quit
    bool GoOn()
    {
        for (;; Sleep(10000u))
        {
            Lock();
            const bool wait = last;
            if (wait && !ring.Ending())
                ring.EndAt(ring.Head());
            Unlock();
            if (!wait || Quit())
                return !Quit();
        }
    }

    void DecodeAll()
    {
        if (!Connect())
        {
            state.store(UserMusicState::Failed, std::memory_order_release);
            return;
        }
        ring.Restart(kAudioMixerSampleRate);

        TrackFormat format;
        uint32_t file = 0u, track = 0u, dropped = 0u, skip = 0u, errors = 0u;
        bool open = false;
        uint64_t frames = 0u, given = 0u; // Of the track at its rate; ever, at 48 kHz (ms * 48)
        uint64_t lastFrames = 0u, bytes = 0u;
        uint32_t still = 0u, filled = 0u, passed = 0u;
        Place place;
        bool heard = false; // The file before this one was played to its end
        char name[256] = {};
        while (!Quit())
        {
            if (skips.load(std::memory_order_acquire) != seenSkips)
            {
                seenSkips = skips.load(std::memory_order_acquire);
                ring.Restart(kAudioMixerSampleRate);
                dropped = passed = track;
                abandon.store(track, std::memory_order_release);
            }
            Record record;
            const uint8_t* p = Front(&record);
            if (!p)
            {
                if (noneLeft.load(std::memory_order_acquire) && !Front(&record))
                {
                    // The last one rings out, unless the mixer does not take it any more
                    still = ring.Filled() == filled ? still + 1u : 0u;
                    filled = ring.Filled();
                    if (filled == 0u || still > 100u)
                        break;
                }
                else if (open && frames > 0u)
                {
                    waits.fetch_add(1u, std::memory_order_relaxed);
                    while (!Quit() && !Front(&record) && !noneLeft.load(std::memory_order_acquire) &&
                           skips.load(std::memory_order_acquire) == seenSkips)
                        Sleep(5000u);
                    continue;
                }
                Sleep(10000u);
                continue;
            }
            if (record.kind == kTrack)
            {
                TrackHead info;
                memcpy(static_cast<void*>(&info), p, sizeof(info));
                format = info.format;
                file = info.file;
                place = info.place;
                track = record.track;
                memcpy(name, info.title, sizeof(name));
                skip = format.skipFrames;
                frames = lastFrames = bytes = 0u;
                errors = refusals = 0u;
                const int r = format.codec == 0 ? static_cast<int>(UM_OK)
                                                : module.Open(format.codec, p + sizeof(TrackHead), static_cast<int>(format.extraBytes),
                                                              static_cast<int>(format.rate), static_cast<int>(format.channels),
                                                              static_cast<int>(format.bits));
                open = r == UM_OK;
                if (!open)
                {
                    LeaveOut(file, name, r == UM_NO_MEMORY ? "its decoder needs too much memory" : "the decoder refuses it");
                    dropped = track;
                    abandon.store(track, std::memory_order_release);
                }
                else
                {
                    resampler.SetRate(format.rate);
                    rate.store(format.rate, std::memory_order_relaxed);
                    channels.store(format.channels, std::memory_order_relaxed);
                }
            }
            else if (record.kind == kPacket && record.track != dropped && open)
            {
                bytes += record.payload;
                if (!DecodePacket(format, p, record.payload, &skip, &frames, &errors, name, place, heard))
                {
                    Pop(record);
                    continue; // Skipped or at an end
                }
                if (errors > kMostErrors)
                {
                    LeaveOut(file, name, refusals > 2u ? "its decoder needs too much memory" : "damaged");
                    dropped = track;
                    abandon.store(track, std::memory_order_release);
                }
                const uint32_t hz = std::max(1u, rate.load(std::memory_order_relaxed));
                playedMs.store(static_cast<uint32_t>(frames * 1000u / hz), std::memory_order_relaxed);
                if (frames - lastFrames >= hz)
                {
                    bitRate.store(static_cast<uint32_t>(bytes * 8u * hz / (frames - lastFrames)), std::memory_order_relaxed);
                    given += (frames - lastFrames) * 1000u / hz;
                    decodedMs.store(static_cast<uint32_t>(given), std::memory_order_relaxed);
                    decodeMicros.store(static_cast<uint32_t>(ThreadMicros()), std::memory_order_relaxed);
                    uint32_t most = 0u;
                    module.Used(&most);
                    if (most > codecBytes.load(std::memory_order_relaxed))
                        codecBytes.store(most, std::memory_order_relaxed);
                    if (full.load(std::memory_order_relaxed))
                    {
                        const uint32_t ahead = AheadMs();
                        if (lowest.load(std::memory_order_relaxed) == 0u || ahead < lowest.load(std::memory_order_relaxed))
                            lowest.store(std::max(ahead, 1u), std::memory_order_relaxed);
                    }
                    lastFrames = frames;
                    bytes = 0u;
                }
            }
            else if (record.kind == kEnd)
            {
                if (open && record.track != dropped && frames < format.rate / 4u)
                    LeaveOut(file, name, frames ? "shorter than a quarter of a second" : "damaged, there is no music in it");
                if (open)
                    module.Close();
                open = false;
                heard = frames > 0u && frames >= format.rate / 4u && record.track != passed;
                if (heard)
                    GoOn();
            }
            Pop(record);
        }
        if (!Quit())
            state.store(UserMusicState::Nothing, std::memory_order_release);
        module.Close();
    }

    // Some packets between may go well without what is missing, but that is not the music: the third time ends the file
    uint32_t NoMemory() { return ++refusals > 2u ? kMostErrors + 1u : 1u; }

    // False: not wanted any more
    bool DecodePacket(const TrackFormat& format, const uint8_t* p, uint32_t count, uint32_t* skip, uint64_t* frames, uint32_t* errors,
                      const char* name, const Place& place, bool heard)
    {
        UmPcm piece;
        memset(&piece, 0, sizeof(piece));
        const auto got = [&]() {
            if (*frames == 0u && !Begins(format, piece, name, place, heard))
                return false;
            if (static_cast<uint32_t>(piece.rate) != resampler.Rate())
            {
                resampler.SetRate(static_cast<uint32_t>(piece.rate));
                rate.store(static_cast<uint32_t>(piece.rate), std::memory_order_relaxed);
            }
            *frames += static_cast<uint32_t>(piece.frames);
            *errors = 0u;
            return GivePiece(piece, skip);
        };
        if (format.codec == 0)
        {
            piece.plane[0] = p;
            piece.format = format.pcm;
            piece.channels = static_cast<int32_t>(format.channels);
            piece.rate = static_cast<int32_t>(format.rate);
            piece.frames = static_cast<int32_t>(count / (format.channels * format.bits / 8u));
            return piece.frames == 0 || got();
        }
        if (const int r = module.Packet(p, static_cast<int>(count)); r != UM_OK)
        {
            *errors += r == UM_NO_MEMORY ? NoMemory() : 1u;
            return true;
        }
        for (uint32_t i = 0u; i < 64u; ++i)
        {
            const int r = module.Pcm(&piece);
            if (r == 0)
                return true;
            if (r < 0 || piece.rate < 7000 || piece.rate > 200000)
            {
                *errors += r == UM_NO_MEMORY ? NoMemory() : 1u;
                return true;
            }
            if (!got())
                return false;
        }
        return true;
    }

    bool Begins(const TrackFormat& format, const UmPcm& piece, const char* name, const Place& place, bool heard)
    {
        // LastFile may have come since the end of the file before, and before a sound of this one
        for (Lock(); heard && last; Lock())
        {
            Unlock();
            if (!GoOn())
                return false;
        }
        // A border that is still to be heard stays: two of them in a third of a second are no music
        if (heard && !(hasBorder && ring.Before(border)))
        {
            border = ring.Head();
            borderPlace = playPlace;
            hasBorder = true;
        }
        playPlace = place;
        memcpy(title, name, sizeof(title));
        Unlock();
        channels.store(static_cast<uint32_t>(piece.channels), std::memory_order_relaxed);
        tracks.fetch_add(1u, std::memory_order_release);
        state.store(UserMusicState::Playing, std::memory_order_release);
        UM_LOG("plays: %s (%s, %d Hz, %d channels)\n", name, CodecName(format.codec), static_cast<int>(piece.rate),
               static_cast<int>(piece.channels));
        return true;
    }

    uint32_t AheadMs() const
    {
        const uint64_t there = head.load(std::memory_order_relaxed) - tail.load(std::memory_order_relaxed);
        const uint32_t bits = bitRate.load(std::memory_order_relaxed);
        return bits ? static_cast<uint32_t>(there * 8000u / bits) : 0u;
    }

    // ---- The threads ----

    void RunReader()
    {
        ReadAll();
        readerEnded.store(true, std::memory_order_release);
    }
    void RunDecoder()
    {
        DecodeAll();
        // Without the decoder the reader would wait for room for ever
        while (!Quit() && !readerEnded.load(std::memory_order_acquire))
            Sleep(20000u);
        Disconnect();
        decoderEnded.store(true, std::memory_order_release);
    }

#ifdef __vita__
    static int ReaderMain(SceSize, void* argument)
    {
        StackUse stack;
        stack.Paint();
        (*static_cast<Impl**>(argument))->RunReader();
        UM_LOG("stack of the reader: %u of %u bytes\n", stack.Used(), stack.Size());
        return 0;
    }
    static int DecoderMain(SceSize, void* argument)
    {
        StackUse stack;
        stack.Paint();
        (*static_cast<Impl**>(argument))->RunDecoder();
        UM_LOG("stack of the decoder: %u of %u bytes\n", stack.Used(), stack.Size());
        return 0;
    }
#endif

    static Impl* Make();
    void Release();
    bool Launch()
    {
#ifdef __vita__
        if (sceKernelCreateLwMutex(&mutex, "fuelgx_mymusic", 0, 0, nullptr) < 0)
            return false;
        mutexMade = true;
        const int priority = load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) + 5;
        decoder = sceKernelCreateThread("fuelgx_mymusic", DecoderMain, priority, kDecoderStack, 0, 0, nullptr);
        reader = sceKernelCreateThread("fuelgx_mymusicread", ReaderMain, priority + 1, kReaderStack, 0, 0, nullptr);
        Impl* self = this;
        if (decoder >= 0)
            perf::PlaceWorker(decoder, "fuelgx_mymusic");
        if (reader >= 0)
            perf::PlaceWorker(reader, "fuelgx_mymusicread");
        if (decoder < 0 || reader < 0 || sceKernelStartThread(decoder, sizeof(self), &self) < 0)
        {
            if (decoder >= 0)
                sceKernelDeleteThread(decoder);
            decoder = -1;
            return false;
        }
        if (sceKernelStartThread(reader, sizeof(self), &self) < 0)
        {
            sceKernelDeleteThread(reader);
            reader = -1;
            return false;
        }
#else
        decoder = std::thread([this] { RunDecoder(); });
        reader = std::thread([this] { RunReader(); });
#endif
        return true;
    }

    void Join()
    {
        __atomic_store_n(&quit, 1u, __ATOMIC_RELEASE);
#ifdef __vita__
        for (SceUID* t : {&reader, &decoder})
        {
            if (*t >= 0)
            {
                sceKernelWaitThreadEnd(*t, nullptr, nullptr);
                sceKernelDeleteThread(*t);
            }
            *t = -1;
        }
        if (mutexMade)
            sceKernelDeleteLwMutex(&mutex);
        mutexMade = false;
#else
        if (reader.joinable())
            reader.join();
        if (decoder.joinable())
            decoder.join();
#endif
        CloseFile();
    }

    bool Attached() const { return mixer->AttachedMusic() == &ring; }
    uint32_t Missed() const
    {
        const uint32_t all = mixer->GetTelemetry().musicUnderruns;
        return all > underrunsBefore ? all - underrunsBefore : 0u;
    }
};

// ---- Memory --------------------------------------------------------------------------------------------------------------

UserMusicPlayer::Impl* UserMusicPlayer::Impl::Make()
{
    constexpr uint32_t kHead = (static_cast<uint32_t>(sizeof(Impl)) + 63u) & ~63u;
    constexpr uint32_t kBytes = (kHead + kStoreBytes + kArenaBytes + 4095u) & ~4095u;
#ifdef __vita__
    const uint32_t wanted = kBytes + kModuleBytes + kReaderStack + kDecoderStack + kLeaveFree;
    if (FreeKiB() < wanted / 1024u)
    {
        UM_LOG("no memory: %u KiB free, %u wanted\n", FreeKiB(), wanted / 1024u);
        return nullptr;
    }
    const SceUID id = sceKernelAllocMemBlock("fuelgx_mymusic", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, kBytes, nullptr);
    void* base = nullptr;
    if (id < 0 || sceKernelGetMemBlockBase(id, &base) < 0 || !base)
    {
        UM_LOG("no memory: 0x%08X\n", static_cast<unsigned>(id));
        if (id >= 0)
            sceKernelFreeMemBlock(id);
        return nullptr;
    }
    memset(base, 0, kHead);
    Impl* impl = new (base) Impl();
    impl->block = id;
    impl->arena = static_cast<uint8_t*>(base) + kHead + kStoreBytes;
#else
    void* base = nullptr;
    if (posix_memalign(&base, 64u, kBytes) != 0)
        return nullptr;
    Impl* impl = new (base) Impl();
    // Without an arena the sanitizers see every step beyond a block
    impl->arena = getenv("USER_MUSIC_ARENA") ? static_cast<uint8_t*>(base) + kHead + kStoreBytes : nullptr;
#endif
    impl->store = static_cast<uint8_t*>(base) + kHead;
    impl->blockBytes = kBytes;
    return impl;
}

void UserMusicPlayer::Impl::Release()
{
#ifdef __vita__
    const SceUID id = block;
    this->~Impl();
    sceKernelFreeMemBlock(id);
#else
    this->~Impl();
    free(this);
#endif
}

void UserMusicPlayer::Free::operator()(Impl* impl) const { impl->Release(); }

// ---- The game's side -----------------------------------------------------------------------------------------------------

UserMusicPlayer::UserMusicPlayer() = default;
UserMusicPlayer::~UserMusicPlayer() { Close(); }

bool UserMusicPlayer::Start(AudioMixer* mixer, const char* folder, uint32_t seed)
{
    if (!mixer || !folder || !folder[0] || strlen(folder) >= sizeof(Impl::folder))
        return false;
    if (impl_)
    {
        if (impl_->closing) // Its threads are about to end; Update begins anew
        {
            impl_->again = true;
            impl_->againMixer = mixer;
            impl_->againSeed = seed;
            memcpy(impl_->againFolder, folder, strlen(folder) + 1u); // `folder` may still be read
        }
        impl_->stopping = impl_->againLast = false;
        impl_->Lock();
        impl_->last = false;
        impl_->ring.NoEnd();
        impl_->Unlock();
        return true;
    }
    impl_.reset(Impl::Make());
    if (!impl_)
        return false;
    Impl& s = *impl_;
    s.mixer = mixer;
    s.seed = seed;
    s.listBefore = rememberedSeed_ == seed ? rememberedList_ : 0u;
    s.placeBefore = s.listBefore ? remembered_ : Place();
    memcpy(s.folder, folder, strlen(folder) + 1u);
    s.ring.SetReserve(MusicRing::kFrames / 2u);
    s.previous = mixer->AttachedMusic();
    s.underrunsBefore = mixer->GetTelemetry().musicUnderruns;
    s.lastUpdate = Micros();
    s.gain = paused_ ? 0.0f : 1.0f;
    if (!s.Launch())
    {
        UM_LOG("no threads\n");
        s.Join();
        impl_.reset();
        return false;
    }
    s.volume = volume_;
    mixer->SetMusicStreamGain(s.gain * s.volume);
    mixer->AttachMusic(&s.ring);
    last_ = UserMusicState::Starting;
    return true;
}

// Out of the mixer, and what is to be remembered. The threads may take their time after that
void UserMusicPlayer::Detach()
{
    Impl& s = *impl_;
    if (s.closing)
        return;
    s.closing = true;
    underruns_ += s.Missed();
    if (s.Attached() || !s.mixer->AttachedMusic())
        s.mixer->AttachMusic(s.previous);
    s.mixer->SetMusicStreamGain(1.0f);
    // The next Start goes on behind the file that is heard, not behind those that are read or decoded ahead. If none was heard,
    // everything stays as it was
    s.Lock();
    if (s.playPlace.file >= 0)
    {
        rememberedSeed_ = s.seed;
        rememberedList_ = s.files.load(std::memory_order_relaxed);
        remembered_ = s.hasBorder && s.ring.Before(s.border) ? s.borderPlace : s.playPlace;
    }
    s.Unlock();
    if (last_ != UserMusicState::Nothing && last_ != UserMusicState::Failed)
        last_ = UserMusicState::Off;
    __atomic_store_n(&s.quit, 1u, __ATOMIC_RELEASE);
}

void UserMusicPlayer::Close()
{
    if (!impl_)
        return;
    Detach();
    impl_->Join();
    impl_.reset();
}

void UserMusicPlayer::Stop(float fadeSeconds)
{
    if (!impl_)
    {
        last_ = UserMusicState::Off;
        return;
    }
    impl_->again = false;
    if (fadeSeconds <= 0.0f)
    {
        Close();
        last_ = UserMusicState::Off;
        return;
    }
    impl_->stopping = true;
    impl_->fade = fadeSeconds;
}

void UserMusicPlayer::Update()
{
    if (!impl_)
        return;
    Impl& s = *impl_;
    const uint64_t now = Micros();
    const float dt = std::min(0.1f, static_cast<float>(now - s.lastUpdate) * 1e-6f);
    s.lastUpdate = now;
    if (!s.closing)
    {
        const UserMusicState state = s.state.load(std::memory_order_acquire);
        last_ = state;
        if (state == UserMusicState::Nothing || state == UserMusicState::Failed)
        {
            UM_LOG("%s: the game's music plays\n", state == UserMusicState::Nothing ? "nothing to play" : "no decoders");
            Detach();
        }
        else if (s.ring.Ended())
        {
            UM_LOG("the last file is over\n");
            Detach();
        }
    }
    if (!s.closing)
    {
        const bool silent = s.stopping || paused_ || s.next;
        const float step = dt / (s.stopping ? s.fade : kFade);
        const float gain = silent ? std::max(0.0f, s.gain - step) : std::min(1.0f, s.gain + step);
        // While it is paused the mixer does not have it, and the song stays where it is
        if (!paused_ && !s.stopping && !s.Attached())
            s.mixer->AttachMusic(&s.ring);
        const float way = dt / kVolumeGlide, volume = std::min(std::max(volume_, s.volume - way), s.volume + way);
        if (gain != s.gain || volume != s.volume)
            s.mixer->SetMusicStreamGain(gain * volume);
        s.volume = volume;
        const bool quiet = gain == 0.0f && s.gain == 0.0f; // Since the last time, so the mixer has it
        if (quiet && s.next)
        {
            s.skips.fetch_add(1u, std::memory_order_release);
            s.next = false;
        }
        else if (quiet && s.stopping)
            Detach();
        else if (quiet && paused_ && s.Attached())
            s.mixer->AttachMusic(nullptr);
        s.gain = gain;
    }
    if (s.closing && s.readerEnded.load(std::memory_order_acquire) && s.decoderEnded.load(std::memory_order_acquire))
    {
        const bool again = s.again;
        AudioMixer* mixer = s.againMixer;
        const uint32_t seed = s.againSeed;
        const bool againLast = s.againLast;
        char folder[sizeof(s.folder)];
        memcpy(folder, s.againFolder, sizeof(folder));
        s.Join();
        impl_.reset();
        if (again && !Start(mixer, folder, seed))
            last_ = UserMusicState::Failed;
        if (again && againLast)
            LastFile();
    }
}

bool UserMusicPlayer::Active() const { return impl_ && (!impl_->closing || impl_->again); }
bool UserMusicPlayer::Released() const { return !impl_; }
UserMusicState UserMusicPlayer::State() const { return impl_ && impl_->again ? UserMusicState::Starting : last_; }
void UserMusicPlayer::SetPaused(bool paused) { paused_ = paused; }
void UserMusicPlayer::SetVolume(float volume) { volume_ = std::min(std::max(volume, 0.0f), 1.0f); }

void UserMusicPlayer::Next()
{
    if (!impl_ || impl_->closing)
        return;
    if (impl_->last) // Written by this thread alone
        Stop(kFade);
    else
        impl_->next = true;
}

void UserMusicPlayer::LastFile()
{
    if (!impl_)
        return;
    Impl& s = *impl_;
    if (s.closing)
    {
        s.againLast = s.again;
        return;
    }
    s.Lock();
    if (!s.last && s.hasBorder && s.ring.Before(s.border)) // The next one is decoded, but not heard yet
        s.ring.EndAt(s.border);
    s.last = true;
    s.Unlock();
}

uint32_t UserMusicPlayer::Title(char* out, size_t outBytes) const
{
    if (out && outBytes > 0u)
        out[0] = '\0';
    if (!impl_ || impl_->closing)
        return 0u;
    if (out && outBytes > 0u)
    {
        impl_->Lock();
        CopyCut(impl_->title, out, outBytes);
        impl_->Unlock();
    }
    return impl_->tracks.load(std::memory_order_acquire);
}

UserMusicStats UserMusicPlayer::Stats() const
{
    UserMusicStats r;
    if (!impl_)
        return r;
    const Impl& s = *impl_;
    r.files = s.files.load(std::memory_order_relaxed);
    r.skipped = s.skipped.load(std::memory_order_relaxed);
    r.tracks = s.tracks.load(std::memory_order_relaxed);
    r.playedMs = s.playedMs.load(std::memory_order_relaxed);
    r.sampleRate = s.rate.load(std::memory_order_relaxed);
    r.channels = s.channels.load(std::memory_order_relaxed);
    r.bitRate = s.bitRate.load(std::memory_order_relaxed);
    r.aheadMs = s.AheadMs();
    r.aheadLowestMs = s.lowest.load(std::memory_order_relaxed);
    r.cardWaits = s.waits.load(std::memory_order_relaxed);
    r.decodeMicros = s.decodeMicros.load(std::memory_order_relaxed);
    r.readMicros = s.readMicros.load(std::memory_order_relaxed);
    r.decodedMs = s.decodedMs.load(std::memory_order_relaxed);
    r.memoryBytes = s.blockBytes + s.moreBytes.load(std::memory_order_relaxed) + kModuleBytes + kReaderStack + kDecoderStack;
    r.codecBytes = s.codecBytes.load(std::memory_order_relaxed);
    return r;
}

uint32_t UserMusicPlayer::Underruns() const { return underruns_ + (impl_ && !impl_->closing ? impl_->Missed() : 0u); }

} // namespace fuelgx
