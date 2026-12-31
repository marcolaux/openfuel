#include "fuelgx/language.h"
#include "fuelgx/menu_screens.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fuelgx
{

namespace
{

constexpr MenuColor kWhite = {1.0f, 1.0f, 1.0f, 1.0f};

struct TabInfo
{
    const char* icon;
    const char* halo;
};
constexpr TabInfo kTabs[static_cast<size_t>(MenuTab::Count)] = {
    {"ITEM_ID_TOP_MENU_LAST", "ITEM_ID_TOP_MENU_LAST_HALO"},
    {"ITEM_ID_TOP_MENU_GARAGE", "ITEM_ID_TOP_MENU_GARAGE_HALO"},
    {"ITEM_ID_TOP_MENU_MAP", "ITEM_ID_TOP_MENU_MAP_HALO"},
    {"ITEM_ID_TOP_MENU_PROFILE", "ITEM_ID_TOP_MENU_PROFILE_HALO"},
    {"ITEM_ID_TOP_MENU_OPTIONS", "ITEM_ID_TOP_MENU_OPTIONS_HALO"},
    {"ITEM_ID_TOP_MENU_EDITOR", "ITEM_ID_TOP_MENU_EDITOR_HALO"},
};

struct GarageText // 0x0047C1E0
{
    const char *title, *buttons, *help;
};

GarageText TextOf(MenuView s)
{
    switch (s)
    {
    case MenuView::Vehicle: return {"TT_TOP_TITLE_GARAGE_VEHICLE", "TT_GARAGE_VEHICLE_OWNED", "TT_BH_GARAGE_VEHICLE"};
    case MenuView::Livery: return {"TT_TOP_TITLE_GARAGE_LIVERY", "TT_GARAGE_LIVERY", "TT_BH_GARAGE_LIVERY"};
    case MenuView::Paint: return {"TT_TOP_TITLE_GARAGE_COLOR", "TT_GARAGE_PAINTWORK", "TT_BH_GARAGE_PAINTWORK"};
    case MenuView::Driver: return {"TT_TOP_TITLE_DRIVER", "TT_MENU_PILOT", "TT_BH_GARAGE_DRIVER"};
    case MenuView::DriverHead: return {"TT_TOP_TITLE_DRIVER_HEAD", "TT_MENU_PILOT", "TT_BH_GARAGE_DRIVER_HEAD"};
    case MenuView::DriverChest: return {"TT_TOP_TITLE_DRIVER_CHEST", "TT_MENU_PILOT", "TT_BH_GARAGE_DRIVER_CHEST"};
    case MenuView::DriverLegs: return {"TT_TOP_TITLE_DRIVER_LEGS", "TT_MENU_PILOT", "TT_BH_GARAGE_DRIVER_LEGS"};
    case MenuView::HeadType: return {"TT_TOP_TITLE_DRIVER_HEAD", "TT_PILOT_TYPE", "TT_BH_GARAGE_ALL_TYPE"};
    case MenuView::ChestType: return {"TT_TOP_TITLE_DRIVER_CHEST", "TT_PILOT_TYPE", "TT_BH_GARAGE_ALL_TYPE"};
    case MenuView::LegsType: return {"TT_TOP_TITLE_DRIVER_LEGS", "TT_PILOT_TYPE", "TT_BH_GARAGE_ALL_TYPE"};
    case MenuView::HeadLivery: return {"TT_TOP_TITLE_DRIVER_HEAD", "TT_PILOT_LIVERY", "TT_BH_GARAGE_ALL_LIVERY"};
    case MenuView::ChestLivery: return {"TT_TOP_TITLE_DRIVER_CHEST", "TT_PILOT_LIVERY", "TT_BH_GARAGE_ALL_LIVERY"};
    case MenuView::LegsLivery: return {"TT_TOP_TITLE_DRIVER_LEGS", "TT_PILOT_LIVERY", "TT_BH_GARAGE_ALL_LIVERY"};
    case MenuView::Skin: return {"TT_TOP_TITLE_DRIVER_SKIN", "TT_PILOT_SKIN", "TT_BH_GARAGE_DRIVER_SKIN"};
    default: return {"TT_TOP_TITLE_GARAGE_FREERIDE", "TT_MENU_MAIN", "TT_BH_GARAGE"};
    }
}

bool IsRows(MenuView s)
{
    return s == MenuView::Career || s == MenuView::Mood || s == MenuView::Challenges || s == MenuView::Camps;
}

bool IsPictures(MenuView s)
{
    return s == MenuView::Vehicle || s == MenuView::Livery || s == MenuView::Paint || (s >= MenuView::HeadType && s <= MenuView::Skin);
}

// Driver screens: part 0 head, 1 chest, 2 legs.
int32_t PartOf(MenuView s)
{
    return (static_cast<int32_t>(s) - static_cast<int32_t>(MenuView::HeadType)) / 2;
}

const char* PartName(int32_t part)
{
    return part == 0 ? "HEAD" : (part == 1 ? "CHEST" : "LEGS");
}

int32_t Count(size_t n) { return static_cast<int32_t>(n); }

const char* RowsPage(MenuView s)
{
    switch (s)
    {
    case MenuView::Career: return "HubSelectCareer";
    case MenuView::Mood: return "HubSelectCareerMood";
    case MenuView::Challenges: return "HubSelectChallenges";
    default: return "HubSelectCamps";
    }
}

void ShowItem(MenuPage* p, const char* name, int32_t n, bool visible)
{
    if (MenuItem* it = p->Find(name, n))
        it->visible = visible;
}

void SetItemText(MenuItem* it, const char* text, bool upper = false)
{
    if (!it)
        return;
    it->text = text ? text : "";
    it->hasText = true;
    if (upper)
        MenuUpper(it->text);
}

void SetNumber(MenuItem* it, const char* format, int32_t a, int32_t b = 0)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), format, static_cast<int>(a), static_cast<int>(b));
    SetItemText(it, buf);
}

void SetMaterial(MenuItem* it, const char* name)
{
    if (it)
        it->material[0] = it->material[1] = it->material[2] = MenuNameId(name);
}

} // namespace

const char* MenuScreens::Tt(int32_t tt, const char* fallback) const
{
    const char* t = (tt >= 0 && text_) ? text_(textUser_, tt) : nullptr;
    return t ? t : fallback;
}

// The port has no online play. The other icons and the L and R beside them move together, so that the row stays in the middle.
static void RemoveOnlineIcon(MenuPage* top)
{
    const MenuItem* online = top->Find("ITEM_ID_TOP_MENU_ONLINE");
    const MenuItem* editor = top->Find("ITEM_ID_TOP_MENU_EDITOR");
    if (!online || !editor)
        return;
    const float half = (online->x - editor->x) * 0.5f;
    std::vector<MenuItem>& items = top->items;
    items.erase(std::remove_if(items.begin(), items.end(), [](const MenuItem& it) {
        return it.nameId == MenuNameId("ITEM_ID_TOP_MENU_ONLINE") || it.nameId == MenuNameId("ITEM_ID_TOP_MENU_ONLINE_HALO");
    }), items.end());
    for (MenuItem& it : items)
        if (it.groupId == MenuNameId("GROUP_TOP_MENU") || it.groupId == MenuNameId("GROUP_TOP_MENU_HALO") ||
            it.nameId == MenuNameId("ITEM_ID_L1_BUTTON"))
            it.x += half;
        else if (it.nameId == MenuNameId("ITEM_ID_R1_BUTTON"))
            it.x -= half;
}

MenuPage* MenuScreens::Page(const char* name)
{
    const uint32_t id = MenuNameId(name);
    for (MenuPage& p : pages_)
        if (p.nameId == id)
            return &p;
    MenuPage p;
    if (!script_ || !script_->Load(name, &p))
    {
        // An empty page keeps the callers simple when the script is missing.
        p.name = name;
        p.nameId = id;
    }
    else if (id == MenuNameId("TopMenu"))
        RemoveOnlineIcon(&p);
    pages_.push_back(std::move(p));
    return &pages_.back();
}

const MenuPage* MenuScreens::Page(const char* name) const
{
    const uint32_t id = MenuNameId(name);
    for (const MenuPage& p : pages_)
        if (p.nameId == id)
            return &p;
    return nullptr;
}

void MenuScreens::UsePages(std::initializer_list<const char*> names)
{
    for (const char* n : names)
    {
        const MenuPage* p = Page(n);
        order_.push_back(static_cast<uint8_t>(p - pages_.data()));
    }
}

void MenuScreens::AddMaterial(uint32_t id)
{
    if (id && std::find(materials_.begin(), materials_.end(), id) == materials_.end())
        materials_.push_back(id);
}

void MenuScreens::Open(MenuGameData&& data)
{
    data_ = std::move(data);
    pages_.clear();
    pages_.reserve(64); // more than there are, pointers into it stay valid
    std::fill(std::begin(selection_), std::end(selection_), 0);
    std::fill(std::begin(tabSelection_), std::end(tabSelection_), 0);
    tabSelection_[static_cast<size_t>(MenuTab::Garage)] = 1; // the original starts on VEHICLE
    tab_ = MenuTab::Race;
    screen_ = MenuView::Tab;
    popup_ = MenuPopup::None;
    alone_ = false;
    pendingCareer_ = pendingChallenge_ = -1;
    raceVehicleBefore_ = -1;
    code_.clear();
    mapOpen_ = false;
    capturing_ = false;
    padPressed_ = 0u;
    open_ = true;
    Refresh();
}

void MenuScreens::Update(MenuGameData&& data)
{
    if (PendingRace() && data_.vehicle >= 0 && data_.vehicle < Count(data_.vehicles.size()))
    {
        const int32_t id = data_.vehicles[static_cast<size_t>(data_.vehicle)].id;
        for (int32_t i = 0; i < Count(data.vehicles.size()); ++i)
            if (data.vehicles[static_cast<size_t>(i)].id == id)
                data.vehicle = i;
    }
    if (tab_ == MenuTab::Options)
    {
        data.options = data_.options;
        data.controls = data_.controls;
        data.appliedWeather = data_.appliedWeather;
        data.appliedDaytime = data_.appliedDaytime;
    }
    data_ = std::move(data);
    Refresh();
}

void MenuScreens::Close()
{
    open_ = false;
    capturing_ = false;
    std::vector<MenuPage>().swap(pages_);
    std::vector<Picture>().swap(pictures_);
    std::vector<MapTile>().swap(mapTiles_);
    for (std::vector<MapPoint>& f : mapFill_)
        std::vector<MapPoint>().swap(f);
    mapOpen_ = false;
    order_.clear();
    materials_.clear();
    ++revision_;
}

void MenuScreens::Show(MenuTab tab, MenuView screen, int32_t selection)
{
    tab_ = tab;
    popup_ = MenuPopup::None;
    alone_ = false;
    capturing_ = false;
    if (screen == MenuView::Tab)
    {
        screen_ = screen;
        tabSelection_[static_cast<size_t>(tab)] = selection;
        Refresh();
        if (tab == MenuTab::Map && selection > 0)
            ZoomMap();
        return;
    }
    Go(screen);
    Sel() = selection;
    Refresh();
}

MenuTab MenuScreens::ActiveIcon() const
{
    return PendingRace() ? MenuTab::Race : tab_;
}

const MenuRace* MenuScreens::PendingRace() const
{
    if (pendingCareer_ >= 0 && pendingCareer_ < Count(data_.career.size()))
        return &data_.career[static_cast<size_t>(pendingCareer_)];
    if (pendingChallenge_ >= 0 && pendingChallenge_ < Count(data_.challenges.size()))
        return &data_.challenges[static_cast<size_t>(pendingChallenge_)];
    return nullptr;
}

bool MenuScreens::TabAllowed(MenuTab tab) const
{
    if (PendingRace())
        return false;
    const bool race = data_.mode == MenuMode::CareerRace || data_.mode == MenuMode::ChallengeRace;
    return !race || (tab != MenuTab::Garage && tab != MenuTab::Editor); // 0x0046F080
}

MenuView MenuScreens::Parent() const
{
    switch (screen_)
    {
    case MenuView::Mood: return MenuView::Career;
    case MenuView::ChallengeText: return MenuView::Challenges;
    case MenuView::CustomConfig: return MenuView::PadLayout;
    case MenuView::PadLayout:
    case MenuView::ControlSettings: return MenuView::Controls;
    case MenuView::BonusEntry: return MenuView::BonusCodes;
    case MenuView::DriverHead:
    case MenuView::DriverChest:
    case MenuView::DriverLegs:
    case MenuView::Skin: return MenuView::Driver;
    case MenuView::HeadType:
    case MenuView::HeadLivery: return MenuView::DriverHead;
    case MenuView::ChestType:
    case MenuView::ChestLivery: return MenuView::DriverChest;
    case MenuView::LegsType:
    case MenuView::LegsLivery: return MenuView::DriverLegs;
    default: return MenuView::Tab;
    }
}

void MenuScreens::Go(MenuView screen)
{
    screen_ = screen;
    profileScroll_ = 0;
    if (IsProfile())
        Sel() = 0;
    if (IsOptionRows() || screen == MenuView::BonusEntry) // always begins at the first row, 0x00491D90
        Sel() = 0;
    optionsBefore_ = data_.options;
    creditsTime_ = 0.0f;
    if (screen == MenuView::Mood)
    { // 0x0046B9C6: the next one to win, ROOKIE without a medal
        const size_t race = static_cast<size_t>(selection_[static_cast<size_t>(MenuView::Career)]);
        Sel() = race < data_.career.size() ? std::max(data_.career[race].medal - 1, 0) : 2;
    }
}

void MenuScreens::OpenPopup(MenuPopup popup)
{
    popup_ = popup;
    popupChoice_ = 1; // NO
}

int32_t MenuScreens::LeftSel() const
{
    return screen_ == MenuView::Tab ? tabSelection_[static_cast<size_t>(tab_)] : selection_[static_cast<size_t>(screen_)];
}

// ---------------------------------------------------------------------------------------------------------------------
// Contents
// ---------------------------------------------------------------------------------------------------------------------

void MenuScreens::SetTexts(const char* titleName, const char* dynTitle, const char* buttons, const char* help)
{
    MenuPage* fixed = Page("TopTitle");
    MenuPage* dyn = Page("TopTitleDyn");
    fixed->SelectText("ITEM_ID_TITLE", titleName ? titleName : "");
    MenuItem* d = dyn->Find("ITEM_ID_TITLE");
    SetItemText(d, dynTitle ? dynTitle : "", true);
    if (d)
        d->visible = dynTitle != nullptr;
    MenuPage* bar = Page("BandeauHelp");
    bar->SelectText("ITEM_ID_BUTTONS", buttons);
    bar->SelectText("ITEM_ID_SCROLLING_HELPS", help);
    bar->Show("ITEM_ID_SCROLLING_HELPS_DYN", false);
}

void MenuScreens::RefreshTabs(bool subPage) // 0x0046F080, 0x0046F330, 0x004701A0
{
    MenuPage* top = Page("TopMenu");
    const MenuItem* big = top->Find("ITEM_ID_HALO_SELECTED_SIZE");
    const MenuItem* small = top->Find("ITEM_ID_HALO_UNSELECTED_SIZE");
    const float bigW = big ? big->w : 80.0f, bigH = big ? big->h : 70.0f;
    const float smallW = small ? small->w : 66.0f, smallH = small ? small->h : 56.0f;
    const MenuTab active = ActiveIcon();
    for (size_t i = 0u; i < static_cast<size_t>(MenuTab::Count); ++i)
    {
        const bool on = static_cast<MenuTab>(i) == active;
        const bool allowed = on || (!subPage && TabAllowed(static_cast<MenuTab>(i)));
        if (MenuItem* icon = top->Find(kTabs[i].icon))
        {
            icon->selectable = allowed;
            icon->focused = on;
        }
        if (MenuItem* halo = top->Find(kTabs[i].halo))
        {
            halo->visible = allowed && !subPage;
            halo->selectable = allowed;
            halo->focused = on;
            halo->alpha = on ? 1.0f : 0.5f;
            halo->w = halo->sizeFocus[0] = halo->sizeOff[0] = on ? bigW : smallW;
            halo->h = halo->sizeFocus[1] = halo->sizeOff[1] = on ? bigH : smallH;
        }
    }
    top->ShowGroup("GROUP_NAVIGATION_BUTTONS", !subPage);
    top->ShowGroup("GROUP_HIDE", false);
    MenuPage* eco = Page("economy_hud");
    SetNumber(eco->Find("ITEM_ID_ECO_STARS"), "%02d/%02d", data_.stars, data_.maxStars);
    SetNumber(eco->Find("ITEM_ID_ECO_FUEL"), "%d", data_.fuel);
}

MenuItem* MenuScreens::LeftEntry(const char* pageName, const char* after, const char* name)
{
    MenuPage* page = Page(pageName);
    if (MenuItem* it = page->Find(name))
        return it;
    const uint32_t id = MenuNameId(after);
    for (size_t i = 0u; i < page->items.size(); ++i)
        if (page->items[i].nameId == id)
        {
            MenuItem added = page->items[i];
            added.nameId = MenuNameId(name);
            added.selectable = true;
            added.visible = true;
            page->items.insert(page->items.begin() + static_cast<std::ptrdiff_t>(i + 1u), added);
            return page->Find(name);
        }
    return nullptr;
}

void MenuScreens::RefreshLeftMenu(const char* pageName) // 0x0046F4D0
{
    leftMenuPage_ = pageName;
    leftMenu_.clear();
    MenuPage* tmpl = Page("TemplateLeftMenu");
    MenuPage* page = Page(pageName);
    tmpl = Page("TemplateLeftMenu");
    // The original's lists have five places; the port's entries need a sixth above them.
    const MenuItem* fifth = tmpl->Find("ITEM_ID_LEFT_MENU", 5);
    const MenuItem* fourth = tmpl->Find("ITEM_ID_LEFT_MENU", 4);
    if (fifth && fourth && !tmpl->Find("ITEM_ID_LEFT_MENU", 6))
    {
        MenuItem sixth = *fifth;
        sixth.nameId = MenuNameId("ITEM_ID_LEFT_MENU6");
        sixth.y = 2.0f * fifth->y - fourth->y;
        tmpl->items.push_back(sixth);
    }
    if (fifth && fourth && !tmpl->Find("ITEM_ID_LEFT_MENU", 7)) // and Options a seventh, the language
    {
        MenuItem seventh = *fifth;
        seventh.nameId = MenuNameId("ITEM_ID_LEFT_MENU7");
        seventh.y = 3.0f * fifth->y - 2.0f * fourth->y;
        tmpl->items.push_back(seventh);
    }
    const uint32_t group = MenuNameId("GROUP_LEFT_MENU");
    int32_t place = 1;
    for (size_t i = page->items.size(); i-- > 0u;)
    {
        MenuItem& it = page->items[i];
        if (it.groupId != group || !it.visible)
            continue;
        if (const MenuItem* t = tmpl->Find("ITEM_ID_LEFT_MENU", place++))
        {
            it.x = t->x, it.y = t->y, it.w = t->w, it.h = t->h;
        }
        it.focused = false;
        it.offX = it.offY = 0.0f;
        if (it.selectable)
            leftMenu_.insert(leftMenu_.begin(), it.nameId);
    }
    int32_t& sel = screen_ == MenuView::Tab ? tabSelection_[static_cast<size_t>(tab_)] : Sel();
    sel = leftMenu_.empty() ? 0 : std::min(std::max(sel, 0), Count(leftMenu_.size()) - 1);
    if (!leftMenu_.empty())
        if (MenuItem* it = page->Find(leftMenu_[static_cast<size_t>(sel)]))
            it->focused = true;
}

int32_t MenuScreens::RowsPerPage() const
{
    if (screen_ == MenuView::Mood)
        return 3;
    const MenuPage* p = Page(RowsPage(screen_));
    int32_t n = 0;
    while (p && const_cast<MenuPage*>(p)->Find("ITEM_ID_HALO", n + 1))
        ++n;
    return std::max(n, 1);
}

int32_t MenuScreens::RowCount() const
{
    switch (screen_)
    {
    case MenuView::Career: return Count(data_.career.size());
    case MenuView::Mood: return 3;
    case MenuView::Challenges: return Count(data_.challenges.size());
    case MenuView::Camps: return Count(data_.camps.size());
    default: return 0;
    }
}

void MenuScreens::RefreshRaceInfo(const char* pageName, const MenuRace& race) // 0x00480560, 0x00480EE0
{
    MenuPage* p = Page(pageName);
    SetItemText(p->Find("ITEM_ID_RACE_TYPE"), Tt(race.typeTt));
    SetNumber(p->Find("ITEM_ID_ENTRANTS"), "%d", race.entrants);
    SetItemText(p->Find("ITEM_ID_SURFACE_TYPE"), Tt(race.surfaceTt));
    SetItemText(p->Find("ITEM_ID_VEHICLE_TYPE"), Tt(race.vehicleTt));
}

void MenuScreens::RefreshRaceRows() // 0x00480000, 0x00480800
{
    const bool career = screen_ == MenuView::Career;
    const std::vector<MenuRace>& list = career ? data_.career : data_.challenges;
    MenuPage* p = Page(RowsPage(screen_));
    const int32_t rows = RowsPerPage(), count = Count(list.size());
    Sel() = std::min(std::max(Sel(), 0), std::max(count - 1, 0));
    const int32_t first = Sel() / rows * rows;
    static const char* const kCareer[4] = {"MAP_CAREER_GOLD_ICON", "MAP_CAREER_SILVER_ICON", "MAP_CAREER_BRONZE_ICON", ""};
    for (int32_t i = 1; i <= rows; ++i)
    {
        const int32_t n = first + i - 1;
        const bool used = n < count, sel = used && n == Sel();
        for (const char* name : {"ITEM_ID_VALID_BOX", "ITEM_ID_BARRE_LEFT", "ITEM_ID_BARRE_BKG", "ITEM_ID_BARRE_COLOR",
                                 "ITEM_ID_BARRE_GREY", "ITEM_ID_RACE_NAME", "ITEM_ID_BUTTON_NUMBER"})
            ShowItem(p, name, i, used);
        ShowItem(p, "ITEM_ID_FUEL_REWARD", i, false); // far outside of the screen in the original
        ShowItem(p, "ITEM_ID_HALO", i, sel);
        MenuItem* medal = p->Find("ITEM_ID_MEDAL_SLOT", i);
        if (medal)
            medal->visible = used && list[static_cast<size_t>(n)].medal < kMenuMedalNone;
        if (!used)
            continue;
        const MenuRace& race = list[static_cast<size_t>(n)];
        if (medal && medal->visible)
            SetMaterial(medal, career ? kCareer[std::max(race.medal, 0)] : "MAP_CHALLENGE_GOLD_ICON");
        SetItemText(p->Find("ITEM_ID_RACE_NAME", i), Tt(race.nameTt, race.name.c_str()));
        if (MenuItem* number = p->Find("ITEM_ID_BUTTON_NUMBER", i))
        {
            SetNumber(number, "%02d", n + 1);
            number->focused = sel;
        }
    }
    p->Show("ITEM_ID_FLECHE_GAUCHE", first > 0);
    p->Show("ITEM_ID_FLECHE_DROITE", first + rows < count);
    const char* info = career ? "HubSelectCareerInfo" : "HubSelectChallengeInfo";
    if (count > 0)
        RefreshRaceInfo(info, list[static_cast<size_t>(Sel())]);
    else // the script's own texts are "%s" and "%d"
        for (const char* name : {"ITEM_ID_RACE_TYPE", "ITEM_ID_ENTRANTS", "ITEM_ID_SURFACE_TYPE", "ITEM_ID_VEHICLE_TYPE"})
            SetItemText(Page(info)->Find(name), "");
}

void MenuScreens::RefreshMood() // 0x0046C020
{
    MenuPage* p = Page("HubSelectCareerMood");
    const size_t index = static_cast<size_t>(selection_[static_cast<size_t>(MenuView::Career)]);
    if (index >= data_.career.size())
        return;
    const MenuRace& race = data_.career[index];
    static const char* const kWon[3] = {"MEDAL_GOLD_GRISE", "MEDAL_SILVER_GRISE", "MEDAL_BRONZE_GRISE"};
    for (int32_t i = 0; i < 3; ++i)
    {
        const bool open = i < race.medal; // not won yet
        ShowItem(p, "ITEM_ID_HALO", i + 1, i == Sel());
        if (MenuItem* medal = p->Find("ITEM_ID_MEDAL_SLOT", i + 1))
        {
            // Every star a win would bring; those already won are grey.
            medal->visible = !open || i >= Sel();
            SetMaterial(medal, open ? "MAP_CAREER_NONE_ICON" : kWon[i]);
        }
        for (const char* name : {"ITEM_ID_BARRE_STATE", "ITEM_ID_FUEL_LABEL", "ITEM_ID_FUEL_REWARD"})
            if (MenuItem* it = p->Find(name, i + 1))
                it->selectable = open;
        SetNumber(p->Find("ITEM_ID_FUEL_REWARD", i + 1), "%d", open ? race.fuel[i] : 0);
    }
    SetItemText(p->Find("ITEM_ID_RACE_NAME"), Tt(race.nameTt, race.name.c_str()));
    RefreshRaceInfo("HubSelectCareerInfo", race);
}

void MenuScreens::RefreshCamps() // 0x00481580
{
    MenuPage* p = Page("HubSelectCamps");
    const int32_t rows = RowsPerPage(), count = Count(data_.camps.size());
    Sel() = std::min(std::max(Sel(), 0), std::max(count - 1, 0));
    const int32_t first = Sel() / rows * rows;
    for (int32_t i = 1; i <= rows; ++i)
    {
        const int32_t n = first + i - 1;
        const bool used = n < count;
        for (const char* name : {"ITEM_ID_VALID_BOX", "ITEM_ID_BARRE_COLOR", "ITEM_ID_HUB_NAME"})
            ShowItem(p, name, i, used);
        ShowItem(p, "ITEM_ID_HALO", i, used && n == Sel());
        if (!used)
            continue;
        const MenuCamp& camp = data_.camps[static_cast<size_t>(n)];
        if (MenuItem* it = p->Find("ITEM_ID_HUB_NAME", i))
        {
            SetItemText(it, Tt(camp.nameTt, camp.name.c_str()));
            it->selectable = true; // also the camp one is in: accept says so
        }
    }
    p->Show("ITEM_ID_FLECHE_GAUCHE", first > 0);
    p->Show("ITEM_ID_FLECHE_DROITE", first + rows < count);
}

void MenuScreens::RefreshPictures()
{
    pictures_.clear();
    carousel_ = Carousel();
    MenuPage* cache = Page("GearSelecteurCache");
    const MenuRace* race = PendingRace();
    const auto keep = [this](int32_t value) { // the entry in use, before the player moves
        for (size_t i = 0u; i < pictures_.size(); ++i)
            if (pictures_[i].value == value)
                return Count(i);
        return 0;
    };
    const bool vehicle = screen_ == MenuView::Vehicle;
    const bool cans = screen_ == MenuView::Livery || screen_ == MenuView::Paint;
    int32_t current = 0;
    if (vehicle) // 0x0047A7D0
    {
        for (size_t i = 0u; i < data_.vehicles.size(); ++i)
        {
            const MenuVehicle& v = data_.vehicles[i];
            if (!v.available || (race && !(i < race->fits.size() && race->fits[i])))
                continue;
            Picture pic;
            pic.material[0] = v.picture;
            pic.color[0] = kWhite;
            pic.value = Count(i);
            pic.known = v.owned;
            pictures_.push_back(pic);
        }
        carousel_.ref[0] = "ITEM_ID_VEHICLE_REF_ITEM";
        carousel_.spacing = 0.9f;
        carousel_.layers = 1;
        current = data_.vehicle;
    }
    else if (cans && data_.vehicle >= 0 && data_.vehicle < Count(data_.vehicles.size())) // 0x0047AA40, 0x0047AF10
    {
        const MenuVehicle& v = data_.vehicles[static_cast<size_t>(data_.vehicle)];
        const auto add = [this, &v](int32_t value, int32_t livery, int32_t paint) {
            char number[16];
            std::snprintf(number, sizeof(number), "_LIV%d", static_cast<int>(livery + 1));
            Picture pic;
            pic.material[0] = MenuNameId("BIDON_BLANC");
            pic.material[1] = MenuNameIdAppend(v.meshId, number);
            pic.material[2] = MenuNameId("BIDON_SHADE");
            pic.material[3] = MenuNameId("BIDON_LIGHT");
            pic.color[0] = paint >= 0 && paint < Count(v.paints.size()) ? v.paints[static_cast<size_t>(paint)] : kWhite;
            pic.color[0].a = 1.0f;
            pic.color[1] = kWhite;
            pic.color[2] = {1.0f, 1.0f, 1.0f, 0.5f};
            pic.color[3] = {1.0f, 1.0f, 1.0f, 0.4f};
            pic.value = value;
            pictures_.push_back(pic);
        };
        if (screen_ == MenuView::Livery)
        {
            for (int32_t set = 0; set < 31; ++set)
                for (int32_t k = 0; k < 3 && ((v.liverySets >> set) & 1); ++k)
                    add(set * 3 + k, set * 3 + k, v.paint);
            current = v.livery;
        }
        else
        {
            for (int32_t i = 0; i < Count(v.paints.size()); ++i)
                add(i, v.livery, i);
            current = v.paint;
        }
        carousel_.ref[0] = carousel_.ref[2] = carousel_.ref[3] = "ITEM_ID_BIDON_BASE";
        carousel_.ref[1] = "ITEM_ID_LIVERIES_REF_ITEM";
        carousel_.width[1] = 0.87f;
        carousel_.spacing = 1.3f;
        carousel_.layers = 4;
    }
    else if (screen_ == MenuView::Skin) // 0x004750E0
    {
        constexpr MenuColor kSkin[3] = {{0.305882f, 0.221569f, 0.172549f, 1.0f}, {0.345098f, 0.256863f, 0.201961f, 1.0f}, {0.111765f, 0.0627451f, 0.0431373f, 1.0f}};
        for (int32_t i = 0; i < 3; ++i)
        {
            Picture pic;
            pic.material[0] = MenuNameId("FLAMME_COULEUR_GEAR");
            pic.color[0] = {kSkin[i].r * 2.0f, kSkin[i].g * 2.0f, kSkin[i].b * 2.0f, 1.0f};
            pic.value = i + 1;
            pic.nameTt = 3817 + i;
            pictures_.push_back(pic);
        }
        carousel_.ref[0] = "ITEM_ID_GEAR_CARRE_SELECTION";
        carousel_.spacing = 0.85f;
        carousel_.layers = 1;
        current = data_.driver.skin;
    }
    else if (screen_ >= MenuView::HeadType) // 0x004740F0 to 0x00474E40
    {
        const int32_t part = PartOf(screen_);
        const MenuDriver& d = data_.driver;
        const bool types = ((static_cast<int32_t>(screen_) - static_cast<int32_t>(MenuView::HeadType)) & 1) == 0;
        char name[32];
        constexpr int32_t kFirstName[3] = {3800, 3809, 3814};
        if (types)
        {
            for (int32_t t = 1; t <= d.types[part]; ++t)
            {
                // The bare chest is always there; every other type with its first livery.
                std::snprintf(name, sizeof(name), "%s%d", PartName(part), static_cast<int>(t));
                const uint32_t id = MenuNameId(name);
                bool known = part == 1 && t == 1;
                for (const MenuDriverLivery& l : d.liveries)
                    known = known || (l.part == id && l.unlocked);
                if (!known)
                    continue;
                Picture pic;
                pic.material[0] = id;
                pic.color[0] = kWhite;
                pic.value = t;
                pic.nameTt = kFirstName[part] + t - 1;
                pictures_.push_back(pic);
            }
            current = d.type[part];
        }
        else
        {
            const bool body = part == 1 && d.type[1] == 1; // bare chest: the liveries are tattoos
            for (const MenuDriverLivery& l : d.liveries)
            {
                std::snprintf(name, sizeof(name), "%s%d", body ? "BODY" : PartName(part), static_cast<int>(body ? l.slot : d.type[part]));
                if (!l.unlocked || l.part != MenuNameId(name))
                    continue;
                for (int32_t k = 1; k <= (body ? 1 : 3); ++k)
                {
                    char full[48];
                    std::snprintf(full, sizeof(full), "%s_%d_%d", name, static_cast<int>(l.slot), static_cast<int>(k));
                    Picture pic;
                    pic.material[0] = MenuNameId(body ? name : full);
                    pic.color[0] = kWhite;
                    pic.value = body ? l.slot : (l.slot - 1) * 3 + k;
                    pic.nameTt = l.nameTt;
                    pictures_.push_back(pic);
                }
            }
            current = d.livery[part];
        }
        constexpr float kSpacing[3][2] = {{0.65f, 0.75f}, {0.65f, 0.85f}, {0.75f, 0.75f}};
        carousel_.ref[0] = "ITEM_ID_GEAR_CARRE_SELECTION";
        carousel_.spacing = kSpacing[part][types ? 0 : 1];
        carousel_.layers = 1;
    }
    if (Sel() < 0)
        Sel() = keep(current);
    Sel() = std::min(std::max(Sel(), 0), std::max(Count(pictures_.size()) - 1, 0));
    cache->Show("ITEM_ID_FLECHE_GAUCHE", Sel() > 0); // 0x004752F0
    cache->Show("ITEM_ID_FLECHE_DROITE", Sel() + 1 < Count(pictures_.size()));
    if (screen_ >= MenuView::HeadType)
    {
        MenuPage* p = Page("DriverSlotsAndLiveriesInfos");
        SetItemText(p->Find("ITEM_ID_SLOT_OR_LIVERY_NAME"),
                    pictures_.empty() ? "" : Tt(pictures_[static_cast<size_t>(Sel())].nameTt));
        return;
    }
    const int32_t shown = previewVehicle();
    if (shown < 0 || shown >= Count(data_.vehicles.size()))
        return;
    const MenuVehicle& v = data_.vehicles[static_cast<size_t>(shown)];
    MenuPage* perf = Page("GarageVehiclePerformanceInfos"); // 0x0047B330
    static const char* const kBars[7] = {"ITEM_ID_SPEED", "ITEM_ID_ACCELERATION", "ITEM_ID_GRIP", "ITEM_ID_BRAKE",
                                         "ITEM_ID_RELIABILITY", "ITEM_ID_ASPHALT", "ITEM_ID_OFFROAD"};
    for (int32_t b = 0; b < 7; ++b)
        for (int32_t i = 1; i <= 6; ++i)
            ShowItem(perf, kBars[b], i, i <= static_cast<int32_t>(std::floor(v.values[b] * 6.0f + 0.5f)));
    MenuPage* price = Page("GarageVehiclePriceInfos"); // 0x0047BAF0
    SetItemText(price->Find("ITEM_ID_VEHICLE_NAME"), v.name.c_str(), true);
    SetNumber(price->Find("ITEM_ID_YOUR_FUEL"), "%d", data_.fuel);
    SetNumber(price->Find("ITEM_ID_VEHICLE_FUEL_PRICE"), "%d", v.price);
    price->Show("ITEM_ID_VEHICLE_OWNED", v.owned);
    price->Show("ITEM_ID_VEHICLE_FUEL_PRICE", !v.owned);
    if (vehicle)
        Page("BandeauHelp")->SelectText("ITEM_ID_BUTTONS", v.owned ? "TT_GARAGE_VEHICLE_OWNED" : "TT_GARAGE_VEHICLE_TO_BUY");
}

void MenuScreens::RefreshPopup() // 0x0046B2E0, 0x004CE260, 0x004CE460
{
    const char* text = "";
    char bonus[24];
    bool question = true;
    switch (popup_)
    {
    case MenuPopup::LeaveRace: text = "TT_PAGE_RACE_YES_NO"; break;
    case MenuPopup::BuyVehicle: text = "TT_PAGE_VEHICLE_YES_NO"; break;
    case MenuPopup::Save: text = "TT_AUTO_SAVE_OVERWRITE"; break;
    case MenuPopup::TooExpensive: text = "TT_PAGE_VEHICLE_IS_TOO_EXPENSIVE", question = false; break;
    case MenuPopup::AlreadyInCamp: text = "TT_HUB_ALREADY_IN_CAMP", question = false; break;
    case MenuPopup::GoThere: text = "TT_ARE_YOU_SURE_YOU_WANT_TO_GO_THERE"; break;
    case MenuPopup::HubLocked: text = "TT_PAGE_HUB_ALERT", question = false; break;
    case MenuPopup::Saved: text = "TT_SAVE_COMPLETED_SUCCESSFULLY", question = false; break;
    case MenuPopup::Unsaved: text = "TT_AUDIO_DISPLAY_CONFIRMATION"; break;
    case MenuPopup::BonusFailed: text = "TT_BONUS_CODE_FAILED"; break;
    case MenuPopup::BonusWon:
        std::snprintf(bonus, sizeof(bonus), "TT_BONUS_CODE%d", static_cast<int>(std::max(bonusWon_, 0) + 1));
        text = bonus, question = false;
        break;
    case MenuPopup::EditorValid: text = "TT_PAGE_EDITOR_RACE_IS_VALID"; break;
    case MenuPopup::EditorInvalid:
        text = data_.options.miles ? "TT_PAGE_EDITOR_RACE_IS_INVALID_IN_MILES" : "TT_PAGE_EDITOR_RACE_IS_INVALID_IN_KMS";
        break;
    case MenuPopup::EditorDelete: text = "TT_PAGE_EDITOR_DELETE_THIS_RACE_YESNO"; break;
    case MenuPopup::EditorDeleted: text = "TT_PAGE_EDITOR_RACE_HAS_BEEN_DELETED", question = false; break;
    case MenuPopup::Damocles: text = "TT_PAGE_VEHICLE_DAMOCLES", question = false; break;
    case MenuPopup::KeyUsed: text = "TT_BONUS_CODE_FAILED", question = false; break; // its text is replaced below
    default: return;
    }
    MenuPage* help = Page("PopUpHelp");
    help->SelectText("ITEM_ID_POPUP_TEXTS", text);
    if (MenuItem* it = help->Find("ITEM_ID_POPUP_TEXTS"))
    {
        it->hasText = false;
        if (popup_ == MenuPopup::KeyUsed)
        {
            SetItemText(it, Tt(15560, "This key is already used for another action."));
            it->visible = true;
        }
        // The one text with a number in it: "Edited Race %02d has been deleted."
        if (popup_ == MenuPopup::EditorDeleted && static_cast<size_t>(it->textIndex) < it->texts.size())
            if (const std::string deleted = Tt(it->texts[static_cast<size_t>(it->textIndex)].ttId, ""); !deleted.empty())
            {
                std::string out = deleted;
                if (const size_t at = out.find("%02d"); at != std::string::npos)
                {
                    char number[8];
                    std::snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(editor_.slot + 1u));
                    out.replace(at, 4u, number);
                }
                SetItemText(it, out.c_str());
            }
    }
    help->Show("ITEM_ID_POPUP_TEXTS_2", false);
    help->Show("ITEM_ID_FOND_2", false);
    help->Show("ITEM_ID_BUTTONS", false);
    if (popup_ == MenuPopup::EditorValid || popup_ == MenuPopup::EditorInvalid)
    { // three buttons of its own instead of YES and NO
        help->SelectText("ITEM_ID_BUTTONS", text);
        help->Show("ITEM_ID_BUTTONS", true);
        UsePages({"PopUpHelp"});
        return;
    }
    const MenuItem* box = help->Find("ITEM_ID_POPUPHELP_BOX");
    const float y = box ? box->y : 396.0f;
    MenuPage* input = Page(question ? "PopUpInput_YesNo" : "PopUpInput_Continue");
    input->offY = y;
    if (MenuItem* yes = input->Find("ITEM_ID_YES_LABEL"))
    {
        SetItemText(yes, Tt(yes->ttId), true);
        yes->focused = popupChoice_ == 0;
    }
    if (MenuItem* no = input->Find("ITEM_ID_NO_LABEL"))
    {
        SetItemText(no, Tt(no->ttId), true);
        no->focused = popupChoice_ == 1;
    }
    if (MenuItem* go = input->Find("ITEM_ID_CONTINUE_LABEL"))
        go->focused = true;
    UsePages({"PopUpHelp", question ? "PopUpInput_YesNo" : "PopUpInput_Continue"});
}

void MenuScreens::Refresh()
{
    if (!open_)
        return;
    order_.clear();
    leftMenu_.clear();
    leftMenuPage_ = nullptr;
    pictures_.clear();
    carousel_ = Carousel();
    const bool sub = screen_ != MenuView::Tab || PendingRace() || popup_ != MenuPopup::None;
    const char* camp = data_.campNameTt >= 0 || !data_.campName.empty() ? Tt(data_.campNameTt, data_.campName.c_str()) : Tt(998);
    const bool race = data_.mode == MenuMode::CareerRace || data_.mode == MenuMode::ChallengeRace;

    UsePages({"tache_tout_menu"});
    if (tab_ == MenuTab::Race && screen_ == MenuView::Tab)
    {
        if (race) // 0x0049B500
        {
            SetTexts(nullptr, camp, "TT_MENU_MAIN", "TT_BH_RACE");
            RefreshLeftMenu("Race");
            UsePages({"Race"});
        }
        else // 0x0047CA70, 0x0047CBF0, 0x0047CC70
        {
            MenuPage* hub = Page("HubNeutre");
            const bool career = data_.campOpen && data_.campVisited;
            for (const char* name : {"ITEM_ID_TOPMENU_HUB_CAREER", "ITEM_ID_TOPMENU_HUB_CHALLENGES"})
                if (MenuItem* it = hub->Find(name))
                    it->selectable = career;
            hub->SelectText("ITEM_ID_TOPMENU_HUB_DATA", "TT_SAVE");
            if (MenuItem* it = LeftEntry("HubNeutre", "ITEM_ID_TOPMENU_HUB_GOTO_CAMPS", "ITEM_ID_TOPMENU_HUB_CREATE_RACE"))
            {
                it->visible = data_.mode == MenuMode::FreeRide;
                const char* text = !data_.placingRace ? Tt(816, "Create Race") : PortText(data_.placedCheckpoints >= 2u ? PortWord::SaveRace : PortWord::CancelRace);
                SetItemText(it, text, true);
            }
            const char* help = data_.campId < 0 ? "TT_BH_HUB_OUT_OF_AREA"
                               : !data_.campOpen ? "TT_BH_HUB_LOCKED_AND_NOT_VISITED"
                               : !data_.campVisited ? "TT_BH_HUB_OPEN_AND_NOT_VISITED" : "TT_BH_MAIN";
            SetTexts(nullptr, camp, data_.mode == MenuMode::Camp ? "TT_MENU_HUB" : "TT_ACCEPT_BACKTOGAME", help);
            Page("HubNeutre")->Show("ITEM_ID_TOPMENU_HUB_QUIT_GAME", false); // the PS button closes the game
            RefreshLeftMenu("HubNeutre");
            UsePages({"HubNeutre"});
        }
    }
    else if (tab_ == MenuTab::Race)
    {
        switch (screen_)
        {
        case MenuView::Career:
            SetTexts(nullptr, camp, "TT_MENU_HUB_SOUS_PAGE", "TT_BH_SELECT_CAREER");
            RefreshRaceRows();
            UsePages({"HubSelectCareerInfo", "HubSelectCareer"});
            break;
        case MenuView::Mood:
            SetTexts(nullptr, camp, "TT_MENU_HUB_SOUS_PAGE", "TT_BH_CAREER_MOOD");
            RefreshMood();
            UsePages({"HubSelectCareerInfo", "HubSelectCareerMood"});
            break;
        case MenuView::Challenges:
            SetTexts(nullptr, camp, "TT_MENU_HUB_SOUS_PAGE", "TT_BH_SELECT_CHALLENGE");
            RefreshRaceRows();
            UsePages({"HubSelectChallengeInfo", "HubSelectChallenges"});
            break;
        case MenuView::ChallengeText:
        {
            const size_t i = static_cast<size_t>(selection_[static_cast<size_t>(MenuView::Challenges)]);
            if (i >= data_.challenges.size())
                break;
            const MenuRace& c = data_.challenges[i];
            MenuPage* p = Page("HubChallengesDescription");
            SetItemText(p->Find("ITEM_ID_CHALLENGE_DESCRIPTION"), Tt(c.textTt));
            SetItemText(p->Find("ITEM_ID_RACE_NAME"), Tt(c.nameTt, c.name.c_str()));
            SetNumber(p->Find("ITEM_ID_FUEL_REWARD"), "%d", c.fuel[0]);
            p->ShowGroup("GROUP_FUEL_REWARD", c.medal == kMenuMedalNone);
            const bool fits = std::find(c.fits.begin(), c.fits.end(), 1u) != c.fits.end();
            p->ShowGroup("GROUP_CHALLENGE_WARNING", !fits);
            RefreshRaceInfo("HubSelectChallengeInfo", c);
            SetTexts(nullptr, camp, fits ? "TT_MENU_HUB_SOUS_PAGE" : "TT_BACK", "TT_BH_CHALLENGE_DESCRIPTION");
            UsePages({"HubSelectChallengeInfo", "HubChallengesDescription"});
            break;
        }
        default:
            SetTexts(nullptr, camp, "TT_MENU_HUB_SOUS_PAGE", "TT_BH_MAIN_CHANGE_CAMP");
            RefreshCamps();
            UsePages({"HubSelectCamps"});
            break;
        }
    }
    else if (tab_ == MenuTab::Garage)
    {
        const GarageText t = TextOf(screen_);
        const MenuRace* pending = PendingRace();
        SetTexts(pending && screen_ == MenuView::Tab ? "TT_TOP_TITLE_GARAGE_RACE" : t.title, nullptr,
                 pending && screen_ == MenuView::Tab ? "TT_MENU_GARAGE" : t.buttons, t.help);
        const char* left = nullptr;
        if (screen_ == MenuView::Tab) // 0x0047C050
        {
            MenuPage* p = Page("Garage");
            const bool have = data_.vehicle >= 0 && data_.vehicle < Count(data_.vehicles.size());
            const bool owned = have && data_.vehicles[static_cast<size_t>(data_.vehicle)].owned;
            const bool fits = pending && have && static_cast<size_t>(data_.vehicle) < pending->fits.size() && pending->fits[static_cast<size_t>(data_.vehicle)];
            for (const char* name : {"ITEM_ID_TOPMENU_GARAGE_LIVERY", "ITEM_ID_TOPMENU_GARAGE_COLOR"})
                if (MenuItem* it = p->Find(name))
                    it->selectable = owned;
            p->SelectText("ITEM_ID_TOPMENU_GARAGE_START_RACE", pendingChallenge_ >= 0 ? "TT_START_CHALLENGE_OFFLINE" : "TT_START_CAREER_OFFLINE");
            if (MenuItem* it = p->Find("ITEM_ID_TOPMENU_GARAGE_START_RACE"))
            {
                it->visible = pending != nullptr;
                it->selectable = owned && fits;
            }
            left = "Garage";
        }
        else if (screen_ == MenuView::Driver)
            left = "Driver";
        else if (screen_ == MenuView::DriverHead)
            left = "DriverHead";
        else if (screen_ == MenuView::DriverChest)
            left = "DriverChest";
        else if (screen_ == MenuView::DriverLegs)
            left = "DriverLegs";
        if (left)
        {
            RefreshLeftMenu(left);
            UsePages({left});
        }
        else
        {
            RefreshPictures();
            UsePages({"GearSelecteur", "GearSelecteurCache"});
            if (screen_ >= MenuView::HeadType)
                UsePages({"DriverSlotsAndLiveriesInfos"});
            else
                UsePages({"GarageVehiclePerformanceInfos", "GarageVehiclePriceInfos"});
        }
    }
    else if (tab_ == MenuTab::Options)
        RefreshOptions();
    else if (tab_ == MenuTab::Map)
        RefreshMap();
    else if (tab_ == MenuTab::Profile)
        RefreshProfile();
    else
        RefreshEditor();
    RefreshTabs(sub);
    UsePages({"TopTitle", "TopTitleDyn", "TopMenu"});
    if (!sub)
        UsePages({"economy_hud"}); // not PageTopLive, the button for Xbox LIVE
    UsePages({"BandeauHelp"});
    if (alone_)
    {
        order_.clear();
        leftMenu_.clear();
        leftMenuPage_ = nullptr;
    }
    if (popup_ != MenuPopup::None)
        RefreshPopup();

    if (!showsMap())
        mapOpen_ = false; // its pictures go with the next list of materials

    // Anything new to load?
    const size_t before = materials_.size();
    std::vector<uint32_t> old;
    old.swap(materials_);
    for (uint8_t o : order_)
        for (const MenuItem& it : pages_[o].items)
            if (it.kind == MenuItemKind::Image && it.visible)
                AddMaterial(it.material[it.focused ? 2 : (it.selectable ? 1 : 0)]);
    if (screen_ == MenuView::Credits)
        AddMaterial(MenuNameId("BITMAP_BINK"));
    // Only the entries of the carousel that are in reach of the screen, and one on each side for the next step.
    for (int32_t i = std::max(0, Sel() - 8); i < Count(pictures_.size()) && i <= Sel() + 8; ++i)
        for (int32_t k = 0; k < carousel_.layers; ++k)
            AddMaterial(pictures_[static_cast<size_t>(i)].material[k]);
    if (showsMap())
        CollectMapMaterials();
    if (before != materials_.size() || old != materials_)
        ++revision_;
}

void MenuScreens::CollectMaterials(std::vector<uint32_t>* out) const
{
    out->assign(materials_.begin(), materials_.end());
}

// ---------------------------------------------------------------------------------------------------------------------
// 3D side
// ---------------------------------------------------------------------------------------------------------------------

bool MenuScreens::showsVehicle() const
{
    if (tab_ != MenuTab::Garage)
        return false;
    if (screen_ == MenuView::Tab) // the entry DRIVER shows the driver
        return tabSelection_[static_cast<size_t>(tab_)] != 0;
    return screen_ == MenuView::Vehicle || screen_ == MenuView::Livery || screen_ == MenuView::Paint;
}

bool MenuScreens::showsDriver() const
{
    return tab_ == MenuTab::Garage && !showsVehicle();
}

int32_t MenuScreens::previewVehicle() const
{
    if (screen_ == MenuView::Vehicle && !pictures_.empty())
        return pictures_[static_cast<size_t>(selection())].value;
    return data_.vehicle;
}

int32_t MenuScreens::previewLivery() const
{
    if (screen_ == MenuView::Livery && !pictures_.empty())
        return pictures_[static_cast<size_t>(selection())].value;
    const int32_t v = previewVehicle();
    return v >= 0 && v < Count(data_.vehicles.size()) ? data_.vehicles[static_cast<size_t>(v)].livery : 0;
}

int32_t MenuScreens::previewPaint() const
{
    if (screen_ == MenuView::Paint && !pictures_.empty())
        return pictures_[static_cast<size_t>(selection())].value;
    const int32_t v = previewVehicle();
    return v >= 0 && v < Count(data_.vehicles.size()) ? data_.vehicles[static_cast<size_t>(v)].paint : 0;
}

MenuDriver MenuScreens::previewDriver() const
{
    MenuDriver d = data_.driver;
    if (screen_ < MenuView::HeadType || pictures_.empty())
        return d;
    const int32_t value = pictures_[static_cast<size_t>(selection())].value;
    if (screen_ == MenuView::Skin)
        d.skin = value;
    else if ((static_cast<int32_t>(screen_) - static_cast<int32_t>(MenuView::HeadType)) & 1)
        d.livery[PartOf(screen_)] = value;
    else if (d.type[PartOf(screen_)] != value)
    {
        d.type[PartOf(screen_)] = value;
        d.livery[PartOf(screen_)] = 1;
    }
    return d;
}

// ---------------------------------------------------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------------------------------------------------

void MenuScreens::MoveTab(int32_t step, MenuEvent* ev)
{
    constexpr int32_t n = static_cast<int32_t>(MenuTab::Count);
    int32_t t = static_cast<int32_t>(tab_);
    do
        t = (t + step + n) % n;
    while (!TabAllowed(static_cast<MenuTab>(t)) && t != static_cast<int32_t>(tab_));
    tab_ = static_cast<MenuTab>(t);
    ev->sound = step > 0 ? MenuSoundCue::TabNext : MenuSoundCue::TabPrevious;
    Refresh();
}

void MenuScreens::EnterGarageForRace(int32_t career, int32_t challenge)
{
    pendingCareer_ = career;
    pendingChallenge_ = challenge;
    raceVehicleBefore_ = data_.vehicle;
    const MenuRace* race = PendingRace();
    const auto fits = [this, race](int32_t i) {
        return race && i >= 0 && i < Count(data_.vehicles.size()) && static_cast<size_t>(i) < race->fits.size() &&
               race->fits[static_cast<size_t>(i)] && data_.vehicles[static_cast<size_t>(i)].available &&
               (race->damocles || data_.vehicles[static_cast<size_t>(i)].meshId != kDamoclesMesh);
    };
    if (!fits(data_.vehicle) || !data_.vehicles[static_cast<size_t>(data_.vehicle)].owned)
    {
        int32_t best = -1;
        for (int32_t i = 0; i < Count(data_.vehicles.size()); ++i)
            if (fits(i) && (best < 0 || (data_.vehicles[static_cast<size_t>(i)].owned && !data_.vehicles[static_cast<size_t>(best)].owned)))
                best = i;
        if (best >= 0)
            data_.vehicle = best;
    }
    tab_ = MenuTab::Garage;
    screen_ = MenuView::Tab;
    tabSelection_[static_cast<size_t>(tab_)] = 1;
}

void MenuScreens::LeaveGarageForRace()
{
    const bool challenge = pendingChallenge_ >= 0;
    pendingCareer_ = pendingChallenge_ = -1;
    if (raceVehicleBefore_ >= 0)
        data_.vehicle = raceVehicleBefore_;
    raceVehicleBefore_ = -1;
    tabSelection_[static_cast<size_t>(MenuTab::Garage)] = 1; // the plain garage has no START THE RACE
    tab_ = MenuTab::Race;
    screen_ = challenge ? MenuView::ChallengeText : MenuView::Mood;
}

void MenuScreens::StepLeftMenu(uint32_t keys, MenuEvent* ev)
{
    const int32_t n = Count(leftMenu_.size());
    int32_t& sel = screen_ == MenuView::Tab ? tabSelection_[static_cast<size_t>(tab_)] : Sel();
    if (n > 0 && (keys & (kMenuUp | kMenuDown)))
    {
        sel = (sel + ((keys & kMenuDown) ? 1 : n - 1)) % n;
        ev->sound = MenuSoundCue::Move;
        Refresh();
        return;
    }
    if (!(keys & kMenuAccept) || n == 0)
        return;
    const uint32_t id = leftMenu_[static_cast<size_t>(sel)];
    const auto is = [id](const char* name) { return id == MenuNameId(name); };
    ev->sound = MenuSoundCue::Confirm;
    const auto open = [this](MenuView s) {
        Go(s);
        if (IsPictures(s))
            Sel() = -1; // starts at the entry in use
        Refresh();
    };
    if (is("ITEM_ID_TOPMENU_HUB_CAREER"))
        open(MenuView::Career);
    else if (is("ITEM_ID_TOPMENU_HUB_CHALLENGES"))
        open(MenuView::Challenges);
    else if (is("ITEM_ID_TOPMENU_HUB_GOTO_CAMPS"))
        open(MenuView::Camps);
    else if (is("ITEM_ID_TOPMENU_EDITOR_CREATE_RACE"))
        OpenEditorList(EditorMode::Create);
    else if (is("ITEM_ID_TOPMENU_EDITOR_EDIT_RACE"))
        OpenEditorList(EditorMode::Edit);
    else if (is("ITEM_ID_TOPMENU_EDITOR_DELETE_RACE"))
        OpenEditorList(EditorMode::Delete);
    else if (is("ITEM_ID_TOPMENU_EDITOR_TRY_RACE"))
        OpenEditorList(EditorMode::Try);
    else if (is("ITEM_ID_TOPMENU_HUB_CREATE_RACE"))
        ev->kind = MenuEventKind::PlaceRace;
    else if (is("ITEM_ID_TOPMENU_HUB_DATA"))
        ShowPopup(MenuPopup::Save), ev->sound = MenuSoundCue::PopupOpen;
    else if (is("ITEM_ID_TOPMENU_RACE_CONTINUE"))
        ev->kind = MenuEventKind::Close;
    else if (is("ITEM_ID_TOPMENU_RACE_RESTART"))
        ev->kind = MenuEventKind::RestartRace;
    else if (is("ITEM_ID_TOPMENU_RACE_GO_FREE_RIDE"))
        ShowPopup(MenuPopup::LeaveRace), ev->sound = MenuSoundCue::PopupOpen;
    else if (is("ITEM_ID_TOPMENU_GARAGE_DRIVER"))
        open(MenuView::Driver);
    else if (is("ITEM_ID_TOPMENU_GARAGE_VEHICLE"))
        open(MenuView::Vehicle);
    else if (is("ITEM_ID_TOPMENU_GARAGE_LIVERY"))
        open(MenuView::Livery);
    else if (is("ITEM_ID_TOPMENU_GARAGE_COLOR"))
        open(MenuView::Paint);
    else if (is("ITEM_ID_TOPMENU_GARAGE_START_RACE"))
    {
        if (const MenuRace* race = PendingRace())
        {
            ev->kind = pendingChallenge_ >= 0 ? MenuEventKind::StartChallenge : MenuEventKind::StartCareer;
            ev->value = race->event;
            ev->extra = mood_;
        }
    }
    else if (is("ITEM_ID_TOPMENU_PROFILE_GENERAL"))
        open(MenuView::ProfileGeneral);
    else if (is("ITEM_ID_TOPMENU_PROFILE_COLLECTION"))
        open(MenuView::ProfileCollection);
    else if (is("ITEM_ID_TOPMENU_PROFILE_COMPLETION"))
        open(MenuView::ProfileCompletion);
    else if (is("ITEM_ID_TOPMENU_PROFILE_TROPHIES"))
        open(MenuView::ProfileTrophies);
    else if (is("ITEM_ID_TOPMENU_OPTIONS_CONTROLLER"))
        open(MenuView::Controls);
    else if (is("ITEM_ID_TOPMENU_OPTIONS_DISPLAY"))
        open(MenuView::Display);
    else if (is("ITEM_ID_TOPMENU_OPTIONS_AUDIO"))
        open(MenuView::Audio);
    else if (is("ITEM_ID_TOPMENU_OPTIONS_LANGUAGE"))
    {
        ev->kind = MenuEventKind::SetLanguage; // the game reads the other file and gives the menu its data anew
        ev->value = NextLanguageChoice(data_.language, data_.languagesThere);
    }
    else if (is("ITEM_ID_TOPMENU_OPTIONS_CONDITIONS"))
        open(MenuView::Conditions);
    else if (is("ITEM_ID_TOPMENU_OPTIONS_BONUS_CODES"))
        open(MenuView::BonusCodes);
    else if (is("ITEM_ID_TOPMENU_OPTIONS_CREDITS"))
        open(MenuView::Credits);
    else if (is("ITEM_ID_CONTROLLER_MENU_OPTIONS_CONFIGURATION"))
        open(MenuView::PadLayout);
    else if (is("ITEM_ID_CONTROLLER_MENU_OPTIONS_SETTINGS"))
        open(MenuView::ControlSettings);
    else if (is("ITEM_ID_SUBMENU_DRIVER_HEAD"))
        open(MenuView::DriverHead);
    else if (is("ITEM_ID_SUBMENU_DRIVER_CHEST"))
        open(MenuView::DriverChest);
    else if (is("ITEM_ID_SUBMENU_DRIVER_LEGS"))
        open(MenuView::DriverLegs);
    else if (is("ITEM_ID_SUBMENU_DRIVER_SKIN"))
        open(MenuView::Skin);
    else if (is("ITEM_ID_SUBMENU_DRIVER_HEAD_TYPE"))
        open(MenuView::HeadType);
    else if (is("ITEM_ID_SUBMENU_DRIVER_HEAD_LIVERY"))
        open(MenuView::HeadLivery);
    else if (is("ITEM_ID_SUBMENU_DRIVER_CHEST_TYPE"))
        open(MenuView::ChestType);
    else if (is("ITEM_ID_SUBMENU_DRIVER_CHEST_LIVERY"))
        open(MenuView::ChestLivery);
    else if (is("ITEM_ID_SUBMENU_DRIVER_LEGS_TYPE"))
        open(MenuView::LegsType);
    else if (is("ITEM_ID_SUBMENU_DRIVER_LEGS_LIVERY"))
        open(MenuView::LegsLivery);
    else
        ev->sound = MenuSoundCue::Invalid;
}

void MenuScreens::StepRows(uint32_t keys, MenuEvent* ev)
{
    const int32_t n = RowCount();
    if (n <= 0)
        return;
    const int32_t rows = RowsPerPage();
    int32_t sel = Sel();
    if ((keys & (kMenuUp | kMenuDown)) && screen_ == MenuView::Mood)
        sel = std::min(std::max(sel + ((keys & kMenuDown) ? 1 : -1), 0), n - 1); // 0x0046BD4D, no wrap
    else if (keys & (kMenuUp | kMenuDown))
        sel = (sel + ((keys & kMenuDown) ? 1 : n - 1)) % n;
    else if ((keys & (kMenuLeft | kMenuPrevTab)) && sel >= rows)
        sel -= rows;
    else if ((keys & (kMenuRight | kMenuNextTab)) && sel / rows * rows + rows < n)
        sel = std::min(sel + rows, n - 1);
    if (sel != Sel())
    {
        Sel() = sel;
        ev->sound = MenuSoundCue::Move;
        Refresh();
        return;
    }
    if (!(keys & kMenuAccept))
        return;
    ev->sound = MenuSoundCue::Confirm;
    switch (screen_)
    {
    case MenuView::Career: Go(MenuView::Mood); break;
    case MenuView::Challenges: Go(MenuView::ChallengeText); break;
    case MenuView::Mood:
        mood_ = sel;
        EnterGarageForRace(selection_[static_cast<size_t>(MenuView::Career)], -1);
        break;
    default:
        if (data_.mode == MenuMode::Camp && data_.camps[static_cast<size_t>(sel)].id == data_.campId)
        {
            OpenPopup(MenuPopup::AlreadyInCamp);
            ev->sound = MenuSoundCue::PopupOpen;
            break;
        }
        campWanted_ = data_.camps[static_cast<size_t>(sel)].id; // asked first (0x0047E460)
        OpenPopup(MenuPopup::GoThere);
        ev->sound = MenuSoundCue::PopupOpen;
        break;
    }
    Refresh();
}

void MenuScreens::StepPictures(uint32_t keys, MenuEvent* ev)
{
    const int32_t n = Count(pictures_.size());
    if (n <= 0)
        return;
    if (keys & (kMenuLeft | kMenuRight)) // ends at both sides, see the arrows
    {
        const int32_t sel = std::min(std::max(Sel() + ((keys & kMenuRight) ? 1 : -1), 0), n - 1);
        if (sel != Sel())
        {
            Sel() = sel;
            ev->sound = MenuSoundCue::Move;
            Refresh();
        }
        return;
    }
    if (!(keys & kMenuAccept))
        return;
    const int32_t value = pictures_[static_cast<size_t>(Sel())].value;
    ev->sound = MenuSoundCue::Confirm;
    if (screen_ == MenuView::Vehicle)
    {
        const MenuVehicle& v = data_.vehicles[static_cast<size_t>(value)];
        if (!v.owned)
        {
            ShowPopup(data_.fuel >= v.price ? MenuPopup::BuyVehicle : MenuPopup::TooExpensive);
            ev->sound = MenuSoundCue::PopupOpen;
            return;
        }
        const MenuRace* race = PendingRace();
        if (v.meshId == kDamoclesMesh && !(race && race->damocles)) // 0x00479130
        {
            ShowPopup(MenuPopup::Damocles);
            ev->sound = MenuSoundCue::PopupOpen;
            return;
        }
        data_.vehicle = value;
        if (v.meshId != kDamoclesMesh) // that one is for this race only: the start of the race puts the player into it
        {
            ev->kind = MenuEventKind::UseVehicle;
            ev->value = value;
        }
    }
    else if (screen_ == MenuView::Livery || screen_ == MenuView::Paint)
    {
        MenuVehicle& v = data_.vehicles[static_cast<size_t>(data_.vehicle)];
        const bool livery = screen_ == MenuView::Livery;
        (livery ? v.livery : v.paint) = value;
        ev->kind = livery ? MenuEventKind::SetLivery : MenuEventKind::SetPaint;
        ev->value = value;
        ev->extra = data_.vehicle;
    }
    else
    {
        data_.driver = previewDriver();
        ev->kind = MenuEventKind::SetDriver;
    }
    // Back to the menu, on to its next entry.
    screen_ = Parent();
    int32_t& left = screen_ == MenuView::Tab ? tabSelection_[static_cast<size_t>(tab_)] : Sel();
    ++left; // Refresh keeps it inside the menu
    Refresh();
}

void MenuScreens::StepPopup(uint32_t keys, MenuEvent* ev)
{
    const MenuPopup popup = popup_;
    if (popup == MenuPopup::EditorValid || popup == MenuPopup::EditorInvalid)
        return StepEditorPopup(keys, ev);
    const bool question = popup == MenuPopup::LeaveRace || popup == MenuPopup::BuyVehicle || popup == MenuPopup::Save ||
                          popup == MenuPopup::Unsaved || popup == MenuPopup::BonusFailed || popup == MenuPopup::EditorDelete ||
                          popup == MenuPopup::GoThere;
    if (question && (keys & (kMenuLeft | kMenuRight)))
    {
        const int32_t choice = (keys & kMenuRight) ? 1 : 0;
        if (choice != popupChoice_)
        {
            popupChoice_ = choice;
            ev->sound = MenuSoundCue::Move;
            Refresh();
        }
        return;
    }
    if (!(keys & (kMenuAccept | kMenuBack | (alone_ ? kMenuStart : 0u))))
        return;
    const bool yes = question && (keys & kMenuAccept) && popupChoice_ == 0;
    popup_ = MenuPopup::None;
    ev->sound = MenuSoundCue::PopupClosed;
    if (yes)
    {
        switch (popup)
        {
        case MenuPopup::LeaveRace: ev->kind = MenuEventKind::LeaveRace; break;
        case MenuPopup::Save:
            ev->kind = MenuEventKind::Save;
            OpenPopup(MenuPopup::Saved);
            break;
        case MenuPopup::Unsaved: UndoOptions(ev); break;
        case MenuPopup::BonusFailed: break; // once more
        case MenuPopup::GoThere: // 0x0047E3A0
            ev->kind = MenuEventKind::GoToCamp;
            ev->value = campWanted_;
            break;
        case MenuPopup::EditorDelete:
            data_.editor.races[editor_.slot % kEditorSlots] = EditorRaceInfo();
            ev->kind = MenuEventKind::EditorDelete;
            ev->value = static_cast<int32_t>(editor_.slot);
            OpenPopup(MenuPopup::EditorDeleted);
            break;
        default:
            ev->kind = MenuEventKind::BuyVehicle;
            ev->value = previewVehicle();
            break;
        }
    }
    else if (popup == MenuPopup::HubLocked)
        ev->kind = MenuEventKind::Close;
    else if (popup == MenuPopup::BonusWon || popup == MenuPopup::BonusFailed)
        LeaveBonusEntry();
    Refresh();
}

MenuEvent MenuScreens::Step(const MenuLayout& layout, uint32_t keys, float dt)
{
    MenuEvent ev;
    if (!open_)
        return ev;
    if (popup_ != MenuPopup::None)
        StepPopup(keys, &ev);
    else if (capturing_)
        StepCustomConfig(keys, &ev); // every button is the new one, START leaves it as it was
    else if (screen_ == MenuView::EditorMap)
        StepEditorMap(keys, dt, &ev);
    else if (keys & (kMenuBack | kMenuStart))
    {
        if (screen_ == MenuView::Tab && !PendingRace())
        {
            ev.kind = MenuEventKind::Close;
            ev.sound = MenuSoundCue::Back;
        }
        else if ((keys & kMenuBack) && IsOptionRows()) // asks even when nothing has changed
        {
            ShowPopup(MenuPopup::Unsaved);
            ev.sound = MenuSoundCue::PopupOpen;
        }
        else if ((keys & kMenuBack) && screen_ != MenuView::Credits)
        {
            if (screen_ == MenuView::Tab)
                LeaveGarageForRace();
            else
                screen_ = Parent();
            ev.sound = MenuSoundCue::Back;
            Refresh();
        }
    }
    else if (screen_ == MenuView::Tab && (keys & (kMenuPrevTab | kMenuNextTab)) && !PendingRace())
        MoveTab((keys & kMenuNextTab) ? 1 : -1, &ev);
    else if (tab_ == MenuTab::Map)
        StepMap(keys, dt, &ev);
    else if (screen_ == MenuView::EditorList)
        StepEditorList(keys, &ev);
    else if (IsRows(screen_))
        StepRows(keys, &ev);
    else if (IsPictures(screen_))
        StepPictures(keys, &ev);
    else if (IsOptionRows())
        StepOptionRows(keys, &ev);
    else if (IsProfile())
        StepProfile(keys, &ev);
    else if (screen_ == MenuView::BonusEntry)
        StepBonusEntry(keys, &ev);
    else if (screen_ == MenuView::BonusCodes)
    {
        if (keys & kMenuAccept)
        {
            Go(MenuView::BonusEntry);
            ev.sound = MenuSoundCue::Confirm;
            Refresh();
        }
    }
    else if (screen_ == MenuView::Credits)
        StepCredits(keys, dt, &ev);
    else if (screen_ == MenuView::PadLayout)
    {
        // Text 484: the Square button edits the layout, the accept button takes it.
        if (keys & kMenuTarget)
        {
            Go(MenuView::CustomConfig);
            ev.sound = MenuSoundCue::Confirm;
            Refresh();
        }
        else if (keys & kMenuAccept)
        {
            screen_ = MenuView::Controls;
            ev.sound = MenuSoundCue::Confirm;
            Refresh();
        }
    }
    else if (screen_ == MenuView::CustomConfig)
        StepCustomConfig(keys, &ev);
    else if (screen_ == MenuView::ChallengeText)
    {
        const int32_t i = selection_[static_cast<size_t>(MenuView::Challenges)];
        if ((keys & kMenuAccept) && i < Count(data_.challenges.size()))
        {
            const std::vector<uint8_t>& fits = data_.challenges[static_cast<size_t>(i)].fits;
            if (std::find(fits.begin(), fits.end(), 1u) != fits.end())
            {
                EnterGarageForRace(-1, i);
                ev.sound = MenuSoundCue::Confirm;
                Refresh();
            }
            else
                ev.sound = MenuSoundCue::Invalid;
        }
    }
    else
        StepLeftMenu(keys, &ev);

    for (uint8_t o : order_)
        StepMenuPage(layout, &pages_[o], dt);
    // The chosen line trembles by up to one unit (0x0046F6F0).
    if (leftMenuPage_ && !leftMenu_.empty())
    {
        const int32_t sel = LeftSel();
        MenuItem* it = sel < Count(leftMenu_.size()) ? Page(leftMenuPage_)->Find(leftMenu_[static_cast<size_t>(sel)]) : nullptr;
        const auto next = [this] {
            noise_ = noise_ * 1103515245u + 12345u;
            return static_cast<float>(static_cast<int32_t>((noise_ >> 16) % 3u) - 1);
        };
        if (it)
        {
            it->offX = next();
            it->offY = next();
        }
    }
    return ev;
}

// ---------------------------------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------------------------------

void MenuScreens::BuildCarousel(const MenuLayout& l, std::vector<MenuQuad>* out) const // 0x00473EA0
{
    const MenuPage* page = Page("GearSelecteurCache");
    if (!page || pictures_.empty())
        return;
    const float s = l.Scale();
    for (int32_t layer = 0; layer < carousel_.layers; ++layer)
    {
        const MenuItem* ref = page->Find(carousel_.ref[layer]);
        if (!ref)
            continue;
        const float cx = ref->x + ref->w * 0.5f, cy = ref->y + ref->h * 0.5f;
        const float range = (1280.0f - cx) * 1.5f;
        for (int32_t i = 0; i < Count(pictures_.size()); ++i)
        {
            const Picture& pic = pictures_[static_cast<size_t>(i)];
            const float dx = static_cast<float>(i - selection()) * ref->w * carousel_.spacing;
            const float dist = std::fabs(dx);
            if (dist >= range)
                continue;
            const float grow = i == selection() ? 1.1f : 0.7f;
            const float light = pic.known ? 1.0f - dist / range : 0.0f;
            const float w = ref->w * carousel_.width[layer] * grow * 0.5f, h = ref->h * grow * 0.5f;
            MenuQuad q;
            q.source = MenuQuadSource::Material;
            q.id = pic.material[layer];
            q.color = pic.color[layer];
            q.color.r *= light, q.color.g *= light, q.color.b *= light;
            q.x[0] = q.x[3] = (cx + dx - w) * s;
            q.x[1] = q.x[2] = (cx + dx + w) * s;
            const float top = cy - 2.0f * h * (i == selection() ? 0.5f : 0.35f); // the small ones hang lower
            q.y[0] = q.y[1] = top * s + l.OffsetY();
            q.y[2] = q.y[3] = (top + 2.0f * h) * s + l.OffsetY();
            if (q.x[1] > 0.0f && q.x[0] < l.screenW)
                out->push_back(q);
        }
    }
}

// The PS Vita in place of the page's picture, with the game's pad symbols on its four buttons.
void MenuScreens::BuildPadFace(const MenuLayout& layout, const MenuPage& page, std::vector<MenuQuad>* out) const
{
    const float s = layout.Scale();
    const auto quad = [&](MenuQuadSource source, uint32_t id, float x, float y, float w, float h) {
        MenuQuad q;
        q.source = source;
        q.id = id;
        q.color = {1.0f, 1.0f, 1.0f, page.alpha};
        const float x0 = (x + page.offX) * s, y0 = (y + page.offY) * s + layout.OffsetY();
        q.x[0] = q.x[3] = x0;
        q.x[1] = q.x[2] = x0 + w * s;
        q.y[0] = q.y[1] = y0;
        q.y[2] = q.y[3] = y0 + h * s;
        out->push_back(q);
    };
    uint32_t without = 0u; // lines that would end at no label
    for (uint32_t i = 0u; i < 11u; ++i)
    {
        const uint32_t id = MenuNameId(kMenuVitaLines[i].item);
        for (const MenuItem& it : page.items)
            if (it.nameId == id && !it.visible)
                without |= 1u << i;
    }
    if (data_.controls.Of(ControlAction::View) != 0u)
        without |= 1u << kMenuVitaPairBit;
    quad(MenuQuadSource::Vita, without, kMenuVitaX, kMenuVitaY, kMenuVitaW, kMenuVitaH);
    constexpr MenuPadSymbol kFace[4] = {MenuPadSymbol::Triangle, MenuPadSymbol::Square, MenuPadSymbol::Circle,
                                        MenuPadSymbol::Cross};
    for (int i = 0; i < 4; ++i)
        quad(MenuQuadSource::PadSymbol, static_cast<uint32_t>(kFace[i]), kMenuVitaFace[i][0] - 0.5f * kMenuVitaFaceSize,
             kMenuVitaFace[i][1] - 0.5f * kMenuVitaFaceSize, kMenuVitaFaceSize, kMenuVitaFaceSize);
}

void MenuScreens::Build(const MenuLayout& layout, std::vector<MenuQuad>* out) const
{
    out->clear();
    if (!open_)
        return;
    const uint32_t cache = MenuNameId("GearSelecteurCache"), credits = MenuNameId("PageOptionsCredits");
    for (uint8_t o : order_)
    {
        if (pages_[o].nameId == cache)
            BuildCarousel(layout, out);
        if (showsMap() && pages_[o].nameId == MenuNameId("Map_Cache"))
            BuildMap(layout, out); // between the black of the frame and the splashes at its sides
        else
            BuildMenuPage(layout, pages_[o], out);
        if (screen_ == MenuView::PadLayout && pages_[o].nameId == MenuNameId("PageOptionsControllerConfigS"))
            BuildPadFace(layout, pages_[o], out);
        if (screen_ == MenuView::Credits && pages_[o].nameId == credits)
            BuildCredits(layout, out);
    }
}

} // namespace fuelgx
