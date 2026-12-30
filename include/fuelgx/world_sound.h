// fuelgx/world_sound.h
//
// Sounds of the world and the race: wind, insects, birds, frogs, rain, thunder, tornado, helicopter, countdown,
// checkpoint, change of place. See docs/GAME_AUDIO.md.
#pragma once

#include <fuelgx/game_sound.h>
#include <fuelgx/vehicle_sound.h>

#include <memory>

namespace fuelgx
{

struct WorldSoundInput
{
    SoundListener listener;
    float speed = 0.0f; // Of what the camera follows, m/s
    float hour = 12.0f;
    float wind = 0.0f;  // m/s
    float cloud = 0.0f, rain = 0.0f, snow = 0.0f; // RetailWeather
    bool strike = false;        // Lightning struck since the last step (lightning.h)
    float strikeAt[3] = {};
    // At the camera: RetailVegetation::Density and MeadowNoise
    float trees = 0.0f, meadow = 0.0f;

    bool countdown = false, racing = false;
    float remaining = 0.0f;       // Seconds of the countdown
    uint32_t gates = 0u;          // Passed so far
    bool silentGates = false;     // Race scenarios 11 and 13

    bool tornado = false, motherTornado = false, helicopter = false, f14 = false;
    float tornadoAt[3] = {}, helicopterAt[3] = {}, f14At[3] = {};

    // Burnt trunks: full to 5 m, gone at 50 m (0x00516CB0). The port sounds the nearest ones.
    static constexpr int kMaxFires = 4;
    static constexpr float kFireFull = 5.0f, kFireRange = 50.0f;
    int fires = 0;
    float fireAt[kMaxFires][3] = {};

    // Loose objects that were hit since the last step (0x00531710): full to 6 m and gone at 140 m, times the object's
    // scale, at a volume of 0.55; the harder the hit, the higher the pitch. What the tornado throws (0x005341F0): 50 and
    // 500 m, always the same pitch.
    static constexpr float kHitVolume = 0.55f;
    struct Hit
    {
        uint32_t object = 0u, soundLinkId = 0u;
        float at[3] = {};
        float speed = 0.0f, scale = 1.0f;
        bool thrown = false;
        float volume = kHitVolume;
        float pitch = 0.0f; // 0: by the speed
    };
    static constexpr int kMaxHits = 8;
    static constexpr float kHitFull = 6.0f, kHitRange = 140.0f;
    static constexpr float kThrownFull = 50.0f, kThrownRange = 500.0f;
    int hits = 0;
    Hit hit[kMaxHits];
    // Sounds of `hit` that may come at any moment, kept loaded (those of falling scenery).
    static constexpr int kMaxExpected = 6;
    int expected = 0;
    uint32_t expectedLinkId[kMaxExpected] = {};
};

// Pitch of a hit at this speed
inline float ObjectHitPitch(float speed) { return 0.8f + 0.02f * speed; }

struct WorldSoundLevels
{
    float wind[4] = {};            // Weak, medium, strong, height
    float insects[2] = {};         // Day, night
    float rain[2] = {};            // Weak, strong
    float thunder = 0.0f;
};

// 0 at night, 1 by day (0x005B98D0).
float SoundDaylight(float hour);
// What the loops are to reach (0x004E81E0, 0x005E10E0, 0x005E32A0).
WorldSoundLevels ReadWorldSoundLevels(const WorldSoundInput& input);

struct WorldSoundStats
{
    uint32_t loops = 0u, fires = 0u; // Playing
    uint32_t hits = 0u;              // Of loose objects, started
    uint32_t birds = 0u, frogs = 0u, strikes = 0u, countdowns = 0u, checkpoints = 0u; // Started so far
};

class WorldSoundSystem
{
public:
    WorldSoundSystem();
    ~WorldSoundSystem();
    WorldSoundSystem(const WorldSoundSystem&) = delete;
    WorldSoundSystem& operator=(const WorldSoundSystem&) = delete;

    // `world`: WORLD/USA1.DPC. Mixer, bank and archive must outlive Stop.
    void Start(AudioMixer* mixer, SoundBank* bank, const SoundArchive& world, uint32_t seed);
    void Stop();

    // A frame of the running game.
    void Step(const WorldSoundInput& input, float dt);
    // Menus and pause.
    void Mute();
    // The view leaves for another place and arrives there (0x0057E650, 0x0057E0F0).
    void PlayTransition(bool arrived);

    // Factor for the volume of all vehicles: a checkpoint lowers it for a moment.
    float VehicleDuck() const;
    WorldSoundStats Stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuelgx
