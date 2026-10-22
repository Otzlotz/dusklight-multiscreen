// Mouse input for the desktop second screen.
//
// WindowService only reports window events (close, resize, move, focus), not pointer input, so
// the mouse comes from SDL itself: SDL_AddEventWatch, resolved from the symbol manifest the same
// way jni_bridge resolves SDL_GetAndroidJNIEnv. The event layouts below mirror SDL3's public
// headers (SDL_events.h); they are part of SDL's stable ABI.
//
// TODO: replace with pointer events on WindowService once the SDK has them.
#include "desktop_window.hpp"

#include "mods/service.hpp"
#include "mods/svc/hook.h"
#include "mods/svc/log.hpp"

#include <cmath>
#include <cstring>
#include <mutex>
#include <string>

namespace dsc::desktop::mouse {
namespace {

constexpr uint32_t kEventMouseMotion = 0x400;
constexpr uint32_t kEventMouseButtonDown = 0x401;
constexpr uint32_t kEventMouseButtonUp = 0x402;
constexpr uint32_t kEventMouseWheel = 0x403;
constexpr uint8_t kButtonLeft = 1;
constexpr uint32_t kButtonLeftMask = 1u << (kButtonLeft - 1);
constexpr uint32_t kWheelFlipped = 1;

struct SdlCommon {
    uint32_t type;
    uint32_t reserved;
    uint64_t timestamp;
    uint32_t windowID;
    uint32_t which;
};

struct SdlMotion {
    SdlCommon common;
    uint32_t state;
    float x;
    float y;
    float xrel;
    float yrel;
};

struct SdlButton {
    SdlCommon common;
    uint8_t button;
    bool down;
    uint8_t clicks;
    uint8_t padding;
    float x;
    float y;
};

struct SdlWheel {
    SdlCommon common;
    float x;
    float y;
    uint32_t direction;
    float mouse_x;
    float mouse_y;
};

using EventFilter = bool (*)(void* userdata, void* event);
using AddEventWatchFn = bool (*)(EventFilter filter, void* userdata);
using RemoveEventWatchFn = void (*)(EventFilter filter, void* userdata);
using GetWindowFromIdFn = void* (*)(uint32_t id);
using GetWindowTitleFn = const char* (*)(void* window);

AddEventWatchFn s_add = nullptr;
RemoveEventWatchFn s_remove = nullptr;
GetWindowFromIdFn s_fromId = nullptr;
GetWindowTitleFn s_title = nullptr;
bool s_installed = false;

// Shared between the event watch (whichever thread pumps SDL events) and the game thread.
std::mutex s_mutex;
std::string s_targetTitle;
uint32_t s_targetId = 0;  // cached SDL window id once the title matched
float s_width = 0.0f;
float s_height = 0.0f;
bool s_dragging = false;
constexpr size_t kQueueSize = 64;
TouchEvent s_queue[kQueueSize];
size_t s_queued = 0;
float s_zoom = 1.0f;

template <typename Fn>
bool resolve(const char* name, Fn& out) {
    void* addr = nullptr;
    if (svc_hook->resolve(mod_ctx, name, &addr, nullptr) != MOD_OK || addr == nullptr) {
        return false;
    }
    out = reinterpret_cast<Fn>(addr);
    return true;
}

// Caller holds s_mutex.
bool is_target(uint32_t windowId) {
    if (windowId == 0 || s_targetTitle.empty()) {
        return false;
    }
    if (s_targetId != 0) {
        return windowId == s_targetId;
    }
    void* window = s_fromId(windowId);
    const char* title = window != nullptr ? s_title(window) : nullptr;
    if (title != nullptr && s_targetTitle == title) {
        s_targetId = windowId;
        return true;
    }
    return false;
}

// Caller holds s_mutex.
void push(int action, float x, float y) {
    if (s_width <= 0.0f || s_height <= 0.0f) {
        return;
    }
    if (action == 1 && s_queued > 0 && s_queue[s_queued - 1].action == 1) {
        s_queued--;  // coalesce motion: only the latest position matters
    }
    if (s_queued == kQueueSize) {
        return;
    }
    s_queue[s_queued++] = TouchEvent{action, x / s_width, y / s_height};
}

bool on_event(void*, void* raw) {
    SdlCommon common;
    std::memcpy(&common, raw, sizeof(common));
    if (common.type < kEventMouseMotion || common.type > kEventMouseWheel) {
        return true;
    }
    std::lock_guard lock(s_mutex);
    if (!is_target(common.windowID)) {
        return true;
    }
    switch (common.type) {
    case kEventMouseMotion: {
        SdlMotion e;
        std::memcpy(&e, raw, sizeof(e));
        if (s_dragging && (e.state & kButtonLeftMask) != 0) {
            push(1, e.x, e.y);
        }
        break;
    }
    case kEventMouseButtonDown:
    case kEventMouseButtonUp: {
        SdlButton e;
        std::memcpy(&e, raw, sizeof(e));
        if (e.button != kButtonLeft) {
            break;
        }
        if (e.down) {
            s_dragging = true;
            push(0, e.x, e.y);
        } else if (s_dragging) {
            s_dragging = false;
            push(2, e.x, e.y);
        }
        break;
    }
    case kEventMouseWheel: {
        SdlWheel e;
        std::memcpy(&e, raw, sizeof(e));
        const float steps = e.direction == kWheelFlipped ? -e.y : e.y;
        // One wheel notch is roughly a 10% zoom, like a short pinch.
        s_zoom *= std::pow(1.1f, steps);
        break;
    }
    default:
        break;
    }
    return true;  // event watches cannot drop events; the return value is ignored
}

}  // namespace

bool install() {
    if (s_installed) {
        return true;
    }
    if (!resolve("SDL_AddEventWatch", s_add) || !resolve("SDL_RemoveEventWatch", s_remove) ||
        !resolve("SDL_GetWindowFromID", s_fromId) || !resolve("SDL_GetWindowTitle", s_title))
    {
        mods::log::warn("SDL not in the symbol manifest; the second screen will not take clicks");
        return false;
    }
    if (!s_add(reinterpret_cast<EventFilter>(on_event), nullptr)) {
        mods::log::warn("SDL_AddEventWatch failed; the second screen will not take clicks");
        return false;
    }
    s_installed = true;
    return true;
}

void uninstall() {
    if (s_installed) {
        s_remove(reinterpret_cast<EventFilter>(on_event), nullptr);
        s_installed = false;
    }
    std::lock_guard lock(s_mutex);
    s_targetTitle.clear();
    s_targetId = 0;
    s_queued = 0;
    s_dragging = false;
}

void set_target(const char* title, uint32_t width, uint32_t height) {
    std::lock_guard lock(s_mutex);
    const std::string next = title != nullptr ? title : "";
    if (next != s_targetTitle) {
        s_targetTitle = next;
        s_targetId = 0;  // a recreated window gets a new SDL id
        s_dragging = false;
    }
    s_width = static_cast<float>(width);
    s_height = static_cast<float>(height);
}

size_t drain(TouchEvent* out, size_t max) {
    std::lock_guard lock(s_mutex);
    const size_t n = s_queued < max ? s_queued : max;
    std::memcpy(out, s_queue, n * sizeof(TouchEvent));
    std::memmove(s_queue, s_queue + n, (s_queued - n) * sizeof(TouchEvent));
    s_queued -= n;
    return n;
}

float take_zoom() {
    std::lock_guard lock(s_mutex);
    const float zoom = s_zoom;
    s_zoom = 1.0f;
    return zoom;
}

}  // namespace dsc::desktop::mouse
