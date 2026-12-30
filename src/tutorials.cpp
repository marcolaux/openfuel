#include "fuelgx/tutorials.h"

#include "fuelgx/ingame_hud_menu.h"

namespace fuelgx
{

namespace
{

constexpr const char* kEvent = "ICONE_EVENT_END_RACE";
constexpr const char* kVehicle = "ICONE_VEHICLE_END_RACE";
constexpr const char* kMaverick = "ICONE_MAVERICK_END_RACE";

constexpr TutorialDef kTutorials[] = {
    {962, 3, {963, 964, 965}, kEvent},                                            // free ride
    {966, 2, {967, 968}, "icone_end_race"},                                       // challenge
    {969, 1, {970}, "ICONE_LIVERY_END_RACE"},                                     // vehicle livery
    {971, 1, {972}, "ICONE_VISTAPOINT_icone"},                                    // vista point
    {975, 2, {976, 977}, kMaverick},                                              // Doppler truck
    {978, 1, {979}, "ICONE_MAVERICK_END_RACE_VIOLET"},                            // Maverick
    {973, 1, {974}, kMaverick},                                                   // fuel drum
    {981, 1, {5951}, "ICONE_MAVERICK_END_RACE_GREEN"},                            // vista Doppler
    {980, 1, {5950}, kMaverick},                                                  // challenge Doppler
    {982, 1, {5952}, "ICONE_MAVERICK_END_RACE_BLUE"},                             // livery Doppler
    {978, 1, {984}, "ICONE_MAVERICK_END_RACE_VIOLET"},                            // Maverick caught
    {2910, 4, {2911, 2912, 2913, 2914}, kEvent},                                  // start your engines
    {2915, 1, {2916}, kVehicle},                                                  // garage
    {2918, 2, {2919, 2920}, kEvent},                                              // use your map
    {2921, 2, {2922, 2923}, kVehicle},                                            // back on track
    {5975, 1, {5976}, kVehicle},                                                  // smart GPS
};
static_assert(sizeof(kTutorials) / sizeof(kTutorials[0]) == static_cast<size_t>(Tutorial::Count));

template <size_t N> uint32_t Bits(const uint64_t (&mask)[N])
{
    uint32_t n = 0u;
    for (uint64_t m : mask)
        n += static_cast<uint32_t>(__builtin_popcountll(m));
    return n;
}

} // namespace

const TutorialDef& TutorialInfo(Tutorial t)
{
    return kTutorials[static_cast<size_t>(t) % static_cast<size_t>(Tutorial::Count)];
}

Tutorial TutorialForCapture(HubSpecialVehicleKind kind)
{
    switch (kind)
    {
    case HubSpecialVehicleKind::DopplerVista: return Tutorial::VistaDoppler;
    case HubSpecialVehicleKind::DopplerChallenge: return Tutorial::ChallengeDoppler;
    case HubSpecialVehicleKind::DopplerLivery: return Tutorial::LiveryDoppler;
    case HubSpecialVehicleKind::Maverick: return Tutorial::MaverickCaught;
    default: return Tutorial::Count;
    }
}

bool Tutorials::Request(Tutorial t, uint32_t seen)
{
    if (!enabled || t >= Tutorial::Count || (seen & (1u << static_cast<uint32_t>(t))) != 0u || count_ >= kCount)
        return false;
    for (uint32_t i = 0u; i < count_; ++i)
        if (queue_[i] == t)
            return false;
    queue_[count_++] = t;
    return true;
}

void Tutorials::OnMenu(const MenuScreens& menu, uint32_t seen)
{
    if (!menu.isOpen() || menu.popup() != MenuPopup::None)
        return;
    if (menu.tab() == MenuTab::Garage)
        Request(Tutorial::Garage, seen);
    else if (menu.tab() == MenuTab::Map)
        Request(Tutorial::Map, seen);
    else if (menu.tab() == MenuTab::Race && menu.screen() == MenuView::Tab && menu.data().mode == MenuMode::Camp)
        Request(Tutorial::StartEngines, seen);
}

void Tutorials::OnCompass(const CompassSeen& on, uint32_t seen)
{
    if (on.challenges)
        Request(Tutorial::Challenge, seen);
    if (on.liveries)
        Request(Tutorial::Livery, seen);
    if (on.vistas)
        Request(Tutorial::VistaPoint, seen);
    if (on.truck)
        Request(Tutorial::DopplerTruck, seen);
    if (on.maverick)
        Request(Tutorial::Maverick, seen);
}

void Tutorials::Watch(const PlayerProfileSave& p)
{
    static constexpr Tutorial kWhat[4] = {Tutorial::Livery, Tutorial::VistaPoint, Tutorial::FuelDrum, Tutorial::MaverickCaught};
    const uint32_t now[4] = {Bits(p.discoveredLiveriesMask), Bits(p.discoveredVistasMask), p.fuelDrumsCollected,
                             static_cast<uint32_t>(__builtin_popcount(p.discoveredMavericksMask))};
    for (int i = 0; i < 4; ++i)
    {
        if (watching_ && now[i] > found_[i])
            Request(kWhat[i], p.tutorialsSeen);
        found_[i] = now[i];
    }
    watching_ = true;
}

bool Tutorials::Advance(uint32_t* seen)
{
    if (!open())
        return false;
    if (++page_ < TutorialInfo(current()).pages)
        return false;
    *seen |= 1u << static_cast<uint32_t>(current());
    for (uint32_t i = 1u; i < count_; ++i)
        queue_[i - 1u] = queue_[i];
    --count_;
    page_ = 0u;
    return true;
}

bool Tutorials::Step(platform::PadState* pad, bool visible, uint32_t* seen, bool* finished)
{
    *finished = false;
    const bool shown = open() && visible;
    if (!shown && !swallow_)
        return false;
    if (shown)
    {
        if (pad->WasPressed(platform::kPadConfirm))
            *finished = Advance(seen);
        swallow_ = true;
    }
    else if (!pad->IsHeld(platform::kPadConfirm))
        swallow_ = false;
    const bool connected = pad->connected;
    *pad = platform::PadState();
    pad->connected = connected;
    return true;
}

#ifdef __vita__

namespace
{
constexpr uint32_t kHandleBase = 0x39C00000u; // between the menus' and the start screen's, and the game's
} // namespace

void TutorialPopup::Draw(const Tutorials& t, MenuScript* script, const char* (*text)(void*, int32_t), void* user,
                         Renderer* r, const SharedArchiveCatalog* catalog, const dpc::LoadedFont* small,
                         const dpc::LoadedFont* big, const EngineMaterial* solid)
{
    if (!t.open())
        return;
    if (!ready_)
    {
        if (!script->Load("tutorial", &page_) || !draw_.Init(r, catalog, small, big, solid, kHandleBase))
            return;
        layout_.screenW = 960.0f;
        layout_.screenH = 544.0f;
        layout_.small = &draw_.smallFont();
        layout_.big = &draw_.bigFont();
        layout_.text = text;
        layout_.user = user;
        ready_ = true;
    }
    const int32_t show = static_cast<int32_t>(t.current()) * 8 + static_cast<int32_t>(t.page());
    const bool changed = show != shown_;
    if (changed)
    {
        shown_ = show;
        const TutorialDef& def = TutorialInfo(t.current());
        const auto write = [&](const char* item, int32_t id) {
            MenuItem* it = page_.Find(item);
            const char* s = text(user, id >= 0 ? id : it ? it->ttId : -1);
            if (it && s)
            {
                it->text = s, it->hasText = true;
                if (const size_t at = respawn_.empty() ? std::string::npos : it->text.find("STR_RESPAWN"); at != std::string::npos)
                    it->text.replace(at, 11u, respawn_);
            }
        };
        write("ITEM_ID_TUTO_TITLE", def.title);
        write("ITEM_ID_TUTO_TEXT", def.page[t.page()]);
        write("ITEM_ID_TUTO_BTN_OK", -1);
        if (MenuItem* icon = page_.Find("ITEM_ID_TUTO_ICONE"))
            for (uint32_t& m : icon->material)
                m = MenuNameId(def.icon);
        if (MenuItem* ok = page_.Find("ITEM_ID_TUTO_BTN_OK"))
            ok->focused = true;
    }
    quads_.clear();
    BuildMenuPage(layout_, page_, &quads_);
    if (changed)
    {
        std::vector<uint32_t> needed;
        for (const MenuItem& it : page_.items)
            if (it.material[0] != 0u)
                needed.push_back(it.material[0]);
        draw_.Sync(needed, quads_, false);
    }
    draw_.Draw(quads_);
}

void TutorialPopup::Release()
{
    if (shown_ >= 0)
        draw_.Release();
    shown_ = -1;
}

#endif // __vita__

} // namespace fuelgx
