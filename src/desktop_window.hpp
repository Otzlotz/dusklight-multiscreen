#pragma once

#include "mods/svc/ui.h"

#include <cstddef>
#include <cstdint>

// Desktop counterpart of jni_bridge: the second screen is a WindowService window the user drags
// onto another monitor, and the mouse stands in for touch. Not built on Android.
namespace dsc::desktop {

struct TouchEvent {
    int action;  // 0 down, 1 move, 2 up (same codes as the Android bridge)
    float u;     // 0..1 across the picture as drawn (not the window: it can be letterboxed)
    float v;
};

// Game thread, from mod_initialize: registers the window config vars and opens the window if
// enabled. Returns false only on hard failure.
bool init();
// Game thread, once per frame: applies config changes, persists the window geometry after a
// drag, keeps the present target alive.
void update();
void shutdown();

// Desktop rows for the Mods panel (called from config.cpp's panel builder).
ModResult add_panel_controls(UiElementHandle panel);

// True while the window is open; drives dusk::dualscreen::setDisplayAvailable.
bool display_available();

size_t drain_touch(TouchEvent* out, size_t max);
// Multiplicative zoom factor accumulated from the mouse wheel since the last call (1.0 = none).
float take_pinch();

// desktop_mouse.cpp: SDL event watch, resolved by name from the symbol manifest. Best effort:
// without it the second screen still works, it just does not take clicks.
namespace mouse {
bool install();
void uninstall();
// Game thread: which window to accept events for (matched by title) and its logical size.
void set_target(const char* title, uint32_t width, uint32_t height);
// Game thread: touch events since the last call, in 0..1 coordinates on the picture of
// pictureW x pictureH that present.cpp letterboxes into the window (0x0 if none pushed yet).
// Presses on the black bars are dropped.
size_t drain(TouchEvent* out, size_t max, uint32_t pictureW, uint32_t pictureH);
float take_zoom();
}  // namespace mouse

}  // namespace dsc::desktop
