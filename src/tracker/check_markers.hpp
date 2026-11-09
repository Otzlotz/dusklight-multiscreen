#pragma once

// What the companion's maps draw for randomizer checks, whichever tracker mod they come from:
// TPTracker (with reachability, tptracker_api.h) or the Dusklight Item Tracker (positions only;
// collected is read from the save). Pure, so tests/ checks the mapping.

#include <climits>
#include <cstdint>
#include <vector>

namespace dsc::tracker {

enum class MarkerState : uint8_t {
    Accessible,    // reachable now (TPTracker), or open with reachability unknown (Item Tracker)
    Unknown,       // TPTracker's logic cannot tell
    Inaccessible,  // not reachable with the current items and settings
    Done,          // collected
};

struct MapMarker {
    float x = 0.0f;  // map coordinates
    float z = 0.0f;
    int floor = INT_MIN;  // INT_MIN: no floor, shown on any
    MarkerState state = MarkerState::Accessible;
};

// TpTrackerCheckStatus -> MarkerState; anything newer than this header knows reads as Unknown.
inline MarkerState marker_state_from_tptracker(uint8_t status) {
    switch (status) {
    case 0:
        return MarkerState::Inaccessible;
    case 1:
        return MarkerState::Accessible;
    case 3:
        return MarkerState::Done;
    default:
        return MarkerState::Unknown;
    }
}

// Draw order: least important first, so reachable checks end up on top where markers overlap.
inline int marker_draw_rank(MarkerState s) {
    switch (s) {
    case MarkerState::Done:
        return 0;
    case MarkerState::Inaccessible:
        return 1;
    case MarkerState::Unknown:
        return 2;
    default:
        return 3;
    }
}

// TPTracker's checks for a stage, as markers. False when TPTracker (or its service) is not there,
// so the caller falls back to the Item Tracker. Game thread. (tptracker_source.cpp)
bool tptracker_markers(const char* stage, std::vector<MapMarker>& out);

}  // namespace dsc::tracker
