#pragma once
// The vehicle or driver standing beside the menu of the garage: a small scene of its own on the finished picture, below the
// 2D menu (0x004D0DF0 vehicle, 0x004D04D0 driver). All numbers come from Param/pp001.tsc.

#include "fuelgx/pilot_vehicle_stream.h"
#include "fuelgx/retail_light.h"
#include "fuelgx/world_axes.h"

#include <cstddef>
#include <cstdint>

namespace fuelgx
{

// `PP <n> <value>` lines; the values here are those of the retail file.
struct MenuStageValues
{
    float lift = 0.15f;                          // 62
    float direct = 0.4f, sky = 0.6f;             // 64, 65: share of the light
    float vehicleFov = 1.65f;                    // 66, radians over a 4:3 width
    float vehicleSize = 0.6f;                    // 67: distance = radius / this
    float vehicleRect[4] = {0.4f, 1.0f, 0.0f, 0.9f}; // 68..71: x and y range on the screen
    float vehicleTilt = 0.35f;                   // 72
    float hour = 11.0f;                          // 63
    float driver[5][3] = {{0.03f, -0.67f, 0.38f}, {-0.12f, -0.51f, 0.6f}, {-0.2f, -0.175f, 0.8f}, // 300..314: head, chest,
                          {-0.18f, -0.51f, 0.7f}, {-0.3f, -0.3f, 1.2f}};                          // legs, skin, whole

    void Parse(const char* text, size_t size);
};

enum class MenuStageDriver : uint8_t
{
    Head,
    Chest,
    Legs,
    Skin,
    Whole,
};

// Camera of the stage: row-major camera-to-world and projection for a part of the screen.
struct MenuStageCamera
{
    Mat4 world;
    Mat4 projection;
};

// Share of the depth range the stage uses, from the near end.
constexpr float kMenuStageDepthShare = 0.05f;

// `offset`: place of the object's origin before the camera; `tilt`: how far the object leans towards it. The object itself
// stays upright at the origin of the world.
MenuStageCamera MakeMenuStageCamera(const Vec3f& offset, float tilt, float fovRad, const float rect[4], float screenW, float screenH);

// Step of the engine's follower (0x0040FB70): share of the way done in `dt`.
float MenuStageFollow(float rate, float dt);

#ifdef __vita__

struct MenuStageView
{
    enum class Kind : uint8_t
    {
        None,
        Vehicle,
        Driver,
    } kind = Kind::None;
    uint32_t vehicle = 0; // playable vehicle
    uint32_t livery = 0;
    uint32_t paint = 0;
    PilotOutfitDescriptor outfit;
    MenuStageDriver part = MenuStageDriver::Whole;
};

class MenuStage
{
public:
    static constexpr uint32_t kVehicleHandleBase = 0x3B000000u;
    static constexpr uint32_t kDriverHandleBase = 0x3B800000u;

    struct Context
    {
        Renderer* r = nullptr;
        const MultiCategoryVehicleBank* bank = nullptr;
        const PilotArchiveStreamer* pilots = nullptr;
        SharedEnvCubemap* env = nullptr;
        // Already loaded by the game; used when they are what is wanted.
        const GxmPlayerVehicleSlot* playerVehicle = nullptr;
        const PilotOutfitAsset* playerOutfit = nullptr;
        // The game's camera. The stage stands before it, because the shaders measure the air up to this point.
        Vec3f eye = {0.0f, 0.0f, 0.0f};
    };

    MenuStageValues values;

    // Loads what the view needs once the selection rests; everything is freed when `view` shows nothing.
    void Step(const Context& c, const MenuStageView& view, float dt, bool loadNow = false);
    // Call before the 2D menu is drawn. Leaves view, projection and light of the stage behind: the
    // caller sets its camera again.
    void Draw(const Context& c, uint32_t* outDraws);
    // The middle of what is shown, in pixels: half the size of its bounding sphere on the screen.
    void ScreenBox(float screenW, float screenH, int box[4]) const;
    void Release(Renderer* r);
    uint32_t bytes() const;
    uint32_t loads() const { return loads_; }
    uint32_t loadMicros() const { return loadMicros_; }

private:
    const GxmPlayerVehicleSlot* Vehicle(const Context& c) const;
    const PilotOutfitAsset* Driver(const Context& c) const;

    MenuStageView view_;
    MenuStageView::Kind shown_ = MenuStageView::Kind::None;
    float rest_ = 0.0f, time_ = 0.0f;
    Vec3f offset_ = {0.0f, 0.0f, 0.0f};
    bool placed_ = false;
    bool failed_ = false;
    GxmPlayerVehicleSlot slot_;
    PilotOutfitAsset outfit_;
    uint32_t loads_ = 0, loadMicros_ = 0;
};

#endif // __vita__

} // namespace fuelgx
