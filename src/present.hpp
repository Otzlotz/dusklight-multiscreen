#pragma once

#include <cstdint>
#include <webgpu/webgpu.h>

#include "mods/svc/window.h"

struct ANativeWindow;

// Owns the bottom-screen WGPUSurface + GfxService present target and blits a source texture
// (the companion's resolved offscreen pass) into it with aspect-fit letterboxing and a dim.
namespace dsc::present {

#ifdef __ANDROID__
// Game thread. Takes ownership of `window` (an acquired ANativeWindow reference); null drops
// the current target.
void set_native_window(ANativeWindow* window, uint32_t width, uint32_t height);
#endif
// Game thread. Desktop: presents into a WindowService window (not owned; drop the target with
// set_window(0) before destroying the window). 0 drops the current target.
void set_window(WindowHandle window);
bool has_target();
// Thread-safe view of has_target() for the UI-thread surface callback.
bool target_active();
// Game thread: size of the last picture pushed with a source (what the target letterboxes).
// False until one has been pushed. Input mapping uses it to undo the letterbox.
bool source_size(uint32_t& width, uint32_t& height);
// Game thread, once per frame from a GfxService stage callback. `source` may be null (clear
// only, in clearColor); when non-null it must stay valid for the frame (the host records the
// blit into the frame encoder). dim: 0 lit .. 1 black.
void push_frame(WGPUTextureView source, uint32_t sourceWidth, uint32_t sourceHeight, float dim,
    const float clearColor[3] = nullptr);
// Game thread: re-registers a lost target; call once per frame outside the stage callback.
void update();
void shutdown();

}  // namespace dsc::present
