#include "screen.hpp"

#include "desktop_window.hpp"
#include "present.hpp"

#if DSC_TOUCHVEIL
#include "touchveil/touchveil_lib.hpp"
#include "touchveil/touchveil_screen.hpp"
#endif

#include "mods/service.hpp"
#include "mods/svc/config.h"
#include "mods/svc/log.hpp"

#include <algorithm>
#include <iterator>

namespace dsc::screen {
namespace {

#if DSC_TOUCHVEIL
const char* const kOutputNames[] = {"Window", "Touchveil", "Auto"};
constexpr Output kDefaultOutput = Output::Auto;
ConfigVarHandle g_output = 0;
// Auto looks for Touchveil this often (frames, ~2 s at 60 fps).
constexpr int kAutoCheckFrames = 120;
int g_autoCountdown = 0;
bool g_autoTouchveil = false;
bool g_choiceChanged = true;
#endif

Output g_current = Output::Window;
bool g_started = false;

#if DSC_TOUCHVEIL
void on_output_changed(
    ModContext*, ConfigVarHandle, const ConfigVarValue*, const ConfigVarValue*, void*) {
    g_choiceChanged = true;
}

Output chosen() {
    int64_t v = static_cast<int64_t>(kDefaultOutput);
    svc_config->get_int(mod_ctx, g_output, &v);
    return static_cast<Output>(std::clamp<int64_t>(v, 0, 2));
}

// Whether Touchveil should be tried right now. It becomes the output once it has shown the
// dashboard; until then (no libtouchveil, no PipeWire yet, not shown yet) the window stays.
bool want_touchveil() {
    switch (chosen()) {
    case Output::Window:
        return false;
    case Output::Touchveil:
        return touchveil::library_available();
    case Output::Auto:
    default:
        if (g_choiceChanged || --g_autoCountdown <= 0) {
            g_autoCountdown = kAutoCheckFrames;
            g_autoTouchveil = touchveil::running() && touchveil::library_available();
        }
        return g_autoTouchveil;
    }
}
#endif

void switch_to(Output next) {
    if (g_started && next == g_current) {
        return;
    }
    const bool firstTime = !g_started;
    g_started = true;
    // The old output lets go of the dashboard first, then the new one takes it.
#if DSC_TOUCHVEIL
    if (next == Output::Window) {
        touchveil::set_active(false);
        desktop::set_active(true);
    } else {
        desktop::set_active(false);
        touchveil::set_active(true);
    }
#else
    desktop::set_active(true);
#endif
    if (!firstTime || next != Output::Window) {
        mods::log::info("second screen output: {}",
            next == Output::Window ? "window" : "Touchveil");
    }
    g_current = next;
}

}  // namespace

bool init() {
    if (!desktop::init()) {
        return false;
    }
#if DSC_TOUCHVEIL
    ConfigVarDesc desc = CONFIG_VAR_DESC_INIT;
    desc.name = "screen_output";
    desc.type = CONFIG_VAR_INT;
    desc.default_int = static_cast<int64_t>(kDefaultOutput);
    if (svc_config->register_var(mod_ctx, &desc, &g_output) != MOD_OK ||
        svc_config->subscribe(mod_ctx, g_output, on_output_changed, nullptr, nullptr) != MOD_OK)
    {
        mods::log::error("failed to register screen_output");
        return false;
    }
    if (!touchveil::init()) {
        return false;
    }
#endif
    return true;
}

void update() {
#if DSC_TOUCHVEIL
    const bool choiceChanged = g_choiceChanged;
    const bool wantTouchveil = want_touchveil();
    g_choiceChanged = false;
    touchveil::set_wanted(wantTouchveil);
    touchveil::update();  // opens the surface (or retries), events, pictures
    // Touchveil takes over once it has shown the dashboard, not as soon as the surface is open:
    // until the user taps Show (or picks it under Touch apps) the window stays, so declining
    // Touchveil's box does not leave the dashboard nowhere. Meanwhile Touchveil's preview
    // already gets the live dashboard.
    const Output next = wantTouchveil && touchveil::surface_open() && touchveil::ever_shown()
        ? Output::Touchveil
        : Output::Window;
    if (choiceChanged && chosen() == Output::Touchveil && !wantTouchveil) {
        mods::log::warn("Touchveil chosen but not usable ({}); using the window",
            touchveil::status());
    }
    switch_to(next);
#else
    switch_to(Output::Window);
#endif
    desktop::update();
    present::update();
}

void push_frame(WGPUTextureView source, uint32_t sourceWidth, uint32_t sourceHeight, float dim) {
    present::push_frame(source, sourceWidth, sourceHeight, dim);  // no-op without a window
#if DSC_TOUCHVEIL
    touchveil::push_frame(source, sourceWidth, sourceHeight, dim);  // no-op unless active
#endif
}

size_t drain_touch(input::TouchEvent* out, size_t max) {
    size_t n = desktop::drain_touch(out, max);
#if DSC_TOUCHVEIL
    n += touchveil::drain_touch(out + n, max - n);
#endif
    return n;
}

Output current() {
    return g_current;
}

bool touchveil_supported() {
#if DSC_TOUCHVEIL
    return true;
#else
    return false;
#endif
}

void shutdown() {
#if DSC_TOUCHVEIL
    touchveil::shutdown();
#endif
    desktop::shutdown();
    g_started = false;
    g_current = Output::Window;
}

ModResult add_panel_controls(UiElementHandle panel) {
    if (const ModResult s = svc_ui->pane_add_section(mod_ctx, panel, "Display"); s != MOD_OK) {
        return s;
    }
#if DSC_TOUCHVEIL
    UiControlDesc output = UI_CONTROL_DESC_INIT;
    output.kind = UI_CONTROL_DROPDOWN;
    output.label = "Show second screen on";
    output.help_rml = "Window: a window for a second monitor. Touchveil: the dashboard as a "
                      "Touchveil touch app on its touchscreen (Linux, needs libtouchveil). Auto: "
                      "Touchveil while it runs, the window otherwise.";
    output.binding = UI_BINDING_CONFIG_VAR;
    output.config_var = g_output;
    output.options = kOutputNames;
    output.option_count = std::size(kOutputNames);
    ModResult r = svc_ui->pane_add_control(mod_ctx, panel, &output, nullptr);
    if (r != MOD_OK) {
        return r;
    }
#endif
    ModResult result = desktop::add_panel_controls(panel);
#if DSC_TOUCHVEIL
    if (result == MOD_OK) {
        result = touchveil::add_panel_controls(panel);
    }
#endif
    return result;
}

}  // namespace dsc::screen
