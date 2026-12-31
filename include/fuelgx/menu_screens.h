#pragma once
// The menus of the original game: main menu, camp menu, pause and garage. One component for all of them, as in the
// original. It knows the pages, their flow and their input; everything about the game comes in through MenuGameData and
// goes out as MenuEvent. Portable, no drawing API. Flow, addresses and open points: docs/MENUS.md.

#include "fuelgx/controls.h"
#include "fuelgx/menu_editor.h"
#include "fuelgx/menu_map.h"
#include "fuelgx/menu_profile.h"
#include "fuelgx/menu_script.h"
#include "fuelgx/world_scene.h"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace fuelgx
{

enum class MenuMode : uint8_t // 0x0046E650
{
    FreeRide,      // outside a camp
    Camp,
    CareerRace,
    ChallengeRace,
};

enum class MenuTab : uint8_t // order of the icons; the original has one more for online play
{
    Race,
    Garage,
    Map,
    Profile,
    Options,
    Editor,
    Count,
};

enum class MenuView : uint8_t
{
    Tab, // left menu of the selected tab
    // Race tab
    Career,
    Mood,
    Challenges,
    ChallengeText,
    Camps,
    // Options tab
    Controls,
    PadLayout,
    ControlSettings,
    Display,
    Audio,
    BonusCodes,
    BonusEntry,
    Credits,
    Conditions, // the port's own: weather and time of day
    // Profile tab
    ProfileGeneral,
    ProfileCollection,
    ProfileCompletion,
    // Garage tab
    Vehicle,
    Livery,
    Paint,
    Driver,
    DriverHead,
    DriverChest,
    DriverLegs,
    HeadType,
    HeadLivery,
    ChestType,
    ChestLivery,
    LegsType,
    LegsLivery,
    Skin,
    // Race editor tab (at the end: reference lists name the screens above by number)
    EditorList,
    EditorMap,
    CustomConfig,
    ProfileTrophies, // "Custom Config": which button does what
    Count,
};

enum class MenuPopup : uint8_t
{
    None,
    LeaveRace,     // TT_PAGE_RACE_YES_NO
    BuyVehicle,    // TT_PAGE_VEHICLE_YES_NO
    TooExpensive,  // TT_PAGE_VEHICLE_IS_TOO_EXPENSIVE
    AlreadyInCamp, // TT_HUB_ALREADY_IN_CAMP
    Save,          // TT_AUTO_SAVE_OVERWRITE
    Saved,         // TT_SAVE_COMPLETED_SUCCESSFULLY
    Unsaved,       // TT_AUDIO_DISPLAY_CONFIRMATION
    BonusWon,      // TT_BONUS_CODE1..6
    BonusFailed,   // TT_BONUS_CODE_FAILED
    EditorValid,   // TT_PAGE_EDITOR_RACE_IS_VALID
    EditorInvalid, // TT_PAGE_EDITOR_RACE_IS_INVALID_IN_*
    EditorDelete,  // TT_PAGE_EDITOR_DELETE_THIS_RACE_YESNO
    EditorDeleted, // TT_PAGE_EDITOR_RACE_HAS_BEEN_DELETED
    KeyUsed,       // text 15560: the button has an action already
    Damocles,      // TT_PAGE_VEHICLE_DAMOCLES
    GoThere,       // TT_ARE_YOU_SURE_YOU_WANT_TO_GO_THERE: another camp was chosen
    HubLocked,     // TT_PAGE_HUB_ALERT: driven into the camp of a zone that is closed; closes the menu
};

// The Damocles may only be driven in this challenge (0x00479130).
inline constexpr uint32_t kDamoclesMesh = ConstZounaNameId("MESH_ID_BONUS_ROAD_3");
inline constexpr uint32_t kDamoclesRace = ConstZounaNameId("TTCsaltlake");

constexpr int32_t kMenuMedalNone = 3; // 0 gold (legend), 1 silver (expert), 2 bronze (rookie), 3 none

struct MenuRace
{
    int32_t nameTt = -1;
    std::string name;        // when there is no text
    int32_t event = -1;      // given back in the event
    int32_t medal = kMenuMedalNone;
    int32_t entrants = 1;
    int32_t typeTt = -1;
    int32_t surfaceTt = -1;
    int32_t vehicleTt = -1;
    int32_t fuel[3] = {0, 0, 0}; // legend, expert, rookie
    int32_t textTt = -1;         // challenges: what to do
    std::vector<uint8_t> fits;   // per entry of MenuGameData::vehicles
    bool damocles = false;       // kDamoclesRace
};

struct MenuCamp
{
    int32_t nameTt = -1;
    std::string name;
    int32_t id = -1;
};

struct MenuVehicle
{
    std::string name;
    uint32_t meshId = 0;     // name id of "MESH_ID_..."; the liveries are called "<that>_LIV<n>"
    uint32_t picture = 0;    // material of the small picture
    int32_t id = -1;
    bool available = false;  // unlocked: listed (original +0)
    bool owned = false;      // original +1
    int32_t price = 0;
    float values[7] = {};    // speed, acceleration, grip, brake, reliability, asphalt, off-road
    int32_t liverySets = 1;  // bit n: set n (three liveries) is known
    int32_t livery = 0;
    int32_t paint = 0;
    std::vector<MenuColor> paints;
};

struct MenuDriverLivery
{
    uint32_t part = 0; // name id of "HEAD1", "BODY1", "CHEST2", "LEGS1"
    int32_t slot = 1;
    int32_t nameTt = -1;
    bool unlocked = false;
};

enum class MenuDriverPart : uint8_t
{
    Head,
    Chest,
    Legs,
    Count,
};

struct MenuDriver
{
    int32_t types[3] = {9, 5, 3};
    int32_t type[3] = {1, 1, 1};
    int32_t livery[3] = {1, 1, 1}; // 1-based: 3 * (slot - 1) + colour
    int32_t skin = 1;              // 1..3
    std::vector<MenuDriverLivery> liveries;
};

struct MenuOptions
{
    bool raceInfo = true, rankingInfo = true, gps = true, speedMeter = true, miles = true;
    float brightness = 1.0f; // 0.5 to 2
    bool vibration = true, invertCameraX = false, invertCameraY = false;
    int32_t sound = 8, music = 8; // 0..16
    int32_t musicChoice = 0;      // the port's own, MusicChoice
    int32_t mineVolume = 0;       // the port's own, place in kMineVolumes
    bool performance = false;     // the port's own, else Quality
    bool navigator = true;        // "Hide/Show 3D GPS": a pad button in the original, a row here
    // The port's own page "Weather": the world as it is now, not kept in the profile.
    int32_t weather = 0;          // WeatherPreset
    int32_t daytime = 0;          // minutes after midnight
    bool operator==(const MenuOptions& o) const
    {
        return raceInfo == o.raceInfo && rankingInfo == o.rankingInfo && gps == o.gps && speedMeter == o.speedMeter && miles == o.miles &&
               brightness == o.brightness && vibration == o.vibration && invertCameraX == o.invertCameraX &&
               invertCameraY == o.invertCameraY && sound == o.sound && music == o.music &&
               musicChoice == o.musicChoice && mineVolume == o.mineVolume && performance == o.performance && navigator == o.navigator && weather == o.weather && daytime == o.daytime;
    }
};

struct MenuBonus // something a code unlocks
{
    std::string code;
    int32_t nameTt = -1;  // when it is not the text of the page
    uint32_t picture = 0; // material
    bool unlocked = false;
};

struct MenuGameData
{
    MenuMode mode = MenuMode::FreeRide;
    int32_t campNameTt = -1; // zone the player is in
    std::string campName;
    int32_t campId = -1;
    bool campOpen = false;   // enough stars
    bool campVisited = false;
    int32_t stars = 0, maxStars = 0, fuel = 0;
    std::vector<MenuRace> career;
    std::vector<MenuRace> challenges; // found ones only
    std::vector<MenuCamp> camps;      // open ones only
    std::vector<MenuVehicle> vehicles; // in the order of the garage (texts 3401 to 3475)
    int32_t vehicle = 0;               // the one in use
    MenuDriver driver;
    MenuOptions options;
    bool musicPacks = true;         // there is procedural music: PROCEDURAL is offered
    uint32_t musicFiles[2] = {};    // of the player's own music, for free ride and for races, counted when that is chosen
    ControlBindings controls;
    int32_t language = 0;           // chosen ttNN.pc; 0: the console's
    int32_t languageRead = 1;       // the file the texts are from
    uint32_t languagesThere = 0u;   // bit per kLanguages entry whose file was copied
    std::vector<MenuBonus> bonuses; // vehicles, vehicle liveries, driver liveries
    // What the world was set to last; the game compares `options` with it.
    int32_t appliedWeather = 0, appliedDaytime = 0;
    MenuMapData map;
    MenuEditorData editor;
    // A custom race being placed while driving (free ride only).
    bool placingRace = false;
    uint32_t placedCheckpoints = 0u;
    MenuProfile profile;
};

enum MenuKey : uint32_t
{
    kMenuUp = 1u,
    kMenuDown = 2u,
    kMenuLeft = 4u,
    kMenuRight = 8u,
    kMenuAccept = 16u,
    kMenuBack = 32u,
    kMenuPrevTab = 64u,
    kMenuNextTab = 128u,
    kMenuStart = 256u,
    kMenuErase = 512u, // third button of the original's pads: backspace
    kMenuTarget = 1024u, // MENU_CANCEL of the original: the GPS target on the map
    kMenuAlt = kMenuTarget, // the same button (Square) on the pages after a race
};

enum class MenuEventKind : uint8_t
{
    None,
    Close,          // back to the game
    StartCareer,    // value = MenuRace::event, extra = medal to win (0..2)
    StartChallenge, // value = MenuRace::event
    RestartRace,
    LeaveRace,      // on to free ride
    GoToCamp,       // value = MenuCamp::id
    Save,
    UseVehicle,     // value = index
    BuyVehicle,     // value = index
    SetLivery,      // value = livery from 0, extra = vehicle index
    SetPaint,       // value = paint from 0, extra = vehicle index
    SetDriver,      // MenuGameData::driver has changed
    SetOptions,     // MenuGameData::options has changed; value 1: accepted, to be saved; extra 1: taken back
    PlaceRace,      // start placing a custom race, or finish the one being placed
    BonusCode,      // value = index into MenuGameData::bonuses
    SetGpsTarget,   // value, extra = world x and z in metres
    ClearGpsTarget,
    FlyToHeliport,  // value, extra = world x and z; `zone` below
    EditorSave,     // value = slot; MenuGameData::editor holds the race
    EditorDelete,   // value = slot
    EditorTry,      // value = slot
    SetControls,
    SetLanguage,    // MenuGameData::controls has changed; to be saved
};

enum class MenuSoundCue : uint8_t
{
    None,
    Confirm,
    Back,
    Move,
    TabNext,
    TabPrevious,
    Invalid,
    PopupOpen,
    PopupClosed,
    Start,
};

struct MenuEvent
{
    MenuEventKind kind = MenuEventKind::None;
    int32_t value = 0;
    int32_t extra = 0;
    MenuSoundCue sound = MenuSoundCue::None;
    int32_t zone = 0; // FlyToHeliport
};

// The events after which the profile is written: a game on the PS Vita is closed with the PS button, at any time and without a
// word to the game, so nothing the player has chosen may wait for a later write. (FUEL.exe writes at QUIT GAME, which the
// port does not have, and after a teleport.) The other events that write do so where they are carried out.
constexpr bool MenuEventWritesProfile(MenuEventKind k)
{
    return k == MenuEventKind::GoToCamp || k == MenuEventKind::FlyToHeliport || k == MenuEventKind::UseVehicle ||
           k == MenuEventKind::SetLivery || k == MenuEventKind::SetPaint || k == MenuEventKind::SetDriver;
}

class MenuScreens
{
public:
    using TextSource = const char* (*)(void* user, int32_t ttId);
    MenuScreens(MenuScript* script, TextSource text, void* user) : script_(script), text_(text), textUser_(user) {}

    // Opens at the first entry of the first tab, as the original always does.
    void Open(MenuGameData&& data);
    // Shows a screen directly (reference pictures, automated run).
    void Show(MenuTab tab, MenuView screen, int32_t selection);
    void ShowPopup(MenuPopup popup) { OpenPopup(popup); Refresh(); }
    // A box by itself over the stopped game, with no menu page, header or bottom bar: what the game puts up out of the
    // ride (0x0047DA10). Only its answer is left, and START answers it too; the event is MenuEventKind::Close.
    void ShowAlone(MenuPopup popup) { alone_ = true; ShowPopup(popup); }
    bool alone() const { return alone_; }
    void Close();
    bool isOpen() const { return open_; }

    // One frame. `keys` are MenuKey bits that went down (or repeat) in this frame.
    MenuEvent Step(const MenuLayout& layout, uint32_t keys, float dt);
    void Build(const MenuLayout& layout, std::vector<MenuQuad>* out) const;
    // Name ids of every material the current screen can show, for loading them.
    void CollectMaterials(std::vector<uint32_t>* out) const;
    // Changes whenever CollectMaterials may answer differently.
    uint32_t materialRevision() const { return revision_; }

    // The buttons that went down in this frame, once a frame before Step: what "Custom Config" takes as a new button.
    void SetPadPressed(uint32_t pressed) { padPressed_ = pressed; }
    bool capturingButton() const { return capturing_; }
    // The sticks on the map, once a frame before Step: move in -1..1 (y down), zoom in -1..1 (negative: closer).
    void SetMapSticks(float moveX, float moveY, float zoom) { stickX_ = moveX, stickY_ = moveY, stickZoom_ = zoom; }
    const MapView& mapView() const { return mapView_; }
    uint32_t mapZone() const { return mapZone_; }
    MapPoint mapCursor() const { return mapCursor_; }
    int32_t mapHover() const { return mapHover_; } // index into MenuMapData::items
    void PlaceMapItem(size_t index, MapPoint pos);  // a truck or Maverick, once it is known where it drives
    const EditorSession& editor() const { return editor_; }

    MenuTab tab() const { return tab_; }
    MenuView screen() const { return screen_; }
    MenuPopup popup() const { return popup_; }
    int32_t selection() const { return selection_[static_cast<size_t>(screen_)]; }
    // The 3D side: which vehicle or driver stands on the right.
    bool showsVehicle() const;
    bool showsDriver() const;
    int32_t previewVehicle() const;
    int32_t previewLivery() const;
    int32_t previewPaint() const;
    MenuDriver previewDriver() const;
    // A map is on the screen: the left stick moves its cursor.
    bool showsMap() const { return tab_ == MenuTab::Map || screen_ == MenuView::EditorMap; }

    MenuGameData& data() { return data_; }
    const MenuGameData& data() const { return data_; }
    // New data for the open menu. What the player has set only in the menu so far stays: the vehicle for the race they
    // chose, and the options while their page is open.
    void Update(MenuGameData&& data);
    // After the game changed `data()`.
    void Refresh();

private:
    struct Picture // entry of a carousel
    {
        uint32_t material[4] = {0u, 0u, 0u, 0u};
        MenuColor color[4];
        int32_t value = 0;
        int32_t nameTt = -1;
        bool known = true;
    };
    struct Carousel
    {
        const char* ref[4] = {nullptr, nullptr, nullptr, nullptr}; // item that gives the place of each layer
        float width[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        float spacing = 1.0f; // of the item's width
        int32_t layers = 0;
    };

    MenuPage* Page(const char* name);
    const MenuPage* Page(const char* name) const;
    void UsePages(std::initializer_list<const char*> names);
    void Go(MenuView screen);
    void OpenPopup(MenuPopup popup);
    void SetTexts(const char* titleName, const char* dynTitle, const char* buttons, const char* help);
    void RefreshTabs(bool subPage);
    void RefreshLeftMenu(const char* pageName);
    // An entry of the port in a left menu, made from the one above it. Nullptr when that one is missing.
    MenuItem* LeftEntry(const char* pageName, const char* after, const char* name);
    void RefreshRaceRows();
    void RefreshRaceInfo(const char* pageName, const MenuRace& race);
    void RefreshMood();
    void RefreshCamps();
    void RefreshPictures();
    void RefreshPopup();
    // menu_profile.cpp
    bool IsProfile() const;
    void RefreshProfile();
    void RefreshStatistics();
    void RefreshProfileList();
    void StepProfile(uint32_t keys, MenuEvent* ev);
    // menu_options.cpp
    bool IsOptionRows() const;
    void RefreshOptionRows();
    void RefreshPadLayout();
    const char* ActionName(ControlAction a) const;
    void RefreshCustomConfig();
    void StepCustomConfig(uint32_t keys, MenuEvent* ev);
    void RefreshBonusCodes();
    void RefreshBonusEntry();
    void RefreshOptions();
    void StepOptionRows(uint32_t keys, MenuEvent* ev);
    void StepBonusEntry(uint32_t keys, MenuEvent* ev);
    void StepCredits(uint32_t keys, float dt, MenuEvent* ev);
    void UndoOptions(MenuEvent* ev);
    void LeaveBonusEntry();
    void BuildCredits(const MenuLayout& layout, std::vector<MenuQuad>* out) const;
    void BuildPadFace(const MenuLayout& layout, const MenuPage& page, std::vector<MenuQuad>* out) const;
    void BuildCarousel(const MenuLayout& layout, std::vector<MenuQuad>* out) const;
    // menu_map_page.cpp
    void OpenMap();
    void RefreshMap();
    void ZoomMap(); // at once onto the zone: reference pictures
    void StepMap(uint32_t keys, float dt, MenuEvent* ev);
    void SelectZone(uint32_t zone);
    void MoveMap(uint32_t keys, float dt, MenuEvent* ev);
    void UpdateMapTiles(size_t add);
    void CollectMapMaterials();
    void BuildMap(const MenuLayout& layout, std::vector<MenuQuad>* out) const;
    // menu_editor_page.cpp
    void OpenEditorList(EditorMode mode);
    void OpenEditorMap(uint32_t slot);
    void LeaveEditorMap();
    void RefreshEditor();
    void StepEditorList(uint32_t keys, MenuEvent* ev);
    void StepEditorMap(uint32_t keys, float dt, MenuEvent* ev);
    void StepEditorPopup(uint32_t keys, MenuEvent* ev);
    void UpdateEditorRoads();
    float EditorRadius() const;
    float EditorMeters(uint32_t pieces);
    std::string EditorRaceName(uint32_t slot) const;
    bool MapRaceMode() const { return data_.mode == MenuMode::CareerRace || data_.mode == MenuMode::ChallengeRace; }
    const char* Tt(int32_t tt, const char* fallback = "") const;
    int32_t& Sel() { return selection_[static_cast<size_t>(screen_)]; }
    MenuView Parent() const;
    MenuTab ActiveIcon() const;
    void EnterGarageForRace(int32_t career, int32_t challenge);
    void LeaveGarageForRace();
    void AddMaterial(uint32_t id);
    int32_t LeftSel() const;
    int32_t RowCount() const;
    int32_t RowsPerPage() const;
    void StepLeftMenu(uint32_t keys, MenuEvent* ev);
    void StepRows(uint32_t keys, MenuEvent* ev);
    void StepPictures(uint32_t keys, MenuEvent* ev);
    void StepPopup(uint32_t keys, MenuEvent* ev);
    bool TabAllowed(MenuTab tab) const;
    void MoveTab(int32_t step, MenuEvent* ev);
    const MenuRace* PendingRace() const;

    MenuScript* script_ = nullptr;
    TextSource text_ = nullptr;
    void* textUser_ = nullptr;
    MenuGameData data_;
    std::vector<MenuPage> pages_;
    std::vector<uint8_t> order_;    // pages of the current screen in drawing order
    std::vector<uint32_t> leftMenu_; // items of the left menu that can be chosen, top to bottom
    std::vector<Picture> pictures_;
    Carousel carousel_;
    const char* leftMenuPage_ = nullptr;
    std::vector<uint32_t> materials_;
    int32_t raceVehicleBefore_ = -1;
    MenuTab tab_ = MenuTab::Race;
    MenuView screen_ = MenuView::Tab;
    MenuPopup popup_ = MenuPopup::None;
    bool alone_ = false; // ShowAlone
    int32_t campWanted_ = -1; // of the GoThere question
    int32_t popupChoice_ = 1; // 0 yes, 1 no
    int32_t selection_[static_cast<size_t>(MenuView::Count)] = {};
    int32_t tabSelection_[static_cast<size_t>(MenuTab::Count)] = {};
    int32_t pendingCareer_ = -1;    // race chosen, the player is in the garage before it
    int32_t pendingChallenge_ = -1;
    int32_t mood_ = 2;
    int32_t profileScroll_ = 0; // first line of a list of the profile
    MenuOptions optionsBefore_;  // when the page was opened
    std::string code_;           // bonus code typed so far
    int32_t bonusWon_ = -1;
    float creditsTime_ = 0.0f;
    mutable MenuItem creditLine_; // used again for every line
    uint32_t revision_ = 0;
    uint32_t padPressed_ = 0;
    bool capturing_ = false; // "Custom Config" waits for the new button
    // The map.
    std::vector<MapTile> mapTiles_;
    std::vector<MapPoint> mapFill_[kMapZones];
    MapView mapView_;
    MapPoint mapCursor_;
    float mapExtent_ = kMapOverviewExtent, mapExtentGoal_ = kMapOverviewExtent;
    float stickX_ = 0.0f, stickY_ = 0.0f, stickZoom_ = 0.0f;
    float mapBlink_ = 0.0f;
    uint32_t mapZone_ = 0;
    int32_t mapHover_ = -1;
    bool mapCursorShown_ = false;
    bool mapOpen_ = false; // the state above belongs to the present visit of the tab
    // The race editor.
    EditorSession editor_;
    EditorLength editorLength_;
    float editorMeters_ = 0.0f; // the estimated length shown
    std::vector<MapPoint> roadPoints_;
    std::vector<uint32_t> roadCounts_;
    MapPoint roadCentre_;
    float roadExtent_ = 0.0f;
    uint32_t noise_ = 1u;
    bool open_ = false;
};

} // namespace fuelgx
