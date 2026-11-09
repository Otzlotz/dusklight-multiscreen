#pragma once

#include "tracker_protocol.hpp"

#include <vector>

// Fetches the Dusklight Item Tracker's check places (tracker_protocol.hpp) over a loopback TCP
// stream (NetService), so the companion's maps can show the randomizer's checks.
//
// Polite by design: one request at a time, a few seconds apart, only while enabled, and only
// until the tracker reports it has finished reading the game files; after that the places are
// kept (they never change during a session). If the tracker is not installed the connection is
// simply refused and retried slowly; nothing is shown.
namespace dsc::tracker {

// Game thread, once per frame from mod_update.
void update();
void shutdown();

// The Mods-panel switch and the tracker's port (it is configurable there too).
void set_enabled(bool enabled);
void set_port(int port);
bool enabled();

// True once the places have been received from a running tracker.
bool available();

// The checks of a stage, or nullptr when unknown / none.
const std::vector<CheckPlace>* places_for(const char* stage);

}  // namespace dsc::tracker
