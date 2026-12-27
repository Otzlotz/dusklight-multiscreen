#pragma once

// Where the second screen goes: a window for a second monitor (desktop_window.cpp, every
// desktop) or a Touchveil touch app (touchveil/touchveil_screen.cpp, Linux). The rest of the mod
// talks to this layer only: it hands over the dashboard's picture once per frame and takes the
// touches back, whichever output is in use. Exactly one output is active at a time; it alone
// reports the dashboard's size and whether the dashboard is shown
// (dusk::dualscreen::setSurfaceSize / setDisplayAvailable).
//
// The choice ("Show second screen on" on the Mods panel, config var screen_output):
//   Window     the window, as before Touchveil existed
//   Touchveil  a Touchveil touch app; the window until Touchveil first shows the dashboard, and
//              if libtouchveil cannot be loaded
//   Auto       Touchveil while it runs (its socket is there) and libtouchveil loads, the window
//              otherwise; looked at again every few seconds, so starting or quitting Touchveil
//              while the game runs moves the dashboard
// Builds without Touchveil support (Windows, macOS) always use the window.

#include "mods/svc/ui.h"
#include "touch_input.hpp"

#include <webgpu/webgpu.h>

#include <cstddef>
#include <cstdint>

namespace dsc::screen {

enum class Output : int64_t { Window = 0, Touchveil = 1, Auto = 2 };

// Game thread, mod_initialize. False only on hard failure.
bool init();
// Game thread, once per frame (mod_update): picks the output, runs it.
void update();
void shutdown();

// Game thread, once per frame from the AFTER_HUD stage: the dashboard's newest picture (or the
// last one again), to whichever output is active. Same contract as present::push_frame.
void push_frame(WGPUTextureView source, uint32_t sourceWidth, uint32_t sourceHeight, float dim);

// Touches since the last call from the active output, 0..1 on the dashboard picture.
size_t drain_touch(input::TouchEvent* out, size_t max);

// Which output is in use right now (Auto resolved).
Output current();
// Whether this build can use Touchveil at all.
bool touchveil_supported();

// The second-screen rows of the Mods panel (config.cpp's panel builder).
ModResult add_panel_controls(UiElementHandle panel);

}  // namespace dsc::screen
