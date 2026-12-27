#pragma once

// A miniature Dusklight host for the desktop second screen.
//
// The real host only runs mod_update from the game's frame loop, so without a game disc nothing
// on the desktop path would ever execute. This host provides just the services that path uses,
// implemented the way Dusklight implements them (src/dusk/mods/svc/window.cpp and gfx.cpp at
// v2.0.1): WindowService is a thin layer over SDL3 windows, GfxService present targets are Dawn
// surfaces configured to the window's pixel size, and render callbacks get a frame encoder that
// is submitted and presented afterwards. Config is an in-memory store with an optional file.
//
// What it deliberately does not do: run the game, the companion dashboard, or any game hooks.
// Those need the real game; this covers the window, the presentation and the input plumbing.

#include <SDL3/SDL.h>
#include <webgpu/webgpu.h>

#include <cstdint>
#include <filesystem>
#include <string>

namespace host {

struct Gpu {
    WGPUInstance instance = nullptr;
    WGPUAdapter adapter = nullptr;
    WGPUDevice device = nullptr;
    WGPUQueue queue = nullptr;
};

// Creates the Dawn instance, adapter and device. Returns false (and logs why) on failure.
bool create_gpu(Gpu& gpu);
void destroy_gpu(Gpu& gpu);

// Installs the service tables into the mod's svc_* pointers. `config_file` (optional) persists
// config values between runs, like Dusklight's config.json.
void install_services(const Gpu& gpu, const std::filesystem::path& config_file);

// The host's event loop: window events for mod windows are forwarded to their on_event callback,
// exactly as Dusklight's window_dispatch_event does. Returns false on SDL_EVENT_QUIT.
bool pump_events();

// Runs the compute tasks queued by push_compute this frame (submitted on their own encoder), then
// the present callbacks queued by push_present, then submits and presents.
void run_present_tasks();

// Tears down whatever the mod left registered (the real host does this on mod unload).
void shutdown_services();

// Introspection for the self-test.
std::string config_dump();
uint64_t find_config_var(const std::string& name);  // 0 if not registered
size_t live_window_count();
// Installs a stand-in TPTracker checks service (three Forest Temple checks).
void enable_fake_tptracker();
bool mod_windows_unfocusable();  // every mod window refuses keyboard focus

}  // namespace host
