#include "fuelgx/controls.h"
#include "fuelgx/language.h"
#include "fuelgx/safe_file.h"

#include <cstdio>
#include <cstring>

namespace fuelgx
{

namespace
{

constexpr const char* kNames[kControlActions] = {"accelerate", "brake", "handbrake", "respawn", "gps", "view", "map"};

bool OneButton(uint32_t b) { return b != 0u && (b & (b - 1u)) == 0u; }

// Every action has a button (the view may keep the combination), no button does two things, and only bindable ones.
bool Valid(const ControlBindings& b)
{
    uint32_t seen = 0u;
    for (int32_t i = 0; i < kControlActions; ++i)
    {
        const uint32_t m = b.buttons[i];
        const bool free = i == static_cast<int32_t>(ControlAction::View) || i == static_cast<int32_t>(ControlAction::Map);
        if ((m == 0u && !free) || (m & ~kBindableButtons) != 0u || (m & seen) != 0u)
            return false;
        seen |= m;
    }
    return true;
}

} // namespace

bool ControlBindings::operator==(const ControlBindings& o) const
{
    return std::memcmp(buttons, o.buttons, sizeof(buttons)) == 0;
}

ControlAction ControlBindings::Holder(uint32_t button) const
{
    for (int32_t i = 0; i < kControlActions; ++i)
        if (buttons[i] & button)
            return static_cast<ControlAction>(i);
    return ControlAction::Count;
}

bool ControlBindings::Assign(ControlAction a, uint32_t button)
{
    if (a >= ControlAction::Count || !OneButton(button) || !(button & kBindableButtons))
        return false;
    const ControlAction holder = Holder(button);
    if (holder != ControlAction::Count && holder != a)
        return false;
    buttons[static_cast<size_t>(a)] = button;
    return true;
}

platform::PadState ControlBindings::Apply(const platform::PadState& pad) const
{
    constexpr uint32_t kTo[kControlActions] = {platform::kPadR1, platform::kPadL1, platform::kPadSquare, platform::kPadTriangle,
        platform::kPadBack, 0u, platform::kPadSelect};
    uint32_t taken = 0u;
    for (uint32_t b : buttons)
        taken |= b;
    const uint32_t lean = (platform::kPadUp | platform::kPadDown) & ~taken;
    platform::PadState own = pad;
    own.held &= ~(kBindableButtons & ~lean);
    own.pressed &= ~(kBindableButtons & ~lean);
    own.released &= ~(kBindableButtons & ~lean);
    for (int32_t i = 0; i < kControlActions; ++i)
    {
        if (pad.held & buttons[i])
            own.held |= kTo[i];
        if (pad.pressed & buttons[i])
            own.pressed |= kTo[i];
        if ((pad.released & buttons[i]) && !(pad.held & buttons[i]))
            own.released |= kTo[i];
    }
    return own;
}

std::string ControlsToText(const ControlBindings& b)
{
    std::string out = "# buttons of the ride, written by Options > Controls\n";
    for (int32_t i = 0; i < kControlActions; ++i)
    {
        char line[48];
        std::snprintf(line, sizeof(line), "%s %u\n", kNames[i], static_cast<unsigned>(b.buttons[i]));
        out += line;
    }
    return out;
}

bool ControlsFromText(const std::string& text, ControlBindings* out)
{
    ControlBindings b;
    uint32_t found = 0u;
    size_t at = 0u;
    while (at < text.size())
    {
        size_t end = text.find('\n', at);
        if (end == std::string::npos)
            end = text.size();
        const std::string line = text.substr(at, end - at);
        at = end + 1u;
        char name[16];
        unsigned value = 0u;
        if (line.empty() || line[0] == '#' || std::sscanf(line.c_str(), "%15s %u", name, &value) != 2)
            continue;
        for (int32_t i = 0; i < kControlActions; ++i)
            if (std::strcmp(name, kNames[i]) == 0)
                b.buttons[i] = value, found |= 1u << i;
    }
    // A file from before the map could be chosen: SELECT opens it, unless the player gave SELECT to something. The old
    // default had SELECT beside Triangle on the respawn; that one gives it up.
    const uint32_t map = 1u << static_cast<uint32_t>(ControlAction::Map);
    if (!(found & map))
    {
        uint32_t& select = b.buttons[static_cast<size_t>(ControlAction::Map)];
        select = platform::kPadSelect;
        for (int32_t i = 0; i < static_cast<int32_t>(ControlAction::Map); ++i)
            if (b.buttons[i] & platform::kPadSelect)
            {
                if (b.buttons[i] == platform::kPadSelect)
                    select = 0u;
                else
                    b.buttons[i] &= ~static_cast<uint32_t>(platform::kPadSelect);
            }
        found |= map;
    }
    if (found != (1u << kControlActions) - 1u || !Valid(b))
        return false;
    *out = b;
    return true;
}

// A whole file ends with the line of the last action: a ".new" cut off before it is not taken for an older file.
static bool ControlsFileParses(const std::string& text)
{
    ControlBindings b;
    return ControlsFromText(text, &b);
}

bool LoadControls(const char* path, ControlBindings* out)
{
    *out = ControlBindings();
    std::string text;
    if (ReadTextFile(path, &text) && ControlsFromText(text, out))
        return true;
    const auto whole = [](const std::string& t) { return t.find("\nmap ") != std::string::npos && ControlsFileParses(t); };
    return LoadSettledText(path, &text, whole) && ControlsFromText(text, out);
}

bool SaveControls(const char* path, const ControlBindings& b)
{
    return SaveTextSafely(path, ControlsToText(b), ControlsFileParses);
}

std::string ControlButtonsText(ControlAction a, uint32_t buttons)
{
    const struct { uint32_t bit; const char* text; } kShown[] = {
        {platform::kPadL1, "STR_MENU_L1"}, {platform::kPadR1, "STR_MENU_R1"}, {platform::kPadConfirm, "STR_MENU_VALID"},
        {platform::kPadBack, "STR_MENU_BACK"}, {platform::kPadSquare, "STR_MENU_CANCEL"},
        {platform::kPadTriangle, "STR_MENU_VALI2"}, {platform::kPadSelect, "STR_MENU_SELECT"}, {platform::kPadUp, PortText(PortWord::DPadUp)},
        {platform::kPadDown, PortText(PortWord::DPadDown)}};
    if (buttons == 0u && a == ControlAction::View)
        return "STR_MENU_L1 + STR_MENU_START";
    std::string out;
    for (const auto& s : kShown)
        if (buttons & s.bit)
            out += (out.empty() ? "" : "  ") + std::string(s.text);
    return out;
}

} // namespace fuelgx
