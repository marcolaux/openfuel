// fuelgx/livery_wreck.h
//
// The wreck a livery is found at: the vehicle the livery is for, in one of its liveries, smashed by ten blows (0x004ED2D0, 0x004ED6E0).
// One wreck at a time, read by a thread of its own: from afar the simple model the computer drivers have, close by the full
// one, which alone has dents and loose parts. Main memory and textures of both go when the player leaves.
#pragma once

#include <cstdint>
#include <vector>

#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/vehicle_damage.h"
#include "fuelgx/vehicle_loose.h"
#ifdef __vita__
#include "fuelgx/background_job.h"
#include "fuelgx/pilot_vehicle_stream.h"
#endif

namespace fuelgx
{

constexpr float kWreckReadMeters = 500.0f, kWreckForgetMeters = 600.0f; // seen from 400 m on (kLiveryWreckMaxDrawDistMeters)
constexpr float kWreckFullReadMeters = 160.0f, kWreckFullForgetMeters = 220.0f;
constexpr float kWreckFullDrawMeters = 40.0f;

struct WreckPlace
{
    uint32_t livery = 0u; // CareerCatalog::vehicleLiveries
    float distance = 0.0f;
};
// The one to have in memory, -1 for none: the nearest, but `held` until another is 50 m nearer.
int32_t ChooseLiveryWreck(const WreckPlace* places, uint32_t count, int32_t held);
// Whether the full model is wanted at this distance; `have`: it is there or on its way.
bool WantsFullWreck(float distance, bool have);

// The livery the wreck wears, counted from 0 as in the garage, by the number in AddVehicleLivery. The original takes that number as it is
// (0x004ED72B), though it stands for a set of three in the garage, 3 * (slot - 1) onwards (0x0047AA40): what one finds is never what the
// wreck shows.
constexpr uint32_t WreckLivery(uint32_t slot) { return slot; }

// Standing on the ground at `at`, leaning with it, without a heading of its own (0x004FBF10). The tyres touch the ground.
VehicleState LiveryWreckState(const VehicleModel& model, const Vec3f& at, const Vec3f& up);

struct WreckDamage
{
    bool dented = false;
    std::vector<uint8_t> moved; // by point of rig.dents
    std::vector<float> offsets; // three for each vertex of its buffer
    VehicleLoose loose;         // hanging, or lying on the ground beside it
};
constexpr uint32_t kWreckBlows = 10u;
extern const DamageBall kWreckBlow[kWreckBlows]; // space of the vehicle
void SmashLiveryWreck(const VehicleModel& model, const VehicleState& state, WreckDamage* out);

#ifdef __vita__
class LiveryWreckVehicle
{
public:
    struct Target
    {
        int32_t livery = -1; // none
        uint32_t vehicle = 0u, liverySet = 0u; // as StreamSinglePlayableVehicleScene takes them
        Vec3f at = {}, up = {0.0f, 1.0f, 0.0f};
        float distance = 0.0f;
    };

    ~LiveryWreckVehicle() { job_.Stop(); }
    // Makes the thread: takes up to 50 ms, so while loading. `bank` must stay.
    bool Open(const MultiCategoryVehicleBank* bank);
    // Once a picture, before anything is drawn.
    void Step(Renderer* r, const Target& target, const SharedEnvCubemap* env);
    void Close(Renderer* r);

    int32_t livery() const { return target_.livery; }
    // This livery's wreck is drawn here or about to come: no other for it.
    bool Has(uint32_t livery) const { return target_.livery == static_cast<int32_t>(livery) && !far_.refused; }
    // Its box in the space of the wreck. False while it is not there.
    bool Box(uint32_t livery, Vec3f* lo, Vec3f* hi) const;
    // The queue item set up as for the player's vehicle; returns the number of draws.
    uint32_t Draw(Renderer* r, const Vec3f& eye, bool receiveShadows) const;
    uint32_t DrawShadow(Renderer* r, const EngineMaterial* fallback) const;
    const Vec3f& at() const { return target_.at; }

private:
    struct Part // the simple or the full model
    {
        GxmPlayerVehicleSlot slot;
        VehicleState state;
        bool ready = false, refused = false;
    };
    struct Load
    {
        Target target;
        bool full = false, ok = false;
        DpcScene scene;
        VehicleCatalog catalog;
        VehicleState state;
        WreckDamage damage;
        uint32_t micros = 0u;
    };
    enum class Phase : uint8_t { Idle, Reading, Textures };

    void Read();
    void Release(Renderer* r, Part* part);
    void Finish(Renderer* r, const SharedEnvCubemap* env);
    void Refuse(Part* part, const char* why);
    bool Wanted(const Load& load) const;

    const MultiCategoryVehicleBank* bank_ = nullptr;
    Target target_;
    Part far_, full_;
    Phase phase_ = Phase::Idle;
    uint32_t longestStep_ = 0u;
    bool open_ = false;
    Load load_;         // of the thread while phase_ is Reading
    BackgroundJob job_; // last: its end comes before that of the data
};
#endif

} // namespace fuelgx
