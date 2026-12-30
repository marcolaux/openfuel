// The buttons of the ride: defaults, the choice of a new one, the settings file and the pad the ride sees.
#include "test_tmp.h"
#include "fuelgx/controls.h"
#include "fuelgx/ingame_vehicle.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace fuelgx;
using platform::PadState;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static PadState Held(uint32_t buttons)
{
    PadState p;
    p.held = p.pressed = buttons;
    return p;
}

int main()
{
    const ControlBindings defaults;
    // The default buttons are exactly what the ride did before there was a choice.
    for (uint32_t bit = 1u; bit <= platform::kPadSelect; bit <<= 1)
    {
        const PadState raw = Held(bit);
        const VehicleInput before = BuildVehicleInputFromPad(raw), after = BuildVehicleInputFromPad(defaults.Apply(raw));
        CHECK(before.throttle == after.throttle && before.brake == after.brake && before.handbrake == after.handbrake &&
              before.resetToTrack == after.resetToTrack && before.steer == after.steer);
        CHECK(GpsTogglePressed(raw) == GpsTogglePressed(defaults.Apply(raw)));
    }
    CHECK(defaults.OnceButtons() == (platform::kPadTriangle | platform::kPadSelect | platform::kPadBack));

    ControlBindings b;
    CHECK(!b.Assign(ControlAction::Brake, platform::kPadR1) && b.IsDefault()); // gas has it
    CHECK(!b.Assign(ControlAction::Brake, platform::kPadStart));               // START is the menu
    CHECK(!b.Assign(ControlAction::Brake, platform::kPadLeft));                // steering
    CHECK(!b.Assign(ControlAction::Brake, platform::kPadUp | platform::kPadDown)); // one button at a time
    CHECK(b.Assign(ControlAction::Brake, platform::kPadUp) && b.Of(ControlAction::Brake) == platform::kPadUp);
    CHECK(BuildVehicleInputFromPad(b.Apply(Held(platform::kPadUp))).brake == 1.0f);
    CHECK(BuildVehicleInputFromPad(b.Apply(Held(platform::kPadL1))).brake == 0.0f); // the old one is free
    CHECK(b.Assign(ControlAction::Handbrake, platform::kPadL1));
    CHECK(BuildVehicleInputFromPad(b.Apply(Held(platform::kPadL1))).handbrake);
    CHECK(!BuildVehicleInputFromPad(b.Apply(Held(platform::kPadSquare))).handbrake);
    // Assigning one button to an action with two leaves the other free; its own two count as its own.
    CHECK(b.Assign(ControlAction::Accelerate, platform::kPadConfirm) && b.Of(ControlAction::Accelerate) == platform::kPadConfirm);
    CHECK(BuildVehicleInputFromPad(b.Apply(Held(platform::kPadConfirm))).throttle == 1.0f);
    CHECK(BuildVehicleInputFromPad(b.Apply(Held(platform::kPadR1))).throttle == 0.0f);
    CHECK(b.Assign(ControlAction::View, platform::kPadR1) && (b.OnceButtons() & platform::kPadR1));
    CHECK(b.Holder(platform::kPadR1) == ControlAction::View);
    // Left and right of the d-pad and START stay what they are.
    CHECK(b.Apply(Held(platform::kPadStart | platform::kPadLeft)).held == (platform::kPadStart | platform::kPadLeft));

    // SELECT opens the map, Triangle alone puts the vehicle back, up and down lean while no action has them.
    const ControlBindings own;
    CHECK(own.Of(ControlAction::Map) == platform::kPadSelect && own.Of(ControlAction::Respawn) == platform::kPadTriangle);
    CHECK(own.Apply(Held(platform::kPadSelect)).held == platform::kPadSelect);
    CHECK(!BuildVehicleInputFromPad(own.Apply(Held(platform::kPadSelect))).resetToTrack);
    CHECK(BuildVehicleInputFromPad(own.Apply(Held(platform::kPadUp))).pitchInput == -1.0f);
    CHECK(BuildVehicleInputFromPad(own.Apply(Held(platform::kPadDown))).pitchInput == 1.0f);
    CHECK(BuildVehicleInputFromPad(b.Apply(Held(platform::kPadUp))).pitchInput == 0.0f); // b's brake is on up
    ControlBindings moved;
    CHECK(moved.Assign(ControlAction::Accelerate, platform::kPadR1) && moved.Assign(ControlAction::Map, platform::kPadConfirm));
    CHECK(moved.Apply(Held(platform::kPadConfirm)).held == platform::kPadSelect && (moved.OnceButtons() & platform::kPadConfirm));

    // Files from before the map: the old default gives SELECT from the respawn to the map; a SELECT in use stays.
    const auto file = [](uint32_t accelerate, uint32_t respawn) {
        return "accelerate " + std::to_string(accelerate) + "\nbrake " + std::to_string(platform::kPadL1) + "\nhandbrake " +
               std::to_string(platform::kPadSquare) + "\nrespawn " + std::to_string(respawn) + "\ngps " +
               std::to_string(platform::kPadBack) + "\nview 0\n";
    };
    ControlBindings old;
    CHECK(ControlsFromText(file(platform::kPadR1 | platform::kPadConfirm, platform::kPadTriangle | platform::kPadSelect), &old));
    CHECK(old == ControlBindings());
    CHECK(ControlsFromText(file(platform::kPadR1, platform::kPadSelect), &old));
    CHECK(old.Of(ControlAction::Respawn) == platform::kPadSelect && old.Of(ControlAction::Map) == 0u);
    CHECK(ControlsFromText(file(platform::kPadSelect, platform::kPadTriangle), &old));
    CHECK(old.Of(ControlAction::Accelerate) == platform::kPadSelect && old.Of(ControlAction::Map) == 0u);
    CHECK(ControlsFromText(ControlsToText(old), &old) && old.Of(ControlAction::Map) == 0u);

    ControlBindings read;
    CHECK(ControlsFromText(ControlsToText(b), &read) && read == b);
    CHECK(!ControlsFromText("", &read) && !ControlsFromText("accelerate 512\n", &read));
    std::string twice = ControlsToText(ControlBindings());
    twice.replace(twice.find("brake 256"), 9u, "brake 512"); // R twice
    CHECK(!ControlsFromText(twice, &read) && read == b); // untouched when refused

    const std::string path = fuelgx::test::TmpFile("fuelgx_controls_test.cfg");
    CHECK(SaveControls(path.c_str(), b) && LoadControls(path.c_str(), &read) && read == b);
    std::FILE* f = std::fopen(path.c_str(), "wb");
    std::fputs("nonsense\n", f);
    std::fclose(f);
    CHECK(!LoadControls(path.c_str(), &read) && read.IsDefault()); // damaged: the defaults
    std::remove(path.c_str());
    CHECK(!LoadControls(path.c_str(), &read) && read.IsDefault());

    { // Cut off while written: the old file or a whole ".new", never half of one.
        const std::string fresh = path + ".new", text = ControlsToText(b);
        const auto put = [](const std::string& at, const std::string& what) {
            std::FILE* out = std::fopen(at.c_str(), "wb");
            std::fputs(what.c_str(), out);
            std::fclose(out);
        };
        const ControlBindings defaults;
        for (size_t n = 0u; n < text.size(); ++n)
        {
            std::remove(path.c_str());
            put(fresh, text.substr(0u, n)); // the old one removed, the new one not whole: cannot be taken
            CHECK(!LoadControls(path.c_str(), &read) && read.IsDefault());
            put(path, ControlsToText(defaults)); // the old one still there
            CHECK(LoadControls(path.c_str(), &read) && read == defaults);
        }
        std::remove(path.c_str());
        put(fresh, text); // between the removing and the renaming
        CHECK(LoadControls(path.c_str(), &read) && read == b);
        CHECK(std::remove(fresh.c_str()) != 0 && LoadControls(path.c_str(), &read) && read == b); // put in place
        std::remove(path.c_str());
        put(fresh, text);
        CHECK(SaveControls(path.c_str(), defaults) && LoadControls(path.c_str(), &read) && read == defaults);
        std::remove(path.c_str());
    }

    CHECK(ControlButtonsText(ControlAction::View, 0u) == "STR_MENU_L1 + STR_MENU_START");
    CHECK(ControlButtonsText(ControlAction::Accelerate, ControlBindings().Of(ControlAction::Accelerate)) == "STR_MENU_R1  STR_MENU_VALID");

    // Held over from a menu: the bound button does nothing until it was let go.
    DrivePad drive;
    drive.SetOnce(b.OnceButtons());
    PadState held = Held(platform::kPadR1); // the view's button now
    drive.Away(held);
    CHECK(!(drive.Ride(held).held & platform::kPadR1));

    std::printf("controls_test: %d failures\n", failures);
    return failures ? 1 : 0;
}
