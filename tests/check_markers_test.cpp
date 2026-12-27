// Marker states for randomizer checks (src/tracker/check_markers.hpp).

#include "tracker/check_markers.hpp"

#include <gtest/gtest.h>

namespace {

using dsc::tracker::group_markers;
using dsc::tracker::MapMarker;
using dsc::tracker::marker_draw_rank;
using dsc::tracker::marker_state_from_ap;
using dsc::tracker::marker_state_from_reach;
using dsc::tracker::marker_state_from_tptracker;
using dsc::tracker::MarkerState;
using dsc::tracker::Reach;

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
    EXPECT_LT(marker_draw_rank(MarkerState::Unknown), marker_draw_rank(MarkerState::OutOfLogic));
    EXPECT_LT(
        marker_draw_rank(MarkerState::OutOfLogic), marker_draw_rank(MarkerState::Accessible));
}

TEST(CheckMarkers, LogicAsColours) {
    EXPECT_EQ(marker_state_from_reach(Reach::Yes), MarkerState::Accessible);
    EXPECT_EQ(marker_state_from_reach(Reach::Tricks), MarkerState::OutOfLogic);
    EXPECT_EQ(marker_state_from_reach(Reach::No), MarkerState::Inaccessible);
    EXPECT_EQ(marker_state_from_reach(Reach::Unknown), MarkerState::Unknown);
}

TEST(CheckMarkers, ArchipelagoAnswersFirst) {
    // Not yet, in logic, done, not needed: whatever this mod's logic says.
    EXPECT_EQ(marker_state_from_ap(1, Reach::No), MarkerState::Inaccessible);
    EXPECT_EQ(marker_state_from_ap(2, Reach::No), MarkerState::Accessible);
    EXPECT_EQ(marker_state_from_ap(3, Reach::Yes), MarkerState::Done);
    EXPECT_EQ(marker_state_from_ap(4, Reach::Yes), MarkerState::Done);
    // Its "not yet" is yellow where a trick would do.
    EXPECT_EQ(marker_state_from_ap(1, Reach::Tricks), MarkerState::OutOfLogic);
    // Not known there (yet): this mod's own answer.
    EXPECT_EQ(marker_state_from_ap(0, Reach::Yes), MarkerState::Accessible);
    EXPECT_EQ(marker_state_from_ap(9, Reach::Unknown), MarkerState::Unknown);
}

MapMarker marker(float x, int floor, MarkerState state) {
    MapMarker m;
    m.x = x;
    m.floor = floor;
    m.state = state;
    return m;
}

TEST(CheckMarkers, ChecksAtOneSpotShareAMarker) {
    const std::vector<MapMarker> markers = {marker(5, INT_MIN, MarkerState::Accessible),
        marker(1, INT_MIN, MarkerState::Done), marker(5, INT_MIN, MarkerState::Inaccessible),
        marker(5, INT_MIN, MarkerState::Done), marker(1, INT_MIN, MarkerState::Done)};
    const auto groups = group_markers(markers, INT_MIN);
    ASSERT_EQ(groups.size(), 2u);
    EXPECT_EQ(groups[0].best(), MarkerState::Done);  // drawn first
    EXPECT_EQ(groups[0].open(), 0);
    EXPECT_EQ(groups[1].best(), MarkerState::Accessible);
    EXPECT_EQ(groups[1].worst(), MarkerState::Inaccessible);
    EXPECT_EQ(groups[1].open(), 2);
    EXPECT_EQ(groups[1].members, (std::vector<int>{0, 2, 3}));
}

TEST(CheckMarkers, OnlyTheShownFloor) {
    const std::vector<MapMarker> markers = {marker(1, 0, MarkerState::Accessible),
        marker(2, 1, MarkerState::Accessible), marker(3, INT_MIN, MarkerState::Accessible)};
    EXPECT_EQ(group_markers(markers, 1).size(), 2u);
    EXPECT_EQ(group_markers(markers, INT_MIN).size(), 3u);
}

}  // namespace
