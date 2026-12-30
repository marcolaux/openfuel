// Host test of world_skin.h: Lod_Z clip list, Skel_Z bone names and parents, skin matrices of a flag-like object (scale 2,
// swinging cloth), palettes that inherit slots, bounds and the clip clock.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "fuelgx/world_skin.h"

using namespace fuelgx;

static int g_checks = 0;
static int g_fails = 0;
#define CHECK(cond)                                                \
    do                                                             \
    {                                                              \
        ++g_checks;                                                \
        if (!(cond))                                               \
        {                                                          \
            ++g_fails;                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                          \
    } while (0)
static bool Near(float a, float b) { return fabsf(a - b) < 1e-3f; }

template <typename T> static void Put(std::vector<uint8_t>* out, T v)
{
    const size_t at = out->size();
    out->resize(at + sizeof(v));
    memcpy(out->data() + at, &v, sizeof(v));
}

static constexpr uint32_t kPole = 0x51u, kCloth = 0x52u;

static void TestLodClips()
{
    std::vector<uint8_t> b;
    Put<uint32_t>(&b, 0u); Put<uint32_t>(&b, 0u);          // two empty lists
    Put(&b, 1.0f); Put(&b, 2.0f); Put(&b, 3.0f);           // draw range
    Put<uint32_t>(&b, 1u); Put<uint32_t>(&b, 0xAAu);       // parts
    Put<uint32_t>(&b, 0u);                                 // skeleton
    Put<uint32_t>(&b, 1u); Put<uint32_t>(&b, 2u);          // clip map
    Put<uint32_t>(&b, 0u); Put<uint32_t>(&b, 0xC1u);
    Put<uint32_t>(&b, 1u); Put<uint32_t>(&b, 0xC2u);
    Put<uint32_t>(&b, 0u); Put<uint32_t>(&b, 0xDDu);       // no second map, user define
    DpcLod lod;
    CHECK(ParseLodPayload(b.data(), b.size(), &lod));
    CHECK(lod.clipLinkIds.size() == 2u && lod.clipLinkIds[0] == 0xC1u && lod.clipLinkIds[1] == 0xC2u);
    CHECK(lod.clipKeys.size() == 2u && lod.clipKeys[0] == 0u && lod.clipKeys[1] == 1u);
    CHECK(lod.worldRefLinkId == 0xDDu && lod.partLinkIds.size() == 1u);
    CHECK(!ParseLodPayload(b.data(), b.size() - 12u, &lod));
}

static DpcSkel MakeSkeleton()
{
    std::vector<uint8_t> b(20u, 0u);
    Put<uint32_t>(&b, 3u);
    const uint32_t names[3] = {0x50u, kPole, kCloth};
    const float at[3][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.25f, 0.0f}, {-1.0f, 1.25f, 0.0f}};
    for (int32_t i = 0; i < 3; ++i)
    {
        b.resize(b.size() + 4u + 0xA0u, 0u);
        for (int k = 0; k < 16; ++k)
            Put(&b, k >= 12 && k < 15 ? at[i][k - 12] : (k % 5 == 0 ? 1.0f : 0.0f));
        Put<int32_t>(&b, 7); // not the parent
        Put<int32_t>(&b, i - 1); Put<int32_t>(&b, -1); Put<int32_t>(&b, -1);
        Put<uint32_t>(&b, names[i]);
    }
    for (int i = 0; i < 7; ++i) // empty lists: materials, two more, four of points
        Put<uint32_t>(&b, 0u);
    DpcSkel skel;
    CHECK(ParseSkelPayload(b.data(), b.size(), &skel));
    CHECK(skel.bones.size() == 3u && skel.bones[2].boneNameCrc == kCloth && skel.bones[2].treeParent == 1);
    return skel;
}

static WorldClip MakeClip()
{
    WorldClip clip;
    clip.duration = 2.0f;
    clip.loops = true;
    const float s = sinf(0.1f), c = cosf(0.1f); // 0.2 rad about X
    const Vec3f none = {0.0f, 0.0f, 0.0f};
    clip.rotations = {{0.0f, {0, 0, 0, 1}}, {0.0f, {0, 0, 0, 1}}, {1.0f, {s, 0, 0, c}}, {2.0f, {0, 0, 0, 1}}};
    clip.scales = {{0.0f, {2, 2, 2}, none, none}, {0.0f, {1, 1, 1}, none, none}};
    clip.moves = {{0.0f, {0, 0.5f, 0}, none, none}, {0.0f, {-1, 1, 0}, none, none}};
    WorldClip::Track pole, cloth;
    pole.boneCrc = kPole;
    pole.move = pole.rotation = pole.scale = {0u, 1u};
    cloth.boneCrc = kCloth;
    cloth.move = cloth.scale = {1u, 1u};
    cloth.rotation = {1u, 3u};
    clip.tracks = {pole, cloth};
    return clip;
}

static void TestSkin()
{
    DpcSkin skin;
    skin.header.bsphereCenter = {0.0f, 1.0f, 0.0f};
    skin.header.bsphereRadius = 1.0f;
    DpcSkinMeshBinding bind;
    bind.meshLinkId = 0x77u;
    bind.sections.resize(3u);
    for (DpcSkinSection& s : bind.sections)
        for (int32_t& p : s.bonePalette)
            p = -2;
    bind.sections[0].bonePalette[0] = static_cast<int32_t>(kPole);
    bind.sections[0].bonePalette[1] = static_cast<int32_t>(kCloth);
    bind.sections[1].bonePalette[0] = -1; // keeps the pole
    bind.sections[1].bonePalette[1] = static_cast<int32_t>(kPole);
    skin.bindings.push_back(bind); // section 2 names no bone: as section 1

    WorldSkinRig rig;
    CHECK(BuildWorldSkinRig({&skin}, MakeSkeleton(), MakeClip(), nullptr, false, &rig));
    const WorldSkinPalette* p0 = rig.FindPalette(0x77u, 0u);
    const WorldSkinPalette* p1 = rig.FindPalette(0x77u, 1u);
    const WorldSkinPalette* p2 = rig.FindPalette(0x77u, 2u);
    CHECK(p0 && p0->boneCount == 2u && p0->bones[0] == 1u && p0->bones[1] == 2u);
    CHECK(p1 && p1->boneCount == 2u && p1->bones[0] == 1u && p1->bones[1] == 1u);
    CHECK(p2 && p2->boneCount == 2u && p2->bones[0] == 1u && p2->bones[1] == 1u);
    CHECK(!rig.FindPalette(0x77u, 3u) && !rig.FindPalette(0x78u, 0u));

    std::vector<Mat4> pose;
    float regs[48];
    CHECK(EvalWorldSkin(rig, rig.clip, 0.0f, &pose));
    WriteSkinPalette(*p0, pose, regs);
    // Pole: twice as large, the rest height 0.25 goes to 0.5. Cloth: the pole's scale holds for it as well.
    CHECK(Near(regs[0], 2.0f) && Near(regs[5], 2.0f) && Near(regs[10], 2.0f) && Near(regs[7], 0.0f));
    CHECK(Near(regs[24], 2.0f) && Near(regs[24 + 3], 0.0f) && Near(regs[24 + 7], 0.0f));
    // The matrix for normals has no scale.
    CHECK(Near(regs[12], 1.0f) && Near(regs[17], 1.0f) && Near(regs[22], 1.0f) && Near(regs[15], 0.0f));

    CHECK(EvalWorldSkin(rig, rig.clip, 1.0f, &pose));
    WriteSkinPalette(*p0, pose, regs);
    CHECK(Near(regs[24 + 5], 2.0f * cosf(0.2f)) && Near(regs[24 + 6], -2.0f * sinf(0.2f)));
    CHECK(Near(regs[24 + 12 + 5], cosf(0.2f)) && Near(regs[24 + 12 + 9], sinf(0.2f)));
    CHECK(EvalWorldSkin(rig, rig.clip, rig.clip.TimeAt(3.0f), &pose)); // loops
    float again[48];
    WriteSkinPalette(*p0, pose, again);
    CHECK(Near(again[24 + 6], regs[24 + 6]));

    // The part's sphere, twice as large and swung, lies inside the bounds.
    CHECK(rig.boundsRadius >= 2.0f && rig.boundsRadius < 3.0f && Near(rig.boundsCenter.x, 0.0f));

    // A second clip has its own pose and widens the bounds.
    WorldClip high = MakeClip();
    high.duration = 4.0f;
    high.moves[0].value.y = 5.5f;
    WorldSkinRig two;
    CHECK(BuildWorldSkinRig({&skin}, MakeSkeleton(), MakeClip(), &high, false, &two) && !two.falls);
    CHECK(EvalWorldSkin(two, two.clip, 0.0f, &pose) && Near(pose[1].m[13], 0.0f));
    CHECK(EvalWorldSkin(two, two.second, 0.0f, &pose) && Near(pose[1].m[13], 5.0f));
    CHECK(two.boundsRadius > rig.boundsRadius + 2.0f && rig.second.tracks.empty());

    DpcSkel loop = MakeSkeleton();
    loop.bones[1].treeParent = 2;
    CHECK(!BuildWorldSkinRig({&skin}, loop, MakeClip(), nullptr, false, &rig));
}

static void TestClock()
{
    const Vec3f here = {10.0f, 0.0f, 20.0f}, there = {14.0f, 0.0f, 20.0f};
    WorldClipClock far;
    CHECK(far.Advance(here, false, 5.0f, 2.0f) == 0.0f);
    CHECK(far.Advance(here, false, 6.0f, 2.0f) == 0.0f);

    WorldClipClock a, b;
    float ta = 0.0f, tb = 0.0f;
    for (int i = 0; i < 300; ++i)
    {
        const float now = 5.0f + static_cast<float>(i) / 60.0f;
        ta = a.Advance(here, true, now, 2.0f);
        tb = b.Advance(there, true, now, 2.0f);
        CHECK(ta >= 0.0f && ta < 2.0f);
    }
    CHECK(fabsf(ta - tb) > 0.05f); // neighbours are not in step
    CHECK(a.Advance(here, true, 5.0f + 299.0f / 60.0f, 2.0f) == ta); // the shadow pass of the same frame
    CHECK(a.Advance(here, false, 20.0f, 2.0f) == ta); // stops where it is

    CHECK(IsFlagName(DpcNameId("DRAPEAU_SKIN")) && IsFlagName(DpcNameId("CHECKPOINT_FLAG_RIGHT02")));
    CHECK(!IsFlagName(DpcNameId("IT_DISCOVERY")) && !IsFlagName(0u));

    // A long clip does not wait: it moves from the first picture on
    WorldClipClock slow;
    const float start = slow.Advance(here, true, 5.0f, 33.0f);
    CHECK(start > 0.0f && start < 33.0f);
    CHECK(fabsf(slow.Advance(here, true, 5.05f, 33.0f) - start - 0.05f) < 1e-4f);
}

// The fire tower: the rest pose of a bone is a tenth of the model's size, and so is its clip. The piece stays as large as it is.
static void TestScaledRest()
{
    DpcSkel skel = MakeSkeleton();
    for (int k = 0; k < 11; k += 5)
        skel.bones[1].inverseBindMatrix[k] = 0.1f;
    WorldClip clip = MakeClip();
    clip.scales[0].value = {0.1f, 0.1f, 0.1f};
    DpcSkin skin;
    DpcSkinMeshBinding bind;
    bind.meshLinkId = 0x77u;
    bind.sections.resize(1u);
    for (int32_t& p : bind.sections[0].bonePalette)
        p = -2;
    bind.sections[0].bonePalette[0] = static_cast<int32_t>(kPole);
    skin.bindings.push_back(bind);
    WorldSkinRig rig;
    CHECK(BuildWorldSkinRig({&skin}, skel, clip, nullptr, false, &rig));
    std::vector<Mat4> pose;
    CHECK(EvalWorldSkin(rig, rig.clip, 0.0f, &pose));
    CHECK(Near(pose[1].m[0], 1.0f) && Near(pose[1].m[5], 1.0f) && Near(pose[1].m[10], 1.0f));
    CHECK(Near(pose[1].m[13], 0.25f)); // its rest height 0.25 goes to 0.5
}

int main()
{
    TestLodClips();
    TestSkin();
    TestScaledRest();
    TestClock();
    printf("world_skin_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
