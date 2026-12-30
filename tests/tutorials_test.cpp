// Tutorial pop-ups: once per profile, pages, input, and what asks for them.

#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/tutorials.h"

#include <cstdio>

using namespace fuelgx;

namespace
{
int checks = 0, failures = 0;
void Check(bool ok, const char* what)
{
    ++checks;
    if (!ok)
        ++failures, std::printf("FAIL: %s\n", what);
}

constexpr uint32_t Bit(Tutorial t) { return 1u << static_cast<uint32_t>(t); }

platform::PadState Pad(bool held, bool pressed)
{
    platform::PadState p;
    p.connected = true;
    p.held = held ? platform::kPadConfirm : 0u;
    p.pressed = pressed ? platform::kPadConfirm : 0u;
    return p;
}

void TestTable()
{
    uint32_t pages = 0u;
    for (uint32_t i = 0u; i < static_cast<uint32_t>(Tutorial::Count); ++i)
    {
        const TutorialDef& d = TutorialInfo(static_cast<Tutorial>(i));
        Check(d.title > 0 && d.pages >= 1u && d.pages <= 4u && d.icon, "every pop-up has title, pages and picture");
        for (uint32_t p = 0u; p < d.pages; ++p)
            Check(d.page[p] > 0, "every page has a text");
        pages += d.pages;
    }
    Check(pages == 25u, "25 pages in all");
    Check(TutorialInfo(Tutorial::StartEngines).pages == 4u && TutorialInfo(Tutorial::StartEngines).title == 2910, "start your engines");
    Check(TutorialForCapture(HubSpecialVehicleKind::DopplerLivery) == Tutorial::LiveryDoppler, "capture: livery Doppler");
    Check(TutorialForCapture(HubSpecialVehicleKind::NormalTraffic) == Tutorial::Count, "capture: nothing for traffic");
}

void TestQueue()
{
    Tutorials t;
    uint32_t seen = 0u;
    Check(!t.Request(Tutorial::FreeRide, seen), "off: nothing is asked for");
    t.enabled = true;
    Check(t.Request(Tutorial::BackOnTrack, seen) && t.Request(Tutorial::SmartGps, seen), "two wait");
    Check(!t.Request(Tutorial::SmartGps, seen), "one waits once");
    Check(!t.Request(Tutorial::Count, seen), "no such pop-up");
    Check(t.current() == Tutorial::BackOnTrack && t.page() == 0u, "in the order asked");
    Check(!t.Advance(&seen) && t.page() == 1u && seen == 0u, "the second page first");
    Check(t.Advance(&seen) && seen == Bit(Tutorial::BackOnTrack), "read to the end: seen");
    Check(t.current() == Tutorial::SmartGps && t.page() == 0u, "then the next");
    Check(t.Advance(&seen) && !t.open(), "and none is left");
    Check(!t.Request(Tutorial::BackOnTrack, seen), "once per profile");
}

void TestStep()
{
    Tutorials t;
    t.enabled = true;
    uint32_t seen = 0u;
    bool finished = false;
    platform::PadState pad = Pad(true, true);
    Check(!t.Step(&pad, true, &seen, &finished) && pad.IsHeld(platform::kPadConfirm), "nothing open: the input is the game's");
    t.Request(Tutorial::Garage, seen);
    pad = Pad(true, true);
    Check(!t.Step(&pad, false, &seen, &finished) && pad.IsHeld(platform::kPadConfirm), "not visible yet: the game's");
    pad = Pad(false, false);
    Check(t.Step(&pad, true, &seen, &finished) && !finished && t.open(), "open: held back");
    pad = Pad(true, true);
    Check(t.Step(&pad, true, &seen, &finished) && finished && !t.open(), "accept closes the only page");
    Check(!pad.IsHeld(platform::kPadConfirm) && !pad.WasPressed(platform::kPadConfirm), "and the press is not passed on");
    pad = Pad(true, false);
    Check(t.Step(&pad, true, &seen, &finished) && !pad.IsHeld(platform::kPadConfirm), "still held: still taken");
    pad = Pad(false, false);
    t.Step(&pad, true, &seen, &finished);
    pad = Pad(true, true);
    Check(!t.Step(&pad, true, &seen, &finished) && pad.WasPressed(platform::kPadConfirm), "after letting go: the game's");
}

void TestWatch()
{
    Tutorials t;
    t.enabled = true;
    PlayerProfileSave p;
    p.MarkVistaDiscovered(3);
    t.Watch(p);
    Check(!t.open(), "what was there at the start asks for nothing");
    p.MarkChallengeKnown(7);
    t.Watch(p);
    Check(!t.open(), "a challenge the camp tells of asks for nothing");
    uint32_t seen = 0u;
    CompassSeen on;
    t.OnCompass(on, seen);
    Check(!t.open(), "nothing new on the compass");
    on.challenges = 2u;
    on.maverick = true;
    t.OnCompass(on, seen);
    Check(t.current() == Tutorial::Challenge, "a challenge spotted");
    t.OnCompass(on, seen);
    Check((t.Advance(&seen), t.Advance(&seen), t.current() == Tutorial::Maverick), "then the Maverick, each once");
    while (t.open())
        t.Advance(&seen);
    p.MarkVistaDiscovered(4);
    t.Watch(p);
    Check(t.open() && t.current() == Tutorial::VistaPoint, "another vista point");
}

} // namespace

int main()
{
    TestTable();
    TestQueue();
    TestStep();
    TestWatch();
    std::printf("tutorials_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
