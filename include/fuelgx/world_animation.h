// fuelgx/world_animation.h
//
// Animation_Z records of placed world objects (flags, wind wheels, barns and pylons that a storm knocks down), read whole
// (0x007C4980): unlike the driver's clips (pilot_pose.h) they turn bones by curves of angles, hide meshes and carry
// messages for sounds, dust and the part of the clip that goes on for ever.
//
// The scenery that falls is of class IT_ANIMATED in clone.tsc. Its Lod_Z names two clips: 0 stands, 334 falls. An object
// waits asleep in clip 0 until the player's vehicle drives into the volume above it whose user define says
// STARTANIMATED (0x00570AE0), falls once (0x00518170) and stands again when a race starts (0x00517F80).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "fuelgx/pilot_pose.h"

namespace fuelgx
{

constexpr uint32_t kClipStanding = 0u;   // keys of the clip map of a Lod_Z
constexpr uint32_t kClipFalling = 0x14Eu;
constexpr uint32_t kClipFound = 0x14Fu; // the sign at a vista point (vista_signs.h)

struct WorldClip
{
    struct RotKey
    {
        float time;
        float q[4];
    };
    struct CurveKey // Euler angles in radians or a vector; tangents over the time to the neighbour
    {
        float time;
        Vec3f value, in, out;
    };
    struct Span
    {
        uint16_t start = 0u, count = 0u;
    };
    struct Track
    {
        uint32_t boneCrc = 0u;
        Span move, rotation, angles, scale;
    };
    struct Message
    {
        enum class Kind : uint8_t
        {
            Particles, // `name` of a Particles_Z
            Sound,     // `name` of a Sound_Z
        };
        float time = 0.0f;
        Kind kind = Kind::Sound;
        uint32_t boneCrc = 0u;
        uint32_t name = 0u;
        float volume = 1.0f;
    };
    struct VisibilityKey
    {
        float time;
        bool visible;
    };
    struct VisibilityTrack
    {
        uint32_t mesh = 0u; // name of the Mesh_Z; WorldSkinRig::second: its link
        Span keys;
    };

    float duration = 0.0f;
    bool loops = false;     // from the start, by its flag
    float tailStart = -1.0f; // the messages 0x0C and 0x0D: from `tailEnd` back to `tailStart` for ever; < 0: no such part
    float tailEnd = -1.0f;
    std::vector<RotKey> rotations;
    std::vector<CurveKey> angles, scales, moves;
    bool scalesStep = false, movesStep = false; // no curve: the value holds until the next key
    std::vector<Track> tracks;
    std::vector<Message> messages; // by time
    std::vector<VisibilityKey> visibilityKeys;
    std::vector<VisibilityTrack> visibility;

    // Where the clip is `played` seconds after its start.
    float TimeAt(float played) const;
    bool MeshVisible(uint32_t mesh, float time) const;
};

bool ParseWorldClip(const uint8_t* body, size_t size, WorldClip* out);

// Rotation of the angles x, y, z (0x00645730): about z first, x last.
void QuaternionOfAngles(const Vec3f& angles, float out[4]);

// Bone transforms (bone space -> model space) at `time` of the clip; what a track leaves out stays as at rest.
bool EvalWorldClip(const PilotSkeleton& skeleton, const WorldClip& clip, float time, Mat4* outBones);

} // namespace fuelgx
