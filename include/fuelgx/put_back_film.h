#pragma once

// The transition while a vehicle is put back onto the track (RTC/TR_DEATH.DPC, begun by 0x0052F370): the letters of the
// logo, a black sheet and splashes of dirt fly in from behind the camera and cover the picture, the vehicle is moved behind
// them, and they fly out again. While the new place loads the game stands still. See docs/VEHICLE_DYNAMICS.md.

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/sound_bank.h"

namespace fuelgx {

// Which moment of the film is seen, and when the world stands still.
class PutBackClock
{
public:
    static constexpr float kLoopStart = 1.0f, kLoopEnd = 1.5f; // messages 0x0C and 0x0D (0x00729B30)
    static constexpr float kQuietTime = 0.5f;                  // so long nothing may have been loading (0x0053C770)
    static constexpr float kOutStart = 1.51f;                  // the end of the loop and 0.01 (0x005385A0)
    static constexpr float kHudAt = 1.533f;                    // message 0x10C, the display is back
    static constexpr float kLongestWait = 6.0f;                // the port's own: a place that never gets complete

    // Once a picture, before the world's steps. True: the world stands still in this picture.
    bool Hold(const VehicleRecovery& recovery, float dt, bool loading);
    // After a step of the world: it was the one that moved the vehicle, no further one in this picture.
    bool Stops(const VehicleRecovery& recovery) const;
    // The film's time, below 0 when there is none.
    float Time(const VehicleRecovery& recovery) const;
    float waited() const { return waited_; }

private:
    bool Waits(const VehicleRecovery& recovery) const;
    float waited_ = 0.0f; // since the vehicle was moved
    float quiet_ = 0.0f;  // since something was loading
    bool released_ = false;
};

// The film's sound (message 0x24 at 0 s).
constexpr uint32_t kPutBackSound = 0x031E4D34u;

// One of the objects of the film: a node of the sequence and the mesh it carries.
struct PutBackPart
{
    uint32_t nodeCrc = 0u, meshLink = 0u;
};
std::vector<PutBackPart> PutBackParts(const RtcScene& scene);

// A flat piece of the black sheet and of the soft shadow behind it: one triangle strip in the plane `y` of its mesh. The shadow is
// 18 copies of the sheet, one behind the other, each a tenth black, most of them over the whole picture.
struct PutBackLayer
{
    float y = 0.0f;
    std::vector<Vec2f> strip; // x and z of the mesh
};
// The layers of a draw whose triangles all lie in planes of equal y; none when one does not.
std::vector<PutBackLayer> PutBackLayers(const DpcMesh& mesh, const DpcDrawGroup& group);
// Alpha of layer `i` in 255ths. A tenth lies between 25 and 26: in turns, two layers let through 0.81 as they should.
uint8_t PutBackLayerAlpha(float opacity, uint32_t i);

#ifdef __vita__

// Loaded once and kept, as in the original (Levels.tsc, `AddRTC ALL RTC\TR_DEATH DONTSHUT`): it must be there at once.
struct GxmPutBackFilm
{
    RtcScene scene;
    GxmUploadedScene gpu;
    struct Draw
    {
        uint32_t submesh, nodeCrc;
        float opacity = 1.0f;
        std::vector<PutBackLayer> black; // drawn as these when not empty (`putbackflat`)
    };
    std::vector<Draw> draws; // three nodes carry the same splash
    int sound = -1; // sample of the bank
    bool built = false;
};

bool BuildGxmPutBackFilm(Renderer* r, GxmPutBackFilm* out, const char* archivePath, uint32_t handleBase);
void ReleaseGxmPutBackFilm(Renderer* r, GxmPutBackFilm* film);
// Over the finished picture, below the 2D. Changes the camera and the light of the renderer.
uint32_t DrawPutBackFilm(Renderer* r, const GxmPutBackFilm& film, float timeSec);

#endif // __vita__

} // namespace fuelgx
