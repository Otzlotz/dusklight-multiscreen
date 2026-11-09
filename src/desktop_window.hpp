#pragma once

#include "mods/svc/ui.h"

#include <cstddef>
#include <cstdint>

// The second screen is a WindowService window the user drags
// onto another monitor, and the mouse stands in for touch.
namespace dsc::desktop {

struct TouchEvent {
    int action;     // 0 down, 1 move, 2 up, or kWheel / kPinch
    float u;        // 0..1 across the picture as drawn (not the window: it can be letterboxed)
    float v;
    float notches;  // kWheel only: wheel notches, positive away from the user
};
inline constexpr int kWheel = 4;
// Two-finger pinch: `notches` carries the zoom factor since the last event (>1 spreads).
inline constexpr int kPinch = 5;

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

// Clicks, drags and wheel notches since the last call. Wheel events over the black bars are
// dropped, like presses there.
size_t drain_touch(TouchEvent* out, size_t max);

// desktop_mouse.cpp: SDL event watch, resolved by name from the symbol manifest. Best effort:
// without it the second screen still works, it just does not take clicks.
namespace mouse {
bool install();
void uninstall();
// Game thread: keep the window titled `title` from taking keyboard focus when clicked (or
// shown), so the game's main window keeps it: Dusklight resets its input on focus loss and can
// pause on it. Mouse clicks still arrive. False if SDL could not be resolved.
bool make_unfocusable(const char* title);
// Game thread: which window to accept events for (matched by title) and its logical size.
void set_target(const char* title, uint32_t width, uint32_t height);
// Game thread: touch events since the last call, in 0..1 coordinates on the picture of
// pictureW x pictureH that present.cpp letterboxes into the window (0x0 if none pushed yet).
// Presses on the black bars are dropped.
size_t drain(TouchEvent* out, size_t max, uint32_t pictureW, uint32_t pictureH);
}  // namespace mouse

}  // namespace dsc::desktop
