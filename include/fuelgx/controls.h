#pragma once
// Which button does what while driving. The original's page is "Custom Config" (PageOptionsControllerConfigChange, texts
// 240-242, 484): every action with its control, a new one by pressing it, "already used" for one that has an action, and
// back to the defaults. The Vita has few buttons, so only the seven actions of the ride can be changed. START (the pause
// menu), the D-pad's left and right and both sticks cannot (up and down of the D-pad lean while no action has them), and
// the menus do not look at this table: no choice can stop the
// player from leaving a menu.

#include "fuelgx/vita_platform.h"

#include <cstdint>
#include <string>

namespace fuelgx
{

enum class ControlAction : uint8_t // order of the list
{
    Accelerate,
    Brake,
    Handbrake,
    Respawn,
    Gps,  // "Hide/Show 3D GPS"
    View, // "Change view"; 0: the combination of L and START, as before there was a choice
    Map,  // "Map": opens the menu's map; 0: none, where a saved layout had SELECT in use
    Count,
};

constexpr int32_t kControlActions = static_cast<int32_t>(ControlAction::Count);

// The buttons an action may take.
constexpr uint32_t kBindableButtons = platform::kPadConfirm | platform::kPadBack | platform::kPadSquare | platform::kPadTriangle |
    platform::kPadL1 | platform::kPadR1 | platform::kPadSelect | platform::kPadUp | platform::kPadDown;

struct ControlBindings
{
    uint32_t buttons[kControlActions] = {platform::kPadR1 | platform::kPadConfirm, platform::kPadL1, platform::kPadSquare,
        platform::kPadTriangle, platform::kPadBack, 0u, platform::kPadSelect};

    uint32_t Of(ControlAction a) const { return buttons[static_cast<size_t>(a)]; }
    bool operator==(const ControlBindings& o) const;
    bool IsDefault() const { return *this == ControlBindings(); }
    // The action that has `button`, or Count.
    ControlAction Holder(uint32_t button) const;
    // `button` is one bit of kBindableButtons. False (and nothing changes) when another action has it.
    bool Assign(ControlAction a, uint32_t button);
    // Buttons that act once per press: held over from a menu they must do nothing in the ride (DrivePad).
    uint32_t OnceButtons() const { return Of(ControlAction::Respawn) | Of(ControlAction::Gps) | Of(ControlAction::View) | Of(ControlAction::Map); }
    // The pad as the ride reads it: the buttons of each action moved to the ones the program looks for (R gas, L brake,
    // Square handbrake, Triangle respawn, Circle GPS, SELECT map). The change of view is not part of it. The D-pad's up
    // and down stay where no action has them: they lean.
    platform::PadState Apply(const platform::PadState& pad) const;
};

// The settings file (the save is not touched). A file that is missing, damaged or names a button twice gives the defaults.
std::string ControlsToText(const ControlBindings& b);
bool ControlsFromText(const std::string& text, ControlBindings* out);
bool LoadControls(const char* path, ControlBindings* out);
bool SaveControls(const char* path, const ControlBindings& b);

// What the page shows for the buttons of an action, with the pad symbols of the game's font ("STR_MENU_VALID").
std::string ControlButtonsText(ControlAction a, uint32_t buttons);

} // namespace fuelgx
