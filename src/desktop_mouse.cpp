// Mouse input for the desktop second screen.
//
// WindowService only reports window events (close, resize, move, focus), not pointer input, so
// the mouse comes from SDL itself: SDL_AddEventWatch, resolved from the symbol manifest the same
// way the original Android mod resolved SDL_GetAndroidJNIEnv. The event layouts below mirror SDL3's public
// headers (SDL_events.h); they are part of SDL's stable ABI.
//
// TODO: replace with pointer events on WindowService once the SDK has them.
#include "desktop_window.hpp"

#include "canvas_layout.hpp"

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
constexpr uint32_t kEventFingerDown = 0x700;
constexpr uint32_t kEventFingerUp = 0x701;
constexpr uint32_t kEventFingerMotion = 0x702;
constexpr uint32_t kEventFingerCanceled = 0x703;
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

// SDL_TouchFingerEvent: x and y are 0..1 across the window. It has no SdlCommon: the window id
// comes after the floats.
struct SdlFinger {
    uint32_t type;
    uint32_t reserved;
    uint64_t timestamp;
    uint64_t touchId;
    uint64_t fingerId;
    float x;
    float y;
    float dx;
    float dy;
    float pressure;
    uint32_t windowID;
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

// For make_unfocusable: SDL_GetWindows hands back an SDL-allocated array, freed with SDL_free.
using GetWindowsFn = void** (*)(int* count);
using SetWindowFocusableFn = bool (*)(void* window, bool focusable);
using FreeFn = void (*)(void* mem);

// Shared between the event watch (whichever thread pumps SDL events) and the game thread.
std::mutex s_mutex;
std::string s_targetTitle;
uint32_t s_targetId = 0;  // cached SDL window id once the title matched
float s_width = 0.0f;
float s_height = 0.0f;
bool s_dragging = false;
// Two-finger pinch: touch screens also send the first finger as a mouse (SDL's touch-to-mouse),
// so a pinch cancels that press and ignores the mouse until every finger is up.
struct Finger {
    uint64_t id;
    float x;  // window points
    float y;
};
Finger s_fingers[2];
size_t s_fingerCount = 0;
bool s_pinching = false;
float s_pinchDist = 0.0f;
// Raw events: the mouse position in window points and the window's size at that moment. They
// are turned into picture coordinates in drain(), on the game thread, where the size of the
// picture on screen is known.
struct RawEvent {
    int action;  // TouchEvent codes, plus kWheel
    float x;
    float y;
    float windowW;
    float windowH;
    float notches;  // kWheel only
};
constexpr size_t kQueueSize = 64;
RawEvent s_queue[kQueueSize];
size_t s_queued = 0;

// Game thread only (drain): whether the current press started on the picture. A press on the
// letterbox bars is dropped together with the drag and release that follow it.
bool s_gestureOnPicture = false;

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
void push(int action, float x, float y, float notches = 0.0f) {
    if (s_width <= 0.0f || s_height <= 0.0f) {
        return;
    }
    if (action == 1 && s_queued > 0 && s_queue[s_queued - 1].action == 1) {
        s_queued--;  // coalesce motion: only the latest position matters
    }
    if (action == kWheel && s_queued > 0 && s_queue[s_queued - 1].action == kWheel) {
        notches += s_queue[--s_queued].notches;  // coalesce: a fast spin is one larger step
    }
    if (action == kPinch && s_queued > 0 && s_queue[s_queued - 1].action == kPinch) {
        notches *= s_queue[--s_queued].notches;  // factors multiply
    }
    if (s_queued == kQueueSize) {
        return;
    }
    s_queue[s_queued++] = RawEvent{action, x, y, s_width, s_height, notches};
}

float finger_distance() {
    const float dx = s_fingers[0].x - s_fingers[1].x;
    const float dy = s_fingers[0].y - s_fingers[1].y;
    return std::sqrt(dx * dx + dy * dy);
}

void on_finger(void* raw) {
    SdlFinger e;
    std::memcpy(&e, raw, sizeof(e));
    std::lock_guard lock(s_mutex);
    if (!is_target(e.windowID)) {
        return;
    }
    const float x = e.x * s_width;
    const float y = e.y * s_height;
    size_t at = s_fingerCount;
    for (size_t i = 0; i < s_fingerCount; ++i) {
        if (s_fingers[i].id == e.fingerId) {
            at = i;
        }
    }
    switch (e.type) {
    case kEventFingerDown:
        if (at == s_fingerCount && s_fingerCount < 2) {
            s_fingers[s_fingerCount++] = Finger{e.fingerId, x, y};
            if (s_fingerCount == 2) {
                s_pinching = true;
                s_pinchDist = finger_distance();
                if (s_dragging) {
                    s_dragging = false;
                    push(3, 0.0f, 0.0f);  // drop the one-finger press: no tap, no pan
                }
            }
        }
        break;
    case kEventFingerMotion:
        if (at < s_fingerCount) {
            s_fingers[at].x = x;
            s_fingers[at].y = y;
            if (s_pinching && s_fingerCount == 2) {
                const float d = finger_distance();
                if (s_pinchDist > 1.0f && d > 1.0f) {
                    push(kPinch, (s_fingers[0].x + s_fingers[1].x) * 0.5f,
                        (s_fingers[0].y + s_fingers[1].y) * 0.5f, d / s_pinchDist);
                    s_pinchDist = d;
                }
            }
        }
        break;
    default:  // up, canceled
        if (at < s_fingerCount) {
            s_fingers[at] = s_fingers[--s_fingerCount];
        }
        if (s_fingerCount == 0) {
            s_pinching = false;
        }
        break;
    }
}

bool on_event(void*, void* raw) {
    SdlCommon common;
    std::memcpy(&common, raw, sizeof(common));
    if (common.type >= kEventFingerDown && common.type <= kEventFingerCanceled) {
        on_finger(raw);
        return true;
    }
    if (common.type < kEventMouseMotion || common.type > kEventMouseWheel) {
        return true;
    }
    std::lock_guard lock(s_mutex);
    if (!is_target(common.windowID)) {
        return true;
    }
    if (s_pinching && common.type != kEventMouseWheel) {
        return true;  // the fingers own the gesture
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
        const float notches = e.direction == kWheelFlipped ? -e.y : e.y;
        // Where the pointer is decides what the wheel does (companion::wheelEvent).
        push(kWheel, e.mouse_x, e.mouse_y, notches);
        break;
    }
    default:
        break;
    }
    return true;  // event watches cannot drop events; the return value is ignored
}

}  // namespace

bool make_unfocusable(const char* title) {
    GetWindowsFn getWindows = nullptr;
    SetWindowFocusableFn setFocusable = nullptr;
    FreeFn sdlFree = nullptr;
    GetWindowTitleFn getTitle = nullptr;
    if (title == nullptr || !resolve("SDL_GetWindows", getWindows) ||
        !resolve("SDL_SetWindowFocusable", setFocusable) || !resolve("SDL_free", sdlFree) ||
        !resolve("SDL_GetWindowTitle", getTitle))
    {
        return false;
    }
    int count = 0;
    void** windows = getWindows(&count);
    bool done = false;
    for (int i = 0; windows != nullptr && i < count; ++i) {
        const char* t = getTitle(windows[i]);
        if (t != nullptr && std::strcmp(t, title) == 0) {
            done = setFocusable(windows[i], false);
        }
    }
    sdlFree(windows);
    return done;
}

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
    s_fingerCount = 0;
    s_pinching = false;
}

void set_target(const char* title, uint32_t width, uint32_t height) {
    std::lock_guard lock(s_mutex);
    const std::string next = title != nullptr ? title : "";
    if (next != s_targetTitle) {
        s_targetTitle = next;
        s_targetId = 0;  // a recreated window gets a new SDL id
        s_dragging = false;
        s_fingerCount = 0;
        s_pinching = false;
    }
    s_width = static_cast<float>(width);
    s_height = static_cast<float>(height);
}

size_t drain(TouchEvent* out, size_t max, uint32_t pictureW, uint32_t pictureH) {
    RawEvent raw[kQueueSize];
    size_t taken = 0;
    {
        std::lock_guard lock(s_mutex);
        taken = s_queued < max ? s_queued : max;
        std::memcpy(raw, s_queue, taken * sizeof(RawEvent));
        std::memmove(s_queue, s_queue + taken, (s_queued - taken) * sizeof(RawEvent));
        s_queued -= taken;
    }

    // The picture is letterboxed into the window (present.cpp); undo exactly that fit. Before
    // the first frame there is no picture yet, so assume it fills the window.
    const float srcW = pictureW != 0 ? static_cast<float>(pictureW) : 1.0f;
    const float srcH = pictureH != 0 ? static_cast<float>(pictureH) : 1.0f;
    size_t n = 0;
    for (size_t i = 0; i < taken; ++i) {
        const RawEvent& e = raw[i];
        const float pw = pictureW != 0 ? srcW : e.windowW;
        const float ph = pictureH != 0 ? srcH : e.windowH;
        float u = 0.0f;
        float v = 0.0f;
        const bool onPicture =
            layout::target_to_source(e.x, e.y, pw, ph, e.windowW, e.windowH, u, v);
        if (e.action == kPinch) {
            out[n++] = TouchEvent{kPinch, u, v, e.notches};  // a factor, about the fingers' middle
            continue;
        }
        if (e.action == 3) {
            s_gestureOnPicture = false;
            out[n++] = TouchEvent{3, 0.0f, 0.0f, 0.0f};
            continue;
        }
        if (e.action == kWheel) {
            if (onPicture) {  // on the bars it is not over anything
                out[n++] = TouchEvent{kWheel, u, v, e.notches};
            }
            continue;
        }
        if (e.action == 0) {
            s_gestureOnPicture = onPicture;
        }
        if (!s_gestureOnPicture) {
            continue;  // pressed on a bar: not a touch on the dashboard
        }
        if (e.action == 2) {
            s_gestureOnPicture = false;
        }
        // Moves and the release outside the picture are clamped to its edge, so a drag ends.
        out[n++] = TouchEvent{e.action, u, v, 0.0f};
    }
    return n;
}

}  // namespace dsc::desktop::mouse
