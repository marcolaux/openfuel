#pragma once
// The original's tutorial pop-ups (builder 0x0056D900, "show" 0x0056E420): each of the 16 comes once per profile and has one
// to four pages, shown on the page "tutorial" of InterfacesInfosPacked.tsc. See docs/MENUS.md, "Tutorial pop-ups".

#include "fuelgx/ai_traffic.h"
#include "fuelgx/compass_marks.h"
#include "fuelgx/menu_screens.h"
#include "fuelgx/vita_platform.h"

#include <cstdint>
#include <string>

#ifdef __vita__
#include "fuelgx/menu_draw.h"
#include "fuelgx/menu_script.h"
#endif

namespace fuelgx
{

struct PlayerProfileSave;

// The original's numbers; bit n of PlayerProfileSave::tutorialsSeen is type n.
enum class Tutorial : uint8_t
{
    FreeRide,
    Challenge,
    Livery,
    VistaPoint,
    DopplerTruck,
    Maverick,
    FuelDrum,
    VistaDoppler,
    ChallengeDoppler,
    LiveryDoppler,
    MaverickCaught,
    StartEngines,
    Garage,
    Map,
    BackOnTrack,
    SmartGps,
    Count,
};

struct TutorialDef
{
    int32_t title; // numbers of the text table
    uint8_t pages;
    int32_t page[4];
    const char* icon; // material of the round picture
};

const TutorialDef& TutorialInfo(Tutorial t);
// Which one the capture of a marked vehicle shows; Count: none.
Tutorial TutorialForCapture(HubSpecialVehicleKind kind);

// What waits to be shown, in the order it was asked for.
class Tutorials
{
public:
    bool enabled = false; // off for measurements and play lists, which pop-ups would stop

    // Nothing happens while off, or for one that was seen or already waits.
    bool Request(Tutorial t, uint32_t seen);
    // The pop-ups of the camp menu (START YOUR ENGINES), the garage and the map, asked for while their page is up.
    void OnMenu(const MenuScreens& menu, uint32_t seen);
    // Challenge, livery, vista point, Doppler truck and Maverick the first time one comes onto the compass (0x004C0260).
    void OnCompass(const CompassSeen& on, uint32_t seen);
    // Asks for what the profile has newly found since the last call: livery, vista point, fuel drum, Maverick.
    // The first call only notes what is there.
    void Watch(const PlayerProfileSave& profile);

    bool open() const { return count_ != 0u; }
    Tutorial current() const { return queue_[0]; }
    uint32_t page() const { return page_; }
    // The next page, or the next pop-up. True: one was read to its end and `seen` has its bit now.
    bool Advance(uint32_t* seen);

    // Takes the input while a pop-up is `visible` (the accept button turns the page), and after that until the button is let
    // go: `pad` is cleared. True while it does. `finished`: as Advance.
    bool Step(platform::PadState* pad, bool visible, uint32_t* seen, bool* finished);

private:
    static constexpr uint32_t kCount = static_cast<uint32_t>(Tutorial::Count);
    Tutorial queue_[kCount] = {};
    uint32_t count_ = 0u, page_ = 0u;
    uint32_t found_[4] = {};
    bool watching_ = false, swallow_ = false;
};

#ifdef __vita__

class TutorialPopup
{
public:
    // Draws the current page into the running frame. The first call reads the page and the button symbols.
    void Draw(const Tutorials& t, MenuScript* script, const char* (*text)(void*, int32_t), void* user, Renderer* r,
              const SharedArchiveCatalog* catalog, const dpc::LoadedFont* small, const dpc::LoadedFont* big,
              const EngineMaterial* solid);
    // Frees the textures; the GPU must be done with the last frame.
    void Release();
    // What "STR_RESPAWN" in a text shows: the button the player has for it.
    void SetRespawnText(const std::string& text) { respawn_ = text; shown_ = -1; }
    bool loaded() const { return shown_ >= 0; }

private:
    std::string respawn_;
    MenuDraw draw_;
    MenuLayout layout_;
    MenuPage page_;
    std::vector<MenuQuad> quads_;
    int32_t shown_ = -1; // type and page of page_
    bool ready_ = false;
};

#endif // __vita__

} // namespace fuelgx
