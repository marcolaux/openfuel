#include "fuelgx/film_player.h"

#ifdef __vita__
#ifdef FUELGX_HAVE_FFMPEG

#include "bink_pipeline.h"
#include "fuelgx/film_clock.h"
#include "fuelgx/gxm_textures.h"
#include "fuelgx/heap_room.h"
#include "fuelgx/renderer.h"
#include "fuelgx/submit_ahead.h"
#include "fuelgx/tunable.h"
#include "fuelgx/vita_platform.h"
#include "gxm_internal.h"
#include "gxm_targets_internal.h"

#include <psp2/audioout.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/error.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

#include <malloc.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <string>

namespace fuelgx
{
namespace
{

constexpr uint32_t kScreenUnit = 256u * 1024u; // CDRAM comes in such units
constexpr uint32_t kPage = 4096u;
constexpr uint32_t kGrain = 1024u; // sound frames per block
constexpr int kWorkers = BinkPipeline::kMaxWorkers;
constexpr int kPicturesWanted = 7, kPicturesNeeded = kWorkers + 2;
constexpr uint32_t kReserve = 1024u * 1024u; // main memory left free, if kPicturesNeeded fit beside it
constexpr double kSoundAhead = 0.4;       // seconds of sound and
constexpr int64_t kPicturesAhead = 5;     // pictures that are ready when the film starts,
constexpr uint64_t kStartUs = 1500000u;   // or as many as there are by then
constexpr uint64_t kPatienceUs = 5000000u; // without a new picture

uint32_t RoundUp(uint32_t bytes, uint32_t unit) { return (bytes + unit - 1u) / unit * unit; }

SceKernelFreeMemorySizeInfo FreeMemory()
{
    SceKernelFreeMemorySizeInfo mem = {};
    mem.size = sizeof(mem);
    sceKernelGetFreeMemorySize(&mem);
    return mem;
}

void LogMemory(const char* when)
{
    const SceKernelFreeMemorySizeInfo mem = FreeMemory();
    FUELGX_LOG("film %s: free KiB cdram=%d contiguous=%d user=%d, heap in use %u KiB\n", when, mem.size_cdram / 1024,
               mem.size_phycont / 1024, mem.size_user / 1024, static_cast<unsigned>(mallinfo().uordblks / 1024));
}

// Fills the screen with a YUV texture; the proportions stay. `light` 0 to 1.
void DrawQuad(Renderer* r, const EngineMaterial* solid, uint16_t slot, uint32_t width, uint32_t height, float light)
{
    const float screenW = 960.0f, screenH = 544.0f;
    const float w = static_cast<float>(width), h = static_cast<float>(height);
    const float scale = std::min(screenW / w, screenH / h);
    const Vec2f p = {(screenW - w * scale) * 0.5f, (screenH - h * scale) * 0.5f};
    const Vec2f q = {p.x + w * scale, p.y + h * scale};
    const float uv0[2] = {0.0f, 0.0f}, uv1[2] = {1.0f, 1.0f};
    const float c = 0.5f * light; // the shader doubles the colour
    const Vec4f color = {c, c, c, 1.0f};
    gxm::SamplerState sampler;
    sampler.addrU = sampler.addrV = kAddrClamp;
    r->SetMaterial(solid);
    gxm::Draw2DSetTexture(slot, sampler);
    r->DrawQuadRect(&p, &q, uv0, uv1, &color, &color, 0.1f, 0u);
    gxm::Draw2DSetTexture(kNoTextureSlot);
}

struct Block
{
    void* base = nullptr;
    SceUID id = -1;

    bool Take(SceKernelMemBlockType type, uint32_t bytes, uint32_t unit, bool map)
    {
        SceKernelAllocMemBlockOpt opt = {};
        opt.size = sizeof(opt);
        opt.attr = SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT;
        opt.alignment = unit;
        bytes = RoundUp(bytes, unit);
        id = sceKernelAllocMemBlock("fuelgx_bink", type, bytes, &opt);
        if (id >= 0 && sceKernelGetMemBlockBase(id, &base) >= 0 && base &&
            (!map || sceGxmMapMemory(base, bytes, SCE_GXM_MEMORY_ATTRIB_RW) >= 0))
            return true;
        if (id >= 0)
            sceKernelFreeMemBlock(id);
        *this = Block();
        return false;
    }
    void Give(bool map)
    {
        if (id < 0)
            return;
        if (map)
            sceGxmUnmapMemory(base);
        sceKernelFreeMemBlock(id);
        *this = Block();
    }
};

// Its stack is taken when it is created, so that comes before the pictures, which take what is left; it starts when they are there.
struct FilmThread
{
    SceUID id = -1; // or the error
    bool started = false;

    bool Create(const char* name, SceKernelThreadEntry entry, int priority, SceSize stack, int cores)
    {
        id = sceKernelCreateThread(name, entry, priority, stack, 0, cores, nullptr);
        return id >= 0;
    }
    bool Start(void* arg) // the thread gets a pointer to a copy of the pointer
    {
        started = sceKernelStartThread(id, sizeof(arg), &arg) >= 0;
        return started;
    }
    void End()
    {
        if (id < 0)
            return;
        if (started) // one that never ran would be waited for without end
            sceKernelWaitThreadEnd(id, nullptr, nullptr);
        sceKernelDeleteThread(id);
        *this = FilmThread();
    }
};

// The film, its memory and its threads, without screen and speaker.
struct Decoder
{
    std::string path;
    SceUID file = -1;
    int64_t at = 0; // of the next read
    uint32_t reopened = 0u;
    std::atomic<bool> stop{false};

    BinkPipeline film;
    Block pictures[BinkPipeline::kMaxPictures];
    int pictureCount = 0;

    struct Thread
    {
        Decoder* self = nullptr;
        int worker = -1; // -1: the reader
        FilmThread thread;
    };
    Thread threads[1 + kWorkers];

    // The console closes every file when it is suspended: once more from the same place. The card may need a moment.
    static int Read(void* opaque, uint8_t* to, int bytes)
    {
        Decoder& d = *static_cast<Decoder*>(opaque);
        for (int tries = 0; tries < 30 && !d.stop.load(std::memory_order_acquire); ++tries)
        {
            if (tries > 0)
            {
                if (d.file >= 0)
                    sceIoClose(d.file);
                sceKernelDelayThread(100000u);
                d.file = sceIoOpen(d.path.c_str(), SCE_O_RDONLY, 0);
                ++d.reopened;
                if (d.file < 0 || sceIoLseek(d.file, d.at, SCE_SEEK_SET) != d.at)
                    continue;
            }
            const int got = d.file >= 0 ? sceIoRead(d.file, to, static_cast<SceSize>(bytes)) : -1;
            if (got >= 0)
            {
                d.at += got;
                return got;
            }
        }
        return 0;
    }
    static bool Seek(void* opaque, int64_t at)
    {
        Decoder& d = *static_cast<Decoder*>(opaque);
        if (sceIoLseek(d.file, at, SCE_SEEK_SET) != at)
            return false;
        d.at = at;
        return true;
    }
    static void Sleep(uint32_t micros) { sceKernelDelayThread(micros); }

    static int Run(SceSize, void* argp)
    {
        const Thread& t = **static_cast<Thread**>(argp);
        if (t.worker < 0)
            t.self->film.RunReader();
        else
            t.self->film.RunWorker(t.worker);
        return sceKernelExitThread(0);
    }

    bool later = false; // what went wrong lay not with the film itself: another time it may open
    // The file, its decoder and the threads, which do not run yet. Null, or what went wrong; the same for the next two.
    const char* Open(const char* name, int soundTrack, int workers)
    {
        later = false;
        path = name;
        SceIoStat stat = {};
        if (sceIoGetstat(name, &stat) < 0)
            return "is not there";
        later = true;
        if (!HeapHasRoom(BinkPipeline::kPacketBytes + 3u * 1024u * 1024u, "film"))
            return "no memory";
        file = sceIoOpen(name, SCE_O_RDONLY, 0);
        if (file < 0)
            return "cannot be read";
        BinkPipeline::Host host;
        host.opaque = this;
        host.read = Read;
        host.seek = Seek;
        host.size = static_cast<int64_t>(stat.st_size);
        host.micros = platform::GetProcessTimeMicros;
        host.sleep = Sleep;
        if (const char* wrong = film.Open(host, soundTrack, workers))
        {
            later = film.NoMemory() || file < 0; // the console closed it and did not open it again
            return wrong;
        }
        const int priority = sceKernelGetThreadCurrentPriority();
        for (int i = 0; i <= workers; ++i)
        {
            Thread& t = threads[i];
            t.self = this;
            t.worker = i - 1;
            // The reader sleeps most of the time and must be on time for the sound; the workers leave the rest its share
            if (!t.thread.Create(i == 0 ? "fuelgx_bink_read" : "fuelgx_bink_work", Run,
                                 i == 0 ? std::max(priority - 4, 64) : std::min(priority + 4, 191), 128 * 1024, SCE_KERNEL_CPU_MASK_USER_ALL))
            {
                FUELGX_LOG("FAIL film: thread %d of its decoder -> 0x%08X\n", i, static_cast<unsigned>(t.thread.id));
                return "no thread for it";
            }
        }
        return nullptr;
    }

    // As many as there is memory for, up to kPicturesWanted: last of all, whatever else the film needs must have its own by now.
    const char* TakePictures(int workers)
    {
        // Cached memory: a picture is built from the one before it, and reading what the graphics chip uses is slow
        uint8_t* memory[BinkPipeline::kMaxPictures] = {};
        const auto take = [&](int most) {
            while (pictureCount < most && pictures[pictureCount].Take(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, film.PictureBytes(), kPage, false))
            {
                memory[pictureCount] = static_cast<uint8_t*>(pictures[pictureCount].base);
                ++pictureCount;
            }
        };
        // Held meanwhile, not counted: the console gives more than sceKernelGetFreeMemorySize says, how much more is not known
        Block reserve;
        if (reserve.Take(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, kReserve, kPage, false))
            take(kPicturesWanted);
        reserve.Give(false);
        const int needed = std::min(kPicturesNeeded, workers + 2);
        take(needed);
        if (pictureCount < needed)
            return "no memory for its pictures";
        film.SetPictures(memory, pictureCount);
        return nullptr;
    }

    const char* Start()
    {
        for (Thread& t : threads)
            if (t.thread.id >= 0 && !t.thread.Start(&t))
                return "its threads do not start";
        return nullptr;
    }

    void Stop()
    {
        stop.store(true, std::memory_order_release);
        film.Stop();
    }
    ~Decoder()
    {
        Stop();
        for (Thread& t : threads)
            t.thread.End();
        if (file >= 0)
            sceIoClose(file);
        for (Block& b : pictures)
            b.Give(false);
    }
};

} // namespace

struct FilmPlayer::Impl
{
    Decoder decoder;
    Block screens[2]; // the one shown and the next one
    int screen = 0;
    uint16_t slot = kNoTextureSlot;

    float volume = 1.0f;
    FilmThread thread; // for the sound
    int port = -1;     // the same
    std::atomic<bool> started{false}, stop{false}, soundOver{false};
    std::atomic<int> soundError{0};
    std::atomic<uint32_t> heard{0u}, blocks{0u}, gaps{0u}; // sound frames, blocks, blocks that came too late
    std::atomic<uint64_t> blockAt{0u};
    int16_t pcm[2][kGrain * 2u] = {};

    FilmClock clock;
    FilmLag lag;
    bool tooSlow = false;
    int64_t shown = -1;
    uint32_t left = 0u; // pictures that were left out
    uint64_t openedUs = 0u, startedUs = 0u, stepUs = 0u, newsUs = 0u, longestUs = 0u, copyUs = 0u;

    static int SoundMain(SceSize, void* argp)
    {
        (*static_cast<Impl**>(argp))->Sound();
        return sceKernelExitThread(0);
    }

    // Thread and port, before the pictures take the memory. Its own port beside that of the game's mixer, which goes on with silence.
    bool OpenSound(bool refuse)
    {
        const int rate = static_cast<int>(decoder.film.SoundRate());
        if (refuse)
            thread.id = SCE_KERNEL_ERROR_NO_FREE_PHYSICAL_PAGE;
        else
            thread.Create("fuelgx_bink_sound", SoundMain, std::max(sceKernelGetThreadCurrentPriority() - 8, 64), 32 * 1024, 0);
        if (thread.id < 0)
        {
            soundError = thread.id;
            FUELGX_LOG("FAIL film: no thread for its sound -> 0x%08X\n", static_cast<unsigned>(thread.id));
            return false;
        }
        for (const SceAudioOutPortType type : {SCE_AUDIO_OUT_PORT_TYPE_MAIN, SCE_AUDIO_OUT_PORT_TYPE_BGM})
            if (port < 0 && (rate == 48000 || type == SCE_AUDIO_OUT_PORT_TYPE_BGM))
                port = sceAudioOutOpenPort(type, static_cast<int>(kGrain), rate, SCE_AUDIO_OUT_MODE_STEREO);
        if (port < 0)
        {
            soundError = port;
            FUELGX_LOG("FAIL film: no port for its sound -> 0x%08X\n", static_cast<unsigned>(port));
            return false;
        }
        return true;
    }
    void WithoutSound() // the pictures go on
    {
        decoder.film.DropSound();
        soundOver.store(true, std::memory_order_release);
    }

    void Sound()
    {
        while (!stop.load(std::memory_order_acquire) && !started.load(std::memory_order_acquire))
            sceKernelDelayThread(1000u);
        for (int turn = 0; !stop.load(std::memory_order_acquire) && !decoder.film.SoundOver(); turn ^= 1)
        {
            int16_t* to = pcm[turn];
            const uint32_t n = decoder.film.TakeSound(to, kGrain);
            std::memset(to + n * 2u, 0, (kGrain - n) * 4u);
            for (uint32_t i = 0u; i < n * 2u; ++i)
                to[i] = static_cast<int16_t>(static_cast<float>(to[i]) * volume);
            if (n < kGrain && !decoder.film.SoundOver())
                ++gaps;
            const int rc = sceAudioOutOutput(port, to); // waits until the block before it is through
            if (rc < 0)
            {
                soundError = rc;
                sceKernelDelayThread(10000u);
            }
            heard.fetch_add(n, std::memory_order_release);
            blockAt.store(platform::GetProcessTimeMicros(), std::memory_order_release);
            ++blocks;
        }
        sceAudioOutOutput(port, nullptr); // until the last block is through
        soundOver.store(true, std::memory_order_release);
    }

    // Seconds of the film that have left the speaker, negative without sound.
    double SoundAt(uint64_t now) const
    {
        if (decoder.film.SoundRate() == 0u || soundOver.load(std::memory_order_acquire))
            return -1.0;
        const uint32_t frames = heard.load(std::memory_order_acquire);
        const uint64_t at = blockAt.load(std::memory_order_acquire);
        if (frames <= kGrain)
            return 0.0;
        const double block = static_cast<double>(kGrain) / decoder.film.SoundRate();
        // The block handed over last is about to begin
        return static_cast<double>(frames - kGrain) / decoder.film.SoundRate() +
               (now > at ? std::min(static_cast<double>(now - at) * 1e-6, block) : 0.0);
    }
};

// For tests: so many films after the first one of a start (the intro) open as if their memory was not to be had.
static tune::Tunable gFilmFail("filmfail", 0);
static tune::Tunable gFilmMute("filmmute", 0); // the same with the thread of their sound
// The films after the first one find only so many KiB of main memory free, 0: what there is.
static tune::Tunable gFilmRoom("filmroom", 0);
static Block gHeld; // the rest, until the film is over

FilmPlayer::FilmPlayer() = default;
FilmPlayer::~FilmPlayer() { Close(); }

FilmStart FilmPlayer::Open(const char* path, float volume, int soundTrack, bool withSoundOnly)
{
    Close();
    static int opened = 0;
    const int number = opened++;
    if (const int64_t more = static_cast<int64_t>(FreeMemory().size_user) - gFilmRoom.get() * 1024ll; number > 0 && gFilmRoom.get() > 0 && more > 0)
        if (!gHeld.Take(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, static_cast<uint32_t>(more), kPage, false))
            FUELGX_LOG("FAIL filmroom: %u KiB cannot be held\n", static_cast<unsigned>(more / 1024));
    LogMemory("before");
    impl_ = std::make_unique<Impl>();
    Impl& p = *impl_;
    p.volume = std::clamp(volume, 0.0f, 1.0f);
    const char* wrong = p.decoder.Open(path, soundTrack, kWorkers);
    bool later = p.decoder.later;
    const BinkPipeline& film = p.decoder.film;
    if (!wrong)
    {
        bool silent = film.SoundRefused();
        if (silent)
        {
            FUELGX_LOG("FAIL film %s: its sound does not open%s\n", path, film.NoMemory() ? ", no memory" : "");
            silent = film.NoMemory(); // else another time is no better
        }
        else if (film.SoundRate() > 0u && !p.OpenSound(number > 0 && number <= gFilmMute.get()))
        {
            silent = true;
            p.WithoutSound();
        }
        if (silent && withSoundOnly)
            wrong = "without its sound";
    }
    for (Block& screen : p.screens)
        if (!wrong && !screen.Take(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, film.PictureBytes(), kScreenUnit, true))
            wrong = "no graphics memory";
    if (!wrong)
    {
        TextureCreateDesc desc;
        desc.width = desc.height = 16u;
        p.slot = CreateTextureSlot(desc);
        if (p.slot == kNoTextureSlot)
            wrong = "no texture";
    }
    if (!wrong && number > 0 && number <= gFilmFail.get())
        wrong = "filmfail";
    if (!wrong)
        wrong = p.decoder.TakePictures(kWorkers);
    const SceKernelFreeMemorySizeInfo left = FreeMemory();
    if (!wrong)
        wrong = p.decoder.Start();
    if (!wrong && p.port >= 0 && !p.thread.Start(&p))
        wrong = "the thread of its sound does not start";
    if (wrong)
    {
        FUELGX_LOG("film %s: does not play %s(%s), skipped\n", path, later ? "now " : "", wrong);
        Close();
        return later ? FilmStart::NotNow : FilmStart::Never;
    }
    // Nothing else uses YUV; the films of the game are BT.601 with the range of television
    sceGxmSetYuvProfile(gxm::g_tt.ctx, 1u, SCE_GXM_YUV_PROFILE_BT601_STANDARD);
    p.openedUs = p.newsUs = p.stepUs = platform::GetProcessTimeMicros();
    FUELGX_LOG("film %s: Bink %ux%u, %.2f pictures/s, %d of them, sound %u Hz, %d pictures of memory, volume %d%%; free KiB with them: contiguous=%d user=%d\n", path,
               static_cast<unsigned>(film.Width()), static_cast<unsigned>(film.Height()), 1.0 / film.Period(), static_cast<int>(film.Total()),
               static_cast<unsigned>(film.SoundRate()), p.decoder.pictureCount, static_cast<int>(p.volume * 100.0f + 0.5f),
               left.size_phycont / 1024, left.size_user / 1024);
    return FilmStart::Plays;
}

bool FilmPlayer::Step()
{
    if (!impl_)
        return false;
    Impl& p = *impl_;
    BinkPipeline& film = p.decoder.film;
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT); // nobody touches the console during a film
    const uint64_t now = platform::GetProcessTimeMicros();
    const double dt = static_cast<double>(now - p.stepUs) * 1e-6;
    p.stepUs = now;
    const bool allDecoded = film.PicturesOver();
    const int64_t finished = film.Finished();
    if (!p.started.load(std::memory_order_relaxed))
    {
        const bool sound = p.soundOver || film.SoundRate() == 0u || film.SoundWaiting() >= static_cast<uint32_t>(kSoundAhead * film.SoundRate());
        const bool ready = (finished >= std::min<int64_t>(kPicturesAhead, p.decoder.pictureCount - 1) && sound) || allDecoded;
        if (!ready && !(finished > 0 && now - p.openedUs > kStartUs))
            return now - p.openedUs < kPatienceUs;
        if (finished == 0)
            return false; // nothing in it
        p.startedUs = now;
        p.started.store(true, std::memory_order_release);
        FUELGX_LOG("film starts after %u ms with %d pictures and %.2f s of sound\n", static_cast<unsigned>((now - p.openedUs) / 1000u),
                   static_cast<int>(finished), film.SoundRate() ? static_cast<double>(film.SoundWaiting()) / film.SoundRate() : 0.0);
    }
    else
        p.clock.Step(p.SoundAt(now), dt);

    const double time = p.clock.Time();
    if (!allDecoded && p.lag.TooSlow(time, film.Period(), finished, film.Total()))
    {
        p.tooSlow = true;
        return false;
    }
    const int64_t next = NextFilmPicture(time, film.Period(), p.shown, finished);
    if (next >= 0)
    {
        // The other one of the two is not on its way to the screen any more once the graphics chip has finished
        FinishSubmit();
        sceGxmFinish(gxm::g_tt.ctx);
        p.screen ^= 1;
        std::memcpy(p.screens[p.screen].base, film.Picture(next), film.PictureBytes());
        film.Shown(next);
        const uint64_t copied = platform::GetProcessTimeMicros();
        p.copyUs += copied - now;
        const int rc = gxm::TextureSlotInitLinear(p.slot, p.screens[p.screen].base, SCE_GXM_TEXTURE_FORMAT_YUV420P3_CSC1, film.Width(),
                                                  film.Height());
        if (rc < 0)
        {
            FUELGX_LOG("film: no texture (0x%08X)\n", static_cast<unsigned>(rc));
            return false;
        }
        p.left += static_cast<uint32_t>(next - p.shown - 1);
        if (p.shown >= 0)
            p.longestUs = std::max(p.longestUs, now - p.newsUs);
        p.shown = next;
        p.newsUs = now;
        return true;
    }
    if (allDecoded && p.shown + 1 >= finished &&
        (time > static_cast<double>(finished) * film.Period() + 0.5 || (p.soundOver && time >= static_cast<double>(finished) * film.Period())))
        return false;
    return now - p.newsUs < kPatienceUs;
}

void FilmPlayer::Draw(Renderer* r, const EngineMaterial* solid, float light)
{
    if (impl_ && impl_->shown >= 0)
        DrawQuad(r, solid, impl_->slot, impl_->decoder.film.Width(), impl_->decoder.film.Height(), light);
}

float FilmPlayer::Seconds() const { return impl_ ? static_cast<float>(impl_->clock.Time()) : 0.0f; }
bool FilmPlayer::TooSlow() const { return impl_ && impl_->tooSlow; }

void FilmPlayer::Close()
{
    if (!impl_)
        return;
    Impl& p = *impl_;
    FinishSubmit();
    sceGxmFinish(gxm::g_tt.ctx);
    p.stop.store(true, std::memory_order_release);
    p.decoder.Stop();
    p.thread.End();
    if (p.port >= 0)
        sceAudioOutReleasePort(p.port);
    if (p.slot != kNoTextureSlot)
    {
        gxm::g_tt.owner->ReleaseTextureSlot(p.slot);
        FlushReleasedTextures();
    }
    for (Block& screen : p.screens)
        screen.Give(true);
    if (p.shown >= 0)
    {
        const BinkPipeline::WorkTimes t = p.decoder.film.Times();
        FUELGX_LOG("film over%s: %u pictures decoded, %u of them damaged, %u left out, work ms median %.1f p95 %.1f longest %.1f for %d threads and "
                   "%.1f of film; copy %u us; latest %d ms late, longest stand %u ms; sound %u blocks, %u too late, error 0x%08X; reopened %u\n",
                   p.tooSlow ? ", THE CONSOLE IS TOO SLOW FOR IT" : "", static_cast<unsigned>(t.pictures), static_cast<unsigned>(t.damaged),
                   static_cast<unsigned>(p.left), static_cast<double>(t.Within(0.5f)), static_cast<double>(t.Within(0.95f)), 1e-3 * static_cast<double>(t.longestUs), kWorkers,
                   p.decoder.film.Period() * 1e3, static_cast<unsigned>(p.copyUs / static_cast<uint64_t>(p.shown + 1)),
                   static_cast<int>(p.lag.Worst() * 1e3), static_cast<unsigned>(p.longestUs / 1000u), static_cast<unsigned>(p.blocks.load()),
                   static_cast<unsigned>(p.gaps.load()), static_cast<unsigned>(p.soundError.load()), static_cast<unsigned>(p.decoder.reopened));
    }
    impl_.reset();
    LogMemory("after");
    gHeld.Give(false);
}

void MeasureBinkFilm(const char* path, int workers, int pictures)
{
    const auto d = std::make_unique<Decoder>();
    workers = std::clamp(workers, 1, kWorkers);
    const char* wrong = d->Open(path, 0, workers);
    wrong = wrong ? wrong : d->TakePictures(workers);
    wrong = wrong ? wrong : d->Start();
    if (wrong)
    {
        FUELGX_LOG("FILMSPEED %s: %s\n", path, wrong);
        return;
    }
    d->film.DropSound();
    const uint64_t from = platform::GetProcessTimeMicros();
    uint64_t last = from, second[30] = {}; // when the last thirty pictures were done
    uint64_t slowest = 0u;                 // time for thirty in a row
    int64_t done = 0;
    while (done < pictures && !(d->film.PicturesOver() && done == d->film.Finished()))
    {
        const int64_t finished = d->film.Finished();
        if (finished == done)
        {
            sceKernelDelayThread(500u);
            continue;
        }
        const uint64_t now = platform::GetProcessTimeMicros();
        for (; done < finished; ++done)
        {
            uint64_t& old = second[done % 30];
            slowest = done >= 30 ? std::max(slowest, now - old) : slowest;
            old = now;
        }
        last = now;
        d->film.Shown(done - 1);
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
    }
    const BinkPipeline::WorkTimes t = d->film.Times();
    FUELGX_LOG("FILMSPEED %s: %d threads, %d pictures, %.1f ms a picture (the film has %.1f), slowest second %.1f; work ms median %.1f p95 %.1f "
               "longest %.1f\n",
               path, workers, static_cast<int>(done), 1e-3 * static_cast<double>(last - from) / static_cast<double>(std::max<int64_t>(done, 1)),
               d->film.Period() * 1e3, 1e-3 * static_cast<double>(slowest) / 30.0, static_cast<double>(t.Within(0.5f)),
               static_cast<double>(t.Within(0.95f)), 1e-3 * static_cast<double>(t.longestUs));
}

} // namespace fuelgx

#else // without FFmpeg the game goes on without films

#include "gxm_internal.h"

namespace fuelgx
{

struct FilmPlayer::Impl
{
};

FilmPlayer::FilmPlayer() = default;
FilmPlayer::~FilmPlayer() = default;
FilmStart FilmPlayer::Open(const char* path, float, int, bool)
{
    FUELGX_LOG("film %s: this program was built without the decoder (tools/build_ffmpeg_vita.sh), skipped\n", path);
    return FilmStart::Never;
}
bool FilmPlayer::Step() { return false; }
void FilmPlayer::Draw(Renderer*, const EngineMaterial*, float) {}
void FilmPlayer::Close() {}
float FilmPlayer::Seconds() const { return 0.0f; }
bool FilmPlayer::TooSlow() const { return false; }

} // namespace fuelgx

#endif
#endif // __vita__
