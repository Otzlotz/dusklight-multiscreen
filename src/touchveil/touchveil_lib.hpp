#pragma once

// libtouchveil (Touchveil's SDK, include/touchveil/touchveil.h), loaded at run time.
//
// The mod must load and run where there is no Touchveil, no PipeWire and no libtouchveil (every
// Windows and macOS install, most Linux ones), so it does not link the library: it opens it with
// dlopen the first time Touchveil is wanted and looks up the functions it needs. Where it looks,
// in order:
//   1. $DUSKLIGHT_TOUCHVEIL_LIBRARY (a path to the .so, for testing a build of the SDK)
//   2. the mod's own native directory (libtouchveil.so packaged with RUNTIME_LIBRARIES)
//   3. the system loader's search path (LD_LIBRARY_PATH, /usr/lib, ...)
//
// Functions newer than version 3 of the interface are optional (null with an older library).

#include "touchveil/touchveil.h"

#include <string>

namespace dsc::touchveil {

struct Lib {
    tv_surface* (*open)(const char* title, uint32_t width, uint32_t height, uint32_t flags) =
        nullptr;
    int (*submit_rgba)(tv_surface* surface, const uint8_t* pixels, uint32_t stride) = nullptr;
    int (*poll_event)(tv_surface* surface, tv_event* out) = nullptr;
    int (*is_shown)(tv_surface* surface) = nullptr;
    void (*close)(tv_surface* surface) = nullptr;
    const char* (*last_error)() = nullptr;
    uint32_t (*version)() = nullptr;
    // Version 3 (buttons) and 4 (connection state): may be null.
    int (*set_button)(tv_surface* surface, uint32_t id, const char* label, float x, float y,
        float w, float h, uint32_t flags) = nullptr;
    int (*remove_button)(tv_surface* surface, uint32_t id) = nullptr;
    int (*is_connected)(tv_surface* surface) = nullptr;
    // Version 5: may be null.
    int (*screen_size)(uint32_t* width, uint32_t* height) = nullptr;
};

// Game thread. The library's functions, loading it on first use; null if it cannot be loaded
// (why() says what was tried). Once it failed it is not tried again until unload().
const Lib* load();
// Why the last load() failed, for the log and the Mods panel.
const std::string& why();
// mod_shutdown, after every surface is closed: unloads the library (Dusklight wants libraries
// a mod opened itself gone when the mod is).
void unload();

// Whether Touchveil looks like it is running here: its daemon's socket exists
// ($XDG_RUNTIME_DIR/touchveil.sock, otherwise /tmp/touchveil.sock). Cheap, used by the Auto
// output.
bool running();

}  // namespace dsc::touchveil
