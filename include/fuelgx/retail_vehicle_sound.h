// fuelgx/retail_vehicle_sound.h
//
// The vehicle sound driver of the PC game (0x005D8ED0): which sounds of a vehicle play, how loud and at which pitch.
// It knows no samples and no mixer; vehicle_sound.h connects both. See docs/VEHICLE_AUDIO.md.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace fuelgx
{

constexpr int kVehicleSoundTracks = 96;
constexpr int kVehicleSoundKeys = 99;        // Keys of a vehicle's sound table that the driver uses: 0..98
constexpr int kVehicleSoundIdleRpm = 325;     // VehiclePP number of the idle speed
constexpr int kVehicleSoundSurfaces = 18;    // Same order as RetailWheelSurface::weights
constexpr int kVehicleSoundMaxWheels = 6;
constexpr int kVehicleEngineLayers = 6;
constexpr int kVehicleEngineSteps = 100;
constexpr float kVehicleSoundRange = 350.0f; // Metres (0x009DC7F4); silent beyond
constexpr float kVehicleSoundFullRange = 50.0f;

// Where a track sounds from.
enum class VehicleSoundPlace : uint8_t
{
    Body,
    Wheel, // index = wheel
    Exhaust,
};

struct VehicleSoundTrack
{
    uint8_t key = 0u;           // Key in the vehicle's sound table, 0 = track not in use
    VehicleSoundPlace place = VehicleSoundPlace::Body;
    uint8_t index = 0u;
    bool present = false;       // The vehicle has this sound
    bool looping = false;
    float target = 0.0f, current = 0.0f; // Volume 0..1
    float pitch = 1.0f;
    float up = 0.0f, down = 0.0f;        // Volume change per second; <= 0: at once
};

struct VehicleSoundWheel
{
    float compression = 0.0f;   // Suspension; the wheel touches the ground above 0.01
    float grip = 0.0f;          // Friction demand / limit
    float slipSpeed = 0.0f;     // m/s of the tread over the ground
    float waterDepth = 0.0f;
    const float* surfaces = nullptr; // [kVehicleSoundSurfaces] weights
};

// State of one vehicle for one frame.
struct VehicleSoundInput
{
    float rpm = 0.0f;           // Tachometer (RetailVehicleDynamics::displayRpm)
    float throttle = 0.0f;      // After clutch and gear change (RetailVehicleDynamics::throttle)
    float brake = 0.0f;         // Pedal that slows the vehicle down: the throttle while in reverse; 1 for a wreck
    float velocity[3] = {};     // World, m/s
    float axes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; // Body x, y (up) and z (length) in the world
    float contact[3] = {};      // Hardest sliding contact of the frame, world: motion * mass share * approach speed
    bool limiterHit = false;    // The rev limiter cut in this frame
    VehicleSoundWheel wheels[kVehicleSoundMaxWheels];
};

// How far the engine of the player's vehicle gives way to other sounds.
struct VehicleSoundDuck
{
    float impact = 1.0f, impactTarget = 1.0f;
    float skid = 1.0f, skidTarget = 1.0f;
    float air = 1.0f, airTarget = 1.0f;
};

struct VehicleSoundVoices
{
    void* user = nullptr;
    bool (*playing)(void* user, int track) = nullptr;
    void (*start)(void* user, int track) = nullptr; // From the beginning
    void (*stop)(void* user, int track) = nullptr;
    void (*set)(void* user, int track, float volume, float pitch) = nullptr;
};

// Volumes of the groups of sounds (0x004EB0A0). Every group is multiplied by `all`. The defaults are the near view.
struct VehicleSoundMix
{
    float all = 1.15f, engine = 0.9f, pops = 0.5f, rolling = 1.4f, skid = 1.2f, impacts = 1.15f, limiter = 1.0f,
          bumps = 0.7f, gravel = 0.6f;
};

// The game has one set for the hood view, one for the far view and one for everything else (0x00402930).
enum class VehicleSoundView : uint8_t
{
    Near,
    Hood,
    Far,
};
constexpr int kVehicleSoundViews = 3;

// The three sets from the text of Param/pp001.tsc: PP 2020.., 2050.. and 2080.. of the PC. A value that is not there
// stays as it is. False when not a single one was found.
bool ParseVehicleSoundMixes(const char* text, size_t size, VehicleSoundMix out[kVehicleSoundViews]);

// One frame of the glide from one set to another, 2 a second (0x004EB2A0).
void GlideVehicleSoundMix(VehicleSoundMix* current, const VehicleSoundMix& target, float dt);

struct VehicleSoundDriver
{
    bool ready = false;
    bool player = false;        // Other vehicles only have the engine, at 0.8 of its volume
    int wheelCount = 0;
    const float* params = nullptr; // [kRetailVehicleParamCount], indexed by VehiclePP number
    VehicleSoundTrack tracks[kVehicleSoundTracks];

    float enginePitch[kVehicleEngineLayers][kVehicleEngineSteps] = {};
    float engineVolume[kVehicleEngineLayers][kVehicleEngineSteps] = {};

    VehicleSoundDuck duck;
    float revs = 0.0f;          // 0.001..0.99 between idle and maximum
    float load = 0.0f;          // Share of the throttle-on loops
    float wobblePhase = 0.0f;
    float lastRpm = 0.0f;
    float popTimer = 0.0f;
    float sinceImpact = 1000.0f;
    float lastContact[3] = {};
    float lastContactSize = 0.0f;
    bool inWater = false;
    float gravel = 0.0f, gravelTime = 0.0f, gravelNext = 1.0f;
    float lastCompression[kVehicleSoundMaxWheels] = {};
    float lastCompressionSpeed[kVehicleSoundMaxWheels] = {};
    float sinceBump[kVehicleSoundMaxWheels] = {};
    uint32_t randomState = 0x2545F491u;
    float fixedRandom = -1.0f;  // Tests: >= 0 replaces the random numbers
};

// `params` must outlive the driver. `present`/`looping` say what the vehicle's sound table holds, by key.
void InitVehicleSound(VehicleSoundDriver* driver, const float* params, bool player, int wheelCount,
                      const bool present[kVehicleSoundKeys], const bool looping[kVehicleSoundKeys]);

// One frame. Not to be called while the game is paused: the original leaves the sounds as they are.
void StepVehicleSound(VehicleSoundDriver* driver, const VehicleSoundInput& input, const VehicleSoundVoices& voices,
                      float dt, const VehicleSoundMix& mix = VehicleSoundMix());

// Vehicle beyond kVehicleSoundRange, or gone (0x005D8E60).
void SilenceVehicleSound(VehicleSoundDriver* driver, const VehicleSoundVoices& voices);

// Volume of a 3D sound by distance (0x00733150).
float VehicleSoundDistanceGain(float distance, float fullRange, float range);

} // namespace fuelgx
