// fuelgx/vehicle_loose.h
//
// Parts of a vehicle that come loose: doors, bumpers, spoilers, number plates and hoses hang on a point and swing
// (0x005CC780), hits shake them loose and in the end off (0x006A2480). The same lines make engines and pipes shake and
// fans turn. Look only: nothing here acts on the vehicle.
//
// Chassis space and row vectors as in vehicle_rig.h. No Vita headers.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "fuelgx/renderer.h"
#include "fuelgx/vehicle_damage.h"

namespace fuelgx
{

enum class LooseMotion : uint8_t
{
    Swing, // hangs on a point
    Shake, // with the engine, about its long axis (RPM)
    Turn,  // with the engine, a fan (TPM)
};

// Line `V:DYN:n "Name" "POINT=..+BOX=..+GRAVITY=..+SPRING=..+DAMPING=.." ["second point"] AxeXYZ [AUTOSTART]`,
// `V:DYN:n "Name" RPM[=degrees]` or `V:DYN:n "Name" TPM[=factor]`
struct VehicleLooseRule
{
    LooseMotion motion = LooseMotion::Swing;
    uint8_t number = 0u;    // n; the line of the part says `DYN:n`
    uint8_t axes = 0u;      // bit 0 X, 1 Y, 2 Z
    bool fromStart = false; // AUTOSTART: always loose
    uint32_t pointCrc = 0u; // named point and box of the skeleton
    uint32_t boxCrc = 0u;
    float gravity = 9.81f, spring = 0.0f, damping = 0.0f;
    float amount = 0.0f;    // Shake: radians; Turn: factor on the engine speed
};
// False for other lines and for the one with LIMB= (0x006A0200): no part of that vehicle belongs to it.
bool ParseVehicleLooseRule(const std::string& line, VehicleLooseRule* out);
// The n of `DYN:n` in a part's line, 0 without
uint8_t ParseVehicleLooseNumber(const std::string& line);

struct LooseBox
{
    Vec3f axes[3] = {}; // unit vectors
    Vec3f center = {0.0f, 0.0f, 0.0f};
    Vec3f half = {0.0f, 0.0f, 0.0f};
};

constexpr uint32_t kMaxLooseParts = 8u;
struct VehicleLoosePart
{
    uint16_t part = 0u; // of the rig
    VehicleLooseRule rule;
    Vec3f pivot = {0.0f, 0.0f, 0.0f}; // origin of the part at rest
    Vec3f rest = {0.0f, 0.0f, 0.0f};  // the point at rest
    LooseBox limit;
    bool canBeHit = false;            // has a box DYN_DAMAGE or can be dented
    bool dented = false;              // is the mesh with the dents
    LooseBox hit;                     // at rest
    Vec3f bodyCenter = {0.0f, 0.0f, 0.0f}; // box around the part at rest
    Vec3f bodyHalf = {0.0f, 0.0f, 0.0f};
};

struct LoosePartState
{
    enum Mode : uint8_t { kFast, kLoose, kOff };
    Mode mode = kFast;
    float shaken = 0.0f; // since it came loose or from the start
    float total = 0.0f;  // since the last repair
    Vec3f point = {0.0f, 0.0f, 0.0f};    // chassis
    Vec3f velocity = {0.0f, 0.0f, 0.0f}; // world
    float angle = 0.0f;                  // Shake, Turn: about the long axis; 0 while the engine is off
    // Fallen off
    Mat4 world = {};                     // chassis at rest to world, for this part alone
    Vec3f spin = {0.0f, 0.0f, 0.0f};     // rad/s
    float still = 0.0f;                  // seconds without movement
};

struct VehicleLoose
{
    LoosePartState parts[kMaxLooseParts];
    float seen[kDamageParts] = {}; // damage up to which hits are counted
    Mat4 chassis = {};             // of the last step
    float enginePhase = 0.0f;      // of the shaking, 0 to 2 pi
    bool ready = false;
};

void ResetVehicleLoose(VehicleLoose* s); // all parts back in their places

// Counts new damage (each change of a part by more than 0.01, as for dents). Damage that goes back is a repair.
void HitVehicleLoose(const std::vector<VehicleLoosePart>& parts, const Vec3f& bodyCenter, const Vec3f& bodyHalf,
                     const float (&damage)[kDamageParts], VehicleLoose* s);

// One blow (0x006A2480) that reaches as far as the ball: shakes the parts in it, loosens them and counts towards falling off.
void ShakeVehicleLoose(const std::vector<VehicleLoosePart>& parts, const DamageBall& ball, float strength, VehicleLoose* s);

using LooseGroundFn = float (*)(void* user, float x, float z);
// `chassis`: chassis to world of this step
void StepVehicleLoose(const std::vector<VehicleLoosePart>& parts, const Mat4& chassis, LooseGroundFn ground, void* user,
                      float dt, VehicleLoose* s);

// Moves the parts that shake or turn with the engine (0x005C4980, 0x005CC780). `throttle`: 0 to 1
void StepVehicleEngineParts(const std::vector<VehicleLoosePart>& parts, float rpm, float throttle, bool reverse, float dt,
                            VehicleLoose* s);

// Whether the part is anywhere but in its place
bool LoosePartMoves(const LoosePartState& state);

// Turn about the pivot that brings the part from its rest to where it swings; chassis space, after the part's own pose.
Mat4 LoosePartSwing(const VehicleLoosePart& part, const LoosePartState& state);

} // namespace fuelgx
