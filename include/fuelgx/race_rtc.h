// fuelgx/race_rtc.h
//
// Stage E4b: Unified Race Course / Checkpoint gameplay subsystem (MISSION_COURSE scene-graph
// extractor, EMD_Begin..EMD_End .tsc parser, road-synthesized course builder, conditional race
// prop visibility, live RaceSession state machine, and PS Vita GXM navigator)
// plus Rtc_Z (0x2A11CEE8) cutscene loader & RtcPlayer_Z animated camera evaluator.
//
// Reverse-engineered against libfuel.obj:
//   - MISSION_COURSE Node_Z / UserDefine_Z extractor (0x004F4DB0) & CP_LEFT/CP_RIGHT gate builder (0x004F5A10)
//   - EMD_Begin .. EMD_End .tsc mission parser (0x00552EA0) & exponential-map rotation decoder (0x0041D280)
//   - DEFAULTHIDE / UNHIDE_M_RUNNING conditional race prop visibility
//   - Rtc_Z::Load 10-section binary format (0x007D6AD0, classCrc 0x2A11CEE8)
//   - RtcPlayer_Z keyframe & msgId 0x30 camera-cut evaluator (0x00729B30)
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti on both 64-bit host
// and 32-bit PS Vita (__vita__).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/sand_storm.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/renderer.h"
#include "fuelgx/world_scene.h"
#include "fuelgx/world_terrain.h"

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// 1. Unified Race Course & Checkpoint Gate Definitions
// ---------------------------------------------------------------------------------------------------------

enum class RaceCourseSource : uint8_t
{
    Unknown            = 0,
    MissionCourseScene = 1, // Extracted from MISSION_COURSE Node_Z subtree (e.g. WORLD/USA1.DPC Block[4])
    EmdScript          = 2, // Parsed from EMD_Begin .. EMD_End .tsc script (miss_official / missChallenge)
    SynthesizedRoad    = 3, // Synthesized along WorldTerrain drivable RoadPolyline
};

struct RaceCheckpointGate
{
    Vec3f center        = {0.0f, 0.0f, 0.0f};
    Vec3f nodePos       = {0.0f, 0.0f, 0.0f}; // the scene node itself, not the middle of its posts
    Vec3f leftPost      = {0.0f, 0.0f, 0.0f};
    Vec3f rightPost     = {0.0f, 0.0f, 0.0f};
    Vec4f rotationQuat  = {0.0f, 0.0f, 0.0f, 1.0f};
    Vec3f forwardNormal = {0.0f, 0.0f, 1.0f}; // The way the gate faces: horizontal +Z axis of rotationQuat
    Vec3f rightAxis     = {-1.0f, 0.0f, 0.0f}; // Unit horizontal lateral axis (leftPost -> rightPost)
    float halfWidth     = 16.0f;
    float headingYawRad = 0.0f;
    uint32_t typeFlag   = 0u;
    bool hasTwinPosts   = false;
    bool hasOwnWidth    = false; // Else it is as wide as the road under it
    bool isFinishLine   = false;
};

enum class ChallengeRuleMode : uint8_t
{
    CareerCheckpoint = 0, // A-to-B / ordered Checkpoint races (scen 1, 2, 9)
    CircuitRace      = 1, // Multi-lap / circuit races (scen 6, 8 / mode 4 / isCircuit)
    Raid             = 2, // Open-world Raid & Endurance (mode 6 / scen 7)
    TimeTrial        = 3, // Blitz (scen 4) & Checkpoint Run without bonus (scen 5, no bonus)
    CheckpointTimer  = 4, // Checkpoint Attack with per-gate or uniform timer bonus
    KnockOut         = 5, // Elimination / Knock-Out (scen 3 / mode 2)
    SeekAndDestroy   = 6, // Doppler target pursuit (scen 13)
    HelicoChase      = 7, // Chopper Chase (scen 11)
};

struct RaceCourse
{
    std::string name;
    uint32_t nameCrc = 0u;
    RaceCourseSource source = RaceCourseSource::Unknown;

    uint32_t raceMode     = 0u; // 0..6 (Circuit/Career, Raid, TimeTrial, Elimination, Seek&Destroy, Checkpoint, Helico)
    uint32_t raceScenario = 0u;
    uint32_t rawNbLoop    = 0u; // Raw EditRaceNbLoop / EMD_SetNbLoop value (0 or 1 = single pass, >= 2 = multi-lap)
    uint32_t lapCount     = 1u; // Effective race laps (>= 1)
    bool isCircuit        = false;

    float timeLimitSec       = 0.0f;
    float missionTimeSec     = 0.0f; // First number of AddMissionTime: a challenge's opponents and helicopter plan by it
    float checkpointBonusSec = 0.0f;
    std::vector<float> checkpointBonusesSec;
    std::vector<Vec2f> forcedStartPositionsXZ;
    std::vector<SplineSegmentRecord> trackCurves; // Circuits: middle and both borders of the track (SplineGraph_Z)
    std::vector<Vec2f> roadBlocksXZ; // Objects of the race that close the road under them to the computer drivers
    uint32_t weatherScenarioId    = 0u;
    int32_t nbAiHint              = -1;
    bool hideStartEnd             = false;
    uint32_t firstPlaceFuelReward = 0u;

    Vec3f startPos     = {0.0f, 0.0f, 0.0f};
    Vec4f startRotQuat = {0.0f, 0.0f, 0.0f, 1.0f};
    float startHalfWidth = 0.0f; // 0: that of the road
    float startYawRad  = 0.0f; // Heading yaw atan2f(forward.x, forward.z)

    std::vector<RaceCheckpointGate> checkpoints; // Ordered intermediate gates [0 .. N-1]
    RaceCheckpointGate finishGate;               // EditRaceEnd / EMD_SetEndPos / road finish arch
    bool hasFinishGate = false;

    uint32_t GatesPerLap() const
    {
        return static_cast<uint32_t>(checkpoints.size()) + (hasFinishGate ? 1u : 0u);
    }
};

float GetCourseCheckpointBonusSec(const RaceCourse& course, uint32_t cpIndex);
inline ChallengeRuleMode ClassifyCourseRuleMode(const RaceCourse& course)
{
    if (course.raceScenario == 13u)
        return ChallengeRuleMode::SeekAndDestroy;
    if (course.raceScenario == 11u)
        return ChallengeRuleMode::HelicoChase;
    if (course.raceScenario == 3u || course.raceMode == 2u)
        return ChallengeRuleMode::KnockOut;
    const bool hasBonus = (!course.checkpointBonusesSec.empty() || course.checkpointBonusSec > 0.0f);
    if ((course.raceScenario == 5u && hasBonus) ||
        (course.timeLimitSec > 0.0f && hasBonus && course.nbAiHint <= 0))
    {
        return ChallengeRuleMode::CheckpointTimer;
    }
    if (course.raceScenario == 4u || course.raceScenario == 5u ||
        (course.raceMode == 3u && course.timeLimitSec > 0.0f))
    {
        return ChallengeRuleMode::TimeTrial;
    }
    if (course.raceMode == 6u || course.raceScenario == 7u)
        return ChallengeRuleMode::Raid;
    if (course.raceScenario == 6u || course.raceScenario == 8u ||
        course.raceMode == 4u || course.isCircuit || course.lapCount > 1u)
    {
        return ChallengeRuleMode::CircuitRace;
    }
    return ChallengeRuleMode::CareerCheckpoint;
}
const char* ChallengeRuleModeLabel(ChallengeRuleMode mode);

// Whether a challenge that ended at the finish is won (0x0062CFF0). Against opponents only the first place wins, whatever the
// time; time trials, checkpoint races, hunts and chopper chases only get that far when they are won.
inline bool ChallengeWon(ChallengeRuleMode mode, uint32_t place)
{
    return mode == ChallengeRuleMode::TimeTrial || mode == ChallengeRuleMode::CheckpointTimer ||
           mode == ChallengeRuleMode::SeekAndDestroy || mode == ChallengeRuleMode::HelicoChase || place <= 1u;
}

// Exact 0x0041D280 exponential-map rotation decoder:
//   theta = sqrtf(rx^2 + ry^2 + rz^2); if theta < 1e-6f -> {0, 0, 0, 1};
//   else s = sinf(0.5f * theta) / theta -> {rx * s, ry * s, rz * s, cosf(0.5f * theta)}.
Vec4f DecodeEmdExpMapRotation(float rx, float ry, float rz);

// Converts a Zouna quaternion (D3D row-vector convention) into the heading yaw `atan2f(forward.x, forward.z)`.
float QuatToHeadingYaw(const Vec4f& quat);

// Single-pose gate (EMD_SetCheckpoint, EditRaceEnd, or EditRaceCheck without posts). The gate faces along +Z of the
// authored rotation, for the player as for the computer drivers.
RaceCheckpointGate BuildPoseCheckpointGate(const Vec3f& center, const Vec4f& rotationQuat,
                                           float halfWidth = 16.0f, uint32_t typeFlag = 0u,
                                           bool isFinishLine = false);

// Gate between the CP_LEFT and CP_RIGHT nodes, after 0x004F5A10: yaw = atan2(dz, -dx).
RaceCheckpointGate BuildTwinPostCheckpointGate(const Vec3f& posL, const Vec3f& posR);

// Moves the posts of `gate` to `halfWidth` from its centre.
void SetRaceGateHalfWidth(RaceCheckpointGate* gate, float halfWidth);

// Gates without a width of their own are as wide as the road under them (0x004FDEA0).
void SetRaceGateWidthsFromRoads(RaceCourse* course, const WorldTerrain& terrain);

// Objects of the race file that belong to courses, besides the nodes.
struct RaceCourseObjects
{
    struct Volume // CollisionVol_Z: the box of a start or finish
    {
        uint32_t linkId = 0u;
        Mat4 box = {}; // Of the size of the box
    };
    std::vector<WorldSpline> splines;
    std::vector<Volume> volumes;
};

// System A — MISSION_COURSE scene-graph extractor (0x004F4DB0 & 0x004F5A10).
// Extracts all parent `Node_Z` subtrees whose `UserDefine_Z` starts with `"MISSION_COURSE"`.
uint32_t ExtractMissionCoursesFromWorldScene(const WorldScene& ws, std::vector<RaceCourse>* outCourses,
                                             const RaceCourseObjects& objects = {});

// Where the race file puts sand storms (nodes with the property SAND).
uint32_t ExtractSandStormPlaces(const WorldScene& ws, const RaceCourseObjects& objects, std::vector<SandStormPlace>* out);

// An object right below a volume whose user define says STARTANIMATED: it falls when the player's vehicle comes into that box
// (0x00570AE0), if it can (falling_scenery.h).
struct FallingPlace
{
    Mat4 startBox = {}; // unit cube to world
    uint32_t nodeLinkId = 0u;
    uint32_t objectLinkId = 0u;
    Mat4 world = {};
    float scale = 1.0f;
};
constexpr const char* kStartAnimated = "STARTANIMATED";
// Adds those of a race file to `out`.
uint32_t ExtractFallingPlaces(const WorldScene& ws, const RaceCourseObjects& objects, std::vector<FallingPlace>* out);

// Low-memory BigFile block scanner that streams only the records of courses from
// resident blocks (e.g. `Block[4]` of `WORLD/USA1.DPC`) and extracts all `MISSION_COURSE` definitions.
uint32_t ExtractMissionCoursesFromDpcMemory(const uint8_t* data, size_t size, std::vector<RaceCourse>* outCourses);
uint32_t ExtractMissionCoursesFromDpcFile(const char* dpcPath, std::vector<RaceCourse>* outCourses);
// The walk behind it: the placed scene of the records that courses (and the hub spawns) are made of, for callers that
// want both from one walk.
bool LoadCourseSceneFromDpcFile(const char* dpcPath, WorldScene* outScene, RaceCourseObjects* outObjects);

// System B — EMD_Begin .. EMD_End .tsc mission parser (0x00552EA0 & 0x0041D280).
uint32_t ParseEmdCoursesFromTscText(const char* text, size_t textLen, std::vector<RaceCourse>* outCourses);
uint32_t ParseEmdCoursesFromTscFile(const char* tscPath, std::vector<RaceCourse>* outCourses);

// Road-synthesized course builder along `SampleRoadCenterline` for CHALGE1.DPC, USA1 roads, or procedural worlds.
bool BuildCheckpointCourseFromRoad(const WorldTerrain& terrain, uint32_t roadIndex, RaceCourse* outCourse,
                                   float gateSpacingMeters = 35.0f, uint32_t maxCheckpoints = 12u,
                                   uint32_t lapCount = 1u);

// Builds an exact RaceCourse directly through user-placed (x, z) waypoints (Stage R2b Race Editor).
// Uses `sampleHeightFn` when provided (otherwise `defaultY`), orients every gate along its segment
// tangent via atan2, and closes the loop back to waypoint 0 when `isCircuit` is true.
bool BuildRaceCourseFromWaypointsXZ(const float (*waypointsXZ)[2],
                                    uint32_t waypointCount,
                                    bool isCircuit,
                                    uint32_t lapCount,
                                    float defaultY,
                                    const char* courseName,
                                    RaceCourse* outCourse,
                                    float (*sampleHeightFn)(float x, float z, void* user) = nullptr,
                                    void* heightUser = nullptr);

// Conditional race prop visibility (`"DEFAULTHIDE"` + `"UNHIDE_M_RUNNING <raceName>"` in USA1_CR*.DPC overlays).
bool ShouldDisplayConditionalRaceNode(const char* userDefineText, const char* activeRaceName);
bool ShouldDisplayConditionalRaceNode(const WorldScene& ws, const WorldNode& node, const char* activeRaceName);

// ---------------------------------------------------------------------------------------------------------
// 2. Live Race State Machine (`RaceSession`) & PS Vita GXM Navigator
// ---------------------------------------------------------------------------------------------------------

enum class RacePhase : uint8_t
{
    Countdown = 0,
    Racing    = 1,
    Finished  = 2,
    Failed    = 3,
};

enum class RaceFailReason : uint8_t
{
    None            = 0,
    TimeExpired     = 1,
    KnockedOut      = 2,
    HelicoBeatPlayer = 3,
};

struct RaceSession
{
    RacePhase phase = RacePhase::Countdown;
    ChallengeRuleMode ruleMode = ChallengeRuleMode::CareerCheckpoint;
    RaceFailReason failReason  = RaceFailReason::None;
    float countdownRemainingSec = 0.0f;
    bool startCounted = false; // Began with a countdown: "GO!" follows it

    float elapsedRaceSec      = 0.0f;
    float currentLapStartSec  = 0.0f;
    uint32_t currentLap       = 1u; // 1 .. totalLaps
    uint32_t totalLaps        = 1u;
    uint32_t nextGateIndex    = 0u; // 0 .. totalGates (final gate on final lap is the finish line)
    uint32_t totalGates       = 0u; // Gates per lap (checkpoints.size() + (hasFinishGate ? 1 : 0))
    uint32_t checkpointsCleared = 0u;

    float lastSplitSec  = 0.0f;
    float bestLapSec    = 0.0f;
    float finishTimeSec = 0.0f;

    float distanceToNextGateMeters = 0.0f;
    float bearingToNextGateRad     = 0.0f; // Relative to vehicle heading in [-pi, +pi]; > 0 = gate to the left

    // Countdown / CheckpointTimer state
    bool hasCountdownTimer      = false;
    float remainingTimeSec      = 0.0f;
    float lastTimeBonusAddedSec = 0.0f;
    float timeBonusFlashSec     = 0.0f;

    // Knock-Out elimination state
    uint32_t knockOutEliminatedCount     = 0u;
    uint32_t knockOutAliveCount          = 1u;
    uint8_t aiEliminatedMask             = 0u;
    uint32_t knockOutMilestonesProcessed = 0u;
    float knockOutFlashSec               = 0.0f;

    // Seek & Destroy Doppler target pursuit state
    uint32_t dopplerTargetTotal     = 0u;
    uint32_t dopplerTargetsCaught   = 0u;
    uint8_t dopplerCaughtMask       = 0u;
    float nearestDopplerDistMeters  = 0.0f;
    float nearestDopplerBearingRad  = 0.0f;
    Vec3f nearestDopplerPos         = {0.0f, 0.0f, 0.0f};
    bool hasActiveDopplerTarget     = false;
    float dopplerCaptureFlashSec    = 0.0f;

    // Chopper Chase helicopter flight state
    bool helicoActive              = false;
    Vec3f helicoPos                = {0.0f, 0.0f, 0.0f};
    float helicoYawRad             = 0.0f;
    float helicoNoseRad            = 0.0f; // Turn about the map's +X axis
    float helicoSwayPhase          = 0.0f;
    Vec3f helicoSway               = {0.0f, 0.0f, 0.0f}; // It is seen and heard this far beside helicoPos
    Vec2f helicoVelocityXZ         = {0.0f, 0.0f};
    uint32_t helicoWaypoint        = 0u; // The gate it flies to
    float helicoTimeLeftSec        = 0.0f;
    float helicoClimbMps           = 0.0f;
    float helicoLookAheadMeters    = 0.0f;
};

// Returns gate `gateIndex` within a lap (`0 .. checkpoints.size() - 1`, or `checkpoints.size()` for `finishGate`).
const RaceCheckpointGate* GetCourseGateByIndex(const RaceCourse& course, uint32_t gateIndex);

// The start of a race (state 4 of 0x00633190): "3", "2", "1" for one second each, then "GO!" while the first two seconds run
// (0x004B4180, 0x004B3DA0). Only the tutorial races have neither (byte +0x20A of the race, set by AddHubTutorialRaces).
inline constexpr float kRaceCountdownSec = 3.0f;
inline constexpr float kRaceGoSec = 2.0f;

// Resets and initializes `session` for `course` (`countdownSec <= 0` begins immediately in `RacePhase::Racing`).
void InitRaceSession(RaceSession* session, const RaceCourse& course, float countdownSec = 0.0f);

// Writes the active target gate's center into `*outTargetPos` while `Countdown` or `Racing` (returns false if `Finished`).
bool GetActiveRaceWaypoint(const RaceSession& session, const RaceCourse& course, Vec3f* outTargetPos);
// Where the navigator leads in a race: the nearest Doppler truck of Seek and Destroy, else the next gate. None in a
// Chopper Chase (text 6016) and none once the race is over.
bool RaceGpsObjective(const RaceSession& session, const RaceCourse& course, Vec3f* outTargetPos);

// Whether the way from `p0` to `p1`, made a tenth longer, meets the line between the posts, from either side
// (0x005C1AD0). `outAlpha`: the part of the way before the line.
bool TestSweptGateCrossing(const RaceCheckpointGate& gate, const Vec3f& p0, const Vec3f& p1, float* outAlpha);

// Advances `session` by `dt` and passes the gates between `prevPos` and `currPos`.
// Returns the number of gates cleared during this step (0 if none).
uint32_t StepRaceSession(RaceSession* session, const RaceCourse& course,
                         const Vec3f& prevPos, const Vec3f& currPos,
                         float vehHeadingRad, float dt);

// Height of the Chopper Chase helicopter over the drawn ground, and its swaying; StepRaceSession moves it across the map.
void StepHelicopterHeight(RaceSession* session, const RaceCourse& course, const WorldTerrain& terrain, float dt);
// Where it is drawn (row vectors). Its model is the Lod_Z kChaseHelicopterName of USA1.DPC (0x004F07D0), with its own clip
// for the rotors; not the one of the flights (race_flight.h).
constexpr char kChaseHelicopterName[] = "IT_HELICO";
Mat4 HelicopterMatrix(const RaceSession& session);

// ---------------------------------------------------------------------------------------------------------
// 3. `Rtc_Z` (`classCrc == 0x2A11CEE8`) Cutscene Loader & `RtcPlayer_Z` Camera Evaluator
// ---------------------------------------------------------------------------------------------------------

constexpr uint32_t kRtcMsgSwitchCamera = 0x30u;

// 12-byte unflagged rotation keyframe: `float timeSec; int16_t qx, qy, qz, qw` quantized by `/ 2000.0f`.
struct RtcKeyRot12
{
    float timeSec = 0.0f;
    int16_t qx = 0;
    int16_t qy = 0;
    int16_t qz = 0;
    int16_t qw = 2000;

    Vec4f ToQuat() const
    {
        return {
            static_cast<float>(qx) * (1.0f / 2000.0f),
            static_cast<float>(qy) * (1.0f / 2000.0f),
            static_cast<float>(qz) * (1.0f / 2000.0f),
            static_cast<float>(qw) * (1.0f / 2000.0f),
        };
    }
};

// 40-byte flagged Vec3 track keyframe: `u16 ticks60Hz, u16 keyFlags, float val[3], float tanIn[3], float tanOut[3]`.
struct RtcKeyVec3Comp40
{
    uint16_t ticks60Hz = 0u;
    uint16_t keyFlags  = 0u;
    Vec3f val    = {0.0f, 0.0f, 0.0f};
    Vec3f tanIn  = {0.0f, 0.0f, 0.0f};
    Vec3f tanOut = {0.0f, 0.0f, 0.0f};

    // A key may lie shortly before the start: the top of the range counts as negative.
    float TimeSec() const
    {
        const int32_t ticks = static_cast<int32_t>(ticks60Hz) - (ticks60Hz > 0xF000u ? 0x10000 : 0);
        return static_cast<float>(ticks) * (1.0f / 60.0f);
    }
};

// 12-byte flagged Q12 float keyframe: `float timeSec; int16_t valQ12, tanInQ12, tanOutQ12; uint16_t padFFFF` (`/ 4096.0f`).
struct RtcKeyFloatComp12
{
    float timeSec     = 0.0f;
    int16_t valQ12    = 0;
    int16_t tanInQ12  = 0;
    int16_t tanOutQ12 = 0;
    uint16_t padFFFF  = 0xFFFFu;

    float Val() const    { return static_cast<float>(valQ12) * (1.0f / 4096.0f); }
    float TanIn() const  { return static_cast<float>(tanInQ12) * (1.0f / 4096.0f); }
    float TanOut() const { return static_cast<float>(tanOutQ12) * (1.0f / 4096.0f); }
};

// 16-byte flagged float keyframe: `float timeSec, val, tanIn, tanOut`.
struct RtcKeyFloat16
{
    float timeSec = 0.0f;
    float val     = 0.0f;
    float tanIn   = 0.0f;
    float tanOut  = 0.0f;
};

// 24-byte flagged omni color keyframe: `u16 ticks60Hz, u16 keyFlags, float data[5]`.
struct RtcKeyColor24
{
    uint16_t ticks60Hz = 0u;
    uint16_t keyFlags  = 0u;
    float data[5]      = {};

    float TimeSec() const { return static_cast<float>(ticks60Hz) * (1.0f / 60.0f); }
};

template <typename KeyT>
struct RtcFlaggedTrack
{
    uint16_t interpFlags = 0u;
    std::vector<KeyT> keys;
};

// 20-byte cutscene message (`msgId == 0x30` switches active camera to `Camera_Z` node with `nameCrc == targetCrc`).
struct RtcMsg20
{
    uint32_t msgId     = 0u; // Word 0 (+0x00): message ID (0x30 = camera cut)
    uint32_t param0    = 0u; // Word 1 (+0x04)
    uint32_t param1    = 0u; // Word 2 (+0x08)
    uint32_t param2    = 0u; // Word 3 (+0x0C)
    uint32_t targetCrc = 0u; // Word 4 (+0x10): target node / camera Name_Z CRC
};

struct RtcMessageTimeKey
{
    float timeSec = 0.0f;
    std::vector<RtcMsg20> messages;
};

using RtcMessageTrackList = std::vector<RtcMessageTimeKey>;

struct RtcAgentTrack
{
    uint32_t targetNodeNameCrc = 0u;
    uint16_t flags = 0u;
    std::vector<RtcKeyRot12> rotKeys; // Unflagged u32 rotKeyCount + 12B[rotKeyCount]
    RtcFlaggedTrack<RtcKeyVec3Comp40> scaleTrack;
    RtcFlaggedTrack<RtcKeyVec3Comp40> translationTrack;
    RtcMessageTrackList agentMsgs;
};

struct RtcCameraTrack
{
    uint32_t cameraNodeNameCrc = 0u;
    uint16_t flags = 0u;
    RtcFlaggedTrack<RtcKeyFloatComp12> rollTrack;
    RtcFlaggedTrack<RtcKeyFloatComp12> fovTrack;
    RtcFlaggedTrack<RtcKeyFloat16> farTrack;
    RtcFlaggedTrack<RtcKeyFloatComp12> nearTrack;
};

struct RtcOmniTrack
{
    uint32_t omniNodeNameCrc = 0u;
    uint16_t flags = 0u;
    RtcFlaggedTrack<RtcKeyColor24> colorTrack;
    RtcFlaggedTrack<RtcKeyFloatComp12> attnStartTrack;
    RtcFlaggedTrack<RtcKeyFloatComp12> attnEndTrack;
};

// 25-byte packed on-disk node binding record in section 6 of Rtc_Z::Load.
struct RtcNodeBinding
{
    uint32_t parentCrc   = 0u;
    uint32_t selfCrc     = 0u;
    uint32_t userWord    = 0u;
    int32_t parentIdx    = -1;
    uint8_t bindFlag     = 0u;
    uint32_t nodeLinkId0 = 0u;
    uint32_t nodeLinkId1 = 0u;
};

// 24-byte animation binding record in section 7 of Rtc_Z::Load.
struct RtcAnimBinding
{
    uint32_t words[6] = {};
};

struct RtcSequence
{
    uint32_t linkId  = 0u;
    uint32_t nameCrc = 0u;

    float durationSec = 0.0f;
    std::vector<RtcAgentTrack> agentTracks;
    std::vector<RtcCameraTrack> cameraTracks;
    std::vector<uint32_t> extraCrcs;
    std::vector<RtcOmniTrack> omniTracks;
    std::vector<RtcNodeBinding> nodeBindings;
    std::vector<RtcAnimBinding> animBindings;
    std::vector<uint32_t> resLinks1;
    std::vector<uint32_t> resLinks2;
    RtcMessageTrackList globalMsgs;
};

struct RtcScene
{
    WorldScene worldScene;
    std::vector<RtcSequence> sequences;
    uint32_t rtcParseErrors = 0u;
};

struct RtcCameraPose
{
    bool valid      = false;
    float timeSec   = 0.0f;
    uint32_t activeCameraNodeCrc = 0u;
    uint32_t activeCameraLinkId  = 0u;
    uint32_t cutIndex            = 0u;

    Vec3f eye     = {0.0f, 2.0f, -6.0f};
    Vec3f target  = {0.0f, 1.0f, 0.0f};
    Vec3f right   = {-1.0f, 0.0f, 0.0f};
    Vec3f up      = {0.0f, 1.0f, 0.0f};
    Vec3f forward = {0.0f, 0.0f, 1.0f};

    float fovRadians  = 1.04719755f;
    float fovDeg      = 60.0f;
    float rollRadians = 0.0f;
    float nearZ       = 0.5f;
    float farZ        = 5000.0f;
};

// Parses the 4-byte Rtc_Z LoadHeader (`nameCrc`, plus optional legacy .07 u32 array).
bool ParseRtcHeaderPayload(const uint8_t* hdr, size_t hdrSize, bool legacy07, uint32_t* outNameCrc);

// Parses the 10-section Rtc_Z::Load body payload with strict 0-byte drift (`r.pos == r.size`).
bool ParseRtcPayload(const uint8_t* data, size_t size, RtcSequence* out);

// Loads all `WorldScene` nodes/cameras/omnis/userDefines and all `Rtc_Z` sequences from a `.DPC` archive.
bool LoadRtcSceneFromMemory(const uint8_t* data, size_t size, RtcScene* out);
bool LoadRtcSceneFromFile(const char* dpcPath, RtcScene* out);

// Evaluates cutscene sequence `rtcIndex` at `timeSec` (handling `msgId == 0x30` camera cuts, hierarchical
// `nodeBindings` + `RtcAgentTrack` TRS animation, target-node look-at, and `RtcCameraTrack` roll/FOV/near/far).
bool EvaluateRtcCamera(const RtcScene& scene, uint32_t rtcIndex, float timeSec, RtcCameraPose* out);

// World matrix of one node of the sequence at a time: its chain of `nodeBindings` with the agents' tracks applied.
bool EvaluateRtcNodeWorld(const RtcScene& scene, uint32_t rtcIndex, uint32_t nodeNameCrc, float timeSec, Mat4* out);

// Applies an evaluated `RtcCameraPose` (with optional `worldOffset` added to `eye` and `target`) into `outCam`,
// rebuilding `cameraWorldMatrix`, `viewMatrix`, `projMatrix`, and `engineView` for `PopulateViewportForRenderer`.
void ApplyRtcPoseToChaseCamera(const RtcCameraPose& pose, const Vec3f* worldOffset, ChaseCameraState* outCam);

// ---------------------------------------------------------------------------------------------------------
// 4. Live In-Game `Rtc_Z` Cutscene Player (`RtcCutscenePlayer`)
// ---------------------------------------------------------------------------------------------------------

enum class RtcCutsceneKind : uint8_t
{
    None            = 0,
    Intro           = 1,
    HubUnlock       = 2,
    HeliportAirlift = 4,
    // The flight over the start before the countdown (race state 3, 0x006328C0): TELEPORT_HELICO at the player's place
    // on the grid, turned to its heading. No bars, no stand-in sweep: without the file there is no flight.
    RaceStart       = 5,
    VictoryPodium   = 6,
};

struct RtcCutsceneOutput
{
    bool active          = false;
    bool usedRtcScene    = false;
    bool finished        = false;
    bool skippable       = true;
    RtcCutsceneKind kind = RtcCutsceneKind::None;
    float timeSec        = 0.0f;
    float durationSec    = 0.0f;
    float letterboxRatio = 0.0f; // 0.0 = none, ~0.12 = cinematic 2.35:1 bars
    Vec3f eye            = {0.0f, 3.0f, -8.0f};
    Vec3f target         = {0.0f, 1.0f, 0.0f};
    Vec3f up             = {0.0f, 1.0f, 0.0f};
    float fovDeg         = 60.0f;
    uint32_t cutIndex    = 0u;
};

struct RtcCutscenePlayer
{
    RtcCutsceneKind kind   = RtcCutsceneKind::None;
    bool active            = false;
    bool finished          = false;
    bool skippable         = true;
    bool hasLoadedScene    = false;
    uint32_t sequenceIndex = 0u;
    float timeSec          = 0.0f;
    float durationSec      = 6.0f;
    float letterboxRatio   = 0.12f;
    Vec3f anchorPos        = {0.0f, 0.0f, 0.0f};
    float anchorYawRad     = 0.0f;
    RtcScene scene;
    RtcCutsceneOutput lastOutput;
};

// Starts playback using a pre-loaded RtcScene, an on-disk `rtcDpcPath`, or a smooth procedural
// panoramic sweep anchored at `anchorPos` when the requested RTC/*.DPC is not staged.
bool StartRtcCutscene(RtcCutscenePlayer* player,
                      RtcCutsceneKind kind,
                      const Vec3f& anchorPos,
                      float anchorYawRad = 0.0f,
                      const char* rtcDpcPath = nullptr,
                      const RtcScene* preloadedScene = nullptr,
                      uint32_t sequenceIndex = 0u,
                      float fallbackDurationSec = 0.0f);

// Advances cutscene playback by `dt`, evaluating either the loaded RtcScene or procedural sweep.
bool StepRtcCutscene(RtcCutscenePlayer* player, float dt, RtcCutsceneOutput* outOutput = nullptr);

// Skips immediately to the end of the cutscene if `player->skippable`. Returns true if skipped.
bool SkipRtcCutscene(RtcCutscenePlayer* player);

void StopRtcCutscene(RtcCutscenePlayer* player);

} // namespace fuelgx
