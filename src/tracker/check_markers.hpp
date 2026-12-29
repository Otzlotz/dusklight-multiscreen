#pragma once

// What the companion's maps draw for randomizer checks, whichever tracker mod they come from:
// TPTracker's service (tptracker_api.h) or data with this mod's or Archipelago's logic, or the
// Dusklight Item Tracker (positions only; collected is read from the save). The mappings and the
// grouping are pure, so tests/ checks them.

#include "rando_logic.hpp"
#include "tptracker_data.hpp"

#include <climits>
#include <filesystem>
#include <cstdint>
#include <string>
#include <vector>

namespace dsc::tracker {

// PopTracker's reading of a map: green, yellow, red, and small and grey once done.
enum class MarkerState : uint8_t {
    Accessible,    // green: in logic now
    OutOfLogic,    // yellow: can be reached, but the seed's logic does not expect it yet
    Unknown,       // light grey: open, and nothing says whether it can be reached
    Inaccessible,  // red: not reachable with the current items and settings
    Done,          // small and dark: collected (or its Archipelago owner has finished)
};
inline constexpr int kMarkerStates = 5;

struct MapMarker {
    float x = 0.0f;  // map coordinates
    float z = 0.0f;
    int floor = INT_MIN;  // INT_MIN: no floor, shown on any
    MarkerState state = MarkerState::Unknown;
    std::string name;  // the randomizer's check name; empty when the source has none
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

// What the logic evaluator says about a check that is still open.
inline MarkerState marker_state_from_reach(Reach r) {
    switch (r) {
    case Reach::Yes:
        return MarkerState::Accessible;
    case Reach::Tricks:
        return MarkerState::OutOfLogic;
    case Reach::No:
        return MarkerState::Inaccessible;
    default:
        return MarkerState::Unknown;
    }
}

// ApCheckState (ap_tracker_api.h) -> MarkerState. That mod only answers in logic or not, so `own`,
// this mod's evaluation for the same seed, tells which of the "not yet" ones can be had with a
// trick, and stands in while the Archipelago logic is still being built.
inline MarkerState marker_state_from_ap(uint32_t state, Reach own) {
    switch (state) {
    case 1:
        return own == Reach::Tricks || own == Reach::Yes ? MarkerState::OutOfLogic
                                                         : MarkerState::Inaccessible;
    case 2:
        return MarkerState::Accessible;
    case 3:
    case 4:
        return MarkerState::Done;
    default:
        return marker_state_from_reach(own);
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
    case MarkerState::OutOfLogic:
        return 3;
    default:
        return 4;
    }
}

// Checks at one spot of the map (everything inside a cave sits at its entrance) share a marker.
struct MarkerGroup {
    float x = 0.0f;
    float z = 0.0f;
    int counts[kMarkerStates] = {};
    std::vector<int> members;  // indices into the markers

    // The most reachable state of the spot, and the least reachable one that is still open: a
    // marker shows both, split, when they differ. Done only when all of it is.
    MarkerState best() const {
        for (const MarkerState s : {MarkerState::Accessible, MarkerState::OutOfLogic,
                 MarkerState::Unknown, MarkerState::Inaccessible})
        {
            if (counts[static_cast<int>(s)] > 0) {
                return s;
            }
        }
        return MarkerState::Done;
    }
    MarkerState worst() const {
        for (const MarkerState s : {MarkerState::Inaccessible, MarkerState::Unknown,
                 MarkerState::OutOfLogic, MarkerState::Accessible})
        {
            if (counts[static_cast<int>(s)] > 0) {
                return s;
            }
        }
        return MarkerState::Done;
    }
    int open() const {
        int n = 0;
        for (int i = 0; i < kMarkerStates; i++) {
            n += i == static_cast<int>(MarkerState::Done) ? 0 : counts[i];
        }
        return n;
    }
};

// Groups the markers shown on `floor` (INT_MIN: all of them), in draw order.
std::vector<MarkerGroup> group_markers(const std::vector<MapMarker>& markers, int floor);

// TPTracker's checks for a stage, as markers. False when TPTracker (or its service) is not there,
// so the caller falls back to the Item Tracker. Game thread. (tptracker_source.cpp)
bool tptracker_markers(const char* stage, std::vector<MapMarker>& out);

// TPTracker's own check data (tptracker_data.hpp) for a stage, read once from its bundle in the
// mods folder; nullptr when it is not installed or the stage has none. (tptracker_source.cpp)
const std::vector<TpCheck>* tptracker_data_checks(const char* stage);

// TPTracker's name for the area a stage is ("F_SP108" -> "Faron Woods"); the stage name itself when
// it has none. (tptracker_source.cpp)
const char* tptracker_stage_label(const char* stage);

// The dungeons' entrances from TPTracker's bundle; empty without it. (tptracker_source.cpp)
const std::vector<TpTemple>& tptracker_temples();

// The state of one of TPTracker's data checks; `collected` is what the save says. While an
// Archipelago save is played its room's tracker answers, otherwise this mod's logic. False when
// the check is not part of the seed or room and should not be shown. (tptracker_source.cpp)
bool check_state(const TpCheck& check, bool collected, MarkerState& out);

// What the player has, for the logic; solved again only when it changed. (tptracker_source.cpp)
void set_inventory(Inventory items);

// Reads the inventory out of the save now and then and hands it to set_inventory. Game thread, once
// per frame. (check_inventory.cpp)
void update_inventory();

// Follows the loaded save slot, so the checks shown are the ones that slot's randomizer seed
// uses. Call once at startup. (tptracker_source.cpp)
void observe_loaded_slot();

// Queues TPTracker's collection guide (its res/check_guides.json) for the guide reader by writing
// it to <guidesRoot>/import as a page; a no-op once queued or archived, or without TPTracker.
// (tptracker_source.cpp)
void export_check_guide(const std::filesystem::path& guidesRoot);

}  // namespace dsc::tracker
