#pragma once

// Geometry shared by drawing and touch, so the two can never disagree.
//
// The dashboard is drawn into a canvas whose size follows the second screen's aspect ratio, but
// within limits (aux_canvas below). When the limits bite, or the texture is rendered at a fixed
// multiple of the canvas, the picture no longer has the screen's exact aspect and present.cpp
// fits it with black bars (letterbox). Touch then has to go through the same fit in reverse:
// dividing a click by the full window size would put it off by an amount that grows towards
// the edges, which is exactly what a desktop monitor of an unusual shape shows.
//
// Pure functions only: no SDK, game or GPU headers, so tests/ can exercise them directly.

#include <algorithm>
#include <cstdint>

namespace dsc::layout {

struct AuxCanvas {
    uint32_t canvasW;  // logical units the dashboard lays itself out in
    uint32_t canvasH;
    uint32_t texW;     // render-target pixels the canvas is drawn into
    uint32_t texH;
};

inline constexpr uint32_t kMinCanvasW = 320;
inline constexpr uint32_t kMaxCanvasW = 1024;
inline constexpr uint32_t kMinNativeDim = 320;
inline constexpr uint32_t kMaxNativeDim = 2048;

// The dashboard canvas for a second screen of surfaceW x surfaceH pixels (0x0 when unknown):
// the game's framebuffer height, a width matching the screen's aspect (clamped), rendered at the
// screen's native resolution when that is within range, otherwise at twice the canvas size.
inline AuxCanvas aux_canvas(uint32_t surfaceW, uint32_t surfaceH, uint32_t fbW, uint32_t fbH) {
    float aspect = static_cast<float>(fbW) / static_cast<float>(fbH);
    if (surfaceW != 0 && surfaceH != 0) {
        aspect = static_cast<float>(surfaceW) / static_cast<float>(surfaceH);
    }
    AuxCanvas c{};
    c.canvasH = fbH;
    c.canvasW = static_cast<uint32_t>(static_cast<float>(c.canvasH) * aspect + 0.5f);
    c.canvasW = std::clamp(c.canvasW, kMinCanvasW, kMaxCanvasW);
    c.texW = c.canvasW * 2;
    c.texH = c.canvasH * 2;
    if (surfaceW >= kMinNativeDim && surfaceH >= kMinNativeDim && surfaceW <= kMaxNativeDim &&
        surfaceH <= kMaxNativeDim)
    {
        c.texW = surfaceW;
        c.texH = surfaceH;
    }
    return c;
}

// Desktop "expanding" canvas: instead of zooming a fixed-height layout to the window, give the
// layout as many units as fit at unitPx pixels per unit. A bigger window then gets more room
// (the content area grows; header, tabs and side column keep their size) rather than bigger
// elements, and the picture always has the window's exact shape, so nothing is letterboxed.
// Below the layout's design minimum (fbH tall, kMinCanvasW wide) the units shrink instead, so a
// small window still shows the whole dashboard.
inline constexpr uint32_t kMaxExpandedTex = 4096;  // per side; larger windows render scaled up

inline AuxCanvas aux_canvas_expanding(
    uint32_t surfaceW, uint32_t surfaceH, uint32_t fbW, uint32_t fbH, float unitPx) {
    if (surfaceW == 0 || surfaceH == 0 || !(unitPx > 0.0f)) {
        return aux_canvas(surfaceW, surfaceH, fbW, fbH);
    }
    const float sw = static_cast<float>(surfaceW);
    const float sh = static_cast<float>(surfaceH);
    // Units the window offers, but never fewer than the layout needs to fit.
    const float scale = std::min({unitPx, sh / static_cast<float>(fbH),
        sw / static_cast<float>(kMinCanvasW)});
    AuxCanvas c{};
    c.canvasW = std::max(kMinCanvasW, static_cast<uint32_t>(sw / scale + 0.5f));
    c.canvasH = std::max(fbH, static_cast<uint32_t>(sh / scale + 0.5f));
    // Render at the window's own resolution (exact shape, 1:1 blit), capped for huge windows.
    const float cap = std::min(1.0f, static_cast<float>(kMaxExpandedTex) / std::max(sw, sh));
    c.texW = std::max(1u, static_cast<uint32_t>(sw * cap + 0.5f));
    c.texH = std::max(1u, static_cast<uint32_t>(sh * cap + 0.5f));
    return c;
}

struct Size {
    uint32_t w;
    uint32_t h;
};

// w x h, scaled down in its shape until neither side is longer than maxSide.
inline Size shrink_to_fit(uint32_t w, uint32_t h, uint32_t maxSide) {
    const uint32_t longest = std::max(w, h);
    if (longest <= maxSide) {
        return {w, h};
    }
    const float k = static_cast<float>(maxSide) / static_cast<float>(longest);
    return {std::max(1u, static_cast<uint32_t>(static_cast<float>(w) * k + 0.5f)),
        std::max(1u, static_cast<uint32_t>(static_cast<float>(h) * k + 0.5f))};
}

struct Viewport {
    float x;
    float y;
    float w;
    float h;
};

// Where present.cpp puts a source of srcW x srcH inside a target of dstW x dstH: the largest
// aspect-preserving fit, centred. Any unit works for the target as long as both axes use the
// same one (window points or pixels).
inline Viewport letterbox(float srcW, float srcH, float dstW, float dstH) {
    if (!(srcW > 0.0f) || !(srcH > 0.0f) || !(dstW > 0.0f) || !(dstH > 0.0f)) {
        return {0.0f, 0.0f, 0.0f, 0.0f};
    }
    const float scale = std::min(dstW / srcW, dstH / srcH);
    const float w = srcW * scale;
    const float h = srcH * scale;
    return {(dstW - w) * 0.5f, (dstH - h) * 0.5f, w, h};
}

// A point in the target (e.g. a mouse position in window points) as normalised coordinates on
// the source picture, 0..1 across what is actually visible. Returns false for points in the
// black bars; u/v are still written, clamped to the picture, so a drag that leaves it can end
// at its edge.
inline bool target_to_source(
    float x, float y, float srcW, float srcH, float dstW, float dstH, float& u, float& v) {
    const Viewport vp = letterbox(srcW, srcH, dstW, dstH);
    if (!(vp.w > 0.0f) || !(vp.h > 0.0f)) {
        u = v = 0.0f;
        return false;
    }
    const float rawU = (x - vp.x) / vp.w;
    const float rawV = (y - vp.y) / vp.h;
    u = std::clamp(rawU, 0.0f, 1.0f);
    v = std::clamp(rawV, 0.0f, 1.0f);
    // A hair of tolerance: a click on the picture's very edge must not fall off it to rounding.
    constexpr float kEdge = 1e-4f;
    return rawU >= -kEdge && rawU <= 1.0f + kEdge && rawV >= -kEdge && rawV <= 1.0f + kEdge;
}

}  // namespace dsc::layout
