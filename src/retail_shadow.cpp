#include "fuelgx/retail_shadow.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <array>

#include "fuelgx/world_axes.h"
#include "fuelgx/world_lod.h"
#ifdef __vita__
#include "fuelgx/formats.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_postfx.h"
#include "fuelgx/layout.h"
#include "fuelgx/retail_light.h"
#include "fuelgx/tunable.h"
#endif

namespace fuelgx
{
namespace
{
constexpr float kLightDistance = 10000.0f;
constexpr float kFloorMargin = 0.1f;
constexpr float kSliceScale[kShadowSliceCount] = {1.0f, 1.05f, 1.05f, 1.05f};
constexpr float kAddBias[kShadowSliceCount] = {0.03867187f, 0.140625f, 0.5566406f, 3.011719f};

float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3f Row(const Mat4& m, int row) { return {m.m[row * 4], m.m[row * 4 + 1], m.m[row * 4 + 2]}; }
} // namespace

void FitRetailShadowSlice(uint32_t index, const Mat4& cameraWorld, const Mat4& projection, const Vec3f& toLight,
                          RetailShadowSlice* out)
{
    const axes::CameraBasis light = axes::MakeCameraBasis({-toLight.x, -toLight.y, -toLight.z});
    RetailShadowSlice s;
    s.eye = Row(cameraWorld, 3);
    s.right = light.right;
    s.up = light.up;
    s.toLight = {-light.forward.x, -light.forward.y, -light.forward.z};

    const Vec3f right = Row(cameraWorld, 0), up = Row(cameraWorld, 1), forward = Row(cameraWorld, 2);
    const float tanX = 1.0f / fabsf(projection.m[0]), tanY = 1.0f / fabsf(projection.m[5]);
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (int corner = 0; corner < 8; ++corner)
    {
        const float z = kShadowSplits[index + ((corner & 4) ? 1u : 0u)];
        const float x = (corner & 1) ? tanX * z : -tanX * z;
        const float y = (corner & 2) ? tanY * z : -tanY * z;
        const Vec3f p = {right.x * x + up.x * y + forward.x * z, right.y * x + up.y * y + forward.y * z,
                         right.z * x + up.z * y + forward.z * z};
        const float v[3] = {Dot(p, s.right), Dot(p, s.up), Dot(p, s.toLight)};
        for (int i = 0; i < 3; ++i)
        {
            lo[i] = fminf(lo[i], v[i]);
            hi[i] = fmaxf(hi[i], v[i]);
        }
    }
    s.width = (hi[0] - lo[0]) * kSliceScale[index];
    s.height = (hi[1] - lo[1]) * kSliceScale[index];
    s.minX = 0.5f * (lo[0] + hi[0] - s.width);
    s.maxY = 0.5f * (lo[1] + hi[1] + s.height);
    s.minDepth = lo[2] - kFloorMargin;
    s.valid = true;
    *out = s;
}

namespace
{
// Keeps a texel size that had to be larger than wished for until much less would do: every change moves all edges once.
float TexelSize(float kept, float wish, float needed)
{
    if (kept > wish && kept >= needed && needed > 0.75f * kept)
        return kept;
    return needed <= wish ? wish : 1.1f * needed;
}
} // namespace

void SnapRetailShadowSlice(RetailShadowSlice* slice, RetailShadowGrid* grid, float groundTexel, uint32_t maxRows)
{
    RetailShadowSlice& s = *slice;
    RetailShadowGrid& g = *grid;
    constexpr float kPair = 2.0f;         // texels: the blurred copy takes them in pairs, so the grid is of pairs too
    constexpr uint32_t kMargin = 8u;      // texels: one pair for the grid and one for the blur at each side
    constexpr float kAnchorReach = 64.0f; // metres
    constexpr float kColumns = static_cast<float>(kShadowSliceTexels);
    const float slope = fmaxf(s.toLight.y, 0.2f);
    if (!g.valid)
        g = RetailShadowGrid{true, s.eye, 0.0f, 0.0f};
    g.texelX = TexelSize(g.texelX, groundTexel, s.width / (kColumns - static_cast<float>(kMargin)));
    g.texelY = TexelSize(g.texelY, groundTexel * slope, s.height / static_cast<float>(maxRows - kMargin));

    const float pairX = kPair * g.texelX, pairY = kPair * g.texelY;
    Vec3f d = {s.eye.x - g.anchor.x, s.eye.y - g.anchor.y, s.eye.z - g.anchor.z};
    if (Dot(d, d) > kAnchorReach * kAnchorReach)
    {
        // To another corner of the same grid; along the light any distance will do.
        const float x = floorf(Dot(d, s.right) / pairX) * pairX, y = floorf(Dot(d, s.up) / pairY) * pairY,
                    z = Dot(d, s.toLight);
        g.anchor = {g.anchor.x + s.right.x * x + s.up.x * y + s.toLight.x * z, g.anchor.y + s.right.y * x + s.up.y * y + s.toLight.y * z,
                    g.anchor.z + s.right.z * x + s.up.z * y + s.toLight.z * z};
        d = {s.eye.x - g.anchor.x, s.eye.y - g.anchor.y, s.eye.z - g.anchor.z};
    }
    const float eyeX = Dot(d, s.right), eyeY = Dot(d, s.up);
    const float middle = s.minX + 0.5f * s.width, bottom = s.maxY - s.height;
    s.width = kColumns * g.texelX;
    s.minX = floorf((eyeX + middle - 0.5f * s.width) / pairX + 0.5f) * pairX - eyeX;
    s.maxY = (ceilf((eyeY + s.maxY) / pairY) + 1.0f) * pairY - eyeY;
    const uint32_t rows = static_cast<uint32_t>((s.maxY - bottom) / g.texelY) + 3u;
    s.rows = std::min((rows + 15u) & ~15u, maxRows);
    s.height = static_cast<float>(s.rows) * g.texelY;
}

void RetailShadowViewToAtlas(const RetailShadowSlice& s, uint32_t index, const Mat4& cameraWorld, float rows[3][4])
{
    const Vec3f eye = Row(cameraWorld, 3);
    const Vec3f moved = {eye.x - s.eye.x, eye.y - s.eye.y, eye.z - s.eye.z};
    const Vec3f axis[3] = {s.right, s.up, s.toLight};
    constexpr float kPart = 1.0f / static_cast<float>(kShadowSliceCount);
    const float part = kPart * static_cast<float>(s.rows) / static_cast<float>(kShadowSliceTexels);
    const float scale[3] = {1.0f / s.width, -part / s.height, kShadowDepthPerMeter};
    const float origin[3] = {s.minX, s.maxY, s.minDepth};
    const float base[3] = {0.0f, kPart * static_cast<float>(index), 0.0f};
    for (int i = 0; i < 3; ++i)
    {
        for (int k = 0; k < 3; ++k)
            rows[i][k] = Dot(axis[i], Row(cameraWorld, k)) * scale[i];
        rows[i][3] = (Dot(axis[i], moved) - origin[i]) * scale[i] + base[i];
    }
}

void RetailShadowFloor(const RetailShadowSlice& s, const Vec3f& at, const Vec3f& n, float plane[8])
{
    constexpr float kRelief = 3.0f; // metres that the ground far from the car may lie lower than the plane
    const Vec3f moved = {at.x - s.eye.x, at.y - s.eye.y, at.z - s.eye.z};
    // Points x * right + y * up + z * toLight of the light's space: z of the plane for each x and y
    const float along = 1.0f / fmaxf(Dot(s.toLight, n), 0.2f);
    const float x = -Dot(s.right, n) * along, y = -Dot(s.up, n) * along,
                z = (Dot(moved, n) - kRelief) * along - s.minDepth;
    const float high = s.height * 2.0f * static_cast<float>(kShadowSliceTexels) / static_cast<float>(s.rows);
    plane[0] = kShadowDepthPerMeter * x * s.width;
    plane[1] = -kShadowDepthPerMeter * y * high;
    plane[2] = kShadowDepthPerMeter * (z + x * s.minX + y * s.maxY);
    plane[3] = kShadowDepthPerMeter * kRelief * along;
    plane[4] = (Dot(moved, s.right) - s.minX) / s.width;
    plane[5] = (s.maxY - Dot(moved, s.up)) / high;
    plane[6] = s.width;
    plane[7] = high;
}

namespace
{
// The convex outline of points in u and v, each widened to a square of `margin` texels. 0: more than `most` corners.
uint32_t Outline(const float (*points)[2], uint32_t n, float margin, uint32_t most, float (*out)[2])
{
    constexpr float kRows = 2.0f * static_cast<float>(kShadowSliceTexels), kColumns = static_cast<float>(kShadowSliceTexels);
    constexpr uint32_t kMost = 13u;
    std::array<float, 2> at[4u * kMost];
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < std::min(n, kMost); ++i)
        for (int k = 0; k < 4; ++k, ++count)
        {
            at[count][0] = points[i][0] + ((k & 1) ? margin : -margin) / kColumns;
            at[count][1] = points[i][1] + ((k & 2) ? margin : -margin) / kRows;
        }
    // From the leftmost point along one side and back along the other. (Walking from corner to corner lost its way now and then where three
    // points lie nearly on a line.)
    std::sort(at, at + count, [](const std::array<float, 2>& a, const std::array<float, 2>& b) { return a < b; });
    std::array<float, 2> hull[8u * kMost];
    uint32_t corners = 0u;
    for (int side = 0; side < 2; ++side)
    {
        const uint32_t first = corners;
        for (uint32_t i = 0u; i < count; ++i)
        {
            const std::array<float, 2>& p = at[side == 0 ? i : count - 1u - i];
            while (corners >= first + 2u)
            {
                const std::array<float, 2>&a = hull[corners - 2u], &b = hull[corners - 1u];
                if ((b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]) > 0.0f)
                    break;
                --corners;
            }
            hull[corners++] = p;
        }
        --corners; // the other side begins with it
    }
    if (corners > most)
        return 0u;
    for (uint32_t i = 0u; i < corners; ++i)
    {
        out[i][0] = hull[i][0];
        out[i][1] = hull[i][1];
    }
    return corners;
}

// The eye and the four far corners of slice 0, relative to the eye that the slice was fitted for
void ViewCorners(const RetailShadowSlice& s, const Mat4& cameraWorld, const Mat4& projection, Vec3f out[5])
{
    const Vec3f right = Row(cameraWorld, 0), up = Row(cameraWorld, 1), forward = Row(cameraWorld, 2), eye = Row(cameraWorld, 3);
    const float far = kShadowSplits[1], x = far / fabsf(projection.m[0]), y = far / fabsf(projection.m[5]);
    for (int i = 0; i < 5; ++i)
    {
        const float a = i == 0 ? 0.0f : (i & 1) ? x : -x, b = i == 0 ? 0.0f : (i & 2) ? y : -y, c = i == 0 ? 0.0f : far;
        out[i] = {eye.x - s.eye.x + right.x * a + up.x * b + forward.x * c, eye.y - s.eye.y + right.y * a + up.y * b + forward.y * c,
                  eye.z - s.eye.z + right.z * a + up.z * b + forward.z * c};
    }
}

void ToSlice(const RetailShadowSlice& s, const Vec3f& p, float out[2])
{
    const float high = s.height * 2.0f * static_cast<float>(kShadowSliceTexels) / static_cast<float>(s.rows);
    out[0] = (Dot(p, s.right) - s.minX) / s.width;
    out[1] = (s.maxY - Dot(p, s.up)) / high;
}
} // namespace

uint32_t RetailShadowOutline(const RetailShadowSlice& s, const Mat4& cameraWorld, const Mat4& projection, float out[kMaxShadowOutline][2])
{
    Vec3f corner[5];
    float at[5][2];
    ViewCorners(s, cameraWorld, projection, corner);
    for (int i = 0; i < 5; ++i)
        ToSlice(s, corner[i], at[i]);
    return Outline(at, 5u, 4.0f, kMaxShadowOutline, out); // texels of the atlas, two of the copy
}

uint32_t RetailShadowMask(const RetailShadowSlice& s, const Mat4& cameraWorld, const Mat4& projection, float lowest,
                          float out[kMaxShadowMask][2])
{
    constexpr float kMargin = 8.0f; // texels: the outline of the copy has 4, and each texel of the copy is made of two by two
    static constexpr uint8_t kEdges[8][2] = {{0, 1}, {0, 2}, {0, 3}, {0, 4}, {1, 2}, {1, 3}, {2, 4}, {3, 4}}; // 1 to 4: right/left, up/down
    Vec3f corner[5];
    float at[13][2];
    ViewCorners(s, cameraWorld, projection, corner);
    const float low = lowest - s.eye.y;
    uint32_t n = 0u;
    for (const Vec3f& p : corner)
        if (p.y >= low)
            ToSlice(s, p, at[n++]);
    for (const uint8_t(&e)[2] : kEdges)
    {
        const Vec3f &a = corner[e[0]], &b = corner[e[1]];
        if ((a.y >= low) == (b.y >= low))
            continue;
        const float t = (low - a.y) / (b.y - a.y);
        ToSlice(s, {a.x + t * (b.x - a.x), low, a.z + t * (b.z - a.z)}, at[n++]);
    }
    return n < 3u ? 0u : Outline(at, n, kMargin, kMaxShadowMask, out);
}

void AddShadowMaskPlanes(const RetailShadowSlice& s, const float (*mask)[2], uint32_t count, WorldCullView* view)
{
    constexpr uint32_t kRoom = sizeof(view->receivers) / sizeof(view->receivers[0]);
    if (count < 3u || view->receiverCount + count > kRoom)
        return;
    const float high = s.height * 2.0f * static_cast<float>(kShadowSliceTexels) / static_cast<float>(s.rows);
    float x[kMaxShadowMask], y[kMaxShadowMask], middle[2] = {0.0f, 0.0f}; // metres along right and up from the slice's eye
    for (uint32_t i = 0u; i < count; ++i)
    {
        x[i] = s.minX + mask[i][0] * s.width;
        y[i] = s.maxY - mask[i][1] * high;
        middle[0] += x[i] / static_cast<float>(count);
        middle[1] += y[i] / static_cast<float>(count);
    }
    for (uint32_t i = 0u; i < count; ++i)
    {
        const uint32_t k = (i + 1u) % count;
        const float ex = x[k] - x[i], ey = y[k] - y[i], length = sqrtf(ex * ex + ey * ey);
        if (length < 1e-3f)
            continue;
        float nx = -ey / length, ny = ex / length;
        if ((middle[0] - x[i]) * nx + (middle[1] - y[i]) * ny < 0.0f)
        {
            nx = -nx;
            ny = -ny;
        }
        // Leant by a hair, so that rounding does not make a shadow seem to come back to the plane on its way (ShadowReaches)
        constexpr float kLean = 1e-5f;
        const Vec3f n = {s.right.x * nx + s.up.x * ny + kLean * s.toLight.x, s.right.y * nx + s.up.y * ny + kLean * s.toLight.y,
                         s.right.z * nx + s.up.z * ny + kLean * s.toLight.z};
        view->receivers[view->receiverCount++] = {n.x, n.y, n.z, -Dot(n, s.eye) - (nx * x[i] + ny * y[i])};
    }
}

void RetailShadowSoftRow(const float rows[3][4], const float plane[4], float out[4])
{
    constexpr float kHigh = 0.5f * static_cast<float>(kShadowSliceCount); // the plane's v runs over two slices, the atlas' over all
    for (int c = 0; c < 4; ++c)
        out[c] = (rows[2][c] - plane[0] * rows[0][c] - plane[1] * kHigh * rows[1][c]) / kShadowDepthPerMeter;
    out[3] -= (plane[2] + plane[3]) / kShadowDepthPerMeter;
}

void RetailShadowCamera(const RetailShadowSlice& s, Mat4* cameraWorld, Mat4* projection)
{
    const float x = s.minX + 0.5f * s.width, y = s.maxY - 0.5f * s.height, z = s.minDepth + kLightDistance;
    const Vec3f eye = {s.eye.x + s.right.x * x + s.up.x * y + s.toLight.x * z,
                       s.eye.y + s.right.y * x + s.up.y * y + s.toLight.y * z,
                       s.eye.z + s.right.z * x + s.up.z * y + s.toLight.z * z};
    axes::CameraBasis basis;
    basis.right = s.right;
    basis.up = s.up;
    basis.forward = {-s.toLight.x, -s.toLight.y, -s.toLight.z};
    *cameraWorld = axes::CameraToWorld(basis, eye);
    memset(projection, 0, sizeof(*projection));
    projection->m[0] = 2.0f / s.width;
    projection->m[5] = 2.0f / s.height;
    projection->m[10] = -0.5f * kShadowDepthPerMeter; // stored depth 1 - z / 10 km, half of it + 0.5 before the fix-up
    projection->m[14] = 1.0f;
    projection->m[15] = 1.0f;
}

float RetailShadowAddBias(uint32_t index)
{
    return kAddBias[index] * static_cast<float>(kRetailShadowSliceTexels) / static_cast<float>(kShadowSliceTexels);
}

void RetailShadowSliceDistances(uint32_t count, float out[4])
{
    for (uint32_t i = 0u; i < 4u; ++i)
        out[i] = kShadowSplits[i + 1u];
    if (count >= kShadowSliceCount)
        return;
    // The shader fades from z + (w - z) / 2 to w. z only picks between matrices that are equal here.
    const float range = kShadowSplits[count];
    out[2] = 0.5f * range;
    out[3] = range;
}

uint32_t StepRetailShadows(RetailShadows* s, const Mat4& cameraWorld, const Mat4& projection, const Vec3f& toLight,
                           uint32_t count, uint32_t every)
{
    uint32_t mask = 1u;
    if (count > 1u && s->frame++ % std::max(every, 1u) == 0u)
    {
        if (s->next >= count)
            s->next = 1u;
        mask |= 1u << s->next;
        s->next = s->next % (count - 1u) + 1u;
    }
    for (uint32_t i = 0u; i < kShadowSliceCount; ++i)
    {
        if (i >= count)
        {
            s->slices[i].valid = false; // redrawn when the range grows again
            continue;
        }
        if (!s->slices[i].valid)
            mask |= 1u << i;
        if (mask & (1u << i))
            FitRetailShadowSlice(i, cameraWorld, projection, toLight, &s->slices[i]);
    }
    return mask;
}

#ifdef __vita__
namespace
{
constexpr float kLowSunHeight = 0.42f; // sine of 25 degrees

tune::Tunable gShadowSliceUse("shadowslices", static_cast<int>(kShadowSliceCount));
// > 0, with shadowslices 1: slice 1 is redrawn every nth picture, objects and ground alone (no plants, no terrain as casters), and what
// lies completely behind slice 0 reads it. No other shader and no further read of the map.
// A first try (docs/LIGHTING.md), off in every preset.
tune::Tunable gFarSlice("farslice", 0);
tune::Tunable gSoftShadow("softshadow", 0); // distance of the four texels the fast ground blends, tenths of a texel, 0: one read
// > 0, with shadowslices 1 and without farslice: slice 0 lies on a grid that stands still, in texels of so many millimetres of
// ground, and takes up to half the atlas for it. 0: fitted anew in every picture, as in the original.
tune::Tunable gShadowGrid("shadowgrid", 0);
tune::Tunable gShadowRows("shadowrows", 1024); // with shadowgrid: rows of the atlas that slice 0 may take
tune::Tunable gSoftView("softview", 0); // 1: the blurred copy is made only where the camera can see
tune::Tunable gShadowPlain("shadowplain", 0); // 1: draws beyond the range use the shader without shadows
tune::Tunable gCasterMin("castermin", 100); // smallest caster, percent of a radius of half a texel
tune::Tunable gCasterLod("casterlod", 100); // above 100: casters take coarser parts from a nearer distance on
// > 0: casterlod of slice 0 while the sun stands low. A far object then casts across the car at a flat angle, and its
// coarse form left parts of it lit with a stepped edge.
tune::Tunable gCasterLod0("casterlod0", 0);
// Bias of vehicles and riders as casters in slice 0, percent of the original's. The nine reads of the original program reach
// 1.5 texels far, and the texels here are twice as large: with 100 flat faces shadow themselves in stripes, with 200 (the same
// per texel) thin parts lose their shadow. One read and the soft copy need no more than 100.
tune::Tunable gCarBias("carbias", 160);
tune::Tunable gShadowCull("shadowcull", 0); // 1: casters whose shadow cannot fall into the view are left out
// 1, with shadowgrid: where no shadow can be seen, the slice is closed to casters before they are drawn, and casters that only reach there are left out
tune::Tunable gShadowMask("shadowmask", 0);
tune::Tunable gShadowEvery("shadowevery", 1); // slices 1 - 3: one of them is redrawn every nth frame

uint32_t SlicesInUse()
{
    return static_cast<uint32_t>(std::min(std::max(gShadowSliceUse.get(), 1), static_cast<int>(kShadowSliceCount)));
}

// What casts in slice 0, bits: 1 plants, 2 ground. In the original both (masks of 0x00A05280: the same for slices 0 and 1, and all
// kinds of slices 2 and 3 among them). Performance and Quality: plants only, `softwide` takes no ground.
tune::Tunable gLandNear("landnear", 3);

bool FarSliceInUse() { return gFarSlice.get() > 0 && SlicesInUse() == 1u; }

uint32_t LandMask(uint32_t mask, int kind)
{
    return ShadowSlicesWithLand(mask, (gLandNear.get() & kind) != 0, FarSliceInUse());
}

void WriteAddBias(Renderer* r, float addBias)
{
    // SHADOWMAP_VERTEX_BIAS, _ADDBIAS and the texture size: last vector of block 5.
    if (uint8_t* b = static_cast<uint8_t*>(r->AcquireStateBlock(5u)))
    {
        const float v[4] = {0.0f, addBias, static_cast<float>(kShadowSliceTexels), 0.0f};
        memcpy(b + 0x60u, v, sizeof(v));
    }
}
} // namespace

bool ShadowMaskOn() { return gShadowMask.get() > 0; }
uint32_t RetailShadowPlantMask(uint32_t mask) { return LandMask(mask, 1); }
uint32_t RetailShadowGroundMask(uint32_t mask) { return LandMask(mask, 2); }

uint32_t BeginRetailShadows(Renderer* r, RetailShadows* s, const Mat4& cameraWorld, const Mat4& projection,
                            const Vec3f& toLight, bool enabled)
{
    const bool on = r && s && enabled && IsTargetValid(kTargetShadowAtlas);
    gameshader::SetShadowMapEnabled(on);
    const bool farSlice = on && FarSliceInUse();
    SetShadowPlainDepth(on && gShadowPlain.get() ? kShadowSplits[farSlice ? 2u : SlicesInUse()] : INFINITY);
    SetFarSliceDepth(farSlice ? kShadowSplits[1] : INFINITY);
    if (!on)
    {
        if (s)
            *s = RetailShadows(); // the atlas is out of date when shadows come back
        return 0u;
    }
    const uint32_t count = SlicesInUse();
    const uint32_t mask = StepRetailShadows(s, cameraWorld, projection, toLight, farSlice ? 2u : count,
                                            static_cast<uint32_t>(std::max(farSlice ? gFarSlice.get() : gShadowEvery.get(), 1)));
    if (gShadowGrid.get() > 0 && count == 1u && !farSlice)
        SnapRetailShadowSlice(&s->slices[0], &s->grid, 0.001f * static_cast<float>(gShadowGrid.get()),
                              static_cast<uint32_t>(std::min(std::max(gShadowRows.get(), 256), 2 * static_cast<int>(kShadowSliceTexels))) & ~15u);
    else
        s->grid.valid = false;
    s->maskCorners = gShadowMask.get() > 0 && s->grid.valid ? RetailShadowMask(s->slices[0], cameraWorld, projection, s->lowest, s->mask) : 0u;
    float distances[4];
    RetailShadowSliceDistances(count, distances);
    gxm::SetShadowSliceDistances(distances);
    s->cameraWorld = cameraWorld;
    s->projection = projection;

    if (uint8_t* b = static_cast<uint8_t*>(r->AcquireStateBlock(5u)))
        memset(b + 0x10u, 0, 6u * 16u);
    if (uint8_t* b = static_cast<uint8_t*>(r->AcquireStateBlock(6u)))
    {
        float data[17][4] = {};
        for (uint32_t i = 0u; i < kShadowSliceCount; ++i)
        {
            float rows[3][4];
            const uint32_t used = std::min(i, count - 1u);
            RetailShadowViewToAtlas(s->slices[used], used, cameraWorld, rows);
            memcpy(data[i * 4u], rows, sizeof(rows));
            data[i * 4u + 3u][3] = 1.0f;
        }
        constexpr float kWidth = static_cast<float>(kShadowSliceTexels);
        constexpr float kHeight = kWidth * static_cast<float>(kShadowSliceCount);
        const float size[4] = {kWidth, 1.0f / kWidth, 1.0f / kHeight, kHeight};
        const float fadeBegin = 0.5f * (distances[2] + distances[3]), fade = 1.0f / (distances[3] - fadeBegin);
        const float texel = 0.1f * static_cast<float>(std::max(gSoftShadow.get(), 0));
        float vertex[5][4];
        memcpy(vertex, data, sizeof(float) * 12u);
        vertex[3][0] = fade;
        vertex[3][1] = -fadeBegin * fade;
        vertex[3][2] = texel * size[1];
        vertex[3][3] = texel * size[2];
        float floorPlane[8];
        // The camera may be far from the car (flights, the camp's menu): then 2.2 m under it, parallel to its axes, 5 m ahead
        const Vec3f eye = Row(cameraWorld, 3), up = Row(cameraWorld, 1), ahead = Row(cameraWorld, 2);
        const Vec3f away = {s->groundAt.x - eye.x, s->groundAt.y - eye.y, s->groundAt.z - eye.z};
        const bool atCar = s->groundNormal.y > 0.0f && Dot(away, away) < 15.0f * 15.0f;
        const Vec3f under = {eye.x - 2.2f * up.x + 5.0f * ahead.x, eye.y - 2.2f * up.y + 5.0f * ahead.y,
                             eye.z - 2.2f * up.z + 5.0f * ahead.z};
        RetailShadowFloor(s->slices[0], atCar ? s->groundAt : under, atCar ? s->groundNormal : up, floorPlane);
        RetailShadowSoftRow(vertex, floorPlane, vertex[4]);
        gxm::SetVertexShadow(vertex);
        postfx::SetSoftShadowFloor(floorPlane);
        float outline[kMaxShadowOutline][2];
        postfx::SetSoftShadowOutline(outline, gSoftView.get() > 0 ? RetailShadowOutline(s->slices[0], cameraWorld, projection, outline) : 0u);
        if (farSlice)
        {
            RetailShadowViewToAtlas(s->slices[1], 1u, cameraWorld, vertex); // its three rows; the fade over the last quarter
            vertex[3][0] = 4.0f / kShadowSplits[2];
            vertex[3][1] = -3.0f;
            gxm::SetVertexFarShadow(vertex);
        }
        memcpy(data[16], size, sizeof(size));
        memcpy(b + 0x10u, data, sizeof(data));
    }
    return mask;
}

WorldCullView ComputeRetailShadowSliceView(const RetailShadows& s, uint32_t index, const WorldCullView& mainView)
{
    Mat4 camera, projection;
    RetailShadowCamera(s.slices[index], &camera, &projection);
    // Side planes of the slice, but distances (LOD, draw distance) from the main camera.
    WorldCullView v = MakeWorldCullView(camera, projection, static_cast<float>(kShadowSliceTexels));
    v.eye = mainView.eye;
    v.forward = mainView.forward;
    v.viewDistance = mainView.viewDistance < kObjectViewDistance ? mainView.viewDistance : 0.0f;
    const bool lowSun = s.slices[index].toLight.y < kLowSunHeight;
    const int casterLod = index == 0u && lowSun && gCasterLod0.get() > 0 ? std::min(gCasterLod0.get(), gCasterLod.get())
                                                                         : gCasterLod.get();
    v.casterCoarseness = 0.01f * static_cast<float>(std::min(std::max(casterLod, 25), 1600));
    // From the distance of `lodscale`: `objlod` leaves the shadows as they are, but no caster is finer than what is seen.
    v.largeLodScale = mainView.largeLodScale / v.casterCoarseness;
    v.lodScale = fminf(v.largeLodScale, mainView.lodScale);
    v.fadeScale = mainView.fadeScale;
    v.lookRoom = mainView.lookRoom;
    v.lodHistory = casterLod == 100;
    if (gShadowCull.get())
    {
        // A slice that is redrawn seldom is looked at with a turned camera later: a tenth of its far end as margin.
        const float farDepth = kShadowSplits[index + 1u];
        SetShadowReceivers(&v, mainView, s.slices[index].toLight, index == 0u ? 0.0f : kShadowSplits[index], farDepth,
                           index == 0u ? 1.0f : 0.1f * farDepth);
        if (index == 0u)
            AddShadowMaskPlanes(s.slices[0], s.mask, s.maskCorners, &v);
    }
    const float texel = fminf(s.slices[index].width / static_cast<float>(kShadowSliceTexels),
                              s.slices[index].height / static_cast<float>(s.slices[index].rows));
    v.minRadius = 0.005f * texel * static_cast<float>(std::max(gCasterMin.get(), 1));
    v.minPlantRadius = gCasterMin.get() > 100 ? v.minRadius : 0.0f; // as in the original up to 100
    return v;
}

void ResumeRetailShadowSlice(Renderer* r, RetailShadows* s, uint32_t index)
{
    Mat4 camera, projection;
    RetailShadowCamera(s->slices[index], &camera, &projection);
    r->SetProjectionMatrix(projection);
    r->SetViewMatrix(camera);
    WriteAddBias(r, RetailShadowAddBias(index));
    ResumeShadowCasters(&s->targets[index], index);
    s->active = true;
}

WorldCullView BeginRetailShadowSlice(Renderer* r, RetailShadows* s, uint32_t index, const WorldCullView& mainView)
{
    Mat4 camera, projection;
    RetailShadowCamera(s->slices[index], &camera, &projection);
    r->SetProjectionMatrix(projection);
    r->SetViewMatrix(camera);
    WriteAddBias(r, RetailShadowAddBias(index));

    TargetDescriptor& t = s->targets[index];
    memset(&t, 0, sizeof(t));
    t.bind = -1;
    t.colorTarget = kTargetShadowAtlas;
    t.colorTarget1 = kNoTarget;
    t.depthTarget = kNoTarget;
    t.vpY = static_cast<uint16_t>(index * kShadowSliceTexels);
    t.vpW = static_cast<uint16_t>(kShadowSliceTexels);
    t.vpH = static_cast<uint16_t>(s->slices[index].rows);
    t.passOverride = 7; // pass kind of the shadow casters
    BeginShadowCasters(&t, index);
    if (index == 0u)
        MaskShadowCasters(s->mask, s->maskCorners);
    s->active = true;

    return ComputeRetailShadowSliceView(*s, index, mainView);
}

void UseThinCasterBias(Renderer* r, uint32_t index)
{
    WriteAddBias(r, kAddBias[index] * 0.01f * static_cast<float>(std::max(gCarBias.get(), 0)));
}

void EndRetailShadows(Renderer* r, RetailShadows* s)
{
    if (!r || !s || !s->active)
        return;
    s->active = false;
    EndShadowCasters();
    r->SetProjectionMatrix(s->projection);
    r->SetViewMatrix(s->cameraWorld);
    WriteAddBias(r, 0.0f);
}
#endif

} // namespace fuelgx
