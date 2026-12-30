#include <fuelgx/card_priority.h>
#include <fuelgx/load_turn.h>
#include <fuelgx/game_music.h>
#include <fuelgx/music_store.h>
#include <fuelgx/tunable.h>

#include <fuelgx/dpc_mesh.h>

#include <atomic>
#include <stdio.h>
#include <string.h>

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/kernel/threadmgr.h>
#include <fuelgx/io_probe.h>
#include <fuelgx/perf_probe.h>
#else
#include <mutex>
#endif

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// Sequencer
// ---------------------------------------------------------------------------------------------------------

void MusicSequencer::Start(const WavCueTable* cues, uint32_t totalFrames, bool loop)
{
    cues_ = cues;
    loop_ = loop;
    start_ = position_ = 0u;
    length_ = left_ = totalFrames;
    marker_ = passed_ = 0;
}

void MusicSequencer::Queue(const MusicSection& section, bool clear)
{
    if (clear)
        queued_ = 0;
    if (queued_ < kMaxQueue)
        queue_[queued_++] = section;
}

bool MusicSequencer::Next(uint32_t want, uint32_t* at, uint32_t* frames)
{
    if (length_ == 0u || (left_ == 0u && !loop_))
        return false;
    const uint32_t piece = left_ < want ? left_ : want;
    const int count = cues_ ? static_cast<int>(cues_->markers.size()) : 0;
    for (; marker_ < count && cues_->markers[marker_].sampleFrame <= position_ + piece; ++marker_)
    {
        const WavCueMarker& marker = cues_->markers[marker_];
        const uint32_t before = marker.sampleFrame > position_ ? marker.sampleFrame - position_ : 0u;
        ++passed_;
        bool now = queued_ > 0;
        if (now && queue_[0].when == MusicSwitch::Bar)
        {
            now = passed_ >= 4 && marker.nameCrc != DpcNameId("NOD");
            if (passed_ >= 4 && !now)
                passed_ = 0;
        }
        else if (now && queue_[0].when == MusicSwitch::End)
        {
            now = before == left_;
        }
        if (passed_ >= 4)
            passed_ = 0;
        while (now && queued_ > 0)
        {
            const MusicSection next = queue_[0];
            memmove(queue_, queue_ + 1, static_cast<size_t>(--queued_) * sizeof(queue_[0]));
            const int first = cues_->Find(next.startCrc);
            const int last = first < 0 ? -1 : cues_->Find(next.endCrc, first + 1);
            if (last < 0 || cues_->markers[last].sampleFrame == cues_->markers[first].sampleFrame)
                continue; // The file has no such section
            *at = position_;
            *frames = before;
            start_ = position_ = cues_->markers[first].sampleFrame;
            length_ = left_ = cues_->markers[last].sampleFrame - start_;
            marker_ = first + 1;
            passed_ = 0;
            return true;
        }
    }
    *at = position_;
    *frames = piece;
    position_ += piece;
    left_ -= piece;
    if (left_ == 0u && loop_)
    {
        position_ = start_;
        left_ = length_;
    }
    return true;
}

int PlanMusicPages(MusicSequencer sequencer, const WavHeaderInfo& info, int* pages, int most)
{
    int count = 0;
    if (info.samplesPerBlock == 0u)
        return 0;
    for (int idle = 0; idle < 200 && count < most; ++idle) // a loop that is wholly there gives nothing new
    {
        uint32_t at = 0u, frames = 0u;
        if (!sequencer.Next(8192u, &at, &frames))
            break;
        if (frames == 0u)
            continue;
        const uint32_t from = at / info.samplesPerBlock * info.blockAlign;
        const uint32_t last = ((at + frames - 1u) / info.samplesPerBlock + 1u) * info.blockAlign - 1u;
        for (int page = static_cast<int>(from / MusicStore::kPageBytes);
             page <= static_cast<int>(last / MusicStore::kPageBytes) && count < most; ++page)
        {
            bool known = false;
            for (int i = count - 1; i >= 0 && !known; --i)
                known = pages[i] == page;
            if (known)
                continue;
            pages[count++] = page;
            idle = 0;
        }
    }
    return count;
}

// ---------------------------------------------------------------------------------------------------------
// Player
// ---------------------------------------------------------------------------------------------------------

// 1: the file is read 16 s ahead by a thread of its own. 0: the thread that feeds the mixer reads it, half a second ahead.
static tune::Tunable gMusicStore("musicstore", 1);

// A file that is only read at given places.
class CardFile
{
public:
    ~CardFile() { Close(); }
#ifdef __vita__
    bool Open(const char* path) { return Close(), (fd_ = sceIoOpen(path, SCE_O_RDONLY, 0)) >= 0; }
    void Close()
    {
        if (fd_ >= 0)
            sceIoClose(fd_);
        fd_ = -1;
    }
    bool Read(uint32_t offset, uint8_t* to, uint32_t bytes)
    {
        for (uint32_t done = 0u; done < bytes;)
        {
            const int got = fd_ < 0 ? -1 : ioprobe::Timed(ioprobe::kMusic, ioprobe::kRead, "music stream", [&] {
                return sceIoPread(fd_, to + done, bytes - done, static_cast<SceOff>(offset) + done);
            });
            if (got <= 0)
                return false;
            done += static_cast<uint32_t>(got);
        }
        return true;
    }

private:
    SceUID fd_ = -1;
#else
    bool Open(const char* path) { return Close(), (file_ = fopen(path, "rb")) != nullptr; }
    void Close()
    {
        if (file_)
            fclose(file_);
        file_ = nullptr;
    }
    bool Read(uint32_t offset, uint8_t* to, uint32_t bytes)
    {
        return file_ && fseek(file_, static_cast<long>(offset), SEEK_SET) == 0 && fread(to, 1u, bytes, file_) == bytes;
    }

private:
    FILE* file_ = nullptr;
#endif
};

struct MusicPlayer::Impl
{
    static constexpr uint32_t kPiece = 1024u;

    AudioMixer* mixer = nullptr;
    std::string directory;
    MusicRing ring;

    // Shared, under the lock
    MusicSequencer sequencer;
    char file[64] = {};      // Empty: silence
    uint32_t request = 0u;   // Counts Start and Stop
    bool playing = false;
    MusicStore store;
    std::string storePath; // Of the file it holds
    uint32_t storeAt = 0u; // Where the sound begins in it
    bool planOld = false;  // The queue changed
    std::atomic<uint32_t> jumps{0u}, misses{0u}, lowest{0u}, rate{0u};

    // The thread's that feeds the mixer
    WavStream stream;
    uint32_t served = 0u;
    int16_t piece[kPiece * 2u];
    bool stored = false; // The stream comes out of the store
    bool full = false;   // It was full once in this file
    uint32_t untilPlan = 0u;

    // The filling thread's
    CardFile card;
    uint32_t cardFile = 0u; // MusicStore::File of what is open

    // The game's
    float fade = 0.0f, fadeLength = 0.0f; // Seconds left

#ifdef __vita__
    SceKernelLwMutexWork mutex = {};
    SceUID thread = -1, filler = -1;
    uint32_t quit = 0u;
    void Lock() { sceKernelLockLwMutex(&mutex, 1, nullptr); }
    void Unlock() { sceKernelUnlockLwMutex(&mutex, 1); }
#else
    std::mutex mutex;
    void Lock() { mutex.lock(); }
    void Unlock() { mutex.unlock(); }
#endif

    void Request(const char* name)
    {
        Lock();
        snprintf(file, sizeof(file), "%s", name);
        playing = name[0] != '\0';
        sequencer = MusicSequencer();
        ++request;
        Unlock();
        fade = 0.0f;
    }

    // Reads one page that is missing. False: nothing to do.
    bool Fill()
    {
        Lock();
        const uint32_t file = store.File();
        const bool other = file != cardFile;
        const std::string path = other ? storePath : std::string();
        const uint32_t begin = storeAt;
        uint8_t* to = nullptr;
        uint32_t offset = 0u, bytes = 0u;
        const int page = store.Next(&to, &offset, &bytes);
        Unlock();
        if (other)
        {
            cardFile = file;
            if (path.empty())
                card.Close();
            else
                card.Open(path.c_str());
        }
        if (page < 0)
            return false;
        const bool ok = card.Read(begin + offset, to, bytes);
        Lock();
        store.Done(page, file, ok);
        Unlock();
        return true;
    }

    // The stream asks for bytes. They are there, except at the beginning of a file and after a stall longer than the store.
    static uint32_t FromStore(void* user, uint32_t offset, uint8_t* to, uint32_t least, uint32_t most)
    {
        Impl& s = *static_cast<Impl*>(user);
        for (bool waited = false;; waited = true)
        {
            uint32_t got = 0u;
            s.Lock();
            const MusicStore::Result result = s.store.Read(offset, to, least, most, &got);
            const bool wanted = s.served == s.request;
            s.Unlock();
            if (result == MusicStore::Result::Read)
                return got;
            if (result == MusicStore::Result::Failed || !wanted)
                return 0u;
            if (!waited)
                s.misses.fetch_add(1u, std::memory_order_relaxed);
#ifdef __vita__
            if (__atomic_load_n(&s.quit, __ATOMIC_ACQUIRE))
                return 0u;
            sceKernelDelayThread(2000u);
#else
            s.Fill();
#endif
        }
    }

    void HoldFile(const std::string& path, uint32_t begin, uint32_t bytes) // under the lock
    {
        storePath = path;
        storeAt = begin;
        store.Reset(bytes);
        planOld = true;
    }

    void Plan()
    {
        Lock();
        const bool now = planOld || untilPlan == 0u;
        planOld = false;
        const MusicSequencer ahead = sequencer;
        Unlock();
        if (!now)
        {
            --untilPlan;
            return;
        }
        untilPlan = 7u; // pieces: every quarter of a second
        int pages[MusicStore::kPages];
        const int count = PlanMusicPages(ahead, stream.Info(), pages, MusicStore::kPages);
        const uint32_t second = stream.Info().sampleRate / stream.Info().samplesPerBlock * stream.Info().blockAlign;
        Lock();
        store.Plan(pages, count);
        const uint32_t there = store.Ahead();
        Unlock();
        full = full || (count > 0 && there >= static_cast<uint32_t>(count) * MusicStore::kPageBytes);
        const uint32_t ms = second ? static_cast<uint32_t>(uint64_t(there) * 1000u / second) : 0u, low = lowest.load();
        if (full && (low == 0u || ms < low))
            lowest.store(ms > 0u ? ms : 1u);
    }

    // True when something was done.
    bool Step()
    {
        Lock();
        const uint32_t wanted = request;
        char name[sizeof(file)];
        memcpy(name, file, sizeof(name));
        Unlock();
        if (wanted != served)
        {
            served = wanted;
            ring.Restart(0u);
            stream.Close();
            if (stored)
            {
                Lock();
                HoldFile(std::string(), 0u, 0u);
                Unlock();
            }
            stored = full = false;
            if (!name[0])
                return true;
            const std::string path = directory + "/" + name + ".wav";
            const bool open = stream.Open(path.c_str());
            stored = open && store.Ready() && gMusicStore.get() > 0;
            if (stored)
                stream.SetSource(FromStore, this);
            Lock();
            if (stored)
                HoldFile(path, stream.Info().dataOffset, stream.Info().dataBytes / stream.Info().blockAlign * stream.Info().blockAlign);
            if (wanted == request)
            {
                playing = open;
                if (open)
                    sequencer.Start(&stream.Cues(), stream.Info().totalFrames, true);
            }
            Unlock();
            if (open)
            {
                mixer->SetMusicStreamGain(1.0f);
                ring.Restart(stream.Info().sampleRate);
                rate.store(stream.Info().sampleRate, std::memory_order_relaxed);
            }
            return true;
        }
        if (!stream.IsOpen() || ring.Free() < kPiece)
            return false;
        if (stored)
            Plan();
        uint32_t at = 0u, frames = 0u;
        Lock();
        const bool more = wanted == request && sequencer.Next(kPiece, &at, &frames);
        Unlock();
        if (!more)
            return false;
        if (frames == 0u)
            return true;
        if (at != stream.CurrentSampleFrame())
        {
            stream.SeekToSampleFrame(at);
            jumps.fetch_add(1u, std::memory_order_relaxed);
        }
        const uint32_t got = stream.ReadStereoFrames(piece, frames);
        ring.Write(piece, got);
        if (got == frames)
            return true;
        // The card failed: silence, and Playing tells
        Lock();
        if (wanted == request)
            playing = false;
        Unlock();
        stream.Close();
        return false;
    }

#ifdef __vita__
    static int Main(SceSize, void* argument)
    {
        Impl* self = *static_cast<Impl**>(argument);
        while (!__atomic_load_n(&self->quit, __ATOMIC_ACQUIRE))
            if (!self->Step())
                sceKernelDelayThread(10000u);
        return 0;
    }
    static int FillMain(SceSize, void* argument)
    {
        Impl* self = *static_cast<Impl**>(argument);
        while (!__atomic_load_n(&self->quit, __ATOMIC_ACQUIRE))
            if (!self->Fill())
                sceKernelDelayThread(5000u);
        self->card.Close();
        return 0;
    }
#endif
};

MusicPlayer::MusicPlayer() : impl_(new Impl()) {}
MusicPlayer::~MusicPlayer() { Close(); }

bool MusicPlayer::Open(AudioMixer* mixer, const char* directory)
{
    Impl& s = *impl_;
    s.mixer = mixer;
    s.directory = directory;
    mixer->AttachMusic(&s.ring);
#ifdef __vita__
    if (sceKernelCreateLwMutex(&s.mutex, "fuelgx_music", 0, 0, nullptr) < 0)
        return false;
    // Just above the game: a few hundred microseconds every 32 ms, and most of that is waiting for the card
    s.thread = sceKernelCreateThread("fuelgx_music", Impl::Main, fuelgx::load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) - 1, 32 * 1024, 0, 0,
                                     nullptr);
    fuelgx::perf::PlaceWorker(s.thread, "music");
    card_priority::SetLevel(fuelgx::load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) - 1);
    Impl* self = &s;
    s.filler = sceKernelCreateThread("fuelgx_musicfill", Impl::FillMain,
                                     fuelgx::load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) - 1, 32 * 1024, 0, 0, nullptr);
    fuelgx::perf::PlaceWorker(s.filler, "musicfill");
    if (s.filler >= 0 && sceKernelStartThread(s.filler, sizeof(self), &self) >= 0)
    {
        s.Lock();
        s.store.Allocate(); // without a filler the music thread reads for itself
        s.Unlock();
    }
    return s.thread >= 0 && sceKernelStartThread(s.thread, sizeof(self), &self) >= 0;
#else
    s.store.Allocate();
    return true;
#endif
}

void MusicPlayer::Close()
{
    Impl& s = *impl_;
    if (!s.mixer)
        return;
#ifdef __vita__
    __atomic_store_n(&s.quit, 1u, __ATOMIC_RELEASE);
    if (s.thread >= 0)
    {
        sceKernelWaitThreadEnd(s.thread, nullptr, nullptr);
        sceKernelDeleteThread(s.thread);
        s.thread = -1;
    }
    if (s.filler >= 0)
    {
        sceKernelWaitThreadEnd(s.filler, nullptr, nullptr);
        sceKernelDeleteThread(s.filler);
        s.filler = -1;
    }
    sceKernelDeleteLwMutex(&s.mutex);
#endif
    s.mixer->AttachMusic(nullptr);
    s.mixer = nullptr;
    s.stream.Close();
}

void MusicPlayer::Start(const char* file)
{
    if (impl_->mixer)
        impl_->Request(file);
}

void MusicPlayer::Stop(float fadeSeconds)
{
    Impl& s = *impl_;
    if (!s.mixer || !Playing())
        return;
    if (fadeSeconds > 0.0f)
        s.fade = s.fadeLength = fadeSeconds;
    else
        s.Request("");
}

bool MusicPlayer::Playing() const
{
    Impl& s = *impl_;
    if (!s.mixer)
        return false;
    s.Lock();
    const bool playing = s.playing;
    s.Unlock();
    return playing;
}

void MusicPlayer::Queue(const MusicSection& section, bool clear)
{
    Impl& s = *impl_;
    if (!s.mixer)
        return;
    s.Lock();
    s.sequencer.Queue(section, clear);
    s.planOld = true;
    s.Unlock();
}

int MusicPlayer::Queued() const
{
    Impl& s = *impl_;
    if (!s.mixer)
        return 0;
    s.Lock();
    const int queued = s.sequencer.Queued();
    s.Unlock();
    return queued;
}

void MusicPlayer::Update(float dt)
{
    Impl& s = *impl_;
    if (!s.mixer || s.fade <= 0.0f)
        return;
    s.fade -= dt;
    if (s.fade > 0.0f)
    {
        s.mixer->SetMusicStreamGain(s.fade / s.fadeLength);
        return;
    }
    s.mixer->SetMusicStreamGain(0.0f);
    s.Request("");
}

void MusicPlayer::Pump()
{
#ifndef __vita__
    while (impl_->mixer && impl_->Step())
    {
    }
    while (impl_->mixer && impl_->Fill())
    {
    }
#endif
}

float MusicPlayer::SectionLeft() const
{
    Impl& s = *impl_;
    const uint32_t rate = s.rate.load(std::memory_order_relaxed);
    if (!s.mixer || rate == 0u)
        return 1.0e9f;
    s.Lock();
    const uint32_t left = s.playing ? s.sequencer.Left() : 0u;
    s.Unlock();
    return left > 0u ? static_cast<float>(left + s.ring.Filled()) / static_cast<float>(rate) : 1.0e9f;
}

const char* MusicPlayer::File() const { return impl_->file; }
uint32_t MusicPlayer::Jumps() const { return impl_->jumps.load(std::memory_order_relaxed); }
uint32_t MusicPlayer::StoreMisses() const { return impl_->misses.load(std::memory_order_relaxed); }
uint32_t MusicPlayer::StoreLowest() const { return impl_->lowest.load(std::memory_order_relaxed); }

// ---------------------------------------------------------------------------------------------------------
// Manager
// ---------------------------------------------------------------------------------------------------------

MusicRace MusicRaceOf(uint32_t rule, uint32_t mode, bool checkpoints, bool timeBonus)
{
    constexpr MusicRace kByMode[7] = {MusicRace::Career,  MusicRace::Raid,       MusicRace::KnockOut, MusicRace::OnTime,
                                      MusicRace::Circuit, MusicRace::Helicopter, MusicRace::Mixed};
    constexpr MusicRace kByRule[14] = {MusicRace::None,     MusicRace::Career,  MusicRace::Raid,   MusicRace::KnockOut,
                                       MusicRace::OnTime,   MusicRace::OnTime,  MusicRace::Circuit, MusicRace::Career,
                                       MusicRace::Circuit,  MusicRace::None,    MusicRace::None,   MusicRace::Helicopter,
                                       MusicRace::None,     MusicRace::Pursuit};
    const MusicRace race = rule == 9u ? (mode < 7u ? kByMode[mode] : MusicRace::None)
                                      : (rule < 14u ? kByRule[rule] : MusicRace::None);
    if (race != MusicRace::OnTime || !checkpoints)
        return race;
    return timeBonus ? MusicRace::CheckpointBonus : MusicRace::CheckpointTime;
}

int MusicLevel(const MusicSituation& s)
{
    if (s.finished)
        return 2;
    if (!s.running)
        return 0;
    const auto partLeft = [&](float part) { return s.length > 0.0f && s.remaining / s.length < part; };
    const bool lead = s.place < 4, target = s.target < 10.0f;
    bool action = false, extreme = false;
    switch (s.race)
    {
    case MusicRace::None:
        break;
    case MusicRace::OnTime:
    case MusicRace::CheckpointTime:
        action = s.offRoad || partLeft(0.4f) || s.timeLeft < 90.0f;
        extreme = s.remaining < 500.0f || s.timeLeft < 30.0f;
        break;
    case MusicRace::Helicopter:
        action = true;
        extreme = s.remaining < 500.0f;
        break;
    case MusicRace::Pursuit:
        action = true;
        extreme = s.rival < 75.0f || s.timeLeft < 30.0f;
        break;
    case MusicRace::Mixed:
    case MusicRace::Career:
        action = (lead && partLeft(0.3f)) || s.rival < 30.0f || s.offRoad || partLeft(0.07f);
        extreme = partLeft(0.2f) && s.remaining < 1000.0f && (partLeft(0.07f) || lead || target);
        break;
    case MusicRace::CheckpointBonus:
        action = s.offRoad || s.timeLeft < 30.0f;
        extreme = s.remaining < 500.0f || (partLeft(0.5f) && s.timeLeft < 7.0f);
        break;
    case MusicRace::KnockOut:
        action = true;
        extreme = s.place - 1 == s.racers || s.lastLeg;
        break;
    case MusicRace::Circuit:
        action = (lead && partLeft(0.3f)) || s.rival < 30.0f || s.offRoad;
        extreme = s.remaining < 500.0f && (lead || target);
        break;
    case MusicRace::Raid:
        action = (lead && partLeft(0.3f)) || s.rival < 30.0f || s.offRoad || partLeft(0.07f);
        extreme = s.lastLeg && s.remaining < 1000.0f && (lead || partLeft(0.07f) || target);
        break;
    }
    return extreme ? 2 : action ? 1 : 0;
}

void MusicManager::ParseTracks(const char* text, size_t size, std::vector<Track>* out)
{
    out->clear();
    const char* end = text + size;
    while (text < end)
    {
        const char* line = text;
        while (text < end && *text != '\n' && *text != '\r')
            ++text;
        char copy[128] = {}, file[64] = {};
        const size_t length = static_cast<size_t>(text - line);
        memcpy(copy, line, length < sizeof(copy) - 1u ? length : sizeof(copy) - 1u);
        unsigned variations = 0u;
        if (sscanf(copy, " AddMUSIC %63s %u", file, &variations) == 2 && variations > 0u && variations < 100u)
            out->push_back({file, static_cast<uint8_t>(variations)});
        while (text < end && (*text == '\n' || *text == '\r'))
            ++text;
    }
}

int MusicManager::Random(int from, int to)
{
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return from + static_cast<int>(random_ % static_cast<uint32_t>(to - from + 1));
}

void MusicManager::Restart(MusicOutput* out)
{
    out->Stop(0.5f);
    started_ = false;
    restart_ = 1.0f;
    level_ = wanted_ = -1;
}

void MusicManager::Loading(MusicOutput* out)
{
    MusicSituation s;
    s.moving = true;
    Start(out, s);
}

void MusicManager::Start(MusicOutput* out, const MusicSituation& s)
{
    out->Stop(0.0f);
    freeRide_ = false;
    sections_ = false;
    if (s.menu)
    {
        out->Start("MENU");
    }
    else if (s.race != MusicRace::None && !tracks_.empty())
    {
        const int before = track_;
        track_ = Random(0, static_cast<int>(tracks_.size()) - 1);
        while (varied_ && track_ == before && tracks_.size() > 1u)
            track_ = Random(0, static_cast<int>(tracks_.size()) - 1);
        out->Start(tracks_[static_cast<size_t>(track_)].file.c_str());
        sections_ = true;
    }
    else if (s.moving)
    {
        out->Start("TrackLoading");
    }
    else
    {
        out->Start("freeride");
        sections_ = freeRide_ = true;
    }
    started_ = out->Playing();
}

void MusicManager::QueueNext(MusicOutput* out, MusicSwitch when, bool clear)
{
    const int level = committed_ ? level_ : wanted_;
    char first[32], last[32];
    if (level == -1)
    {
        snprintf(first, sizeof(first), "intro");
        snprintf(last, sizeof(last), "introend");
    }
    else if (freeRide_)
    {
        if (variation_ < 0)
        {
            variation_ = Random(1, 6);
            while (varied_ && variation_ == song_)
                variation_ = Random(1, 6);
        }
        snprintf(first, sizeof(first), "%d", variation_);
        snprintf(last, sizeof(last), "%d", ++variation_);
        if (variation_ == 7)
            variation_ = 1;
    }
    else
    {
        if (level == 2)
        {
            snprintf(first, sizeof(first), "extremevar1");
        }
        else
        {
            // Never the same twice in a row
            const int count = tracks_[static_cast<size_t>(track_)].variations;
            int next = Random(1, count);
            while (next == variation_ && count > 1)
                next = Random(1, count);
            variation_ = next;
            snprintf(first, sizeof(first), level == 0 ? "standardvar%d" : "actionvar%d", next);
        }
        snprintf(last, sizeof(last), "%.24send", first);
    }
    out->Queue({DpcNameId(first), DpcNameId(last), when}, clear);
}

// The wanted level is the one that plays (0x004E6AC0).
void MusicManager::Commit()
{
    committed_ = true;
    hold_ = wanted_ == -1 ? 5.0f : 0.0f;
    level_ = wanted_;
}

// 0x004E6230
void MusicManager::Update(MusicOutput* out, const MusicSituation& situation, float dt)
{
    if (started_ && !out->Playing())
        Restart(out);
    if (!started_)
    {
        restart_ -= dt;
        if (restart_ >= 0.0f)
            return;
        Start(out, situation);
        if (!started_)
        {
            restart_ = 15.0f;
            return;
        }
    }
    if (!sections_)
        return;
    hold_ -= dt;
    evaluate_ -= dt;
    if (hold_ < 0.0f && evaluate_ < 0.0f)
    {
        evaluate_ = 0.2f;
        const int level = freeRide_ ? 0 : MusicLevel(situation);
        if (level != (committed_ ? level_ : wanted_))
        {
            const bool first = level_ == -1;
            hold_ = 1.0f;
            wanted_ = level;
            variation_ = -1;
            committed_ = false;
            QueueNext(out, first ? MusicSwitch::Immediate : MusicSwitch::Bar, true);
            for (int queued = out->Queued(); queued > 0 && queued < 4; ++queued)
                QueueNext(out, MusicSwitch::End, false);
            if (level == level_)
                Commit();
        }
    }
    // The first section has left the queue: the new level plays
    if (!committed_ && out->Queued() < 4)
        Commit();
    refill_ -= dt;
    if (refill_ < 0.0f)
    {
        refill_ = 0.25f;
        if (freeRide_ && committed_ && level_ >= 0 && variation_ > 0 && out->Playing())
            song_ = (variation_ + 10 - out->Queued()) % 6 + 1; // The queue ends with the one before `variation_`
        if (out->Queued() < 4)
            QueueNext(out, MusicSwitch::End, false);
    }
}

} // namespace fuelgx
