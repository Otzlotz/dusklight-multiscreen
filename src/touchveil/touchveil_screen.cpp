#include "touchveil_screen.hpp"

#include "frame_readback.hpp"
#include "touchveil_lib.hpp"

#include "../canvas_layout.hpp"
#include "../desktop_window.hpp"

#include "dusk/multiscreen_display.h"

#include "mods/service.hpp"
#include "mods/svc/config.h"
#include "mods/svc/log.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <vector>

namespace dsc::touchveil {
namespace {

using Clock = std::chrono::steady_clock;

// The name Touchveil lists the dashboard under (and matches "Always show" against).
constexpr const char* kTitle = "Dusklight";

// Picture sizes. Touchveil fits the picture into its touchscreen keeping the shape, so the
// shape should be the touchscreen's: that is what this picks. (Touchveil's hello reports the
// size of the picture as fitted, not the screen's, so the mod cannot find it out by itself.)
struct Size {
    const char* name;
    uint32_t width;
    uint32_t height;
};
const Size kSizes[] = {
    {"1280 x 720 (16:9)", 1280, 720},
    {"1920 x 1080 (16:9)", 1920, 1080},
    {"1280 x 800 (16:10)", 1280, 800},
    {"1920 x 1200 (16:10)", 1920, 1200},
    {"2560 x 720 (32:9, Xeneon Edge)", 2560, 720},
    {"1920 x 720 (8:3)", 1920, 720},
    {"1024 x 600", 1024, 600},
    {"Custom (touchveil_width / _height)", 0, 0},
};
constexpr int64_t kDefaultSize = 0;
constexpr int64_t kCustomSize = static_cast<int64_t>(std::size(kSizes)) - 1;
constexpr uint32_t kMinDim = 160;
constexpr uint32_t kMaxDim = 4096;

const char* const kRateNames[] = {"30 per second", "60 per second", "15 per second"};
constexpr int kRates[] = {30, 60, 15};

// A failed open (no PipeWire yet, say) is tried again after this long.
constexpr auto kRetryDelay = std::chrono::seconds(5);
// Without a picture from the dashboard (before the game draws one) Touchveil gets a plain one,
// so its list and its "show?" box have something to show.
constexpr auto kPlaceholderDelay = std::chrono::milliseconds(300);
constexpr auto kPlaceholderRepeat = std::chrono::seconds(1);

ConfigVarHandle g_size = 0;
ConfigVarHandle g_customW = 0;
ConfigVarHandle g_customH = 0;
ConfigVarHandle g_ask = 0;
ConfigVarHandle g_rate = 0;

bool g_wanted = false;
bool g_active = false;
bool g_reopen = false;  // a config change needs a new surface
const Lib* g_lib = nullptr;
tv_surface* g_surface = nullptr;
uint32_t g_width = 0;  // the open surface's size
uint32_t g_height = 0;
bool g_shown = false;
bool g_everShown = false;  // Touchveil has shown this surface at least once
Clock::time_point g_retryAt{};
Clock::time_point g_openedAt{};
Clock::time_point g_nextPush{};
Clock::time_point g_lastPlaceholder{};
bool g_gotPicture = false;  // the dashboard's own picture reached Touchveil
std::string g_status = "off";
float g_unitPx = -1.0f;
uint32_t g_helloW = 0;
uint32_t g_helloH = 0;

// Touches.
input::FingerGestures g_gestures;
std::vector<input::TouchEvent> g_touches;
std::vector<uint64_t> g_offPicture;  // fingers that came down on the black bars
uint32_t g_sourceW = 0;  // the dashboard picture last pushed (letterboxed into the surface)
uint32_t g_sourceH = 0;

std::vector<uint8_t> g_pixels;

bool get_bool(ConfigVarHandle var, bool fallback) {
    bool v = fallback;
    return svc_config->get_bool(mod_ctx, var, &v) == MOD_OK ? v : fallback;
}

int64_t get_int(ConfigVarHandle var, int64_t fallback) {
    int64_t v = fallback;
    return svc_config->get_int(mod_ctx, var, &v) == MOD_OK ? v : fallback;
}

void on_reopen_var(
    ModContext*, ConfigVarHandle, const ConfigVarValue*, const ConfigVarValue*, void*) {
    g_reopen = true;
}

bool register_var(const char* name, ConfigVarType type, bool defBool, int64_t defInt,
    ConfigVarHandle& out, bool reopen) {
    ConfigVarDesc desc = CONFIG_VAR_DESC_INIT;
    desc.name = name;
    desc.type = type;
    desc.default_bool = defBool;
    desc.default_int = defInt;
    if (svc_config->register_var(mod_ctx, &desc, &out) != MOD_OK) {
        return false;
    }
    return !reopen ||
           svc_config->subscribe(mod_ctx, out, on_reopen_var, nullptr, nullptr) == MOD_OK;
}

void wanted_size(uint32_t& width, uint32_t& height) {
    const int64_t index = std::clamp<int64_t>(get_int(g_size, kDefaultSize), 0, kCustomSize);
    if (index == kCustomSize) {
        width = static_cast<uint32_t>(std::clamp<int64_t>(get_int(g_customW, 1280), kMinDim, kMaxDim));
        height = static_cast<uint32_t>(std::clamp<int64_t>(get_int(g_customH, 720), kMinDim, kMaxDim));
        return;
    }
    width = kSizes[index].width;
    height = kSizes[index].height;
}

int frame_rate() {
    const int64_t index = std::clamp<int64_t>(
        get_int(g_rate, 0), 0, static_cast<int64_t>(std::size(kRates)) - 1);
    return kRates[index];
}

void set_shown(bool shown) {
    if (shown == g_shown) {
        return;
    }
    g_shown = shown;
    if (!shown) {
        g_gestures.cancel_all(g_touches);
        g_offPicture.clear();
    }
    // Shown: the HUD moves to the dashboard. Hidden (Touchveil's panel, another app): it comes
    // back to the main window, as Touchveil asks of apps that are left ("pause on hidden").
    if (g_active) {
        dusk::dualscreen::setDisplayAvailable(shown);
    }
    mods::log::info("touchveil: dashboard {}", shown ? "shown" : "hidden");
}

void close_surface() {
    if (g_surface != nullptr) {
        g_lib->close(g_surface);
        g_surface = nullptr;
        set_shown(false);
        if (g_active) {
            dusk::dualscreen::setSurfaceSize(0, 0);
        }
        mods::log::info("touchveil: surface closed");
    }
    g_width = g_height = 0;
    g_unitPx = -1.0f;
    g_gotPicture = false;
    g_helloW = g_helloH = 0;
    // set_shown(false) above queued a cancel for a finger still down; it stays in g_touches so
    // that the companion hears it and does not keep a press that never ends.
    g_gestures.cancel_all(g_touches);
    g_offPicture.clear();
}

void open_surface() {
    if (g_lib == nullptr) {
        g_lib = load();
        if (g_lib == nullptr) {
            g_status = why();
            return;  // load() remembers the failure; no point retrying every frame
        }
    }
    uint32_t width = 0;
    uint32_t height = 0;
    wanted_size(width, height);
    const uint32_t flags = get_bool(g_ask, true) ? TV_ASK : 0u;
    g_surface = g_lib->open(kTitle, width, height, flags);
    if (g_surface == nullptr) {
        const char* err = g_lib->last_error();
        g_status = std::string("could not open a Touchveil surface: ") +
                   (err != nullptr ? err : "unknown error");
        mods::log::warn("touchveil: {} (trying again in a few seconds)", g_status);
        g_retryAt = Clock::now() + kRetryDelay;
        return;
    }
    g_width = width;
    g_height = height;
    g_openedAt = Clock::now();
    g_nextPush = g_openedAt;
    g_lastPlaceholder = {};
    g_gotPicture = false;
    g_status = "open, waiting for Touchveil to show it";
    g_gestures.set_aspect(static_cast<float>(width) / static_cast<float>(height));
    if (g_active) {
        // The dashboard lays itself out for this picture from now on; it shows once Touchveil
        // shows the picture.
        dusk::dualscreen::setSurfaceSize(width, height);
    }
    mods::log::info("touchveil: surface open, {}x{}{}", width, height,
        flags & TV_ASK ? ", asking to be shown" : "");
}

// A plain picture for Touchveil's list before the game has drawn one: the dashboard's dark
// background, with a lighter bar so that it does not look like a dead stream.
void submit_placeholder() {
    const size_t stride = static_cast<size_t>(g_width) * 4;
    g_pixels.assign(stride * g_height, 0);
    for (uint32_t y = 0; y < g_height; ++y) {
        const bool bar = y > g_height * 46 / 100 && y < g_height * 54 / 100;
        for (uint32_t x = 0; x < g_width; ++x) {
            uint8_t* p = &g_pixels[y * stride + x * 4];
            const bool inBar = bar && x > g_width / 4 && x < g_width * 3 / 4;
            p[0] = inBar ? 0x5a : 0x14;
            p[1] = inBar ? 0x6e : 0x18;
            p[2] = inBar ? 0x50 : 0x1c;
            p[3] = 0xff;
        }
    }
    g_lib->submit_rgba(g_surface, g_pixels.data(), static_cast<uint32_t>(stride));
}

void on_finger(const tv_event& ev) {
    // Touchveil's coordinates are on the surface's picture; the dashboard sits in it
    // letterboxed (frame_readback.cpp), so undo that fit, like desktop_mouse.cpp does.
    const float pw = g_sourceW != 0 ? static_cast<float>(g_sourceW) : static_cast<float>(g_width);
    const float ph = g_sourceH != 0 ? static_cast<float>(g_sourceH) : static_cast<float>(g_height);
    float u = 0.0f;
    float v = 0.0f;
    const bool onPicture = layout::target_to_source(ev.x * static_cast<float>(g_width),
        ev.y * static_cast<float>(g_height), pw, ph, static_cast<float>(g_width),
        static_cast<float>(g_height), u, v);
    const auto off = std::find(g_offPicture.begin(), g_offPicture.end(), ev.id);
    switch (ev.kind) {
    case TV_EVENT_DOWN:
        if (!onPicture) {
            g_offPicture.push_back(ev.id);  // on a black bar: not a touch on the dashboard
            return;
        }
        g_gestures.down(ev.id, u, v, g_touches);
        break;
    case TV_EVENT_MOVE:
        if (off == g_offPicture.end()) {
            g_gestures.move(ev.id, u, v, g_touches);
        }
        break;
    case TV_EVENT_UP:
        if (off != g_offPicture.end()) {
            g_offPicture.erase(off);
        } else {
            g_gestures.up(ev.id, -1.0f, -1.0f, g_touches);
        }
        break;
    case TV_EVENT_CANCEL:
        if (off != g_offPicture.end()) {
            g_offPicture.erase(off);
        } else {
            g_gestures.cancel(ev.id, g_touches);
        }
        break;
    default:
        break;
    }
}

void poll_events() {
    tv_event ev{};
    for (int i = 0; i < 512 && g_surface != nullptr; ++i) {
        const int got = g_lib->poll_event(g_surface, &ev);
        if (got < 0) {
            const char* err = g_lib->last_error();
            mods::log::warn("touchveil: event error: {}", err != nullptr ? err : "?");
            return;
        }
        if (got == 0) {
            return;
        }
        switch (ev.kind) {
        case TV_EVENT_HELLO:
            if (ev.width != g_helloW || ev.height != g_helloH) {
                g_helloW = ev.width;
                g_helloH = ev.height;
                mods::log::info("touchveil: shown at {}x{} on the touchscreen", ev.width, ev.height);
                const float want = static_cast<float>(g_width) / static_cast<float>(g_height);
                const float got = ev.height != 0 ? static_cast<float>(ev.width) / ev.height : want;
                if (std::fabs(got - want) > 0.05f * want) {
                    mods::log::warn("touchveil: Touchveil shows the picture at another shape "
                                    "({}x{}); pick a Touchveil picture size of that shape",
                        ev.width, ev.height);
                }
            }
            break;
        case TV_EVENT_SHOWN:
            g_status = "shown";
            g_everShown = true;
            set_shown(true);
            break;
        case TV_EVENT_HIDDEN:
            g_status = "open, hidden";
            set_shown(false);
            break;
        case TV_EVENT_DOWN:
        case TV_EVENT_MOVE:
        case TV_EVENT_UP:
        case TV_EVENT_CANCEL:
            if (g_shown) {
                on_finger(ev);
            }
            break;
        default:
            break;  // no buttons of our own (yet)
        }
    }
}

void apply_unit_pixels() {
    if (!g_active || g_surface == nullptr) {
        return;
    }
    const float unitPx = desktop::layout_unit_pixels(g_height);
    if (unitPx != g_unitPx) {
        g_unitPx = unitPx;
        dusk::dualscreen::setLayoutUnitPixels(unitPx);
    }
}

}  // namespace

bool init() {
    if (!register_var("touchveil_size", CONFIG_VAR_INT, false, kDefaultSize, g_size, true) ||
        !register_var("touchveil_width", CONFIG_VAR_INT, false, 1280, g_customW, true) ||
        !register_var("touchveil_height", CONFIG_VAR_INT, false, 720, g_customH, true) ||
        !register_var("touchveil_ask", CONFIG_VAR_BOOL, true, 0, g_ask, true) ||
        !register_var("touchveil_rate", CONFIG_VAR_INT, false, 0, g_rate, false))
    {
        mods::log::error("touchveil: failed to register the config vars");
        return false;
    }
    if (!readback::init()) {
        mods::log::warn("touchveil: no GPU readback; Touchveil will get no pictures");
    }
    return true;
}

void set_wanted(bool wanted) {
    if (wanted == g_wanted) {
        return;
    }
    g_wanted = wanted;
    if (!wanted) {
        close_surface();
        // Kept across a reopen for a new picture size, so the window does not come back for it.
        g_everShown = false;
        g_status = "off";
        return;
    }
    g_retryAt = {};
}

void set_active(bool active) {
    if (active == g_active) {
        return;
    }
    if (!active) {
        g_gestures.cancel_all(g_touches);
        g_offPicture.clear();
        if (g_shown) {
            dusk::dualscreen::setDisplayAvailable(false);
        }
        dusk::dualscreen::setSurfaceSize(0, 0);
        g_active = false;
        return;
    }
    g_active = true;
    g_unitPx = -1.0f;
    if (g_surface != nullptr) {
        dusk::dualscreen::setSurfaceSize(g_width, g_height);
        apply_unit_pixels();
        if (g_shown) {
            dusk::dualscreen::setDisplayAvailable(true);
        }
    }
}

bool active() {
    return g_active;
}

void update() {
    if (!g_wanted) {
        return;
    }
    if (g_reopen) {
        g_reopen = false;
        if (g_surface != nullptr) {
            close_surface();
            g_retryAt = {};
        }
    }
    if (g_surface == nullptr) {
        if (g_lib == nullptr && !why().empty()) {
            return;  // libtouchveil is not there; screen.cpp falls back to the window
        }
        if (Clock::now() >= g_retryAt) {
            open_surface();
        }
        if (g_surface == nullptr) {
            return;
        }
    }
    apply_unit_pixels();
    poll_events();
    if (g_surface == nullptr) {
        return;
    }

    uint32_t w = 0;
    uint32_t h = 0;
    if (readback::take(g_pixels, w, h)) {
        if (w == g_width && h == g_height) {
            if (g_lib->submit_rgba(g_surface, g_pixels.data(), w * 4) == 0) {
                if (!g_gotPicture) {
                    g_gotPicture = true;
                    mods::log::info("touchveil: first dashboard picture sent");
                }
            }
        }
    } else if (!g_gotPicture) {
        const auto now = Clock::now();
        if (now - g_openedAt >= kPlaceholderDelay && now - g_lastPlaceholder >= kPlaceholderRepeat) {
            g_lastPlaceholder = now;
            submit_placeholder();
        }
    }
}

void push_frame(WGPUTextureView source, uint32_t sourceWidth, uint32_t sourceHeight, float dim) {
    if (g_surface == nullptr || source == nullptr || sourceWidth == 0 ||
        sourceHeight == 0)
    {
        return;
    }
    // Touchveil wants a steady picture, not every game frame: read back at the chosen rate.
    const auto now = Clock::now();
    if (now < g_nextPush) {
        return;
    }
    const auto period = std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<double>(1.0 / frame_rate()));
    g_nextPush = std::max(g_nextPush + period, now - period);
    if (readback::push(source, sourceWidth, sourceHeight, g_width, g_height, dim)) {
        g_sourceW = sourceWidth;
        g_sourceH = sourceHeight;
    }
}

size_t drain_touch(input::TouchEvent* out, size_t max) {
    const size_t n = std::min(max, g_touches.size());
    std::copy_n(g_touches.begin(), n, out);
    g_touches.erase(g_touches.begin(), g_touches.begin() + static_cast<std::ptrdiff_t>(n));
    return n;
}

bool library_available() {
    if (g_lib == nullptr) {
        g_lib = load();
        if (g_lib == nullptr) {
            g_status = why();
        }
    }
    return g_lib != nullptr;
}

bool surface_open() {
    return g_surface != nullptr;
}

bool shown() {
    return g_shown;
}

bool ever_shown() {
    return g_everShown;
}

std::string status() {
    return g_status;
}

void shutdown() {
    set_active(false);
    set_wanted(false);
    readback::shutdown();
    if (g_lib != nullptr) {
        g_lib = nullptr;
    }
    unload();
}

ModResult add_panel_controls(UiElementHandle panel) {
    UiControlDesc size = UI_CONTROL_DESC_INIT;
    size.kind = UI_CONTROL_DROPDOWN;
    size.label = "Touchveil picture size";
    size.help_rml = "With Touchveil as the second screen: the size of the dashboard's picture. "
                    "Pick the shape of your touchscreen; Touchveil fits the picture into it.";
    size.binding = UI_BINDING_CONFIG_VAR;
    size.config_var = g_size;
    static const char* sizeNames[std::size(kSizes)];
    for (size_t i = 0; i < std::size(kSizes); ++i) {
        sizeNames[i] = kSizes[i].name;
    }
    size.options = sizeNames;
    size.option_count = std::size(kSizes);
    ModResult r = svc_ui->pane_add_control(mod_ctx, panel, &size, nullptr);
    if (r != MOD_OK) {
        return r;
    }
    UiControlDesc ask = UI_CONTROL_DESC_INIT;
    ask.kind = UI_CONTROL_TOGGLE;
    ask.label = "Ask Touchveil to show it";
    ask.help_rml = "When the game starts, Touchveil asks whether to show the dashboard. Off: "
                   "it only appears under Touch apps (or right away with Always show).";
    ask.binding = UI_BINDING_CONFIG_VAR;
    ask.config_var = g_ask;
    r = svc_ui->pane_add_control(mod_ctx, panel, &ask, nullptr);
    if (r != MOD_OK) {
        return r;
    }
    UiControlDesc rate = UI_CONTROL_DESC_INIT;
    rate.kind = UI_CONTROL_DROPDOWN;
    rate.label = "Touchveil frame rate";
    rate.help_rml = "How often the dashboard's picture goes to Touchveil. Each picture is read "
                    "back from the GPU, so a lower rate costs less.";
    rate.binding = UI_BINDING_CONFIG_VAR;
    rate.config_var = g_rate;
    rate.options = kRateNames;
    rate.option_count = std::size(kRateNames);
    return svc_ui->pane_add_control(mod_ctx, panel, &rate, nullptr);
}

}  // namespace dsc::touchveil
