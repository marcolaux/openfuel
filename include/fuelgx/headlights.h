#pragma once
// The headlights of the player's vehicle at night.
//
// The original draws them as two deferred omni lights (shaders omni.vhl / omni.phl) into sLightBuffer, which the ground
// and object shaders add to their light. The values below are the constants of those draws, read from a D3D9 trace
// (parity/effects/night1/headlights.txt, 22:00 and 01:00): the same at both times and, for colour, angles and radii,
// the values stored in every <VEHICLE>_HEADLIGHT Omni_Z. Lamp positions: the centre of each side of the vehicle's
// LIGHT_HEAD sheets (red/white buggy: 0.493 m either side; the trace has 0.491). Direction: 17 degrees down and 10
// outwards, as traced on that buggy and taken for every vehicle.
//
// We have no depth and no view space normals before the main scene, so instead of one screen quad per lamp the geometry
// in the beam is drawn a second time into the light target and the fragment shader evaluates omni.phl for both lamps.
// The normal is that of the triangle (from the screen derivatives of the position), not the interpolated one.
#include <stdint.h>

#include "fuelgx/world_lod.h"

namespace fuelgx
{

// gDOmniValue: full up to 5 m, range 250 m, cone 45 degrees outer and 15 inner half angle.
constexpr float kHeadlightInnerRadius = 5.0f;
constexpr float kHeadlightRadius = 250.0f;
constexpr float kHeadlightInnerAngle = 0.261799f;
constexpr float kHeadlightOuterAngle = 0.785398f;
// gDOmniColor: the colour of the Omni_Z times its luminance 20. gDOmniPos.w is 1.
constexpr float kHeadlightColor[3] = {20.0f, 17.2549f, 9.80392f};
constexpr float kHeadlightIntensity = 1.0f;
constexpr float kHeadlightPitchDown = 0.296706f; // 17 degrees
constexpr float kHeadlightToeOut = 0.174533f;    // 10 degrees
// The share of the lamps' light at this hour (tunable "headdusk": `dusk`, 0..1, of it while the sun is above the horizon).
// `sunY`: y of the direction to the sun. On the PC the first camp has no beam at 21:30 (.072) and all of it at 21:45 (.036),
// unchanged until after sunset at 22:00; the way between the two is our own, 9 seconds in free ride.
inline float HeadlightHourShare(bool sunUp, float sunY, float dusk)
{
    const float high = (sunY - 0.036f) / 0.036f;
    const float day = !sunUp || high < 0.0f ? 0.0f : high > 1.0f ? 1.0f : high;
    return 1.0f - (1.0f - dusk) * day;
}

// The beams come and go with the switch at 17:30 and 6:30 (IsHeadlightHour) over six minutes of the clock: 4 seconds in free ride,
// where the hour moves. Our own; the original's was not looked at.
inline float HeadlightSwitchShare(float hour)
{
    const float in = 10.0f * (hour < 12.0f ? 6.5f - hour : hour - 17.5f);
    return in < 0.0f ? 0.0f : in > 1.0f ? 1.0f : in;
}

struct HeadlightLamps
{
    uint32_t count = 0u; // 0, 1 (merged) or 2
    Vec3f pos[2];        // world
    Vec3f beam[2];       // unit vector along the beam, world
};

// The constants of the shader, in view space of the given camera (rows of `cameraWorld`: right, up, forward, eye).
struct HeadlightConstants
{
    float pos[2][4];  // gDOmniPos
    float dir[2][4];  // gDOmniDir: points back along the beam
    float value[4];   // gDOmniValue
    float color[4];   // gDOmniColor
};

// Two lamps on a vehicle: `lamp` in world space, `left`, `up`, `forward` the axes of the chassis.
HeadlightLamps AimHeadlights(const Vec3f lamp[2], const Vec3f& up, const Vec3f& forward);
// One lamp between the two, straight ahead, for the night forms of the fast pairs.
HeadlightLamps MergeHeadlights(const HeadlightLamps& two);
void MakeHeadlightConstants(const HeadlightLamps& lamps, const Mat4& cameraWorld, float strength,
                            HeadlightConstants* out);
// omni.phl for one lamp: the factor on gDOmniColor for a surface at `p` with normal `n`, all in view space. The CPU
// form of the shader, for the tests.
float EvalHeadlight(const HeadlightConstants& c, uint32_t lamp, const Vec3f& p, const Vec3f& n);
// The uniform block fuelHead of the fast shader pairs at night (src/fast_shaders/head_vp.inc), for one lamp (merged):
// [0] view space x, y from clip x, y, w (as the projection `p` with a clip space that `flipY` mirrors), [1] lamp position
// (view) and the squared full radius, [2] axis (view) and the falloff per squared metre, [3] axis (world) and the cone's
// factor, [4].x the cone's offset, [4].y `gain` on the light (tunable "headgain"), [4].z the metres at which the beam has
// faded out; [5] the lamps' light (twice the colour, as omni.phl adds it), [6] the night's sky and [7] sun colour as the
// pixel shaders have them (gDSkyColor, gDSunColor).
constexpr uint32_t kHeadlightVertexRows = 8u;
void MakeHeadlightVertexConstants(const HeadlightLamps& merged, const Mat4& cameraWorld, const Mat4& p, bool flipY,
                                  float gain, const Vec3f& sky, const Vec3f& sun, float range,
                                  float out[kHeadlightVertexRows][4]);
// Distance beyond which a lamp adds less than 1/64 to the light.
float HeadlightRange();
// What has to be drawn again: a pyramid around both cones, ending after `range` metres.
WorldCullView MakeHeadlightCullView(const HeadlightLamps& lamps, float range, float viewportHeight);

// The fast shaders' beam in two forms. The lamps are evaluated per vertex everywhere; the ground within
// kHeadlightNear metres of them also shows the relief of its normal map in the beam (head_vp.inc, ground_vp.inc). With
// "headcull" (on) only draws that reach into the beam take a night form at all, the rest is drawn with the day programs.
// Whoever enqueues a draw with a known bounding sphere marks it (HeadlightCullScope); a draw without a mark counts as
// lit and near. Set up once a frame, before anything is enqueued.
constexpr float kHeadlightNear = 25.0f;
struct HeadlightCull
{
    bool on = false;
    bool itemOutside = false; // of the draws enqueued now
    bool lamp = false;        // the fast shaders take a lamp this frame, at `lampPos`
    bool itemFar = false;     // of the draws enqueued now: all of them beyond kHeadlightNear
    Vec3f lampPos = {};
    WorldCullView view;       // MakeHeadlightCullView
};
inline HeadlightCull& HeadlightCullState()
{
    static HeadlightCull state;
    return state;
}
inline bool OutsideHeadlightBeam(const Vec3f& center, float radius)
{
    const HeadlightCull& c = HeadlightCullState();
    return c.on && (!SphereInView(c.view, center, radius) || SphereBeyondViewDistance(c.view, center, radius));
}
inline bool BeyondHeadlightNear(const Vec3f& center, float radius)
{
    const HeadlightCull& c = HeadlightCullState();
    const float x = center.x - c.lampPos.x, y = center.y - c.lampPos.y, z = center.z - c.lampPos.z;
    const float reach = kHeadlightNear + radius;
    return c.lamp && x * x + y * y + z * z > reach * reach;
}
// Marks the draws enqueued while it lives.
struct HeadlightCullScope
{
    explicit HeadlightCullScope(bool outside, bool beyondNear = false)
    {
        HeadlightCullState().itemOutside = outside && HeadlightCullState().on;
        HeadlightCullState().itemFar = beyondNear;
    }
    HeadlightCullScope(const Vec3f& center, float radius)
        : HeadlightCullScope(OutsideHeadlightBeam(center, radius), BeyondHeadlightNear(center, radius))
    {
    }
    ~HeadlightCullScope()
    {
        HeadlightCullState().itemOutside = false;
        HeadlightCullState().itemFar = false;
    }
    HeadlightCullScope(const HeadlightCullScope&) = delete;
    HeadlightCullScope& operator=(const HeadlightCullScope&) = delete;
};

#ifdef __vita__
class Renderer;

// Creates the light target of the current resolution (tunable "headres": 1, 2 or 4) and the two fragment programs.
// Called while loading, so that switching the lights on loads nothing; false if something failed (logged once).
bool PrepareHeadlights();
// false: the settings draw ground and objects with shaders without the light buffer, so the pass would light nothing.
bool HeadlightsWouldShow();
// true: (some of) ground and objects are drawn with fast pairs, which take the lamps per vertex instead of the pass.
bool HeadlightsInFastShaders();
bool HeadlightsOnPlants(); // tunable "headplants"
// The merged lamp of this frame's fast pairs, before the main scene is queued; no lamp (count 0): the day forms. The
// beam fades out towards `range` metres (0: none).
void UseFastHeadlights(const HeadlightLamps& merged, const Mat4& cameraWorld, const Mat4& projection, float range,
                       float strength);
// Until EndHeadlightPass every queued opaque draw goes into the light target, and the draws queued for the main scene
// after it (or before, in the same frame) read it as sLightBuffer.
bool BeginHeadlightPass(const HeadlightLamps& lamps, float strength, const Mat4& cameraWorld, const Mat4& projection);
void EndHeadlightPass();
// Announces the light buffer before the main scene is queued.
void UseHeadlightBuffer(bool on);
// headcull: the draws that have a night form and those of them that took it, summed since the last call.
void TakeHeadlightDrawCounts(uint32_t* all, uint32_t* lit);
#endif

} // namespace fuelgx
