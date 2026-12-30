#pragma once
// The original's menus inside the running game: script, texts, screens, drawing and the garage stage in one object. The
// game opens it, passes the pad on, carries out the events and calls Draw at the end of its own frame.

#ifdef __vita__

#include "fuelgx/menu_draw.h"
#include "fuelgx/menu_game_data.h"
#include "fuelgx/menu_screens.h"
#include "fuelgx/menu_stage.h"
#include "fuelgx/race_results.h"
#include "fuelgx/vita_platform.h"

#include <string>
#include <vector>

namespace fuelgx
{

class GameMenu
{
public:
    struct Cost // of the last frame, microseconds
    {
        uint32_t stepMicros = 0;
        uint32_t buildMicros = 0;
        uint32_t drawMicros = 0;
        uint32_t stageDraws = 0;
        uint32_t resultsMicros = 0; // of the page after a race, loading included
    };

    GameMenu() : screens_(&script_, &TextOf, &texts_), results_(&script_, &TextOf, &texts_) {}

    // `dataRoot`: directory of the staged game data. The fonts and the solid material stay with the caller.
    bool Load(const char* dataRoot, Renderer* r, const SharedArchiveCatalog* catalog, const dpc::LoadedFont* small,
              const dpc::LoadedFont* big, const EngineMaterial* solid);
    // The texts from another file. Every pointer into the old ones is dead after it: give the menu its data anew.
    bool SetTexts(const std::string& path);
    void SetTextFile(const std::string& path) { textFile_ = path; } // before Load;
    bool ready() const { return ready_; }

    void Open(MenuGameData&& data);
    void Close(Renderer* r);
    bool isOpen() const { return screens_.isOpen(); }
    // New data for the screen that is open (after a purchase and so on).
    void Update(MenuGameData&& data);

    MenuEvent Step(const platform::PadState& pad, float dt);
    // Vehicle and driver beside the menu. `loadNow`: do not wait until the selection rests.
    void StepStage(const MenuStage::Context& c, float dt, bool loadNow = false);
    void Draw(const MenuStage::Context& c);

    // The pages after a race. They have the same fonts, materials and pad handling as the menus, which stay closed.
    // PrepareResults, while the race loads: reads everything that the pages of these results show (as it can come out: won, lost),
    // so that the finish and the turning of a page load nothing. It stays until CloseResults or the choice on the last page, for the
    // same race once more (`keepPictures`, RaceResultAction::Retry) longer: then only what is missing is read.
    void PrepareResults(const std::vector<RaceResultData>& results);
    void OpenResults(RaceResultData&& data);
    bool resultsOpen() const { return results_.isOpen(); }
    const RaceResults& results() const { return results_; }
    RaceResultAction StepResults(const platform::PadState& pad, float dt, bool filmRuns); // RaceResults::Step
    void DrawResults(float alpha = 1.0f); // `alpha`: of the page, which fades in over the game
    void CloseResults(bool keepPictures = false);

    MenuScreens& screens() { return screens_; }
    const MenuTexts& texts() const { return texts_; }
    // For pages drawn outside the menus (race display).
    MenuScript& script() { return script_; }
    static const char* TextOf(void* user, int32_t ttId) { return static_cast<const MenuTexts*>(user)->Get(ttId); }
    MenuTexts* textUser() { return &texts_; }
    const MenuDraw::Stats& drawStats() const { return draw_.stats(); }
    const MenuDraw::Stats& resultsStats() const { return resultsDraw_.stats(); }
    const MenuStage& stage() const { return stage_; }
    const Cost& cost() const { return cost_; }

private:
    uint32_t Keys(const platform::PadState& pad, float dt);
    // The black stripes above and below the 16:9 area, then everything is drawn.
    void Submit(MenuDraw* draw);

    MenuScript script_;
    MenuTexts texts_;
    std::string textFile_; // empty: trtext/tt01.pc of the data
    MenuScreens screens_;
    RaceResults results_;
    MenuLayout layout_;
    MenuDraw draw_;
    MenuDraw resultsDraw_; // its own, or the pause menu would free what the race keeps ready
    MenuStage stage_;
    std::vector<MenuQuad> quads_;
    std::vector<uint32_t> materials_;
    uint32_t revision_ = 0;
    uint32_t heldKeys_ = 0;
    float repeat_ = 0.0f;
    Cost cost_;
    bool ready_ = false;
};

} // namespace fuelgx

#endif // __vita__
