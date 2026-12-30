#pragma once
// Draw-distance and level-of-detail rules of the retail engine, plus the camera frustum used to cull world objects.
//
// Evidence (retail x86): Lod_Z::Draw 0x00884170 picks one part from
//   d / (10 * lodDistance * nodeScale * viewportScale), d = distance camera - node pivot (matrix row 3),
// by the float's exponent: below 1 -> part 0, [1, 2) -> part 1, [2, 4) -> part 2, ... It never draws two parts.
// 0x00672950 computes the fade of an object (Lod_Z and Mesh_Z call it with their own ranges). The unit constant 10 is
// written to renderer +0x1094 (LOD) and +0x1140 (fade) by the constructor 0x0064FAF0.
// viewportScale (0x006663C0 -> 0x00663790) = tan(a / 2) / tan(b / 2) from two camera fields: +0x1324 is 40 degrees (camera
// constructor 0x006634F0), +0x1328 is 85 degrees for the game camera (0x0053C150), so it does not change with the field of
// view. It also scales the fade distance and the near fade, not farCut. The D3D9 trace of the first camp agrees: the
// part switches seen there allow units of 3.69 to 4.03 m.
// Portable, header only: the host tests use it directly (tests/world_lod_test.cpp).
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/renderer.h"

namespace fuelgx
{

constexpr float kFarCutUnitMeters = 10.0f;               // renderer +0x1094 / +0x1140
constexpr float kLodViewportScale = 0.36397023f / 0.91633117f; // tan(20 deg) / tan(42.5 deg)
constexpr float kLodUnitMeters = kFarCutUnitMeters * kLodViewportScale;
constexpr float kFadeBandMeters = 20.0f;     // 0x00672950: linear fade-out length behind the fade distance
constexpr float kMinVisibleFade = 0.01f;     // objects below this are not drawn
// Node +0xC bits 0x20000 / 0x400000 << (viewport index) force or skip part 0. The only node with one of them here (the
// lodge, 0x20000) follows the plain distance rule in the retail trace, so the main view is not viewport 0: not applied.

// Opacity factor of an object at `dist` metres (0x00672950). 0 = do not draw.
inline float ObjectFade(float fadeDistance, const DpcDrawRange& range, float nodeScale, float dist, float alpha = 1.0f)
{
    if (range.farCut != 0.0f && range.farCut * kFarCutUnitMeters < dist)
        return 0.0f;
    const float unit = kLodUnitMeters * nodeScale;
    const float fadeStart = fadeDistance * unit;
    if (fadeDistance != 0.0f && dist > fadeStart)
    {
        const float f = 1.0f - (dist - fadeStart) / kFadeBandMeters;
        return (f <= 0.0f) ? 0.0f : alpha * f;
    }
    const float nearEnd = range.nearFade * unit;
    if (range.nearFade != 0.0f && dist < nearEnd)
    {
        const float t = dist / nearEnd;
        return alpha * t * t * t;
    }
    return alpha;
}

// What is solid near the car has to be seen: a shortened fade distance (WorldCullView::fadeScale) of a solid object does not
// go below this, or below that of the original where it is less. The factor to use in place of `fadeScale`.
constexpr float kSolidSeenMeters = 60.0f;
inline float SolidFadeScale(float fadeDistance, float nodeScale, float fadeScale)
{
    const float full = fadeDistance * kLodUnitMeters * nodeScale;
    if (fadeScale >= 1.0f || !(full > 0.0f))
        return fadeScale;
    return fmaxf(fadeScale, fminf(full, kSolidSeenMeters) / full);
}

// Retail part index (0x00884170) for a Lod_Z with `partCount` parts.
inline uint32_t SelectLodIndex(float dist, float lodDistance, float nodeScale, uint32_t partCount)
{
    if (partCount <= 1u)
        return 0u;
    const float unit = kLodUnitMeters * lodDistance * nodeScale;
    if (!(unit > 0.0f))
        return partCount - 1u;
    const float x = dist / unit;
    if (!(x >= 1.0f))
        return 0u;
    uint32_t bits = 0u;
    memcpy(&bits, &x, 4u);
    const uint32_t index = ((bits >> 23) & 0xFFu) - 126u;
    return (index < partCount) ? index : partCount - 1u;
}

// The retail rule with a dead band: the previous part stays selected until the distance is `kLodHysteresis` past the
// switch point, so a camera resting on a boundary does not flip between two parts. previous < 0 = no history.
constexpr float kLodHysteresis = 0.04f;
inline uint32_t SelectLodIndexStable(float dist, float lodDistance, float nodeScale, uint32_t partCount, int previous)
{
    const uint32_t wanted = SelectLodIndex(dist, lodDistance, nodeScale, partCount);
    if (previous < 0 || static_cast<uint32_t>(previous) == wanted || static_cast<uint32_t>(previous) >= partCount)
        return wanted;
    const float probe = (wanted > static_cast<uint32_t>(previous)) ? dist * (1.0f - kLodHysteresis)
                                                                    : dist * (1.0f + kLodHysteresis);
    return SelectLodIndex(probe, lodDistance, nodeScale, partCount);
}

// View distance of the placed objects (view +0x72C, set by 0x0053C400 next to near and far = 50000): retail tests them
// against a frustum that ends here. Nodes with kNodeFarVisible are tested against the one that ends at the far plane.
constexpr float kObjectViewDistance = 1000.0f;

// Smallest projected bounding sphere radius the camera view draws, in pixels. 0 as in retail: the collection
// 0x007FD670, the frustum test 0x00821620, Lod_Z::Draw 0x00884170 and the fade 0x00672950 know no size. The quality
// presets raise it (tunable objminpx).
constexpr float kMinProjectedRadiusPixels = 0.0f;

// Camera data for culling. The four side planes come from the view-projection matrix (row vectors, D3D layout), so
// they hold for either handedness of the view matrix and either depth convention; together they also reject
// everything behind the eye.
class OcclusionPicture;
class GreatWalls;

// What a part of an object looks like from afar, noted when it is loaded, for KeepLook.
struct PartLook
{
    enum : uint8_t { kGloss = 1u, kColour = 2u };
    uint16_t triangles = 0; // 0: not loaded
    uint8_t colour[3] = {}; // of its textures' means times the material colours, by triangles; with kColour
    uint8_t known = 0;      // kGloss: a specular map and a specular colour
};

// Adds up the submeshes of a part.
struct PartLookSum
{
    uint32_t triangles = 0, coloured = 0;
    float colour[3] = {};
    bool gloss = false;
    void Add(uint32_t count, bool glossy, const uint8_t* mean, const Vec3f& diffuse) // `mean`: null when it is not known
    {
        triangles += count;
        gloss = gloss || glossy;
        if (!mean)
            return;
        coloured += count;
        const float d[3] = {diffuse.x, diffuse.y, diffuse.z};
        for (int c = 0; c < 3; ++c)
            colour[c] += static_cast<float>(count) * static_cast<float>(mean[c]) * d[c];
    }
    PartLook Look() const
    {
        PartLook look;
        look.triangles = static_cast<uint16_t>(triangles < 65535u ? triangles : 65535u);
        look.known = gloss ? static_cast<uint8_t>(PartLook::kGloss) : static_cast<uint8_t>(0u);
        if (coloured == 0u || 2u * coloured < triangles) // too little of it is known
            return look;
        look.known |= PartLook::kColour;
        for (int c = 0; c < 3; ++c)
            look.colour[c] = static_cast<uint8_t>(fminf(fmaxf(colour[c] / static_cast<float>(coloured), 0.0f), 255.0f));
        return look;
    }
};

// Whether `coarse` in place of `fine` is seen as another surface: its gloss is gone, or its colour is clearly another one.
constexpr float kOtherColour = 0.3f; // the largest change of a channel, by the brightest channel of both
inline bool LosesLook(const PartLook& fine, const PartLook& coarse)
{
    if (fine.triangles == 0u || coarse.triangles == 0u)
        return false;
    if ((fine.known & PartLook::kGloss) != 0u && (coarse.known & PartLook::kGloss) == 0u)
        return true;
    if ((fine.known & coarse.known & PartLook::kColour) == 0u)
        return false;
    int most = 1, change = 0;
    for (int c = 0; c < 3; ++c)
    {
        const int a = fine.colour[c], b = coarse.colour[c], d = a > b ? a - b : b - a;
        most = a > most ? a : most;
        most = b > most ? b : most;
        change = d > change ? d : change;
    }
    return static_cast<float>(change) > kOtherColour * static_cast<float>(most);
}

// The answer LookRoom gave an object, and in which picture.
struct KeptLook
{
    uint16_t picture = 0;
    uint8_t state = 0; // 0: not asked yet, 1: kept, 2: refused
};

// The triangles a view may spend on finer parts that keep their look (tunable `keeplook`). An answer holds as long as the object
// asks in every picture, so for as long as it is in view and between the two distances: what is kept is not dropped when others come,
// and what was refused does not come back when room is left, which would be a jump in full view. So two objects never take turns.
struct LookRoom
{
    uint32_t limit = 0, used = 0, held = 0; // held: of those kept in the last picture that have not asked again yet
    uint16_t picture = 0;
    uint32_t pictures = 0, most = 0, refused = 0; // for the log, since ResetCounts
    uint64_t sum = 0;
    void ResetCounts()
    {
        sum = 0u;
        pictures = most = refused = 0u;
    }
    void Begin(uint32_t triangles)
    {
        ++pictures;
        sum += used;
        most = used > most ? used : most;
        limit = triangles;
        held = used;
        used = 0u;
        ++picture;
    }
    bool Kept(const KeptLook& k) const { return k.state == 1u && static_cast<uint16_t>(picture - k.picture) <= 1u; }
    bool Ask(KeptLook* k, uint32_t extra)
    {
        if (k->state != 0u && k->picture == picture)
            return k->state == 1u;
        const bool known = k->state != 0u && static_cast<uint16_t>(picture - k->picture) == 1u;
        if (!known)
        {
            k->state = used + held + extra <= limit ? 1u : 2u;
            refused += k->state == 2u;
        }
        else if (k->state == 1u)
            held -= extra < held ? extra : held;
        k->picture = picture;
        if (k->state == 1u)
            used += extra;
        return k->state == 1u;
    }
};

struct WorldCullView
{
    Vec3f eye = {0.0f, 0.0f, 0.0f};
    Vec4f planes[4] = {};         // inside: dot(xyz, p) + w >= 0, xyz normalised
    float pixelsPerUnit = 0.0f;   // projected size in pixels = size / distance * pixelsPerUnit
    float minProjectedPixels = kMinProjectedRadiusPixels; // smallest projected bounding sphere radius in pixels
    float minHeavyPixels = 0.0f;   // the same for what is heavy (IsHeavy), camera view only (HeavyFade), 0: as the others
    float minVehiclePixels = 0.0f; // the same for other vehicles and their drivers (VehicleTooSmall), 0: all are drawn
    float minRadius = 0.0f;       // > 0: parallel projection (shadow slice), smallest radius that is drawn
    float minPlantRadius = 0.0f;  // shadow slice: smallest plant that casts
    float lodScale = 1.0f;        // factor on the distances at which a coarser part is chosen
    float largeLodScale = 1.0f;   // the same for models larger than kLargeModelMeters and for what is near (SelectPart)
    float casterCoarseness = 1.0f; // shadow slice: how much coarser than the main view the casters are
    bool lodHistory = true;       // the choice is remembered for the hysteresis of the main view
    bool resetLodHistory = false; // ignore previous part once (when lodScale changes between segments)
    float fadeScale = 1.0f;       // factor on the distances at which objects fade out
    Vec3f forward = {0.0f, 0.0f, 1.0f};
    float viewDistance = 0.0f;    // > 0: depth where the frustum of the ordinary objects ends (kObjectViewDistance)
    float farDistance = 0.0f;     // > viewDistance: the same for objects that still look large there (ObjectViewDistance)
    float farPixels = 0.0f;       // their projected radius at the depth where they end
    float blendDistance = 0.0f;   // > 0: metres beyond which translucent world submeshes are skipped (blendfar)
    // Shadow slice with receiverCount > 0: a caster has to be able to throw its shadow into these planes.
    Vec4f receivers[6u + 32u] = {}; // the last ones from AddShadowMaskPlanes (retail_shadow.h)
    uint32_t receiverCount = 0u;
    OcclusionPicture* walls = nullptr; // what stands fully behind them is left out; filled by the world's draws (occlusion.h)
    const GreatWalls* greatWalls = nullptr; // main view: ground fully behind them is left out (great_walls.h)
    const OcclusionPicture* greatPicture = nullptr; // the same, drawn already: objects behind it are left out (thinghide)
    const OcclusionPicture* Walls() const { return walls ? walls : greatPicture; }
    LookRoom* lookRoom = nullptr; // KeepLook; null: no part is kept for its look
    bool clearLens = false; // a camera flight: no grass around the lens
    Vec3f shadowWay = {0.0f, -1.0f, 0.0f}; // unit vector away from the light
    float receiverMargin = 0.0f;           // metres the planes are moved outwards
};

// Models of this radius (their own, before the scale of the place) keep the distance of `lodscale` when `objlod` is lower:
// the coarser level of the largest one, 171 m, stands up to 28 m beside the finer one.
constexpr float kLargeModelMeters = 100.0f;

// The part of an object by both scales: a lower `lodScale` brings the coarser part sooner, but not while the near side of the
// object is within kNearSideMeters (`nearDist` metres from the eye, 0 or less inside its sphere). The pivot of a deck one drives on
// can be 40 m away, and near shadows (up to 17.5 m) fade too early on the long triangles of a coarser part. With equal scales
// this is SelectLodIndexStable alone. The change at that distance has a dead band too.
constexpr float kNearSideMeters = 20.0f;

inline uint32_t SelectPart(float lodScale, float largeLodScale, float pivotDist, float nearDist, float modelRadius, float lodDistance,
                           float nodeScale, uint32_t partCount, int previous)
{
    const bool large = modelRadius > kLargeModelMeters;
    if (lodScale > largeLodScale && !large)
        return SelectLodIndexStable(pivotDist, lodDistance, nodeScale * lodScale, partCount, previous);
    const uint32_t part = SelectLodIndexStable(pivotDist, lodDistance, nodeScale * largeLodScale, partCount, previous);
    if (lodScale >= largeLodScale || large)
        return part;
    const bool wasSooner = previous > static_cast<int>(part);
    if (nearDist < kNearSideMeters + (previous >= 0 && !wasSooner ? 1.0f : 0.0f))
        return part;
    return SelectLodIndexStable(pivotDist, lodDistance, nodeScale * lodScale, partCount, previous);
}
inline uint32_t SelectPart(const WorldCullView& v, float pivotDist, float nearDist, float modelRadius, float lodDistance,
                           float nodeScale, uint32_t partCount, int previous)
{
    return SelectPart(v.lodScale, v.largeLodScale, pivotDist, nearDist, modelRadius, lodDistance, nodeScale, partCount, previous);
}

// The coarser part of some models is seen as another surface: a fire engine in the sun turns dark without its gloss, the trusses of a
// bridge go from rust brown to green. So `sooner`, the answer of SelectPart, stays at a finer part as far as that of `largeLodScale`
// where LosesLook says so and the view has room for its triangles (LookRoom). `look(k)`: the PartLook of part k. `visible()`: whether
// the object is in the camera's view; it is asked only when it matters. Null: only what the last picture kept, for the walls and the
// other views, which take no room.
template <class Look, class Visible>
inline uint32_t KeepLook(const WorldCullView& v, float pivotDist, float lodDistance, float nodeScale, uint32_t partCount, int previous,
                         uint32_t sooner, const Look& look, KeptLook* kept, const Visible* visible)
{
    if (!v.lookRoom || v.lookRoom->limit == 0u || v.lodScale >= v.largeLodScale || sooner == 0u || sooner >= partCount)
        return sooner;
    const uint32_t finer = SelectLodIndexStable(pivotDist, lodDistance, nodeScale * v.largeLodScale, partCount, previous);
    uint32_t part = sooner;
    while (part > finer && LosesLook(look(finer), look(part)))
        --part;
    if (part >= sooner)
        return sooner;
    if (!visible || !v.lodHistory || v.minRadius > 0.0f)
        return v.lookRoom->Kept(*kept) ? part : sooner;
    const uint32_t fine = look(part).triangles, coarse = look(sooner).triangles;
    return (*visible)() && v.lookRoom->Ask(kept, fine > coarse ? fine - coarse : 0u) ? part : sooner;
}

// `cameraWorld` is the rigid camera-to-world matrix given to Renderer::SetViewMatrix (row 3 = eye), `projection` the
// one given to SetProjectionMatrix, so culling cannot disagree with what is drawn.
inline WorldCullView MakeWorldCullView(const Mat4& cameraWorld, const Mat4& projection, float viewportHeight)
{
    const float* c = cameraWorld.m;
    const Vec3f eye = {c[12], c[13], c[14]};
    Mat4 view = {}; // inverse of a rigid transform: transposed rotation, rotated negative translation
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k)
            view.m[r * 4 + k] = c[k * 4 + r];
    for (int k = 0; k < 3; ++k)
        view.m[12 + k] = -(eye.x * c[k * 4] + eye.y * c[k * 4 + 1] + eye.z * c[k * 4 + 2]);
    view.m[15] = 1.0f;

    Mat4 vp;
    for (int r = 0; r < 4; ++r)
        for (int k = 0; k < 4; ++k)
        {
            float s = 0.0f;
            for (int n = 0; n < 4; ++n)
                s += view.m[r * 4 + n] * projection.m[n * 4 + k];
            vp.m[r * 4 + k] = s;
        }
    WorldCullView v;
    v.eye = eye;
    { // the direction in which clip w grows; a parallel projection has none
        const Vec3f w = {vp.m[3], vp.m[7], vp.m[11]};
        const float len = sqrtf(w.x * w.x + w.y * w.y + w.z * w.z);
        if (len > 0.0f)
            v.forward = {w.x / len, w.y / len, w.z / len};
    }
    for (int i = 0; i < 4; ++i)
    {
        const int axis = i >> 1;                       // clip x, clip x, clip y, clip y
        const float sign = (i & 1) ? -1.0f : 1.0f;     // w + clip >= 0 and w - clip >= 0
        float p[4];
        for (int r = 0; r < 4; ++r)
            p[r] = vp.m[r * 4 + 3] + sign * vp.m[r * 4 + axis];
        const float len = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        const float inv = (len > 0.0f) ? 1.0f / len : 0.0f;
        v.planes[i] = {p[0] * inv, p[1] * inv, p[2] * inv, p[3] * inv};
    }
    const float yScale = sqrtf(vp.m[1] * vp.m[1] + vp.m[5] * vp.m[5] + vp.m[9] * vp.m[9]);
    v.pixelsPerUnit = yScale * 0.5f * viewportHeight;
    return v;
}

// Can the shadow of the sphere, swept from it along `shadowWay` without end, reach inside all receiver planes?
// Conservative: a sphere is only rejected when one plane has it outside for the whole sweep.
inline bool ShadowReaches(const WorldCullView& v, const Vec3f& c, float radius)
{
    for (uint32_t i = 0u; i < v.receiverCount; ++i)
    {
        const Vec4f& p = v.receivers[i];
        if (p.x * c.x + p.y * c.y + p.z * c.z + p.w < -radius - v.receiverMargin &&
            p.x * v.shadowWay.x + p.y * v.shadowWay.y + p.z * v.shadowWay.z <= 0.0f)
            return false;
    }
    return true;
}

// The receivers of a shadow slice: the main frustum between two view depths.
inline void SetShadowReceivers(WorldCullView* slice, const WorldCullView& mainView, const Vec3f& toLight, float nearDepth,
                               float farDepth, float margin)
{
    for (int i = 0; i < 4; ++i)
        slice->receivers[i] = mainView.planes[i];
    const Vec3f& f = mainView.forward;
    const float eyeDepth = f.x * mainView.eye.x + f.y * mainView.eye.y + f.z * mainView.eye.z;
    slice->receivers[4] = {f.x, f.y, f.z, -eyeDepth - nearDepth};
    slice->receivers[5] = {-f.x, -f.y, -f.z, eyeDepth + farDepth};
    slice->receiverCount = 6u;
    const float length = sqrtf(toLight.x * toLight.x + toLight.y * toLight.y + toLight.z * toLight.z);
    const float k = (length > 0.0f) ? -1.0f / length : 0.0f;
    slice->shadowWay = {toLight.x * k, toLight.y * k, toLight.z * k};
    slice->receiverMargin = margin;
}

inline bool SphereInView(const WorldCullView& v, const Vec3f& c, float radius)
{
    for (int i = 0; i < 4; ++i)
        if (v.planes[i].x * c.x + v.planes[i].y * c.y + v.planes[i].z * c.z + v.planes[i].w < -radius)
            return false;
    return v.receiverCount == 0u || ShadowReaches(v, c, radius);
}

// A box by its centre and three half edges, for things a sphere is far too big for: long, flat or thin ones.
struct CullBox
{
    Vec3f center, x, y, z;
};

inline CullBox PlacedBox(const Vec3f& lo, const Vec3f& hi, const Mat4& world)
{
    const float* m = world.m;
    const Vec3f c = {0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)};
    const Vec3f h = {0.5f * (hi.x - lo.x), 0.5f * (hi.y - lo.y), 0.5f * (hi.z - lo.z)};
    return {{c.x * m[0] + c.y * m[4] + c.z * m[8] + m[12], c.x * m[1] + c.y * m[5] + c.z * m[9] + m[13],
             c.x * m[2] + c.y * m[6] + c.z * m[10] + m[14]},
            {h.x * m[0], h.x * m[1], h.x * m[2]},
            {h.y * m[4], h.y * m[5], h.y * m[6]},
            {h.z * m[8], h.z * m[9], h.z * m[10]}};
}

constexpr float kBoxSlack = 0.5f; // metres: what the wind moves, and the soft edge of a shadow

// As SphereInView, tighter. Conservative too: only a box that is outside one plane as a whole is rejected.
inline bool BoxInView(const WorldCullView& v, const CullBox& b)
{
    const auto beyond = [&b](const Vec4f& p) { // metres from the plane to the nearest corner, > 0: all of it is outside
        const auto along = [&p](const Vec3f& e) { return fabsf(p.x * e.x + p.y * e.y + p.z * e.z); };
        return -(p.x * b.center.x + p.y * b.center.y + p.z * b.center.z + p.w) - along(b.x) - along(b.y) - along(b.z) - kBoxSlack;
    };
    for (int i = 0; i < 4; ++i)
        if (beyond(v.planes[i]) > 0.0f)
            return false;
    for (uint32_t i = 0u; i < v.receiverCount; ++i)
    {
        const Vec4f& p = v.receivers[i];
        if (p.x * v.shadowWay.x + p.y * v.shadowWay.y + p.z * v.shadowWay.z <= 0.0f && beyond(p) > v.receiverMargin)
            return false;
    }
    return true;
}

constexpr float kVehicleCullRadius = 8.0f; // around a vehicle's place, with its driver: the longest truck and some

// Where an object of this radius ends: at viewDistance, or as far as farDistance while it covers more than farPixels.
inline float ObjectViewDistance(const WorldCullView& v, float objectRadius)
{
    if (!(v.viewDistance > 0.0f) || !(v.farDistance > v.viewDistance) || !(v.farPixels > 0.0f))
        return v.viewDistance;
    return fminf(v.farDistance, fmaxf(v.viewDistance, objectRadius * v.pixelsPerUnit / v.farPixels));
}

// `objectRadius`: of the whole object the sphere is a part of, so that it ends as one.
inline bool SphereBeyondViewDistance(const WorldCullView& v, const Vec3f& c, float radius, float objectRadius = 0.0f)
{
    if (!(v.viewDistance > 0.0f))
        return false;
    const float depth = (c.x - v.eye.x) * v.forward.x + (c.y - v.eye.y) * v.forward.y + (c.z - v.eye.z) * v.forward.z;
    return depth - radius > ObjectViewDistance(v, objectRadius);
}

// Blended world submeshes beyond `blendDistance` (when > 0) are skipped to cut distant translucent overdraw.
inline bool BlendedBeyondDistance(const WorldCullView& v, float distance)
{
    return v.blendDistance > 0.0f && distance > v.blendDistance;
}

// Fades ordinary objects out over kFadeBandMeters at the end of a shortened viewDistance.
// Returns 1 when viewDistance is off or at least kObjectViewDistance (standard picture unchanged).
inline float ViewDistanceFade(const WorldCullView& v, float dist, float objectRadius = 0.0f)
{
    const float end = ObjectViewDistance(v, objectRadius);
    if (!(end > 0.0f) || end >= kObjectViewDistance)
        return 1.0f;
    const float fadeStart = end - kFadeBandMeters;
    if (dist <= fadeStart)
        return 1.0f;
    const float f = 1.0f - (dist - fadeStart) / kFadeBandMeters;
    return (f <= 0.0f) ? 0.0f : f;
}

// View depth of the point of a sphere or box that is nearest to the eye plane, as the pixel shaders measure it.
inline float NearestViewDepth(const WorldCullView& v, const Vec3f& c, float radius)
{
    return (c.x - v.eye.x) * v.forward.x + (c.y - v.eye.y) * v.forward.y + (c.z - v.eye.z) * v.forward.z - radius;
}
inline float NearestViewDepth(const WorldCullView& v, const Vec3f& lo, const Vec3f& hi)
{
    const Vec3f& f = v.forward;
    return ((f.x > 0.0f ? lo.x : hi.x) - v.eye.x) * f.x + ((f.y > 0.0f ? lo.y : hi.y) - v.eye.y) * f.y +
           ((f.z > 0.0f ? lo.z : hi.z) - v.eye.z) * f.z;
}

inline bool SphereTooSmall(const WorldCullView& v, float radius, float dist)
{
    if (v.minRadius > 0.0f)
        return radius < v.minRadius;
    return radius * v.pixelsPerUnit < v.minProjectedPixels * dist;
}

// Something of many triangles goes at a larger size on the screen than the rest: it is dear for the few pixels it has there. The
// barriers, arrow boards and other marks of a track have 12 to 584 triangles and stay. So does what is long and low: the pieces of
// a guard rail (10.8 x 1.2 m) make one line, and it would break up. A car is up to 3.2 times as long as it is high.
constexpr uint32_t kHeavyTriangles = 600u;
constexpr float kLongThing = 5.0f; // times its height
inline bool IsHeavy(uint32_t triangles, const Vec3f& lo, const Vec3f& hi) // the box of the model, y up
{
    return triangles >= kHeavyTriangles && fmaxf(hi.x - lo.x, hi.z - lo.z) <= kLongThing * (hi.y - lo.y);
}

// The opacity of something heavy: 0 below minHeavyPixels, 1 from a quarter above it.
constexpr float kHeavyBand = 0.25f;
inline float HeavyFade(const WorldCullView& v, bool heavy, float radius, float dist)
{
    if (v.minHeavyPixels <= 0.0f || !heavy || v.minRadius > 0.0f || v.pixelsPerUnit <= 0.0f)
        return 1.0f;
    const float limit = v.minHeavyPixels * dist, band = limit * kHeavyBand;
    return band > 0.0f ? fminf(fmaxf((radius * v.pixelsPerUnit - limit) / band, 0.0f), 1.0f) : 1.0f;
}

inline float Distance(const Vec3f& a, const Vec3f& b)
{
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

// Whether a vehicle or its driver covers too little to be drawn. `was`: the answer of the picture before; a tenth of the limit lies
// between going and coming back.
constexpr float kDriverSeenRadius = 0.7f; // metres
inline bool VehicleTooSmall(const WorldCullView& v, const Vec3f& at, float radius, bool* was)
{
    const float limit = v.minVehiclePixels * (*was ? 1.1f : 1.0f);
    *was = limit > 0.0f && radius * v.pixelsPerUnit < limit * Distance(at, v.eye);
    return *was;
}

} // namespace fuelgx
