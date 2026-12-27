// The companion map's geometry: it fills the window in any shape, and zoom, pan limits and room
// changes behave (src/map_view.hpp).

#include "map_view.hpp"

#include <gtest/gtest.h>

using namespace dsc::mapview;

namespace {

// The world a w x h window shows at a scale.
struct Span {
    float x;
    float z;
};
Span visible(float w, float h, float cmPerPx) {
    return {w * cmPerPx, h * cmPerPx};
}

TEST(MapView, TextureHasTheWindowsShapeAndResolution) {
    // Map window of a 2560x720 screen (1593x448 canvas, 1.607 px per unit).
    const TexSize t = tex_size(1200.0f, 360.0f, 180.0f, 1.607f);
    EXPECT_NEAR((float)t.logicalW / t.logicalH, 1200.0f / 360.0f, 0.03f);
    EXPECT_EQ(t.pixelW, 1928);
    EXPECT_EQ(t.pixelH, 579);
}

TEST(MapView, LogicalSizesAreOdd) {
    for (float w = 100.0f; w < 1500.0f; w += 37.0f) {
        const TexSize t = tex_size(w, 360.0f, 448.0f, 1.0f);
        EXPECT_EQ(t.logicalW % 2, 1);
        EXPECT_EQ(t.logicalH % 2, 1);
    }
}

TEST(MapView, HugeWindowKeepsItsShapeWithinTheTextureLimit) {
    const TexSize t = tex_size(3000.0f, 1000.0f, 448.0f, 4.0f);
    EXPECT_EQ(t.pixelW, kMaxPixels);
    EXPECT_NEAR((float)t.pixelW / t.pixelH, 3.0f, 0.01f);
}

TEST(MapView, NoWindowMeansNoTexture) {
    EXPECT_EQ(tex_size(0.0f, 360.0f, 448.0f, 1.0f).pixelW, 0);
    EXPECT_EQ(tex_size(100.0f, 360.0f, 448.0f, 0.0f).pixelW, 0);
}

TEST(MapView, WholeRoomIsVisibleInEveryWindowShape) {
    const Bounds room{-4000.0f, -1000.0f, 6000.0f, 5000.0f};
    const float shapes[][2] = {{1200.0f, 340.0f}, {400.0f, 340.0f}, {300.0f, 900.0f}};
    for (const auto& s : shapes) {
        const Span v = visible(s[0], s[1], fit_cm_per_px(room, s[0], s[1], 0.92f));
        EXPECT_GT(v.x, room.maxX - room.minX);
        EXPECT_GT(v.z, room.maxZ - room.minZ);
    }
}

TEST(MapView, ZoomsOutToTheWholeStageButNotBeyond) {
    const Bounds room{0.0f, 0.0f, 1000.0f, 1000.0f};
    const Bounds stage{0.0f, 0.0f, 8000.0f, 4000.0f};
    const float roomFit = fit_cm_per_px(room, 800.0f, 400.0f, 1.0f);
    const float stageFit = fit_cm_per_px(stage, 800.0f, 400.0f, 1.0f);
    EXPECT_FLOAT_EQ(roomFit / min_zoom(roomFit, stageFit), stageFit);
    EXPECT_FLOAT_EQ(min_zoom(stageFit, stageFit), 1.0f);
    EXPECT_FLOAT_EQ(min_zoom(0.0f, stageFit), 1.0f);
}

TEST(MapView, ZoomKeepsThePointUnderTheFinger) {
    const float focus = 150.0f;
    const float centre = 500.0f;
    const float under = centre + focus * 20.0f;
    const float after = centre + zoom_shift(focus, 20.0f, 8.0f);
    EXPECT_FLOAT_EQ(after + focus * 8.0f, under);
}

TEST(MapView, PanReachesEveryEdgeOfTheStage) {
    EXPECT_FLOAT_EQ(clamp_offset(1e9f, 200.0f, -1000.0f, 5000.0f), 4800.0f);
    EXPECT_FLOAT_EQ(clamp_offset(-1e9f, 200.0f, -1000.0f, 5000.0f), -1200.0f);
    EXPECT_FLOAT_EQ(clamp_offset(0.0f, 9000.0f, -1000.0f, 5000.0f), 0.0f);  // home off the stage
}

TEST(MapView, MovedViewStaysPutWhenTheRoomChanges) {
    const Offset o = rehome({300.0f, -200.0f, 2.0f}, 1000.0f, 1000.0f, 10.0f, 4000.0f, 0.0f, 25.0f);
    EXPECT_FLOAT_EQ(4000.0f + o.x, 1300.0f);
    EXPECT_FLOAT_EQ(0.0f + o.z, 800.0f);
    EXPECT_FLOAT_EQ(25.0f / o.zoom, 10.0f / 2.0f);
}

}  // namespace
