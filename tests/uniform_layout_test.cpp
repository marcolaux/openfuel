// Host test of src/uniform_layout.* (no framework, no GXM). Build and run: tools/run_host_tests.sh
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "draw3d_scene.h"
#include "uniform_layout.h"

using namespace fuelgx;
using namespace fuelgx::uniform;

static int g_checks = 0, g_fails = 0;
#define CHECK(cond)                                                          \
    do                                                                       \
    {                                                                        \
        ++g_checks;                                                          \
        if (!(cond))                                                         \
        {                                                                    \
            ++g_fails;                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                    \
    } while (0)
#define CHECK_NEAR(a, b)                                                     \
    do                                                                       \
    {                                                                        \
        ++g_checks;                                                          \
        const double va = (a), vb = (b);                                     \
        if (fabs(va - vb) > 1e-5)                                            \
        {                                                                    \
            ++g_fails;                                                       \
            printf("FAIL %s:%d: %s = %g, expected %g\n", __FILE__, __LINE__, #a, va, vb); \
        }                                                                    \
    } while (0)

static float RegDot(const float* reg, const float v[4]) { return reg[0] * v[0] + reg[1] * v[1] + reg[2] * v[2] + reg[3] * v[3]; }

static void TestRegisterDirty()
{
    RegisterFile rf;
    int f, c;
    CHECK(!rf.DirtySpan(&f, &c));
    const float two[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    CHECK(rf.Write(10, 2, two) == 2);
    CHECK(rf.IsDirty(10) && rf.IsDirty(11) && !rf.IsDirty(9) && !rf.IsDirty(12));
    CHECK(rf.DirtySpan(&f, &c) && f == 10 && c == 2);
    rf.ClearDirty();
    CHECK(rf.Write(10, 2, two) == 0);   // same data: nothing dirty
    CHECK(!rf.AnyDirty(0, 256));
    float again[8];
    memcpy(again, two, sizeof(again));
    again[4 + 2] = 70;                  // only register 11 changes
    CHECK(rf.Write(10, 2, again) == 1);
    CHECK(!rf.IsDirty(10) && rf.IsDirty(11));
    CHECK_NEAR(rf.Reg(11)[2], 70);
    // far apart writes: span covers both
    rf.Write(200, 1, two);
    CHECK(rf.DirtySpan(&f, &c) && f == 11 && c == 190);
    // clipping at the end of the file
    CHECK(rf.Write(255, 4, two) == 1);
    CHECK(rf.Write(256, 1, two) == 0 && rf.Write(-1, 1, two) == 0);
}

static void TestBlocks()
{
    static_assert(BlockOffset(0) == 0, "first block at 0");
    static_assert(BlockBytes(19) == 0x10 + 126 * 16, "skinning block");
    static_assert(BlockBytes(1) == 0x10 + 1 * 16, "minimum 1 vec4");
    static_assert(BlockBytes(6) == 0x10 + 17 * 16, "shadow matrices block");
    static_assert(BlockBytes(11) == 0x10 + 8 * 16, "deferred omni block");
    static_assert(BlockBytes(12) == 0x10 + 5 * 16, "object matrix block");
    static_assert(BlockBytes(13) == 0x10 + 7 * 16, "material block");
    static_assert(BlockBytes(14) == 0x10 + 7 * 16, "light block");
    static_assert(BlockBytes(15) == 0x10 + 2 * 16, "fog block");
    static_assert(BlockBytes(32) == 0x10 + 6 * 16, "thread viewport block");
    static_assert(kAllBlocksBytes < 7000, "compact state block storage");
    StateBlockSet sb;
    RegisterFile rf;
    CHECK(sb.Acquire(36) == nullptr);
    uint8_t* b3 = sb.Acquire(3);
    CHECK(b3 && ((uintptr_t)b3 % 16) == 0 && sb.IsValid(3) && (sb.DirtyMask() & (1ull << 3)));
    float m[16];
    for (int i = 0; i < 16; ++i) m[i] = (float)i;
    memcpy(b3 + 0x10, m, sizeof(m));
    CHECK(sb.Flush(rf) == 1);
    CHECK(sb.DirtyMask() == 0);
    CHECK_NEAR(rf.Reg(25)[0], 0);
    CHECK_NEAR(rf.Reg(28)[3], 15);                     // slot 3: c25..c28
    CHECK(rf.IsDirty(25) && rf.IsDirty(28) && !rf.IsDirty(29));
    CHECK(sb.Flush(rf) == 0);                          // nothing dirty any more
    // re-acquire without changes: slot dirty again, registers not
    rf.ClearDirty();
    sb.Acquire(3);
    CHECK(sb.Flush(rf) == 1 && !rf.AnyDirty(0, 256));
    // overlap: slots 10 (122..129) and 21 (122..123) overlap, 3 and 2 do not
    sb.Acquire(10);
    sb.Acquire(21);
    sb.Acquire(2);
    CHECK(sb.ReleaseOverlapping(21) == 1 && !sb.IsValid(10) && sb.IsValid(21) && sb.IsValid(2) && sb.IsValid(3));
    CHECK(sb.Block(10) == nullptr && sb.Data(10) == nullptr);
    // slots without registers release nothing
    sb.Acquire(11);
    CHECK(sb.ReleaseOverlapping(11) == 0 && sb.IsValid(11));
    // skinning slot 19 (125..250) overlaps 16 (125..133), 20, 10 (122..129)
    sb.Acquire(16);
    sb.Acquire(10);
    CHECK(sb.ReleaseOverlapping(19) == 2 && !sb.IsValid(16) && !sb.IsValid(10));
    // A billboard (18, c125..127) after a skinned mesh (19, c125..250): the palette wins until it is released. The mist
    // cards of the first camp were lost this way.
    {
        const auto fill = [](uint8_t* block, int regs, float v) {
            for (int i = 0; i < regs * 4; ++i)
                memcpy(block + 0x10 + 4 * i, &v, 4);
        };
        const uint64_t kBoth = (1ull << 18) | (1ull << 19);
        StateBlockSet s;
        RegisterFile r;
        fill(s.Acquire(19), 126, 7.0f);
        fill(s.Acquire(18), 3, 3.0f);
        s.Flush(r);
        CHECK_NEAR(r.Reg(125)[0], 7.0f);
        CHECK(!SlotReachesShader(18, kBoth) && SlotReachesShader(19, kBoth));
        CHECK(s.ReleaseOverlapping(18) == 1 && !s.IsValid(19));
        fill(s.Acquire(18), 3, 3.0f);
        s.Flush(r);
        CHECK_NEAR(r.Reg(125)[0], 3.0f);
        CHECK_NEAR(r.Reg(127)[3], 3.0f);
        CHECK(SlotReachesShader(18, 1ull << 18) && !SlotReachesShader(18, 0u) && !SlotReachesShader(17, kBoth | (1ull << 17)));
        CHECK(SlotReachesShader(9, kBoth | (1ull << 9)));
    }
    // defaults: slot 7 vec4 1 and slot 14 vec4 0
    StateBlockSet d;
    d.InitDefaults(0.1f, 0.2f);
    RegisterFile r2;
    d.Flush(r2);
    CHECK_NEAR(r2.Reg(108)[1], 0.1f);
    CHECK_NEAR(r2.Reg(108)[3], 0.75f);
    CHECK_NEAR(r2.Reg(109)[3], 2.0f);
    CHECK_NEAR(r2.Reg(63)[0], 1.0f);                   // slot 14 vec4 0
    CHECK_NEAR(r2.Reg(56)[0], 1.0f);                   // slot 13 vec4 0 = (1,0,0)
    CHECK_NEAR(r2.Reg(57)[1], 1.0f);
}

static void TestInverseTranspose()
{
    float m[16];
    for (int i = 0; i < 16; ++i) m[i] = (float)(i + 1);
    float t[16];
    Transpose4(m, t);
    CHECK_NEAR(t[1], 5);   // row 0 col 1 = old row 1 col 0
    CHECK_NEAR(t[4], 2);
    CHECK_NEAR(t[15], 16);
    Transpose4(m, m);      // in place
    CHECK_NEAR(m[1], 5);
    // a general invertible matrix times its inverse is the identity
    const float a[16] = {2, 0, 1, 0, 0, 3, 0, 1, 1, 0, 4, 0, 5, 6, 7, 1};
    float inv[16];
    CHECK(Inverse4(a, inv));
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
        {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a[r * 4 + k] * inv[k * 4 + c];
            CHECK_NEAR(s, r == c ? 1.0 : 0.0);
        }
    const float sing[16] = {1, 2, 3, 4, 2, 4, 6, 8, 0, 0, 1, 0, 0, 0, 0, 1};
    CHECK(!Inverse4(sing, inv) && inv[0] == 1 && inv[1] == 0 && inv[5] == 1);
}

// Worked example: D3D left-handed perspective with near 1, far 3, x scale 2, y scale 3.
static void TestProjection()
{
    float p[16] = {};
    p[0] = 2;
    p[5] = 3;
    p[10] = 3.0f / (3.0f - 1.0f);       // f / (f - n) = 1.5
    p[11] = 1;
    p[14] = -1.0f * 3.0f / (3.0f - 1.0f); // -n f / (f - n) = -1.5
    StateBlockSet sb;
    RegisterFile rf;
    WriteProjection(sb.Acquire(3), p);
    sb.Flush(rf);
    // c25..c28 are the columns of the D3D matrix
    CHECK_NEAR(rf.Reg(25)[0], 2);
    CHECK_NEAR(rf.Reg(26)[1], 3);
    CHECK_NEAR(rf.Reg(27)[2], 1.5);
    CHECK_NEAR(rf.Reg(27)[3], -1.5);
    CHECK_NEAR(rf.Reg(28)[2], 1);
    CHECK_NEAR(rf.Reg(28)[3], 0);
    // vertex (1, 1, 2, 1): clip = (2, 3, 1.5, 2); ndc = (1, 1.5, 0.75)
    const float v[4] = {1, 1, 2, 1};
    CHECK_NEAR(RegDot(rf.Reg(25), v), 2);
    CHECK_NEAR(RegDot(rf.Reg(26), v), 3);
    CHECK_NEAR(RegDot(rf.Reg(27), v), 1.5);
    CHECK_NEAR(RegDot(rf.Reg(28), v), 2);
    // near plane vertex z = 1: clip z = 0 (D3D lower bound); far plane z = 3: z = w
    const float vn[4] = {0, 0, 1, 1}, vf[4] = {0, 0, 3, 1};
    CHECK_NEAR(RegDot(rf.Reg(27), vn), 0);
    CHECK_NEAR(RegDot(rf.Reg(27), vf), RegDot(rf.Reg(28), vf));

    // clip fix-up on a copy of c25..c28
    float regs[16];
    memcpy(regs, rf.Reg(25), sizeof(regs));
    ClipFixup none;
    none.z = ZClip::ZeroToW;
    ApplyClipFixup(regs, none);
    CHECK(memcmp(regs, rf.Reg(25), sizeof(regs)) == 0);
    ClipFixup gl;
    gl.z = ZClip::MinusWToW;
    ApplyClipFixup(regs, gl);                      // z' = 2z - w
    CHECK_NEAR(RegDot(regs + 8, v), 2 * 1.5 - 2);  // 1.0: ndc 0.5 = 2 * 0.75 - 1
    CHECK_NEAR(RegDot(regs + 8, vn), -1);          // near plane lands on -w
    CHECK_NEAR(RegDot(regs + 8, vf), 3.0);         // far plane on +w (w = 3)
    CHECK_NEAR(RegDot(regs + 12, v), 2);           // w untouched
    memcpy(regs, rf.Reg(25), sizeof(regs));
    ClipFixup fy;
    fy.flipY = true;
    fy.z = ZClip::ZeroToW;
    ApplyClipFixup(regs, fy);
    CHECK_NEAR(RegDot(regs + 4, v), -3);           // y negated
    CHECK_NEAR(RegDot(regs + 8, v), 1.5);          // z untouched
}

static void TestViewObject()
{
    // view: rotation 90 degrees about z (D3D row-vector convention) and translation (5, 6, 7)
    const float v[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 5, 6, 7, 1};
    StateBlockSet sb;
    uint8_t* b2 = sb.Acquire(2);
    WriteView(b2, v);
    const float* d = reinterpret_cast<const float*>(b2 + 0x10);
    // transpose(inverse(R)) = R for a rotation: stored as the original rows
    const float expect[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int i = 0; i < 16; ++i) CHECK_NEAR(d[i], expect[i]);
    const float* vec = reinterpret_cast<const float*>(b2 + 0x50);
    CHECK_NEAR(vec[0], 5);
    CHECK_NEAR(vec[1], 6);
    CHECK_NEAR(vec[2], 7);
    CHECK_NEAR(vec[3], 0);

    // scaled view: rotation part diag(2,2,2): transpose(inverse) = diag(0.5)
    const float s[16] = {2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 1, 1, 1, 1};
    WriteView(b2, s);
    CHECK_NEAR(d[0], 0.5);
    CHECK_NEAR(d[5], 0.5);
    CHECK_NEAR(d[12], 0);

    // object: translation (10, 20, 30) in the last row; camera origin (1, 2, 3)
    const float o[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 10, 20, 30, 1};
    uint8_t* b12 = sb.Acquire(12);
    // camera: put (1,2,3) at view block +0x50
    float cam[4] = {1, 2, 3, 0};
    memcpy(b2 + 0x50, cam, sizeof(cam));
    WriteObject(b12, o, b2);
    const float* od = reinterpret_cast<const float*>(b12 + 0x10);
    CHECK_NEAR(od[3], 9);     // x translation sits in w of vec4 0 after the transpose
    CHECK_NEAR(od[7], 18);
    CHECK_NEAR(od[11], 27);
    CHECK_NEAR(od[15], 1);
    CHECK_NEAR(od[0], 1);
    WriteObject(b12, o, nullptr);
    CHECK_NEAR(od[3], 10);
}

// The scene of the draw3d self-test (src/draw3d_scene.h): D3D convention matrices go through the writers, the registers are
// read the way the test vertex program (and the game's PC-path GetMatrix) reads them, and the result has to be the
// screen position the scene header predicts from the D3D matrices alone.
static void TestDraw3dScene()
{
    namespace sc = fuelgx::d3dscene;
    sc::Scene scene;
    sc::BuildScene(scene);
    CHECK(scene.itemCount > 40 && scene.probeCount > 60);
    const sc::M4 cam = sc::CameraWorld(), proj = sc::Projection();
    StateBlockSet sb;
    RegisterFile rf;
    WriteProjection(sb.Acquire(3), proj.m);
    WriteView(sb.Acquire(2), cam.m); // the camera's world matrix, as the original is called
    const uint8_t* view = sb.Block(2);
    ClipFixup fix; // library default: z' = 2z - w
    int checked = 0;
    for (int i = 0; i < scene.itemCount; ++i)
    {
        const sc::Item& it = scene.items[i];
        const sc::M4 obj = sc::Mul(it.K, cam);
        WriteObject(sb.Acquire(12), obj.m, view);
        sb.Flush(rf);
        float c2528[16];
        memcpy(c2528, rf.Reg(25), sizeof(c2528));
        ApplyClipFixup(c2528, fix);
        // The corners of the unit mesh box and the centre.
        const float pts[5][3] = {{0, 0, 0}, {-0.5f, -0.5f, 0}, {0.5f, -0.5f, 0}, {-0.5f, 0.5f, 0}, {0.5f, 0.5f, 0}};
        for (const auto& pt : pts)
        {
            // What the vertex program does: cPos_j = dot(c[29 + j], v), vPos_j = dot(c[20 + j], cPos), clip_j = dot(c[25 + j], vPos).
            const float v[4] = {pt[0], pt[1], pt[2], 1.0f};
            float cp[4], vp[4], clip[4];
            for (int j = 0; j < 4; ++j) cp[j] = RegDot(rf.Reg(29 + j), v);
            for (int j = 0; j < 4; ++j) vp[j] = RegDot(rf.Reg(20 + j), cp);
            for (int j = 0; j < 4; ++j) clip[j] = RegDot(c2528 + 4 * j, vp);
            const sc::Screen ref = sc::ScreenOf(pt, it.K);
            const float w = clip[3];
            CHECK(w > 0);
            if (!(w > 0)) continue;
            // 0.02 px: single precision through three matrix products of the camera-relative path
            const double px = (clip[0] / w * 0.5 + 0.5) * sc::kScreenW, py = (0.5 - clip[1] / w * 0.5) * sc::kScreenH;
            ++checked;
            if (fabs(px - ref.x) > 0.05 || fabs(py - ref.y) > 0.05)
                printf("  item %d (%s) point (%g, %g): register path (%.3f, %.3f), reference (%.3f, %.3f)\n", i, it.label,
                       pt[0], pt[1], px, py, ref.x, ref.y);
            CHECK(fabs(px - ref.x) <= 0.05 && fabs(py - ref.y) <= 0.05);
            // z' / w = 2 * (z / w) - 1: the D3D range [0, 1] lands on [-1, 1]
            CHECK(fabs(clip[2] / w - (2.0 * ref.depth - 1.0)) < 2e-3);
        }
    }
    CHECK(checked > 200);
    // Transposition: with the stored matrices used transposed the result is far off, so the check above is not vacuous.
    {
        float t[16];
        Transpose4(rf.Reg(25), t);
        const float v[4] = {0.3f, 0.2f, 10.0f, 1.0f};
        CHECK(fabs(RegDot(rf.Reg(27), v) - RegDot(t + 8, v)) > 1e-3);
    }
    // Every probe that expects a colour lies on screen and inside the D3D z range (the scene header would otherwise
    // describe a probe that cannot be hit).
    for (int i = 0; i < scene.probeCount; ++i)
    {
        const sc::Probe& p = scene.probes[i];
        if (p.expect == sc::kClear) continue;
        float x = p.at[0], y = p.at[1];
        if (p.item >= 0)
        {
            const sc::Screen s = sc::ScreenOf(p.at, scene.items[p.item].K);
            CHECK(s.inFront);
            x = s.x;
            y = s.y;
        }
        CHECK(x > 0 && x < sc::kScreenW && y > 0 && y < sc::kScreenH);
    }
    // Lighting as in the test vertex program: dot(dir, normal) with the world space direction the scene gives.
    {
        float lw[3];
        sc::LightDirWorld(scene, lw);
        CHECK_NEAR(lw[0] * lw[0] + lw[1] * lw[1] + lw[2] * lw[2], 1.0);
        const sc::M4 camRot = cam; // rotation part is what the vector w = 0 transform uses
        const float nz[4] = {0, 0, -1, 0}, nx[4] = {-1, 0, 0, 0}, px[4] = {1, 0, 0, 0};
        float wn[4];
        sc::Transform(camRot, nz, wn); // a normal along the camera's -z, in world space
        CHECK_NEAR(lw[0] * wn[0] + lw[1] * wn[1] + lw[2] * wn[2], 0.8660254);
        sc::Transform(camRot, nx, wn);
        CHECK_NEAR(lw[0] * wn[0] + lw[1] * wn[1] + lw[2] * wn[2], -0.5);
        sc::Transform(camRot, px, wn);
        CHECK_NEAR(lw[0] * wn[0] + lw[1] * wn[1] + lw[2] * wn[2], 0.5);
    }
}

static void PutF(uint8_t* p, uint32_t off, float v) { memcpy(p + off, &v, 4); }
static float GetF(const uint8_t* p, uint32_t off)
{
    float v;
    memcpy(&v, p + off, 4);
    return v;
}

static void TestMaterialLight()
{
    uint8_t src[0x100] = {};
    // every source dword gets its own offset as value so the mapping can be read off
    for (uint32_t o = 0; o < 0x100; o += 4) PutF(src, o, (float)o);
    alignas(16) uint8_t blk[BlockBytes(13)] = {};
    PackMaterial(src, blk, 0x0000);
    CHECK_NEAR(GetF(blk, 0x30), 0x0C);
    CHECK_NEAR(GetF(blk, 0x34), 0x10);
    CHECK_NEAR(GetF(blk, 0x38), 0x14);
    CHECK_NEAR(GetF(blk, 0x3C), 1.0);       // no blend flags: fog switch 1
    CHECK_NEAR(GetF(blk, 0x40), 0x1C);
    CHECK_NEAR(GetF(blk, 0x48), 0x24);
    CHECK_NEAR(GetF(blk, 0x4C), 0x18);
    CHECK_NEAR(GetF(blk, 0x50), 0x5C);
    CHECK_NEAR(GetF(blk, 0x6C), 0x78);
    CHECK_NEAR(GetF(blk, 0x70), 0x8C);
    CHECK_NEAR(GetF(blk, 0x74), 0x90);
    CHECK_NEAR(GetF(blk, 0x10), 0x2C);
    CHECK_NEAR(GetF(blk, 0x14), 0x3C);
    CHECK_NEAR(GetF(blk, 0x18), 0x4C);
    CHECK_NEAR(GetF(blk, 0x20), 0x30);
    CHECK_NEAR(GetF(blk, 0x28), 0x50);
    PackMaterial(src, blk, 0x2000);
    CHECK_NEAR(GetF(blk, 0x3C), 0.0);
    CHECK(FogSwitchFromMaterialFlags(0x1000) == 0.0f && FogSwitchFromMaterialFlags(0x4000) == 1.0f);

    // the packed block lands in registers c56.. through the slot-13 range
    StateBlockSet sb;
    uint8_t* b13 = sb.Acquire(13);
    memcpy(b13, blk, BlockBytes(13));
    RegisterFile rf;
    sb.Flush(rf);
    CHECK_NEAR(rf.Reg(56)[0], 0x2C);        // +0x10 -> c56
    CHECK_NEAR(rf.Reg(58)[0], 0x0C);        // +0x30 -> c58

    // light
    uint8_t data[0x140] = {};
    for (uint32_t o = 0; o < 0x140; o += 4) PutF(data, o, 1000.0f + o);
    uint32_t lf = 0x2000000u;
    memcpy(data + 0x60, &lf, 4);
    alignas(16) uint8_t rec[BlockBytes(23)] = {};
    PackOmniLight(src, data, rec, false);
    CHECK_NEAR(GetF(rec, 0x30), 1000.0 + 0xFC);
    CHECK_NEAR(GetF(rec, 0x10), 0x10);
    CHECK_NEAR(GetF(rec, 0x20), 0x20);
    CHECK_NEAR(GetF(rec, 0x3C), 1.0);
    CHECK_NEAR(GetF(rec, 0x2C), 1.0);
    CHECK_NEAR(GetF(rec, 0x1C), 0x38);
    CHECK_NEAR(GetF(rec, 0x40), 0x3C);
    CHECK_NEAR(GetF(rec, 0x48), 0x44);
    CHECK_NEAR(GetF(rec, 0x50), 1000.0 + 0x6C);
    CHECK_NEAR(GetF(rec, 0x8C), 1000.0 + 0xA8);
    CHECK_NEAR(GetF(rec, 0x90), 1000.0 + 0xAC);
    CHECK_NEAR(GetF(rec, 0xCC), 1000.0 + 0xE8);
    PackOmniLight(src, data, rec, true);
    CHECK_NEAR(GetF(rec, 0x3C), 1.0);       // flag 0x2000000 set
    CHECK_NEAR(GetF(rec, 0x2C), 0.0);       // flag 0x4000000 clear
    // the 12 vec4 of a light slot fit its register range: +0xD0 end of the data
    static_assert(kVertexSlots[23].count * 16 + kBlockHeaderBytes == 0xD0, "omni data end");
}

static void TestFragmentGather()
{
    StateBlockSet sb;
    float out[kFragmentBlockVec4 * 4] = {}; // persistent buffer: zero once
    FragmentExtras ex;
    GatherFragmentUniforms(sb, ex, out);          // nothing valid: only constants are non-zero
    int nonzero = 0;
    for (int i = 0; i < kFragmentBlockVec4 * 4; ++i) nonzero += out[i] != 0.0f;
    int i258 = -1;
    for (int i = 0; i < kFragmentFieldCount; ++i)
        if (kFragmentFields[i].recordOffset == 0x258) i258 = i;
    CHECK(out[4 * FragmentFieldPackedOffset(i258)] == 17.5f);
    // 4 (constant 0x258) + 4 (0x25C = 5000, 1, 0.5, 1) + 2 (0x284 = 1, -0, 6, 0: -0 compares equal to 0) + 1 (0x288 = 0.95)
    // + 1 (0x250 = g1 0.02, g2 0) + 1 (alpha test func GREATER = 5) + 2 (colour correction: contrast 1, 1/gamma 1)
    CHECK(nonzero == 4 + 4 + 2 + 1 + 1 + 1 + 2);
    {
        auto FieldAt = [&](uint16_t off) {
            for (int i = 0; i < kFragmentFieldCount; ++i)
                if (kFragmentFields[i].recordOffset == off) return out + 4 * FragmentFieldPackedOffset(i);
            return (float*)nullptr;
        };
        const float* k = FieldAt(0x25C);
        CHECK(k[0] == 5000.0f && k[1] == 1.0f && k[2] == 0.5f && k[3] == 1.0f);   // CONVENTIONS_CHECK S9a
        const float* g = FieldAt(0x250);
        CHECK(g[0] == 0.02f && g[1] == 0.0f && g[2] == 0.0f && g[3] == 0.0f);      // S8: g1 = 0.02, g2 = 0
        const float* v = FieldAt(0x284);
        CHECK(v[0] == 1.0f && v[1] == 0.0f && v[2] == 6.0f && v[3] == 0.0f);       // S9b defaults
        CHECK(FieldAt(0x288)[0] == 0.95f && FieldAt(0x288)[1] == 0.0f);            // S9c
        // viewport-derived constants as 0x00850 SetupViewport writes them: a = 0.25, b = 0.75, c = 3, d = 9, e = 0.5
        FragmentExtras ex2;
        ViewportDerivedConstants(0.25f, 0.75f, 3.0f, 9.0f, 0.5f, ex2.rendererConst[1], ex2.rendererConst[2]);
        CHECK_NEAR(ex2.rendererConst[1][0], 2.0);       // 1 / (0.75 - 0.25)
        CHECK_NEAR(ex2.rendererConst[1][1], -0.5);      // -1 / 0.5 * 0.25
        CHECK(ex2.rendererConst[1][2] == 3.0f && ex2.rendererConst[1][3] == 9.0f && ex2.rendererConst[2][0] == 0.5f);
        // colour correction default of the extras: a = 0, b = 1, c = 1 (S14), vector (0, 1, 1, 0)
        CHECK(ex.colorCorrection[0] == 0.0f && ex.colorCorrection[1] == 1.0f && ex.colorCorrection[2] == 1.0f);
        float ccv[4];
        ColorCorrectionVector(ex.colorCorrection, ccv);
        CHECK(ccv[0] == 0.0f && ccv[1] == 1.0f && ccv[2] == 1.0f && ccv[3] == 0.0f);
        // slot 7 vec4 0 = (0.25, g1, g2, 0.75) from the start-up globals
        StateBlockSet d7;
        d7.InitDefaults(kDefaultGlobalG1, kDefaultGlobalG2);
        const float* t7 = d7.Data(7);
        CHECK(t7[0] == 0.25f && t7[1] == 0.02f && t7[2] == 0.0f && t7[3] == 0.75f);
    }
    // Field 0x28C: signed INTEGER divides (cdq; idiv at 0x00826150 / 0x00826166): (float)((int)w28 / (int)w2C).
    {
        StateBlockSet sv;
        uint8_t* b0 = sv.Acquire(0);
        const uint16_t w28 = 100, w2A = 50, w2C = 30, w2E = 7;
        memcpy(b0 + 0x28, &w28, 2);
        memcpy(b0 + 0x2A, &w2A, 2);
        memcpy(b0 + 0x2C, &w2C, 2);
        memcpy(b0 + 0x2E, &w2E, 2);
        PutF(b0, 0x18, 0.5f);
        PutF(b0, 0x1C, 0.25f);
        float o28[kFragmentBlockVec4 * 4] = {};
        GatherFragmentUniforms(sv, ex, o28);
        const float* f = nullptr;
        for (int i = 0; i < kFragmentFieldCount; ++i)
            if (kFragmentFields[i].recordOffset == 0x28C) f = o28 + 4 * FragmentFieldPackedOffset(i);
        CHECK(f && f[0] == 0.5f && f[1] == 0.25f);
        CHECK(f[2] == 3.0f);   // 100 / 30 = 3 (a float divide gives 3.33)
        CHECK(f[3] == 7.0f);   // 50 / 7 = 7 (7.14)
        // zero divisor: the original faults, here 0
        const uint16_t zero = 0;
        memcpy(b0 + 0x2C, &zero, 2);
        GatherFragmentUniforms(sv, ex, o28);
        CHECK(f[2] == 0.0f && f[3] == 7.0f);
    }
    // Persistence (S10): a field whose block turns invalid keeps its last value; the light list is zeroed and refilled.
    {
        StateBlockSet sv;
        float keep[kFragmentBlockVec4 * 4] = {};
        uint8_t* m = sv.Acquire(13);
        PutF(m, 0x30, 0.75f);
        uint8_t* l = sv.Acquire(23);
        PutF(l, 0x10, 5.0f);
        GatherFragmentUniforms(sv, ex, keep);
        const float* mtl = nullptr;
        const float* omni = nullptr;
        for (int i = 0; i < kFragmentFieldCount; ++i)
        {
            if (kFragmentFields[i].recordOffset == 0x224) mtl = keep + 4 * FragmentFieldPackedOffset(i);
            if (kFragmentFields[i].recordOffset == 0x240) omni = keep + 4 * FragmentFieldPackedOffset(i);
        }
        CHECK(mtl[0] == 0.75f && omni[0] == 5.0f);
        sv.Invalidate(13);
        sv.Invalidate(23);
        GatherFragmentUniforms(sv, ex, keep);
        CHECK(mtl[0] == 0.75f);   // kept: the device keeps the last constants
        CHECK(omni[0] == 0.0f);   // light list: zero when no light
    }

    sb.InitDefaults(0, 0);
    uint8_t* b13 = sb.Acquire(13);
    uint8_t* b14 = sb.Acquire(14);
    PutF(b13, 0x30, 0.5f);
    PutF(b13, 0x40, 0.25f);
    PutF(b13, 0x60, 9.0f);
    PutF(b13, 0x4C, 3.0f);
    PutF(b14, 0x1C, 4.0f);
    PutF(b14, 0x6C, 7.0f);
    PutF(b14, 0x20, 11);
    PutF(b14, 0x24, 12);
    PutF(b14, 0x28, 13);
    PutF(b14, 0x40, 21);
    uint8_t* l0 = sb.Acquire(23);
    PutF(l0, 0x10, 1);
    PutF(l0, 0x3C, 2);
    PutF(l0, 0x30, 4);
    uint8_t* b4 = sb.Acquire(4);
    PutF(b4, 0x18, 0.5f);
    ex.alphaTest = MakeAlphaTest(flag::kDefault);   // alpha test on, ref 0
    ex.colorCorrection[0] = 0.1f;
    ex.colorCorrection[1] = 1.5f;
    ex.colorCorrection[2] = 2.0f;
    GatherFragmentUniforms(sb, ex, out);
    auto F = [&](int field) { return out + 4 * FragmentFieldPackedOffset(field); };
    auto Field = [&](uint16_t off) {
        for (int i = 0; i < kFragmentFieldCount; ++i)
            if (kFragmentFields[i].recordOffset == off) return F(i);
        return (float*)nullptr;
    };
    const float* mtl = Field(0x224);
    CHECK_NEAR(mtl[0], 0.5);        // slot 13 +0x30
    CHECK_NEAR(mtl[3], 7.0);        // element 3 replaced by light +0x6C
    CHECK_NEAR(mtl[7], 12.0);       // element 7 = material +0x4C (3) x light +0x1C (4)
    const float* l = Field(0x228);
    CHECK_NEAR(l[0], 11);
    CHECK_NEAR(l[2], 13);
    CHECK_NEAR(l[3], 0);
    CHECK_NEAR(l[4], 21);
    CHECK_NEAR(l[7], 1);
    CHECK_NEAR(Field(0x24C)[0], 0.75);   // 0.25 + 0.5
    CHECK_NEAR(Field(0x24C)[3], 9.0);
    CHECK_NEAR(Field(0x23C)[0], 10.5);   // light +0x40 (21) x scatter +0x18 (0.5)
    CHECK_NEAR(Field(0x23C)[3], 1.0);
    const float* om = Field(0x240);
    CHECK_NEAR(om[0], 1);
    CHECK_NEAR(om[3], 2);
    CHECK_NEAR(om[12], 4 * 0.5);          // light colour x material colour
    for (int i = 16; i < 48; ++i) CHECK(om[i] == 0.0f);   // slots 24 and 25 not valid: list ends
    CHECK_NEAR(Field(0x258)[3], 1600);
    // dense offsets as in layout.h
    // 0x240 holds 3 x 4 vec4, then 0x24C, 0x250 (1 each), then 0x254
    CHECK(Field(0x254) - Field(0x240) == 4 * (12 + 1 + 1));
    CHECK(FragmentFieldPackedOffset(0) == 0 && FragmentUniformVec4Total() == 99);
    // alpha test and colour correction
    const float* at = out + 4 * kAlphaTestVec4Index;
    CHECK_NEAR(at[0], 0);
    CHECK_NEAR(at[1], 5);
    CHECK_NEAR(at[2], 1);
    const float* cc = out + 4 * kColorCorrectionVec4Index;
    CHECK_NEAR(cc[0], 0.1);
    CHECK_NEAR(cc[1], 1.5);
    CHECK_NEAR(cc[2], 0.5);
    const float wild[3] = {-1, 9, 100};
    float cv[4];
    ColorCorrectionVector(wild, cv);
    CHECK_NEAR(cv[0], 0);
    CHECK_NEAR(cv[1], 2);
    CHECK_NEAR(cv[2], 1.0 / 6.0);
    const AlphaTestUniform a80 = MakeAlphaTest(flag::kAlphaRef80 | flag::kAlphaTestOff);
    CHECK_NEAR(a80.refByte, 128);
    CHECK_NEAR(a80.enable, 0);
}

static void TestInverseField()
{
    // field +0x220 = inverse of the stored (already transposed) matrix; check against the projection example
    StateBlockSet sb;
    float p[16] = {};
    p[0] = 2;
    p[5] = 4;
    p[10] = 1.5f;
    p[11] = 1;
    p[14] = -1.5f;
    WriteProjection(sb.Acquire(3), p);
    FragmentExtras ex;
    float out[kFragmentBlockVec4 * 4] = {};
    GatherFragmentUniforms(sb, ex, out);
    int mi = -1, ii = -1;
    for (int i = 0; i < kFragmentFieldCount; ++i)
    {
        if (kFragmentFields[i].recordOffset == 0x21C) mi = i;
        if (kFragmentFields[i].recordOffset == 0x220) ii = i;
    }
    const float* m = out + 4 * FragmentFieldPackedOffset(mi);
    const float* inv = out + 4 * FragmentFieldPackedOffset(ii);
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
        {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += m[r * 4 + k] * inv[k * 4 + c];
            CHECK_NEAR(s, r == c ? 1.0 : 0.0);
        }
    // Under the z fix-up the same field takes 2 d - 1 and gives the same view position as d gave before.
    float plain[16];
    memcpy(plain, inv, sizeof(plain));
    ex.depthNdcSigned = true;
    GatherFragmentUniforms(sb, ex, out);
    const float d = 0.75f, a[4] = {0.3f, 0.6f, d, 1}, b[4] = {0.3f, 0.6f, 2 * d - 1, 1};
    for (int r = 0; r < 4; ++r)
    {
        float viewD = 0, viewN = 0;
        for (int k = 0; k < 4; ++k)
        {
            viewD += plain[r * 4 + k] * a[k];
            viewN += inv[r * 4 + k] * b[k];
        }
        CHECK_NEAR(viewD, viewN);
    }
}

static void TestMaskedGather()
{
    StateBlockSet sb;
    sb.InitDefaults(0.02f, 3.5f);
    const int slots[] = {0, 2, 3, 4, 6, 10, 11, 12, 13, 14, 23, 32};
    for (int s : slots)
    {
        uint8_t* b = sb.Acquire(static_cast<uint32_t>(s));
        for (uint32_t j = 0; j < BlockBytes(s) / 4; ++j)
        {
            const float v = static_cast<float>(s * 100 + static_cast<int>(j)) * 0.125f + 0.5f;
            memcpy(b + 4 * j, &v, 4);
        }
    }
    float p[16] = {};
    p[0] = 1.5f; p[5] = 2.5f; p[10] = 1.0f; p[11] = 1.0f; p[14] = -1.0f;
    WriteProjection(sb.Acquire(3), p);
    FragmentExtras ex;
    ex.globalPair[1] = 42.0f;
    ex.sunShare = 0.5f;
    ex.glossShare = 0.25f;
    ex.alphaTest = MakeAlphaTest(flag::kAlphaRef80);
    ex.colorCorrection[0] = 0.1f;
    ex.colorCorrection[1] = 1.2f;
    ex.colorCorrection[2] = 0.9f;

    float full[kFragmentBlockVec4 * 4] = {};
    GatherFragmentUniforms(sb, ex, full);

    // Every single field masked alone must match the full gather bit-for-bit and leave every other vec4 untouched.
    for (int i = 0; i < kFragmentFieldCount + 2; ++i)
    {
        float one[kFragmentBlockVec4 * 4];
        memset(one, 0x5A, sizeof(one));
        GatherFragmentUniformsMasked(sb, ex, one, 1ull << i);
        const int off = i < kFragmentFieldCount ? kFragmentFieldOffsets.at[i]
                                                : (i == kFragmentFieldCount ? kAlphaTestVec4Index : kColorCorrectionVec4Index);
        const int vec4 = i < kFragmentFieldCount ? FragmentFieldVec4(i) : 1;
        CHECK(memcmp(one + 4 * off, full + 4 * off, static_cast<size_t>(vec4) * 16u) == 0);
        // Check a vec4 outside [off, off + vec4) stayed untouched.
        const int other = off > 0 ? 0 : kColorCorrectionVec4Index;
        uint32_t sentinel = 0;
        memcpy(&sentinel, one + 4 * other, 4);
        CHECK(sentinel == 0x5A5A5A5Au);
        if (i < kFragmentFieldCount)
        {
            for (int v = 0; v < vec4; ++v)
                CHECK(FragmentFieldIndexForVec4(off + v) == i);
            const uint16_t rec = kFragmentFields[i].recordOffset;
            const bool expectExtras = rec == 0x220 || rec == 0x224 || rec == 0x23C || rec == 0x250 || rec == 0x258 || rec == 0x25C ||
                                      rec == 0x264 || rec == 0x284 || rec == 0x288;
            CHECK(FragmentFieldReadsExtras(i) == expectExtras);
        }
    }

    // The shade of an object takes from the sun's colour and from the material's specular colour alone.
    CHECK(GlossInShade(1.0f) == 1.0f && GlossInShade(0.0f) == 0.5f * 0.67f);
    FragmentExtras open = ex;
    open.sunShare = open.glossShare = 1.0f;
    float sunny[kFragmentBlockVec4 * 4] = {};
    GatherFragmentUniforms(sb, open, sunny);
    for (int i = 0; i < kFragmentFieldCount; ++i)
        for (int v = 0; v < 4 * FragmentFieldVec4(i); ++v)
        {
            const int at = 4 * kFragmentFieldOffsets.at[i] + v;
            const uint16_t rec = kFragmentFields[i].recordOffset;
            const float left = rec == 0x23C && v < 3 ? 0.5f : rec == 0x224 && v >= 8 && v < 11 ? 0.25f : 1.0f;
            CHECK(full[at] == left * sunny[at]);
        }

    // Zero mask writes nothing.
    float untouched[kFragmentBlockVec4 * 4];
    memset(untouched, 0x33, sizeof(untouched));
    GatherFragmentUniformsMasked(sb, ex, untouched, 0ull);
    uint32_t s0 = 0;
    memcpy(&s0, untouched, 4);
    CHECK(s0 == 0x33333333u);

    // RegisterFile::AnyDirty word boundaries (63/64, 127/128, 191/192, 255).
    RegisterFile rf;
    const float v[4] = {1, 2, 3, 4};
    const int regs[] = {0, 1, 63, 64, 127, 128, 191, 192, 255};
    for (int r : regs)
    {
        rf.Reset();
        rf.Write(r, 1, v);
        CHECK(rf.AnyDirty(r, 1));
        CHECK(rf.AnyDirty(0, 256));
        CHECK(!rf.AnyDirty(0, r));
        CHECK(!rf.AnyDirty(r + 1, 256 - (r + 1)));
        for (int b = 0; b < 64; ++b)
            CHECK(rf.AnyDirty(1ull << b) == (b == r / 4));
        CHECK(rf.AnyDirty(~0ull) && !rf.AnyDirty(~(1ull << (r / 4))));
    }
}

int main()
{
    TestRegisterDirty();
    TestBlocks();
    TestInverseTranspose();
    TestProjection();
    TestViewObject();
    TestDraw3dScene();
    TestMaterialLight();
    TestFragmentGather();
    TestInverseField();
    TestMaskedGather();
    printf("uniform_layout_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
