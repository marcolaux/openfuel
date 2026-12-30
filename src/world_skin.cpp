#include "fuelgx/world_skin.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef __vita__
#include "fuelgx/gxm_engine.h"
#endif

namespace fuelgx
{

namespace
{

Mat4 Multiply(const Mat4& a, const Mat4& b)
{
    Mat4 r = {};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            for (int k = 0; k < 4; ++k)
                r.m[i * 4 + j] += a.m[i * 4 + k] * b.m[k * 4 + j];
    return r;
}

// Rest matrices have a scale, too: the pieces of the fire tower and one part of the second barn (0.08 and 0.05).
Mat4 InverseAffine(const Mat4& a)
{
    const float* m = a.m;
    Mat4 r = {};
    const float c0 = m[5] * m[10] - m[6] * m[9], c1 = m[6] * m[8] - m[4] * m[10], c2 = m[4] * m[9] - m[5] * m[8];
    const float det = m[0] * c0 + m[1] * c1 + m[2] * c2;
    const float inv = det != 0.0f ? 1.0f / det : 0.0f;
    r.m[0] = c0 * inv;
    r.m[1] = (m[2] * m[9] - m[1] * m[10]) * inv;
    r.m[2] = (m[1] * m[6] - m[2] * m[5]) * inv;
    r.m[4] = c1 * inv;
    r.m[5] = (m[0] * m[10] - m[2] * m[8]) * inv;
    r.m[6] = (m[2] * m[4] - m[0] * m[6]) * inv;
    r.m[8] = c2 * inv;
    r.m[9] = (m[1] * m[8] - m[0] * m[9]) * inv;
    r.m[10] = (m[0] * m[5] - m[1] * m[4]) * inv;
    for (int j = 0; j < 3; ++j)
        r.m[12 + j] = -(m[12] * r.m[j] + m[13] * r.m[4 + j] + m[14] * r.m[8 + j]);
    r.m[15] = 1.0f;
    return r;
}

// The bounding spheres of the parts, moved by every used bone at 16 times of each clip.
void ComputeBounds(const std::vector<const DpcSkin*>& skins, WorldSkinRig* rig)
{
    constexpr int kSteps = 16;
    std::vector<bool> used(rig->skeleton.bones.size(), false);
    for (const auto& kv : rig->palettes)
        for (const WorldSkinPalette& p : kv.second)
            for (uint32_t k = 0u; k < p.boneCount; ++k)
                used[p.bones[k]] = true;
    struct Sphere { float c[3]; float r; };
    std::vector<Sphere> spheres;
    std::vector<Mat4> skin;
    for (int s = 0; s < (rig->second.tracks.empty() ? kSteps : 2 * kSteps); ++s)
    {
        const WorldClip& clip = s < kSteps ? rig->clip : rig->second;
        const float steps = static_cast<float>(s < kSteps ? kSteps : kSteps - 1); // the end of the fall counts, too
        if (!EvalWorldSkin(*rig, clip, clip.duration * static_cast<float>(s % kSteps) / steps, &skin))
            return;
        for (size_t b = 0u; b < skin.size(); ++b)
        {
            const float* m = skin[b].m;
            const float scale = std::sqrt(std::max({m[0] * m[0] + m[1] * m[1] + m[2] * m[2],
                                                    m[4] * m[4] + m[5] * m[5] + m[6] * m[6],
                                                    m[8] * m[8] + m[9] * m[9] + m[10] * m[10]}));
            for (size_t i = 0u; used[b] && i < skins.size(); ++i)
            {
                const Vec3f& c = skins[i]->header.bsphereCenter;
                Sphere sphere;
                for (int j = 0; j < 3; ++j)
                    sphere.c[j] = c.x * m[j] + c.y * m[4 + j] + c.z * m[8 + j] + m[12 + j];
                sphere.r = skins[i]->header.bsphereRadius * scale;
                spheres.push_back(sphere);
            }
        }
    }
    if (spheres.empty())
        return;
    float center[3];
    for (int j = 0; j < 3; ++j)
    {
        float lo = spheres[0].c[j], hi = lo;
        for (const Sphere& s : spheres)
        {
            lo = std::min(lo, s.c[j]);
            hi = std::max(hi, s.c[j]);
        }
        center[j] = 0.5f * (lo + hi);
    }
    rig->boundsCenter = {center[0], center[1], center[2]};
    for (const Sphere& s : spheres)
    {
        const float dx = s.c[0] - center[0], dy = s.c[1] - center[1], dz = s.c[2] - center[2];
        rig->boundsRadius = std::max(rig->boundsRadius, std::sqrt(dx * dx + dy * dy + dz * dz) + s.r);
    }
}

} // namespace

bool BuildWorldSkinRig(const std::vector<const DpcSkin*>& skins, const DpcSkel& skel, const WorldClip& clip,
                       const WorldClip* second, bool falls, WorldSkinRig* out)
{
    *out = WorldSkinRig();
    if (skel.bones.empty() || skel.bones.size() > 255u || clip.tracks.empty())
        return false;
    for (size_t b = 0u; b < skel.bones.size(); ++b)
    {
        const DpcSkelBone& src = skel.bones[b];
        PilotSkeletonBone bone;
        bone.nameCrc = src.boneNameCrc;
        bone.parent = src.treeParent;
        std::memcpy(bone.rest.m, src.inverseBindMatrix, sizeof(bone.rest.m)); // holds the rest pose in model space
        if (bone.parent < -1 || bone.parent >= static_cast<int32_t>(b))
            return false;
        for (const float v : bone.rest.m)
            if (!std::isfinite(v))
                return false;
        bone.inverseRest = InverseAffine(bone.rest);
        out->skeleton.bones.push_back(bone);
    }
    out->clip = clip;
    if (second)
        out->second = *second;
    if (falls && !out->second.tracks.empty())
    {
        out->falls = true;
        out->boxes = skel.restBoxes;
        out->boxBones = skel.restBoxBones;
    }
    for (const DpcSkin* skin : skins)
    {
        for (const DpcSkinMeshBinding& bind : skin->bindings)
        {
            std::vector<WorldSkinPalette>& groups = out->palettes[bind.meshLinkId];
            WorldSkinPalette current; // slots left out (-1, or behind the end mark -2) keep the bone of the section before
            for (const DpcSkinSection& section : bind.sections)
            {
                uint32_t k = 0u;
                for (; k < kMaxSkinPaletteBones && section.bonePalette[k] != -2; ++k)
                    if (section.bonePalette[k] != -1)
                        current.bones[k] = static_cast<uint8_t>(
                            std::max(0, out->skeleton.FindBone(static_cast<uint32_t>(section.bonePalette[k]))));
                current.boneCount = std::max(current.boneCount, static_cast<uint8_t>(k));
                groups.push_back(current);
            }
        }
    }
    ComputeBounds(skins, out);
    return !out->palettes.empty();
}

bool EvalWorldSkin(const WorldSkinRig& rig, const WorldClip& clip, float timeSec, std::vector<Mat4>* out)
{
    out->resize(rig.skeleton.bones.size());
    if (!EvalWorldClip(rig.skeleton, clip, timeSec, out->data()))
        return false;
    for (size_t b = 0u; b < out->size(); ++b)
        (*out)[b] = Multiply(rig.skeleton.bones[b].inverseRest, (*out)[b]);
    return true;
}

void WriteSkinPalette(const WorldSkinPalette& palette, const std::vector<Mat4>& skin, float* outRegs)
{
    for (uint32_t k = 0u; k < palette.boneCount; ++k)
    {
        const float* m = skin[palette.bones[k]].m;
        float* const reg = outRegs + k * 24u;
        for (int row = 0; row < 3; ++row)
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                const float* const a = m + 4 * axis;
                const float len = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                reg[row * 4 + axis] = a[row];
                reg[12 + row * 4 + axis] = len > 0.0f ? a[row] / len : 0.0f;
            }
            reg[row * 4 + 3] = m[12 + row];
            reg[12 + row * 4 + 3] = 0.0f;
        }
    }
}

bool IsFlagName(uint32_t nameCrc)
{
    for (const char* name : {"DRAPEAU_SKIN", "CHECKPOINT_FLAG_LEFT", "CHECKPOINT_FLAG_RIGHT", "CHECKPOINT_FLAG_LEFT02", "CHECKPOINT_FLAG_RIGHT02"})
        if (nameCrc == DpcNameId(name))
            return true;
    return false;
}

float WorldClipClock::Advance(const Vec3f& pivot, bool runs, float worldTime, float duration)
{
    constexpr float kLongestWaitSeconds = 6.0f;
    constexpr float kLongestStep = 0.1f; // an object that comes back into view goes on where it stopped
    if (runs && duration > 0.0f)
    {
        if (lastWorldTime < 0.0f)
        {
            const float place = pivot.x * 0.37f + pivot.z * 0.61f;
            const float share = place - std::floor(place);
            // Flags wait for their turn; vultures (33 s) and wind wheels (7 s) would stand still for too long, they start on the way.
            clipTime = duration > kLongestWaitSeconds ? duration * share : -duration * share;
        }
        else
        {
            clipTime += std::min(std::max(worldTime - lastWorldTime, 0.0f), kLongestStep);
            if (clipTime >= duration)
                clipTime = std::fmod(clipTime, duration);
        }
        lastWorldTime = worldTime;
    }
    return std::max(clipTime, 0.0f);
}

#ifdef __vita__

void WorldSkinUploader::BeginObject(const WorldSkinRig* rig, WorldClipClock* clock, const Vec3f& pivot, float distance,
                                    float worldTime, const FallenNodes* fallen, uint32_t nodeLinkId, bool second)
{
    rig_ = rig;
    clip_ = rig ? &rig->clip : nullptr;
    skin_.clear();
    uploaded_ = WorldSkinPalette();
    if (!rig)
        return;
    if (!rig->falls)
    {
        if (second && !rig->second.tracks.empty())
            clip_ = &rig->second;
        clipTime_ = clock->Advance(pivot, !rig->flag || distance <= kFlagClipDistance, worldTime, clip_->duration);
        return;
    }
    const auto it = fallen ? fallen->find(nodeLinkId) : FallenNodes::const_iterator();
    const bool falls = fallen && it != fallen->end();
    clip_ = falls ? &rig->second : &rig->clip;
    clipTime_ = falls ? rig->second.TimeAt(it->second) : 0.0f; // asleep until then
}

void WorldSkinUploader::Upload(Renderer* r, const WorldSkinPalette* palette)
{
    if (rig_ && palette && palette->boneCount != 0u && skin_.empty() && !EvalWorldSkin(*rig_, *clip_, clipTime_, &skin_))
        skin_.clear();
    if (!palette || palette->boneCount == 0u || skin_.empty())
    {
        if (!identity_)
            UploadIdentityBonePalette(r);
        identity_ = true;
        uploaded_ = WorldSkinPalette();
        return;
    }
    if (std::memcmp(&uploaded_, palette, sizeof(uploaded_)) == 0)
        return;
    r->ReleaseOverlappingStateBlocks(19u);
    r->ReleaseOverlappingStateBlocks(28u);
    if (uint8_t* block = static_cast<uint8_t*>(r->AcquireStateBlock(19)))
        WriteSkinPalette(*palette, skin_, reinterpret_cast<float*>(block + 0x10u));
    if (uint8_t* morph = static_cast<uint8_t*>(r->AcquireStateBlock(28)))
        std::memset(morph + 0x10u, 0, 16u);
    uploaded_ = *palette;
    identity_ = false;
}

#endif

} // namespace fuelgx
