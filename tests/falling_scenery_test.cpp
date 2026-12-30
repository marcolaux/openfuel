// Scenery that falls (falling_scenery.h, world_animation.h): the clip records, which objects a race starts, what the start, the fall
// and the reset do to the picture and to the solid boxes, and, when the game data is there, all objects of the real map.
#include "fuelgx/falling_scenery.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace fuelgx;

namespace
{

int g_checks = 0, g_failures = 0;

void Check(bool ok, const char* what)
{
    ++g_checks;
    if (!ok)
    {
        fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

std::string FindRetailGameDir()
{
    const char* env = std::getenv("FUEL_GAME_DIR");
    const char* home = std::getenv("HOME");
    const std::string dir = env && env[0] != '\0' ? env : home ? std::string(home) + "/Projects/fuel-game" : std::string();
    FILE* const f = dir.empty() ? nullptr : fopen((dir + "/WORLD/USA1.DPC").c_str(), "rb");
    if (f)
        fclose(f);
    return f ? dir : std::string();
}

bool Near(float a, float b, float tolerance = 1.0e-3f) { return std::fabs(a - b) < tolerance; }

template <typename T> void Put(std::vector<uint8_t>* out, T v)
{
    const size_t at = out->size();
    out->resize(at + sizeof(v));
    memcpy(out->data() + at, &v, sizeof(v));
}

constexpr uint32_t kRoot = 0x50u, kArm = 0x51u, kDust = 0xD0u, kCrash = 0x50Du, kBolt = 0xB0u;

// 2 s long: the arm turns by 90 degrees about z in the first second, the rest repeats from 1.5 s on. Dust at once and at .5 s,
// a sound at .5 s; a mesh is there for the first .2 s only.
std::vector<uint8_t> ClipBody()
{
    std::vector<uint8_t> b;
    Put(&b, 2.0f), Put(&b, 1.0f), Put<uint16_t>(&b, 0u), Put<uint16_t>(&b, 0u);
    Put<uint32_t>(&b, 0u); // quaternions
    Put<uint32_t>(&b, 2u); // angles
    const float quarter = 1.5707963f;
    for (int k = 0; k < 2; ++k)
    {
        Put(&b, static_cast<float>(k));
        for (int i = 0; i < 9; ++i)
            Put(&b, i == 2 && k == 1 ? quarter : 0.0f);
    }
    for (int i = 0; i < 2; ++i) // scales, moves
        Put<uint16_t>(&b, 0u), Put<uint32_t>(&b, 0u);
    Put<uint32_t>(&b, 4u); // groups of messages
    const auto message = [&](uint32_t id, uint32_t sound, float volume, uint32_t particles)
    { Put(&b, id), Put(&b, sound), Put<uint32_t>(&b, 0u), Put(&b, volume), Put(&b, particles); };
    Put(&b, 0.5f), Put<uint32_t>(&b, 2u), message(0x24u, kCrash, 1.0f, 0u), message(0x20u, 0u, 0.0f, kDust);
    Put(&b, 0.0f), Put<uint32_t>(&b, 1u), message(0x20u, 0u, 0.0f, kDust);
    Put(&b, 1.5f), Put<uint32_t>(&b, 1u), message(0x0Cu, 0u, 0.0f, 0u);
    Put(&b, 2.0f), Put<uint32_t>(&b, 1u), message(0x0Du, 0u, 0.0f, 0u);
    for (int s = 0; s < 7; ++s)
    {
        Put<uint16_t>(&b, 0u), Put<uint32_t>(&b, s == 5 ? 2u : 0u);
        for (int k = 0; s == 5 && k < 2; ++k)
            Put(&b, 0.2f * static_cast<float>(k)), Put<int16_t>(&b, k == 0), Put<int16_t>(&b, 0), Put<uint32_t>(&b, 0u);
    }
    Put<uint32_t>(&b, 1u); // tracks
    Put(&b, kArm), Put<uint32_t>(&b, 0u);
    const uint16_t spans[5][2] = {{0u, 0u}, {0u, 0u}, {0u, 2u}, {0u, 0u}, {0u, 4u}};
    for (const auto& span : spans)
        Put(&b, span[0]), Put(&b, span[1]);
    Put<uint32_t>(&b, 0u);
    Put<uint32_t>(&b, 1u), Put(&b, kBolt), Put<uint32_t>(&b, 0u), Put<uint16_t>(&b, 0u), Put<uint16_t>(&b, 2u);
    Put<uint32_t>(&b, 0u);
    return b;
}

Mat4 At(float x, float y, float z, float scale = 1.0f)
{
    Mat4 m = {};
    m.m[0] = m.m[5] = m.m[10] = scale;
    m.m[12] = x, m.m[13] = y, m.m[14] = z, m.m[15] = 1.0f;
    return m;
}

DpcCollisionBox Box(float y, bool ofBone)
{
    DpcCollisionBox box;
    box.rows[0][0] = box.rows[1][1] = box.rows[2][2] = 1.0f;
    box.rows[1][3] = y;
    box.half[0] = box.half[2] = 0.5f, box.half[1] = 2.0f;
    box.flags = 7u;
    box.ofBone = ofBone;
    return box;
}

void TestClip()
{
    const std::vector<uint8_t> body = ClipBody();
    WorldClip clip;
    Check(ParseWorldClip(body.data(), body.size(), &clip), "clip is read");
    Check(!ParseWorldClip(body.data(), body.size() - 4u, &clip), "a cut clip is refused");
    ParseWorldClip(body.data(), body.size(), &clip);
    Check(clip.messages.size() == 3u && clip.messages[0].name == kDust && clip.messages[1].name == kCrash && clip.messages[2].name == kDust,
          "messages by time, the ones of the tail are none");
    Check(clip.messages[1].boneCrc == kArm && clip.messages[1].volume == 1.0f, "messages know their bone");
    Check(clip.TimeAt(-1.0f) == 0.0f && clip.TimeAt(1.7f) == 1.7f && Near(clip.TimeAt(2.2f), 1.7f) && Near(clip.TimeAt(2.7f), 1.7f),
          "the tail repeats, the fall does not");
    clip.tailStart = clip.tailEnd = -1.0f;
    Check(clip.TimeAt(9.0f) == 2.0f, "without a tail it holds its end");
    Check(clip.MeshVisible(kBolt, 0.1f) && !clip.MeshVisible(kBolt, 0.3f) && clip.MeshVisible(1u, 0.3f), "a mesh goes at its time");
}

// A scene with one object in a start box: a foundation and an arm that falls.
struct Scene
{
    WorldScene ws;
    DpcScene geom;
    RaceCourseObjects objects;
    WorldSkinRig rig;
    ParticlesDef dust;
    PhysicWorldIndex index;

    Scene()
    {
        const auto node = [&](uint32_t id, uint32_t parent, uint32_t object, const char* text, const Mat4& world, float scale)
        {
            WorldNode n;
            n.linkId = id, n.parentLinkId = parent, n.objectLinkId = object, n.worldMatrix = world, n.worldScale = scale;
            n.flags = kNodeCollides;
            if (text)
            {
                n.userDefineLinkId = 100u + id;
                WorldUserDefine u;
                u.linkId = n.userDefineLinkId, u.text = text;
                ws.userDefines.push_back(u);
            }
            ws.nodes.push_back(n);
        };
        node(1u, 900u, 12u, "CONDITION_OBJECT\r\nSTARTANIMATED", At(0.0f, 0.0f, 0.0f, 50.0f), 50.0f);
        node(2u, 1u, 20u, nullptr, At(100.0f, 10.0f, 0.0f, 2.0f), 2.0f);
        node(3u, 900u, 12u, "STARTANIMATEDX", At(0.0f, 0.0f, 0.0f, 50.0f), 50.0f);
        node(4u, 3u, 20u, nullptr, At(-100.0f, 10.0f, 0.0f, 2.0f), 2.0f);
        objects.volumes.resize(1u);
        objects.volumes[0].linkId = 12u;
        objects.volumes[0].box = At(0.0f, 0.0f, 0.0f);

        DpcLod lod;
        lod.linkId = 20u;
        lod.collisionBoxes = {Box(0.5f, false), Box(4.0f, true)};
        geom.lods.push_back(lod);
        BuildPhysicWorldIndex(ws, geom, &index);

        const std::vector<uint8_t> body = ClipBody();
        ParseWorldClip(body.data(), body.size(), &rig.second);
        rig.falls = true;
        rig.skeleton.bones.resize(2u);
        for (PilotSkeletonBone& bone : rig.skeleton.bones)
            bone.rest = bone.inverseRest = At(0.0f, 0.0f, 0.0f);
        rig.skeleton.bones[0].nameCrc = kRoot;
        rig.skeleton.bones[1].nameCrc = kArm, rig.skeleton.bones[1].parent = 0;
        rig.boxes = {Box(4.0f, true)};
        rig.boxBones = {1u};
        dust.emitters.resize(1u);
        dust.emitters[0].duration = 10.0f;
    }

    // Highest solid thing at x, z; -1: none
    float Top(float x, float z) const
    {
        float y = -1.0f;
        return FindSolidBelow(index, {x, 60.0f, z}, 60.0f, &y) ? y : -1.0f;
    }
};

void TestFall()
{
    Scene s;
    std::vector<FallingPlace> places;
    Check(ExtractFallingPlaces(s.ws, s.objects, &places) == 1u && places[0].nodeLinkId == 2u && places[0].scale == 2.0f,
          "only what hangs below the word itself");
    FallingScenery falling;
    falling.Load(places, [&](uint32_t link) { return link == 20u ? &s.rig : nullptr; },
                 [&](uint32_t name) { return name == kDust ? &s.dust : nullptr; }, &s.index);
    Check(falling.size() == 1u && falling.SoundLinks() == std::vector<uint32_t>{kCrash} && falling.EffectDefs().size() == 1u,
          "what may be heard and seen is known before");

    const Vec3f outside = {40.0f, 0.0f, 0.0f}, inside = {20.0f, 0.0f, 0.0f};
    const float dt = 1.0f / 30.0f;
    falling.Step(outside, dt, &s.index);
    Check(falling.fallen().empty() && Near(s.Top(100.0f, 0.0f), 22.0f), "stands until the vehicle is in the box");
    falling.Step(inside, dt, &s.index);
    Check(falling.fallen().count(2u) == 1u && falling.fallen().at(2u) == 0.0f, "starts in the box");
    {
        WorldSkinRig rig; // Its bolt is drawn at any distance as long as the clip runs
        rig.second.duration = 2.0f;
        FallenNodes nodes = falling.fallen();
        Check(!IsFalling(&rig, &nodes, 2u) && !IsFalling(nullptr, &nodes, 2u), "what has no clip to fall does not");
        rig.falls = true;
        Check(IsFalling(&rig, &nodes, 2u) && !IsFalling(&rig, &nodes, 3u) && !IsFalling(&rig, nullptr, 2u), "falls from its start on");
        nodes[2u] = 2.0f;
        Check(!IsFalling(&rig, &nodes, 2u), "and lies when the clip is over");
    }
    Check(falling.effects().size() == 1u && Near(falling.effects()[0].world.m[12], 100.0f) && Near(falling.effects()[0].world.m[0], 1.0f),
          "the dust begins at the bone, in its own size");
    Check(Near(s.Top(100.0f, 0.0f), 22.0f), "still stands in the first moment");
    for (int i = 0; i < 20; ++i)
        falling.Step(outside, dt, &s.index);
    Check(falling.fallen().at(2u) > 0.6f, "falls on when the vehicle has left the box");
    Check(falling.sounds().size() == 1u && falling.sounds()[0].soundLinkId == kCrash && falling.sounds()[0].scale == 2.0f, "one sound");
    Check(falling.effects().size() == 1u, "the same dust at the same bone is no second one");
    const uint32_t effect = falling.effects()[0].id;
    Check(effect >= kSceneryEffectNode && effect < kSceneryEffectEnd, "effects have numbers of their own");
    for (int i = 0; i < 40; ++i)
        falling.Step(outside, dt, &s.index);
    // The arm of 8 m now lies along -x at a height of 10 m, the foundation of 5 m stands
    Check(Near(s.Top(100.0f, 0.0f), 15.0f) && Near(s.Top(92.0f, 0.0f), 11.0f), "the wreck lies where it fell and is solid");
    PhysicWorldIndex again;
    BuildPhysicWorldIndex(s.ws, s.geom, &again);
    s.index = again;
    Check(Near(s.Top(100.0f, 0.0f), 22.0f), "an index made anew has it standing");
    falling.Apply(&s.index);
    Check(Near(s.Top(100.0f, 0.0f), 15.0f) && Near(s.Top(92.0f, 0.0f), 11.0f), "until it is told");
    falling.Apply(&s.index);
    Check(s.index.placedColliders == 1u && s.index.movingColliders == 1u, "told twice, there once");

    for (int i = 0; i < 27 * 30; ++i)
        falling.Step(inside, dt, &s.index);
    Check(falling.effects().size() == 1u, "dust lasts three times its length since the last message");
    for (int i = 0; i < 3 * 30; ++i)
        falling.Step(inside, dt, &s.index);
    Check(falling.effects().empty() && falling.sounds().size() == 1u, "then it goes, and nothing starts twice");

    falling.Reset(&s.index);
    Check(falling.fallen().empty() && Near(s.Top(100.0f, 0.0f), 22.0f) && s.Top(92.0f, 0.0f) < 0.0f && s.index.placedColliders == 0u,
          "a new start puts it back");
    falling.Step(inside, dt, &s.index);
    Check(falling.fallen().size() == 1u && falling.effects().size() == 1u && falling.effects()[0].id != effect, "and it falls again");
}

void TestRealMap(const std::string& game)
{
    Usa1SectorStreamer map;
    Check(map.Open((game + "/WORLD/USA1.DPC").c_str(), (game + "/WORLD").c_str(), nullptr, nullptr), "USA1.DPC opens");
    const struct
    {
        const char* file;
        size_t places, falls;
    } kRaces[] = {{"USA1_CR9_", 7u, 7u}, {"USA1_CR21_", 0u, 0u}, {"USA1_CR36_", 4u, 4u}, {"USA1_CR54_", 9u, 3u}, {"USA1_CR61_", 0u, 0u}};
    for (const auto& race : kRaces)
    {
        std::vector<FallingPlace> places;
        for (const WorldRefDesc& ref : map.worldRefs())
        {
            WorldScene ws;
            RaceCourseObjects objects;
            if (ref.archiveBasename.rfind(race.file, 0u) == 0u &&
                LoadCourseSceneFromDpcFile((game + "/WORLD/" + ref.archiveBasename).c_str(), &ws, &objects))
                ExtractFallingPlaces(ws, objects, &places);
        }
        PhysicWorldIndex index;
        FallingScenery falling;
        falling.Load(places, [&](uint32_t link) { return map.FindSkinRig(link); }, [&](uint32_t name) { return map.FindEffect(name); }, &index);
        printf("[falling_scenery_test] %s places %zu, fall %zu, effects %zu, sounds %zu\n", race.file, places.size(), falling.size(),
               falling.EffectDefs().size(), falling.SoundLinks().size());
        Check(places.size() == race.places && falling.size() == race.falls, race.file);
        for (const FallingPlace& place : places)
        {
            const WorldSkinRig* const rig = map.FindSkinRig(place.objectLinkId);
            if (!rig || !rig->falls)
                continue;
            printf("  node %08X object %08X at %.0f %.0f %.0f scale %.1f, box at %.0f %.0f %.0f of %.0f m, bounds %.1f %.1f %.1f r %.1f\n",
                   static_cast<unsigned>(place.nodeLinkId), static_cast<unsigned>(place.objectLinkId), static_cast<double>(place.world.m[12]),
                   static_cast<double>(place.world.m[13]), static_cast<double>(place.world.m[14]), static_cast<double>(place.scale),
                   static_cast<double>(place.startBox.m[12]), static_cast<double>(place.startBox.m[13]), static_cast<double>(place.startBox.m[14]),
                   static_cast<double>(std::hypot(place.startBox.m[0], place.startBox.m[2])), static_cast<double>(rig->boundsCenter.x),
                   static_cast<double>(rig->boundsCenter.y), static_cast<double>(rig->boundsCenter.z), static_cast<double>(rig->boundsRadius));
            // It begins as it stands, whatever part of it moves in clip 0
            std::vector<Mat4> stands, starts;
            EvalWorldSkin(*rig, rig->clip, 0.0f, &stands);
            EvalWorldSkin(*rig, rig->second, 0.0f, &starts);
            size_t jumps = 0u;
            for (size_t b = 0u; b < stands.size(); ++b)
            {
                float jump = 0.0f;
                for (int k = 12; k < 15; ++k)
                    jump = std::fmax(jump, std::fabs(stands[b].m[k] - starts[b].m[k]));
                bool drawn = false; // others only carry dust
                for (const auto& mesh : rig->palettes)
                    for (const WorldSkinPalette& palette : mesh.second)
                        drawn = drawn || std::find(palette.bones, palette.bones + palette.boneCount, b) != palette.bones + palette.boneCount;
                jumps += drawn && jump > 0.15f;
            }
            Check(jumps <= 1u, "no jump at the start, but for the bolt of lightning");
            const Vec3f in = {place.startBox.m[12], place.startBox.m[13], place.startBox.m[14]};
            for (int i = 0; i < 40 * 30; ++i)
                falling.Step(in, 1.0f / 30.0f, &index);
            Check(falling.fallen().count(place.nodeLinkId) == 1u, "falls when the vehicle is in its box");
            for (const OrientedBox3D& box : index.colliders)
                Check(box.sourceNodeLinkId != place.nodeLinkId || std::fabs(box.center.y - place.world.m[13]) < 100.0f, "boxes stay at the object");
        }
        Check(falling.effects().empty(), "no dust is left after 40 s");
    }
}

} // namespace

int main()
{
    TestClip();
    TestFall();
    const std::string game = FindRetailGameDir();
    if (!game.empty())
        TestRealMap(game);
    printf("[falling_scenery_test] %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
