// fuelgx/pilot_pose.h
//
// Pose of the driver (IT_PILOT_SKIN of DATAS/PILOT.DPC) in a vehicle, as the PC game builds it:
//   - The body plays the Animation_Z clip "PILOT_<set>IDLE" of the vehicle's DriverClass (BUGGY, BUGGYROAD, BIKE,
//     BIKEROAD, BIKECHOPPER, BIKETRAIL, MUSCLE, QUAD, QUADTRAIL, SUV, TRUCK), with up to two others blended over it
//     (pilot_motion.h). The clips also scale the body (buggies: 0.9).
//   - The driver's origin is the vehicle bone "HEAD".
//   - Hands and feet go to the boxes IK_LEFTHAND, IK_RIGHTHAND, IK_LEFTFOOT and IK_RIGHTFOOT in the headers of the
//     vehicle's part meshes (hands: steering wheel or handlebar) [D 0x006032F0]. A box is the full pose of the hand
//     or foot bone in the space of its part, so hands follow the steering. Arms and legs bend by two-bone IK.
//
// Conventions: row vectors (`v' = v * M`), driver space = chassis space moved to the seat (+X left, +Y up, +Z front).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <vector>

#include "fuelgx/vehicle_rig.h"

namespace fuelgx
{

// One Animation_Z record: keys of the bones' parent-relative transforms.
struct PilotClip
{
    // Fixed point as in the archive: the drivers have almost 200,000 keys.
    struct VecKey
    {
        VecKey() = default;
        VecKey(float t, const Vec3f& v);
        Vec3f value() const { return {v[0] / 4096.0f, v[1] / 4096.0f, v[2] / 4096.0f}; }
        float time;
        int16_t v[3];
    };
    struct RotKey
    {
        RotKey() = default;
        RotKey(float t, const Vec4f& unit);
        float time;
        int16_t q[4]; // x, y, z, w; any length
    };
    struct Track
    {
        uint32_t boneCrc = 0u;
        uint16_t moveStart = 0u, moveCount = 0u;
        uint16_t rotStart = 0u, rotCount = 0u;
        uint16_t scaleStart = 0u, scaleCount = 0u;
    };
    float duration = 0.0f;
    bool loops = true; // Else it holds the last key
    std::vector<RotKey> rotations;
    std::vector<VecKey> scales;
    std::vector<VecKey> moves;
    std::vector<Track> tracks;
};

bool ParsePilotClip(const uint8_t* body, size_t size, PilotClip* out);

struct PilotSkeletonBone
{
    int32_t parent = -1; // Always a lower index
    uint32_t nameCrc = 0u;
    Mat4 rest = {};      // Bone space -> model space
    Mat4 inverseRest = {};
};

struct PilotSkeleton
{
    std::vector<PilotSkeletonBone> bones;
    int32_t FindBone(uint32_t nameCrc) const;
};

// Bone transforms (bone space -> model space) of a looping clip; bones without a track keep their rest pose.
bool EvalClipPose(const PilotSkeleton& skeleton, const PilotClip& clip, float timeSec, Mat4* outBones);

// One playing animation. Layers are blended one after the other over the first.
struct PilotLayer
{
    const PilotClip* clip = nullptr;
    float time = 0.0f;
    float weight = 1.0f;
};

// The upper body of riders does not follow the animation at once, and partly keeps upright (0x005D5800).
struct PilotChest
{
    bool upright = false;
    float share = 1.0f;       // Of the way to upright: 0.5 on bikes, 1 on quads
    float up[2] = {0.0f, 1.0f}; // The world's up in the vehicle: to its left, up
    float follow = 1.0f;      // Share of the way to the new pose in this frame
    float* memory = nullptr;  // [4] rotation of the bone in its parent, kept between frames
};

struct PilotPoseInput
{
    const PilotLayer* layers = nullptr;
    uint32_t layerCount = 0u;
    const PilotChest* chest = nullptr;
    const VehiclePartPose* partPoses = nullptr; // Poses of the vehicle's parts; null leaves hands and feet to the clip
};

// Writes `skeleton.bones.size()` bone transforms, bone space -> driver space.
bool EvalPilotPose(const PilotSkeleton& skeleton, const VehicleDriverMount& mount, const PilotPoseInput& input,
                   Mat4* outBones);

} // namespace fuelgx
