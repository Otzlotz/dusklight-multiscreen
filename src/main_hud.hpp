#pragma once

// What of the game's HUD stays on the main window, from the two Mods-panel choices "Layout" and
// "HUD on main window". Pure, so tests/ can check every combination.

#include <cstdint>

namespace dsc {

// The stored values of "HUD on main window".
enum class MainHud : int64_t {
    HideAll = 0,
    HeartsAndButtons = 1,
    ShowAll = 2,
    HeartsAndItemButtons = 3,  // HeartsAndButtons plus X/Y; last because the values are stored
};

// The 3DS layout has no hearts and no A/B buttons of its own, so with it "Hide all" would leave
// them on neither screen, not even with little health left: it keeps them on the main window.
constexpr MainHud effective_main_hud(MainHud chosen, bool layout3ds) {
    return chosen == MainHud::HideAll && layout3ds ? MainHud::HeartsAndButtons : chosen;
}

// Hearts and A/B stay on the main window, the rest of the HUD does not (X/Y: see below).
constexpr bool keeps_hearts_and_buttons(MainHud level) {
    return level == MainHud::HeartsAndButtons || level == MainHud::HeartsAndItemButtons;
}

// X/Y stay beside A/B, with their item, ammo count and lantern oil gauge.
constexpr bool keeps_item_buttons(MainHud level) {
    return level == MainHud::HeartsAndItemButtons;
}

}  // namespace dsc
