// fuelgx/retail_camera.h
//
// The player camera of retail FUEL (`CameraMove_G::Update` 0x00412E80, vehicle views 0x0040A160): hood, far and near
// view with the original lag, slope look, stick look, collision, shake and field of view. The tuning values come from
// the vehicle's `VehiclePP` block (numbers 404..406 and 407 + 33 * (view - 1)). See docs/RETAIL_CAMERA.md.
//
// World convention: +X east, +Y up, +Z south; body axes X left, Y up, Z forward. Metres, seconds, radians unless noted.
#pragma once

#include <stdint.h>

namespace fuelgx
{

// The views a player can select, with the numbers of the original. The button steps Hood -> Far -> Near -> Hood.
enum class RetailCameraView : uint8_t
{
    Hood = 1,
    Far  = 4,
    Near = 5, // Selected when a game starts
};

RetailCameraView NextRetailCameraView(RetailCameraView view);

// Vertical field of view for the original's angle, which is the horizontal one of a 4:3 picture. Both in degrees.
float RetailVerticalFovDeg(float horizontalFov43Deg);

// What the camera reads from the vehicle each frame, after the vehicle step.
struct RetailCameraVehicle
{
    float orientation[4] = {0.0f, 0.0f, 0.0f, 1.0f}; // x y z w
    float position[3] = {};        // Centre of mass
    float velocity[3] = {};
    float angularVelocity[3] = {}; // World
    float frameAccel[3] = {};      // Velocity change over the frame
    int gear = 0;                  // < 0 reverse
    bool sliding = false;          // The tyres are past their grip limit
    bool wheelContact = true;      // At least one wheel on the ground
    bool boost = false;            // Widens the view
    float airTime = 0.0f;
    float height = 0.0f;           // Centre of mass above the ground
    float surfaceBump = 0.0f;      // Largest RetailWheelSurface::bumpHeight under the wheels
};

struct RetailCameraContact
{
    float point[3];
    float normal[3]; // Out of the object
    float distance;  // From the centre of the sphere to `point`
};

struct RetailCameraWorld
{
    void* user = nullptr;
    // Height of the terrain or the water at x, z, or of a solid object between it and `position` (then *onObject = true). The
    // player's own vehicle does not count.
    float (*groundHeight)(void* user, const float position[3], bool* onObject) = nullptr;
    // Contacts of a sphere with solid objects of more than 1 m3; returns how many were written. Optional.
    int (*contacts)(void* user, const float centre[3], float radius, RetailCameraContact* out, int maxContacts) = nullptr;
};

struct RetailCameraState
{
    RetailCameraView view = RetailCameraView::Near;
    bool snap = true; // Next step starts from the rest position: set it after a reset, a teleport or a cut

    // Result, world space
    float eye[3] = {};
    float target[3] = {};
    float rollRad = 0.0f;
    float fov43Deg = 77.0f; // See RetailVerticalFovDeg
    float nearZ = 1.0f;
    float farZ = 50000.0f;

    // Internal, offsets in the original object
    RetailCameraView lastView = RetailCameraView::Near; // +0x198C
    float relArm[3] = {};                              // +0x174, smoothed eye - target
    float arm[3] = {};                                 // +0x1828, from the pivot to the eye
    float upOffset[3] = {};                            // +0x1834
    float stick[2] = {};                               // +0x1904, smoothed
    float holdTime = 0.0f;                             // +0x18DC, keeps the view turned after stick input
    float follow = 1.0f;                               // +0x18E8, 0 while the player looks around
    float trail = 1.0f;                                // +0x18E4
    float pull = 1.0f;                                 // +0x18EC
    bool keepLength = false;                           // +0x1980
    bool pitchFollow = true;                           // +0x197D
    bool hardArm = false;                              // +0x197F
    float limitUp = 0.0f, limitDown = 0.0f;            // +0x1934, +0x1930
    bool forward = true;                               // +0x18B4, false once driving backwards
    float lastFlatForward[3] = {0.0f, 0.0f, 1.0f};     // +0x18A8
    float leanRoll = 0.0f, leanPitch = 0.0f, leanSide = 0.0f, leanUp = 0.0f, leanFore = 0.0f, yawLag = 0.0f;
    bool airborne = false, landing = false;            // +0x350
    float landingTime = 0.0f, landingHeight = 0.0f, landingDip = 0.0f;
    bool hasClearance = false;
    float clearance = 0.0f;                            // 0x00A26B20
    float shakeTimer = 0.2f, shakeVelocity[3] = {}, shake[3] = {};      // +0x18BC, +0x1810
    float hoodUp[3] = {}, hoodOffset[3] = {}, hoodVelocity[3] = {};     // +0x1998
    float sphere[3] = {};                              // +0x1894, collision sphere
    float sphereTime = 0.0f;                           // +0x18C0
    float push[3] = {}, smoothPush[3] = {};            // +0x187C, +0x1864
    uint32_t randomState = 0x2F6E2B1u;
};

// Camera stick axis -1..1 to the value the camera turns with (0x00414DD0): nothing up to half way, then the rest.
float RetailLookAxis(float stick);

// `params` holds the VehiclePP values by number (kRetailVehicleParamCount). `lookX` > 0 turns the view to the right,
// `lookY` > 0 raises the camera (stick down); both from RetailLookAxis.
void StepRetailCamera(RetailCameraState* state, const float* params, const RetailCameraVehicle& vehicle,
                      const RetailCameraWorld& world, float lookX, float lookY, float dt);

} // namespace fuelgx
