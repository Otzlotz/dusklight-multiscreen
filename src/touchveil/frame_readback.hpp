#pragma once

// Reads the dashboard back from the GPU as RGBA pixels, for outputs that take pictures from the
// CPU (Touchveil's tv_submit_rgba).
//
// The dashboard is a texture on Dusklight's WebGPU device. Each push() records, on the game's
// own frame encoder (GfxService::push_compute, so no second queue submission and no stall), a
// compute pass that scales the texture into the output size (letterboxed, the same fit the
// window uses, canvas_layout.hpp), applies the dim and packs the pixels as RGBA8 into a storage
// buffer, then a copy of that buffer into one of a few mappable buffers. Once the frame has been
// submitted the buffer is mapped, copied into the newest picture and handed back. That is how
// Aurora reads the depth buffer back for its own depth peek (lib/gfx/depth_peek.cpp).
//
// Latency: a picture comes back one to three frames after it was drawn. Every WebGPU call is
// made on the render worker (inside the compute callback) or from the map callback, never from
// the game thread, so nothing races Dusklight's own use of the device.

#include <webgpu/webgpu.h>

#include <cstdint>
#include <vector>

namespace dsc::readback {

// Game thread, mod_initialize or later: registers the compute type. False if the GfxService has
// no compute support (the readback then never produces a picture).
bool init();
// Game thread, mod_shutdown: releases every GPU object. The render worker is idle then.
void shutdown();

// Game thread, where GfxService::push_compute is valid (a frame stage callback, outside an
// offscreen pass). `source` is the dashboard texture (sourceW x sourceH); it must stay alive for
// a few frames (the caller keeps a reference, like present.cpp). The result is outW x outH.
// dim: 0 lit .. 1 black. False if the task could not be queued (then nothing is pending).
bool push(WGPUTextureView source, uint32_t sourceW, uint32_t sourceH, uint32_t outW,
    uint32_t outH, float dim);

// Game thread: the newest picture that came back since the last call, swapped into `pixels`
// (tightly packed rows, width * 4 bytes each). False if there is none.
bool take(std::vector<uint8_t>& pixels, uint32_t& width, uint32_t& height);

// Diagnostics for the log: pictures recorded, read back, and dropped (all buffers busy).
struct Stats {
    uint64_t recorded;
    uint64_t completed;
    uint64_t dropped;
};
Stats stats();

}  // namespace dsc::readback
