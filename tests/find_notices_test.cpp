// The notices of free ride (find_notices.h): their queue, and the game's pages they are written into.

#include "fuelgx/find_notices.h"
#include "retail_path.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

using namespace fuelgx;

namespace
{

int g_failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) \
            std::printf("FAIL %d: %s\n", __LINE__, #x), ++g_failures; \
    } while (0)

bool Near(float a, float b) { return std::fabs(a - b) < 0.01f; }

void TestQueue()
{
    FindNotices q;
    CHECK(!q.current() && q.alpha() == 0.0f);
    q.Queue(MakeFindNotice(FindNotice::LiverySpotted));
    q.Queue(MakeFuelNotice(100u, 900u));
    CHECK(q.current()->kind == FindNotice::LiverySpotted && q.waiting() == 1u);
    CHECK(q.alpha() == 0.0f); // half a second in
    q.Step(0.25f);
    CHECK(Near(q.alpha(), 0.5f));
    q.Step(2.0f);
    CHECK(q.alpha() == 1.0f);
    q.Step(2.5f);
    CHECK(Near(q.alpha(), 0.5f) && q.current()->kind == FindNotice::LiverySpotted);
    const uint32_t first = q.serial();
    q.Step(0.25f);
    CHECK(q.current()->kind == FindNotice::Fuel && q.current()->won == 100u && q.serial() != first && q.waiting() == 0u);

    // A caught truck takes the place of what is up; what waits comes after it.
    q.Queue(MakeFindNotice(FindNotice::VistaFound));
    q.ShowNow(MakeCaughtNotice(HubSpecialVehicleKind::DopplerLivery, "x"));
    CHECK(q.current()->kind == FindNotice::LiveryTruck && q.waiting() == 1u);
    q.Step(5.0f);
    CHECK(q.current()->kind == FindNotice::VistaFound);
    q.Step(5.0f);
    CHECK(!q.current());
    q.Step(1.0f);
    q.ShowNow(MakeCaughtNotice(HubSpecialVehicleKind::Maverick, "Hammer"));
    CHECK(q.current()->kind == FindNotice::MaverickCaught && std::strcmp(q.current()->text, "Hammer") == 0);

    q.Clear();
    for (int i = 0; i < 40; ++i)
        q.Queue(MakeFuelNotice(static_cast<uint32_t>(i), 0u));
    CHECK(q.waiting() == FindNotices::kWaiting && q.current()->won == 0u);
    CHECK(MakeCaughtNotice(HubSpecialVehicleKind::DopplerVista, "").kind == FindNotice::VistaTruck &&
          MakeCaughtNotice(HubSpecialVehicleKind::DopplerChallenge, "").kind == FindNotice::ChallengeTruck);
    const std::string longName(31u, 'a');
    CHECK(std::strcmp(MakeFindNotice(FindNotice::Trophy, (longName + longName + "a\xC3\xA9" "b").c_str()).text,
                      (longName + longName + "a").c_str()) == 0); // no half letter at the end
}

const char* Text(void*, int32_t id)
{
    switch (id)
    {
    case 5922: return "CHALLENGE SPOTTED!";
    case 5924: return "NEW LIVERY COLLECTED FOR %s!";
    case 5953: return "YOU WON THE VEHICLE %s!";
    default: return "?";
    }
}

// What a page shows: the texts one after the other.
std::string Shown(const MenuPage& page)
{
    std::string out;
    for (const MenuItem& it : page.items)
        if (it.kind == MenuItemKind::Label)
            out += (it.hasText ? it.text : std::string("#") + std::to_string(it.ttId)) + "|";
    return out;
}

bool HasPicture(const MenuPage& page, const char* name)
{
    for (const MenuItem& it : page.items)
        if (it.kind == MenuItemKind::Image && it.material[0] == MenuNameId(name))
            return true;
    return false;
}

void TestPages()
{
    MenuScript script;
    if (!script.Open(RetailPath("GameTsc/Interface/InterfacesInfosPacked.tsc").c_str()))
    {
        std::printf("INFO: no InterfacesInfosPacked.tsc, pages not checked\n");
        return;
    }
    const struct
    {
        FindNoticeEntry notice;
        const char* picture;
        const char* text;
    } kWant[] = {
        {MakeFindNotice(FindNotice::ChallengeSpotted), "MAP_CHALLENGE_NONE_ICON", "#5922|"},
        {MakeFindNotice(FindNotice::LiverySpotted), "ICONE_LIVERY_END_RACE", "#5920|"},
        {MakeFindNotice(FindNotice::VistaSpotted), "MAP_VISTAPOINT_ICON", "#5921|"},
        {MakeFindNotice(FindNotice::LiveryFound, "Mudhopper"), "ICONE_LIVERY_END_RACE", "NEW LIVERY COLLECTED FOR Mudhopper!|"},
        {MakeFindNotice(FindNotice::VistaFound), "MAP_VISTAPOINT_ICON", "#5926|"},
        {MakeFindNotice(FindNotice::MaverickCaught, "Hammer"), "ICONE_VEHICLE_END_RACE", "YOU WON THE VEHICLE Hammer!|"},
        {MakeFindNotice(FindNotice::LiveryTruck), "ICONE_LIVERY_END_RACE", "#5948|"},
        {MakeFindNotice(FindNotice::VistaTruck), "MAP_VISTAPOINT_ICON", "#5947|"},
        {MakeFindNotice(FindNotice::ChallengeTruck), "MAP_CHALLENGE_NONE_ICON", "#5946|"},
        {MakeFuelNotice(400u, 10400u), "MAP_FUEL_ICON", "#803|#5938|10400|+400|"},
        {MakeFindNotice(FindNotice::Trophy, "TROPHY WON", "Name"), "MAP_CAREER_GOLD_ICON", "Name|TROPHY WON|"},
    };
    static_assert(sizeof(kWant) / sizeof(kWant[0]) == static_cast<size_t>(FindNotice::Count));
    for (const auto& w : kWant)
    {
        MenuPage page;
        const bool loaded = script.Load(FindNoticePage(w.notice.kind), &page);
        PrepareFindNoticePage(w.notice.kind, &page);
        SetFindNoticePage(w.notice, &Text, nullptr, &page);
        const std::string shown = Shown(page);
        uint32_t images = 0u;
        for (const MenuItem& it : page.items)
            images += it.kind == MenuItemKind::Image;
        if (!loaded || shown != w.text || !HasPicture(page, w.picture) || !HasPicture(page, "INFOSIDE") || images != 2u)
        {
            std::printf("FAIL page %s: %s\n", FindNoticePage(w.notice.kind), shown.c_str());
            ++g_failures;
        }
    }
}

} // namespace

int main()
{
    TestQueue();
    TestPages();
    std::printf("find_notices_test: %s\n", g_failures ? "FAILED" : "ok");
    return g_failures ? 1 : 0;
}
