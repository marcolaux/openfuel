#pragma once

// What the helicopter flight shows besides the world (RTC/TELEPORT_HELICO.DPC), before a race and on the way to a
// heliport: the transport helicopter, its four ropes and the player's vehicle, which it sets down on its place. The
// helicopter and the vehicle follow nodes of the cutscene.

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/world_skin.h"

namespace fuelgx {

constexpr uint32_t kFlightHelicopterNode = 0xdb92cd3du;
constexpr uint32_t kFlightVehicleNode = 0x6565e0c9u;
constexpr uint32_t kFlightHookNode = 0x88427c88u; // below the helicopter: where the vehicle hangs, and what winches back
constexpr uint32_t kFlightBeamMesh = 0x8ddc3228u; // the light beams under the hull
constexpr uint32_t kFlightRopeMaterial = 0x9a565ffeu; // the four strips of the helicopter's skin under its hull

struct RaceFlightPose
{
    Mat4 helicopter = {};                  // its world matrix
    Vec3f vehicleOffset = {0.0f, 0.0f, 0.0f}; // of the player's vehicle from its place on the grid
    Vec3f hookOffset = {0.0f, 0.0f, 0.0f};    // of the hook from that place: the vehicle's while it hangs
    Vec3f left = {1.0f, 0.0f, 0.0f}, up = {0.0f, 1.0f, 0.0f}, forward = {0.0f, 0.0f, 1.0f}; // the vehicle's axes
    float ropesFree = 0.0f; // 0 while the ropes hold the vehicle, 1 when they hang as the model has them
};

// The dust the rotors blow up: an effect of USA1.DPC by its name. A node of the cutscene switches it with the messages
// 0x20 (on) and 0x21 (off), whose target is that name.
constexpr uint32_t kFlightDustEffect = 0x4ee0b306u;
constexpr uint32_t kRtcEffectOn = 0x20u, kRtcEffectOff = 0x21u;

// True while the effect is on at the player's time; `world`: the node's place, anchored like the cutscene's camera.
bool EvaluateFlightEffect(const RtcCutscenePlayer& player, uint32_t effectNameCrc, Mat4* world);

// The vehicle as the ropes take it: its place under the hook, its axes and {width, height, length}.
struct FlightLoad
{
    Vec3f at, left, up, forward, size;
};

// The port's own: how far each rope's lower end moves in the model of the helicopter, so that it takes hold of an upper
// corner of the load. `rest`: the lower ends in that model.
void FlightRopeShifts(const Mat4& helicopter, const FlightLoad& load, const Vec3f (&rest)[4], Vec3f (&shift)[4]);

// The vehicle's axes in the air are the node's (0x005148A0 copies place and rotation); over the last metre they turn into
// those it has on the ground, which come in here.
void FlightVehicleAxes(const RaceFlightPose& pose, Vec3f* left, Vec3f* up, Vec3f* forward);

// By day the file's message 0x10F hides the beams (0x00538A30): when the share of the day (0x005B98D0) is 0.8 or more.
bool FlightBeamsShown(float hour);

// How the file's clip swings the lower ends of the ropes, once they have let go of the vehicle.
struct FlightRopes
{
    WorldSkinRig rig;
    uint8_t bones[4] = {}; // of the slots 1..4, indices into rig.skeleton
    bool ready = false;
};
bool LoadFlightRopes(const char* archivePath, const DpcScene& scene, FlightRopes* out);
// The moves of the ends in the model. Zero until the vehicle is let go.
void FlightRopeSwing(const FlightRopes& ropes, float timeSec, const Vec3f (&rest)[4], Vec3f (&swing)[4]);

// The two at the player's time of the cutscene, anchored like its camera. False when the scene has no such nodes.
bool EvaluateRaceFlight(const RtcCutscenePlayer& player, RaceFlightPose* out);

// The two rotor discs. The file's Animation_Z turns their bones evenly, 25000 degrees in its 16.667 s, one against the
// other. They sit on the middle line of the hull.
struct FlightRotor
{
    uint32_t mesh; // its name
    uint32_t bone; // the one that turns
    float axleZ;
    float radPerSec;
};
constexpr FlightRotor kFlightRotors[2] = {{0x186c50edu, 0xfe1db489u, 1.707f, -26.18f}, {0x0b682631u, 0x809453bcu, -1.787f, 26.18f}};

// World matrix of rotor 0 or 1.
Mat4 FlightRotorMatrix(int rotor, float timeSec, const Mat4& helicopter);

#ifdef __vita__

// The helicopter's meshes and textures, loaded for the flight only.
struct GxmFlightHelicopter
{
    GxmUploadedScene gpu;
    uint32_t beamMeshLink = 0u;
    int32_t rotorSubmeshes[2] = {-1, -1}; // indices into gpu.submeshes
    FlightRopes ropes;
    int32_t ropeSubmesh = -1; // index into gpu.submeshes
    Vec3f ropeEnds[4] = {};   // the lower ends in the model, one for each bone slot 1..4 of the ropes
    bool built = false;
    bool failed = false; // not tried again during the same flight
};

bool BuildGxmFlightHelicopter(Renderer* r, GxmFlightHelicopter* out, const char* archivePath, uint32_t handleBase);
void ReleaseGxmFlightHelicopter(Renderer* r, GxmFlightHelicopter* pack);
// `load`: the vehicle the ropes hold, `ropesFree`: of the pose; without a load they hang as the model has them.
uint32_t DrawFlightHelicopter(Renderer* r, const GxmFlightHelicopter& pack, const Mat4& world, float timeSec,
                              const FlightLoad* load = nullptr, float ropesFree = 0.0f, bool beams = true);

#endif // __vita__

} // namespace fuelgx
