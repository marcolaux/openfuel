// The MAP tab of MenuScreens: input, the pages of the script around the map and the map itself. The original's code is
// InGamePausePageMap_G.cpp and MapHUD*.cpp; addresses and assumptions: docs/MENUS.md, "Map".

#include "fuelgx/menu_screens.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fuelgx
{

namespace
{

// The frame of the map: ITEM_ID_CLIPPING_RECT of the page Map_Cache. The pictures around it are anchored at the top and so
// stand lower by the safe area margin (36 units); the script does not anchor the rectangle itself, but on the PC it is
// there with them.
constexpr float kFrameX = 445.0f, kFrameY = 151.0f + 36.0f, kFrameW = 679.0f, kFrameH = 381.0f;
constexpr float kScreenPerDesign = 0.75f; // 960 of 1280, for the choice of the tiles
constexpr float kPickRadius = 18.0f;      // design units around the cursor
constexpr float kPanPerSecond = 0.7f;     // of the visible height, at a full stick (own choice)
constexpr float kZoomPerSecond = 1.8f;    // factor e to this, at a full stick (own choice)
constexpr float kTargetMinDistance = 50.0f; // 0x00482B60: no GPS target nearer than this

constexpr const char* kCareerIcons[4] = {"MAP_CAREER_GOLD_ICON", "MAP_CAREER_SILVER_ICON", "MAP_CAREER_BRONZE_ICON",
                                         "MAP_CAREER_NONE_ICON"};
constexpr const char* kMapIcons[] = {"MAP_EVENT_ICON",       "MAP_TARGET_ICON",       "MAP_PLAYER_CAR_ICON",
                                     "MAP_HELIPORT_ICON",    "MAP_VISTAPOINT_ICON",   "MAP_LIVERY_ICON",
                                     "MAP_CAREER_GOLD_ICON", "MAP_CAREER_SILVER_ICON", "MAP_CAREER_BRONZE_ICON",
                                     "MAP_CAREER_NONE_ICON", "MAP_CHALLENGE_GOLD_ICON", "MAP_CHALLENGE_NONE_ICON",
                                     "MAP_CHECKPOINT_ICON",    "MAP_START_ICON",         "MAP_FINISH_ICON",
                                     "MAP_VISTAPOINT_DISABLE_ICON", "MAP_LIVERY_DISABLE_ICON", "MAP_DOPPLER_VISTAPOINT_ICON",
                                     "MAP_DOPPLER_LIVERY_ICON", "MAP_DOPPLER_RACE_ICON",    "MAP_BONUS_CAR_ICON"};
constexpr const char* kTruckIcons[3] = {"MAP_DOPPLER_VISTAPOINT_ICON", "MAP_DOPPLER_LIVERY_ICON", "MAP_DOPPLER_RACE_ICON"};

float Distance(MapPoint a, MapPoint b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }

void Text(MenuPage* page, const char* item, const char* text)
{
    if (MenuItem* it = page->Find(item))
    {
        it->text = text ? text : "";
        it->hasText = true;
        it->visible = true;
    }
}

void Number(MenuPage* page, const char* item, int32_t value)
{
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(value));
    Text(page, item, buf);
}

void Time(MenuPage* page, const char* item, float seconds)
{
    char buf[24] = "--:--";
    if (seconds > 0.0f)
    {
        const int32_t centi = static_cast<int32_t>(seconds * 100.0f + 0.5f);
        std::snprintf(buf, sizeof(buf), "%02d:%02d.%02d", static_cast<int>(centi / 6000), static_cast<int>(centi / 100 % 60),
                      static_cast<int>(centi % 100));
    }
    Text(page, item, buf);
}

void Choose(MenuPage* page, const char* item, int32_t index)
{
    if (MenuItem* it = page->Find(item))
    {
        it->textIndex = index;
        it->visible = true;
    }
}

// Quads in design units, cut at the frame of the map.
struct Painter
{
    const MenuLayout& layout;
    const MapView& view;
    std::vector<MenuQuad>* out;

    float Units() const { return kFrameH / view.extent; }
    MapPoint Design(MapPoint world) const // x, z of the result: design x, y
    {
        return {kFrameX + kFrameW * 0.5f + (world.x - view.centre.x) * Units(),
                kFrameY + kFrameH * 0.5f + (world.z - view.centre.z) * Units()};
    }
    void Corner(MenuQuad* q, int i, MapPoint p) const
    {
        q->x[i] = p.x * layout.Scale();
        q->y[i] = p.z * layout.Scale() + layout.OffsetY();
    }
    void Fill(const MapPoint* p, size_t n, const MenuColor& color) const
    {
        MapPoint cut[16];
        n = MapClipPolygon(p, n, kFrameX, kFrameY, kFrameX + kFrameW, kFrameY + kFrameH, cut);
        for (size_t i = 1u; i + 1u < n; ++i)
        {
            MenuQuad q;
            q.color = color;
            Corner(&q, 0, cut[0]);
            Corner(&q, 1, cut[i]);
            Corner(&q, 2, cut[i + 1u]);
            Corner(&q, 3, cut[i + 1u]);
            out->push_back(q);
        }
    }
    void Line(MapPoint a, MapPoint b, float width, const MenuColor& color) const // design units
    {
        const float len = Distance(a, b);
        if (len <= 0.01f)
            return;
        const float dx = (b.x - a.x) / len * width * 0.5f, dz = (b.z - a.z) / len * width * 0.5f;
        const MapPoint p[4] = {{a.x - dx * 0.5f + dz, a.z - dz * 0.5f - dx},
                               {b.x + dx * 0.5f + dz, b.z + dz * 0.5f - dx},
                               {b.x + dx * 0.5f - dz, b.z + dz * 0.5f + dx},
                               {a.x - dx * 0.5f - dz, a.z - dz * 0.5f + dx}};
        Fill(p, 4u, color);
    }
    // An upright picture over the design rectangle x0..x1, y0..y1.
    void Picture(uint32_t material, float x0, float y0, float x1, float y1) const
    {
        const float cx0 = std::max(x0, kFrameX), cy0 = std::max(y0, kFrameY);
        const float cx1 = std::min(x1, kFrameX + kFrameW), cy1 = std::min(y1, kFrameY + kFrameH);
        if (cx1 <= cx0 || cy1 <= cy0)
            return;
        MenuQuad q;
        q.source = MenuQuadSource::Material;
        q.id = material;
        q.color = {1.0f, 1.0f, 1.0f, 1.0f};
        q.u0 = (cx0 - x0) / (x1 - x0), q.u1 = (cx1 - x0) / (x1 - x0);
        q.v0 = (cy0 - y0) / (y1 - y0), q.v1 = (cy1 - y0) / (y1 - y0);
        Corner(&q, 0, {cx0, cy0});
        Corner(&q, 1, {cx1, cy0});
        Corner(&q, 2, {cx1, cy1});
        Corner(&q, 3, {cx0, cy1});
        out->push_back(q);
    }
    void Icon(const char* material, MapPoint world, float size) const
    {
        const MapPoint c = Design(world);
        if (c.x < kFrameX || c.x > kFrameX + kFrameW || c.z < kFrameY || c.z > kFrameY + kFrameH)
            return;
        Picture(MenuNameId(material), c.x - size * 0.5f, c.z - size * 0.5f, c.x + size * 0.5f, c.z + size * 0.5f);
    }
};

} // namespace

void MenuScreens::OpenMap()
{
    mapOpen_ = true;
    const int32_t here = data_.map.hasPlayer ? MapZoneAt(data_.map.player) : -1;
    mapZone_ = static_cast<uint32_t>(here >= 0 ? here : std::max(data_.campId, 0)) % kMapZones;
    for (uint32_t z = 0u; z < kMapZones; ++z)
    {
        mapFill_[z].clear();
        MapZoneTriangles(z, &mapFill_[z]);
    }
    mapExtent_ = mapExtentGoal_ = kMapOverviewExtent;
    mapCursor_ = MapZoneCentre(mapZone_);
    mapCursorShown_ = false;
    mapView_ = MapViewFor(mapExtent_, mapCursor_);
    mapBlink_ = 0.0f;
    mapTiles_.clear();
    mapTiles_.reserve(kMapMaxTiles + 1u);
    mapHover_ = -1;
    for (size_t i = 0u; i < data_.map.items.size(); ++i)
        if (data_.map.items[i].kind == MapItemKind::Camp && data_.map.items[i].zone == mapZone_)
            mapHover_ = static_cast<int32_t>(i);
    if (MapRaceMode() && data_.map.hasPlayer)
    { // the PC shows the cursor on the player in a race
        mapCursor_ = data_.map.player;
        mapCursorShown_ = true;
        mapHover_ = -1;
    }
    UpdateMapTiles(kMapMaxTiles);
}

void MenuScreens::UpdateMapTiles(size_t add)
{
    const float halfH = mapView_.extent * 0.5f, halfW = halfH * kFrameW / kFrameH;
    const float x0 = mapView_.centre.x - halfW, x1 = mapView_.centre.x + halfW;
    const float z0 = mapView_.centre.z - halfH, z1 = mapView_.centre.z + halfH;
    uint32_t level = MapTileLevel(kFrameH * kScreenPerDesign / mapView_.extent);
    std::vector<MapTile> wanted;
    for (;; --level)
    {
        MapVisibleTiles(level, x0, z0, x1, z1, kMapMaxTiles, &wanted);
        if (wanted.size() < kMapMaxTiles || level == 0u)
            break;
    }
    MapStepTiles(wanted, add, &mapTiles_);
}

void MenuScreens::CollectMapMaterials()
{
    for (const MapTile& t : mapTiles_)
        AddMaterial(MapTileMaterial(t));
    for (const char* name : kMapIcons)
        AddMaterial(MenuNameId(name));
}

void MenuScreens::PlaceMapItem(size_t index, MapPoint pos)
{
    if (index >= data_.map.items.size())
        return;
    data_.map.items[index].pos = pos;
    data_.map.items[index].placed = true;
}

void MenuScreens::SelectZone(uint32_t zone)
{
    mapZone_ = zone % kMapZones;
    mapCursor_ = MapZoneCentre(mapZone_);
    mapCursorShown_ = false;
    if (mapExtentGoal_ < kMapOverviewExtent)
        mapExtentGoal_ = MapZoneExtent(mapZone_);
}

void MenuScreens::ZoomMap()
{
    mapExtent_ = mapExtentGoal_ = MapZoneExtent(mapZone_);
    mapView_ = MapViewFor(mapExtent_, mapCursor_);
    UpdateMapTiles(kMapMaxTiles);
    Refresh();
}

void MenuScreens::RefreshMap()
{
    if (!mapOpen_)
        OpenMap();
    const bool zoomed = mapExtent_ < kMapPoiExtent;
    const MapZoneInfo& zone = data_.map.zones[mapZone_];
    const MapItem* hover = mapHover_ >= 0 && mapHover_ < static_cast<int32_t>(data_.map.items.size())
        ? &data_.map.items[static_cast<size_t>(mapHover_)] : nullptr;

    const bool onTarget = data_.map.hasTarget &&
        Distance(hover ? hover->pos : mapCursor_, data_.map.target) <= kTargetMinDistance;
    const char* buttons = zone.open ? "TT_METAMAP_UNLOCKED" : "TT_METAMAP_LOCKED";
    if (MapRaceMode())
        buttons = "TT_METAMAP_UNLOCKED_DURING_RACE";
    else if (zoomed)
    {
        const MapItemKind kind = hover ? hover->kind : MapItemKind::Vista;
        if (hover && kind == MapItemKind::Camp && data_.map.zones[hover->zone].open)
            buttons = onTarget ? "TT_MAP_HUB_TARGET" : "TT_MAP_HUB_NO_TARGET";
        else if (kind == MapItemKind::Heliport)
            buttons = onTarget ? "TT_MAP_HELIPORT_TARGET" : "TT_MAP_HELIPORT_NO_TARGET";
        else if (kind == MapItemKind::Career)
            buttons = onTarget ? "TT_MAP_CAREER_TARGET" : "TT_MAP_CAREER_NO_TARGET";
        else if (kind == MapItemKind::Challenge)
            buttons = onTarget ? "TT_MAP_CHALLENGE_TARGET" : "TT_MAP_CHALLENGE_NO_TARGET";
        else
            buttons = onTarget ? "TT_MAP_TARGET" : "TT_MAP_NO_TARGET";
    }
    SetTexts("TT_TOP_TITLE_MAP", nullptr, buttons, "TT_BH_MAP");

    UsePages({"Map_Cache", "Map"});
    MenuPage* frame = Page("Map_Cache");
    for (const char* name : {"ITEM_ID_MAP_ELEMENT_SIZE1", "ITEM_ID_MAP_ELEMENT_SIZE2", "ITEM_ID_MAP_ELEMENT_SIZE3",
                             "ITEM_ID_MAP_ELEMENT_SIZE4"})
        frame->Show(name, false);
    MenuPage* map = Page("Map");
    Choose(map, "ITEM_ID_TITLE_HUB_INFO", static_cast<int32_t>(mapZone_));
    if (MenuItem* title = map->Find("ITEM_ID_TITLE_HUB_INFO"))
        title->selectable = false; // white, as on the PC; the selectable colour is grey
    if (MenuItem* picture = map->Find("ITEM_ID_PICT_INFO"))
    {
        char name[32];
        std::snprintf(name, sizeof(name), "INT_PICTURE_EVENT_%u", static_cast<unsigned>(mapZone_ + 1u));
        picture->material[0] = picture->material[1] = picture->material[2] = MenuNameId(name);
    }

    const auto panel = [this](const char* name) {
        UsePages({name});
        return Page(name);
    };
    if (hover && zoomed && hover->kind != MapItemKind::Camp && hover->kind != MapItemKind::Doppler &&
        hover->kind != MapItemKind::Maverick)
    {
        const char* name = Tt(hover->nameTt, hover->name.c_str());
        if (hover->kind == MapItemKind::Career)
        {
            MenuPage* p = panel("Map_selection_career");
            Text(p, "ITEM_ID_MAP_ELEMENT_NAME", name);
            Time(p, "ITEM_ID_YOUR_RECORD", hover->bestTime);
            Time(p, "ITEM_ID_WORLD_RECORD", 0.0f);
            Number(p, "ITEM_ID_CUR_MEDAL_NUMBER", hover->stars);
            Text(p, "ITEM_ID_MAX_MEDAL_NUMBER", "/3");
            if (MenuItem* it = p->Find("ITEM_ID_MEDAL_ICON"))
                it->material[0] = it->material[1] = it->material[2] =
                    MenuNameId(kCareerIcons[static_cast<size_t>(std::min(std::max(hover->medal, 0), 3))]);
        }
        else if (hover->kind == MapItemKind::Challenge)
        {
            MenuPage* p = panel("Map_selection_challenge");
            Text(p, "ITEM_ID_MAP_ELEMENT_NAME", name);
            Time(p, "ITEM_ID_YOUR_RECORD", hover->bestTime);
            Choose(p, "ITEM_ID_CURRENT_STATE", hover->done ? 1 : 0);
        }
        else if (hover->kind == MapItemKind::Heliport)
            panel("Map_selection_heliport");
        else if (hover->kind == MapItemKind::Vista)
            Text(panel("Map_selection_vista"), "ITEM_ID_MAP_ELEMENT_NAME", name);
        else
        {
            MenuPage* p = panel("Map_selection_livery");
            Text(p, "ITEM_ID_MAP_ELEMENT_NAME", name);
            p->Show("ITEM_ID_VEHICLE_NAME", false);
            p->Show("ITEM_ID_TEXT_SELECTION_INFO", false);
        }
    }
    else if (!zone.open)
    {
        MenuPage* p = panel("Map_locked_hub");
        std::string line = Tt(519); // "... you need %d more Stars."
        const size_t at = line.find("%d");
        if (at != std::string::npos)
            line.replace(at, 2u, std::to_string(zone.starsNeeded));
        Text(p, "ITEM_ID_NB_STARS_NEED_TO_ENTER_HUB", line.c_str());
    }
    else if (mapExtentGoal_ < kMapOverviewExtent)
        Choose(panel("Map_unlocked_hub"), "ITEM_ID_TEXT_SELECTION_INFO", static_cast<int32_t>(mapZone_));
    else
    {
        MenuPage* p = panel("Map_MetaInfos");
        Number(p, "ITEM_ID_CUR_CAREER_RACE", zone.careerStars);
        Number(p, "ITEM_ID_MAX_CAREER_RACE", zone.careerStarsMax);
        Number(p, "ITEM_ID_CUR_CHALLENGE", zone.challenges);
        Number(p, "ITEM_ID_MAX_CHALLENGE", zone.challengesMax);
        Number(p, "ITEM_ID_CUR_VISTA_POINT", zone.vistas);
        Number(p, "ITEM_ID_MAX_VISTA_POINT", zone.vistasMax);
        Number(p, "ITEM_ID_CUR_LIVERY", zone.liveries);
        Number(p, "ITEM_ID_MAX_LIVERY", zone.liveriesMax);
        Number(p, "ITEM_ID_CUR_DOPPLER", zone.doppler);
        Number(p, "ITEM_ID_MAX_DOPPLER", zone.dopplerMax);
        p->ShowGroup("GROUP_BONUS_CAR", false);
    }
}

void MenuScreens::MoveMap(uint32_t keys, float dt, MenuEvent* ev)
{
    const float zoneExtent = MapZoneExtent(mapZone_);
    if (keys & kMenuUp)
    {
        mapExtentGoal_ = mapExtentGoal_ > zoneExtent * 1.05f ? zoneExtent : std::max(kMapCloseExtent, mapExtentGoal_ * 0.5f);
        ev->sound = MenuSoundCue::Move;
    }
    if (keys & kMenuDown)
    {
        mapExtentGoal_ = mapExtentGoal_ < zoneExtent * 0.95f ? std::min(zoneExtent, mapExtentGoal_ * 2.0f) : kMapOverviewExtent;
        ev->sound = MenuSoundCue::Move;
    }
    if (stickZoom_ != 0.0f)
        mapExtentGoal_ = mapExtent_ = std::min(kMapOverviewExtent,
                                               std::max(kMapCloseExtent, mapExtent_ * std::exp(stickZoom_ * kZoomPerSecond * dt)));
    mapExtent_ *= std::pow(mapExtentGoal_ / mapExtent_, 1.0f - std::exp(-10.0f * dt));
    if (std::fabs(mapExtent_ / mapExtentGoal_ - 1.0f) < 0.005f)
        mapExtent_ = mapExtentGoal_;

    const float push = std::min(1.0f, std::sqrt(stickX_ * stickX_ + stickY_ * stickY_));
    if (push > 0.0f)
    {
        mapCursorShown_ = true;
        const float speed = mapExtent_ * kPanPerSecond * push * dt;
        mapCursor_.x = std::min(kMapHalf, std::max(-kMapHalf, mapCursor_.x + stickX_ * speed));
        mapCursor_.z = std::min(kMapHalf, std::max(-kMapHalf, mapCursor_.z + stickY_ * speed));
        const int32_t z = MapZoneAt(mapCursor_);
        if (z >= 0)
            mapZone_ = static_cast<uint32_t>(z);
    }

    const MapView goal = MapViewFor(mapExtent_, mapCursor_);
    const float ease = 1.0f - std::exp(-12.0f * dt);
    mapView_.extent = goal.extent;
    mapView_.centre.x += (goal.centre.x - mapView_.centre.x) * ease;
    mapView_.centre.z += (goal.centre.z - mapView_.centre.z) * ease;
    if (Distance(mapView_.centre, goal.centre) < goal.extent * 0.002f)
        mapView_.centre = goal.centre;
}

void MenuScreens::StepMap(uint32_t keys, float dt, MenuEvent* ev)
{
    const uint32_t zoneBefore = mapZone_;
    const int32_t hoverBefore = mapHover_;
    const bool zoomedBefore = mapExtent_ < kMapPoiExtent, overviewBefore = mapExtentGoal_ >= kMapOverviewExtent;
    const std::vector<MapTile> tilesBefore = mapTiles_;
    mapBlink_ += dt;

    if (keys & (kMenuLeft | kMenuRight))
    {
        SelectZone(mapZone_ + ((keys & kMenuRight) ? 1u : kMapZones - 1u));
        ev->sound = MenuSoundCue::Move;
    }
    MoveMap(keys, dt, ev);

    // What the cursor is on; without a cursor the camp of the zone.
    mapHover_ = -1; // nothing to choose in a race
    if (mapCursorShown_ && !MapRaceMode())
        mapHover_ = MapItemAt(data_.map, mapCursor_, kPickRadius * mapExtent_ / kFrameH, mapExtent_ < kMapPoiExtent);
    else if (!MapRaceMode())
        for (size_t i = 0u; i < data_.map.items.size(); ++i)
            if (data_.map.items[i].kind == MapItemKind::Camp && data_.map.items[i].zone == mapZone_)
                mapHover_ = static_cast<int32_t>(i);

    bool targetChanged = false;
    const MapItem* hover = mapHover_ >= 0 ? &data_.map.items[static_cast<size_t>(mapHover_)] : nullptr;
    const auto setTarget = [&](MapPoint at) {
        if (data_.map.hasPlayer && Distance(at, data_.map.player) <= kTargetMinDistance)
        {
            ev->sound = MenuSoundCue::Invalid;
            return;
        }
        data_.map.hasTarget = true;
        data_.map.target = at;
        targetChanged = true;
        ev->kind = MenuEventKind::SetGpsTarget;
        ev->value = static_cast<int32_t>(std::lround(at.x));
        ev->extra = static_cast<int32_t>(std::lround(at.z));
        ev->sound = MenuSoundCue::Confirm;
    };
    if (!MapRaceMode() && (keys & kMenuAccept) && hover)
    {
        if (hover->kind == MapItemKind::Camp)
        {
            if (!data_.map.zones[hover->zone].open)
                ev->sound = MenuSoundCue::Invalid;
            else if (data_.mode == MenuMode::Camp && data_.campId == hover->zone)
            {
                ShowPopup(MenuPopup::AlreadyInCamp);
                ev->sound = MenuSoundCue::PopupOpen;
                return;
            }
            else
            {
                ev->kind = MenuEventKind::GoToCamp;
                ev->value = hover->zone;
                ev->sound = MenuSoundCue::Confirm;
                return;
            }
        }
        else if (hover->kind == MapItemKind::Heliport)
        {
            ev->kind = MenuEventKind::FlyToHeliport;
            ev->value = static_cast<int32_t>(std::lround(hover->pos.x));
            ev->extra = static_cast<int32_t>(std::lround(hover->pos.z));
            ev->zone = hover->zone;
            ev->sound = MenuSoundCue::Confirm;
            return;
        }
        else
            setTarget(hover->pos);
    }
    if (!MapRaceMode() && (keys & kMenuTarget))
    {
        const MapPoint at = hover && mapCursorShown_ ? hover->pos : mapCursor_;
        if (data_.map.hasTarget && Distance(at, data_.map.target) <= kPickRadius * mapExtent_ / kFrameH)
        {
            data_.map.hasTarget = false;
            targetChanged = true;
            ev->kind = MenuEventKind::ClearGpsTarget;
            ev->sound = MenuSoundCue::Back;
        }
        else if (mapCursorShown_)
            setTarget(at);
    }

    UpdateMapTiles(1u);
    if (targetChanged || mapZone_ != zoneBefore || mapHover_ != hoverBefore || zoomedBefore != (mapExtent_ < kMapPoiExtent) ||
        overviewBefore != (mapExtentGoal_ >= kMapOverviewExtent) || !(tilesBefore == mapTiles_))
        Refresh();
}

void MenuScreens::BuildMap(const MenuLayout& layout, std::vector<MenuQuad>* out) const
{
    const MenuPage* frame = Page("Map_Cache");
    if (!frame)
        return;
    const Painter paint{layout, mapView_, out};
    // Of the page, the glow lies under the map; the panel at the left and the splashes lie over it. The frame's black is
    // the fill below.
    const uint32_t clip = MenuNameId("ITEM_ID_CLIPPING_RECT"), glow = MenuNameId("HALO_CADRE_MAP");
    for (const MenuItem& it : frame->items)
        if (it.material[1] == glow)
            BuildMenuItem(layout, *frame, it, out);
    // Around the world the PC's frame is dark grey, not black.
    const MapPoint all[4] = {{kFrameX, kFrameY}, {kFrameX + kFrameW, kFrameY}, {kFrameX + kFrameW, kFrameY + kFrameH},
                             {kFrameX, kFrameY + kFrameH}};
    paint.Fill(all, 4u, {0.08f, 0.08f, 0.08f, 1.0f});

    // Coarse tiles first, finer ones over them as they arrive.
    for (uint32_t level = 0u; level < kMapLevels; ++level)
        for (const MapTile& t : mapTiles_)
        {
            if (t.level != level)
                continue;
            const float size = MapTileSize(level);
            const MapPoint a = paint.Design({static_cast<float>(t.col) * size - kMapHalf, static_cast<float>(t.row) * size - kMapHalf});
            const float side = size * paint.Units();
            paint.Picture(MapTileMaterial(t), a.x, a.z, a.x + side, a.z + side);
            if (level > 0u)
            { // Not drawn: tells MenuDraw, which trims a texture to the size it is shown at, to keep all 512 texels.
                MenuQuad whole;
                whole.source = MenuQuadSource::Material;
                whole.id = MapTileMaterial(t);
                whole.x[1] = whole.x[2] = whole.y[2] = whole.y[3] = 400.0f;
                out->push_back(whole);
            }
        }

    // Zones that are not open yet are darker; open ones show as they are, as on the PC.
    std::vector<MapPoint> outline;
    for (uint32_t z = 0u; z < kMapZones; ++z)
    {
        const float shade = data_.map.zones[z].open ? 0.0f : 0.45f;
        if (shade <= 0.0f)
            continue;
        for (size_t i = 0u; i + 2u < mapFill_[z].size(); i += 3u)
        {
            const MapPoint tri[3] = {paint.Design(mapFill_[z][i]), paint.Design(mapFill_[z][i + 1u]), paint.Design(mapFill_[z][i + 2u])};
            paint.Fill(tri, 3u, {0.0f, 0.0f, 0.0f, shade});
        }
    }
    const auto border = [&](uint32_t z, float width, const MenuColor& color) {
        const MapPoint* p = nullptr;
        const size_t n = MapZoneOutline(z, &p);
        for (size_t i = 0u; i < n; ++i)
            paint.Line(paint.Design(p[i]), paint.Design(p[(i + 1u) % n]), width, color);
    };
    for (uint32_t z = 0u; z < kMapZones; ++z)
        border(z, 2.0f, {0.0f, 0.0f, 0.0f, 1.0f});
    border(mapZone_, 8.0f, {0.75f, 0.05f, 0.05f, 0.6f});
    border(mapZone_, 3.0f, {0.35f, 0.0f, 0.0f, 1.0f});

    // Icons. Sizes of the ITEM_ID_MAP_ELEMENT_SIZE* templates (the second one times 1.2, 0x004ACB40).
    constexpr float kSmall = 22.0f, kCamp = 30.0f, kChosen = 50.0f;
    const bool editing = screen_ == MenuView::EditorMap;
    if (editing)
    { // the roads in white, the route in red
        size_t first = 0u;
        for (uint32_t count : roadCounts_)
        {
            for (uint32_t i = 1u; i < count; ++i)
                paint.Line(paint.Design(roadPoints_[first + i - 1u]), paint.Design(roadPoints_[first + i]), 2.2f,
                           {0.85f, 0.85f, 0.85f, 0.75f});
            first += count;
        }
    }
    const bool race = MapRaceMode() && !editing;
    for (size_t i = 0u; i < data_.map.items.size(); ++i)
    {
        const MapItem& it = data_.map.items[i];
        const bool gate = it.kind == MapItemKind::Checkpoint || it.kind == MapItemKind::Finish;
        if (gate != race || !it.placed) // a race shows its gates and nothing else
            continue;
        const float grow = static_cast<int32_t>(i) == mapHover_ && mapCursorShown_ ? 1.3f : 1.0f;
        if (gate)
            paint.Icon(it.kind == MapItemKind::Finish ? "MAP_FINISH_ICON" : "MAP_CHECKPOINT_ICON", it.pos, kSmall);
        else if (it.kind == MapItemKind::Camp)
            // The large one is what Cross would visit.
            paint.Icon("MAP_EVENT_ICON", it.pos,
                       static_cast<int32_t>(i) == mapHover_ && data_.map.zones[it.zone].open ? kChosen : kCamp);
        else if (mapExtent_ < kMapPoiExtent)
            paint.Icon(it.kind == MapItemKind::Heliport   ? "MAP_HELIPORT_ICON"
                       : it.kind == MapItemKind::Vista    ? (it.done ? "MAP_VISTAPOINT_ICON" : "MAP_VISTAPOINT_DISABLE_ICON")
                       : it.kind == MapItemKind::Livery   ? (it.done ? "MAP_LIVERY_ICON" : "MAP_LIVERY_DISABLE_ICON")
                       : it.kind == MapItemKind::Doppler  ? kTruckIcons[std::min<uint32_t>(it.truck, 2u)]
                       : it.kind == MapItemKind::Maverick ? "MAP_BONUS_CAR_ICON"
                       : it.kind == MapItemKind::Career   ? kCareerIcons[std::min(std::max(it.medal, 0), 3)]
                                                          : (it.done ? "MAP_CHALLENGE_GOLD_ICON" : "MAP_CHALLENGE_NONE_ICON"),
                       it.pos, kSmall * grow);
    }
    if (editing)
    {
        std::vector<MapPoint> route = editor_.points;
        if (editor_.picked >= 0 && editor_.picked < static_cast<int32_t>(route.size()))
            route[static_cast<size_t>(editor_.picked)] = mapCursor_;
        for (size_t i = 1u; i < route.size(); ++i)
            paint.Line(paint.Design(route[i - 1u]), paint.Design(route[i]), 3.0f, {0.75f, 0.03f, 0.03f, 1.0f});
        if (editor_.loop && route.size() > 2u)
            paint.Line(paint.Design(route.back()), paint.Design(route.front()), 3.0f, {0.75f, 0.03f, 0.03f, 1.0f});
        for (size_t i = 0u; i < route.size(); ++i)
            paint.Icon(i == 0u ? "MAP_START_ICON" : i + 1u == route.size() && !editor_.loop ? "MAP_FINISH_ICON" : "MAP_CHECKPOINT_ICON",
                       route[i], kSmall);
    }
    if (data_.map.hasTarget && !race && !editing)
        paint.Icon("MAP_CHECKPOINT_ICON", data_.map.target, kCamp);
    // The camp that Cross would visit (the large icon) stays above the player, as on the PC; elsewhere the arrow blinks, so
    // that what lies under it shows. In a race there is nothing to hide.
    bool underCamp = false;
    if (!race && mapHover_ >= 0 && mapHover_ < static_cast<int32_t>(data_.map.items.size()))
    {
        const MapItem& h = data_.map.items[static_cast<size_t>(mapHover_)];
        underCamp = h.kind == MapItemKind::Camp && data_.map.zones[h.zone].open &&
                    Distance(paint.Design(h.pos), paint.Design(data_.map.player)) < kCamp * 0.5f;
    }
    if (data_.map.hasPlayer && !underCamp && (race || std::fmod(mapBlink_, 1.0f) < 0.7f))
    {
        const MapPoint c = paint.Design(data_.map.player);
        constexpr float h = 17.0f;
        const float fx = std::sin(data_.map.playerYaw) * h, fz = std::cos(data_.map.playerYaw) * h;
        if (c.x >= kFrameX + h && c.x <= kFrameX + kFrameW - h && c.z >= kFrameY + h && c.z <= kFrameY + kFrameH - h)
        {
            MenuQuad q;
            q.source = MenuQuadSource::Material;
            q.id = MenuNameId("MAP_PLAYER_CAR_ICON");
            q.color = {1.0f, 1.0f, 1.0f, 1.0f};
            paint.Corner(&q, 0, {c.x + fx + fz, c.z + fz - fx});
            paint.Corner(&q, 1, {c.x + fx - fz, c.z + fz + fx});
            paint.Corner(&q, 2, {c.x - fx - fz, c.z - fz + fx});
            paint.Corner(&q, 3, {c.x - fx + fz, c.z - fz - fx});
            out->push_back(q);
        }
    }
    if (mapCursorShown_)
        paint.Icon("MAP_TARGET_ICON", mapCursor_, kChosen);

    for (const MenuItem& it : frame->items)
        if (it.nameId != clip && it.material[1] != glow)
            BuildMenuItem(layout, *frame, it, out);
}

} // namespace fuelgx
