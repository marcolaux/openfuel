// fuelgx/pilot_motion.h
//
// What the driver does: which animations of DATAS/PILOT.DPC play, and how strongly. The rules are the original's
// (0x005D46B0 and its helpers; docs/VEHICLE_EFFECTS.md). A driver has 47 states with one animation each (0x005D6950).
// State 0, sitting still, always plays; two more layers blend others over it: leaning into a turn, tucking in at top
// speed, standing up on rough ground, tricks in the air. A gesture plays once and takes a layer until it ends.
#pragma once

#include <stdint.h>

#include <vector>

#include "fuelgx/pilot_pose.h"

namespace fuelgx
{

enum PilotState : int8_t
{
    kPilotFree        = -1,
    kPilotIdle        = 0,
    kPilotFront       = 1,
    kPilotBack        = 2,
    kPilotRight       = 3,
    kPilotLeft        = 4,
    kPilotDriftRight  = 5,
    kPilotDriftLeft   = 6,
    kPilotReverse     = 7,
    kPilotStand0      = 8,  // Waiting with the engine running
    kPilotStopToWait  = 9,
    kPilotStand1      = 10, // 10..12
    kPilotJump        = 13,
    kPilotTrick1      = 14, // 14..16
    kPilotJumpRight   = 17,
    kPilotJumpLeft    = 18,
    kPilotJumpFront   = 19,
    kPilotJumpBack    = 20,
    kPilotPassedRight = 21, // 21..24: overtook somebody on the right
    kPilotPassedLeft  = 25,
    kPilotAngryRight  = 29, // 29..32: overtaken by somebody on the right
    kPilotAngryLeft   = 33,
    kPilotWin         = 37, // 37 first, 38 second, 39 third, 40 the rest
    kPilotRightSpeed  = 41,
    kPilotLeftSpeed   = 42,
    kPilotOffroad     = 43,
    kPilotTuck        = 44,
    kPilotLand        = 45,
    kPilotImpact      = 46,
    kPilotStateCount  = 47,
};

// Name of the animation of a state, "PILOT_<class><suffix>" (0x005D69B0..0x005D7850); 0 without a driver.
uint32_t PilotClipName(DriverClass cls, int state);

// Clip 17 in the map of the Lod_Z IT_PILOT_SKIN: the driver standing in the garage (0x004D04D0). Its name is not known.
constexpr uint32_t kPilotStandingClipName = 0xBE7C5AFDu;

// The animations of the drivers, each kept once.
class PilotClipSet
{
public:
    PilotClipSet();
    // Where to load the Animation_Z record of this name; null when no driver uses it. Valid until the next call.
    PilotClip* Add(uint32_t nameCrc);
    // Null when the archive had none.
    const PilotClip* Find(DriverClass cls, int state) const;
    size_t count() const { return clips_.size(); }
    size_t bytes() const;

    PilotClip standing;

private:
    uint32_t names_[kDriverClassCount][kPilotStateCount] = {};
    int16_t index_[kDriverClassCount][kPilotStateCount];
    std::vector<PilotClip> clips_;
};

enum class PilotRace : uint8_t { Driving, Countdown, Over };

struct PilotMotionInput
{
    float dt = 0.0f;
    PilotRace race = PilotRace::Driving;
    bool player = false;
    float steer = 0.0f;        // -1..1, > 0 right, as the driver's input; 0 for a dead vehicle
    float lean = 0.0f;         // -1..1, > 0 forward
    bool pedal = false;        // Throttle or brake pressed
    bool reversing = false;
    bool wheelContact = true;  // Any wheel
    float airTime = 0.0f;      // Of the simulation
    float speed = 0.0f;        // m/s
    float climbSpeed = 0.0f;   // m/s, up
    float sideSpeed = 0.0f;    // m/s, towards the vehicle's left
    float topSpeedKmh = 0.0f;  // VehiclePP 619
    float hitSpeed = 0.0f;     // m/s, level part of the hit since the last step
    float roughness = 0.0f;    // Mean bump amplitude of the ground under the wheels
    bool rearSliding = false;  // The rear tyres are past their limit (0x0052F100)
};

struct PilotFall;

struct PilotMotion
{
    const PilotFall* fall = nullptr; // Has fallen off: drawn as that says (pilot_fall.h)
    DriverClass cls = DriverClass::None;
    int8_t state[3] = {kPilotIdle, kPilotFree, kPilotFree}; // Of the layers
    float weight[3] = {1.0f, 0.0f, 0.0f};
    float time[3] = {};
    int8_t gesture = kPilotFree;     // Plays once
    int8_t lastGesture = kPilotFree;
    int8_t waiting = kPilotFree;     // Its layer fades out for a more important one
    float gestureTime = -1.0f;       // Left of the gesture; -1 = not started
    float timer = 0.0f;
    float noContactTime = 0.0f;
    float seenHit = 0.0f;            // RetailVehicleDynamics::hitSlide of the last hit
    bool trick = false;              // Did one in this jump
    bool landing = false;            // Will show the landing
    uint8_t phase = 4u;              // 0..3 standing: engine running, foot down, waiting, ready; 4 driving
    uint32_t randomState = 0x2F6E2B1u;

    // Upper body of riders, evaluated with the pose (0x005D5800)
    bool levelChest = false;         // Holds itself upright instead of leaning with the vehicle
    bool chestFree = false;          // Follows the animation as it is
    float chestRate = 1.1f;
    float chestDt = 0.0f;            // Since the last pose
    bool chestKnown = false;
    float chest[4] = {0.0f, 0.0f, 0.0f, 1.0f};
};

// For a vehicle that is placed anew.
void ResetPilotMotion(PilotMotion* motion, DriverClass cls);

// One step of 0x005D46B0. `clips` may be null (all animations have no length then).
void StepPilotMotion(PilotMotion* motion, const PilotClipSet* clips, const PilotMotionInput& input);

// Starts one of `count` gestures from `first` on, not the one before again (0x005D5C10). Returns its number.
int StartPilotGesture(PilotMotion* motion, int first, int count);

// The driver's rank changed because of a vehicle within 25 m, on its right side or left (0x005C2370).
void PilotRankGesture(PilotMotion* motion, bool gained, bool rightSide);

// End of the race; `rank` counts from 0 (0x0062F770).
void PilotFinishGesture(PilotMotion* motion, int rank);

// Layers from bottom to top (0x005D42A0) for EvalPilotPose. Returns how many of `out[3]` it wrote.
uint32_t PilotLayers(const PilotMotion& motion, const PilotClipSet& clips, PilotLayer out[3]);

} // namespace fuelgx
