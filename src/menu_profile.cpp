// The PROFILE tab: the original's pages for statistics, collection and completion, their input, and the lines of its
// lists, which are made from the line templates of the script. docs/MENUS.md, "Profile".
#include "fuelgx/language.h"
#include "fuelgx/menu_screens.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace fuelgx
{

namespace
{

constexpr int32_t kLines = 6; // shown, and the list moves until six lines are left (0x00497320, 0x00496B59)

constexpr struct
{
    const char* tt;
    const char* page;
} kGeneral[] = {{"TT_GENERAL", "PageProfileGeneral_General"},       {"TT_PROGRESSION", "PageProfileGeneral_Progression"},
                {"TT_VEHICLE", "PageProfileGeneral_Vehicles"},      {"TT_RECORDS", "PageProfileGeneral_Records"},
                {"TT_DISTANCE_STATISTICS", "PageProfileGeneral_DStatistics"}, {"TT_TRIVIA", "PageProfileGeneral_Trivia"},
                {"TT_ONLINE", "PageProfileGeneral_Online"}};
constexpr const char* kCollection[] = {"TT_VEHICLE", "TT_VISTAPOINT", "TT_PILOT"};
constexpr const char* kCompletion[] = {"TT_CAREER", "TT_CHALLENGES"};

int32_t Types(MenuView s)
{
    return s == MenuView::ProfileGeneral ? 7 : (s == MenuView::ProfileCollection ? 3 : (s == MenuView::ProfileTrophies ? 1 : 2));
}

MenuList ListOf(MenuView s, int32_t type)
{
    if (s == MenuView::ProfileTrophies)
        return MenuList::Trophies;
    return static_cast<MenuList>(s == MenuView::ProfileCollection ? type : static_cast<int32_t>(MenuList::Career) + type);
}

void Value(MenuPage* page, const char* item, const char* text)
{
    if (MenuItem* it = page->Find(item))
    {
        it->text = text;
        it->hasText = true;
    }
}

void Value(MenuPage* page, const char* item, const char* format, uint32_t a, uint32_t b = 0u)
{
    char buf[40];
    std::snprintf(buf, sizeof(buf), format, static_cast<unsigned>(a), static_cast<unsigned>(b));
    Value(page, item, buf);
}

void Ratio(MenuPage* page, const char* item, const MenuCount& c)
{
    Value(page, item, "%02u/%02u", static_cast<uint32_t>(c.have), static_cast<uint32_t>(c.of));
}

// TT 1315 "%d.%03d km", 1319 "%d.%03d mi"
void Distance(MenuPage* page, const char* item, uint32_t meters, bool miles)
{
    const uint32_t thousandths = miles ? static_cast<uint32_t>(static_cast<double>(meters) * 0.621371) : meters;
    Value(page, item, miles ? "%u.%03u mi" : "%u.%03u km", thousandths / 1000u, thousandths % 1000u);
}

// The name of the group above the lines, shown as the chosen item of its page (SetStartPageMenuItem).
void Heading(MenuPage* page)
{
    if (MenuItem* it = page->Find("ITEM_ID_SELECTION_TYPE"))
        it->focused = true;
}

} // namespace

bool MenuScreens::IsProfile() const
{
    return screen_ == MenuView::ProfileGeneral || screen_ == MenuView::ProfileCollection || screen_ == MenuView::ProfileCompletion ||
           screen_ == MenuView::ProfileTrophies;
}

void MenuScreens::RefreshProfile()
{
    if (screen_ == MenuView::Tab)
    {
        SetTexts("TT_TOP_TITLE_TOP_PROFILE", nullptr, "TT_MENU_MAIN", "TT_BH_PROFILE");
        // The port's own fourth entry; the original has no page of trophies.
        if (MenuItem* it = LeftEntry("Profile", "ITEM_ID_TOPMENU_PROFILE_COMPLETION", "ITEM_ID_TOPMENU_PROFILE_TROPHIES"))
        {
            it->text = PortText(PortWord::Trophies);
            it->hasText = true;
            it->ttId = -1;
        }
        RefreshLeftMenu("Profile");
        UsePages({"Profile"});
        return;
    }
    Sel() = std::min(std::max(Sel(), 0), Types(screen_) - 1);
    if (screen_ == MenuView::ProfileGeneral)
        RefreshStatistics();
    else
        RefreshProfileList();
}

void MenuScreens::RefreshStatistics() // 0x0049A130 to 0x0049AC80
{
    SetTexts("TT_TOP_TITLE_PROFILE_GENERAL", nullptr, "TT_MENU_PROFILE_GENERAL", "TT_BH_PROFILE_GENERAL_INFO");
    const auto& type = kGeneral[static_cast<size_t>(Sel())];
    Page("PageProfileGeneral")->SelectText("ITEM_ID_SELECTION_TYPE", type.tt);
    Heading(Page("PageProfileGeneral"));
    MenuPage* arrows = Page("PageProfileArrows");
    arrows->Show("ITEM_ID_FLECHE_UP", false);
    arrows->Show("ITEM_ID_FLECHE_DOWN", false);
    MenuPage* p = Page(type.page);
    const MenuProfile& m = data_.profile;
    const bool miles = data_.options.miles;

    Value(p, "ITEM_ID_FUEL", "%u", m.fuel);
    Value(p, "ITEM_ID_TIMEPLAYED", "%u h %u min", m.playedSeconds / 3600u, m.playedSeconds / 60u % 60u);

    Ratio(p, "ITEM_ID_EVENTS_UNLOCKED", m.zones);
    Ratio(p, "ITEM_ID_CAREER_RACE_PLAYED", m.racesFinished);
    Ratio(p, "ITEM_ID_CRACE_WITH_GOLD", m.racesGold);
    Ratio(p, "ITEM_ID_CAREER_STARS", m.stars);
    Ratio(p, "ITEM_ID_CHALLENGE_CLEARED", m.challenges);
    Ratio(p, "ITEM_ID_VPOINT_VISITED", m.vistas);
    Ratio(p, "ITEM_ID_PILOT_GEAR_OWNED", m.gear);
    Ratio(p, "ITEM_ID_RADAR_FOUND", m.radars);
    Ratio(p, "ITEM_ID_WANDERING_FOUND", m.mavericks);

    Ratio(p, "ITEM_ID_VEHICLE_OWNED", m.vehicles);
    Ratio(p, "ITEM_ID_LIVERIES_OWNED", m.liveries);
    Value(p, "ITEM_ID_FAVORITE_VEHICLE", m.favourite ? m.favourite : "");

    Value(p, "ITEM_ID_PIK_SPEED", miles ? "%u mph" : "%u km/h",
          static_cast<uint32_t>(m.peakSpeedMps * 3.6f * (miles ? 0.621371f : 1.0f)));
    Value(p, "ITEM_ID_LONGEST_JUMP", "%u m", static_cast<uint32_t>(m.longestJumpMeters));
    Value(p, "ITEM_ID_TIME_SPENT_AIR", "%u s", static_cast<uint32_t>(m.airSeconds));

    Distance(p, "ITEM_ID_TDIST_COVERED", m.totalMeters, miles);
    Distance(p, "ITEM_ID_DIST_COV_FREERIDE", m.freeRideMeters, miles);
    Distance(p, "ITEM_ID_DIST_COV_INRACE_CHALLENGE", m.raceMeters, miles);
    Distance(p, "ITEM_ID_DIST_COVERED_ONROAD", m.onRoadMeters, miles);
    Distance(p, "ITEM_ID_DIST_COVERED_OFF", m.offRoadMeters, miles);

    Value(p, "ITEM_ID_NUMBER_OF_HELIPORTS", "%u", m.heliportUses);
    Value(p, "ITEM_ID_FUEL_DRUMS_FOUND", "%u", m.fuelDrums);

    Value(p, "ITEM_ID_RACE_ONLINE_PLAYED", "%u", 0u); // the port has no online play
    Value(p, "ITEM_ID_RACE_ONLINE_WON", "%u", 0u);
    UsePages({"PageProfileGeneral", type.page, "PageProfileArrows"});
}

void MenuScreens::RefreshProfileList() // 0x00497A50, 0x00497EC0, 0x00498280, 0x00498700, 0x00498C50
{
    const bool trophies = screen_ == MenuView::ProfileTrophies; // laid out as the collection
    const bool collection = screen_ == MenuView::ProfileCollection || trophies;
    const char* pageName = collection ? "PageProfileCollection" : "PageProfileCompletion";
    SetTexts(collection ? "TT_TOP_TITLE_PROFILE_COLLECTION" : "TT_TOP_TITLE_PROFILE_COMPLETION", nullptr,
             collection ? "TT_MENU_PROFILE_PROGRESSION" : "TT_MENU_PROFILE_COMPLETION",
             collection ? "TT_BH_PROFILE_COLLECTION" : "TT_BH_PROFILE_COMPLETION");
    MenuPage* head = Page(pageName);
    if (trophies)
    {
        const std::vector<MenuListLine>& all = data_.profile.lists[static_cast<int>(MenuList::Trophies)];
        uint32_t won = 0u;
        for (const MenuListLine& l : all)
            won += !l.heading && (l.bright & kLineBrightBar) ? 1u : 0u;
        char count[40];
        std::snprintf(count, sizeof(count), "%s %u/%u", PortText(PortWord::TrophyCount), static_cast<unsigned>(won), static_cast<unsigned>(all.size() / 2u));
        Value(head, "ITEM_ID_SELECTION_TYPE", count);
        if (MenuItem* it = head->Find("ITEM_ID_SELECTION_TYPE"))
            it->ttId = -1;
    }
    else
        head->SelectText("ITEM_ID_SELECTION_TYPE", collection ? kCollection[Sel()] : kCompletion[Sel()]);
    Heading(head);
    MenuPage* arrows = Page("PageProfileArrows");
    arrows->Show("ITEM_ID_FLECHE_UP", true);
    arrows->Show("ITEM_ID_FLECHE_DOWN", true);
    arrows->Show("ITEM_ID_FLECHE_GAUCHE", !trophies);
    arrows->Show("ITEM_ID_FLECHE_DROITE", !trophies);
    if (trophies) // the game has no title text for this page
        SetTexts(nullptr, PortText(PortWord::Trophies), "TT_MENU_PROFILE_PROGRESSION", "TT_BH_PROFILE_COLLECTION");

    // The pages with the templates first, the page that is made from them last.
    MenuPage* heading = Page(collection ? "PageProfileCollectionSubtitleInfo" : "PageProfileCompletionHubNameLine");
    MenuPage* line = Page(collection ? "PageProfileCollectionLineInfo" : "PageProfileCompletionRaceNameLine");
    MenuPage* out = Page("PortProfileLines");
    out->items.clear();
    const MenuItem* rect = head->Find("ITEM_ID_RECT_DYN_LINE_START");
    const float top = rect ? rect->y : 256.0f, step = rect ? rect->h : 36.0f;

    const std::vector<MenuListLine>& list = data_.profile.lists[static_cast<int>(ListOf(screen_, Sel()))];
    const int32_t n = static_cast<int32_t>(list.size());
    profileScroll_ = std::min(std::max(profileScroll_, 0), std::max(n - kLines, 0));
    const char* unknown = Tt(5991, "??????");
    const bool challenges = !collection && Sel() == 1;
    for (int32_t i = 0; i < kLines && profileScroll_ + i < n; ++i)
    {
        const MenuListLine& l = list[static_cast<size_t>(profileScroll_ + i)];
        const MenuPage* from = l.heading ? heading : line;
        for (const MenuItem& src : from->items)
        {
            MenuItem it = src;
            it.y += top + static_cast<float>(i) * step;
            const auto is = [&it](const char* name) { return it.nameId == MenuNameId(name); };
            const auto say = [&it](const char* text, bool bright) {
                it.text = text;
                it.hasText = true;
                it.ttId = -1;
                it.selectable = bright;
            };
            if (l.heading)
            {
                if (is("ITEM_ID_INFO_NAME") || is("ITEM_ID_TT_HUB_NAME"))
                    say(l.left ? l.left : unknown, (l.bright & kLineBrightLeft) != 0u);
                else
                    it.selectable = (l.bright & kLineBrightLeft) != 0u;
            }
            else if (is(collection ? "ITEM_ID_INFO2_NAME" : "ITEM_ID_RACE_NAME"))
                say(l.left ? l.left : unknown, (l.bright & kLineBrightLeft) != 0u);
            else if (collection && is("ITEM_ID_INFO_NAME"))
            {
                say(l.right ? l.right : unknown, (l.bright & kLineBrightRight) != 0u);
                it.visible = l.hasRight;
            }
            else if (is("ITEM_ID_BARRE"))
                it.selectable = (l.bright & kLineBrightBar) != 0u;
            else if (is("ITEM_ID_PICT_RACE_TYPE")) // no picture on the PC's lines; the script names none for two states
                it.visible = false;
            else if (is("ITEM_ID_MEDAL_ICON"))
            {
                static const char* const kMedal[3] = {"MAP_CAREER_GOLD_ICON", "MAP_CAREER_SILVER_ICON", "MAP_CAREER_BRONZE_ICON"};
                it.visible = l.medal < 3;
                if (it.visible)
                    it.material[0] = it.material[1] = it.material[2] =
                        MenuNameId(challenges ? "MAP_CHALLENGE_GOLD_ICON" : kMedal[std::max<int>(l.medal, 0)]);
            }
            else if (is("ITEM_ID_STAR1") || is("ITEM_ID_STAR2") || is("ITEM_ID_STAR3"))
                it.visible = (is("ITEM_ID_STAR1") ? 1 : (is("ITEM_ID_STAR2") ? 2 : 3)) <= 3 - l.medal;
            // One column, and what a trophy asks is a sentence: as wide as the bar, and pressed together when longer.
            if (trophies && (is("ITEM_ID_INFO2_NAME") || is("ITEM_ID_INFO_NAME")))
            {
                it.w = l.heading ? 704.0f : 712.0f;
                it.squeeze = true;
            }
            if (trophies && (l.bright & kLineBrightBar) && (is("ITEM_ID_INFO_NAME") || is("ITEM_ID_INFO2_NAME")))
                for (MenuColor& c : it.ink) // a won one is written in the game's orange
                    c = {1.0f, 156.0f / 255.0f, 18.0f / 255.0f, 1.0f};
            out->items.push_back(std::move(it));
        }
    }
    UsePages({pageName, "PortProfileLines", "PageProfileArrows"});
}

void MenuScreens::StepProfile(uint32_t keys, MenuEvent* ev)
{
    if ((keys & (kMenuLeft | kMenuRight)) && screen_ != MenuView::ProfileTrophies)
    {
        const int32_t n = Types(screen_);
        Sel() = (Sel() + ((keys & kMenuRight) ? 1 : n - 1)) % n;
        profileScroll_ = 0;
    }
    else if ((keys & (kMenuUp | kMenuDown)) && screen_ != MenuView::ProfileGeneral)
    {
        const int32_t n = static_cast<int32_t>(data_.profile.lists[static_cast<int>(ListOf(screen_, Sel()))].size());
        const int32_t to = std::min(std::max(profileScroll_ + ((keys & kMenuDown) ? 1 : -1) * (screen_ == MenuView::ProfileTrophies ? 2 : 1), 0), std::max(n - kLines, 0));
        if (to == profileScroll_)
            return;
        profileScroll_ = to;
    }
    else
        return;
    ev->sound = MenuSoundCue::Move;
    Refresh();
}

} // namespace fuelgx
