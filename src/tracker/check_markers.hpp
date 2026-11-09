#pragma once

// What the companion's maps draw for randomizer checks, whichever tracker mod they come from:
// TPTracker (with reachability, tptracker_api.h) or the Dusklight Item Tracker (positions only;
// collected is read from the save). Pure, so tests/ checks the mapping.

#include "tptracker_data.hpp"

#include <climits>
#include <filesystem>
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

// ApCheckStatus (ap_checks_api.h) -> MarkerState. Not connected / not built yet reads as open
// with reachability unknown, like the Item Tracker's.
inline MarkerState marker_state_from_ap(uint8_t status) {
    switch (status) {
    case 0:
        return MarkerState::Inaccessible;
    case 3:
    case 4:
        return MarkerState::Done;
    default:
        return MarkerState::Accessible;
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

// TPTracker's own check data (tptracker_data.hpp) for a stage, read once from its bundle in the
// mods folder; nullptr when it is not installed or the stage has none. (tptracker_source.cpp)
const std::vector<TpCheck>* tptracker_data_checks(const char* stage);

// TPTracker's name for the area a stage is ("F_SP108" -> "Faron Woods"); the stage name itself when
// it has none. (tptracker_source.cpp)
const char* tptracker_stage_label(const char* stage);

// The Archipelago mod's status for the check called `name` (a TPTracker data check). False when
// that mod is not installed (or does not export the service) or has no such check in the slot.
// Game thread. (tptracker_source.cpp)
bool ap_check_state(const char* name, MarkerState& out);

// Follows the loaded save slot, so the checks shown are the ones that slot's randomizer seed
// uses. Call once at startup. (tptracker_source.cpp)
void observe_loaded_slot();

// Queues TPTracker's collection guide (its res/check_guides.json) for the guide reader by writing
// it to <guidesRoot>/import as a page; a no-op once queued or archived, or without TPTracker.
// (tptracker_source.cpp)
void export_check_guide(const std::filesystem::path& guidesRoot);

}  // namespace dsc::tracker
