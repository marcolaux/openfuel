#include <fuelgx/heap_room.h>
#include <fuelgx/load_turn.h>
#include <fuelgx/sound_bank.h>

#include <vector>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include <fuelgx/perf_probe.h>
#endif

namespace fuelgx
{
namespace
{

constexpr int kQueueSize = 512; // Power of two above SoundBank::kMaxSamples

enum SampleState : uint32_t
{
    kSampleQueued,
    kSampleReady,
    kSampleSkipped, // Nobody wanted it any more when its turn came
    kSampleFailed,
};

struct Sample
{
    SoundRef sound;                 // linkId 0 = free
    bool exact = false;             // PCM instead of ADPCM
    uint32_t users = 0u;            // Atomic: the loader looks at it
    uint32_t state = kSampleQueued; // Atomic; the loader owns the data while queued
    uint32_t frames = 0u;
    std::vector<int16_t> pcm;
    std::vector<uint8_t> adpcm;     // Stereo: the left side, then the right
};

uint32_t Load(const uint32_t& v) { return __atomic_load_n(&v, __ATOMIC_ACQUIRE); }
void Store(uint32_t* v, uint32_t x) { __atomic_store_n(v, x, __ATOMIC_RELEASE); }

uint32_t AdpcmBytes(uint32_t frames)
{
    return (frames + kXboxAdpcmSamplesPerBlock - 1u) / kXboxAdpcmSamplesPerBlock * kXboxAdpcmMonoBlockBytes;
}

// One side of interleaved PCM. Behind the end the last sample goes on.
// `step`: the encoder's state, carried over when a sample comes in pieces of whole blocks.
void EncodeAdpcm(const int16_t* pcm, uint32_t frames, uint32_t channels, uint8_t* out, int* step)
{
    for (uint32_t at = 0u; at < frames; at += kXboxAdpcmSamplesPerBlock, out += kXboxAdpcmMonoBlockBytes)
    {
        int16_t in[kXboxAdpcmSamplesPerBlock];
        for (uint32_t i = 0u; i < kXboxAdpcmSamplesPerBlock; ++i)
            in[i] = pcm[(at + i < frames ? at + i : frames - 1u) * channels];
        EncodeXboxImaAdpcmMonoBlock(in, out, step);
    }
}

} // namespace

struct SoundBank::Impl
{
    Sample samples[kMaxSamples];

    // From the game to the loader
    int16_t queue[kQueueSize];
    uint32_t queueHead = 0u, queueTail = 0u;
    StreamArchiveFile file; // The loader's own: reading moves the position
#ifdef __vita__
    SceUID thread = -1, wake = -1;
    uint32_t quit = 0u;
#endif

    // A sample at a place of its own in the file: read and packed in pieces, so a long one needs no buffer of its size.
    bool LoadInPieces(Sample* s, uint32_t channels)
    {
        constexpr uint32_t kBlocks = 256u, kPiece = kBlocks * kXboxAdpcmSamplesPerBlock;
        s->frames = s->sound.bytes / (2u * channels);
        if (s->frames == 0u || s->exact)
            return false;
        const uint32_t side = AdpcmBytes(s->frames);
        s->adpcm.resize(side * channels);
        std::vector<int16_t> pcm(kPiece * channels);
        int step[2] = {};
        for (uint32_t at = 0u; at < s->frames; at += kPiece)
        {
            const uint32_t n = s->frames - at < kPiece ? s->frames - at : kPiece;
            if (!file.ReadAt(s->sound.fileOffset + static_cast<uint64_t>(at) * 2u * channels, pcm.data(), n * 2u * channels))
                return false;
            for (uint32_t c = 0u; c < channels; ++c)
                EncodeAdpcm(pcm.data() + c, n, channels,
                            s->adpcm.data() + c * side + at / kXboxAdpcmSamplesPerBlock * kXboxAdpcmMonoBlockBytes, &step[c]);
        }
        return true;
    }

    void LoadSample(Sample* s)
    {
        if (Load(s->users) == 0u)
        {
            Store(&s->state, kSampleSkipped);
            return;
        }
        if (!HeapHasRoom(s->sound.bytes != 0u ? 2u * s->sound.bytes : 512u * 1024u, "sound"))
        {
            Store(&s->state, kSampleSkipped); // the next Sweep asks again
            return;
        }
        if (!file.IsOpen() || file.Path() != s->sound.archivePath)
        {
            file.Close();
            file.Open(s->sound.archivePath);
        }
        std::vector<uint8_t> body;
        uint32_t cls = 0u;
        const bool stereo = (s->sound.flags & kSoundZFlagStereo) != 0u;
        const uint32_t channels = stereo ? 2u : 1u;
        if (s->sound.fileOffset != 0u)
        {
            Store(&s->state, (s->sound.flags & kSoundZFlag16Bit) && LoadInPieces(s, channels) ? kSampleReady : kSampleFailed);
            return;
        }
        if (!(s->sound.flags & kSoundZFlag16Bit) || (stereo && s->exact) ||
            !ReadStreamedObjectBody(file, *s->sound.index, s->sound.linkId, &cls, &body) || cls != kClassCrcSoundZ ||
            body.size() < 2u * channels || (s->sound.bytes != 0u && body.size() != s->sound.bytes))
        {
            Store(&s->state, kSampleFailed);
            return;
        }
        s->frames = static_cast<uint32_t>(body.size() / (2u * channels));
        const int16_t* pcm = reinterpret_cast<const int16_t*>(body.data());
        if (s->exact)
        {
            s->pcm.assign(pcm, pcm + s->frames);
        }
        else
        {
            const uint32_t side = AdpcmBytes(s->frames);
            s->adpcm.resize(side * channels);
            for (uint32_t c = 0u; c < channels; ++c)
            {
                int step = 0;
                EncodeAdpcm(pcm + c, s->frames, channels, s->adpcm.data() + c * side, &step);
            }
        }
        Store(&s->state, kSampleReady);
    }

    void RunQueue()
    {
        while (queueHead != Load(queueTail))
        {
            LoadSample(&samples[queue[queueHead % kQueueSize]]);
            Store(&queueHead, queueHead + 1u);
        }
    }

    void Request(int sample)
    {
        Store(&samples[sample].state, kSampleQueued);
        queue[queueTail % kQueueSize] = static_cast<int16_t>(sample);
        Store(&queueTail, queueTail + 1u);
#ifdef __vita__
        sceKernelSignalSema(wake, 1);
#endif
    }

#ifdef __vita__
    static int LoaderMain(SceSize, void* argument)
    {
        Impl* self = *static_cast<Impl**>(argument);
        while (sceKernelWaitSema(self->wake, 1, nullptr) >= 0 && !Load(self->quit))
            self->RunQueue();
        return 0;
    }
#endif
};

SoundBank::SoundBank() : impl_(new Impl()) {}
SoundBank::~SoundBank() { Stop(); }

bool SoundBank::Start()
{
#ifdef __vita__
    Impl& s = *impl_;
    s.wake = sceKernelCreateSema("fuelgx_sound_wake", 0, 0, kQueueSize, nullptr);
    if (s.wake < 0)
        return false;
    // Below the game and the audio, like the ground workers.
    s.thread = sceKernelCreateThread("fuelgx_sound", Impl::LoaderMain, fuelgx::load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) + 7, 64 * 1024,
                                     0, 0, nullptr);
    fuelgx::perf::PlaceWorker(s.thread, "soundload");
    Impl* self = &s;
    return s.thread >= 0 && sceKernelStartThread(s.thread, sizeof(self), &self) >= 0;
#else
    return true;
#endif
}

void SoundBank::Stop()
{
#ifdef __vita__
    Impl& s = *impl_;
    Store(&s.quit, 1u);
    if (s.thread >= 0)
    {
        sceKernelSignalSema(s.wake, 1);
        sceKernelWaitThreadEnd(s.thread, nullptr, nullptr);
        sceKernelDeleteThread(s.thread);
    }
    if (s.wake >= 0)
        sceKernelDeleteSema(s.wake);
    s.thread = s.wake = -1;
#endif
}

int SoundBank::Acquire(const SoundRef& sound, bool exact)
{
    Impl& s = *impl_;
    if (sound.linkId == 0u || !sound.archivePath || (!sound.index && sound.fileOffset == 0u))
        return -1;
    int free = -1;
    for (int i = 0; i < kMaxSamples; ++i)
    {
        const Sample& sample = s.samples[i];
        if (sample.sound.linkId == sound.linkId && (sample.exact || !exact))
        {
            AddUser(i);
            return i;
        }
        if (free < 0 && sample.sound.linkId == 0u)
            free = i;
    }
    if (free < 0)
        return -1;
    s.samples[free].sound = sound;
    s.samples[free].exact = exact;
    Store(&s.samples[free].users, 1u);
    s.Request(free);
    return free;
}

void SoundBank::AddUser(int sample) { __atomic_add_fetch(&impl_->samples[sample].users, 1u, __ATOMIC_ACQ_REL); }
void SoundBank::Release(int sample) { __atomic_sub_fetch(&impl_->samples[sample].users, 1u, __ATOMIC_ACQ_REL); }

void SoundBank::Sweep()
{
    Impl& s = *impl_;
    for (int i = 0; i < kMaxSamples; ++i)
    {
        Sample& sample = s.samples[i];
        if (sample.sound.linkId == 0u)
            continue;
        const uint32_t state = Load(sample.state);
        if (sample.users != 0u)
        {
            if (state == kSampleSkipped)
                s.Request(i);
            continue;
        }
        if (state == kSampleQueued)
            continue;
        std::vector<int16_t>().swap(sample.pcm);
        std::vector<uint8_t>().swap(sample.adpcm);
        sample.frames = 0u;
        sample.sound = SoundRef();
    }
}

void SoundBank::LoadNow()
{
#ifndef __vita__
    impl_->RunQueue();
#endif
}

bool SoundBank::Ready(int sample) const { return sample >= 0 && Load(impl_->samples[sample].state) == kSampleReady; }

bool SoundBank::Looping(int sample) const
{
    return sample >= 0 && (impl_->samples[sample].sound.flags & kSoundZFlagLooping) != 0u;
}

bool SoundBank::Stereo(int sample) const
{
    return sample >= 0 && (impl_->samples[sample].sound.flags & kSoundZFlagStereo) != 0u;
}

float SoundBank::Seconds(int sample) const
{
    if (!Ready(sample))
        return 0.0f;
    const Sample& s = impl_->samples[sample];
    return static_cast<float>(s.frames) / static_cast<float>(s.sound.sampleRate);
}

VoiceId SoundBank::Play(AudioMixer::Batch& batch, int sample, bool loop, float gain, float pitch, float pan,
                        VoiceId* right) const
{
    if (right)
        *right = kInvalidVoiceId;
    if (!Ready(sample))
        return kInvalidVoiceId;
    const Sample& s = impl_->samples[sample];
    if (!s.pcm.empty())
        return batch.Play(s.pcm.data(), nullptr, s.frames, s.sound.sampleRate, loop, gain, pitch, pan);
    if (!Stereo(sample))
        return batch.Play(nullptr, s.adpcm.data(), s.frames, s.sound.sampleRate, loop, gain, pitch, pan);
    // Both start in the same block and step alike, so they stay together.
    const VoiceId other = batch.Play(nullptr, s.adpcm.data() + s.adpcm.size() / 2u, s.frames, s.sound.sampleRate, loop,
                                     gain, pitch, 1.0f);
    if (right)
        *right = other;
    return batch.Play(nullptr, s.adpcm.data(), s.frames, s.sound.sampleRate, loop, gain, pitch, -1.0f);
}

SoundBankStats SoundBank::Stats() const
{
    SoundBankStats out;
    for (const Sample& sample : impl_->samples)
    {
        if (sample.sound.linkId == 0u)
            continue;
        ++out.samples;
        const uint32_t state = Load(sample.state);
        out.loading += state == kSampleQueued ? 1u : 0u;
        out.failed += state == kSampleFailed ? 1u : 0u;
        if (state == kSampleReady)
        {
            out.pcmBytes += static_cast<uint32_t>(sample.pcm.size() * 2u);
            out.adpcmBytes += static_cast<uint32_t>(sample.adpcm.size());
        }
    }
    return out;
}

} // namespace fuelgx
