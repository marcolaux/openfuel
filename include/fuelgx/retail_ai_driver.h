// fuelgx/retail_ai_driver.h
//
// The computer drivers of a retail race. A driver does not operate a vehicle: it moves a point along the course (speed
// plan 0x00616ED0, racing line 0x0061ACB0, motion 0x0061E080, ground contact 0x0061BE00, heading 0x0061C4B0). The
// vehicle is drawn at that pose; only the few nearest to the player run the full simulation and chase it
// (FollowRetailTarget in retail_vehicle_dynamics.h).
//
// World convention as in retail_vehicle_dynamics.h; lateral offsets along a path are > 0 to the right.
#pragma once

#include <stdint.h>

namespace fuelgx
{

constexpr int kRetailAiMaxPathPoints = 32;
constexpr int kRetailAiMaxCurves = 30;
constexpr float kRetailAiPathAhead = 200.0f;  // The driver sees this much of its path ...
constexpr float kRetailAiPathSpacing = 10.0f; // ... as points this far apart

// What a driver is supposed to do in the race; decides its schedule and how much it waits for the player.
enum class RetailAiRole : uint8_t
{
    Straggler = 0,
    Pack = 1,
    Chaser = 2,  // Starts at the back, drives the target time
    Scripted = 3,
    Steady = 4,  // Ignores the player
};

// Role and share of the `index`-th driver of `count` (index 0 starts last), 0x00620E30.
RetailAiRole RetailAiRoleFor(int index, int count, float* share);

// Performance of one vehicle: VehiclePP 619/620, 623/624 and 626.
struct RetailAiVehicleData
{
    float topSpeedRoadKmh = 160.0f, topSpeedOffRoadKmh = 120.0f;
    float timeTo100Road = 5.0f, timeTo100OffRoad = 6.0f; // Seconds
    float climbAngleDeg = 45.0f;
    float radius = 2.0f;    // Around its collision boxes, seen from above (0x005CA7A0)
    float halfWidth = 1.3f; // Of them, 0x0061C850; 1.3 until the vehicle is known (0x00617980)
    bool bike = false;
    bool drivesOnWater = false; // The hovercraft
};

struct RetailAiPathPoint
{
    float x, z;
    float left, right; // Lateral limits: < 0, > 0
    float dirX, dirZ;  // To the next point
    float length, start; // Of the piece to the next point; distance from the first point
};

// The next stretch of the course, first point at or just behind the vehicle.
struct RetailAiPath
{
    RetailAiPathPoint points[kRetailAiMaxPathPoints] = {};
    int pieces = 0; // points[pieces] is the end point
};
// Adds a point; directions and lengths follow from the next call.
void AppendRetailAiPath(RetailAiPath* path, float x, float z, float halfWidth);
// Piece of the path beside `x, z`, how far to its side and how far from the first point. -1 off either end.
// `reached` is the furthest found so far, 0 on a new path.
int LocateOnRetailAiPath(const RetailAiPath& path, float x, float z, float* reached, float* lateral, float* along);

// A box of the ones the game stores with its objects, in the world
struct RetailAiBox
{
    float x = 0.0f, z = 0.0f;
    float axis[3][2] = {{1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 1.0f}}; // x and z of the three axes
    float half[3] = {};
    float radius = 0.0f; // Of all of it
    uint32_t flags = 0;  // DpcCollisionBox::flags
};

enum class RetailAiBlockKind : uint8_t
{
    Object = 0,  // Go round it
    Passage = 2, // Go through it ...
    Gap = 3,     // ... or prefer to
    Vehicle = 4,
};

// Lateral stretch of one piece of a path
struct RetailAiBlock
{
    float from, to;
    float start, end; // From the first point of the path
    RetailAiBlockKind kind;
    uint8_t piece;
};

constexpr int kRetailAiMaxBlocks = 128;

constexpr float kRetailAiObjectMargin = 2.0f;
constexpr uint32_t kRetailAiBoxPassage = 0x04000000u; // RetailAiBox::flags

struct RetailAiBlocks // By `start`
{
    int count = 0;
    RetailAiBlock list[kRetailAiMaxBlocks];
};

// Adds the parts of the path that `box` takes, wider by `margin` and half the vehicle's width (0x00619D70,
// 0x006189B0). Boxes with flag 0x04000000 show the way instead: `passage` tells whether it is this one or any gap will do.
void BlockRetailAiPath(const RetailAiPath& path, const RetailAiBox& box, RetailAiBlockKind kind, float margin,
                       float halfWidth, bool passage, RetailAiBlocks* blocks);

struct RetailAiObstacle // Another vehicle
{
    float position[3], velocity[3];
    float radius;
    bool isPlayer;
    int boxCount;
    RetailAiBox boxes[2];
};

struct RetailAiCurve
{
    float x, z, angleDeg, length;
};

struct RetailAiGround
{
    void* user = nullptr;
    void (*sample)(void* user, float x, float y, float z, float* height, float normal[3]) = nullptr;
};

struct RetailAiRace
{
    float clock = 0.0f;             // Seconds since the start
    float playerPosition[3] = {}, playerSpeed = 0.0f; // m/s
    float playerRemaining = 0.0f;   // Metres to the finish
    const RetailAiVehicleData* player = nullptr;
};

struct RetailAiDriver
{
    // Speed plan
    RetailAiRole role = RetailAiRole::Pack;
    float startAccel = 20.0f;       // m/s2
    float plannedTime = 1.0f;       // For the whole course, corrected on the way
    float firstPlan = 1.0f;
    float waitRate = 1.25f, waitDepth = 0.1f; // How the driver holds back near the player
    float inverseCourse = -1.0f;    // 1 / metres at the first step
    float hurry = 1.0f;             // 1.1 while behind schedule
    float lateness = 0.0f;          // Seconds behind (> 0) or ahead of the plan
    float planTimer = 0.0f, drivingTime = 0.0f;
    bool wantsShortCuts = false; // Instead of the way without them
    float speedLimit = 0.0f, accel = 0.0f;

    // Pose
    float position[3] = {}, lastPosition[3] = {}; // On the ground, between the wheels
    float direction[3] = {0.0f, 0.0f, 1.0f};
    float velocity[3] = {};
    float orientation[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float lean[3] = {}, leanRate[3] = {}; // Pitch, roll, yaw in degrees, only while not simulated
    float normal[3] = {0.0f, 1.0f, 0.0f};
    bool airborne = false;
    float aim[3] = {};
    bool lineFound = false; // `aim` and `curves` come from the path

    // Of the vehicle itself, by finite differences
    float seenPosition[3] = {}, seenVelocity[3] = {}, seenAccel[3] = {};
    float seenDt = 1000.0f;

    RetailAiCurve curves[kRetailAiMaxCurves] = {};
    int curveCount = 0;
    float followLimit = 0.0f, followHold = -1.0f; // Speed of the vehicle ahead, seconds it stays valid
    int piece = -1;      // Of the path
    float lateral = 0.0f, along = 0.0f;
    float reached = 0.0f; // Furthest `along` on this path; 0 for a new one

    // Not getting anywhere
    float stillTime = -1.0f, reverseTime = 0.0f;
    bool reversing = false;
    bool lifted = false;      // The tornado has it, or had it and it has not come down yet
    bool inStorm = false;     // Within the tornado's radius in the last step
    bool resetWanted = false; // Stuck for 4 s: the owner should put the vehicle back on the course
};

// `row` counts from the front of the grid; `difficulty` 0 = hardest .. 2; `courseTime` the target time in seconds.
void InitRetailAiDriver(RetailAiDriver* driver, const float position[3], float yaw, RetailAiRole role, float share,
                        int row, float courseTime, int difficulty);

struct RetailAiStep
{
    const RetailAiVehicleData* vehicle = nullptr;
    const RetailAiPath* path = nullptr;
    const RetailAiBlocks* blocks = nullptr; // Objects on `path`, found when it was new
    const RetailAiObstacle* obstacles = nullptr;
    int obstacleCount = 0;
    float remaining = 0.0f;         // Metres to the finish
    int rank = 0;                   // In the race, 0 = first
    float unpaved = 1.0f;           // 0 on tarmac .. 1 off road, below the driver
    bool simulated = false;         // The vehicle runs the full simulation ...
    float vehiclePosition[3] = {}, vehicleVelocity[3] = {}; // ... and is here
    bool finished = false;          // Rolls out
    float storm[3] = {}, stormRadius = 0.0f; // Foot of the tornado; radius 0: there is none
    bool planLine = true;           // false keeps the racing line of the last step, for vehicles far away
};

// Advances the driver's pose by `dt`.
void StepRetailAiDriver(RetailAiDriver* driver, const RetailAiRace& race, const RetailAiStep& step,
                        const RetailAiGround& ground, float dt);

// Puts the driver down on the course at rest.
void PlaceRetailAiDriver(RetailAiDriver* driver, const float position[3], float yaw);

// Orientation including the lean of a vehicle that is not simulated.
void RetailAiBodyOrientation(const RetailAiDriver& driver, float out[4]);

// Orientation of a vehicle standing on ground with `normal` and heading along `direction` (unit, level).
void RetailPoseOnGround(const float normal[3], const float direction[3], float out[4]);

// ---------------------------------------------------------------------------------------------------------
// Which computer vehicles run the full simulation (0x005CB6F0, 0x005D3300)
// ---------------------------------------------------------------------------------------------------------
constexpr int kRetailSimulatedVehicles = 4;

// `rank` orders the computer vehicles by `distance`, which counts five times outside the view.
inline bool RetailVehicleSimulated(bool simulated, int rank, float distance)
{
    return rank < kRetailSimulatedVehicles && distance <= (simulated ? 165.0f : 150.0f);
}

} // namespace fuelgx
