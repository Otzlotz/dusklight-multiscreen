#include "config.hpp"
#include "main_hud.hpp"
#include "panel_util.hpp"
#include "screen.hpp"

#include "dusk/multiscreen_display.h"
#include "tracker/tracker_client.hpp"
#include "dusk/settings.h"

#include "mods/service.hpp"
#include "mods/svc/config.h"
#include "mods/svc/log.hpp"
#include "mods/svc/ui.h"

namespace dsc::config {
namespace {

ConfigVarHandle g_fpsOnCompanion = 0;
ConfigVarHandle g_guideEnabled = 0;
ConfigVarHandle g_hudMode = 0;
ConfigVarHandle g_mainHud = 0;
ConfigVarHandle g_trackerChecks = 0;
ConfigVarHandle g_trackerPort = 0;

const char* const kLayouts[] = {"Wii U style", "3DS style"};
// Main-window HUD levels from least to most, and the value each one stores.
const char* const kMainHudNames[] = {
    "Hide all", "Hearts and A/B", "Hearts, A/B and X/Y", "Show all"};
constexpr int64_t kMainHudRows[] = {static_cast<int64_t>(MainHud::HideAll),
    static_cast<int64_t>(MainHud::HeartsAndButtons),
    static_cast<int64_t>(MainHud::HeartsAndItemButtons), static_cast<int64_t>(MainHud::ShowAll)};
constexpr int64_t kDefaultMainHud = static_cast<int64_t>(MainHud::HeartsAndButtons);
const panel::OrderedDropdown kMainHudDropdown{
    &g_mainHud, kMainHudRows, std::size(kMainHudRows), kDefaultMainHud};
static_assert(std::size(kMainHudNames) == std::size(kMainHudRows));

// Pull every var into the in-memory settings the ported companion code reads.
void sync_from_config() {
    auto& s = dusk::getSettings();
    bool b = false;
    int64_t i = 0;
    if (svc_config->get_int(mod_ctx, g_hudMode, &i) == MOD_OK) {
        s.game.dualScreenHudMode.setValue(i == 0 ? kDualHudCinematic : kDualHudFunctional);
    }
    if (svc_config->get_int(mod_ctx, g_mainHud, &i) == MOD_OK) {
        const MainHud level = effective_main_hud(static_cast<MainHud>(i),
            s.game.dualScreenHudMode.getValue() == kDualHudFunctional);
        dusk::dualscreen::setMainHudKept(level == MainHud::ShowAll);
        dusk::dualscreen::setMainHudHeartsOnly(keeps_hearts_and_buttons(level));
        dusk::dualscreen::setMainHudItemButtons(keeps_item_buttons(level));
    }
    if (svc_config->get_bool(mod_ctx, g_guideEnabled, &b) == MOD_OK) {
        s.game.guideEnabled.setValue(b);
    }
    if (svc_config->get_bool(mod_ctx, g_trackerChecks, &b) == MOD_OK) {
        dsc::tracker::set_enabled(b);
    }
    if (svc_config->get_int(mod_ctx, g_trackerPort, &i) == MOD_OK) {
        dsc::tracker::set_port(static_cast<int>(i));
    }
    if (svc_config->get_bool(mod_ctx, g_fpsOnCompanion, &b) == MOD_OK) {
        // The host's overlay never knows corner 4; the companion just reads it.
        s.video.enableFpsOverlay.setValue(b);
        s.video.fpsOverlayCorner.setValue(b ? kFpsCornerCompanion : 0);
    }
}

void on_changed(ModContext*, ConfigVarHandle, const ConfigVarValue*, const ConfigVarValue*, void*) {
    sync_from_config();
}

bool register_bool(const char* name, bool def, ConfigVarHandle& out) {
    ConfigVarDesc desc = CONFIG_VAR_DESC_INIT;
    desc.name = name;
    desc.type = CONFIG_VAR_BOOL;
    desc.default_bool = def;
    return svc_config->register_var(mod_ctx, &desc, &out) == MOD_OK &&
           svc_config->subscribe(mod_ctx, out, on_changed, nullptr, nullptr) == MOD_OK;
}

bool register_int(const char* name, int64_t def, ConfigVarHandle& out) {
    ConfigVarDesc desc = CONFIG_VAR_DESC_INIT;
    desc.name = name;
    desc.type = CONFIG_VAR_INT;
    desc.default_int = def;
    return svc_config->register_var(mod_ctx, &desc, &out) == MOD_OK &&
           svc_config->subscribe(mod_ctx, out, on_changed, nullptr, nullptr) == MOD_OK;
}

ModResult add_bound(UiElementHandle panel, UiControlKind kind, const char* label, const char* help,
    ConfigVarHandle var, const char* const* options = nullptr, size_t optionCount = 0) {
    UiControlDesc control = UI_CONTROL_DESC_INIT;
    control.kind = kind;
    control.label = label;
    control.help_rml = help;
    control.binding = UI_BINDING_CONFIG_VAR;
    control.config_var = var;
    if (kind == UI_CONTROL_DROPDOWN) {
        control.options = options;
        control.option_count = optionCount;
    }
    return svc_ui->pane_add_control(mod_ctx, panel, &control, nullptr);
}

bool checks_off(ModContext*, void*) {
    bool on = true;
    svc_config->get_bool(mod_ctx, g_trackerChecks, &on);
    return !on;
}

// Grouped by what a player looks for: what is on which screen, what the second screen shows, and
// how it is put on a display. Each group starts with its most used control.
ModResult build_panel(ModContext*, UiElementHandle panel, void*, ModError*) {
    ModResult r = svc_ui->pane_add_section(mod_ctx, panel, "HUD");
    if (r != MOD_OK) {
        return r;
    }
    r = add_bound(panel, UI_CONTROL_DROPDOWN, "Second screen layout",
        "Wii U style: the whole HUD, with hearts and all buttons. 3DS style: touch controls and "
        "item buttons; hearts and A/B stay on the main window.",
        g_hudMode, kLayouts, std::size(kLayouts));
    if (r != MOD_OK) {
        return r;
    }
    UiControlDesc mainHud = UI_CONTROL_DESC_INIT;
    mainHud.kind = UI_CONTROL_DROPDOWN;
    mainHud.label = "HUD on main window";
    mainHud.help_rml =
        "What the main window keeps; the second screen shows everything its layout has either "
        "way. Hide all: nothing (with the 3DS style layout, which has no hearts, the hearts and "
        "A/B stay). Show all: the game's own HUD, untouched, also for HUD mods such as Twilight "
        "HD.";
    kMainHudDropdown.bind(mainHud);
    mainHud.options = kMainHudNames;
    mainHud.option_count = std::size(kMainHudNames);
    r = svc_ui->pane_add_control(mod_ctx, panel, &mainHud, nullptr);
    if (r != MOD_OK) {
        return r;
    }

    r = svc_ui->pane_add_section(mod_ctx, panel, "Map and guide");
    if (r != MOD_OK) {
        return r;
    }
    r = add_bound(panel, UI_CONTROL_TOGGLE, "Randomizer checks on map",
        "Mark every randomizer check on the second screen's maps. Green: in logic. Yellow: only "
        "with a trick outside the logic. Red: not reachable yet. Light grey: unknown. Small and "
        "dark: collected. Tap a mark to open its entry in the check guide. Needs TPTracker "
        "installed (and version 1.9 or later of the Archipelago mod for its rooms); with only the "
        "Dusklight Item Tracker, open checks are light grey.",
        g_trackerChecks);
    if (r != MOD_OK) {
        return r;
    }
    {
        UiControlDesc port = UI_CONTROL_DESC_INIT;
        port.kind = UI_CONTROL_NUMBER;
        port.label = "Item Tracker port";
        port.help_rml = "The port the Dusklight Item Tracker mod serves on (its own panel shows it; 38100 "
                        "unless you changed it there). TPTracker does not need it.";
        port.binding = UI_BINDING_CONFIG_VAR;
        port.config_var = g_trackerPort;
        port.min = 1;
        port.max = 65535;
        port.is_disabled = checks_off;
        r = svc_ui->pane_add_control(mod_ctx, panel, &port, nullptr);
        if (r != MOD_OK) {
            return r;
        }
    }
    r = add_bound(panel, UI_CONTROL_TOGGLE, "Walkthrough guide",
        "Offline walkthrough reader on the second screen. Save a walkthrough page as .html in "
        "your browser and put it in the guides/import folder of the mod's data directory.",
        g_guideEnabled);
    if (r != MOD_OK) {
        return r;
    }

    // Desktop: no device vibrator; the second screen is a window on another monitor or a
    // Touchveil touch app.
    r = dsc::screen::add_panel_controls(panel);
    if (r != MOD_OK) {
        return r;
    }

    r = svc_ui->pane_add_section(mod_ctx, panel, "Diagnostics");
    if (r != MOD_OK) {
        return r;
    }
    return add_bound(panel, UI_CONTROL_TOGGLE, "FPS counter on second screen",
        "Show the frame rate on the second screen too. Dusklight's own counter on the main "
        "window has its own setting and is not changed.",
        g_fpsOnCompanion);
}

}  // namespace

bool init() {
    if (!register_int("hud_mode", 1, g_hudMode) || !register_int("main_hud", kDefaultMainHud, g_mainHud) ||
        !register_bool("fps_on_companion", false, g_fpsOnCompanion) ||
        !register_bool("guide_enabled", true, g_guideEnabled) ||
        !register_bool("tracker_checks", true, g_trackerChecks) ||
        !register_int("tracker_port", dsc::tracker::kDefaultPort, g_trackerPort))
    {
        mods::log::error("failed to register config vars");
        return false;
    }
    sync_from_config();

    UiModsPanelDesc panelDesc = UI_MODS_PANEL_DESC_INIT;
    panelDesc.build = build_panel;
    if (svc_ui->register_mods_panel(mod_ctx, &panelDesc) != MOD_OK) {
        mods::log::error("failed to register the mod panel");
        return false;
    }
    return true;
}

}  // namespace dsc::config
