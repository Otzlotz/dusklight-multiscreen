// Marker states for randomizer checks (src/tracker/check_markers.hpp).

#include "tracker/check_markers.hpp"

#include <gtest/gtest.h>

namespace {

using dsc::tracker::marker_draw_rank;
using dsc::tracker::marker_state_from_tptracker;
using dsc::tracker::MarkerState;

TEST(CheckMarkers, TpTrackerStatuses) {
    EXPECT_EQ(marker_state_from_tptracker(0), MarkerState::Inaccessible);
    EXPECT_EQ(marker_state_from_tptracker(1), MarkerState::Accessible);
    EXPECT_EQ(marker_state_from_tptracker(2), MarkerState::Unknown);
    EXPECT_EQ(marker_state_from_tptracker(3), MarkerState::Done);
    // A status a newer TPTracker might add must not be shown as reachable.
    EXPECT_EQ(marker_state_from_tptracker(7), MarkerState::Unknown);
}

TEST(CheckMarkers, ReachableChecksAreDrawnOnTop) {
    EXPECT_LT(marker_draw_rank(MarkerState::Done), marker_draw_rank(MarkerState::Inaccessible));
    EXPECT_LT(marker_draw_rank(MarkerState::Inaccessible), marker_draw_rank(MarkerState::Unknown));
    EXPECT_LT(marker_draw_rank(MarkerState::Unknown), marker_draw_rank(MarkerState::Accessible));
}

}  // namespace
