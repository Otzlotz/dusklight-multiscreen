// FingerGestures (src/touch_input.hpp): raw fingers -> the companion's pointer and pinch.
#include "touch_input.hpp"

#include <gtest/gtest.h>

using dsc::input::FingerGestures;
using dsc::input::TouchEvent;
namespace in = dsc::input;

namespace {

std::vector<int> actions(const std::vector<TouchEvent>& events) {
    std::vector<int> out;
    for (const TouchEvent& e : events) {
        out.push_back(e.action);
    }
    return out;
}

}  // namespace

TEST(FingerGestures, OneFingerIsATapOrADrag) {
    FingerGestures g;
    std::vector<TouchEvent> out;
    g.down(7, 0.25f, 0.5f, out);
    g.move(7, 0.3f, 0.5f, out);
    g.move(7, 0.35f, 0.5f, out);  // coalesced with the move before
    g.up(7, -1.0f, -1.0f, out);   // lifts where it last was
    ASSERT_EQ(actions(out), (std::vector<int>{in::kDown, in::kMove, in::kUp}));
    EXPECT_FLOAT_EQ(out[0].u, 0.25f);
    EXPECT_FLOAT_EQ(out[1].u, 0.35f);
    EXPECT_FLOAT_EQ(out[2].u, 0.35f);
    EXPECT_FLOAT_EQ(out[2].v, 0.5f);
    EXPECT_FALSE(g.active());
}

TEST(FingerGestures, ASecondFingerCancelsThePressAndPinches) {
    FingerGestures g;
    std::vector<TouchEvent> out;
    g.down(1, 0.4f, 0.5f, out);
    g.down(2, 0.6f, 0.5f, out);
    ASSERT_EQ(actions(out), (std::vector<int>{in::kDown, in::kCancel}));
    EXPECT_TRUE(g.pinching());
    out.clear();
    g.move(2, 0.8f, 0.5f, out);  // distance 0.2 -> 0.4: twice as far apart
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].action, in::kPinch);
    EXPECT_NEAR(out[0].notches, 2.0f, 1e-4f);
    EXPECT_NEAR(out[0].u, 0.6f, 1e-5f);  // about the fingers' middle
    EXPECT_NEAR(out[0].v, 0.5f, 1e-5f);
    g.move(1, 0.6f, 0.5f, out);  // 0.4 -> 0.2: coalesced, factors multiply back to 1
    ASSERT_EQ(out.size(), 1u);
    EXPECT_NEAR(out[0].notches, 1.0f, 1e-4f);
    out.clear();
    // Lifting one finger ends nothing visible; the other one does not become a pointer again.
    g.up(1, -1.0f, -1.0f, out);
    g.move(2, 0.9f, 0.9f, out);
    g.up(2, -1.0f, -1.0f, out);
    EXPECT_TRUE(out.empty());
    EXPECT_FALSE(g.active());
    // The next gesture starts fresh.
    g.down(3, 0.1f, 0.1f, out);
    ASSERT_EQ(actions(out), (std::vector<int>{in::kDown}));
}

TEST(FingerGestures, PinchMeasuresRealDistancesOnWidePictures) {
    FingerGestures g;
    g.set_aspect(32.0f / 9.0f);
    std::vector<TouchEvent> out;
    g.down(1, 0.5f, 0.4f, out);
    g.down(2, 0.5f, 0.6f, out);
    out.clear();
    // Vertical distance 0.2 heights; moving one finger sideways by 0.2 / (32/9) widths makes
    // the distance 0.2 * sqrt(2) heights.
    g.move(2, 0.5f + 0.2f * 9.0f / 32.0f, 0.6f, out);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_NEAR(out[0].notches, std::sqrt(2.0f), 1e-3f);
}

TEST(FingerGestures, ThirdFingerIsIgnored) {
    FingerGestures g;
    std::vector<TouchEvent> out;
    g.down(1, 0.4f, 0.5f, out);
    g.down(2, 0.6f, 0.5f, out);
    out.clear();
    g.down(3, 0.1f, 0.1f, out);
    g.move(3, 0.2f, 0.2f, out);
    g.up(3, -1.0f, -1.0f, out);
    EXPECT_TRUE(out.empty());
    EXPECT_TRUE(g.pinching());
}

TEST(FingerGestures, CancelEndsThePressWithoutARelease) {
    FingerGestures g;
    std::vector<TouchEvent> out;
    g.down(4, 0.5f, 0.5f, out);
    g.cancel(4, out);
    ASSERT_EQ(actions(out), (std::vector<int>{in::kDown, in::kCancel}));
    EXPECT_FALSE(g.active());
}

TEST(FingerGestures, CancelAllWhileHeld) {
    FingerGestures g;
    std::vector<TouchEvent> out;
    g.down(4, 0.5f, 0.5f, out);
    g.move(4, 0.6f, 0.5f, out);
    g.cancel_all(out);
    ASSERT_EQ(actions(out), (std::vector<int>{in::kDown, in::kMove, in::kCancel}));
    out.clear();
    g.up(4, -1.0f, -1.0f, out);  // the finger it forgot: nothing
    EXPECT_TRUE(out.empty());
    g.cancel_all(out);  // nothing held: nothing to cancel
    EXPECT_TRUE(out.empty());
}

TEST(FingerGestures, RepeatedDownIsAMove) {
    FingerGestures g;
    std::vector<TouchEvent> out;
    g.down(1, 0.5f, 0.5f, out);
    g.down(1, 0.6f, 0.5f, out);
    ASSERT_EQ(actions(out), (std::vector<int>{in::kDown, in::kMove}));
}
