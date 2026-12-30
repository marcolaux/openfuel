// The pages of the race editor: the entries, the ten slots and the route on the map.
#include "fuelgx/menu_screens.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fuelgx
{
namespace
{
constexpr uint32_t kRows = 5u;
constexpr float kPickRadius = 18.0f; // design units around the cursor to find a road
// Around the cursor to hit a point of the race, of the view's height (0x004651F0 takes 0.02 of its own measure; assumed
// to be this one).
constexpr float kPointRadius = 0.02f;
constexpr uint32_t kLengthPiecesPerFrame = 64u;
constexpr float kFrameHeight = 381.0f;

void SetText(MenuPage* page, const char* name, const std::string& text, bool visible = true)
{
    if (MenuItem* it = page->Find(name))
    {
        it->text = text;
        it->hasText = true;
        it->visible = visible;
    }
}
} // namespace

float MenuScreens::EditorMeters(uint32_t pieces)
{
    return editorLength_.Update(data_.editor.roads ? data_.editor.roads->Route() : nullptr, editor_.points, editor_.loop, pieces);
}

float MenuScreens::EditorRadius() const { return kPickRadius * mapExtent_ / kFrameHeight; }

std::string MenuScreens::EditorRaceName(uint32_t slot) const
{
    if (slot < kEditorSlots && data_.editor.races[slot].used && !data_.editor.races[slot].name.empty())
        return data_.editor.races[slot].name;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "EDITED RACE %02u", static_cast<unsigned>(slot + 1u));
    return buf;
}

void MenuScreens::OpenEditorList(EditorMode mode)
{
    editor_ = EditorSession();
    editor_.mode = mode;
    Go(MenuView::EditorList);
    // A new race starts at the first free slot, everything else at the first used one.
    Sel() = 0;
    for (uint32_t i = 0u; i < kEditorSlots; ++i)
        if (data_.editor.races[i].used == (mode != EditorMode::Create))
        {
            Sel() = static_cast<int32_t>(i);
            break;
        }
    Refresh();
}

void MenuScreens::OpenEditorMap(uint32_t slot)
{
    const EditorRaceInfo& race = data_.editor.races[slot % kEditorSlots];
    editor_.slot = slot;
    editor_.points = race.used ? race.points : std::vector<MapPoint>();
    editor_.loop = race.used && race.loop;
    editor_.picked = -1;
    editor_.full = false;
    editorLength_.Clear();
    Go(MenuView::EditorMap);
    mapOpen_ = false;
    OpenMap();
    const MapPoint at = !editor_.points.empty() ? editor_.points.front()
                        : data_.map.hasPlayer   ? data_.map.player
                                                : mapCursor_;
    const int32_t zone = MapZoneAt(at);
    if (zone >= 0)
        mapZone_ = static_cast<uint32_t>(zone);
    mapCursor_ = at;
    mapCursorShown_ = true;
    mapHover_ = -1;
    ZoomMap();
    UpdateEditorRoads();
}

void MenuScreens::UpdateEditorRoads()
{
    const float halfH = mapView_.extent * 0.5f, halfW = halfH * 679.0f / kFrameHeight;
    const uint32_t level = EditorRoadLevel(mapView_.extent);
    if (!data_.editor.roads || level >= 4u)
    {
        roadPoints_.clear();
        roadCounts_.clear();
        roadExtent_ = 0.0f;
        return;
    }
    // Gathered again once the view has left what was gathered, or shows it at another size.
    const bool inside = roadExtent_ > 0.0f && level == EditorRoadLevel(roadExtent_) && mapView_.extent > roadExtent_ * 0.6f && mapView_.extent < roadExtent_ * 1.4f &&
                        std::fabs(mapView_.centre.x - roadCentre_.x) < halfW * 0.25f &&
                        std::fabs(mapView_.centre.z - roadCentre_.z) < halfH * 0.25f;
    if (inside)
        return;
    roadCentre_ = mapView_.centre;
    roadExtent_ = mapView_.extent;
    data_.editor.roads->Collect(roadCentre_.x - halfW * 1.25f, roadCentre_.z - halfH * 1.25f, roadCentre_.x + halfW * 1.25f,
                                roadCentre_.z + halfH * 1.25f, level, mapView_.extent / kFrameHeight * 1.5f, kEditorRoadSegments,
                                &roadPoints_, &roadCounts_);
}

void MenuScreens::RefreshEditor()
{
    static const char* const kTitle[] = {"TT_TOP_TITLE_EDITOR_CREATE_RACE", "TT_TOP_TITLE_EDITOR_EDIT_RACE",
                                         "TT_TOP_TITLE_EDITOR_DELETE_RACE", "TT_TOP_TITLE_EDITOR_TRY_RACE"};
    if (screen_ == MenuView::Tab)
    {
        SetTexts("TT_TOP_TITLE_TOP_EDITOR", nullptr, "TT_MENU_MAIN", "TT_BH_EDITOR_ALL_MODES_EXCEPT_EDITION");
        // Without a race there is nothing to edit, delete or try.
        bool any = false;
        for (const EditorRaceInfo& race : data_.editor.races)
            any |= race.used;
        for (const char* name :
             {"ITEM_ID_TOPMENU_EDITOR_EDIT_RACE", "ITEM_ID_TOPMENU_EDITOR_DELETE_RACE", "ITEM_ID_TOPMENU_EDITOR_TRY_RACE"})
            if (MenuItem* it = Page("Editor")->Find(name))
                it->selectable = any;
        RefreshLeftMenu("Editor");
        UsePages({"Editor"});
        return;
    }
    if (screen_ == MenuView::EditorList)
    {
        SetTexts(kTitle[static_cast<size_t>(editor_.mode)], nullptr, "TT_MENU_HUB_SOUS_PAGE",
                 "TT_BH_EDITOR_ALL_MODES_EXCEPT_EDITION");
        UsePages({"EditorRacesList"});
        MenuPage* p = Page("EditorRacesList");
        if (MenuItem* sub = p->Find("ITEM_ID_RACES_LIST_SUBTITLES"))
            sub->textIndex = static_cast<int32_t>(editor_.mode);
        const uint32_t sel = static_cast<uint32_t>(Sel()) % kEditorSlots, first = sel / kRows * kRows;
        for (uint32_t row = 0u; row < kRows; ++row)
        {
            const uint32_t slot = first + row;
            char name[40], number[8];
            const auto item = [&](const char* what) {
                std::snprintf(name, sizeof(name), "%s%u", what, static_cast<unsigned>(row + 1u));
                return name;
            };
            std::snprintf(number, sizeof(number), "%u", static_cast<unsigned>(slot + 1u));
            SetText(p, item("ITEM_ID_RACE_NAME"), data_.editor.races[slot].used ? EditorRaceName(slot) : "- - -");
            SetText(p, item("ITEM_ID_BUTTON_NUMBER"), number);
            p->Show(item("ITEM_ID_BARRE_START"), slot == sel);
            p->Show(item("ITEM_ID_HALO"), slot == sel);
        }
        return;
    }
    // The map.
    const bool miles = data_.options.miles;
    const size_t n = editor_.points.size();
    const char* buttons = "TT_EDITOR_MIDDLE_HELP";
    if (editor_.picked >= 0)
        buttons = "TT_EDITOR_DROP_POINT";
    else if (n == 0u)
        buttons = editor_.mode == EditorMode::Create ? "TT_EDITOR_NO_CHECKPOINT_FROM_CREATEMODE"
                                                     : "TT_EDITOR_NO_CHECKPOINT_FROM_EDITMODE";
    else if (n >= kEditorMaxPoints)
        buttons = "TT_EDITOR_MAX_CHECKPOINT";
    const std::string title = EditorRaceName(editor_.slot);
    SetTexts(nullptr, title.c_str(), buttons, "TT_BH_EDITOR_MODE_EDITION");
    UsePages({"Map_Cache", "EditorMapInfos"});
    for (const char* name : {"ITEM_ID_MAP_ELEMENT_SIZE1", "ITEM_ID_MAP_ELEMENT_SIZE2", "ITEM_ID_MAP_ELEMENT_SIZE3",
                             "ITEM_ID_MAP_ELEMENT_SIZE4"})
        Page("Map_Cache")->Show(name, false);
    MenuPage* info = Page("EditorMapInfos");
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02u/%02u", static_cast<unsigned>(n), static_cast<unsigned>(kEditorMaxPoints));
    SetText(info, "ITEM_ID_NB_RACE_POINTS_USED", buf);
    editorMeters_ = EditorMeters(0u);
    const int32_t km = EditorLengthKm(editorMeters_);
    std::snprintf(buf, sizeof(buf), "%d %s", static_cast<int>(miles ? EditorLengthMiles(km) : km), miles ? "mi" : "km");
    SetText(info, "ITEM_ID_ESTIMATED_RACE_LENGTH_IN_KMS", buf, !miles);
    SetText(info, "ITEM_ID_ESTIMATED_RACE_LENGTH_IN_MILES", buf, miles);
    for (const char* name : {"ITEM_ID_ESTIMATED_RACE_LENGTH_IN_KMS", "ITEM_ID_ESTIMATED_RACE_LENGTH_IN_MILES"})
        if (MenuItem* it = info->Find(name))
            it->focused = km > kEditorMaxKm; // red
}

void MenuScreens::StepEditorList(uint32_t keys, MenuEvent* ev)
{
    const uint32_t sel = static_cast<uint32_t>(Sel()) % kEditorSlots;
    if (keys & (kMenuUp | kMenuDown | kMenuLeft | kMenuRight))
    {
        const uint32_t step = (keys & kMenuUp) ? kEditorSlots - 1u : (keys & kMenuDown) ? 1u : kRows;
        Sel() = static_cast<int32_t>((sel + step) % kEditorSlots);
        ev->sound = MenuSoundCue::Move;
        Refresh();
        return;
    }
    if (!(keys & kMenuAccept))
        return;
    const bool used = data_.editor.races[sel].used;
    if (used == (editor_.mode == EditorMode::Create))
    {
        ev->sound = MenuSoundCue::Invalid;
        return;
    }
    ev->sound = MenuSoundCue::Confirm;
    editor_.slot = sel;
    switch (editor_.mode)
    {
    case EditorMode::Create:
    case EditorMode::Edit: OpenEditorMap(sel); break;
    case EditorMode::Delete:
        ShowPopup(MenuPopup::EditorDelete);
        ev->sound = MenuSoundCue::PopupOpen;
        break;
    case EditorMode::Try:
        ev->kind = MenuEventKind::EditorTry;
        ev->value = static_cast<int32_t>(sel);
        break;
    }
}

void MenuScreens::StepEditorMap(uint32_t keys, float dt, MenuEvent* ev)
{
    const std::vector<MapTile> tilesBefore = mapTiles_;
    mapBlink_ += dt;
    MoveMap(keys, dt, ev);
    UpdateEditorRoads();
    UpdateMapTiles(1u);
    bool changed = !(tilesBefore == mapTiles_);
    if (keys & kMenuAccept)
    {
        const bool placed = EditorPlace(&editor_, data_.editor.roads.get(), mapCursor_, EditorRadius(),
                                        mapExtent_ * kPointRadius);
        ev->sound = placed ? MenuSoundCue::Confirm : MenuSoundCue::Invalid;
        changed = true;
    }
    else if (keys & kMenuTarget)
    {
        ev->sound = EditorRemove(&editor_, mapCursor_, mapExtent_ * kPointRadius) ? MenuSoundCue::Back : MenuSoundCue::Invalid;
        changed = true;
    }
    else if (keys & kMenuErase)
    {
        ev->sound = EditorSelect(&editor_, data_.editor.roads.get(), mapCursor_, EditorRadius(), mapExtent_ * kPointRadius)
                        ? MenuSoundCue::Move
                        : MenuSoundCue::Invalid;
        changed = true;
    }
    else if ((keys & (kMenuBack | kMenuStart)) && editor_.picked >= 0)
    { // the carried point stays where it was
        editor_.picked = -1;
        ev->sound = MenuSoundCue::Back;
        changed = true;
    }
    else if (keys & (kMenuBack | kMenuStart))
    {
        switch (CheckEditorRace(editor_, EditorMeters(UINT32_MAX)))
        {
        case EditorCheck::Empty:
            ev->sound = MenuSoundCue::Back;
            LeaveEditorMap();
            return;
        case EditorCheck::Valid: ShowPopup(MenuPopup::EditorValid); break;
        case EditorCheck::Invalid: ShowPopup(MenuPopup::EditorInvalid); break;
        }
        ev->sound = MenuSoundCue::PopupOpen;
        return;
    }
    if (EditorMeters(kLengthPiecesPerFrame) != editorMeters_)
        changed = true; // a way along the roads came in
    if (changed || editor_.picked >= 0)
        Refresh();
}

void MenuScreens::LeaveEditorMap()
{
    screen_ = MenuView::Tab;
    editorLength_.Clear();
    std::vector<MapPoint>().swap(roadPoints_);
    std::vector<uint32_t>().swap(roadCounts_);
    roadExtent_ = 0.0f;
    editor_.points.clear();
    Refresh();
}

// The popups of the editor that answer to the buttons themselves.
void MenuScreens::StepEditorPopup(uint32_t keys, MenuEvent* ev)
{
    const bool valid = popup_ == MenuPopup::EditorValid;
    if (valid && (keys & kMenuAccept))
    {
        EditorRaceInfo& race = data_.editor.races[editor_.slot % kEditorSlots];
        const std::string name = EditorRaceName(editor_.slot);
        race.used = true;
        race.name = name;
        race.points = editor_.points;
        race.loop = editor_.loop;
        ev->kind = MenuEventKind::EditorSave;
        ev->value = static_cast<int32_t>(editor_.slot);
        ev->sound = MenuSoundCue::Confirm;
    }
    else if (keys & kMenuTarget)
        ev->sound = MenuSoundCue::Back;
    else if (keys & (kMenuBack | kMenuStart))
    { // resume editing
        popup_ = MenuPopup::None;
        ev->sound = MenuSoundCue::PopupClosed;
        Refresh();
        return;
    }
    else
        return;
    popup_ = MenuPopup::None;
    LeaveEditorMap();
}

} // namespace fuelgx
