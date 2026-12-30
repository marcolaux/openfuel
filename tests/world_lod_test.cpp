// Host test of include/fuelgx/world_lod.h: retail Lod_Z part selection (0x00884170), the object fade (0x00672950), the
// switch hysteresis and the camera frustum. Expected values are worked out from the formulas by hand.
#include <math.h>
#include <stdio.h>

#include "fuelgx/world_lod.h"

#include <initializer_list>
#include <vector>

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
static bool Near(float a, float b) { return fabsf(a - b) < 1e-4f; }

static Mat4 Projection(float fovDeg, float aspect)
{
    Mat4 p = {};
    const float t = tanf(fovDeg * 3.14159265f / 360.0f);
    p.m[0] = 1.0f / (t * aspect);
    p.m[5] = 1.0f / t;
    p.m[10] = 1.0001f;
    p.m[11] = 1.0f;
    p.m[14] = -0.25f;
    return p;
}

static Mat4 CameraWorld(const Vec3f& right, const Vec3f& up, const Vec3f& fwd, const Vec3f& eye)
{
    Mat4 m = {{right.x, right.y, right.z, 0.0f, up.x, up.y, up.z, 0.0f, fwd.x, fwd.y, fwd.z, 0.0f, eye.x, eye.y,
               eye.z, 1.0f}};
    return m;
}

// Distances below are written for a viewport scale of 1 (10 m per unit) and scaled to the game camera's.
constexpr float kS = kLodViewportScale;

static void TestRetailTrace()
{
    // Parts retail drew in the first camp (D3D9 trace): pivot distance, lodDistance, node scale -> part.
    CHECK(Near(kLodViewportScale, 0.39720f));
    CHECK(SelectLodIndex(36.9f, 10.0f, 1.0f, 3u) == 0u);
    CHECK(SelectLodIndex(53.0f, 10.0f, 1.0f, 3u) == 1u);
    CHECK(SelectLodIndex(80.5f, 10.0f, 1.0f, 3u) == 2u);
    CHECK(SelectLodIndex(38.2f, 7.0f, 1.0f, 3u) == 1u);
    CHECK(SelectLodIndex(96.7f, 7.0f, 1.0f, 3u) == 2u);
    CHECK(SelectLodIndex(53.0f, 15.0f, 1.0f, 3u) == 0u);
    CHECK(SelectLodIndex(131.2f, 15.0f, 1.0f, 3u) == 2u);
    CHECK(SelectLodIndex(83.0f, 25.0f, 1.0f, 2u) == 0u);
    CHECK(SelectLodIndex(104.7f, 25.0f, 1.0f, 2u) == 1u);
    CHECK(SelectLodIndex(120.0f, 4.53543f, 10.0f, 3u) == 0u); // the lodge
    CHECK(SelectLodIndex(191.0f, 4.53543f, 10.0f, 3u) == 1u);
    CHECK(SelectLodIndex(288.9f, 4.53543f, 10.0f, 3u) == 1u);
}

static void TestSelection()
{
    // lodDistance 7: part 0 below 70 m * kS, part 1 below 140 m * kS, part 2 below 280 m * kS, then the last part.
    CHECK(SelectLodIndex(0.0f, 7.0f, 1.0f, 4u) == 0u);
    CHECK(SelectLodIndex(69.9f * kS, 7.0f, 1.0f, 4u) == 0u);
    CHECK(SelectLodIndex(70.001f * kS, 7.0f, 1.0f, 4u) == 1u);
    CHECK(SelectLodIndex(139.9f * kS, 7.0f, 1.0f, 4u) == 1u);
    CHECK(SelectLodIndex(140.001f * kS, 7.0f, 1.0f, 4u) == 2u);
    CHECK(SelectLodIndex(280.001f * kS, 7.0f, 1.0f, 4u) == 3u);
    CHECK(SelectLodIndex(50000.0f * kS, 7.0f, 1.0f, 4u) == 3u);
    CHECK(SelectLodIndex(140.001f * kS, 7.0f, 1.0f, 2u) == 1u); // clamped to the last part
    CHECK(SelectLodIndex(5000.0f * kS, 7.0f, 1.0f, 1u) == 0u);
    CHECK(SelectLodIndex(5000.0f * kS, 7.0f, 1.0f, 0u) == 0u);
    CHECK(SelectLodIndex(200.0f * kS, 4.53f, 10.0f, 3u) == 0u); // node scale 10: 453 m
    CHECK(SelectLodIndex(460.0f * kS, 4.53f, 10.0f, 3u) == 1u);
    CHECK(SelectLodIndex(10.0f, 0.0f, 1.0f, 3u) == 2u); // no distance: always the coarsest

    // Hysteresis: 4 % past the switch point in either direction.
    { // vehminpx: 2 pixels, 300 pixels per metre at one metre
        WorldCullView v;
        v.pixelsPerUnit = 300.0f;
        bool was = false;
        CHECK(!VehicleTooSmall(v, {0.0f, 0.0f, 5000.0f}, 2.0f, &was)); // off
        v.minVehiclePixels = 2.0f;
        CHECK(!VehicleTooSmall(v, {0.0f, 0.0f, 299.0f}, 2.0f, &was));
        CHECK(VehicleTooSmall(v, {0.0f, 0.0f, 301.0f}, 2.0f, &was) && was);
        CHECK(VehicleTooSmall(v, {0.0f, 0.0f, 280.0f}, 2.0f, &was)); // still gone
        CHECK(!VehicleTooSmall(v, {0.0f, 0.0f, 270.0f}, 2.0f, &was) && !was);
        CHECK(!VehicleTooSmall(v, {0.0f, 0.0f, 299.0f}, 2.0f, &was));
    }
    { // objlod: only the parts come sooner, and not those of the largest models
        WorldCullView v;
        v.lodScale = 0.25f;
        v.largeLodScale = v.fadeScale = 0.5f;
        const auto part = [&v](float dist, float reach, float radius, int previous) {
            return SelectPart(v, dist, dist - reach, radius, 100.0f, 1.0f, 3u, previous);
        };
        CHECK(part(98.0f, 0.0f, 1.0f, -1) == 0u && part(100.0f, 0.0f, 1.0f, -1) == 1u); // small: 99 m from the pivot
        CHECK(part(120.0f, 60.0f, 60.0f, -1) == 1u); // 60 m around it: 60 m away
        CHECK(part(119.0f, 100.0f, 90.0f, -1) == 0u && part(120.5f, 100.0f, 90.0f, -1) == 1u); // 20 m from its side
        CHECK(part(120.5f, 100.0f, 90.0f, 0) == 0u && part(121.5f, 100.0f, 90.0f, 0) == 1u);   // dead band
        CHECK(part(120.5f, 100.0f, 90.0f, 1) == 1u && part(119.5f, 100.0f, 90.0f, 1) == 0u);
        CHECK(part(40.0f, 90.0f, 60.0f, -1) == 0u); // the eye is on it
        CHECK(part(197.0f, 190.0f, 90.0f, -1) == 0u && part(200.0f, 190.0f, 90.0f, -1) == 1u); // near: as `lodscale`
        CHECK(part(150.0f, 0.0f, 170.8f, -1) == 0u && part(200.0f, 0.0f, 170.8f, -1) == 1u); // the largest models
        v.lodScale = 0.5f;
        for (float d = 1.0f; d < 900.0f; d += 7.0f)
            for (int previous = -1; previous < 3; ++previous)
                CHECK(part(d, 60.0f, 60.0f, previous) == SelectLodIndexStable(d, 100.0f, 0.5f, 3u, previous));
        v.lodScale = 1.0f; // finer
        CHECK(part(300.0f, 60.0f, 60.0f, -1) == 0u && part(300.0f, 60.0f, 170.8f, -1) == 1u);
    }
    { // the look of a part
        const uint8_t rust[3] = {68, 62, 50}, green[3] = {51, 51, 39}, dark[3] = {29, 28, 26};
        const Vec3f white = {1.0f, 1.0f, 1.0f};
        const auto look = [&white](uint32_t triangles, bool gloss, const uint8_t* mean) {
            PartLookSum sum;
            sum.Add(triangles, gloss, mean, white);
            return sum.Look();
        };
        CHECK(LosesLook(look(2150u, true, rust), look(225u, false, rust)) && !LosesLook(look(2150u, true, rust), look(225u, true, rust)));
        CHECK(!LosesLook(look(2150u, false, rust), look(225u, true, rust)) && !LosesLook(look(2150u, false, rust), look(225u, false, green)));
        CHECK(LosesLook(look(884u, false, rust), look(388u, false, dark)) && LosesLook(look(884u, false, dark), look(388u, false, rust)));
        CHECK(!LosesLook(look(884u, false, rust), look(388u, false, nullptr)) && !LosesLook(look(884u, true, rust), PartLook()));
        PartLookSum sum;
        sum.Add(100u, false, rust, {0.5f, 1.0f, 1.0f});
        sum.Add(300u, false, nullptr, white);
        CHECK(sum.Look().known == 0u && sum.Look().triangles == 400u); // a quarter of it is known
        sum.Add(300u, true, dark, white);
        CHECK(sum.Look().known == 3u && sum.Look().colour[0] == (100u * 34u + 300u * 29u) / 400u);
        CHECK(look(70000u, false, rust).triangles == 65535u);
    }
    { // KeepLook: finer parts as far as the room of the view goes, and no change in full view for the room's sake
        struct Thing
        {
            float dist;
            uint32_t fine;
            bool inView = true;
            int part = -1;
            KeptLook kept = {};
        };
        LookRoom room;
        WorldCullView v;
        v.lodScale = 0.35f; // 100 m units: coarser from 35 m on, from 50 m with `lodscale`
        v.largeLodScale = 0.5f;
        v.lookRoom = &room;
        const uint32_t coarse = 100u;
        const auto ask = [&](Thing& t, const WorldCullView& view, bool draw) {
            const PartLook looks[2] = {{static_cast<uint16_t>(t.fine + coarse), {}, PartLook::kGloss}, {static_cast<uint16_t>(coarse), {}, 0u}};
            const auto look = [&looks](uint32_t k) -> const PartLook& { return looks[k]; };
            const auto visible = [&t] { return t.inView; };
            const float unit = 100.0f / kLodUnitMeters;
            const uint32_t sooner = SelectPart(view, t.dist, 30.0f, 5.0f, unit, 1.0f, 2u, t.part);
            const uint32_t part = KeepLook(view, t.dist, unit, 1.0f, 2u, t.part, sooner, look, &t.kept, draw ? &visible : nullptr);
            if (draw)
                t.part = static_cast<int>(part);
            return part;
        };
        const auto picture = [&](std::initializer_list<Thing*> things) {
            room.Begin(2200u);
            for (Thing* t : things)
                ask(*t, v, true);
        };
        Thing bridge{45.0f, 1949u}, cab{45.0f, 2117u}, body{45.0f, 200u};
        picture({&bridge, &cab, &body});
        CHECK(bridge.part == 0 && cab.part == 1 && body.part == 0 && room.used == 2149u);
        for (int i = 0; i < 600; ++i) // two for the last room, asked in turns: the answers stay
        {
            if (i % 2)
                picture({&cab, &bridge, &body});
            else
                picture({&bridge, &body, &cab});
            CHECK(bridge.part == 0 && cab.part == 1 && body.part == 0 && room.used <= 2200u);
        }
        bridge.inView = false; // the room is free, but the cab stands in full view and waits
        for (int i = 0; i < 50; ++i)
        {
            picture({&bridge, &cab, &body});
            CHECK(cab.part == 1 && room.used == 200u);
        }
        cab.dist = 33.0f; // nearer: the finer part as ever, and it takes no room
        picture({&bridge, &cab, &body});
        CHECK(cab.part == 0 && room.used == 200u);
        cab.dist = 45.0f; // and back: now it does not fit beside the body and changes where it always has
        picture({&bridge, &cab, &body});
        CHECK(cab.part == 1);
        cab.inView = body.inView = false;
        picture({&bridge, &cab, &body});
        cab.inView = true; // it comes into view anew
        picture({&bridge, &cab, &body});
        CHECK(cab.part == 0 && room.used == 2117u);
        bridge.inView = body.inView = true;
        for (int i = 0; i < 50; ++i)
        {
            picture({&bridge, &body, &cab}); // those before it in the list do not push it out
            CHECK(cab.part == 0 && bridge.part == 1 && body.part == 1 && room.used == 2117u);
        }
        WorldCullView slice = v; // the walls and the other views see what the picture shows and take nothing
        slice.lodHistory = false;
        CHECK(ask(cab, slice, false) == 0u && ask(bridge, slice, false) == 1u && ask(cab, v, false) == 0u && room.used == 2117u);
        cab.dist = 53.0f; // past the distance of `lodscale` and its dead band
        picture({&cab});
        CHECK(cab.part == 1 && room.used == 0u);
        v.lodScale = 0.5f; // no slide: nothing is kept
        cab.dist = 45.0f;
        picture({&cab});
        CHECK(cab.part == 0 && room.used == 0u);
        // Random drives: a change happens only at the object's own two distances, out of view, or never; the limit holds.
        v.lodScale = 0.35f;
        std::vector<Thing> things;
        uint32_t seed = 1u;
        const auto random = [&seed](uint32_t n) { return (seed = seed * 1103515245u + 12345u) / 65536u % n; };
        for (int i = 0; i < 12; ++i)
            things.push_back({30.0f + static_cast<float>(random(30u)), 300u + random(1800u)});
        uint32_t kept = 0u, refused = 0u;
        for (int p = 0; p < 4000; ++p)
        {
            room.Begin(2200u);
            for (Thing& t : things)
            {
                const int before = t.part;
                const bool sawBefore = t.inView;
                const float was = t.dist;
                t.dist = fminf(fmaxf(t.dist + 0.1f * (static_cast<float>(random(21u)) - 10.0f), 25.0f), 60.0f);
                if (random(100u) == 0u)
                    t.inView = !t.inView;
                ask(t, v, true);
                const auto near = [&](float at) { return fminf(was, t.dist) <= at * 1.05f && fmaxf(was, t.dist) >= at * 0.95f; };
                if (sawBefore && t.inView && before >= 0 && t.part != before)
                    CHECK(near(35.0f) || near(50.0f));
                const bool between = t.inView && t.dist > 38.0f && t.dist < 47.0f;
                kept += between && t.part == 0;
                refused += between && t.part == 1;
            }
            CHECK(room.used <= 2200u);
        }
        CHECK(kept > 1000u && refused > 1000u);
    }
    CHECK(SelectLodIndexStable(71.0f * kS, 7.0f, 1.0f, 3u, -1) == 1u);
    CHECK(SelectLodIndexStable(71.0f * kS, 7.0f, 1.0f, 3u, 0) == 0u);
    CHECK(SelectLodIndexStable(74.0f * kS, 7.0f, 1.0f, 3u, 0) == 1u);
    CHECK(SelectLodIndexStable(69.0f * kS, 7.0f, 1.0f, 3u, 1) == 1u);
    CHECK(SelectLodIndexStable(66.0f * kS, 7.0f, 1.0f, 3u, 1) == 0u);
    CHECK(SelectLodIndexStable(300.0f * kS, 7.0f, 1.0f, 3u, 0) == 2u); // a jump over a part
    int part = 0, switches = 0;
    for (int i = 0; i < 200; ++i) // camera shake on the boundary
    {
        const int next = static_cast<int>(SelectLodIndexStable((70.0f + ((i & 1) ? 0.5f : -0.5f)) * kS, 7.0f, 1.0f, 3u, part));
        switches += next != part;
        part = next;
    }
    CHECK(switches == 0);
}

static void TestFade()
{
    DpcDrawRange none;
    CHECK(Near(ObjectFade(0.0f, none, 1.0f, 1.0e6f), 1.0f)); // 0 = no limit
    CHECK(Near(ObjectFade(80.0f, none, 1.0f, 800.0f * kS), 1.0f));
    CHECK(Near(ObjectFade(80.0f, none, 1.0f, 800.0f * kS + 10.0f), 0.5f)); // 20 m band
    CHECK(Near(ObjectFade(80.0f, none, 1.0f, 800.0f * kS + 20.0f), 0.0f));
    CHECK(Near(ObjectFade(80.0f, none, 2.0f, 1600.0f * kS + 10.0f), 0.5f)); // scaled node
    CHECK(Near(ObjectFade(80.0f, none, 1.0f, 800.0f * kS + 10.0f, 0.5f), 0.25f));
    DpcDrawRange range;
    range.farCut = 30.0f; // scaled by neither the node nor the viewport
    CHECK(ObjectFade(0.0f, range, 5.0f, 299.0f) > 0.99f);
    CHECK(ObjectFade(0.0f, range, 5.0f, 301.0f) == 0.0f);
    range.farCut = 0.0f;
    range.nearFade = 10.0f; // appears with (d / (100 m * kS))^3
    CHECK(Near(ObjectFade(0.0f, range, 1.0f, 50.0f * kS), 0.125f));
    CHECK(Near(ObjectFade(0.0f, range, 1.0f, 100.0f * kS), 1.0f));
}

static void TestFrustum()
{
    const Mat4 proj = Projection(60.0f, 960.0f / 544.0f);
    const Vec3f eye = {100.0f, 20.0f, -50.0f};
    // Looking along +X, once right handed and once left handed: the same volume must be visible.
    const Mat4 a = CameraWorld({0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, eye);
    const Mat4 b = CameraWorld({0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, eye);
    const Mat4 cams[2] = {a, b};
    for (int i = 0; i < 2; ++i)
    {
        const WorldCullView v = MakeWorldCullView(cams[i], proj, 544.0f);
        CHECK(Near(v.eye.x, eye.x) && Near(v.eye.y, eye.y) && Near(v.eye.z, eye.z));
        CHECK(SphereInView(v, {200.0f, 20.0f, -50.0f}, 1.0f));
        CHECK(!SphereInView(v, {0.0f, 20.0f, -50.0f}, 1.0f));   // behind
        CHECK(SphereInView(v, {95.0f, 20.0f, -50.0f}, 30.0f));  // around the eye
        // Half width at 100 m: 100 * tan(30 deg) * 960 / 544 = 101.9 m.
        CHECK(SphereInView(v, {200.0f, 20.0f, 50.0f}, 0.1f));
        CHECK(SphereInView(v, {200.0f, 20.0f, -150.0f}, 0.1f));
        CHECK(!SphereInView(v, {200.0f, 20.0f, 56.0f}, 1.0f));
        CHECK(SphereInView(v, {200.0f, 20.0f, 56.0f}, 5.0f)); // reaches in with its radius
        CHECK(!SphereInView(v, {200.0f, 20.0f + 60.0f, -50.0f}, 1.0f));
        CHECK(SphereInView(v, {200.0f, 20.0f + 57.0f, -50.0f}, 1.0f));
        // The frustum of ordinary objects ends at viewDistance along the view direction, not around the eye.
        CHECK(!SphereBeyondViewDistance(v, {9000.0f, 20.0f, -50.0f}, 1.0f)); // off by default
        WorldCullView far = v;
        far.viewDistance = kObjectViewDistance;
        CHECK(Near(far.forward.x, 1.0f));
        CHECK(!SphereBeyondViewDistance(far, {1099.0f, 20.0f, 800.0f}, 0.5f));
        CHECK(SphereBeyondViewDistance(far, {1105.0f, 20.0f, -50.0f}, 1.0f));
        CHECK(!SphereBeyondViewDistance(far, {1105.0f, 20.0f, -50.0f}, 10.0f)); // reaches in with its radius
        CHECK(!SphereBeyondViewDistance(far, {-5000.0f, 20.0f, -50.0f}, 1.0f)); // behind: the side planes' job
        CHECK(!BlendedBeyondDistance(far, 500.0f)); // blendfar off by default
        far.blendDistance = 120.0f;
        CHECK(!BlendedBeyondDistance(far, 120.0f) && BlendedBeyondDistance(far, 121.0f));
        // 1 m at 100 m: 544 / 2 / tan(30 deg) / 100 = 4.71 pixels.
        CHECK(fabsf(v.pixelsPerUnit / 100.0f - 4.711f) < 0.01f);
        CHECK(!SphereTooSmall(v, 0.001f, 1000.0f)); // retail draws every size
        WorldCullView bigger = v;
        bigger.minProjectedPixels = 1.0f;
        CHECK(!SphereTooSmall(bigger, 0.3f, 100.0f) && SphereTooSmall(bigger, 0.2f, 100.0f));
        bigger.minProjectedPixels = 2.0f;
        CHECK(SphereTooSmall(bigger, 0.3f, 100.0f) && !SphereTooSmall(bigger, 0.5f, 100.0f));
        bigger.minProjectedPixels = 3.0f;
        CHECK(SphereTooSmall(bigger, 0.5f, 100.0f) && !SphereTooSmall(bigger, 0.7f, 100.0f));
        CHECK(IsHeavy(600u, {-1.0f, 0.0f, -1.0f}, {1.0f, 2.0f, 1.0f}) && !IsHeavy(599u, {-1.0f, 0.0f, -1.0f}, {1.0f, 2.0f, 1.0f}));
        CHECK(IsHeavy(2242u, {-2.6f, 0.0f, -0.8f}, {2.5f, 1.6f, 0.9f}));  // a scrap car
        CHECK(!IsHeavy(808u, {-5.4f, 0.0f, -1.0f}, {5.4f, 1.2f, 0.8f}) && !IsHeavy(808u, {-1.0f, 0.0f, -5.4f}, {0.8f, 1.2f, 5.4f})); // guard rail
        CHECK(HeavyFade(bigger, true, 0.01f, 100.0f) == 1.0f); // off
        bigger.minHeavyPixels = 3.0f;                           // whole from 3.75 pixels on: 0.637 to 0.796 m at 100 m
        CHECK(HeavyFade(bigger, true, 0.63f, 100.0f) == 0.0f && HeavyFade(bigger, true, 0.8f, 100.0f) == 1.0f);
        CHECK(fabsf(HeavyFade(bigger, true, 0.7164f, 100.0f) - 0.5f) < 0.01f);
        CHECK(HeavyFade(bigger, false, 0.01f, 100.0f) == 1.0f && HeavyFade(bigger, true, 1.0f, 0.0f) == 1.0f);
        bigger.minRadius = 0.4f;
        CHECK(HeavyFade(bigger, true, 0.1f, 100.0f) == 1.0f); // a shadow slice
        bigger.minRadius = 0.0f;
        bigger.minHeavyPixels = 0.0f;
        bigger.minProjectedPixels = 0.0f;
        CHECK(!SphereTooSmall(bigger, 0.01f, 100.0f));
        bigger.minRadius = 0.4f; // shadow slice uses minRadius, not minProjectedPixels
        CHECK(SphereTooSmall(bigger, 0.3f, 100.0f) && !SphereTooSmall(bigger, 0.5f, 100.0f));
    }
}

// A box in the same places: tighter than the sphere around it, never tighter than what stands in it.
static void TestBoxInView()
{
    const Vec3f eye = {100.0f, 20.0f, -50.0f};
    const Mat4 cam = CameraWorld({0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, eye);
    const WorldCullView main = MakeWorldCullView(cam, Projection(60.0f, 960.0f / 544.0f), 544.0f);
    WorldCullView sun = main;
    for (Vec4f& p : sun.planes)
        p = {0.0f, 0.0f, 0.0f, 1.0f};
    SetShadowReceivers(&sun, main, {-0.5f, 0.4f, 0.2f}, 5.0f, 77.5f, 1.0f);

    // A wall 80 m long along the view and beside it: its sphere reaches in, the wall does not.
    const Vec3f lo = {-1.0f, -3.0f, -40.0f}, hi = {1.0f, 3.0f, 40.0f};
    Mat4 place = CameraWorld({0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {110.0f, 20.0f, -20.0f});
    CHECK(BoxInView(main, PlacedBox(lo, hi, place)));
    place.m[12] = 80.0f;
    CHECK(SphereInView(main, {80.0f, 20.0f, -20.0f}, 40.2f) && !BoxInView(main, PlacedBox(lo, hi, place)));

    uint32_t seed = 7u, in = 0u, tighter = 0u;
    const auto random = [&seed](float a, float b) {
        seed = seed * 1664525u + 1013904223u;
        return a + (b - a) * static_cast<float>(seed >> 8) / 16777216.0f;
    };
    for (int n = 0; n < 5000; ++n)
    {
        const float a = random(0.0f, 6.28f), scale = random(0.5f, 2.0f);
        const Mat4 w = CameraWorld({scale * cosf(a), 0.0f, -scale * sinf(a)}, {0.0f, scale, 0.0f}, {scale * sinf(a), 0.0f, scale * cosf(a)},
                                   {random(40.0f, 260.0f), random(-40.0f, 80.0f), random(-160.0f, 60.0f)});
        const Vec3f h = {random(0.1f, 30.0f), random(0.1f, 10.0f), random(0.1f, 30.0f)};
        const CullBox box = PlacedBox({-h.x, -h.y, -h.z}, h, w);
        const float radius = scale * sqrtf(h.x * h.x + h.y * h.y + h.z * h.z);
        const WorldCullView* const views[2] = {&main, &sun};
        for (const WorldCullView* v : views)
        {
            bool point = false; // a point of a grid through the box is in the view
            for (int i = 0; i < 125 && !point; ++i)
            {
                const float x = 0.5f * (i % 5) - 1.0f, y = 0.5f * (i / 5 % 5) - 1.0f, z = 0.5f * (i / 25) - 1.0f;
                point = SphereInView(*v, {box.center.x + x * box.x.x + y * box.y.x + z * box.z.x,
                                          box.center.y + x * box.x.y + y * box.y.y + z * box.z.y,
                                          box.center.z + x * box.x.z + y * box.y.z + z * box.z.z}, 0.0f);
            }
            if (point && !BoxInView(*v, box))
                CHECK(!"a box in the view was left out");
            in += point ? 1u : 0u;
            tighter += SphereInView(*v, box.center, radius) && !BoxInView(*v, box) ? 1u : 0u;
        }
    }
    CHECK(in > 500u && tighter > 500u);
}

// Casters of a shadow slice: only those whose shadow can fall into the view between the slice's depths.
static void TestShadowReach()
{
    const Vec3f eye = {100.0f, 20.0f, -50.0f};
    const Mat4 cam = CameraWorld({0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, eye);
    const WorldCullView main = MakeWorldCullView(cam, Projection(60.0f, 960.0f / 544.0f), 544.0f);
    WorldCullView sun = main; // the side planes of the slice do not matter here
    for (Vec4f& p : sun.planes)
        p = {0.0f, 0.0f, 0.0f, 1.0f};
    SetShadowReceivers(&sun, main, {0.0f, 1.0f, 0.0f}, 17.5f, 77.5f, 0.0f);
    CHECK(SphereInView(sun, {150.0f, 20.0f, -50.0f}, 1.0f));   // in the view
    CHECK(SphereInView(sun, {150.0f, 500.0f, -50.0f}, 1.0f));  // above it, the shadow falls into it
    CHECK(!SphereInView(sun, {150.0f, -500.0f, -50.0f}, 1.0f)); // below it
    CHECK(!SphereInView(sun, {105.0f, 20.0f, -50.0f}, 1.0f));  // nearer than the slice
    CHECK(SphereInView(sun, {105.0f, 20.0f, -50.0f}, 20.0f));  // reaches in with its radius
    CHECK(!SphereInView(sun, {200.0f, 20.0f, -50.0f}, 1.0f));  // farther than the slice
    CHECK(!SphereInView(sun, {150.0f, 20.0f, 60.0f}, 1.0f));   // beside the view
    SetShadowReceivers(&sun, main, {0.0f, 1.0f, 0.0f}, 17.5f, 77.5f, 100.0f);
    CHECK(SphereInView(sun, {150.0f, 20.0f, 60.0f}, 1.0f));    // inside the margin
    SetShadowReceivers(&sun, main, {-1.0f, 0.2f, 0.0f}, 17.5f, 77.5f, 0.0f); // low sun behind the camera
    CHECK(SphereInView(sun, {80.0f, 30.0f, -50.0f}, 1.0f));
    CHECK(!SphereInView(sun, {200.0f, 20.0f, -50.0f}, 1.0f));
    // Scaled LOD / fade distances (lodscale): half scale switches and fades at half the distance.
    CHECK(SelectLodIndex(15.0f, 10.0f, 1.0f, 4u) == 0u);
    CHECK(SelectLodIndex(15.0f, 10.0f, 0.5f, 4u) == 0u);
    CHECK(SelectLodIndex(25.0f, 10.0f, 1.0f, 4u) == 0u);
    CHECK(SelectLodIndex(25.0f, 10.0f, 0.5f, 4u) == 1u);
    CHECK(Near(ObjectFade(100.0f, {}, 1.0f, 250.0f), 1.0f));
    CHECK(ObjectFade(100.0f, {}, 0.5f, 250.0f) == 0.0f);

    // What is solid stays in sight for 60 m, but never longer than in the original (solidseen).
    CHECK(Near(SolidFadeScale(0.0f, 1.0f, 0.5f), 0.5f)); // no limit anyway
    CHECK(Near(SolidFadeScale(1000.0f, 1.0f, 0.5f), 0.5f)); // far enough when halved
    CHECK(Near(SolidFadeScale(10.0f, 1.0f, 0.5f), 1.0f)); // less than 60 m in the original
    CHECK(Near(SolidFadeScale(80.0f, 1.0f, 1.0f), 1.0f) && Near(SolidFadeScale(80.0f, 1.0f, 2.0f), 2.0f));
    CHECK(Near(SolidFadeScale(kSolidSeenMeters * 1.25f / kLodUnitMeters, 1.0f, 0.5f), 0.8f));

    // ViewDistanceFade: unchanged at and above kObjectViewDistance, linear over kFadeBandMeters below it.
    WorldCullView vd;
    CHECK(Near(ViewDistanceFade(vd, 995.0f), 1.0f));
    vd.viewDistance = kObjectViewDistance;
    CHECK(Near(ViewDistanceFade(vd, 995.0f), 1.0f));
    CHECK(Near(ViewDistanceFade(vd, 1200.0f), 1.0f));
    vd.viewDistance = 1500.0f;
    CHECK(Near(ViewDistanceFade(vd, 1495.0f), 1.0f));
    vd.viewDistance = 500.0f;
    CHECK(Near(ViewDistanceFade(vd, 480.0f), 1.0f));
    CHECK(Near(ViewDistanceFade(vd, 490.0f), 0.5f));
    CHECK(ViewDistanceFade(vd, 500.0f) == 0.0f);
    CHECK(ViewDistanceFade(vd, 550.0f) == 0.0f);

    // Objects that still look large have a view distance of their own, and end there with the same band.
    vd.viewDistance = 300.0f;
    vd.pixelsPerUnit = 600.0f;
    CHECK(Near(ObjectViewDistance(vd, 50.0f), 300.0f)); // off: one distance for all
    vd.farDistance = 800.0f;
    vd.farPixels = 8.0f;
    CHECK(Near(ObjectViewDistance(vd, 0.0f), 300.0f)); // without a radius as before
    CHECK(Near(ObjectViewDistance(vd, 1.0f), 300.0f)); // 75 m: never nearer than the others
    CHECK(Near(ObjectViewDistance(vd, 6.0f), 450.0f));
    CHECK(Near(ObjectViewDistance(vd, 50.0f), 800.0f));
    CHECK(Near(ViewDistanceFade(vd, 440.0f, 6.0f), 0.5f));
    CHECK(ViewDistanceFade(vd, 440.0f) == 0.0f);
    const Vec3f way = {vd.eye.x + vd.forward.x * 440.0f, vd.eye.y + vd.forward.y * 440.0f, vd.eye.z + vd.forward.z * 440.0f};
    CHECK(SphereBeyondViewDistance(vd, way, 1.0f));
    CHECK(!SphereBeyondViewDistance(vd, way, 1.0f, 6.0f)); // a small part of a large object
    vd.farDistance = 200.0f;
    CHECK(Near(ObjectViewDistance(vd, 50.0f), 300.0f)); // below objview it does nothing
}

int main()
{
    TestRetailTrace();
    TestSelection();
    TestFade();
    TestFrustum();
    TestShadowReach();
    TestBoxInView();
    printf("world_lod_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
