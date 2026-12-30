#pragma once
// The notices of free ride on the game's own panels: spotted, found, truck caught, fuel drum (queue 0x004B05C0, stepped by
// 0x004AFB20, pages filled by 0x004AFBE0, 0x004AFC70 and 0x004AFD80). See docs/MENUS.md, "Compass, finds and notices".

#include "fuelgx/ai_traffic.h"
#include "fuelgx/menu_script.h"

#include <cstdint>
#include <vector>

#ifdef __vita__
#include "fuelgx/menu_draw.h"
#endif

namespace fuelgx
{

enum class FindNotice : uint8_t
{
    ChallengeSpotted,
    LiverySpotted,
    VistaSpotted,
    LiveryFound, // text: name of the vehicle
    VistaFound,
    MaverickCaught, // text: name of the vehicle
    LiveryTruck,
    VistaTruck,
    ChallengeTruck,
    Fuel,     // values: won, now
    Trophy,   // the port's own, in the same look; text and second line
    Count,
};

struct FindNoticeEntry
{
    FindNotice kind = FindNotice::Count;
    uint32_t won = 0u, total = 0u;
    char text[64] = {};
    char second[64] = {};
};

FindNoticeEntry MakeFindNotice(FindNotice kind, const char* text = nullptr, const char* second = nullptr);
FindNoticeEntry MakeFuelNotice(uint32_t won, uint32_t total);
// The notice of a truck or Maverick caught.
FindNoticeEntry MakeCaughtNotice(HubSpecialVehicleKind kind, const char* vehicleName);

// One after the other, each for 5 s. No allocation.
class FindNotices
{
public:
    static constexpr float kSeconds = 5.0f;
    static constexpr uint32_t kWaiting = 16u; // more than that are dropped

    void Queue(const FindNoticeEntry& notice);
    // A caught truck does not wait: it takes the place of the one that is up (0x004AFA70).
    void ShowNow(const FindNoticeEntry& notice);
    void Step(float dt);
    void Clear() { count_ = 0u; }

    const FindNoticeEntry* current() const { return count_ ? &entries_[0] : nullptr; }
    uint32_t waiting() const { return count_ > 1u ? count_ - 1u : 0u; }
    // 0x004AFE00: half a second in, half a second out.
    float alpha() const;
    uint32_t serial() const { return serial_; } // another one for every notice that comes up

private:
    FindNoticeEntry entries_[kWaiting + 1u];
    uint32_t count_ = 0u, serial_ = 0u;
    float left_ = 0.0f;
};

const char* FindNoticePage(FindNotice kind); // of InterfacesInfosPacked.tsc
// The page as it is kept: without the items the script hides, with the picture of the port's own notices.
void PrepareFindNoticePage(FindNotice kind, MenuPage* page);
// Puts the words and numbers of a notice into its page. `text` gives the game's text of a number.
void SetFindNoticePage(const FindNoticeEntry& notice, const char* (*text)(void*, int32_t), void* user, MenuPage* page);

#ifdef __vita__

class FindNoticePanel
{
public:
    // Reads all pages and pictures: nothing is left to load while riding.
    bool Load(MenuScript* script, const char* (*text)(void*, int32_t), void* user, Renderer* r,
              const SharedArchiveCatalog* catalog, const dpc::LoadedFont* small, const dpc::LoadedFont* big,
              const EngineMaterial* solid);
    // Draws into the running frame. The quads are built once per notice.
    void Draw(const FindNotices& notices);
    uint32_t textureBytes() const { return draw_.stats().textureBytes; }
    uint32_t micros() const { return micros_; }         // of the last Draw
    uint32_t peakMicros() const { return peakMicros_; } // with the building of a notice

private:
    struct Quad
    {
        MenuQuadSource source;
        uint32_t id;
        QuadCorner corner[4];
    };
    MenuDraw draw_;
    MenuLayout layout_;
    MenuPage pages_[static_cast<size_t>(FindNotice::Count)];
    std::vector<MenuQuad> built_;
    std::vector<Quad> quads_;
    std::vector<QuadCorner> run_;
    uint32_t shown_ = 0u, micros_ = 0u, peakMicros_ = 0u;
    bool ready_ = false;
};

#endif // __vita__

} // namespace fuelgx
