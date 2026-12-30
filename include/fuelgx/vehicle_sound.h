// fuelgx/vehicle_sound.h
//
// Vehicle sounds of the session: takes the samples of the vehicles' sound tables from the bank, runs one
// VehicleSoundDriver per vehicle and hands its tracks to the mixer. See docs/VEHICLE_AUDIO.md.
#pragma once

#include <fuelgx/fuel_audio.h>
#include <fuelgx/pilot_vehicle_stream.h>
#include <fuelgx/retail_vehicle_dynamics.h>
#include <fuelgx/retail_vehicle_sound.h>
#include <fuelgx/sound_bank.h>

#include <memory>

namespace fuelgx
{

constexpr int kMaxSoundingVehicles = 13; // The player, seven racers, five cars of the traffic

struct SoundListener
{
    float eye[3] = {}, right[3] = {1, 0, 0}, forward[3] = {0, 0, 1};
};

struct SoundPlace
{
    float gain = 0.0f, pan = 0.0f;
};

// Volume by distance and side of a sound at `point`, as the original's sound library has them (0x00733150).
SoundPlace PlaceSound(const SoundListener& listener, const float point[3], float fullRange, float range);

// What the driver needs from a simulated vehicle.
void ReadVehicleSoundInput(const RetailVehicleDynamics& state, VehicleSoundInput* out);

// A vehicle that only follows its path (0x005D8ED0): revs from the speed, no throttle.
void ReadPathVehicleSoundInput(const float velocity[3], VehicleSoundInput* out);

struct VehicleSoundStats
{
    uint32_t vehicles = 0u, voices = 0u;
    uint32_t silentVehicles = 0u; // Without a sound table
    uint32_t starts = 0u;
};

class VehicleSoundSystem
{
public:
    VehicleSoundSystem();
    ~VehicleSoundSystem();
    VehicleSoundSystem(const VehicleSoundSystem&) = delete;
    VehicleSoundSystem& operator=(const VehicleSoundSystem&) = delete;

    // The mixer and the bank must outlive Stop.
    void Start(AudioMixer* mixer, SoundBank* bank);
    void Stop();

    // The sets of volumes by view, from the player's Param/pp001.tsc. Without them every view sounds like the near one.
    void SetMixes(const VehicleSoundMix mixes[kVehicleSoundViews]);

    // Makes the samples of the player's vehicle resident ahead of the first frame. `model`: index in `bank`; `params`:
    // the vehicle's VehiclePP block, which must stay. False when the vehicle has no sound table.
    bool SetPlayer(const MultiCategoryVehicleBank& bank, uint32_t model, const float* params, int wheelCount);

    // A frame of the running game: Begin, the player, the others, End. A vehicle that is left out falls silent, and
    // loses its samples after a few seconds.
    // `duck`: factor for the volume of all vehicles. `view`: which of the three sets of volumes to glide to.
    void BeginFrame(const SoundListener& listener, float dt, float duck = 1.0f,
                    VehicleSoundView view = VehicleSoundView::Near);
    // `body` and `wheels` are world positions.
    void StepPlayer(const VehicleSoundInput& input, const float body[3], const float (*wheels)[3]);
    // `id` tells the vehicles apart.
    void StepOther(uint32_t id, const MultiCategoryVehicleBank& bank, uint32_t model, const float* params,
                   int wheelCount, const VehicleSoundInput& input, const float body[3]);
    void EndFrame();

    // Menus and pause: the original turns the volume to 0 and leaves the drivers alone.
    void Mute();

    VehicleSoundStats Stats() const;

    // The volumes in use.
    const VehicleSoundMix& Mix() const;

    // For recordings of a run: the player's driver.
    const VehicleSoundDriver& PlayerDriver() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuelgx
