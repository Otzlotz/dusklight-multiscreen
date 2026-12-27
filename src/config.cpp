#include "config.hpp"
#include "screen.hpp"

#include "dusk/multiscreen_display.h"
#include "tracker/tracker_client.hpp"
#include "dusk/settings.h"
#include "dusk/guide/browser.hpp"

#include "mods/service.hpp"
#include "mods/svc/config.h"
#include "mods/svc/log.hpp"
#include "mods/svc/ui.h"

namespace dsc::config {
namespace {

ConfigVarHandle g_haptics = 0;
ConfigVarHandle g_fpsOnCompanion = 0;
ConfigVarHandle g_guideEnabled = 0;
ConfigVarHandle g_hudMode = 0;
ConfigVarHandle g_mainHud = 0;
ConfigVarHandle g_trackerChecks = 0;
ConfigVarHandle g_trackerPort = 0;

const char* const kLayouts[] = {"Wii U style (HUD on bottom)", "3DS style (hearts + A/B on top)"};
// Main-window HUD levels; the order is the stored value.
const char* const kMainHudLevels[] = {"Hide all", "Hearts and buttons only", "Show all"};
constexpr int64_t kMainHudHearts = 1;
constexpr int64_t kMainHudShowAll = 2;

// Pull every var into the in-memory settings the ported companion code reads.
void sync_from_config() {
    auto& s = dusk::getSettings();
    bool b = false;
    int64_t i = 0;
    if (svc_config->get_int(mod_ctx, g_hudMode, &i) == MOD_OK) {
        s.game.dualScreenHudMode.setValue(i == 0 ? kDualHudCinematic : kDualHudFunctional);
    }
    if (svc_config->get_int(mod_ctx, g_mainHud, &i) == MOD_OK) {
        dusk::dualscreen::setMainHudKept(i == kMainHudShowAll);
        dusk::dualscreen::setMainHudHeartsOnly(i == kMainHudHearts);
    }
    if (svc_config->get_bool(mod_ctx, g_haptics, &b) == MOD_OK) {
        s.game.dualScreenHaptics.setValue(b);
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

void on_open_browser(ModContext*, void*) {
    if (!dusk::guide::open_browser(dusk::guide::kDefaultGuideUrl)) {
        mods::log::warn("guide browser could not be opened");
    }
}

bool browser_disabled(ModContext*, void*) {
    return !dusk::getSettings().game.guideEnabled.getValue() || !dusk::guide::browser_available();
}

ModResult build_panel(ModContext*, UiElementHandle panel, void*, ModError*) {
    ModResult r = add_bound(panel, UI_CONTROL_DROPDOWN, "Layout",
        "Wii U style puts the whole HUD on the second screen. 3DS style leaves hearts and the "
        "A/B buttons to the main window and turns the second screen into a control surface "
        "(pair it with the main window showing at least those).",
        g_hudMode, kLayouts, std::size(kLayouts));
    if (r != MOD_OK) {
        return r;
    }
    r = add_bound(panel, UI_CONTROL_DROPDOWN, "HUD on main window",
        "Hide all moves the whole HUD to the second screen. Hearts and buttons only keeps the "
        "hearts and the A/B buttons on the main window and nothing else. Show all leaves the "
        "game's own HUD as if this mod were not installed (for HUD mods such as Twilight HD); "
        "the second screen still shows everything.",
        g_mainHud, kMainHudLevels, std::size(kMainHudLevels));
    if (r != MOD_OK) {
        return r;
    }
    // Desktop: no device vibrator; the second screen is a window on another monitor or a
    // Touchveil touch app.
    r = dsc::screen::add_panel_controls(panel);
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
        port.help_rml = "The port the Item Tracker mod serves on (its own panel shows it; 38100 "
                        "unless you changed it there).";
        port.binding = UI_BINDING_CONFIG_VAR;
        port.config_var = g_trackerPort;
        port.min = 1;
        port.max = 65535;
        r = svc_ui->pane_add_control(mod_ctx, panel, &port, nullptr);
        if (r != MOD_OK) {
            return r;
        }
    }
    r = add_bound(panel, UI_CONTROL_TOGGLE, "FPS counter on bottom screen",
        "Draw the frame-rate counter on the companion instead of the main screen.",
        g_fpsOnCompanion);
    if (r != MOD_OK) {
        return r;
    }
    r = add_bound(panel, UI_CONTROL_TOGGLE, "Walkthrough guide",
        "Offline walkthrough reader on the bottom screen. Save pages with the in-app browser "
        "below, or put browser-saved .html pages in the guides/import folder of the mod's data "
        "directory.",
        g_guideEnabled);
    if (r != MOD_OK) {
        return r;
    }
    UiControlDesc button = UI_CONTROL_DESC_INIT;
    button.kind = UI_CONTROL_BUTTON;
    button.label = "Get a guide (in-app browser)";
    button.help_rml = "Opens zeldadungeon.net in an overlay on the main screen; the game keeps "
                      "running. Save a walkthrough page and its chapters are imported for the reader.";
    button.on_pressed = on_open_browser;
    button.is_disabled = browser_disabled;
    return svc_ui->pane_add_control(mod_ctx, panel, &button, nullptr);
}

}  // namespace

bool init() {
    if (!register_int("hud_mode", 1, g_hudMode) || !register_int("main_hud", kMainHudHearts, g_mainHud) || !register_bool("haptics", true, g_haptics) ||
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
