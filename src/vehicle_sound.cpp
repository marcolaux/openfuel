#include <fuelgx/vehicle_sound.h>

#include <math.h>
#include <string.h>

namespace fuelgx
{
namespace
{

constexpr uint32_t kFirstEngineKey = 2u, kLastEngineKey = 13u;
constexpr float kKeepSamples = 5.0f;         // Seconds after a vehicle is gone

struct Vehicle
{
    bool used = false;
    uint32_t id = 0u;
    uint32_t model = 0u;
    bool stepped = false; // In this frame
    float idle = 0.0f;    // Seconds without a step
    VehicleSoundDriver driver;
    int16_t samples[kVehicleSoundKeys];
    VoiceId voices[kVehicleSoundTracks];

    Vehicle()
    {
        for (int16_t& sample : samples)
            sample = -1;
        for (VoiceId& voice : voices)
            voice = kInvalidVoiceId;
    }
};

} // namespace

SoundPlace PlaceSound(const SoundListener& listener, const float point[3], float fullRange, float range)
{
    const float d[3] = {point[0] - listener.eye[0], point[1] - listener.eye[1], point[2] - listener.eye[2]};
    const float distance = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    SoundPlace out;
    out.gain = VehicleSoundDistanceGain(distance, fullRange, range);
    if (distance > 0.0f)
        out.pan = 0.9f * (d[0] * listener.right[0] + d[1] * listener.right[1] + d[2] * listener.right[2]) / distance;
    return out;
}

struct VehicleSoundSystem::Impl
{
    AudioMixer* mixer = nullptr;
    SoundBank* bank = nullptr;
    Vehicle vehicles[kMaxSoundingVehicles]; // [0] = the player
    SoundListener listener;
    float dt = 0.0f, duck = 1.0f;
    VehicleSoundMix mixes[kVehicleSoundViews], mix; // By view; in use
    uint32_t starts = 0u;

    // Of the vehicle and frame in work
    AudioMixer::Batch* batch = nullptr;
    Vehicle* current = nullptr;
    SoundPlace body, wheels[kVehicleSoundMaxWheels];

    void Remove(Vehicle* v)
    {
        if (!v->used)
            return;
        {
            AudioMixer::Batch voices(mixer);
            for (VoiceId& id : v->voices)
            {
                voices.Stop(id);
                id = kInvalidVoiceId;
            }
        }
        for (int16_t& sample : v->samples)
        {
            if (sample >= 0)
                bank->Release(sample);
            sample = -1;
        }
        v->used = false;
        v->driver = VehicleSoundDriver();
    }

    // A vehicle without sounds keeps its slot, so that this is tried once.
    void Add(Vehicle* v, const MultiCategoryVehicleBank& models, uint32_t id, uint32_t model, const float* params,
             int wheelCount, bool player)
    {
        VehicleSoundSource source;
        const bool found = models.GetPlayableVehicleSounds(model, &source);
        bool present[kVehicleSoundKeys] = {}, looping[kVehicleSoundKeys] = {};
        v->used = true;
        v->id = id;
        v->model = model;
        v->idle = 0.0f;
        bool any = false;
        // The engine first
        for (int pass = 0; found && pass < (player ? 2 : 1); ++pass)
        {
            for (uint32_t key = 0u; key < static_cast<uint32_t>(kVehicleSoundKeys); ++key)
            {
                const bool engine = key >= kFirstEngineKey && key <= kLastEngineKey;
                // 91, 92 and 98 are in the tables, but nothing in the game plays them
                const bool used = key != 91u && key != 92u && key != 98u;
                if (!used || engine != (pass == 0) || source.sounds[key].linkId == 0u)
                    continue;
                const VehicleSoundSource::Sound& sound = source.sounds[key];
                const SoundRef ref = {source.archivePath, source.index, sound.linkId,
                                      sound.bytes,        sound.sampleRate, sound.flags};
                // The engine of the player plays all the time: PCM
                v->samples[key] = static_cast<int16_t>(bank->Acquire(ref, player && engine));
                present[key] = v->samples[key] >= 0;
                looping[key] = bank->Looping(v->samples[key]);
                any = any || present[key];
            }
        }
        InitVehicleSound(&v->driver, any ? params : nullptr, player, wheelCount, present, looping);
        v->driver.params = params;
    }

    SoundPlace At(const float point[3]) const
    {
        return PlaceSound(listener, point, kVehicleSoundFullRange, kVehicleSoundRange);
    }

    // Behind the camera the range is a third (0x005D8E60).
    bool InRange(const float point[3]) const
    {
        const float d[3] = {point[0] - listener.eye[0], point[1] - listener.eye[1], point[2] - listener.eye[2]};
        const float ahead = d[0] * listener.forward[0] + d[1] * listener.forward[1] + d[2] * listener.forward[2];
        const float distance = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) * (ahead < 0.0f ? 3.0f : 1.0f);
        return distance < kVehicleSoundRange;
    }

    const SoundPlace& PlaceOf(const VehicleSoundTrack& track) const
    {
        return track.place == VehicleSoundPlace::Wheel ? wheels[track.index] : body;
    }

    VehicleSoundVoices Voices()
    {
        VehicleSoundVoices out;
        out.user = this;
        out.playing = [](void* user, int track) {
            const Impl& s = *static_cast<Impl*>(user);
            return s.batch->Playing(s.current->voices[track]);
        };
        out.start = [](void* user, int track) {
            Impl& s = *static_cast<Impl*>(user);
            const VehicleSoundTrack& t = s.current->driver.tracks[track];
            const int16_t sample = s.current->samples[t.key];
            if (!s.bank->Ready(sample))
                return;
            const SoundPlace& place = s.PlaceOf(t);
            ++s.starts;
            s.current->voices[track] =
                s.bank->Play(*s.batch, sample, t.looping, t.current * place.gain * s.duck, t.pitch, place.pan);
        };
        out.stop = [](void* user, int track) {
            Impl& s = *static_cast<Impl*>(user);
            s.batch->Stop(s.current->voices[track]);
            s.current->voices[track] = kInvalidVoiceId;
        };
        out.set = [](void* user, int track, float volume, float pitch) {
            Impl& s = *static_cast<Impl*>(user);
            const SoundPlace& place = s.PlaceOf(s.current->driver.tracks[track]);
            s.batch->Set(s.current->voices[track], volume * place.gain * s.duck, pitch, place.pan);
        };
        return out;
    }

    void Step(Vehicle* v, const VehicleSoundInput& input, const float point[3])
    {
        v->stepped = true;
        v->idle = 0.0f;
        current = v;
        body = At(point);
        AudioMixer::Batch voices(mixer);
        batch = &voices;
        if (InRange(point))
            StepVehicleSound(&v->driver, input, Voices(), dt, mix);
        else
            SilenceVehicleSound(&v->driver, Voices());
        batch = nullptr;
    }
};

VehicleSoundSystem::VehicleSoundSystem() : impl_(new Impl()) {}
VehicleSoundSystem::~VehicleSoundSystem() { Stop(); }

void VehicleSoundSystem::Start(AudioMixer* mixer, SoundBank* bank)
{
    impl_->mixer = mixer;
    impl_->bank = bank;
}

void VehicleSoundSystem::SetMixes(const VehicleSoundMix mixes[kVehicleSoundViews])
{
    for (int i = 0; i < kVehicleSoundViews; ++i)
        impl_->mixes[i] = mixes[i];
    impl_->mix = mixes[0];
}

const VehicleSoundMix& VehicleSoundSystem::Mix() const { return impl_->mix; }

void VehicleSoundSystem::Stop()
{
    Impl& s = *impl_;
    if (!s.mixer)
        return;
    for (Vehicle& v : s.vehicles)
        s.Remove(&v);
    s.bank->Sweep();
    s.mixer = nullptr;
}

bool VehicleSoundSystem::SetPlayer(const MultiCategoryVehicleBank& bank, uint32_t model, const float* params,
                                   int wheelCount)
{
    Impl& s = *impl_;
    Vehicle& v = s.vehicles[0];
    if (v.used && v.model == model && v.driver.params == params)
        return v.driver.ready;
    // The old vehicle gives up its samples after the new one has taken those they share.
    bool held[SoundBank::kMaxSamples] = {};
    for (const int16_t sample : v.samples)
    {
        if (sample >= 0 && !held[sample])
        {
            held[sample] = true;
            s.bank->AddUser(sample);
        }
    }
    s.Remove(&v);
    s.Add(&v, bank, 0u, model, params, wheelCount, true);
    for (int i = 0; i < SoundBank::kMaxSamples; ++i)
        if (held[i])
            s.bank->Release(i);
    s.bank->Sweep();
    s.bank->LoadNow();
    return v.driver.ready;
}

void VehicleSoundSystem::BeginFrame(const SoundListener& listener, float dt, float duck, VehicleSoundView view)
{
    GlideVehicleSoundMix(&impl_->mix, impl_->mixes[static_cast<int>(view)], dt);
    impl_->listener = listener;
    impl_->dt = dt;
    impl_->duck = duck;
    for (Vehicle& v : impl_->vehicles)
        v.stepped = false;
}

void VehicleSoundSystem::StepPlayer(const VehicleSoundInput& input, const float body[3], const float (*wheels)[3])
{
    Impl& s = *impl_;
    Vehicle& v = s.vehicles[0];
    if (!v.used)
        return;
    for (int w = 0; w < v.driver.wheelCount; ++w)
        s.wheels[w] = s.At(wheels[w]);
    s.Step(&v, input, body);
}

void VehicleSoundSystem::StepOther(uint32_t id, const MultiCategoryVehicleBank& bank, uint32_t model, const float* params,
                                   int wheelCount, const VehicleSoundInput& input, const float body[3])
{
    Impl& s = *impl_;
    Vehicle* found = nullptr;
    Vehicle* free = nullptr;
    for (int i = 1; i < kMaxSoundingVehicles; ++i)
    {
        Vehicle& v = s.vehicles[i];
        if (v.used && v.id == id)
            found = &v;
        else if (!v.used && !free)
            free = &v;
    }
    if (found && (found->model != model || found->driver.params != params))
    {
        s.Remove(found);
        free = found;
        found = nullptr;
    }
    if (!found)
    {
        if (!free)
            return;
        s.Add(free, bank, id, model, params, wheelCount, false);
        s.bank->LoadNow();
        found = free;
    }
    s.Step(found, input, body);
}

void VehicleSoundSystem::EndFrame()
{
    Impl& s = *impl_;
    bool removed = false;
    for (int i = 0; i < kMaxSoundingVehicles; ++i)
    {
        Vehicle& v = s.vehicles[i];
        if (!v.used || v.stepped)
            continue;
        if (v.idle == 0.0f)
        {
            AudioMixer::Batch voices(s.mixer);
            s.batch = &voices;
            s.current = &v;
            SilenceVehicleSound(&v.driver, s.Voices());
            s.batch = nullptr;
        }
        v.idle += s.dt;
        if (i > 0 && v.idle > kKeepSamples)
        {
            s.Remove(&v);
            removed = true;
        }
    }
    if (removed)
        s.bank->Sweep();
}

void VehicleSoundSystem::Mute()
{
    Impl& s = *impl_;
    if (!s.mixer)
        return;
    AudioMixer::Batch voices(s.mixer);
    for (const Vehicle& v : s.vehicles)
        for (int i = 0; v.used && i < kVehicleSoundTracks; ++i)
            voices.Set(v.voices[i], 0.0f, v.driver.tracks[i].pitch, 0.0f);
}

VehicleSoundStats VehicleSoundSystem::Stats() const
{
    const Impl& s = *impl_;
    VehicleSoundStats out;
    if (s.mixer)
    {
        AudioMixer::Batch voices(s.mixer);
        for (const Vehicle& v : s.vehicles)
        {
            out.vehicles += v.used ? 1u : 0u;
            out.silentVehicles += v.used && !v.driver.ready ? 1u : 0u;
            for (int i = 0; v.used && i < kVehicleSoundTracks; ++i)
                out.voices += voices.Playing(v.voices[i]) ? 1u : 0u;
        }
    }
    out.starts = s.starts;
    return out;
}

const VehicleSoundDriver& VehicleSoundSystem::PlayerDriver() const { return impl_->vehicles[0].driver; }

void ReadVehicleSoundInput(const RetailVehicleDynamics& state, VehicleSoundInput* out)
{
    *out = VehicleSoundInput();
    out->rpm = state.displayRpm;
    out->throttle = state.throttle;
    out->brake = state.brakePedal;
    out->limiterHit = state.tachoLimited;
    for (int i = 0; i < 3; ++i)
    {
        out->velocity[i] = state.velocity[i];
        out->axes[0][i] = state.left[i];
        out->axes[1][i] = state.up[i];
        out->axes[2][i] = state.forward[i];
        out->contact[i] = state.hitVector[i];
    }
    for (int w = 0; w < state.wheelCount && w < kVehicleSoundMaxWheels; ++w)
    {
        const RetailWheelState& wheel = state.wheels[w];
        VehicleSoundWheel& to = out->wheels[w];
        to.compression = wheel.shownCompression;
        to.grip = wheel.capacity > 0.0f ? wheel.demand / wheel.capacity : 0.0f;
        to.slipSpeed = sqrtf(wheel.slip[0] * wheel.slip[0] + wheel.slip[1] * wheel.slip[1] + wheel.slip[2] * wheel.slip[2]);
        to.waterDepth = state.waterDepth[w];
        to.surfaces = wheel.weights;
    }
}

void ReadPathVehicleSoundInput(const float velocity[3], VehicleSoundInput* out)
{
    *out = VehicleSoundInput();
    for (int i = 0; i < 3; ++i)
        out->velocity[i] = velocity[i];
    out->rpm = 1000.0f * sqrtf(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
    while (out->rpm > 6000.0f)
        out->rpm *= 0.66f;
}

} // namespace fuelgx
