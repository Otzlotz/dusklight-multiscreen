#pragma once

// Geometry of the companion's own map renders (area map and dungeon floor), shared by the code
// that renders the map, the code that draws it and the overlays on top.
//
// The game's minimap is a small square around the room Link is in. The companion renders its own
// picture instead, in exactly the shape of the map window, so the map fills the window at every
// zoom and is never magnified from a smaller picture. "cmPerPx" below is world centimetres per
// canvas unit.
//
// Pure functions only: no SDK, game or GPU headers, so tests/ can exercise them directly.

#include <algorithm>
#include <cstdint>

namespace dsc::mapview {

struct Bounds {
    float minX;
    float minZ;
    float maxX;
    float maxZ;
};

inline bool valid(const Bounds& b) {
    return b.maxX > b.minX && b.maxZ > b.minZ;
}

struct TexSize {
    uint16_t logicalW;  // map texels: line widths and icon sizes are in these
    uint16_t logicalH;
    uint16_t pixelW;  // what the GPU renders
    uint16_t pixelH;
};

inline bool operator==(const TexSize& a, const TexSize& b) {
    return a.logicalW == b.logicalW && a.logicalH == b.logicalH && a.pixelW == b.pixelW &&
           a.pixelH == b.pixelH;
}

inline constexpr uint16_t kMaxPixels = 4096;

// The render target for a window of w x h canvas units, `logicalH` texels tall, at pixelScale
// screen pixels per canvas unit. Logical sizes are always odd: the game's own maps are all even,
// and the size is the only thing that tells the renders apart where the pixel size is decided
// (map_render_size_for).
inline TexSize tex_size(float w, float h, float logicalH, float pixelScale) {
    if (!(w >= 1.0f) || !(h >= 1.0f) || !(logicalH >= 1.0f) || !(pixelScale > 0.0f)) {
        return {0, 0, 0, 0};
    }
    const float limit = static_cast<float>(kMaxPixels);
    const auto odd = [&](float v) {
        return static_cast<uint16_t>(static_cast<uint16_t>(std::clamp(v, 1.0f, limit - 1.0f)) | 1u);
    };
    const float fit = std::min(1.0f, limit / (std::max(w, h) * pixelScale));
    const auto pixels = [&](float v) {
        return static_cast<uint16_t>(std::clamp(v * pixelScale * fit + 0.5f, 1.0f, limit));
    };
    return {odd(logicalH * w / h), odd(logicalH), pixels(w), pixels(h)};
}

// The scale at which all of `b` is visible in a w x h window, filling `fill` of the tighter axis.
inline float fit_cm_per_px(const Bounds& b, float w, float h, float fill) {
    if (!valid(b) || !(w > 0.0f) || !(h > 0.0f) || !(fill > 0.0f)) {
        return 0.0f;
    }
    return std::max((b.maxX - b.minX) / w, (b.maxZ - b.minZ) / h) / fill;
}

// How far the zoom (1 = the room's own fit, larger = closer) may go out: until the whole stage
// is visible, and never above 1.
inline float min_zoom(float roomFit, float stageFit) {
    return roomFit > 0.0f && stageFit > roomFit ? roomFit / stageFit : 1.0f;
}

// Change of the view centre that keeps the world point under `focus` (canvas units from the
// window's centre) where it is while the scale changes.
inline float zoom_shift(float focus, float cmPerPxBefore, float cmPerPxAfter) {
    return focus * (cmPerPxBefore - cmPerPxAfter);
}

// Keeps the view centre (home + offset) on the stage. The range always includes the home
// position: some stages put it outside their own bounds, and pulling the view off it would pan
// the map on its own.
inline float clamp_offset(float offset, float home, float lo, float hi) {
    return std::clamp(offset, std::min(lo - home, 0.0f), std::max(hi - home, 0.0f));
}

// Entering another room moves the home view. A view the player moved must stay where it is, so
// its offset and zoom are re-expressed against the new home.
struct Offset {
    float x;
    float z;
    float zoom;
};
inline Offset rehome(const Offset& o, float oldX, float oldZ, float oldFit, float newX, float newZ,
    float newFit) {
    const float zoom = oldFit > 0.0f && newFit > 0.0f ? o.zoom * newFit / oldFit : o.zoom;
    return {o.x + oldX - newX, o.z + oldZ - newZ, zoom};
}

}  // namespace dsc::mapview
