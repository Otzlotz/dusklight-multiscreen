// Canvas size, letterbox fit and touch mapping (src/canvas_layout.hpp).
//
// Drawing and touch share these functions. The failure they guard against is quiet: when the
// dashboard is letterboxed into a window of another shape, a touch mapped across the whole
// window lands short of where the button is drawn, by more the further it is from the centre.
// Nothing crashes; buttons near the edges just stop working on some monitors.

#include "canvas_layout.hpp"

#include <gtest/gtest.h>

namespace {

using dsc::layout::aux_canvas;
using dsc::layout::letterbox;
using dsc::layout::target_to_source;

constexpr uint32_t kFbW = 608;  // the game's framebuffer on PC
constexpr uint32_t kFbH = 448;

TEST(AuxCanvas, WidescreenWindowRendersNatively) {
    const auto c = aux_canvas(1280, 720, kFbW, kFbH);
    EXPECT_EQ(c.canvasH, 448u);
    EXPECT_EQ(c.canvasW, 796u);  // 448 * 16/9
    EXPECT_EQ(c.texW, 1280u);
    EXPECT_EQ(c.texH, 720u);
}

TEST(AuxCanvas, ThorPanel) {
    // The AYN Thor's 8:7 bottom screen, where the layout was designed.
    const auto c = aux_canvas(1240, 1080, kFbW, kFbH);
    EXPECT_EQ(c.canvasW, 514u);
    EXPECT_EQ(c.texW, 1240u);
    EXPECT_EQ(c.texH, 1080u);
}

TEST(AuxCanvas, UltrawideClampsTheCanvas) {
    // 3440x1440: aspect 2.39 asks for a 1070-unit canvas, clamped to 1024; above 2048 px the
    // texture is 2x the canvas, so the picture is narrower than the window.
    const auto c = aux_canvas(3440, 1440, kFbW, kFbH);
    EXPECT_EQ(c.canvasW, 1024u);
    EXPECT_EQ(c.texW, 2048u);
    EXPECT_EQ(c.texH, 896u);
}

TEST(AuxCanvas, PortraitClampsTheCanvas) {
    const auto c = aux_canvas(1080, 1920, kFbW, kFbH);
    EXPECT_EQ(c.canvasW, 320u);
    EXPECT_EQ(c.texW, 1080u);  // native: within 320..2048
    EXPECT_EQ(c.texH, 1920u);
}

TEST(AuxCanvas, UnknownSurfaceFallsBackToTheFramebufferAspect) {
    const auto c = aux_canvas(0, 0, kFbW, kFbH);
    EXPECT_EQ(c.canvasW, 608u);
    EXPECT_EQ(c.canvasH, 448u);
    EXPECT_EQ(c.texW, 1216u);
    EXPECT_EQ(c.texH, 896u);
}

using dsc::layout::aux_canvas_expanding;

TEST(AuxCanvasExpanding, BiggerWindowMoreRoomSameElementSize) {
    // At 1.6 px per unit, a 1280x720 window gets 800x450 units and a 1920x1080 one 1200x675:
    // the layout grows, the pixels per unit (element size) stay the same.
    const auto small = aux_canvas_expanding(1280, 720, kFbW, kFbH, 1.6f);
    EXPECT_EQ(small.canvasW, 800u);
    EXPECT_EQ(small.canvasH, 450u);
    const auto big = aux_canvas_expanding(1920, 1080, kFbW, kFbH, 1.6f);
    EXPECT_EQ(big.canvasW, 1200u);
    EXPECT_EQ(big.canvasH, 675u);
    EXPECT_EQ(big.texW, 1920u);  // native resolution
    EXPECT_EQ(big.texH, 1080u);
}

TEST(AuxCanvasExpanding, NeverSmallerThanTheLayoutNeeds) {
    // 600 px tall at 1.6 px/unit would be 375 units; the layout needs 448, so units shrink.
    const auto c = aux_canvas_expanding(2400, 600, kFbW, kFbH, 1.6f);
    EXPECT_EQ(c.canvasH, 448u);
    EXPECT_EQ(c.canvasW, 1792u);
    // A narrow window keeps the minimum width.
    const auto narrow = aux_canvas_expanding(400, 1600, kFbW, kFbH, 1.6f);
    EXPECT_GE(narrow.canvasW, dsc::layout::kMinCanvasW);
    EXPECT_GE(narrow.canvasH, kFbH);
}

TEST(AuxCanvasExpanding, PictureHasTheWindowsShapeSoNoBars) {
    const uint32_t sizes[][2] = {{1280, 720}, {3440, 1440}, {1080, 1920}, {2400, 600},
        {5120, 1440}, {800, 800}};
    for (const auto& size : sizes) {
        const auto c = aux_canvas_expanding(size[0], size[1], kFbW, kFbH, 1.6f);
        const float picture = static_cast<float>(c.texW) / static_cast<float>(c.texH);
        const float window = static_cast<float>(size[0]) / static_cast<float>(size[1]);
        EXPECT_NEAR(picture, window, 0.002f) << size[0] << "x" << size[1];
        const float canvas = static_cast<float>(c.canvasW) / static_cast<float>(c.canvasH);
        EXPECT_NEAR(canvas, window, 0.01f) << size[0] << "x" << size[1];
    }
}

TEST(AuxCanvasExpanding, HugeWindowsRenderCapped) {
    const auto c = aux_canvas_expanding(7680, 2160, kFbW, kFbH, 1.6f);
    EXPECT_EQ(c.texW, dsc::layout::kMaxExpandedTex);
    EXPECT_EQ(c.texH, 1152u);
}

TEST(AuxCanvasExpanding, ZeroUnitSizeMeansTheClassicCanvas) {
    const auto a = aux_canvas_expanding(1280, 720, kFbW, kFbH, 0.0f);
    const auto b = aux_canvas(1280, 720, kFbW, kFbH);
    EXPECT_EQ(a.canvasW, b.canvasW);
    EXPECT_EQ(a.canvasH, b.canvasH);
}

TEST(Letterbox, PillarboxesAWiderTarget) {
    const auto vp = letterbox(2048, 896, 2400, 600);
    EXPECT_FLOAT_EQ(vp.h, 600.0f);
    EXPECT_NEAR(vp.w, 1371.43f, 0.01f);
    EXPECT_NEAR(vp.x, 514.29f, 0.01f);
    EXPECT_FLOAT_EQ(vp.y, 0.0f);
}

TEST(Letterbox, DegenerateSizesGiveNothing) {
    const auto vp = letterbox(0, 896, 2400, 600);
    EXPECT_EQ(vp.w, 0.0f);
    EXPECT_EQ(vp.h, 0.0f);
}

TEST(TargetToSource, ThePillarboxCaseFromTheBugReport) {
    // A click drawn at 75% across the picture must map to 0.75, not to its position across the
    // whole window (which was 0.643 before the fix).
    const auto vp = letterbox(2048, 896, 2400, 600);
    float u = 0, v = 0;
    ASSERT_TRUE(target_to_source(vp.x + 0.75f * vp.w, vp.y + 0.25f * vp.h, 2048, 896, 2400, 600,
        u, v));
    EXPECT_NEAR(u, 0.75f, 1e-4f);
    EXPECT_NEAR(v, 0.25f, 1e-4f);
}

TEST(TargetToSource, BarsAreNotOnThePicture) {
    float u = 0, v = 0;
    EXPECT_FALSE(target_to_source(100, 300, 2048, 896, 2400, 600, u, v));
    EXPECT_EQ(u, 0.0f);  // clamped to the picture's left edge
    EXPECT_FALSE(target_to_source(2350, 300, 2048, 896, 2400, 600, u, v));
    EXPECT_EQ(u, 1.0f);
}

TEST(TargetToSource, UnitsDoNotMatterOnlyTheShape) {
    // Mouse positions are in window points, the picture size in pixels; a HiDPI window at 2x
    // must map identically.
    float u1 = 0, v1 = 0, u2 = 0, v2 = 0;
    target_to_source(900, 200, 2048, 896, 1200, 300, u1, v1);
    target_to_source(1800, 400, 2048, 896, 2400, 600, u2, v2);
    EXPECT_FLOAT_EQ(u1, u2);
    EXPECT_FLOAT_EQ(v1, v2);
}

// Every window shape the dashboard might be put on: a point drawn at (u, v) of the picture, and
// clicked where it is drawn, must come back as (u, v).
TEST(TargetToSource, RoundTripsForEveryWindowShape) {
    const uint32_t sizes[][2] = {{640, 480}, {800, 800}, {1280, 720}, {1240, 1080},
        {1920, 1080}, {2560, 1080}, {2560, 1440}, {3440, 1440}, {3840, 2160}, {5120, 1440},
        {1080, 1920}, {600, 2000}, {2400, 600}, {320, 320}};
    const float points[][2] = {{0.0f, 0.0f}, {0.5f, 0.5f}, {0.95f, 0.05f}, {0.1f, 0.9f},
        {1.0f, 1.0f}};
    for (const auto& size : sizes) {
        const auto c = aux_canvas(size[0], size[1], kFbW, kFbH);
        const float winW = static_cast<float>(size[0]);
        const float winH = static_cast<float>(size[1]);
        const auto vp = letterbox(static_cast<float>(c.texW), static_cast<float>(c.texH), winW,
            winH);
        for (const auto& p : points) {
            float u = -1, v = -1;
            const bool on = target_to_source(vp.x + p[0] * vp.w, vp.y + p[1] * vp.h,
                static_cast<float>(c.texW), static_cast<float>(c.texH), winW, winH, u, v);
            EXPECT_TRUE(on) << size[0] << "x" << size[1];
            EXPECT_NEAR(u, p[0], 1e-4f) << size[0] << "x" << size[1];
            EXPECT_NEAR(v, p[1], 1e-4f) << size[0] << "x" << size[1];
        }
    }
}

}  // namespace

TEST(ShrinkToFit, KeepsTheShapeAndNeverEnlarges) {
    const auto size = [](uint32_t w, uint32_t h) {
        const auto s = dsc::layout::shrink_to_fit(w, h, 2560);
        return std::pair{s.w, s.h};
    };
    EXPECT_EQ(size(2560, 720), (std::pair{2560u, 720u}));
    EXPECT_EQ(size(1280, 800), (std::pair{1280u, 800u}));
    EXPECT_EQ(size(3840, 2160), (std::pair{2560u, 1440u}));
    EXPECT_EQ(size(2160, 3840), (std::pair{1440u, 2560u}));
}
