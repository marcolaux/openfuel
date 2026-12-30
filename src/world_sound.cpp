#include <fuelgx/world_sound.h>

#include <math.h>
#include <string.h>

namespace fuelgx
{
namespace
{

constexpr uint16_t kMono = kSoundZFlag16Bit, kLoop = kSoundZFlag16Bit | kSoundZFlagLooping;
constexpr uint16_t kStereo = kSoundZFlag16Bit | kSoundZFlagStereo;
constexpr uint32_t kSampleRate = 44100u; // All of them

struct Sample
{
    uint16_t key; // In the game's table of sounds
    uint32_t linkId;
    uint16_t flags;
};

enum : int
{
    kThunder = 0, // 4
    kStorm = 4,
    kRain = 5,    // Weak, strong
    kWind = 7,    // 4
    kInsects = 11, // Day, night
    kBirds = 13,  // 5
    kFrogs = 18,  // 4
    kNumber = 22,
    kGo,
    kCheckpoint,
    kLeave,
    kArrive,
    kSamples,
};

// 110 to 114 are in the table too, but the game never turns them up.
constexpr Sample kWorldSamples[kSamples] = {
    {99, 0x2D585A17u, kMono},  {100, 0xD016F8B1u, kMono}, {101, 0x5E8C8334u, kMono}, {102, 0x746D0AE5u, kMono},
    {103, 0x24C9DAC7u, kLoop}, {104, 0x0724680Bu, kLoop}, {105, 0xFA6ACAADu, kLoop}, {106, 0xE57DEAE4u, kLoop},
    {107, 0x18334842u, kLoop}, {108, 0x1A982E2Bu, kLoop}, {109, 0x43617186u, kLoop}, {115, 0x173E0310u, kLoop},
    {116, 0x98FAE742u, kLoop}, {117, 0xE370FB0Bu, kMono}, {118, 0x1E3E59ADu, kMono}, {119, 0x90A42228u, kMono},
    {120, 0xBA45ABF9u, kMono}, {121, 0x34DFD07Cu, kMono}, {122, 0x636CF8F6u, kMono}, {123, 0x422A91B8u, kMono},
    {124, 0xCCB0EA3Du, kMono}, {125, 0xE65163ECu, kMono}, {247, 0x8F3EFA56u, kStereo}, {248, 0x3844E71Fu, kStereo},
    {249, 0x4E00AE4Bu, kMono}, {250, 0x2888B0F8u, kMono}, {251, 0x63A1A1D9u, kMono},
};

// Things that are rarely there. Their samples come and go with them.
constexpr Sample kSmallTornado[2] = {{127, 0x63EB8487u, kLoop}, {129, 0x35718954u, kLoop}};
constexpr Sample kMotherTornado[2] = {{126, 0x6AF28191u, kLoop},
                                      {128, 0x148D4275u, static_cast<uint16_t>(kLoop | kSoundZFlagStereo)}};
constexpr Sample kHelicopter = {0, 0x1144EA5Du, kLoop};
constexpr Sample kF14 = {0, 0x4D7889EAu, kLoop};
constexpr Sample kFire = {0, 0xEFE65BEBu, kLoop};
constexpr uint32_t kPylonBreaks = 0xCEBBEDB4u; // the only one in stereo of those that objects play once

constexpr float kWindVolume = 1.0f, kRainVolume = 0.8f, kThunderVolume = 0.8f, kAnimalVolume = 0.2f;
constexpr float kFullWind = 27.0f;
constexpr float kCheckpointDuck = 0.15f;
constexpr int kLoops = 9;  // Wind, insects, rain, storm
constexpr int kAnimals = 9; // Birds, then frogs
constexpr int kBirdCount = 5;
constexpr int kOthers = 8; // Bolts and sounds of the race
constexpr int kHitVoices = 6;
constexpr int kHitSamples = 12;       // Held after their hit, the longest unused goes first
constexpr float kHitPatience = 0.5f;  // Seconds that a hit waits for its sample

float Clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

// Volume left at a speed; `atFull` is what remains from 30 m/s on.
float Damped(float speed, float atFull)
{
    return 1.0f - (1.0f - atFull) * (1.0f - Clamp01((30.0f - speed) / 29.0f));
}

float Animals(const WorldSoundInput& in) { return kAnimalVolume * Damped(in.speed, 0.0f); }

} // namespace

float SoundDaylight(float hour)
{
    if (hour < 12.0f)
        return Clamp01(hour - 5.5f);
    return Clamp01(18.5f - hour);
}

WorldSoundLevels ReadWorldSoundLevels(const WorldSoundInput& in)
{
    WorldSoundLevels out;
    const float height = Clamp01((in.listener.eye[1] - 2500.0f) * 0.0005f);
    const float wind = kWindVolume * Damped(in.speed, 0.0f);
    const float s = fmaxf(Clamp01(in.wind / kFullWind), 0.1f);
    if (s < 0.5f)
    {
        out.wind[0] = (1.0f - 2.0f * s) * wind;
        out.wind[1] = 2.0f * s * wind;
    }
    else
    {
        out.wind[1] = (1.0f - 2.0f * (s - 0.5f)) * wind;
        out.wind[2] = 2.0f * (s - 0.5f) * wind;
    }
    out.wind[3] = wind * height;

    if (height <= 0.0f && in.snow <= 0.0f)
    {
        const float day = SoundDaylight(in.hour);
        const float insects = Clamp01((1.0f - in.trees) * in.meadow * (1.0f - 10.0f * in.rain)) * Animals(in);
        out.insects[0] = insects * day;
        out.insects[1] = insects * (1.0f - day);
    }
    if (in.rain > 0.0f)
    {
        const float rain = kRainVolume * Damped(in.speed, 0.5f) * 0.5f, r = Clamp01(in.rain);
        out.rain[0] = rain * (1.0f - r);
        out.rain[1] = rain * r;
    }
    if (in.cloud >= 0.95f)
        out.thunder = kThunderVolume * Damped(in.speed, 0.7f) * Clamp01(2.0f * (in.cloud - 0.95f));
    return out;
}

struct WorldSoundSystem::Impl
{
    struct Voice
    {
        VoiceId id = kInvalidVoiceId, right = kInvalidVoiceId;
        float volume = 0.0f;
        bool placed = false;
        float at[3] = {};
        float full = 0.0f, range = 0.0f;
        float pitch = 1.0f;
    };
    struct Animal
    {
        Voice voice;
        float wait = -1.0f;    // Seconds to the next call, < 0 = to be drawn
        float blocked = 0.0f;  // Seconds until the call is over
    };
    // A sound that lasts as long as its thing is there
    struct Emitter
    {
        int sample = -1;
        Voice voice;
    };

    struct HitSample
    {
        uint32_t linkId = 0u;
        int sample = -1;
        uint32_t used = 0u; // Number of the last hit that used it
    };
    struct HitVoice
    {
        Voice voice;
        uint32_t object = 0u, linkId = 0u;
    };
    struct WaitingHit
    {
        WorldSoundInput::Hit hit;
        float left = 0.0f; // <= 0: the place is free
    };
    HitSample hitSamples[kHitSamples];
    HitVoice hitVoices[kHitVoices];
    WaitingHit waiting[WorldSoundInput::kMaxHits];
    uint32_t hitNumber = 0u;
    int nextHitVoice = 0;

    AudioMixer* mixer = nullptr;
    SoundBank* bank = nullptr;
    SoundArchive archive;
    int samples[kSamples];
    SoundListener listener;
    Voice loops[kLoops];
    Animal animals[kAnimals];
    Voice others[kOthers];
    int nextOther = 0;
    Emitter tornado[2], helicopter, f14, fires[WorldSoundInput::kMaxFires];
    bool mother = false;
    uint32_t random = 1u;
    int number = 0;
    bool counting = false;
    uint32_t gates = 0u;
    float duck = 1.0f;
    WorldSoundStats stats;

    Impl()
    {
        for (int& sample : samples)
            sample = -1;
    }

    float Random01()
    {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return static_cast<float>(random >> 8) / 16777216.0f;
    }

    int Acquire(const Sample& s)
    {
        return bank->Acquire({archive.path, archive.index, s.linkId, 0u, kSampleRate, s.flags}, false);
    }

    SoundPlace PlaceOf(const Voice& v) const
    {
        SoundPlace place;
        place.gain = 1.0f;
        if (v.placed)
            place = PlaceSound(listener, v.at, v.full, v.range);
        place.gain *= v.volume;
        return place;
    }

    void Start(AudioMixer::Batch& voices, Voice* v, int sample, bool loop)
    {
        if (sample < 0 || !bank->Ready(sample))
            return;
        const SoundPlace place = PlaceOf(*v);
        v->right = kInvalidVoiceId;
        v->id = bank->Play(voices, sample, loop, place.gain, v->pitch, place.pan, &v->right);
    }

    static void Halt(AudioMixer::Batch& voices, Voice* v)
    {
        voices.Stop(v->id);
        voices.Stop(v->right);
        v->id = v->right = kInvalidVoiceId;
    }

    void Set(AudioMixer::Batch& voices, const Voice& v, bool mute)
    {
        if (v.id == kInvalidVoiceId)
            return;
        const SoundPlace place = PlaceOf(v);
        const float gain = mute ? 0.0f : place.gain;
        if (v.right != kInvalidVoiceId)
        {
            voices.Set(v.id, gain, 1.0f, -1.0f);
            voices.Set(v.right, gain, 1.0f, 1.0f);
        }
        else
        {
            voices.Set(v.id, gain, v.pitch, place.pan);
        }
    }

    template <typename F> void ForEachVoice(F&& f)
    {
        for (Voice& v : loops)
            f(v);
        for (Animal& a : animals)
            f(a.voice);
        for (Voice& v : others)
            f(v);
        for (Emitter& e : tornado)
            f(e.voice);
        f(helicopter.voice);
        f(f14.voice);
        for (Emitter& e : fires)
            f(e.voice);
        for (HitVoice& h : hitVoices)
            f(h.voice);
    }

    // The sample of a hit sound, taken if need be. -1 when every place is in use.
    int HitSampleOf(const AudioMixer::Batch& voices, uint32_t linkId, bool* released)
    {
        HitSample* free = nullptr;
        for (HitSample& s : hitSamples)
        {
            if (s.linkId == linkId)
            {
                s.used = ++hitNumber;
                return s.sample;
            }
            bool playing = false;
            for (const HitVoice& h : hitVoices)
                playing = playing || (s.linkId != 0u && h.linkId == s.linkId && voices.Playing(h.voice.id));
            if (!playing && (!free || s.used < free->used))
                free = &s;
        }
        if (!free)
            return -1;
        if (free->sample >= 0)
        {
            bank->Release(free->sample);
            *released = true;
        }
        free->linkId = linkId;
        free->used = ++hitNumber;
        free->sample = bank->Acquire({archive.path, archive.index, linkId, 0u, kSampleRate,
                                      linkId == kPylonBreaks ? kStereo : kMono}, false);
        return free->sample;
    }

    // An object does not start anew while its sound still plays (0x00637120).
    void StepHits(AudioMixer::Batch& voices, const WorldSoundInput& in, float dt, bool* released)
    {
        for (int i = 0; i < in.expected; ++i)
            HitSampleOf(voices, in.expectedLinkId[i], released);
        for (int i = 0; i < in.hits; ++i)
        {
            for (WaitingHit& w : waiting)
                if (w.left <= 0.0f)
                {
                    w.hit = in.hit[i];
                    w.left = kHitPatience;
                    break;
                }
        }
        for (WaitingHit& w : waiting)
        {
            if (w.left <= 0.0f)
                continue;
            bool sounding = false;
            for (const HitVoice& h : hitVoices)
                sounding = sounding || (h.object == w.hit.object && voices.Playing(h.voice.id));
            const int sample = sounding ? -1 : HitSampleOf(voices, w.hit.soundLinkId, released);
            if (sounding || sample < 0 || !bank->Ready(sample))
            {
                w.left = sounding ? 0.0f : w.left - dt;
                continue;
            }
            w.left = 0.0f;
            for (int i = 0; i < kHitVoices && voices.Playing(hitVoices[nextHitVoice].voice.id); ++i)
                nextHitVoice = (nextHitVoice + 1) % kHitVoices;
            HitVoice& h = hitVoices[nextHitVoice];
            nextHitVoice = (nextHitVoice + 1) % kHitVoices;
            Halt(voices, &h.voice);
            h.object = w.hit.object;
            h.linkId = w.hit.soundLinkId;
            h.voice.placed = true;
            memcpy(h.voice.at, w.hit.at, sizeof(h.voice.at));
            const bool thrown = w.hit.thrown;
            h.voice.full = thrown ? WorldSoundInput::kThrownFull : WorldSoundInput::kHitFull * w.hit.scale;
            h.voice.range = thrown ? WorldSoundInput::kThrownRange : WorldSoundInput::kHitRange * w.hit.scale;
            h.voice.volume = w.hit.volume;
            h.voice.pitch = w.hit.pitch > 0.0f ? w.hit.pitch : thrown ? 1.0f : ObjectHitPitch(w.hit.speed);
            if (PlaceOf(h.voice).gain > 0.0f)
            {
                Start(voices, &h.voice, sample, false);
                ++stats.hits;
            }
        }
    }

    // Not at a place
    void PlayOnce(AudioMixer::Batch& voices, int sample)
    {
        Voice& v = Other(voices);
        v.volume = 1.0f;
        Start(voices, &v, samples[sample], false);
    }

    Voice& Other(AudioMixer::Batch& voices)
    {
        Voice& v = others[nextOther];
        nextOther = (nextOther + 1) % kOthers;
        Halt(voices, &v);
        v = Voice();
        return v;
    }

    // 0x004E79D0: towards the target by 1 per second; the loop only runs while it can be heard.
    void StepLoop(AudioMixer::Batch& voices, int loop, int sample, float target, float dt)
    {
        Voice& v = loops[loop];
        v.volume = v.volume < target ? fminf(v.volume + dt, target) : fmaxf(v.volume - dt, target);
        SetLoop(voices, &v, samples[sample]);
    }

    void SetLoop(AudioMixer::Batch& voices, Voice* v, int sample)
    {
        if (v->volume <= 0.0f)
            Halt(voices, v);
        else if (!voices.Playing(v->id))
            Start(voices, v, sample, true);
    }

    // 0x004E7C80 (birds), 0x004E7F00 (frogs)
    void StepAnimal(AudioMixer::Batch& voices, int index, const WorldSoundInput& in, float dt)
    {
        Animal& a = animals[index];
        const bool bird = index < kBirdCount;
        a.voice.volume = Animals(in);
        if (a.blocked > 0.0f)
        {
            a.blocked -= dt;
            if (a.blocked <= 0.0f)
            {
                Halt(voices, &a.voice);
                a.wait = -1.0f;
            }
            return;
        }
        const float* eye = in.listener.eye;
        if (in.trees <= 0.1f || eye[1] > (bird ? 2000.0f : 1500.0f) || (bird ? SoundDaylight(in.hour) < 0.1f : in.rain <= 0.0f))
            return;
        if (a.wait < 0.0f)
        {
            const float rain = Clamp01(in.rain);
            const float longest = (bird ? rain : 1.0f - rain) * 10.0f + 5.0f;
            // The original waits 10000 s here and forgets that with the game; this lives through all of them.
            if (bird && (in.wind > 0.6f * kFullWind || in.racing))
                return;
            a.wait = 1.0f + longest * Random01() * in.trees;
        }
        a.wait -= dt;
        if (a.wait > 0.0f)
            return;
        a.voice.placed = true;
        a.voice.at[0] = eye[0] + (Random01() - 0.5f) * 50.0f;
        a.voice.at[1] = eye[1];
        a.voice.at[2] = eye[2] + (Random01() - 0.5f) * 50.0f;
        a.voice.range = bird ? 50.0f : 100.0f;
        Start(voices, &a.voice, samples[kBirds + index], false);
        a.blocked = 5.0f;
        ++(bird ? stats.birds : stats.frogs);
    }

    // The last of the two bolts of a strike (0x005E2D40)
    void StepStrikes(AudioMixer::Batch& voices, const WorldSoundInput& in)
    {
        if (!in.strike)
            return;
        Voice& v = Other(voices);
        v.volume = kThunderVolume * Damped(in.speed, 0.7f);
        v.placed = true;
        memcpy(v.at, in.strikeAt, sizeof(v.at));
        v.range = 30000.0f;
        int which = static_cast<int>(Random01() * 4.0f);
        Start(voices, &v, samples[kThunder + (which > 3 ? 3 : which)], false);
        ++stats.strikes;
    }

    // 0x004B3DA0, 0x004B36F0
    void StepRace(AudioMixer::Batch& voices, const WorldSoundInput& in, float dt)
    {
        duck = fminf(duck + dt, 1.0f);
        if (in.countdown)
        {
            const int shown = in.remaining < 3.0f ? static_cast<int>(in.remaining + 1.0f) : 0;
            if (shown > 0 && (!counting || shown != number))
            {
                PlayOnce(voices, kNumber);
                ++stats.countdowns;
            }
            number = shown;
        }
        else if (counting && in.racing)
        {
            PlayOnce(voices, kGo);
        }
        if (in.racing && !counting && in.gates > gates && !in.silentGates)
        {
            PlayOnce(voices, kCheckpoint);
            duck = kCheckpointDuck;
            ++stats.checkpoints;
        }
        counting = in.countdown;
        gates = in.gates;
    }

    // Takes and gives back the sample. True while the thing is there.
    bool Hold(AudioMixer::Batch& voices, Emitter* e, const Sample& sample, bool there, bool* released)
    {
        if (there && e->sample < 0)
        {
            e->sample = Acquire(sample);
        }
        else if (!there && e->sample >= 0)
        {
            Halt(voices, &e->voice);
            bank->Release(e->sample);
            e->sample = -1;
            *released = true;
        }
        return there;
    }

    void StepEmitter(AudioMixer::Batch& voices, Emitter* e, const float at[3], bool placed, float full, float range)
    {
        Voice& v = e->voice;
        v.placed = placed;
        memcpy(v.at, at, sizeof(v.at));
        v.full = full;
        v.range = range;
        v.volume = 1.0f;
        if (placed && PlaceOf(v).gain <= 0.0f)
            Halt(voices, &v);
        else
            SetLoop(voices, &v, e->sample);
    }
};

WorldSoundSystem::WorldSoundSystem() : impl_(new Impl()) {}
WorldSoundSystem::~WorldSoundSystem() { Stop(); }

void WorldSoundSystem::Start(AudioMixer* mixer, SoundBank* bank, const SoundArchive& world, uint32_t seed)
{
    Impl& s = *impl_;
    s.mixer = mixer;
    s.bank = bank;
    s.archive = world;
    s.random = seed | 1u;
    for (int i = 0; i < kSamples; ++i)
        s.samples[i] = s.Acquire(kWorldSamples[i]);
    bank->LoadNow();
}

void WorldSoundSystem::Stop()
{
    Impl& s = *impl_;
    if (!s.mixer)
        return;
    {
        AudioMixer::Batch voices(s.mixer);
        s.ForEachVoice([&](Impl::Voice& v) { Impl::Halt(voices, &v); });
    }
    const auto release = [&](int* sample) {
        if (*sample >= 0)
            s.bank->Release(*sample);
        *sample = -1;
    };
    for (int& sample : s.samples)
        release(&sample);
    for (Impl::Emitter& e : s.tornado)
        release(&e.sample);
    release(&s.helicopter.sample);
    release(&s.f14.sample);
    for (Impl::HitSample& h : s.hitSamples)
    {
        release(&h.sample);
        h = Impl::HitSample();
    }
    for (Impl::WaitingHit& w : s.waiting)
        w.left = 0.0f;
    for (Impl::Emitter& e : s.fires)
        release(&e.sample);
    s.bank->Sweep();
    s.mixer = nullptr;
}

void WorldSoundSystem::Step(const WorldSoundInput& in, float dt)
{
    Impl& s = *impl_;
    if (!s.mixer)
        return;
    s.listener = in.listener;
    const WorldSoundLevels levels = ReadWorldSoundLevels(in);
    bool released = false;
    {
        AudioMixer::Batch voices(s.mixer);
        for (int i = 0; i < 4; ++i)
            s.StepLoop(voices, i, kWind + i, levels.wind[i], dt);
        for (int i = 0; i < 2; ++i)
            s.StepLoop(voices, 4 + i, kInsects + i, levels.insects[i], dt);
        // Rain and storm follow their strength at once
        for (int i = 0; i < 2; ++i)
        {
            s.loops[6 + i].volume = levels.rain[i];
            s.SetLoop(voices, &s.loops[6 + i], s.samples[kRain + i]);
        }
        s.loops[8].volume = levels.thunder;
        s.SetLoop(voices, &s.loops[8], s.samples[kStorm]);

        for (int i = 0; i < kAnimals; ++i)
            s.StepAnimal(voices, i, in, dt);
        s.StepStrikes(voices, in);
        s.StepHits(voices, in, dt, &released);
        s.StepRace(voices, in, dt);

        if (in.tornado && in.motherTornado != s.mother) // The other kind of samples
            for (Impl::Emitter& e : s.tornado)
                s.Hold(voices, &e, kSmallTornado[0], false, &released);
        s.mother = in.tornado ? in.motherTornado : s.mother;
        const Sample* tornado = s.mother ? kMotherTornado : kSmallTornado;
        for (int i = 0; i < 2; ++i)
            if (s.Hold(voices, &s.tornado[i], tornado[i], in.tornado, &released))
                s.StepEmitter(voices, &s.tornado[i], in.tornadoAt, !(s.mother && i == 1), s.mother ? 500.0f : 501.0f,
                              s.mother ? 1000.0f : 1001.0f);
        if (s.Hold(voices, &s.helicopter, kHelicopter, in.helicopter, &released))
            s.StepEmitter(voices, &s.helicopter, in.helicopterAt, true, 200.0f, 600.0f);
        if (s.Hold(voices, &s.f14, kF14, in.f14, &released)) // 0x0051A380
            s.StepEmitter(voices, &s.f14, in.f14At, true, 300.0f, 1200.0f);
        for (int i = 0; i < WorldSoundInput::kMaxFires; ++i)
            if (s.Hold(voices, &s.fires[i], kFire, i < in.fires, &released))
                s.StepEmitter(voices, &s.fires[i], in.fireAt[i], true, WorldSoundInput::kFireFull, WorldSoundInput::kFireRange);

        s.ForEachVoice([&](Impl::Voice& v) { s.Set(voices, v, false); });
    }
    if (released)
        s.bank->Sweep();
    s.bank->LoadNow();
}

void WorldSoundSystem::Mute()
{
    Impl& s = *impl_;
    if (!s.mixer)
        return;
    AudioMixer::Batch voices(s.mixer);
    s.ForEachVoice([&](Impl::Voice& v) { s.Set(voices, v, true); });
}

void WorldSoundSystem::PlayTransition(bool arrived)
{
    Impl& s = *impl_;
    if (!s.mixer)
        return;
    AudioMixer::Batch voices(s.mixer);
    s.PlayOnce(voices, arrived ? kArrive : kLeave);
}

float WorldSoundSystem::VehicleDuck() const { return impl_->duck; }

WorldSoundStats WorldSoundSystem::Stats() const
{
    const Impl& s = *impl_;
    WorldSoundStats out = s.stats;
    if (s.mixer)
    {
        AudioMixer::Batch voices(s.mixer);
        for (const Impl::Voice& v : s.loops)
            out.loops += voices.Playing(v.id) ? 1u : 0u;
        for (const Impl::Emitter& e : s.fires)
            out.fires += voices.Playing(e.voice.id) ? 1u : 0u;
    }
    return out;
}

} // namespace fuelgx
