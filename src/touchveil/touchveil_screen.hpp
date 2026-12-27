#pragma once

// The second screen as a Touchveil touch app (Linux, Hyprland).
//
// Touchveil (github.com/Otzlotz/touchveil-ai) is a touch manager for a touchscreen next to the
// main monitor. A "touch app" sends it a picture through PipeWire and gets every finger on that
// picture back. With this output the dashboard is such a picture: Touchveil lists it under
// "Touch apps" as "Dusklight", asks to show it when the game starts (or shows it right away with
// "Always show"), and while it is shown the fingers drive the dashboard exactly like they do on
// the handheld. Touchveil's panel gesture leaves it; the HUD then goes back to the main window
// until the dashboard is shown again.
//
// How the pieces fit:
//   touchveil_lib     loads libtouchveil at run time (the mod never links it)
//   frame_readback    dashboard texture -> RGBA pixels at the picture size, on the GPU
//   touch_input       Touchveil's fingers -> the companion's pointer and pinch
// This file owns the surface: opens it, sends the newest picture, turns events into the
// dashboard's display state and touches, and tells the dashboard what size to draw at.

#include "mods/svc/ui.h"
#include "../touch_input.hpp"

#include <webgpu/webgpu.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace dsc::touchveil {

// Game thread, mod_initialize: registers the config vars. False only on hard failure.
bool init();
// Game thread. Whether the surface should be open (screen.cpp: Touchveil is chosen, or Auto
// found it running). Wanted opens it, loading libtouchveil the first time and retrying every few
// seconds while that fails (no PipeWire yet); not wanted closes it.
void set_wanted(bool wanted);
// Game thread. Whether Touchveil is the second screen's output: only then does it tell the
// dashboard its size and whether it is shown. screen.cpp makes it active once the surface is open.
void set_active(bool active);
bool active();
// Game thread, once per frame: events, retries, the newest picture to Touchveil.
void update();
void shutdown();

// Game thread, once per frame from the dashboard's AFTER_HUD stage (screen::push_frame).
void push_frame(WGPUTextureView source, uint32_t sourceWidth, uint32_t sourceHeight, float dim);

// Touches since the last call, in 0..1 on the dashboard picture.
size_t drain_touch(input::TouchEvent* out, size_t max);

// Game thread: whether libtouchveil can be loaded here (loads it the first time).
bool library_available();

// True while the surface is open (Touchveil lists the dashboard).
bool surface_open();
// True while Touchveil shows the dashboard fullscreen.
bool shown();
// True once Touchveil has shown the surface (until Touchveil is no longer wanted; a reopen for a
// new picture size keeps it). screen.cpp keeps the window
// until then, so a "Not now" in Touchveil's box does not leave the dashboard nowhere.
bool ever_shown();
// One line for the log: what the output is doing or why it does not work.
std::string status();

// Touchveil rows for the Mods panel (screen.cpp's panel builder).
ModResult add_panel_controls(UiElementHandle panel);

}  // namespace dsc::touchveil
