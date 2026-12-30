#pragma once
// The original's race display: the box with checkpoints / distance and time at the top left (pages MissionInfo*Race,
// filled by 0x004B4640) and the ranking list at the top right (page classement, filled by 0x004B95B0). Both pages come
// from InterfacesInfosPacked.tsc. See docs/MENUS.md, "Race display".

#include "fuelgx/menu_script.h"
#include "fuelgx/race_rtc.h"

#include <cstdint>
#include <vector>

#ifdef __vita__
#include "fuelgx/menu_draw.h"
#endif

namespace fuelgx
{

// Which page the box is, by the scenario of the race (table at 0x004B4BC0).
enum class RaceInfoPage : uint8_t
{
    AtoB,
    Checkpoint,
    Circuit,
    KnockOut,
    TimeTrial,
    TimeTrialCheckpoint,
    CatchIA,
    Helico,
    Count,
};

RaceInfoPage RaceInfoPageFor(uint32_t raceScenario);
const char* RaceInfoPageName(RaceInfoPage page);

struct RaceRankingRow
{
    uint32_t rank = 0u; // 0: the row is not shown
    bool player = false;
    int32_t metres = 0; // the player: still to go; the others: apart from the player
};

// The four rows: the leader, the one in front of the player, the player and the one behind (0x004B95B0). `metres` is what
// each rank still has to go, `count` the racers in the race.
void SelectRaceRankingRows(uint32_t playerRank, const float* metres, uint32_t count, RaceRankingRow out[4]);

struct RaceDisplayValues
{
    RaceInfoPage page = RaceInfoPage::Checkpoint;
    uint32_t top = 0u, topTotal = 0u;       // checkpoints, laps or targets
    uint32_t bottom = 0u, bottomTotal = 0u; // knock-out: opponents
    float metres = 0.0f;                    // to the finish
    float seconds = 0.0f;                   // raced, or left of a time limit
    bool lowTime = false;                   // less than 5 s left (0x004B4E00): the time turns red
    bool miles = false;
    bool info = true, ranking = false;      // the two HUD options
    RaceRankingRow rows[4];
    const char* names[4] = {};
};

// Texts as the original writes them.
void FormatRaceDistance(float metres, bool miles, char* out, size_t cap); // "%d.%03d km", texts 1315 / 1319
void FormatRaceTime(float seconds, char* out, size_t cap);                // "%02d:%02d:%02d:%02d", text 1313

// Puts the values into the two pages. `ranking` may be null.
void SetRaceDisplayPages(const RaceDisplayValues& v, MenuPage* info, MenuPage* ranking);

#ifdef __vita__

class RaceDisplay
{
public:
    bool Load(MenuScript* script, const char* (*text)(void*, int32_t), void* user, Renderer* r,
              const SharedArchiveCatalog* catalog, const dpc::LoadedFont* small, const dpc::LoadedFont* big,
              const EngineMaterial* solid);
    // Draws into the running frame. Every item's quads are kept: an item is built again only when its text or state
    // changed, texts are set every second picture only, scrolling names are shifted and cut, one draw per texture.
    void Draw(const RaceDisplayValues& v, float dt);
    // During the countdown: sets the texts and builds two items a picture, so the first picture of the race builds next
    // to nothing. Draws nothing, and the names do not start to run yet.
    void Prepare(const RaceDisplayValues& v);

    struct Cost // of the last frame
    {
        uint32_t micros = 0u;
        uint32_t quads = 0u;
        uint32_t draws = 0u;   // one per texture
        uint32_t rebuilt = 0u; // items built again
    };
    const Cost& cost() const { return cost_; }

private:
    struct Quad
    {
        uint32_t key; // source and id: one texture
        MenuQuadSource source;
        uint32_t id;
        bool translucent;
        QuadCorner corner[4];
    };
    struct Cache
    {
        std::vector<MenuQuad> base; // clipped items: unscrolled
        std::vector<Quad> quads;
        std::string text;
        uint32_t state = 0xFFFFFFFFu;
    };
    struct Page
    {
        MenuPage page;
        std::vector<Cache> items;
    };
    bool Open(const char* name, Page* out);
    // Builds the items whose text or state changed, at most `budget` of them; returns what is left of the budget.
    uint32_t BuildPage(Page* p, uint32_t budget);
    void UpdatePage(Page* p, float dt);
    void Keep(const std::vector<MenuQuad>& quads, std::vector<Quad>* out) const;
    void Submit(const Page* const* pages, size_t count);

    MenuScript* script_ = nullptr;
    MenuLayout layout_;
    MenuDraw draw_;
    Page info_[static_cast<size_t>(RaceInfoPage::Count)];
    Page ranking_;
    std::vector<uint32_t> materials_;
    std::vector<MenuQuad> scratch_;
    std::vector<QuadCorner> corners_;
    Cost cost_;
    uint32_t frame_ = 0u;
    int32_t shown_ = -1; // info page and switches of the last texts
    bool ready_ = false;
};

#endif // __vita__

} // namespace fuelgx
