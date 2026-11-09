// Desktop second screen: a WindowService window the user drags onto another monitor. Replaces
// the Android Presentation (jni_bridge + CompanionManager) on Windows, macOS and Linux.
#include "desktop_window.hpp"

#include "present.hpp"

#include "dusk/dualscreen.h"

#include "mods/service.hpp"
#include "mods/svc/config.h"
#include "mods/svc/log.hpp"
#include "mods/svc/window.h"

#include <algorithm>
#include <iterator>

namespace dsc::desktop {
namespace {

constexpr const char* kTitle = "Dusklight - Second Screen";
constexpr int64_t kMinSize = 320;
constexpr int64_t kMaxSize = 7680;
// Keep clear of INT32_MIN, which WindowService reserves for "undefined position".
constexpr int64_t kPosLimit = 1 << 20;

ConfigVarHandle g_showWindow = 0;
ConfigVarHandle g_borderless = 0;
ConfigVarHandle g_uiSize = 0;  // index into kUiSizes
// Geometry is not on the panel: it is whatever the user last dragged the window to.
ConfigVarHandle g_placed = 0;
ConfigVarHandle g_posX = 0;
ConfigVarHandle g_posY = 0;
ConfigVarHandle g_width = 0;
ConfigVarHandle g_height = 0;

// UI size on the second screen. "Fit window" is the original behaviour: a fixed-height layout
// zoomed to whatever size the window is. The others keep the dashboard's elements at a fixed
// size and let a bigger window give the layout more room (canvas_layout.hpp,
// aux_canvas_expanding).
const char* const kUiSizeNames[] = {"Fit window (zoom)", "Small", "Normal", "Large", "Extra large"};
constexpr float kUiSizes[] = {0.0f, 0.75f, 1.0f, 1.25f, 1.5f};
constexpr int64_t kDefaultUiSize = 2;  // Normal
// Pixels per layout unit at "Normal" on a standard-density display: the 448-unit-tall layout
// is about 720 px, as in a 1280x720 window.
constexpr float kBaseUnitPx = 1.6f;

WindowHandle g_window = 0;
bool g_windowBorderless = false;
uint32_t g_logicalW = 0;
uint32_t g_pixelW = 0;  // with g_logicalW: the display density (2 on a 200% scaled monitor)
uint32_t g_logicalH = 0;
int32_t g_x = 0;
int32_t g_y = 0;

// Set from callbacks, handled in update(): never create or destroy windows from inside a config
// or window callback.
bool g_reconcile = false;
bool g_closeRequested = false;
// A drag fires a stream of MOVED/RESIZED events; store once the window has been still a moment
// instead of rewriting config.json every frame.
constexpr int kStoreDelayFrames = 30;
int g_storeCountdown = 0;

bool get_bool(ConfigVarHandle var, bool fallback) {
    bool v = fallback;
    return svc_config->get_bool(mod_ctx, var, &v) == MOD_OK ? v : fallback;
}

int64_t get_int(ConfigVarHandle var, int64_t fallback) {
    int64_t v = fallback;
    return svc_config->get_int(mod_ctx, var, &v) == MOD_OK ? v : fallback;
}

void on_config_changed(
    ModContext*, ConfigVarHandle, const ConfigVarValue*, const ConfigVarValue*, void*) {
    g_reconcile = true;
}

bool register_var(const char* name, ConfigVarType type, bool defBool, int64_t defInt,
    ConfigVarHandle& out, bool subscribe) {
    ConfigVarDesc desc = CONFIG_VAR_DESC_INIT;
    desc.name = name;
    desc.type = type;
    desc.default_bool = defBool;
    desc.default_int = defInt;
    if (svc_config->register_var(mod_ctx, &desc, &out) != MOD_OK) {
        return false;
    }
    return !subscribe ||
           svc_config->subscribe(mod_ctx, out, on_config_changed, nullptr, nullptr) == MOD_OK;
}

// Tells the dashboard how many pixels one layout unit gets. Scaled by the display density, so
// "Normal" looks the same physical size on a 4K monitor at 200% as on a 1080p one at 100%.
void apply_ui_size() {
    const int64_t index = std::clamp<int64_t>(
        get_int(g_uiSize, kDefaultUiSize), 0, static_cast<int64_t>(std::size(kUiSizes)) - 1);
    const float density = g_logicalW != 0 && g_pixelW != 0
        ? static_cast<float>(g_pixelW) / static_cast<float>(g_logicalW)
        : 1.0f;
    const float size = kUiSizes[index];
    dusk::dualscreen::setLayoutUnitPixels(size > 0.0f ? kBaseUnitPx * size * density : 0.0f);
}

void report_size(uint32_t pixelW, uint32_t pixelH) {
    g_pixelW = pixelW;
    dusk::dualscreen::setSurfaceSize(pixelW, pixelH);
    mouse::set_target(kTitle, g_logicalW, g_logicalH);
    apply_ui_size();  // the density may have changed (window moved to another monitor)
}

void on_window_event(ModContext*, WindowHandle window, const WindowEvent* event, void*) {
    if (window != g_window) {
        return;
    }
    switch (event->type) {
    case WINDOW_EVENT_CLOSE_REQUESTED:
        g_closeRequested = true;
        break;
    case WINDOW_EVENT_MOVED:
        g_x = event->x;
        g_y = event->y;
        g_storeCountdown = kStoreDelayFrames;
        break;
    case WINDOW_EVENT_RESIZED:
        g_logicalW = event->width;
        g_logicalH = event->height;
        report_size(event->pixel_width, event->pixel_height);
        g_storeCountdown = kStoreDelayFrames;
        break;
    default:
        break;
    }
}

void destroy_window() {
    present::set_window(0);
    if (g_window != 0) {
        svc_window->destroy_window(mod_ctx, g_window);
        g_window = 0;
    }
    g_closeRequested = false;
    g_storeCountdown = 0;
    dusk::dualscreen::setSurfaceSize(0, 0);
    dusk::dualscreen::setDisplayAvailable(false);
    mouse::set_target(nullptr, 0, 0);
}

bool create_window() {
    WindowDesc desc = WINDOW_DESC_INIT;
    desc.title = kTitle;
    desc.width = static_cast<uint32_t>(std::clamp<int64_t>(get_int(g_width, 1280), kMinSize, kMaxSize));
    desc.height = static_cast<uint32_t>(std::clamp<int64_t>(get_int(g_height, 720), kMinSize, kMaxSize));
    if (get_bool(g_placed, false)) {
        desc.x = static_cast<int32_t>(std::clamp<int64_t>(get_int(g_posX, 0), -kPosLimit, kPosLimit));
        desc.y = static_cast<int32_t>(std::clamp<int64_t>(get_int(g_posY, 0), -kPosLimit, kPosLimit));
    }
    g_windowBorderless = get_bool(g_borderless, false);
    desc.flags = WINDOW_FLAG_RESIZABLE | WINDOW_FLAG_HIDDEN;
    if (g_windowBorderless) {
        desc.flags |= WINDOW_FLAG_BORDERLESS;
    }
    desc.on_event = on_window_event;
    if (svc_window->create_window(mod_ctx, &desc, &g_window) != MOD_OK) {
        mods::log::error("could not create the second-screen window");
        g_window = 0;
        return false;
    }
    present::set_window(g_window);
    if (!present::has_target()) {
        mods::log::error("could not attach a present target to the second-screen window");
        destroy_window();
        return false;
    }
    // Before showing it: showing a window usually focuses it, and the game must keep focus.
    if (!mouse::make_unfocusable(kTitle)) {
        mods::log::warn("could not make the second-screen window non-focusable; clicking it "
                        "will take focus from the game window");
    }
    svc_window->show_window(mod_ctx, g_window);

    WindowInfo info = WINDOW_INFO_INIT;
    if (svc_window->get_info(mod_ctx, g_window, &info) == MOD_OK) {
        g_x = info.x;
        g_y = info.y;
        g_logicalW = info.width;
        g_logicalH = info.height;
        report_size(info.pixel_width, info.pixel_height);
    }
    dusk::dualscreen::setDisplayAvailable(true);
    return true;
}

void store_geometry() {
    // Each set fires on_config_changed; the reconcile it requests sees the values the window
    // itself reported and therefore changes nothing.
    svc_config->set_bool(mod_ctx, g_placed, true);
    svc_config->set_int(mod_ctx, g_posX, g_x);
    svc_config->set_int(mod_ctx, g_posY, g_y);
    svc_config->set_int(mod_ctx, g_width, g_logicalW);
    svc_config->set_int(mod_ctx, g_height, g_logicalH);
}

void reconcile() {
    apply_ui_size();
    const bool show = get_bool(g_showWindow, true);
    if (!show) {
        destroy_window();
        return;
    }
    if (g_window == 0) {
        create_window();
        return;
    }
    // WindowService can resize a window but not change its flags, so a new border style needs
    // a fresh window. Position and size are only ever written back from the window itself.
    if (get_bool(g_borderless, false) != g_windowBorderless) {
        destroy_window();
        create_window();
    }
}

}  // namespace

bool init() {
    if (!register_var("window_show", CONFIG_VAR_BOOL, true, 0, g_showWindow, true) ||
        !register_var("window_borderless", CONFIG_VAR_BOOL, false, 0, g_borderless, true) ||
        !register_var("window_ui_size", CONFIG_VAR_INT, false, kDefaultUiSize, g_uiSize, true) ||
        !register_var("window_placed", CONFIG_VAR_BOOL, false, 0, g_placed, false) ||
        !register_var("window_x", CONFIG_VAR_INT, false, 0, g_posX, false) ||
        !register_var("window_y", CONFIG_VAR_INT, false, 0, g_posY, false) ||
        !register_var("window_width", CONFIG_VAR_INT, false, 1280, g_width, false) ||
        !register_var("window_height", CONFIG_VAR_INT, false, 720, g_height, false))
    {
        mods::log::error("failed to register the window config vars");
        return false;
    }
    mouse::install();
    g_reconcile = true;
    return true;
}

void update() {
    if (g_closeRequested) {
        // Closing the window turns the second screen off rather than destroying it behind the
        // config's back; the toggle in the Mods panel brings it back.
        g_closeRequested = false;
        svc_config->set_bool(mod_ctx, g_showWindow, false);
    }
    if (g_reconcile) {
        g_reconcile = false;
        reconcile();
    }
    if (g_window == 0) {
        return;
    }
    if (!present::has_target()) {
        // present::update gave up on a lost surface (e.g. the window moved to a monitor on
        // another adapter); a fresh target on the same window usually works.
        present::set_window(g_window);
    }
    if (g_storeCountdown > 0 && --g_storeCountdown == 0) {
        store_geometry();
    }
}

void shutdown() {
    destroy_window();
    mouse::uninstall();
}

ModResult add_panel_controls(UiElementHandle panel) {
    UiControlDesc show = UI_CONTROL_DESC_INIT;
    show.kind = UI_CONTROL_TOGGLE;
    show.label = "Second screen window";
    show.help_rml = "Opens the companion in its own window. Drag it onto your second monitor; "
                    "its position and size are remembered.";
    show.binding = UI_BINDING_CONFIG_VAR;
    show.config_var = g_showWindow;
    ModResult r = svc_ui->pane_add_control(mod_ctx, panel, &show, nullptr);
    if (r != MOD_OK) {
        return r;
    }
    UiControlDesc borderless = UI_CONTROL_DESC_INIT;
    borderless.kind = UI_CONTROL_TOGGLE;
    borderless.label = "Borderless window";
    borderless.help_rml = "No title bar. Size the window to the monitor for a GamePad-style "
                          "full panel.";
    borderless.binding = UI_BINDING_CONFIG_VAR;
    borderless.config_var = g_borderless;
    r = svc_ui->pane_add_control(mod_ctx, panel, &borderless, nullptr);
    if (r != MOD_OK) {
        return r;
    }
    UiControlDesc uiSize = UI_CONTROL_DESC_INIT;
    uiSize.kind = UI_CONTROL_DROPDOWN;
    uiSize.label = "UI size";
    uiSize.help_rml = "Small to Extra large keep the dashboard's buttons and text at a fixed "
                      "size: a bigger window gives the map and pages more room. Fit window "
                      "zooms the whole dashboard to the window instead, as on the handheld.";
    uiSize.binding = UI_BINDING_CONFIG_VAR;
    uiSize.config_var = g_uiSize;
    uiSize.options = kUiSizeNames;
    uiSize.option_count = std::size(kUiSizeNames);
    return svc_ui->pane_add_control(mod_ctx, panel, &uiSize, nullptr);
}

bool display_available() {
    return g_window != 0;
}

size_t drain_touch(TouchEvent* out, size_t max) {
    uint32_t pictureW = 0;
    uint32_t pictureH = 0;
    present::source_size(pictureW, pictureH);
    return mouse::drain(out, max, pictureW, pictureH);
}


}  // namespace dsc::desktop
