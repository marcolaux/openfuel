// fuelgx/world_skin.h
//
// Placed world objects with bones (flags, checkpoint flags): Lod_Z -> Skin_Z -> Skel_Z and the Animation_Z of the Lod.
//   - The skeleton of a Skin_Z is the second link of its object header. The Lod's own skeleton link is 0 for them.
//   - The Lod body names its clips in a map {index, Animation_Z} (`DpcLod::clipLinkIds`). Clip 0 plays all the time; an
//     object that falls (falling_scenery.h) stands still in it and has a second one, as has the sign at a vista point (vista_signs.h).
//   - The clip also holds the size: the flag bone is scaled by 2, so a flag drawn without its clip is half as large.
// Vertices are in model space of the rest pose; the skin matrix is inverseRest * pose (row vectors).
#pragma once

#include <stdint.h>

#include <unordered_map>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/pilot_pose.h"
#include "fuelgx/world_animation.h"

namespace fuelgx
{

constexpr uint32_t kMaxSkinPaletteBones = 21u; // BlendMatPacket_Z

// Clips of flags run up to this distance. Measured in the trace: those at 21 m and 23 m move, those at 73 m and more do not.
constexpr float kFlagClipDistance = 50.0f;

// Flags have a class of their own in the original, BaseSharingPlayAnimAgent_G (0x005433C0). `nameCrc`: of the Lod_Z.
bool IsFlagName(uint32_t nameCrc);

struct WorldSkinPalette // of one draw group
{
    uint8_t boneCount = 0;
    uint8_t bones[kMaxSkinPaletteBones] = {}; // indices into WorldSkinRig::skeleton
};

struct WorldSkinRig // of one Lod_Z, shared by all its nodes
{
    PilotSkeleton skeleton;
    WorldClip clip;
    bool falls = false;
    bool flag = false; // stands still beyond kFlagClipDistance
    WorldClip second; // Without tracks: none. Of an object that falls, the fall. Its `visibility` tracks name Mesh_Z links, not names
    std::vector<DpcCollisionBox> boxes; // That move with a bone, as they lie at rest; of objects that fall
    std::vector<uint8_t> boxBones;
    Vec3f boundsCenter = {0.0f, 0.0f, 0.0f}; // over the whole of both clips, node space
    float boundsRadius = 0.0f;
    std::unordered_map<uint32_t, std::vector<WorldSkinPalette>> palettes; // by Mesh_Z link, one per draw group

    const WorldSkinPalette* FindPalette(uint32_t meshLinkId, uint32_t groupIndex) const
    {
        const auto it = palettes.find(meshLinkId);
        return (it != palettes.end() && groupIndex < it->second.size()) ? &it->second[groupIndex] : nullptr;
    }
};

// `skins`: the parts of the Lod. `second`: may be null. `falls`: the object waits in the first moment of `clip` and falls by `second`.
bool BuildWorldSkinRig(const std::vector<const DpcSkin*>& skins, const DpcSkel& skel, const WorldClip& clip,
                       const WorldClip* second, bool falls, WorldSkinRig* out);

// One skin matrix per bone of the skeleton. `clip`: of the rig.
bool EvalWorldSkin(const WorldSkinRig& rig, const WorldClip& clip, float timeSec, std::vector<Mat4>* out);

// Seconds since the start of the objects that have started to fall, by Node_Z link.
using FallenNodes = std::unordered_map<uint32_t, float>;

// Whether this object is on its way down at the moment.
inline bool IsFalling(const WorldSkinRig* rig, const FallenNodes* fallen, uint32_t nodeLinkId)
{
    if (!rig || !rig->falls || !fallen)
        return false;
    const auto it = fallen->find(nodeLinkId);
    return it != fallen->end() && it->second < rig->second.duration;
}

// The 6 vec4 per bone of BlendMatPacket_Z (state block 19): 3x4 position matrix, then 3x4 rotation without the scale.
void WriteSkinPalette(const WorldSkinPalette& palette, const std::vector<Mat4>& skin, float* outRegs);

// Clip clock of one placed object. It runs only while the object is drawn, a flag's only near the camera, and starts after
// a delay that depends on the place so that neighbours do not move in step (their phases differ in the trace).
struct WorldClipClock
{
    float clipTime = 0.0f;
    float lastWorldTime = -1.0f; // < 0: has not run yet
    float Advance(const Vec3f& pivot, bool runs, float worldTime, float duration);
};

#ifdef __vita__

struct Renderer;

// Keeps state block 19 right for a series of skinned draws and avoids uploads of equal palettes.
class WorldSkinUploader
{
public:
    // `fallen`: may be null. `second`: what does not fall plays its second clip.
    void BeginObject(const WorldSkinRig* rig, WorldClipClock* clock, const Vec3f& pivot, float distance,
                     float worldTime, const FallenNodes* fallen, uint32_t nodeLinkId, bool second = false);
    bool MeshVisible(uint32_t meshLinkId) const { return !clip_ || clip_->MeshVisible(meshLinkId, clipTime_); }
    void Upload(Renderer* r, const WorldSkinPalette* palette); // null: rest pose
    void Invalidate() // another state block took the registers
    {
        uploaded_ = WorldSkinPalette();
        identity_ = false;
    }

private:
    const WorldSkinRig* rig_ = nullptr;
    const WorldClip* clip_ = nullptr; // the one that plays
    float clipTime_ = 0.0f;
    std::vector<Mat4> skin_; // empty until the object's first skinned draw
    WorldSkinPalette uploaded_;
    bool identity_ = false;
};

#endif

} // namespace fuelgx
