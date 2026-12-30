// The GPU side of fuelgx/headlights.h.
#include <psp2/gxm.h>

#include <cstdio>

#include "fuelgx/headlights.h"
#include "fuelgx/retail_light.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/tunable.h"
#include "gxm_headlights.h"
#include "gxm_internal.h"

namespace fuelgx
{
namespace
{
tune::Tunable gHeadRes("headres", 1); // light target: 1 full, 2 half, 4 quarter resolution
// Percent of the original's light in the fast shaders. It was 70 while the exposure did not darken for the beam and objects took too
// much of it (docs/VEHICLE_EFFECTS.md).
tune::Tunable gHeadGain("headgain", 100);
tune::Tunable gHeadPlants("headplants", 0); // 1: the lamps light plants in the fast shaders, per vertex (plants_vp.inc)

struct Program
{
    const SceGxmProgram* gxp = nullptr;
    SceGxmShaderPatcherId id = nullptr;
    const SceGxmProgramParameter* screen = nullptr;
    const SceGxmProgramParameter* proj = nullptr;
    const SceGxmProgramParameter* pos = nullptr;
    const SceGxmProgramParameter* dir = nullptr;
    const SceGxmProgramParameter* value = nullptr;
    const SceGxmProgramParameter* color = nullptr;
};

struct Linked // one patched fragment program per vertex program that draws into the light target
{
    const SceGxmProgram* vs;
    uint32_t lamps;
    SceGxmFragmentProgram* fp;
};
constexpr uint32_t kMaxLinked = 64u;

struct State
{
    SceGxmShaderPatcher* patcher = nullptr;
    Program program[2]; // one lamp, two lamps
    bool failed = false;
    TargetHandle target = kNoTarget;
    int res = 0;
    TargetDescriptor descriptor = {};
    Linked linked[kMaxLinked] = {};
    uint32_t linkedCount = 0u;
    HeadlightConstants constants = {};
    float screen[4] = {}, projection[4] = {};
    uint32_t lamps = 0u;
} g;

// omni.phl; LAMPS of them added up, as the original's additive draws do.
const char kSource[] =
    "uniform float4 uScreen;\n" // ndc = wpos.xy * xy + zw
    "uniform float4 uProj;\n"   // position.xy = (ndc - zw) * xy * z
    "uniform float4 uPos[LAMPS];\n"
    "uniform float4 uDir[LAMPS];\n"
    "uniform float4 uValue;\n"
    "uniform float4 uColor;\n"
    "float4 main(float4 wpos : WPOS) : COLOR\n"
    "{\n"
    "  float z = 1.0f / wpos.w;\n"
    "  float3 p = float3((wpos.xy * uScreen.xy + uScreen.zw - uProj.zw) * uProj.xy * z, z);\n"
    "  float3 nrm = normalize(cross(ddx(p), ddy(p)));\n"
    "  if (dot(nrm, p) > 0.0f) nrm = -nrm;\n"
    "  float sum = 0.0f;\n"
    "  for (int i = 0; i < LAMPS; ++i)\n"
    "  {\n"
    "    float3 o = uPos[i].xyz - p;\n"
    "    float d = dot(o, o);\n"
    "    float3 v = o * rsqrt(d);\n"
    "    float f = dot(uDir[i].xyz, v);\n"
    "    float facing = saturate(f < 0.0f ? dot(v, nrm) : dot(uDir[i].xyz, nrm));\n"
    "    float r = saturate(1.0f - (d - uValue.x) * uValue.y);\n"
    "    r *= r; r *= r; r *= r;\n"
    "    float up = saturate(0.33f - v.y * 0.67f - d * 0.5f);\n"
    "    float cone = 2.0f * up + (1.0f - 2.0f * up) * saturate(1.0f - (f * uValue.z + uValue.w));\n"
    "    sum += r * facing * cone * uPos[i].w;\n"
    "  }\n"
    "  return float4(sum * uColor.rgb, 1.0f);\n"
    "}\n";

bool BuildProgram(uint32_t lamps)
{
    Program& p = g.program[lamps - 1u];
    if (p.id)
        return true;
    char name[48], source[sizeof(kSource) + 32];
    snprintf(name, sizeof(name), "fuelgx_headlight_%u_fs.cg", static_cast<unsigned>(lamps));
    snprintf(source, sizeof(source), "#define LAMPS %u\n%s", static_cast<unsigned>(lamps), kSource);
    p.gxp = gxm::CompileOrLoad(name, source, SCE_SHACCCG_PROFILE_FP, 1);
    if (!p.gxp || sceGxmShaderPatcherRegisterProgram(g.patcher, p.gxp, &p.id) < 0)
    {
        FUELGX_LOG("FAIL headlights: program %s not available\n", name);
        return false;
    }
    p.screen = sceGxmProgramFindParameterByName(p.gxp, "uScreen");
    p.proj = sceGxmProgramFindParameterByName(p.gxp, "uProj");
    p.pos = sceGxmProgramFindParameterByName(p.gxp, "uPos");
    p.dir = sceGxmProgramFindParameterByName(p.gxp, "uDir");
    p.value = sceGxmProgramFindParameterByName(p.gxp, "uValue");
    p.color = sceGxmProgramFindParameterByName(p.gxp, "uColor");
    return true;
}
} // namespace

bool HeadlightsWouldShow() { return gxm::SceneReadsLightBuffer(); }

bool HeadlightsOnPlants() { return gHeadPlants.get() > 0; }

bool HeadlightsInFastShaders() { return gxm::SceneHasFastHeadlights(); }

void UseFastHeadlights(const HeadlightLamps& merged, const Mat4& cameraWorld, const Mat4& projection, float range,
                       float strength)
{
    if (merged.count)
    {
        float rows[kHeadlightVertexRows][4];
        const RetailLight& l = CurrentRetailLight();
        const float s = l.scatter[0][2]; // gDSunColor = DLIGHT_COLOR x this
        MakeHeadlightVertexConstants(merged, cameraWorld, projection, gxm::ClipYFlipped(),
                                     0.01f * static_cast<float>(gHeadGain.get()) * strength, l.skyColor,
                                     {s * l.sunColor.x, s * l.sunColor.y, s * l.sunColor.z}, range, rows);
        gxm::SetVertexHeadlights(rows);
    }
    gxm::SetFastHeadlights(merged.count != 0u);
}

void UseHeadlightBuffer(bool on)
{
    gxm::SetLightBufferSlot(on && g.target != kNoTarget ? TargetTextureSlot(g.target) : kNoTextureSlot);
}

bool PrepareHeadlights()
{
    if (g.failed || !g.patcher)
        return false;
    const int res = gHeadRes.get() >= 4 ? 4 : (gHeadRes.get() >= 2 ? 2 : 1);
    if (g.target != kNoTarget && g.res == res)
        return true;
    if (g.target != kNoTarget)
    {
        gxm::SetLightBufferSlot(kNoTextureSlot);
        FinishTargetScenes();
        DestroyTarget(g.target);
        g.target = kNoTarget;
    }
    TargetCreateDesc desc;
    desc.width = static_cast<uint16_t>(FUELGX_SCREEN_W / res);
    desc.height = static_cast<uint16_t>(FUELGX_SCREEN_H / res);
    desc.color = TargetColorFormat::F16x4; // values up to 20, as the original's A16B16G16R16F
    desc.depthStencil = true;
    desc.name = "headlights";
    g.target = CreateTarget(desc);
    g.res = res;
    g.failed = g.target == kNoTarget || !BuildProgram(1u) || !BuildProgram(2u);
    return !g.failed;
}

bool BeginHeadlightPass(const HeadlightLamps& lamps, float strength, const Mat4& cameraWorld, const Mat4& projection)
{
    if (!lamps.count || !PrepareHeadlights())
        return false;
    g.lamps = lamps.count > 1u ? 2u : 1u;
    MakeHeadlightConstants(lamps, cameraWorld, strength, &g.constants);
    const float w = static_cast<float>(FUELGX_SCREEN_W / g.res), h = static_cast<float>(FUELGX_SCREEN_H / g.res);
    const float flip = gxm::ClipYFlipped() ? -1.0f : 1.0f;
    g.screen[0] = 2.0f / w;
    g.screen[1] = -2.0f / h * flip;
    g.screen[2] = -1.0f;
    g.screen[3] = flip;
    g.projection[0] = 1.0f / projection.m[0];
    g.projection[1] = 1.0f / projection.m[5];
    g.projection[2] = projection.m[8];
    g.projection[3] = projection.m[9];

    TargetDescriptor& t = g.descriptor;
    memset(&t, 0, sizeof(t));
    t.bind = -1;
    t.colorTarget = g.target;
    t.colorTarget1 = kNoTarget;
    t.depthTarget = kNoTarget;
    t.vpW = static_cast<uint16_t>(FUELGX_SCREEN_W / g.res);
    t.vpH = static_cast<uint16_t>(FUELGX_SCREEN_H / g.res);
    t.passOverride = gxm::kPassHeadlight;
    BeginLightPass(&t);
    UseHeadlightBuffer(true);
    return true;
}

void EndHeadlightPass() { EndLightPass(); }

namespace gxm
{
void HeadlightInit(SceGxmShaderPatcher* patcher)
{
    g = State();
    g.patcher = patcher;
}

void HeadlightTerm(SceGxmShaderPatcher* patcher)
{
    if (!patcher)
        return;
    for (uint32_t i = 0u; i < g.linkedCount; ++i)
        sceGxmShaderPatcherReleaseFragmentProgram(patcher, g.linked[i].fp);
    for (Program& p : g.program)
        if (p.id)
            sceGxmShaderPatcherUnregisterProgram(patcher, p.id);
    g = State(); // the targets are released with the renderer's
}

SceGxmFragmentProgram* BindHeadlightProgram(SceGxmContext* ctx, const SceGxmProgram* vertexProgram)
{
    if (!g.lamps)
        return nullptr;
    const Program& p = g.program[g.lamps - 1u];
    SceGxmFragmentProgram* fp = nullptr;
    for (uint32_t i = 0u; i < g.linkedCount; ++i)
        if (g.linked[i].vs == vertexProgram && g.linked[i].lamps == g.lamps)
        {
            fp = g.linked[i].fp;
            break;
        }
    if (!fp)
    {
        if (g.linkedCount >= kMaxLinked ||
            sceGxmShaderPatcherCreateFragmentProgram(g.patcher, p.id, SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4,
                                                     SCE_GXM_MULTISAMPLE_NONE, nullptr, vertexProgram, &fp) < 0)
            return nullptr;
        g.linked[g.linkedCount++] = {vertexProgram, g.lamps, fp};
    }
    sceGxmSetFragmentProgram(ctx, fp);
    void* uniforms = nullptr;
    if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &uniforms) < 0)
        return fp;
    const auto set = [uniforms](const SceGxmProgramParameter* param, uint32_t n, const float* data) {
        if (param)
            sceGxmSetUniformDataF(uniforms, param, 0u, n, data);
    };
    set(p.screen, 4u, g.screen);
    set(p.proj, 4u, g.projection);
    set(p.pos, 4u * g.lamps, g.constants.pos[0]);
    set(p.dir, 4u * g.lamps, g.constants.dir[0]);
    set(p.value, 4u, g.constants.value);
    set(p.color, 3u, g.constants.color); // uColor.a is not read
    return fp;
}
} // namespace gxm
} // namespace fuelgx
