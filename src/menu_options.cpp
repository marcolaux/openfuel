// Options of the original's menu: controls, display, audio, bonus codes, credits. The rows, their order and their texts
// are in the pages of the script; which value a row changes and how is in the program (addresses: docs/MENUS.md).
#include "fuelgx/language.h"
#include "fuelgx/music_choice.h"
#include "fuelgx/user_music.h"
#include "fuelgx/menu_screens.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace fuelgx
{

namespace
{

constexpr int32_t kVolumeSteps = 16;       // 0x004957C0, 0x00495880
constexpr float kBrightnessWidth = 313.0f; // the bar moves by four units of its width
constexpr float kBrightnessStep = 4.0f / kBrightnessWidth;
constexpr size_t kCodeLength = 8u;
constexpr int32_t kKeyValid = 10; // after the ten digits
constexpr int32_t kFirstCredit = 14001, kEndOfCredits = 14625;
constexpr float kCreditLine = 30.0f, kCreditSpeed = 50.0f;

// One row: a switch (list box with two texts), a bar, or a choice between names (the port's own).
struct OptionRow
{
    const char* item;  // carries the value
    const char* place; // the arrows stand beside it
    bool MenuOptions::* flag;
    int32_t MenuOptions::* volume;
    int32_t MenuOptions::* choice = nullptr;
    int32_t count = 0, step = 1; // of a choice: it goes round
};
// WeatherPreset in the order of the enum: the original's text, or -1 and the port's own.
constexpr struct { int32_t tt; const char* text; } kWeatherNames[] = {{1004, "Sunny"}, {1005, "Partly Cloudy"}, {1006, "Cloudy"},
    {1022, "Sandstorm"}, {1009, "Heavy Rain"}, {-1, "Golden Hour"}, {-1, "Night"}};
constexpr int32_t kWeatherCount = 7;
constexpr int32_t kMinutesPerDay = 24 * 60, kDaytimeStep = 90;

struct OptionPage
{
    const char* page;
    OptionRow rows[8];
    int32_t count;
};

constexpr OptionPage kSettings = {"PageOptionsControllerSettings", // 0x00492670
    {{"ITEM_ID_VIBRATION_STATE", "ITEM_ID_VIBRATION_STATE", &MenuOptions::vibration, nullptr},
     {"ITEM_ID_DISPLAY_OPTIONS_CAMERA_X_AXIS", "ITEM_ID_DISPLAY_OPTIONS_CAMERA_X_AXIS", &MenuOptions::invertCameraX, nullptr},
     {"ITEM_ID_DISPLAY_OPTIONS_CAMERA_Y_AXIS", "ITEM_ID_DISPLAY_OPTIONS_CAMERA_Y_AXIS", &MenuOptions::invertCameraY, nullptr}}, 3};
constexpr OptionPage kDisplay = {"PageOptionsDisplay", // 0x00492B70; the last two rows are the port's own
    {{"ITEM_ID_DISPLAY_OPTIONS_RACE_INFOS_STATE", "ITEM_ID_DISPLAY_OPTIONS_RACE_INFOS_STATE", &MenuOptions::raceInfo, nullptr},
     {"ITEM_ID_DISPLAY_OPTIONS_RANKING_INFOS_STATE", "ITEM_ID_DISPLAY_OPTIONS_RANKING_INFOS_STATE", &MenuOptions::rankingInfo, nullptr},
     {"ITEM_ID_DISPLAY_OPTIONS_GPS_MAP_STATE", "ITEM_ID_DISPLAY_OPTIONS_GPS_MAP_STATE", &MenuOptions::gps, nullptr},
     {"ITEM_ID_DISPLAY_OPTIONS_SPEED_METER_STATE", "ITEM_ID_DISPLAY_OPTIONS_SPEED_METER_STATE", &MenuOptions::speedMeter, nullptr},
     {"ITEM_ID_DISPLAY_OPTIONS_RACE_KM_MILES", "ITEM_ID_DISPLAY_OPTIONS_RACE_KM_MILES", &MenuOptions::miles, nullptr},
     {"ITEM_ID_DISPLAY_OPTIONS_RECT_BRIGHTNESS_PERCENT", "ITEM_ID_DISPLAY_OPTIONS_BRIGHTNESS_PERCENT", nullptr, nullptr},
     {"ITEM_ID_QUALITY_STATE", "ITEM_ID_QUALITY_STATE", &MenuOptions::performance, nullptr},
     {"ITEM_ID_NAVIGATOR_STATE", "ITEM_ID_NAVIGATOR_STATE", &MenuOptions::navigator, nullptr}}, 8};
constexpr OptionPage kAudio = {"PageOptionsAudio", // 0x00492F20; the last two rows are the port's own
    {{"ITEM_ID_SOUND_VOLUME_PERCENT", "ITEM_ID_RECT1", nullptr, &MenuOptions::sound},
     {"ITEM_ID_MUSIC_VOLUME_PERCENT", "ITEM_ID_RECT2", nullptr, &MenuOptions::music},
     {"ITEM_ID_MUSIC_CHOICE_STATE", "ITEM_ID_MUSIC_CHOICE_STATE", nullptr, nullptr, &MenuOptions::musicChoice, static_cast<int32_t>(MusicChoice::Count)},
     {"ITEM_ID_MINE_VOLUME_STATE", "ITEM_ID_MINE_VOLUME_STATE", nullptr, nullptr, &MenuOptions::mineVolume, kMineVolumeCount}}, 4}; // see RowsShown

// The port's own page, made from the controller settings: their first two rows.
constexpr OptionPage kConditions = {"PortConditions",
    {{"ITEM_ID_VIBRATION_STATE", "ITEM_ID_VIBRATION_STATE", nullptr, nullptr, &MenuOptions::weather, kWeatherCount},
     {"ITEM_ID_DISPLAY_OPTIONS_CAMERA_X_AXIS", "ITEM_ID_DISPLAY_OPTIONS_CAMERA_X_AXIS", nullptr, nullptr, &MenuOptions::daytime,
      kMinutesPerDay, kDaytimeStep}}, 2};

const OptionPage* PageOf(MenuView s)
{
    if (s == MenuView::Conditions)
        return &kConditions;
    return s == MenuView::ControlSettings ? &kSettings : (s == MenuView::Display ? &kDisplay : (s == MenuView::Audio ? &kAudio : nullptr));
}

// The volume of the player's files, the last row of the audio page, is not always there.
int32_t RowsShown(const OptionPage& o, const MenuGameData& d)
{
    const bool mine = MineVolumeShown(static_cast<MusicChoice>(d.options.musicChoice), d.musicFiles[0] + d.musicFiles[1]);
    return &o == &kAudio && !mine ? o.count - 1 : o.count;
}

void SetText(MenuItem* it, const char* text, bool upper = false)
{
    if (!it)
        return;
    it->text = text ? text : "";
    it->hasText = true;
    if (upper)
        MenuUpper(it->text);
}

// An extra row of the port, built from the parts of the page: what lies in the last row is repeated one step lower,
// with the given name label and list box. It goes in front of the arrows, which are drawn on top of the rows.
void AddRow(MenuPage* page, int lastRow, const MenuItem* name, const MenuItem* list, const char* nameId, const char* listId,
            const char* text)
{
    const MenuItem* halo = page->Find("ITEM_ID_HALO", lastRow);
    const MenuItem* upper = page->Find("ITEM_ID_HALO", lastRow - 1);
    if (!halo || !upper || !name || !list)
        return;
    const float step = halo->y - upper->y;
    std::vector<MenuItem> extra;
    extra.push_back(*halo);
    extra[0].nameId = MenuNameId((std::string("ITEM_ID_HALO") + std::to_string(lastRow + 1)).c_str());
    for (const MenuItem& it : page->items) // the bars behind name and value
        if (it.kind == MenuItemKind::Image && it.nameId == MenuNameId("ITEM_ID_UNDEFINED") && it.y >= halo->y && it.y < halo->y + step)
            extra.push_back(it);
    for (MenuItem& it : extra)
        it.y += step;
    extra.push_back(*name);
    extra.back().nameId = MenuNameId(nameId);
    extra.back().y += step;
    SetText(&extra.back(), text);
    extra.push_back(*list);
    extra.back().nameId = MenuNameId(listId);
    size_t at = page->items.size();
    for (size_t i = page->items.size(); i-- > 0u;)
        if (page->items[i].nameId == MenuNameId("ITEM_ID_FLECHE_GAUCHE") || page->items[i].nameId == MenuNameId("ITEM_ID_FLECHE_DROITE"))
            at = i;
    page->items.insert(page->items.begin() + static_cast<std::ptrdiff_t>(at), extra.begin(), extra.end());
}

// Two lines on a dark band below the row that `halo` belongs to, in the smaller letters of `label`.
void AddHint(MenuPage* page, const MenuItem& halo, float step, const MenuItem& label, const char* bandId, const char* id1, const char* id2, float below = 0.92f)
{
    MenuItem band;
    band.nameId = MenuNameId(bandId);
    band.x = halo.x, band.w = halo.w;
    band.y = halo.y + step * below, band.h = step * 1.12f;
    for (MenuColor& c : band.fill)
        c = {0.0f, 0.0f, 0.0f, 0.6f};
    MenuItem line = label;
    line.w = band.w - 2.0f * (label.x - band.x);
    line.h = label.h * 0.8f;
    line.squeeze = true;
    page->items.push_back(band);
    for (int i = 0; i < 2; ++i)
    {
        line.nameId = MenuNameId(i == 0 ? id1 : id2);
        line.y = band.y + step * (0.14f + 0.48f * static_cast<float>(i));
        SetText(&line, "");
        page->items.push_back(line);
    }
}

// MUSIC below the two volumes, with a list box of the display page: the original's, the generated one, the player's, or all in turn.
void AddMusicChoice(MenuPage* page, const MenuPage& display)
{
    const MenuItem* rect = page->Find("ITEM_ID_RECT2");
    const MenuItem* name = page->Find("ITEM_ID_SOUND_NAME2");
    const MenuItem* state = display.Find("ITEM_ID_DISPLAY_OPTIONS_RACE_INFOS_STATE");
    const MenuItem* halo = page->Find("ITEM_ID_HALO2");
    const MenuItem* upper = page->Find("ITEM_ID_HALO1");
    if (!rect || !name || !state || !halo || !upper)
        return;
    const float step = halo->y - upper->y;
    MenuItem list = *state;
    list.x = rect->x, list.y = rect->y + step, list.w = rect->w, list.h = rect->h;
    list.texts = {{MenuNameId("TT_OFF"), 279}, {MenuNameId("TT_ON"), 937}};
    list.focused = false;
    const MenuItem label = *name;
    AddRow(page, 2, &label, &list, "ITEM_ID_MUSIC_CHOICE_NAME", "ITEM_ID_MUSIC_CHOICE_STATE", PortText(PortWord::Music));

    // Below it, while the player's own files are chosen: where they belong, which kinds, how many there are.
    if (const MenuItem* last = page->Find("ITEM_ID_HALO3"))
    {
        const MenuItem third = *last;
        AddHint(page, third, step, label, "ITEM_ID_MUSIC_HINT_BAND", "ITEM_ID_MUSIC_HINT1", "ITEM_ID_MUSIC_HINT2");
    }
}

// MY MUSIC VOLUME below MUSIC, whether it is shown or not.
void AddMineVolume(MenuPage* page)
{
    const MenuItem* halo = page->Find("ITEM_ID_HALO3");
    const MenuItem* upper = page->Find("ITEM_ID_HALO2");
    const MenuItem* name = page->Find("ITEM_ID_MUSIC_CHOICE_NAME");
    const MenuItem* state = page->Find("ITEM_ID_MUSIC_CHOICE_STATE");
    if (!halo || !upper || !name || !state)
        return;
    const float step = halo->y - upper->y, below = halo->y + step;
    MenuItem list = *state;
    list.y += step;
    list.focused = false;
    const MenuItem label = *name;
    AddRow(page, 3, &label, &list, "ITEM_ID_MINE_VOLUME_NAME", "ITEM_ID_MINE_VOLUME_STATE", PortText(PortWord::MusicMineVolume));
    for (MenuItem& it : page->items)
        if (it.kind == MenuItemKind::Image && it.nameId == MenuNameId("ITEM_ID_UNDEFINED") && it.y >= below)
            it.nameId = MenuNameId("ITEM_ID_MINE_VOLUME_BAR"); // To be hidden
}

// GRAPHICS below the brightness: Quality or Performance.
void AddQuality(MenuPage* page)
{
    const MenuItem* name = page->Find("ITEM_ID_BRIGHTNESS_LABEL");
    const MenuItem* state = page->Find("ITEM_ID_DISPLAY_OPTIONS_RACE_KM_MILES");
    const MenuItem* halo = page->Find("ITEM_ID_HALO6");
    const MenuItem* upper = page->Find("ITEM_ID_HALO5");
    if (!name || !state || !halo || !upper)
        return;
    MenuItem list = *state;
    list.y += 2.0f * (halo->y - upper->y);
    const MenuItem label = *name;
    AddRow(page, 6, &label, &list, "ITEM_ID_QUALITY_NAME", "ITEM_ID_QUALITY_STATE", PortText(PortWord::Graphics));
}

// "Hide/Show 3D GPS" below the quality: a row of the port for the switch that Circle turns while driving.
void AddNavigator(MenuPage* page)
{
    const MenuItem* name = page->Find("ITEM_ID_QUALITY_NAME");
    const MenuItem* place = page->Find("ITEM_ID_QUALITY_STATE");
    const MenuItem* state = page->Find("ITEM_ID_DISPLAY_OPTIONS_RACE_INFOS_STATE"); // its NO / YES
    const MenuItem* halo = page->Find("ITEM_ID_HALO7");
    const MenuItem* upper = page->Find("ITEM_ID_HALO6");
    if (!name || !place || !state || !halo || !upper)
        return;
    MenuItem list = *state;
    list.y = place->y + (halo->y - upper->y); // AddRow moves everything but the list box down
    list.focused = false;
    const MenuItem label = *name;
    AddRow(page, 7, &label, &list, "ITEM_ID_NAVIGATOR_NAME", "ITEM_ID_NAVIGATOR_STATE", "");
    if (MenuItem* it = page->Find("ITEM_ID_NAVIGATOR_NAME"))
        it->hasText = false, it->ttId = 1246;
}

// What the two choices of GRAPHICS mean, below the last row while that one is selected. The page is full, so all its rows stand one row
// higher than in the original, whatever is selected: nothing jumps.
void AddQualityHint(MenuPage* page)
{
    const MenuItem* first = page->Find("ITEM_ID_HALO1");
    const MenuItem* halo = page->Find("ITEM_ID_HALO8");
    const MenuItem* upper = page->Find("ITEM_ID_HALO7");
    const MenuItem* name = page->Find("ITEM_ID_QUALITY_NAME");
    if (!first || !halo || !upper || !name)
        return;
    const float step = halo->y - upper->y, top = first->y - 0.5f * step, below = halo->y + step;
    for (MenuItem& it : page->items)
        if (it.y >= top && it.y < below)
            it.y -= step;
    const MenuItem last = *halo, label = *name;
    AddHint(page, last, step, label, "ITEM_ID_QUALITY_HINT_BAND", "ITEM_ID_QUALITY_HINT1", "ITEM_ID_QUALITY_HINT2", 1.02f); // clear of the last row, and ends above the button bar
}

// Two rows of the controller settings, renamed; what belongs to the third is left out.
void MakeConditions(MenuPage* page, const MenuPage& settings)
{
    const uint32_t id = page->nameId;
    const std::string name = page->name;
    *page = settings;
    page->nameId = id;
    page->name = name;
    const MenuItem* third = page->Find("ITEM_ID_HALO3");
    const float below = third ? third->y : 1.0e6f;
    for (MenuItem& it : page->items)
        if (it.y >= below && it.y < below + 40.0f)
            it.visible = false;
    const struct { const char* item; int32_t tt; } kNames[] = {{"ITEM_ID_SETTINGS_NAME1", 1014}, {"ITEM_ID_SETTINGS_NAME2", 826}};
    for (const auto& n : kNames)
        if (MenuItem* it = page->Find(n.item))
            it->ttId = n.tt, it->hasText = false;
}

} // namespace

void MenuScreens::RefreshOptions() // titles, buttons and helps: 0x00495CA0
{
    const char* left = nullptr;
    switch (screen_)
    {
    case MenuView::Controls:
        SetTexts("TT_TOP_TITLE_OPTION_CONTROLLER", nullptr, "TT_ACCEPT_BACK", "TT_BH_OPTIONS_CONTROLS");
        left = "PageOptionsController";
        break;
    case MenuView::PadLayout:
        SetTexts("TT_TOP_TITLE_OPTION_CONTROLLER_CONFIG", nullptr, "TT_MENU_OPTIONS_CONTROLLER", "TT_BH_OPTIONS_CONTROLS_LAYOUT_PAD");
        RefreshPadLayout();
        break;
    case MenuView::CustomConfig:
        // The original's two names of the layout (texts 241 and 242) stand as the title.
        SetTexts(nullptr, data_.controls.IsDefault() ? Tt(241, "Default layout") : Tt(242, "Custom Config"),
                 "TT_MENU_OPTIONS", "TT_BH_OPTIONS_CONTROLS_LAYOUT_PAD");
        RefreshCustomConfig();
        break;
    case MenuView::ControlSettings:
        SetTexts("TT_TOP_TITLE_OPTION_CONTROLLER_SETTINGS", nullptr, "TT_MENU_OPTIONS_VIBRATION", "TT_BH_OPTIONS_CONTROLS_SETTINGS");
        RefreshOptionRows();
        break;
    case MenuView::Display:
        SetTexts("TT_TOP_TITLE_OPTION_DISPLAY", nullptr, "TT_MENU_OPTION_SELECTED", "TT_BH_OPTIONS_DISPLAY");
        RefreshOptionRows();
        break;
    case MenuView::Audio:
        SetTexts("TT_TOP_TITLE_OPTION_AUDIO", nullptr, "TT_MENU_OPTION_SELECTED", "TT_BH_OPTIONS_AUDIO");
        RefreshOptionRows();
        break;
    case MenuView::Conditions:
        SetTexts(nullptr, Tt(1014, "Weather"), "TT_MENU_OPTION_SELECTED", "");
        RefreshOptionRows();
        break;
    case MenuView::BonusCodes:
        SetTexts("TT_TOP_TITLE_OPTION_BONUS_CODES", nullptr, "TT_MENU_OPTION_SELECTED", "TT_BH_OPTIONS_BONUS_CODES");
        RefreshBonusCodes();
        break;
    case MenuView::BonusEntry:
        SetTexts("TT_TOP_TITLE_OPTION_BONUS_CODES", nullptr, "TT_MENU_OPTION_BONUS_RESULT", "TT_BH_OPTIONS_BONUS_CODES");
        RefreshBonusEntry();
        break;
    case MenuView::Credits:
        SetTexts("TT_TOP_TITLE_OPTION_CREDITS", nullptr, "TT_OK", "");
        UsePages({"PageOptionsCredits"});
        break;
    default:
        SetTexts("TT_TOP_TITLE_TOP_OPTIONS", nullptr, "TT_MENU_OPTIONS", "TT_BH_OPTIONS");
        left = "Options";
        break;
    }
    if (screen_ != MenuView::CustomConfig)
        if (MenuItem* bar = Page("BandeauHelp")->Find("ITEM_ID_BUTTONS"))
            bar->hasText = false; // "Custom Config" writes its own while it waits
    if (left && screen_ == MenuView::Tab)
        if (MenuItem* it = LeftEntry("Options", "ITEM_ID_TOPMENU_OPTIONS_AUDIO", "ITEM_ID_TOPMENU_OPTIONS_CONDITIONS"))
            SetText(it, Tt(1014, "Weather"), true);
    if (left && screen_ == MenuView::Tab && (data_.languagesThere & (data_.languagesThere - 1u)) != 0u) // two or more
        if (MenuItem* it = LeftEntry("Options", "ITEM_ID_TOPMENU_OPTIONS_DISPLAY", "ITEM_ID_TOPMENU_OPTIONS_LANGUAGE"))
        {
            // Automatic says which one it came to: the file that is read now.
            const Language* chosen = FindLanguage(data_.language);
            const Language* read = FindLanguage(data_.languageRead);
            const Language* l = chosen ? chosen : (read ? read : &kLanguages[0]);
            const std::string text = std::string(l->word) + ": " + (chosen ? std::string() : std::string(PortText(PortWord::Auto)) + ", ") + l->name;
            SetText(it, text.c_str(), false);
        }
    if (left)
    {
        RefreshLeftMenu(left);
        UsePages({left});
    }
}

bool MenuScreens::IsOptionRows() const { return PageOf(screen_) != nullptr; }

void MenuScreens::RefreshOptionRows() // 0x00495000, 0x004950F0, 0x00495180
{
    const OptionPage& o = *PageOf(screen_);
    MenuPage* p = Page(o.page);
    if (screen_ == MenuView::Conditions && p->items.empty())
    {
        const MenuPage settings = *Page("PageOptionsControllerSettings");
        p = Page(o.page);
        MakeConditions(p, settings);
    }
    if (screen_ == MenuView::Audio && !p->Find("ITEM_ID_HALO3"))
    {
        const MenuPage* display = Page("PageOptionsDisplay");
        p = Page(o.page);
        AddMusicChoice(p, *display);
        AddMineVolume(p);
    }
    if (screen_ == MenuView::Display && !p->Find("ITEM_ID_HALO7"))
    {
        AddQuality(p);
        AddNavigator(p);
        AddQualityHint(p);
    }
    if (screen_ == MenuView::Audio)
    {
        const bool all = data_.options.musicChoice == static_cast<int32_t>(MusicChoice::All);
        const bool mine = all || data_.options.musicChoice == static_cast<int32_t>(MusicChoice::Mine);
        const bool volume = RowsShown(o, data_) == o.count;
        const MenuItem *halo = p->Find("ITEM_ID_HALO3"), *upper = p->Find("ITEM_ID_HALO2"), *band = p->Find("ITEM_ID_MUSIC_HINT_BAND");
        const float step = halo && upper ? halo->y - upper->y : 0.0f; // The hint is below the last row that is shown
        const float down = halo && band ? halo->y + step * (volume ? 1.92f : 0.92f) - band->y : 0.0f;
        for (MenuItem& it : p->items)
        {
            if (it.nameId == MenuNameId("ITEM_ID_MUSIC_HINT_BAND") || it.nameId == MenuNameId("ITEM_ID_MUSIC_HINT1") ||
                it.nameId == MenuNameId("ITEM_ID_MUSIC_HINT2"))
                it.visible = mine, it.y += down;
            else if (it.nameId == MenuNameId("ITEM_ID_MINE_VOLUME_BAR") || it.nameId == MenuNameId("ITEM_ID_MINE_VOLUME_NAME") ||
                     it.nameId == MenuNameId("ITEM_ID_MINE_VOLUME_STATE"))
                it.visible = volume;
        }
        char line[160];
        std::snprintf(line, sizeof(line), PortText(PortWord::MusicFolder), kUserMusicFolder);
        SetText(p->Find("ITEM_ID_MUSIC_HINT1"), line);
        const int used = std::snprintf(line, sizeof(line), "%s. ", kUserMusicFormats);
        std::snprintf(line + used, sizeof(line) - static_cast<size_t>(used), all || data_.musicFiles[0] + data_.musicFiles[1] > 0u ? PortText(PortWord::MusicFiles) : PortText(PortWord::MusicNoFiles),
                      static_cast<unsigned>(data_.musicFiles[0]), static_cast<unsigned>(data_.musicFiles[1]));
        SetText(p->Find("ITEM_ID_MUSIC_HINT2"), line);
    }
    Sel() = std::min(std::max(Sel(), 0), RowsShown(o, data_) - 1);
    for (int32_t i = 0; i < o.count; ++i)
    {
        const OptionRow& row = o.rows[i];
        const bool sel = i == Sel();
        if (MenuItem* halo = p->Find("ITEM_ID_HALO", i + 1))
            halo->visible = sel;
        MenuItem* it = p->Find(row.item);
        if (!it)
            continue;
        it->focused = sel;
        if (row.choice)
        {
            int32_t value = std::min(std::max(data_.options.*row.choice, 0), row.count - 1);
            if (row.choice == &MenuOptions::musicChoice)
                value = static_cast<int32_t>(MusicPlayed(static_cast<MusicChoice>(value), data_.musicPacks));
            char clock[16];
            if (row.choice == &MenuOptions::daytime)
            {
                std::snprintf(clock, sizeof(clock), "%02d:%02d", static_cast<int>(value / 60), static_cast<int>(value % 60));
                SetText(it, clock);
            }
            else if (row.choice == &MenuOptions::mineVolume)
            {
                std::snprintf(clock, sizeof(clock), "%d %%", static_cast<int>(kMineVolumes[value]));
                SetText(it, clock);
            }
            else if (row.choice == &MenuOptions::musicChoice)
                SetText(it, value == 0 ? PortText(PortWord::MusicOriginal) : (value == 1 ? PortText(PortWord::MusicProcedural) : value == 2 ? Tt(121, "ALL") : PortText(PortWord::MusicMine)));
            else
                SetText(it, Tt(kWeatherNames[value].tt, kWeatherNames[value].text));
        }
        else if (row.flag)
            it->textIndex = data_.options.*row.flag ? 1 : 0;
        else if (row.volume)
        {
            const MenuItem* base = p->Find("ITEM_ID_BASE_VOLUME_PERCENT");
            it->w = (base ? base->w : 317.0f) * static_cast<float>(data_.options.*row.volume) / static_cast<float>(kVolumeSteps);
            it->selectable = sel;
        }
        else
        {
            it->w = kBrightnessWidth * std::min(std::max((data_.options.brightness - 0.5f) / 1.5f, 0.0f), 1.0f);
            it->selectable = true;
        }
        const MenuItem* place = p->Find(row.place);
        if (sel && place) // 0x0046F780, 0x0046FA40
            for (const char* name : {"ITEM_ID_FLECHE_GAUCHE", "ITEM_ID_FLECHE_DROITE"})
                if (MenuItem* arrow = p->Find(name))
                    arrow->y = place->y + (place->h - arrow->h) * 0.5f;
    }
    if (screen_ == MenuView::Display)
    {
        const bool chosen = o.rows[Sel()].flag == &MenuOptions::performance;
        for (const char* name : {"ITEM_ID_QUALITY_HINT_BAND", "ITEM_ID_QUALITY_HINT1", "ITEM_ID_QUALITY_HINT2"})
            if (MenuItem* it = p->Find(name))
                it->visible = chosen;
        SetText(p->Find("ITEM_ID_QUALITY_NAME"), PortText(PortWord::Graphics)); // the language may have changed since
        SetText(p->Find("ITEM_ID_QUALITY_STATE"), PortText(data_.options.performance ? PortWord::GraphicsPerformance : PortWord::GraphicsQuality));
        SetText(p->Find("ITEM_ID_QUALITY_HINT1"), PortText(PortWord::GraphicsQualityNote));
        SetText(p->Find("ITEM_ID_QUALITY_HINT2"), PortText(PortWord::GraphicsPerformanceNote));
    }
    UsePages({o.page});
}

void MenuScreens::StepOptionRows(uint32_t keys, MenuEvent* ev)
{
    const OptionPage& o = *PageOf(screen_);
    if (keys & (kMenuUp | kMenuDown)) // stops at both ends
    {
        const int32_t sel = std::min(std::max(Sel() + ((keys & kMenuDown) ? 1 : -1), 0), RowsShown(o, data_) - 1);
        if (sel != Sel())
        {
            Sel() = sel;
            ev->sound = MenuSoundCue::Move;
            Refresh();
        }
        return;
    }
    if (keys & (kMenuLeft | kMenuRight)) // takes effect at once
    {
        const OptionRow& row = o.rows[Sel()];
        const int32_t step = (keys & kMenuRight) ? 1 : -1;
        const MenuOptions before = data_.options;
        if (row.choice == &MenuOptions::musicChoice)
            data_.options.musicChoice = static_cast<int32_t>(MusicBeside(static_cast<MusicChoice>(data_.options.musicChoice), step, data_.musicPacks));
        else if (row.choice == &MenuOptions::mineVolume) // A volume ends at both sides, and louder is to the right
            data_.options.mineVolume = MineVolumeIn(MineVolumeIn(data_.options.mineVolume) - step);
        else if (row.choice)
            data_.options.*row.choice = (data_.options.*row.choice + row.count + step * row.step) % row.count;
        else if (row.flag)
            data_.options.*row.flag = !(data_.options.*row.flag);
        else if (row.volume)
            data_.options.*row.volume = std::min(std::max(data_.options.*row.volume + step, 0), kVolumeSteps);
        else
        {
            const float part = (data_.options.brightness - 0.5f) / 1.5f + static_cast<float>(step) * kBrightnessStep;
            data_.options.brightness = 0.5f + 1.5f * std::min(std::max(part, 0.0f), 1.0f);
        }
        if (data_.options == before)
            return;
        ev->kind = MenuEventKind::SetOptions;
        ev->sound = MenuSoundCue::Move;
        Refresh();
        return;
    }
    if (keys & kMenuAccept)
    {
        ev->kind = MenuEventKind::SetOptions;
        ev->value = 1; // to be saved
        ev->sound = MenuSoundCue::Confirm;
        screen_ = Parent();
        Refresh();
    }
}

void MenuScreens::UndoOptions(MenuEvent* ev) // 0x00492AE0, 0x00492EB0, 0x00492F00
{
    data_.options = optionsBefore_;
    ev->kind = MenuEventKind::SetOptions;
    ev->extra = 1;
    screen_ = Parent();
}

// What the actions of "Custom Config" are called (the console pages of the original), in the order of ControlAction. The
// view is the port's "Change camera" instead of the original's "Change view" (text 1257).
constexpr int32_t kActionText[kControlActions] = {1243, 1244, 1245, 1247, 1246, -1, 1249};
constexpr const char* kActionFallback[kControlActions] = {"Accelerate", "Brake/Reverse", "Handbrake", "Respawn", "Hide/Show 3D GPS", "", "Map"};

const char* MenuScreens::ActionName(ControlAction a) const
{
    const size_t i = static_cast<size_t>(a);
    return a == ControlAction::View ? PortText(PortWord::ChangeCamera) : Tt(kActionText[i], kActionFallback[i]);
}

// The page's picture and lines are a PlayStation pad's. The port hides them and draws a PS Vita with its own lines
// (BuildPadFace); the labels, named with the original's texts, go to the ends of those. They show what the buttons do.
void MenuScreens::RefreshPadLayout()
{
    MenuPage* p = Page("PageOptionsControllerConfigS");
    // The port's own line: the one thing done with two buttons, in the free place at the lower left
    constexpr const char* kPair = "ITEM_ID_PORT_PAIR";
    if (const MenuItem* label = p->Find("ITEM_ID_CROSS"); label && !p->Find(kPair))
    {
        MenuItem pair = *label;
        pair.nameId = MenuNameId(kPair);
        p->items.push_back(pair);
    }
    const struct { const char* item; uint32_t button; } kButtons[] = {
        {"ITEM_ID_LEFT_FRONT", platform::kPadL1}, {"ITEM_ID_RIGHT_FRONT", platform::kPadR1}, {"ITEM_ID_CROSS", platform::kPadConfirm},
        {"ITEM_ID_SQUARE", platform::kPadSquare}, {"ITEM_ID_TRIANGLE", platform::kPadTriangle}, {"ITEM_ID_ROUND", platform::kPadBack},
        {"ITEM_ID_SELECT", platform::kPadSelect}};
    const auto action = [this](uint32_t button) {
        const ControlAction a = data_.controls.Holder(button);
        return a == ControlAction::Count ? std::string() : std::string(ActionName(a));
    };
    for (const auto& b : kButtons)
        if (MenuItem* it = p->Find(b.item))
        {
            const std::string text = action(b.button);
            SetText(it, text.c_str());
            it->visible = !text.empty();
        }
    const struct { const char* item; int32_t tt; } kFixed[] = {
        {"ITEM_ID_PRESS_START", 1248}, {"ITEM_ID_LEFT_ANALOGIC_STICK", 1238}, {"ITEM_ID_RIGHT_ANALOGIC_STICK", 1250}};
    for (const auto& use : kFixed)
        if (MenuItem* it = p->Find(use.item))
            it->ttId = use.tt, it->hasText = false;
    // The d-pad steers and leans ("Steer/Lean"). Up and down may have an action; with both given away only the first word
    // stays, in any language.
    if (MenuItem* it = p->Find("ITEM_ID_PAD"))
    {
        const std::string both = Tt(1238, "Steer/Lean");
        const bool leans = action(platform::kPadUp).empty() || action(platform::kPadDown).empty();
        std::string text = leans ? both : both.substr(0u, both.find('/'));
        for (uint32_t button : {platform::kPadUp, platform::kPadDown})
            if (const std::string extra = action(button); !extra.empty())
                text += "/" + extra;
        SetText(it, text.c_str());
    }
    for (MenuItem& it : p->items)
        if (it.kind == MenuItemKind::FillRect || it.kind == MenuItemKind::Image)
            it.visible = false;
    p->Show("ITEM_ID_LEFT_BACK", false); // buttons the PS Vita does not have
    p->Show("ITEM_ID_RIGHT_BACK", false);
    for (const MenuVitaLine& l : kMenuVitaLines)
        if (MenuItem* it = p->Find(l.item))
        {
            it->alignH = l.left ? 2.0f : 0.0f;
            it->x = l.left ? l.x[3] - 6.0f - it->w : l.x[3] + 6.0f;
            it->y = l.y[3] - 0.5f * it->h;
        }
    if (MenuItem* it = p->Find(kPair)) // the camera view, until it has a button of its own and is named there
    {
        SetText(it, (std::string("STR_MENU_L1 + START: ") + ActionName(ControlAction::View)).c_str());
        it->visible = data_.controls.Of(ControlAction::View) == 0u;
        it->alignH = 2.0f;
        it->w = 296.0f; // to the edge of the picture; the longer languages are pressed together a little
        it->squeeze = true;
        it->x = kMenuVitaPair[0] - 6.0f - it->w;
        it->y = kMenuVitaPair[1] - 0.5f * it->h;
    }
    UsePages({"PageOptionsControllerConfigS"});
}

// "Custom Config": the original's list page with its title row and one row per action, built from the two templates, and
// "Default controls" at the end. Which button does what is in data_.controls.
void MenuScreens::RefreshCustomConfig()
{
    constexpr int32_t kRows = kControlActions + 1; // the actions and the way back to the defaults
    constexpr float kRowStep = 36.0f;
    MenuPage* base = Page("PageOptionsControllerConfigChange");
    for (const char* name : {"ITEM_ID_FLECHE_DOWN", "ITEM_ID_FLECHE_UP", "ITEM_ID_OPT_CTRL_CHANGE_ITEM_FIRST"})
        base->Show(name, false); // all rows fit
    const MenuItem* first = base->Find("ITEM_ID_OPT_CTRL_CHANGE_ITEM_FIRST");
    const float top = first ? first->y : 250.0f;

    const auto copy = [this](const char* name, const char* templateName) {
        MenuPage* p = Page(name);
        if (p->items.empty())
        {
            const MenuPage tmpl = *Page(templateName);
            p = Page(name);
            const uint32_t id = p->nameId;
            const std::string kept = p->name;
            *p = tmpl;
            p->nameId = id;
            p->name = kept;
        }
        return p;
    };
    Sel() = std::min(std::max(Sel(), 0), kRows - 1);
    order_.push_back(static_cast<uint8_t>(Page("PageOptionsControllerConfigChange") - pages_.data()));
    for (int32_t i = 0; i < kRows; ++i)
    {
        char name[24];
        std::snprintf(name, sizeof(name), "PortControlsRow%d", static_cast<int>(i));
        MenuPage* row = copy(name, "PageOptionsControllerConfigChangeB");
        row->offY = top + kRowStep * static_cast<float>(i);
        const bool sel = i == Sel();
        if (MenuItem* halo = row->Find("ITEM_ID_HALO"))
            halo->visible = sel;
        row->Show("ITEM_ID_OPT_CTRL_BOX", false);
        const bool reset = i == kControlActions;
        const ControlAction a = static_cast<ControlAction>(i);
        if (MenuItem* command = row->Find("ITEM_ID_OPT_CTRL_CH_COMMAND"))
        {
            SetText(command, reset ? Tt(1237, "Default controls") : ActionName(a));
            command->focused = sel;
        }
        if (MenuItem* value = row->Find("ITEM_ID_OPT_CTRL_CH_ACTION"))
        {
            const std::string text = reset ? std::string() : (capturing_ && sel ? "..." : ControlButtonsText(a, data_.controls.Of(a)));
            SetText(value, text.c_str());
        }
        order_.push_back(static_cast<uint8_t>(row - pages_.data()));
    }
    if (MenuItem* bar = Page("BandeauHelp")->Find("ITEM_ID_BUTTONS"))
    {
        bar->hasText = false;
        if (capturing_) // only START does not become the button
        {
            SetText(bar, (std::string(Tt(15544, "Waiting for a new key.")) + "  STR_MENU_START " + Tt(15510, "Cancel")).c_str());
            bar->visible = true;
        }
    }
}

void MenuScreens::StepCustomConfig(uint32_t keys, MenuEvent* ev)
{
    constexpr int32_t kRows = kControlActions + 1;
    if (capturing_)
    {
        if (keys & kMenuStart)
        {
            capturing_ = false;
            ev->sound = MenuSoundCue::Back;
            Refresh();
            return;
        }
        uint32_t button = padPressed_ & kBindableButtons;
        if (button == 0u)
            return;
        button &= ~button + 1u; // of two at once the lower one
        capturing_ = false;
        if (data_.controls.Assign(static_cast<ControlAction>(Sel()), button))
        {
            ev->kind = MenuEventKind::SetControls;
            ev->sound = MenuSoundCue::Confirm;
        }
        else
        {
            OpenPopup(MenuPopup::KeyUsed);
            ev->sound = MenuSoundCue::PopupOpen;
        }
        Refresh();
        return;
    }
    if (keys & (kMenuUp | kMenuDown)) // goes round
    {
        Sel() = (Sel() + ((keys & kMenuDown) ? 1 : kRows - 1)) % kRows;
        ev->sound = MenuSoundCue::Move;
        Refresh();
        return;
    }
    if (!(keys & kMenuAccept))
        return;
    ev->sound = MenuSoundCue::Confirm;
    if (Sel() == kControlActions)
    {
        if (!data_.controls.IsDefault())
        {
            data_.controls = ControlBindings();
            ev->kind = MenuEventKind::SetControls;
        }
    }
    else
        capturing_ = true;
    Refresh();
}

void MenuScreens::RefreshBonusCodes() // 0x00494A40, 0x00494D40
{
    MenuPage* p = Page("PageOptionsBonusCodes");
    for (int32_t i = 1; p->Find("ITEM_ID_BONUS_CODE_NAME", i); ++i)
    {
        const MenuBonus* b = i <= static_cast<int32_t>(data_.bonuses.size()) ? &data_.bonuses[static_cast<size_t>(i - 1)] : nullptr;
        const bool open = b && b->unlocked;
        if (MenuItem* bar = p->Find("ITEM_ID_BONUS_CODE_BARRE", i))
            bar->selectable = open;
        if (MenuItem* state = p->Find("ITEM_ID_BONUS_CODE_STATE", i))
            state->textIndex = open ? 1 : 0;
        MenuItem* name = p->Find("ITEM_ID_BONUS_CODE_NAME", i);
        const size_t text = open ? 1u : 0u;
        const int32_t tt = open && b->nameTt >= 0 ? b->nameTt : (text < name->texts.size() ? name->texts[text].ttId : -1);
        SetText(name, Tt(tt), true);
        if (MenuItem* picture = p->Find("ITEM_ID_BONUS_CODE_PICT", i))
        {
            picture->visible = open && b->picture != 0u;
            if (picture->visible)
                std::fill(std::begin(picture->material), std::end(picture->material), b->picture);
        }
    }
    UsePages({"PageOptionsBonusCodes"});
}

void MenuScreens::RefreshBonusEntry() // 0x00493320
{
    MenuPage* p = Page("PageOptionsBonusCodesKeyboard");
    char digit[2] = "0";
    for (int32_t i = 0; i < kKeyValid; ++i)
        if (MenuItem* key = p->Find("ITEM_ID_KEY_", i))
        {
            digit[0] = static_cast<char>('0' + i);
            SetText(key, digit);
            key->focused = i == Sel();
        }
    if (MenuItem* valid = p->Find("ITEM_ID_KEY_VALID"))
        valid->focused = Sel() == kKeyValid;
    SetText(p->Find("ITEM_ID_BONUS_CODE_ENTERED"), code_.c_str());
    UsePages({"PageOptionsBonusCodesKeyboard"});
}

void MenuScreens::StepBonusEntry(uint32_t keys, MenuEvent* ev) // 0x00493320, 0x00493580
{
    if (keys & (kMenuLeft | kMenuRight))
    {
        Sel() = (Sel() + ((keys & kMenuRight) ? 1 : kKeyValid)) % (kKeyValid + 1);
        ev->sound = MenuSoundCue::Move;
    }
    else if (keys & kMenuErase)
    {
        ev->sound = code_.empty() ? MenuSoundCue::Invalid : MenuSoundCue::Back;
        if (!code_.empty())
            code_.pop_back();
    }
    else if ((keys & kMenuAccept) && Sel() < kKeyValid)
    {
        ev->sound = code_.size() < kCodeLength ? MenuSoundCue::Confirm : MenuSoundCue::Invalid;
        if (code_.size() < kCodeLength)
            code_.push_back(static_cast<char>('0' + Sel()));
    }
    else if (keys & kMenuAccept)
    {
        bonusWon_ = -1;
        for (size_t i = 0; i < data_.bonuses.size() && !code_.empty(); ++i)
            if (data_.bonuses[i].code == code_)
                bonusWon_ = static_cast<int32_t>(i);
        if (bonusWon_ >= 0)
        {
            data_.bonuses[static_cast<size_t>(bonusWon_)].unlocked = true;
            ev->kind = MenuEventKind::BonusCode;
            ev->value = bonusWon_;
        }
        OpenPopup(bonusWon_ >= 0 ? MenuPopup::BonusWon : MenuPopup::BonusFailed);
        ev->sound = MenuSoundCue::PopupOpen;
    }
    else
        return;
    Refresh();
}

void MenuScreens::LeaveBonusEntry() // 0x00492110
{
    code_.clear();
    screen_ = MenuView::Tab;
}

void MenuScreens::StepCredits(uint32_t keys, float dt, MenuEvent* ev) // 0x004934F0
{
    creditsTime_ += dt;
    const MenuItem* box = Page("PageOptionsCredits")->Find("ITEM_ID_CREDITS_RECT");
    const float height = box ? box->h : 0.0f;
    const float end = height + kCreditLine * static_cast<float>(kEndOfCredits - kFirstCredit + 1);
    const bool over = creditsTime_ * kCreditSpeed > end;
    if (!(keys & kMenuAccept) && !over)
        return;
    if (!over)
        ev->sound = MenuSoundCue::Confirm;
    screen_ = MenuView::Tab;
    Refresh();
}

void MenuScreens::BuildCredits(const MenuLayout& l, std::vector<MenuQuad>* out) const // 0x004938D0
{
    const MenuPage* page = Page("PageOptionsCredits");
    const MenuItem* box = page ? page->Find("ITEM_ID_CREDITS_RECT") : nullptr;
    if (!box || !l.small)
        return;
    const float top = box->y, bottom = box->y + box->h, moved = creditsTime_ * kCreditSpeed;
    for (int32_t i = std::max(0, static_cast<int32_t>((moved - box->h) / kCreditLine) - 1); i <= kEndOfCredits - kFirstCredit; ++i)
    {
        const float y = bottom + kCreditLine * static_cast<float>(i) - moved;
        if (y >= bottom)
            break;
        const char* text = y + kCreditLine > top ? Tt(kFirstCredit + i, nullptr) : nullptr;
        if (!text || text[0] == '$')
            continue;
        MenuItem& it = creditLine_;
        // Comes and goes over one line at both edges.
        it.alpha = std::min(std::max(std::min((y + kCreditLine - top) / kCreditLine, (bottom - y) / kCreditLine), 0.0f), 1.0f);
        it.y = y;
        if (std::strncmp(text, "BITMAP_", 7) == 0)
        {
            it.kind = MenuItemKind::Image;
            it.x = 1280.0f * 0.475f;
            it.w = it.h = 1280.0f * 0.05f;
            it.fill[0] = {1.0f, 1.0f, 1.0f, 1.0f};
            it.material[0] = MenuNameId(text);
            it.sizeOff[0] = it.w, it.sizeOff[1] = it.h;
        }
        else
        {
            it.kind = MenuItemKind::Label;
            it.x = box->x;
            it.w = box->w;
            it.h = l.small->capHeight;
            it.alignH = 1.0f;
            it.style = 1 << 1; // shadow
            it.effect = 2.0f;
            it.fill[0] = {0.0f, 0.0f, 0.0f, 1.0f};
            it.ink[0] = {1.0f, 1.0f, 1.0f, 1.0f};
            it.colorMarks = true;
            it.hasText = true;
            it.text.assign(text);
        }
        BuildMenuItem(l, *page, it, out);
        it.alignH = 0.0f;
    }
}

} // namespace fuelgx
