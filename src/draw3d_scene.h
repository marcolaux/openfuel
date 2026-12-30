// The scene of the draw3d self-test (gxm_draw3d_selftest.cpp, samples/backend_draw3d) as plain data, shared with the
// host test (tests/uniform_layout_test.cpp) so both use the same numbers. Portable C++17: no Vita header.
//
// Matrices are Direct3D 9 row-vector matrices (row-major float[16], v' = v * M, left handed, z in [0, w], y up in clip
// space). The camera matrix given to SetViewMatrix is the camera's WORLD matrix (the original passes the camera's
// matrix and the back end inverts it, uniform_layout.h WriteView). The object matrix given to SetObjectMatrix is
// K * camera, where K places the mesh in camera space, so the expected screen position of a mesh point depends only on
// K and the projection: ScreenOf(point, K). That reference does not use uniform_layout; the host test then checks that
// the register path (WriteProjection / WriteView / WriteObject, read the way the game's vertex shaders read c25..c32)
// agrees with it.
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

namespace fuelgx
{
namespace d3dscene
{

constexpr int kScreenW = 960, kScreenH = 544;
constexpr float kFovY = 1.04719755f; // 60 degrees
constexpr float kNear = 1.0f, kFar = 40.0f;

struct M4
{
    float m[16];
};

inline M4 Identity()
{
    M4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}
inline M4 Mul(const M4& a, const M4& b) // a * b, row-vector convention: apply a first
{
    M4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
        {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.m[i * 4 + k] * b.m[k * 4 + j];
            r.m[i * 4 + j] = s;
        }
    return r;
}
inline M4 Translation(float x, float y, float z)
{
    M4 r = Identity();
    r.m[12] = x; r.m[13] = y; r.m[14] = z;
    return r;
}
inline M4 Scaling(float x, float y, float z)
{
    M4 r = Identity();
    r.m[0] = x; r.m[5] = y; r.m[10] = z;
    return r;
}
// D3DXMatrixRotationX / Y / Z.
inline M4 RotationX(float a)
{
    M4 r = Identity();
    r.m[5] = cosf(a); r.m[6] = sinf(a); r.m[9] = -sinf(a); r.m[10] = cosf(a);
    return r;
}
inline M4 RotationY(float a)
{
    M4 r = Identity();
    r.m[0] = cosf(a); r.m[2] = -sinf(a); r.m[8] = sinf(a); r.m[10] = cosf(a);
    return r;
}
inline M4 RotationZ(float a)
{
    M4 r = Identity();
    r.m[0] = cosf(a); r.m[1] = sinf(a); r.m[4] = -sinf(a); r.m[5] = cosf(a);
    return r;
}
// D3DXMatrixPerspectiveFovLH.
inline M4 PerspectiveFovLH(float fovY, float aspect, float zn, float zf)
{
    const float ys = 1.0f / tanf(fovY * 0.5f), xs = ys / aspect;
    M4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = xs;
    r.m[5] = ys;
    r.m[10] = zf / (zf - zn);
    r.m[11] = 1.0f;
    r.m[14] = -zn * zf / (zf - zn);
    return r;
}
inline void Transform(const M4& m, const float v[4], float out[4]) // v * m
{
    for (int j = 0; j < 4; ++j) out[j] = v[0] * m.m[j] + v[1] * m.m[4 + j] + v[2] * m.m[8 + j] + v[3] * m.m[12 + j];
}

inline M4 Projection() { return PerspectiveFovLH(kFovY, (float)kScreenW / (float)kScreenH, kNear, kFar); }
// Camera world matrix: rotation (yaw about Y, then pitch about X) and a position. Left handed, looks along its +z.
inline M4 CameraWorld() { return Mul(Mul(RotationY(0.35f), RotationX(-0.17f)), Translation(2.0f, 1.0f, -12.0f)); }

struct Screen
{
    bool inFront; // w > 0 and 0 <= z <= w (inside the D3D clip volume in z)
    float x, y;   // pixels, origin top left, y down
    float depth;  // z / w
};

// Screen position of a point given in the local space of a mesh placed by K (mesh -> camera space).
inline Screen ScreenOf(const float local[3], const M4& K)
{
    const M4 p = Projection();
    const float v[4] = {local[0], local[1], local[2], 1.0f};
    float cam[4], clip[4];
    Transform(K, v, cam);
    Transform(p, cam, clip);
    Screen s = {false, 0, 0, 0};
    if (clip[3] <= 0.0f) return s;
    const float zn = clip[2] / clip[3];
    s.inFront = zn >= 0.0f && zn <= 1.0f;
    s.x = (clip[0] / clip[3] * 0.5f + 0.5f) * kScreenW;
    s.y = (0.5f - clip[1] / clip[3] * 0.5f) * kScreenH;
    s.depth = zn;
    return s;
}

// Camera-space position of the point that lands on pixel (px, py) at view depth z.
inline void CamPos(float px, float py, float z, float out[3])
{
    const float ys = 1.0f / tanf(kFovY * 0.5f); // pixels per unit at depth z: ys * 272 / z, the same in x
    const float k = ys * (kScreenH * 0.5f);
    out[0] = (px - kScreenW * 0.5f) * z / k;
    out[1] = (kScreenH * 0.5f - py) * z / k;
    out[2] = z;
}

// ---- the scene ----------------------------------------------------------------------------------------------

enum Mesh : uint8_t { kQuadNz, kQuadPz, kQuadPx, kQuadNx, kTriCW, kTriCCW, kMeshCount };
// Expected colour class of a probe (tools/check_backend_draw3d.py).
enum Expect : uint8_t { kClear, kRed, kGreen, kBlue, kYellow, kMagenta, kCyan, kLitA, kLitC, kDark, kBlack };

struct MaterialDef
{
    float diffuse[3], emissive[3], opacity;
};
struct Item
{
    const char* label;
    Mesh mesh;
    M4 K;            // mesh -> camera space
    uint8_t material; // index into the material table
    uint16_t flags;  // packed render flags (formats.h flag::*)
    uint8_t stencil; // 0 off, 1 write ref 1 (ALWAYS / REPLACE), 2 test (EQUAL ref 1, KEEP), 3 two-sided write
    uint8_t fragment; // 0 vertex-lit colour, 1 fragment-side material uniform Mtl[0], 2 / 3 / 4: Omni[3] / [7] / [11]
    uint8_t lights;  // before this item: 0 keep, 1 SetLights with two lights, 2 SetLights with none
};
struct Probe
{
    const char* label;
    int16_t item;     // index into items, -1 = absolute pixel
    float at[3];      // local point of the item (item >= 0) or pixel x, y (item < 0)
    Expect expect;
};

// A depth-only clear of a pixel rectangle to the D3D depth value `depth` (0..1), done before item `beforeItem` is drawn.
struct DepthClear
{
    int beforeItem;
    float x0, y0, x1, y1;
    float depth;
};
constexpr int kMaxItems = 96, kMaxProbes = 160, kMaxMaterials = 64, kMaxDepthClears = 4;
struct Scene
{
    Item items[kMaxItems];
    int itemCount = 0;
    Probe probes[kMaxProbes];
    int probeCount = 0;
    MaterialDef materials[kMaxMaterials];
    int materialCount = 0;
    DepthClear depthClears[kMaxDepthClears];
    int depthClearCount = 0;
    // Directional light in camera space, pointing TOWARDS the light (the shader computes dot(dir, normal)).
    float lightDirCamera[3] = {0.5f, 0.0f, -0.8660254f};
    float lightColor[3] = {1, 1, 0};
    float ambient[3] = {0, 0, 0.3f};
};

inline int AddMaterial(Scene& s, float er, float eg, float eb, float opacity = 1.0f, float dr = 0, float dg = 0, float db = 0)
{
    MaterialDef& m = s.materials[s.materialCount];
    m.diffuse[0] = dr; m.diffuse[1] = dg; m.diffuse[2] = db;
    m.emissive[0] = er; m.emissive[1] = eg; m.emissive[2] = eb;
    m.opacity = opacity;
    return s.materialCount++;
}
// Places a unit mesh (local extent -0.5..0.5) so that its centre lands on pixel (px, py) at view depth z and covers
// `sizePx` pixels there; extra: applied to the mesh first (rotation etc.).
inline M4 Place(float px, float py, float z, float sizePx, const M4& extra = Identity())
{
    float c[3];
    CamPos(px, py, z, c);
    const float ys = 1.0f / tanf(kFovY * 0.5f);
    const float unit = sizePx * z / (ys * (kScreenH * 0.5f)); // camera-space size of sizePx pixels at depth z
    return Mul(Mul(extra, Scaling(unit, unit, unit)), Translation(c[0], c[1], c[2]));
}
inline int AddItem(Scene& s, const char* label, Mesh mesh, const M4& K, int material, uint16_t flags = 0x008F,
                   uint8_t stencil = 0, uint8_t fragment = 0, uint8_t lights = 0)
{
    Item& it = s.items[s.itemCount];
    it.label = label; it.mesh = mesh; it.K = K; it.material = (uint8_t)material; it.flags = flags;
    it.stencil = stencil; it.fragment = fragment; it.lights = lights;
    return s.itemCount++;
}
inline void AddProbe(Scene& s, const char* label, int item, float x, float y, float z, Expect e)
{
    Probe& p = s.probes[s.probeCount++];
    p.label = label; p.item = (int16_t)item; p.at[0] = x; p.at[1] = y; p.at[2] = z; p.expect = e;
}
inline void AddPixelProbe(Scene& s, const char* label, float px, float py, Expect e) { AddProbe(s, label, -1, px, py, 0, e); }

// View depth z at which the D3D projection gives the depth value d (z / w of the projection, 0..1).
inline float ZForDepth(float d)
{
    const float a = kFar / (kFar - kNear);
    return a / (a - d);
}

// Flag values used (formats.h flag::*): default 0x8F = depth test + write, colour RGBA, cull CCW, alpha test ON ref 0.
constexpr uint16_t kFlagsDefault = 0x008F;
constexpr uint16_t kFlagsCullCW = 0x010F;        // (default without 0x80) | 0x100
constexpr uint16_t kFlagsCullNone = 0x000F;
constexpr uint16_t kFlagsNoDepthWrite = 0x008D;
constexpr uint16_t kFlagsGreaterEqual = 0x208F;
constexpr uint16_t kFlagsNoDepthTest = 0x008E;
constexpr uint16_t kFlagsAlphaRef80 = 0x00CF;
constexpr uint16_t kFlagsAlphaOff = 0x00AF;
constexpr uint16_t kFlagsStencil = 0x088F;

inline void BuildScene(Scene& s)
{
    s.itemCount = s.probeCount = s.materialCount = s.depthClearCount = 0;
    const int mRed = AddMaterial(s, 1, 0, 0), mGreen = AddMaterial(s, 0, 1, 0), mBlue = AddMaterial(s, 0, 0, 1),
              mYellow = AddMaterial(s, 1, 1, 0), mMagenta = AddMaterial(s, 1, 0, 1),
              mLit = AddMaterial(s, 0, 0, 0, 1.0f, 1, 1, 1), mOmni = AddMaterial(s, 0, 0, 0, 1.0f, 1, 1, 0);
    const float kRow1 = 107, kRow2 = 272, kRow3 = 437;
    const float kPi = 3.14159265f;

    // ---- row 1 --------------------------------------------------------------------------------------------
    {   // y orientation: a magenta quad in the upper left corner; the mirrored place (lower left) must stay clear
        const int a = AddItem(s, "orient magenta quad", kQuadNz, Place(100, kRow1, 10, 90), mMagenta);
        AddProbe(s, "orient: quad centre", a, 0, 0, 0, kMagenta);
        AddPixelProbe(s, "orient: mirrored in y stays clear", 100, 544 - kRow1, kClear);
    }
    {   // x handedness: clockwise right triangle, right angle at the lower left of its box
        const int a = AddItem(s, "right triangle (CW), default cull", kTriCW, Place(240, kRow1, 10, 110), mGreen);
        AddProbe(s, "triangle: inside near the right angle", a, -0.35f, -0.35f, 0, kGreen);
        AddProbe(s, "triangle: inside along the left leg", a, -0.4f, 0.0f, 0, kGreen);
        AddProbe(s, "triangle: x mirrored place is outside", a, 0.4f, -0.1f, 0, kClear);
        AddProbe(s, "triangle: y mirrored place is outside", a, -0.1f, 0.4f, 0, kClear);
    }
    {   // cull modes: CW-wound red on the left, CCW-wound blue on the right, 3 modes
        const uint16_t modes[3] = {kFlagsDefault, kFlagsCullCW, kFlagsCullNone};
        const char* names[3] = {"cull CCW (default)", "cull CW", "cull none"};
        const float cx[3] = {400, 560, 720};
        for (int i = 0; i < 3; ++i)
        {
            const int r = AddItem(s, names[i], kTriCW, Place(cx[i] - 35, kRow1, 10, 60), mRed, modes[i]);
            const int b = AddItem(s, names[i], kTriCCW, Place(cx[i] + 35, kRow1, 10, 60), mBlue, modes[i]);
            AddProbe(s, i == 0 ? "cull CCW: CW-wound drawn" : i == 1 ? "cull CW: CW-wound culled" : "cull none: CW-wound drawn",
                     r, -0.3f, -0.3f, 0, i == 1 ? kClear : kRed);
            AddProbe(s, i == 0 ? "cull CCW: CCW-wound culled" : i == 1 ? "cull CW: CCW-wound drawn" : "cull none: CCW-wound drawn",
                     b, -0.3f, -0.3f, 0, i == 0 ? kClear : kBlue);
        }
    }
    {   // matrix transposition: a thin bar, rotated about Z and Y and moved, not symmetric
        const M4 extra = Mul(Mul(Scaling(3.0f, 0.5f, 1.0f), RotationZ(35.0f * kPi / 180.0f)), RotationY(25.0f * kPi / 180.0f));
        const int a = AddItem(s, "rotated bar", kQuadNz, Place(880, kRow1, 12, 50, extra), mYellow);
        AddProbe(s, "bar: centre", a, 0, 0, 0, kYellow);
        AddProbe(s, "bar: one end", a, 0.4f, 0, 0, kYellow);
        AddProbe(s, "bar: other end", a, -0.4f, 0, 0, kYellow);
        // The same bar rotated the other way would cover these places (the ends of the mirrored axis).
        const M4 wrong = Place(880, kRow1, 12, 50,
                               Mul(Mul(Scaling(3.0f, 0.5f, 1.0f), RotationZ(-35.0f * kPi / 180.0f)), RotationY(25.0f * kPi / 180.0f)));
        const float e[3] = {0.4f, 0, 0};
        const Screen w = ScreenOf(e, wrong);
        AddPixelProbe(s, "bar: end of the counter-rotated bar is clear", w.x, w.y, kClear);
    }

    // ---- row 2: depth tests, light ----------------------------------------------------------------------
    {
        const float cx[5] = {80, 240, 400, 560, 720};
        const char* names[5] = {"depth: near first", "depth: far first", "depth: near first, no depth write",
                                "depth: far with GREATER_EQUAL", "depth: far without depth test"};
        const uint16_t farFlags[5] = {kFlagsDefault, kFlagsDefault, kFlagsDefault, kFlagsGreaterEqual, kFlagsNoDepthTest};
        const uint16_t nearFlags[5] = {kFlagsDefault, kFlagsDefault, kFlagsNoDepthWrite, kFlagsDefault, kFlagsDefault};
        const Expect overlap[5] = {kGreen, kGreen, kRed, kRed, kRed};
        for (int i = 0; i < 5; ++i)
        {
            const M4 kn = Place(cx[i] - 25, kRow2, 8, 80), kf = Place(cx[i] + 25, kRow2, 12, 80);
            if (i == 1)
            {
                AddItem(s, names[i], kQuadNz, kf, mRed, farFlags[i]);
                AddItem(s, names[i], kQuadNz, kn, mGreen, nearFlags[i]);
            }
            else
            {
                AddItem(s, names[i], kQuadNz, kn, mGreen, nearFlags[i]);
                AddItem(s, names[i], kQuadNz, kf, mRed, farFlags[i]);
            }
            AddPixelProbe(s, "depth: near quad only", cx[i] - 40, kRow2, kGreen);
            // GREATER_EQUAL against the cleared depth 1.0 rejects the far quad wherever nothing nearer was drawn.
            AddPixelProbe(s, "depth: far quad only", cx[i] + 40, kRow2, i == 3 ? kClear : kRed);
            AddPixelProbe(s, names[i], cx[i], kRow2, overlap[i]);
        }
    }
    {   // light direction sign: three quads with different normals, one white diffuse material
        const int a = AddItem(s, "lit: normal towards the camera", kQuadNz, Place(835, kRow2, 10, 36), mLit);
        const int b = AddItem(s, "lit: normal to the left", kQuadNx, Place(880, kRow2, 10, 36), mLit);
        const int c = AddItem(s, "lit: normal to the right", kQuadPx, Place(925, kRow2, 10, 36), mLit);
        AddProbe(s, "light: normal -z, dot 0.87 (bright)", a, 0, 0, 0, kLitA);
        AddProbe(s, "light: normal -x, dot -0.5 (ambient only)", b, 0, 0, 0, kDark);
        AddProbe(s, "light: normal +x, dot 0.5 (medium)", c, 0, 0, 0, kLitC);
    }

    // ---- clip volume in z: two rows of small quads at growing view depth, one without and one with depth test ----
    {
        const float zs[10] = {0.1f, 0.5f, 0.8f, 1.05f, 1.5f, 20.0f, 39.0f, 41.0f, 60.0f, 400.0f};
        const char* names[2][10] = {{"zclip off: z 0.1", "zclip off: z 0.5", "zclip off: z 0.8", "zclip off: z 1.05",
                                     "zclip off: z 1.5", "zclip off: z 20", "zclip off: z 39", "zclip off: z 41",
                                     "zclip off: z 60", "zclip off: z 400"},
                                    {"zclip on: z 0.1", "zclip on: z 0.5", "zclip on: z 0.8", "zclip on: z 1.05",
                                     "zclip on: z 1.5", "zclip on: z 20", "zclip on: z 39", "zclip on: z 41",
                                     "zclip on: z 60", "zclip on: z 400"}};
        for (int row = 0; row < 2; ++row)
            for (int i = 0; i < 10; ++i)
            {
                const float px = 40.0f + 48.0f * i, py = row == 0 ? 197.0f : 352.0f;
                const bool inside = zs[i] >= kNear && zs[i] <= kFar;
                AddItem(s, names[row][i], kQuadNz, Place(px, py, zs[i], 24), row == 0 ? mBlue : mYellow,
                        row == 0 ? kFlagsNoDepthTest : kFlagsDefault);
                AddPixelProbe(s, names[row][i], px, py, inside ? (row == 0 ? kBlue : kYellow) : kClear);
            }
    }
    {   // depth order at small depth values (z / w below 0.5 even after z' = 2z - w): near first, far second
        const int a = AddItem(s, "low depth near", kQuadNz, Place(620, 352, 1.2f, 50), mGreen);
        const int b = AddItem(s, "low depth far", kQuadNz, Place(650, 352, 1.5f, 50), mRed);
        (void)a; (void)b;
        AddPixelProbe(s, "low depth: near quad only", 605, 352, kGreen);
        AddPixelProbe(s, "low depth: far quad only", 665, 352, kRed);
        AddPixelProbe(s, "low depth: overlap is the nearer quad", 635, 352, kGreen);
    }

    {   // Clear(depth) convention: the region is cleared to D3D depth 0.9; a quad at depth 0.92 is behind it, 0.88 in front
        DepthClear& c = s.depthClears[s.depthClearCount++];
        c.beforeItem = s.itemCount;
        c.x0 = 520; c.y0 = 180; c.x1 = 700; c.y1 = 225; c.depth = 0.9f;
        AddItem(s, "behind the cleared depth", kQuadNz, Place(570, 202, ZForDepth(0.92f), 30), mRed);
        AddItem(s, "in front of the cleared depth", kQuadNz, Place(650, 202, ZForDepth(0.88f), 30), mGreen);
        AddPixelProbe(s, "depth clear 0.9: quad at depth 0.92 is rejected", 570, 202, kClear);
        AddPixelProbe(s, "depth clear 0.9: quad at depth 0.88 is drawn", 650, 202, kGreen);
    }

    {   // pixel centres: edges at x.25 / y.25. With pixel centres at k + 0.5 (GL, D3D10) the left / top pixel k is covered
        // and the right / bottom pixel is not; with D3D9's centres at integers it is the other way round.
        const int a = AddItem(s, "pixel edges", kQuadNz, Place(880.25f, 210.25f, 10, 40), mRed);
        (void)a;
        AddPixelProbe(s, "exact: left edge 860.25, pixel 860 covered", 860, 210, kRed);
        AddPixelProbe(s, "exact: left edge 860.25, pixel 859 empty", 859, 210, kClear);
        AddPixelProbe(s, "exact: right edge 900.25, pixel 899 covered", 899, 210, kRed);
        AddPixelProbe(s, "exact: right edge 900.25, pixel 900 empty", 900, 210, kClear);
        AddPixelProbe(s, "exact: top edge 190.25, pixel row 190 covered", 880, 190, kRed);
        AddPixelProbe(s, "exact: top edge 190.25, pixel row 189 empty", 880, 189, kClear);
        AddPixelProbe(s, "exact: bottom edge 230.25, pixel row 229 covered", 880, 229, kRed);
        AddPixelProbe(s, "exact: bottom edge 230.25, pixel row 230 empty", 880, 230, kClear);
    }
    {   // omni lights through SetLights: Omni[3] / [7] / [11] = light colour * material diffuse of light 0 / 1 / 2
        const int a = AddItem(s, "omni light 0", kQuadNz, Place(700, 352, 10, 30), mOmni, kFlagsDefault, 0, 2, 1);
        const int b = AddItem(s, "omni light 1", kQuadNz, Place(740, 352, 10, 30), mOmni, kFlagsDefault, 0, 3);
        const int c = AddItem(s, "omni light 2 (not set)", kQuadNz, Place(780, 352, 10, 30), mOmni, kFlagsDefault, 0, 4);
        const int d = AddItem(s, "omni light 0 after an empty SetLights", kQuadNz, Place(820, 352, 10, 30), mOmni, kFlagsDefault, 0, 2, 2);
        AddProbe(s, "omni: light 0 colour (0,1,1) * diffuse (1,1,0)", a, 0, 0, 0, kGreen);
        AddProbe(s, "omni: light 1 colour (1,0,1) * diffuse (1,1,0)", b, 0, 0, 0, kRed);
        AddProbe(s, "omni: third light was not set", c, 0, 0, 0, kBlack);
        AddProbe(s, "omni: SetLights with no lights clears them", d, 0, 0, 0, kBlack);
    }
    {   // two-sided stencil: D3D clockwise faces write 1, counter-clockwise faces keep; the cover quad draws where it is 1
        const int a = AddItem(s, "two-sided: CW face", kTriCW, Place(860, 352, 10, 30), mGreen, kFlagsCullNone | 0x0800, 3);
        const int b = AddItem(s, "two-sided: CCW face", kTriCCW, Place(895, 352, 10, 30), mBlue, kFlagsCullNone | 0x0800, 3);
        const int c = AddItem(s, "two-sided: cover", kQuadNz, Place(877, 352, 9.9f, 80), mYellow, kFlagsStencil, 2);
        (void)c;
        AddProbe(s, "two-sided stencil: CW face got ref 1 (cover passes)", a, -0.3f, -0.3f, 0, kYellow);
        AddProbe(s, "two-sided stencil: CCW face kept 0 (cover rejected)", b, -0.3f, -0.3f, 0, kBlue);
    }

    // ---- row 3: near / far, alpha test, stencil, fragment-side uniforms ----------------------------------
    {
        const int a = AddItem(s, "near plane + 0.2", kQuadNz, Place(35, kRow3, 1.2f, 60), mGreen);
        const int b = AddItem(s, "far plane - 1", kQuadNz, Place(150, kRow3, 39, 40), mYellow);
        const int c = AddItem(s, "in front of the near plane (z 0.8)", kQuadNz, Place(205, kRow3, 0.8f, 60), mRed);
        const int d = AddItem(s, "behind the far plane (z 45)", kQuadNz, Place(262, kRow3, 45, 40), mRed);
        AddProbe(s, "z range: quad just behind the near plane is drawn", a, 0, 0, 0, kGreen);
        AddProbe(s, "z range: quad just before the far plane is drawn", b, 0, 0, 0, kYellow);
        AddPixelProbe(s, "z range: quad in front of the near plane is clipped", 205, kRow3, kClear);
        AddPixelProbe(s, "z range: quad behind the far plane is clipped", 262, kRow3, kClear);
        (void)c; (void)d;
    }
    {
        struct A { const char* name; float opacity; uint16_t flags; Expect e; };
        const A alpha[5] = {{"alpha 0.25, ref 0x80: discarded", 0.25f, kFlagsAlphaRef80, kClear},
                            {"alpha 0.75, ref 0x80: drawn", 0.75f, kFlagsAlphaRef80, kCyan},
                            {"alpha 0, ref 0: discarded", 0.0f, kFlagsDefault, kClear},
                            {"alpha 1/255, ref 0: drawn", 1.0f / 255.0f, kFlagsDefault, kCyan},
                            {"alpha 0.25, test off: drawn", 0.25f, kFlagsAlphaOff, kCyan}};
        for (int i = 0; i < 5; ++i)
        {
            const int m = AddMaterial(s, 0, 1, 1, alpha[i].opacity);
            const int it = AddItem(s, alpha[i].name, kQuadNz, Place(345 + 60.0f * i, kRow3, 10, 45), m, alpha[i].flags);
            AddProbe(s, alpha[i].name, it, 0, 0, 0, alpha[i].e);
        }
    }
    {   // stencil: blue quad writes 1, yellow quad only where the stencil is 1
        const int a = AddItem(s, "stencil write", kQuadNz, Place(700, kRow3, 10, 90), mBlue, kFlagsStencil, 1);
        const int b = AddItem(s, "stencil test EQUAL", kQuadNz, Place(740, kRow3, 9.9f, 90), mYellow, kFlagsStencil, 2);
        AddProbe(s, "stencil: first quad only", a, -0.4f, 0, 0, kBlue);
        AddPixelProbe(s, "stencil: overlap passes the test", 720, kRow3, kYellow);
        AddProbe(s, "stencil: second quad outside the first is rejected", b, 0.4f, 0, 0, kClear);
    }
    {   // fragment-side material uniform: the colour comes from the diffuse of the fragment block, not from the vertex
        const int m = AddMaterial(s, 0, 1, 0, 1.0f, 1, 0, 1); // emissive green (vertex path), diffuse magenta (fragment path)
        const int a = AddItem(s, "fragment material uniform", kQuadNz, Place(880, kRow3, 10, 90), m, kFlagsDefault, 0, 1);
        AddProbe(s, "fragment uniform Mtl[0] = diffuse", a, 0, 0, 0, kMagenta);
    }
}

// Light direction and the light's world-space form: the shader dots it with world-space normals, so the camera
// space direction is rotated by the camera's rotation (row-vector: v_world = v_cam * R).
inline void LightDirWorld(const Scene& s, float out[3])
{
    const M4 cam = CameraWorld();
    const float v[4] = {s.lightDirCamera[0], s.lightDirCamera[1], s.lightDirCamera[2], 0.0f};
    float w[4];
    Transform(cam, v, w);
    out[0] = w[0]; out[1] = w[1]; out[2] = w[2];
}

} // namespace d3dscene
} // namespace fuelgx
