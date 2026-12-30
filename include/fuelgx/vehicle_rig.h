// fuelgx/vehicle_rig.h
//
// Retail placement of the separate meshes of one vehicle (hull, suspension arms, springs, live axles, steering
// wheel, fork, brake calipers, wheels). The skeleton's UserDefine_Z text names the parts and their joints
// (V:WHEEL, V:LINK, V:LINKB, V:LINKR, V:LINKM, V:LINKMM, V:LINKWHEEL); the meshes carry the joint positions as
// named points. EvalVehicleRig follows the per-frame function of the PC executable [D 0x006A0200].
//
// Conventions: chassis space (+X left, +Y up, +Z forward), row vectors (`v' = v * M`), right-handed rotations.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "fuelgx/renderer.h"
#include "fuelgx/vehicle_damage.h"
#include "fuelgx/vehicle_loose.h"

namespace fuelgx
{

// a * b for matrices with the last column (0, 0, 0, 1): bones and parts.
inline Mat4 MultiplyAffine(const Mat4& a, const Mat4& b)
{
    Mat4 r;
    for (int i = 0; i < 16; i += 4)
    {
        const float x = a.m[i], y = a.m[i + 1], z = a.m[i + 2];
        r.m[i] = x * b.m[0] + y * b.m[4] + z * b.m[8];
        r.m[i + 1] = x * b.m[1] + y * b.m[5] + z * b.m[9];
        r.m[i + 2] = x * b.m[2] + y * b.m[6] + z * b.m[10];
        r.m[i + 3] = 0.0f;
    }
    r.m[12] += b.m[12];
    r.m[13] += b.m[13];
    r.m[14] += b.m[14];
    r.m[15] = 1.0f;
    return r;
}

struct DpcNamedBox;

constexpr uint32_t kPointLocalLookAt = 0xC153972Eu; // DpcNameId("LOCAL_LOOKAT")
constexpr uint32_t kPointLocalLink   = 0x1C189974u; // DpcNameId("LOCAL_LINK")
constexpr uint32_t kPointLocalAttach = 0xC802BB41u; // DpcNameId("LOCAL_ATTACH")
constexpr uint32_t kPointLocalLimit  = 0xCD87335Eu; // DpcNameId("LOCAL_LIMIT")
constexpr uint32_t kBoneCrcStretchHead = 0xFE1DB489u; // DpcNameId("HEAD"): the end of a spring that follows the target

enum class VehiclePartKind : uint8_t
{
    Fixed,      // V:LINK to its own bone
    AimAtWheel, // V:LINK to a wheel bone: suspension arm
    AimAtPart,  // V:LINKB: spring or tie rod between two parts
    Axle,       // V:LINKR with two wheel bones: live axle
    Steer,      // V:LINKR with one wheel bone: steering wheel, handlebar, fork
    Wheel,      // V:WHEEL
    Caliper,    // V:LINKM: carried by another part, turns with the wheel's yaw
    TwoPoints,  // V:LINKMM: between points of two other parts
};

struct VehicleRigPart
{
    uint32_t nameCrc = 0u;
    uint32_t meshLinkId = 0u; // The mesh this part draws, in its own space
    uint16_t boneIndex = 0u;
    VehiclePartKind kind = VehiclePartKind::Fixed;
    bool aimAboutZ = false;   // AxeZ; otherwise the part turns about X
    bool flipped = false;     // Left wheel that uses the mesh of the right wheel: turned by 180 degrees
    bool hasLookAt = false;
    bool slides = false;      // Fork with LOCAL_ATTACH and LOCAL_LIMIT: slides along its axis and carries the wheel

    int8_t corner = -1;       // Wheel corner of a Wheel or Caliper
    int8_t targetCorner = -1; // Corner whose travel moves the target bone (-1: fixed)
    int8_t targetCorner2 = -1;
    int16_t targetPart = -1;  // Part that owns `targetPoint` (AimAtPart, TwoPoints)
    int16_t anchorPart = -1;  // Part that owns `anchorPoint` (Wheel, Caliper, TwoPoints)

    Vec3f restPos = {0.0f, 0.0f, 0.0f}; // Rest position of the own bone
    Mat4 restRotation = {};             // Rest rotation of the own bone; used by Fixed parts only
    Vec3f targetRest = {0.0f, 0.0f, 0.0f};
    Vec3f targetRest2 = {0.0f, 0.0f, 0.0f};
    Vec3f targetPoint = {0.0f, 0.0f, 0.0f};
    Vec3f anchorPoint = {0.0f, 0.0f, 0.0f};
    Vec3f lookAt = {0.0f, 0.0f, 0.0f};
    float attachLength = 0.0f;
    float limitCenter = 0.0f;
    float limitRadius = 0.0f;

    uint32_t stretchSlots = 0u; // Bone palette slots of the mesh that follow the target instead of the part
};

// Driver animation sets, last column of AddVehicleInfo in VehiclesParam.tsc [D 0x0056AAE0]. It is not the vehicle's
// class: five TRUCKs seat their driver like an SUV.
enum class DriverClass : uint8_t
{
    None, Buggy, BuggyRoad, Bike, BikeSport, BikeChopper, BikeTrail, Muscle, Quad, QuadTrail, Suv, Truck
};
constexpr uint32_t kDriverClassCount = 12u;

// Riders sit astride: they lean, stand up and do tricks. The other drivers only turn the wheel.
constexpr bool IsRiderClass(DriverClass c)
{
    return (c >= DriverClass::Bike && c <= DriverClass::BikeTrail) || c == DriverClass::Quad ||
           c == DriverClass::QuadTrail;
}
constexpr bool IsBikeClass(DriverClass c) { return c >= DriverClass::Bike && c <= DriverClass::BikeTrail; }

constexpr uint32_t kBoxLeftHand  = 0x50041162u; // DpcNameId("IK_LEFTHAND")
constexpr uint32_t kBoxRightHand = 0xCB36A367u; // DpcNameId("IK_RIGHTHAND")
constexpr uint32_t kBoxLeftFoot  = 0x7442AB4Cu; // DpcNameId("IK_LEFTFOOT")
constexpr uint32_t kBoxRightFoot = 0xEF701949u; // DpcNameId("IK_RIGHTFOOT")
// Ends of the exhaust pipes, DpcNameId("SFX_EXHAUST1".."SFX_EXHAUST16") (0x005CF170)
constexpr uint32_t kMaxExhausts = 16u;
constexpr uint32_t kBoxExhaust[kMaxExhausts] = {
    0x146D8FECu, 0x192EA935u, 0x1DEFB482u, 0x03A8E487u, 0x0769F930u, 0x0A2ADFE9u, 0x0EEBC25Eu, 0x36A47FE3u,
    0x32656254u, 0x2483BD02u, 0x2042A0B5u, 0x2D01866Cu, 0x29C09BDBu, 0x3787CBDEu, 0x3346D669u, 0x3E05F0B0u};
constexpr bool IsExhaustBox(uint32_t nameCrc)
{
    for (uint32_t crc : kBoxExhaust)
        if (crc == nameCrc)
            return true;
    return false;
}
// Vehicles without such boxes have bones there: "SPINE", "SPINE1".."SPINE10" (numbers 0x32..0x35, 0x43..0x49)
constexpr uint32_t kBoneExhaust[11] = {0x863B532Cu, 0x7D5A66F0u, 0x70194029u, 0x74D85D9Eu, 0x6A9F0D9Bu, 0x6E5E102Cu,
                                       0x631D36F5u, 0x67DC2B42u, 0x5F9396FFu, 0x5B528B48u, 0x5DF7CAFFu};
// Glow sheets in front of the lamps, by the name of their material: DpcNameId("LIGHT_STOP"), "LIGHT_BACK",
// "LIGHT_POSITION", "LIGHT_HEAD". The game shows a sheet only while its lamp is lit (0x005CC780).
constexpr uint32_t kMaterialLightStop     = 0x35ABC1DFu;
constexpr uint32_t kMaterialLightBack     = 0x41F0F4B5u;
constexpr uint32_t kMaterialLightPosition = 0x6022ED97u;
constexpr uint32_t kMaterialLightHead     = 0xF2ED458Fu;
constexpr bool IsLampMaterial(uint32_t nameCrc)
{
    return nameCrc == kMaterialLightStop || nameCrc == kMaterialLightBack || nameCrc == kMaterialLightPosition ||
           nameCrc == kMaterialLightHead;
}
constexpr bool IsLampLit(uint32_t nameCrc, float brakePedal, int32_t gear, bool headlights)
{
    return (nameCrc == kMaterialLightStop && brakePedal > 0.1f) || (nameCrc == kMaterialLightBack && gear == -1) ||
           (headlights && (nameCrc == kMaterialLightPosition || nameCrc == kMaterialLightHead));
}
// The headlights of every vehicle go by the clock alone: off from 6:30 to 17:30 (0x005CBDE0; the daylight value of
// 0x005B98D0 is 1 from 23400 s to 63000 s of the day).
constexpr bool IsHeadlightHour(float hour)
{
    return hour < 6.5f || hour > 17.5f;
}
// The body and the box around it that keeps sky light off the ground (0x005CC5AF).
constexpr uint32_t kBoxBody         = 0x852F4786u; // DpcNameId("DURL")
constexpr uint32_t kBoxCarOcclusion = 0xD4A30A88u; // DpcNameId("CAR_OCCLUSION")
constexpr uint32_t kBoxFire         = 0xFB5FF755u; // DpcNameId("SFX_FIRE1"), where a damaged vehicle smokes (0x005CF270)
constexpr uint32_t kBoxDamage       = 0x36AD755Eu; // DpcNameId("DYN_DAMAGE"), what a hit must reach to shake a loose part

// Pose of a hand or foot of the driver, fixed to one part of the vehicle.
struct DriverLimbTarget
{
    int16_t part = -1; // -1: the limb stays where the animation puts it
    Mat4 inPart = {};
};

struct VehicleDriverMount
{
    DriverClass driverClass = DriverClass::None;
    Vec3f seat = {0.0f, 0.0f, 0.0f}; // Origin of the driver in the chassis: rest position of the bone "HEAD"
    DriverLimbTarget leftHand, rightHand, leftFoot, rightFoot;
};

// Where smoke and flames leave a pipe, in the chassis.
struct VehicleExhaust
{
    Vec3f position = {0.0f, 0.0f, 0.0f};
    Vec3f direction = {0.0f, 0.0f, -1.0f};
};

// Where one headlight sits: the centre of one side of a LIGHT_HEAD sheet, in the space of the part that carries it.
struct VehicleHeadlamp
{
    uint16_t part = 0u;
    Vec3f at = {0.0f, 0.0f, 0.0f};
};

struct VehicleRig
{
    uint32_t lodLinkId = 0u;
    std::vector<VehicleRigPart> parts;
    // Paints the vehicle can have, gGouraudDefault of the car shaders: the livery's alpha blends from it to the
    // livery picture.
    std::vector<Vec3f> paintColors;
    VehicleDriverMount driver;
    std::vector<VehicleExhaust> exhausts;
    bool hasFire = false;
    Vec3f fire = {0.0f, 0.0f, 0.0f}; // Where it smokes when it is damaged, in the chassis: its origin without the box
    VehicleDentMesh dents;
    std::vector<VehicleLoosePart> loose; // at most kMaxLooseParts
    std::vector<VehicleHeadlamp> headlamps; // none, or the two of the vehicle
    Vec3f occlusionHalf = {0.0f, 0.0f, 0.0f}; // Box around the chassis origin, car_occlusion.h
};

// A paint number with this bit is no line of `paintColors` but a colour itself, 0xRRGGBB (0x0044AFB0; the original tells them apart by
// their size).
constexpr uint32_t kPaintIsColour = 0x01000000u;
inline Vec3f PaintColour(uint32_t paint)
{
    return {static_cast<float>(paint >> 16u & 0xFFu) / 255.0f, static_cast<float>(paint >> 8u & 0xFFu) / 255.0f,
            static_cast<float>(paint & 0xFFu) / 255.0f};
}

// Half sizes of the box that keeps sky light off the ground: CAR_OCCLUSION, or DURL + 0.75 m, or 0.75 m (0x005CC5AF).
Vec3f CarOcclusionHalfSize(const std::vector<DpcNamedBox>& vehicleBoxes);

struct VehicleRigInput
{
    float frontRightExtraRad = 0.0f; // Added to `steerRad` for the front right wheel
    float steerRad = 0.0f;                                 // > 0 left
    float wheelSpinRad[6] = {};                            // > 0 rolling forward; FL, FR, RL, RR, second rear axle
    float suspOffset[6]   = {};                            // Wheel height above its rest height in the chassis
};

// Pose of one part: mesh space -> chassis space, plus the shift of the stretched end in mesh space.
struct VehiclePartPose
{
    Mat4 toChassis = {};
    Vec3f stretch = {0.0f, 0.0f, 0.0f};
};

// Writes `rig.parts.size()` poses.
void EvalVehicleRig(const VehicleRig& rig, const VehicleRigInput& input, VehiclePartPose* outPoses);

} // namespace fuelgx
