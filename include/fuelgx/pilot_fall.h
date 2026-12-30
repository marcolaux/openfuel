// fuelgx/pilot_fall.h
//
// The rider who falls off at a wreck. The original hands the body to its solver as ten bodies with joints (0x005C8B30,
// 0x00605650), with the speed of the vehicle. Here it is thirteen points at the joints, held together by lengths: enough
// for the second until the vehicle is put back. Look only. No Vita headers.
#pragma once

#include <cstdint>

#include "fuelgx/pilot_pose.h"
#include "fuelgx/retail_vehicle_dynamics.h"

namespace fuelgx
{

constexpr uint32_t kMaxPilotFallBones = 64u;

struct PilotFall
{
    // Shoulders, hips, head, elbows, hands, knees, feet; left before right
    enum : uint32_t { kShoulder = 0u, kHip = 2u, kHead = 4u, kElbow = 5u, kHand = 7u, kKnee = 9u, kFoot = 11u, kPoints = 13u };
    // Torso, head, upper and lower arms, upper and lower legs
    enum : uint32_t { kTorso = 0u, kHeadPart = 1u, kUpperArm = 2u, kLowerArm = 4u, kThigh = 6u, kShin = 8u, kSegments = 10u };

    bool active = false;
    Vec3f origin = {0.0f, 0.0f, 0.0f}; // world; the points are relative to it
    Vec3f at[kPoints] = {};
    Vec3f before[kPoints] = {};        // a step ago
    Vec3f start[kPoints] = {};
    bool free[kPoints] = {};           // has left the box of the vehicle
    uint32_t boneCount = 0u;
    uint8_t segment[kMaxPilotFallBones] = {};
    Mat4 skin[kMaxPilotFallBones] = {}; // at the start, mesh to `origin`
};

// Lets go of the vehicle. `skin`: rest pose of the mesh to driver space, for each bone; `world`: driver space to world.
bool StartPilotFall(const PilotSkeleton& skeleton, const Mat4* skin, const Mat4& world, const Vec3f& velocity, float dt,
                    PilotFall* fall);

using PilotGroundFn = float (*)(void* user, float x, float z);
struct PilotFallBox // of the vehicle
{
    Vec3f center = {0.0f, 0.0f, 0.0f};
    Vec3f axes[3] = {};
    Vec3f half = {0.0f, 0.0f, 0.0f};
};
// The ball around all points, world, as far as they move in a step: what stands in it can stop the body.
void PilotFallReach(const PilotFall& fall, Vec3f* centre, float* radius);
// `solids`: what else stands in the way. Bushes give way, faces stop from both sides.
void StepPilotFall(PilotFall* fall, PilotGroundFn ground, void* user, const PilotFallBox* vehicle, float dt,
                   const RetailObstacle* solids = nullptr, int solidCount = 0);

// `outSkin`: boneCount matrices, mesh to `*outWorld`
void PosePilotFall(const PilotFall& fall, Mat4* outSkin, Mat4* outWorld);

} // namespace fuelgx
