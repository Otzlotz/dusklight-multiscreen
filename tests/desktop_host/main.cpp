// desktop_host: runs the mod's desktop second-screen code without the game.
//
// The mod's own sources (desktop_window.cpp, desktop_mouse.cpp, present.cpp) are compiled in
// unchanged. This file plays the part of the game's frame loop and of the companion dashboard:
// instead of the dashboard it renders a test pattern at the canvas size the mod reports, with a
// marker wherever the mouse last tapped, and hands it to present::push_frame exactly like
// multiscreen_display.cpp does. So what appears in the window is the real presentation path; only the
// picture is synthetic.
//
// It also opens a stand-in for the game's main window (top-left, 640x360, empty), because the
// real second screen never is the only window: SDL3 quits when the last window closes, and
// mouse input on the main window must not reach the companion.
//
// Test pattern (in canvas space): red top-left, green top-right, blue bottom-left, yellow
// bottom-right, and a white 24x24 square centred on the last tap.
//
// Usage:
//   desktop_host [--frames N] [--config FILE] [--set FRAME:NAME=VALUE]... [--control FILE]
//     --frames   quit after N frames (default: run until told to quit)
//     --config   persist config vars to FILE between runs (like Dusklight's config.json)
//     --set      at frame FRAME, set a config var as the Mods panel would (VALUE: int, or
//                true/false for toggles), e.g. --set 60:window_borderless=true
//     --control  poll FILE every frame for appended commands: "set NAME=VALUE" (as --set,
//                applied immediately) or "quit" (clean shutdown). Used by selftest.py.
//     --fake-tptracker  install a stand-in TPTracker checks service and print what the
//                companion's TPTracker source reads from it: "[tptracker] ..." (src/tracker)
//     --tracker-port N  where the randomizer tracker client looks (src/tracker); prints
//                "[tracker] available <stages> stages, <checks> in D_MN05" once it has the places
//
// Output lines the self-test parses: "[touch] <action> <u> <v>", "[wheel] <u> <v> <notches>",
// "[pinch] <u> <v> <factor>", "[surface] <w>x<h>", "[display] <0|1>", "[output] window|touchveil",
// "[frame] <n>", and "[result] errors=<n>".

#include "host_services.hpp"

#include "canvas_layout.hpp"
#include "desktop_window.hpp"
#include "present.hpp"
#include "screen.hpp"
#include "tracker/check_markers.hpp"
#include "tracker/tracker_client.hpp"

#include "mods/service.hpp"
#include "mods/svc/config.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

extern int g_hostErrors;

// ---- the two multiscreen_display.cpp entry points the desktop window calls ----
namespace {
uint32_t g_surfaceW = 0;
uint32_t g_surfaceH = 0;
bool g_displayAvailable = false;
float g_layoutUnitPx = 0.0f;
}  // namespace

namespace dusk::dualscreen {
void setSurfaceSize(uint32_t width, uint32_t height) {
    if (width != g_surfaceW || height != g_surfaceH) {
        std::printf("[surface] %ux%u\n", width, height);
    }
    g_surfaceW = width;
    g_surfaceH = height;
}

void setLayoutUnitPixels(float pixelsPerUnit) {
    if (pixelsPerUnit != g_layoutUnitPx) {
        std::printf("[unitpx] %.3f\n", pixelsPerUnit);
    }
    g_layoutUnitPx = pixelsPerUnit;
}

void setDisplayAvailable(bool available) {
    if (available != g_displayAvailable) {
        std::printf("[display] %d\n", available ? 1 : 0);
    }
    g_displayAvailable = available;
}
}  // namespace dusk::dualscreen

namespace {

struct ScheduledSet {
    int frame;
    std::string name;
    std::string value;
};

// Stand-in for the companion canvas: a texture the size multiscreen_display.cpp would use.
struct Canvas {
    WGPUTexture texture = nullptr;
    WGPUTextureView view = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    bool hasTap = false;
    float tapU = 0.5f;
    float tapV = 0.5f;
    bool dirty = true;
};

void release_canvas(Canvas& canvas) {
    if (canvas.view != nullptr) {
        wgpuTextureViewRelease(canvas.view);
    }
    if (canvas.texture != nullptr) {
        wgpuTextureRelease(canvas.texture);
    }
    canvas.view = nullptr;
    canvas.texture = nullptr;
    canvas.width = canvas.height = 0;
}

void update_canvas(const host::Gpu& gpu, Canvas& canvas) {
    // Exactly the texture size multiscreen_display.cpp renders the dashboard at (608x448 is the game's
    // framebuffer on PC). It does not always match the window's aspect, and then present.cpp
    // letterboxes it: the case touch input has to get right.
    const dsc::layout::AuxCanvas aux = g_layoutUnitPx > 0.0f
        ? dsc::layout::aux_canvas_expanding(g_surfaceW, g_surfaceH, 608, 448, g_layoutUnitPx)
        : dsc::layout::aux_canvas(g_surfaceW, g_surfaceH, 608, 448);
    static uint32_t s_lastCanvasW = 0, s_lastCanvasH = 0;
    if (aux.canvasW != s_lastCanvasW || aux.canvasH != s_lastCanvasH) {
        // The layout room the dashboard would get, in its own units.
        std::printf("[canvas] %ux%u units, texture %ux%u\n", aux.canvasW, aux.canvasH, aux.texW,
            aux.texH);
        s_lastCanvasW = aux.canvasW;
        s_lastCanvasH = aux.canvasH;
    }
    const uint32_t w = aux.texW;
    const uint32_t h = aux.texH;
    if (canvas.texture == nullptr || canvas.width != w || canvas.height != h) {
        release_canvas(canvas);
        WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
        desc.label = WGPUStringView{"test canvas", WGPU_STRLEN};
        desc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
        desc.size = {w, h, 1};
        desc.format = WGPUTextureFormat_RGBA8Unorm;
        canvas.texture = wgpuDeviceCreateTexture(gpu.device, &desc);
        canvas.view = wgpuTextureCreateView(canvas.texture, nullptr);
        canvas.width = w;
        canvas.height = h;
        canvas.dirty = true;
    }
    if (!canvas.dirty) {
        return;
    }
    canvas.dirty = false;
    std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4);
    const int tapX = static_cast<int>(canvas.tapU * static_cast<float>(w));
    const int tapY = static_cast<int>(canvas.tapV * static_cast<float>(h));
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t* p = &pixels[(static_cast<size_t>(y) * w + x) * 4];
            const bool right = x >= w / 2;
            const bool bottom = y >= h / 2;
            const bool marker = canvas.hasTap && std::abs(static_cast<int>(x) - tapX) <= 12 &&
                                std::abs(static_cast<int>(y) - tapY) <= 12;
            if (marker) {
                p[0] = p[1] = p[2] = 255;
            } else if (!bottom && !right) {
                p[0] = 255, p[1] = 0, p[2] = 0;  // red
            } else if (!bottom) {
                p[0] = 0, p[1] = 255, p[2] = 0;  // green
            } else if (!right) {
                p[0] = 0, p[1] = 0, p[2] = 255;  // blue
            } else {
                p[0] = 255, p[1] = 255, p[2] = 0;  // yellow
            }
            p[3] = 255;
        }
    }
    WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    dst.texture = canvas.texture;
    WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    layout.bytesPerRow = w * 4;
    layout.rowsPerImage = h;
    const WGPUExtent3D extent{w, h, 1};
    wgpuQueueWriteTexture(gpu.queue, &dst, pixels.data(), pixels.size(), &layout, &extent);
}

// mod.cpp's pump_input, with the companion's touchEvent/wheelEvent replaced by logging and the
// tap marker.
void pump_input(Canvas& canvas) {
    dsc::input::TouchEvent events[64];
    const size_t n = dsc::screen::drain_touch(events, 64);
    for (size_t i = 0; i < n; ++i) {
        if (events[i].action == dsc::input::kWheel) {
            std::printf("[wheel] %.4f %.4f %.2f\n", events[i].u, events[i].v, events[i].notches);
            continue;
        }
        if (events[i].action == dsc::input::kPinch) {
            std::printf("[pinch] %.4f %.4f %.3f\n", events[i].u, events[i].v, events[i].notches);
            continue;
        }
        std::printf("[touch] %d %.4f %.4f\n", events[i].action, events[i].u, events[i].v);
        canvas.hasTap = true;
        canvas.tapU = events[i].u;
        canvas.tapV = events[i].v;
        canvas.dirty = true;
    }
}

// Applies --set as the Mods panel would: through ConfigService, by var name.
void apply_set(const ScheduledSet& set) {
    const ConfigVarHandle handle = host::find_config_var(set.name);
    if (handle == 0) {
        std::printf("[host] unknown config var %s\n", set.name.c_str());
        ++g_hostErrors;
        return;
    }
    std::printf("[host] set %s=%s\n", set.name.c_str(), set.value.c_str());
    if (set.value == "true" || set.value == "false") {
        svc_config->set_bool(mod_ctx, handle, set.value == "true");
    } else {
        svc_config->set_int(mod_ctx, handle, std::strtoll(set.value.c_str(), nullptr, 10));
    }
}

// Reads commands appended to the control file since the last call. Returns false on "quit".
bool poll_control(const std::string& path, size_t& linesDone) {
    if (path.empty()) {
        return true;
    }
    std::ifstream in(path);
    std::string line;
    size_t index = 0;
    bool keepRunning = true;
    while (std::getline(in, line)) {
        if (index++ < linesDone) {
            continue;
        }
        linesDone = index;
        if (line == "quit") {
            keepRunning = false;
        } else if (line.rfind("set ", 0) == 0 && line.find('=') != std::string::npos) {
            const auto eq = line.find('=');
            apply_set({0, line.substr(4, eq - 4), line.substr(eq + 1)});
        } else if (!line.empty()) {
            std::printf("[host] unknown control command: %s\n", line.c_str());
            ++g_hostErrors;
        }
    }
    return keepRunning;
}

}  // namespace

int main(int argc, char** argv) {
    int maxFrames = 0;
    std::string configFile;
    std::string controlFile;
    int trackerPort = 0;
    bool fakeTptracker = false;
    std::vector<ScheduledSet> sets;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--frames" && i + 1 < argc) {
            maxFrames = std::atoi(argv[++i]);
        } else if (arg == "--config" && i + 1 < argc) {
            configFile = argv[++i];
        } else if (arg == "--fake-tptracker") {
            fakeTptracker = true;
        } else if (arg == "--tracker-port" && i + 1 < argc) {
            trackerPort = std::atoi(argv[++i]);
        } else if (arg == "--control" && i + 1 < argc) {
            controlFile = argv[++i];
        } else if (arg == "--set" && i + 1 < argc) {
            const std::string spec = argv[++i];
            const auto colon = spec.find(':');
            const auto eq = spec.find('=');
            if (colon == std::string::npos || eq == std::string::npos || eq < colon) {
                std::fprintf(stderr, "bad --set %s (want FRAME:NAME=VALUE)\n", spec.c_str());
                return 2;
            }
            sets.push_back({std::atoi(spec.substr(0, colon).c_str()),
                spec.substr(colon + 1, eq - colon - 1), spec.substr(eq + 1)});
        } else {
            std::fprintf(stderr, "unknown argument %s\n", arg.c_str());
            return 2;
        }
    }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::printf("[host] SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    host::Gpu gpu;
    if (!host::create_gpu(gpu)) {
        SDL_Quit();
        return 1;
    }
    host::install_services(gpu, configFile);

    // The game's own window. Created directly through SDL (not WindowService), like the real
    // main window; it shows nothing, it only has to exist and take clicks.
    SDL_Window* mainWindow = SDL_CreateWindow("Dusklight (main window stand-in)", 640, 360, 0);
    if (mainWindow == nullptr) {
        std::printf("[host] main window: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetWindowPosition(mainWindow, 0, 0);

    // mod_initialize (desktop part)
    if (!dsc::screen::init()) {
        std::printf("[host] dsc::screen::init failed\n");
        return 1;
    }
    if (dsc::screen::add_panel_controls(1) != MOD_OK) {
        std::printf("[host] add_panel_controls failed\n");
        ++g_hostErrors;
    }

    if (trackerPort > 0) {
        dsc::tracker::set_port(trackerPort);
    }
    {
        // The companion's TPTracker source, as the map would call it.
        if (fakeTptracker) {
            host::enable_fake_tptracker();
        }
        std::vector<dsc::tracker::MapMarker> markers;
        if (dsc::tracker::tptracker_markers("D_MN05", markers)) {
            int counts[dsc::tracker::kMarkerStates] = {};
            for (const auto& m : markers) {
                counts[static_cast<int>(m.state)]++;
            }
            std::printf("[tptracker] %zu markers: accessible=%d unknown=%d inaccessible=%d "
                        "done=%d floor1=%d\n", markers.size(), counts[0], counts[2], counts[3],
                counts[4], markers.size() > 1 ? markers[1].floor : -99);
        } else {
            std::printf("[tptracker] not available\n");
        }
    }
    bool trackerReported = false;

    Canvas canvas;
    size_t controlLines = 0;
    dsc::screen::Output s_lastOutput = dsc::screen::Output::Window;
    for (int frame = 0; maxFrames == 0 || frame < maxFrames; ++frame) {
        if (!host::pump_events() || !poll_control(controlFile, controlLines)) {
            break;
        }
        for (const ScheduledSet& set : sets) {
            if (set.frame == frame) {
                apply_set(set);
            }
        }

        // mod_update, in mod.cpp's order
        dsc::screen::update();
        dsc::tracker::update();
        if (!trackerReported && dsc::tracker::available()) {
            trackerReported = true;
            const auto* dungeon = dsc::tracker::places_for("D_MN05");
            std::printf("[tracker] available, %zu checks in D_MN05\n",
                dungeon != nullptr ? dungeon->size() : static_cast<size_t>(0));
        }
        pump_input(canvas);

        // The companion's frame (multiscreen_display.cpp endHudCapture): draw, then hand to present.
        if (g_surfaceW != 0 && g_surfaceH != 0) {
            update_canvas(gpu, canvas);
            dsc::screen::push_frame(canvas.view, canvas.width, canvas.height, 0.0f);
        }
        if (dsc::screen::current() != s_lastOutput) {
            s_lastOutput = dsc::screen::current();
            std::printf("[output] %s\n",
                s_lastOutput == dsc::screen::Output::Touchveil ? "touchveil" : "window");
        }

        host::run_present_tasks();
        if (frame % 30 == 0) {
            std::printf("[frame] %d windows=%zu unfocusable=%d config: %s\n", frame,
                host::live_window_count(), host::mod_windows_unfocusable() ? 1 : 0,
                host::config_dump().c_str());
        }
        std::fflush(stdout);
        SDL_Delay(16);
    }

    // mod_shutdown, in mod.cpp's order
    dsc::tracker::shutdown();
    dsc::present::shutdown();
    dsc::screen::shutdown();
    host::shutdown_services();
    release_canvas(canvas);
    SDL_DestroyWindow(mainWindow);
    host::destroy_gpu(gpu);
    SDL_Quit();

    std::printf("[result] errors=%d\n", g_hostErrors);
    return g_hostErrors == 0 ? 0 : 1;
}
