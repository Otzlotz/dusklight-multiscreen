# Proposal: a checks service in TPTracker

**For:** TPTracker (mikey022, `com.mikey022.tp_randomizer_tracker`,
[github.com/mtrevor2/TP_Tracker](https://github.com/mtrevor2/TP_Tracker))
**From:** the Dual Screen Companion (`dev.siggemckvack.dualscreen_companion`), which shows the
game's map on a second screen.

TPTracker already knows, for every check, where it is on the map and whether it can be reached
with the current items and seed settings. This proposal is a small, versioned service so other
mods can read that answer, starting with the companion, which would mark the checks on its
second-screen map the way TPTracker marks them on the pause map. TPTracker keeps all of its logic
and rendering; it only answers "which checks are on this stage's map, where, and in what state".

The companion already imports the service as **optional** and uses it as soon as it exists.
Until then it falls back to positions from the Dusklight Item Tracker without reachability, or
shows nothing. Nothing changes for TPTracker users who do not have the companion.

## The interface

[`src/tracker/tptracker_api.h`](../../src/tracker/tptracker_api.h) in this repository, placed in
the public domain (CC0) so it can be copied into TPTracker unchanged:

- `TPTRACKER_CHECKS_SERVICE_ID` = `com.mikey022.tp_randomizer_tracker.checks`, version 1.0.
- `revision(ctx)`: a counter TPTracker bumps whenever a status or position may have changed.
- `stage_checks(ctx, stage, out, capacity, out_count)`: the checks TPTracker would mark on that
  stage's map, after its own filters (hint signs, hidden categories) but **including obtained
  ones**. Each has a name, its position in the map's coordinates (`map_x`, `map_z`), the map floor
  (or `INT32_MIN`), and a status: inaccessible, accessible, unknown or obtained. Calling it with
  `capacity` 0 returns just the count.

Positions and floors are the ones TPTracker already computes for its own markers
(`dMapInfo_n::correctionOriginPos` and `dMapInfo_c::calcFloorNo`, see `map.cpp`).

## Provider sketch

A starting point written against TPTracker's structures as of 0.4.53 (`Model`, the catalogue's
map positions). Names may need adjusting; the logic is the part that matters. Also placed in the
public domain.

```cpp
// tptracker_service.cpp (in TPTracker)
#include "tptracker_api.h"
#include "model.hpp"
#include "map_positions.hpp"

namespace {

uint32_t g_revision = 1;              // bump in the places the map markers are invalidated
std::vector<std::string> g_names;     // keeps the names alive until the next call

uint8_t status_of(const tracker::Model& state, const std::string& name) {
    if (state.obtained.contains(name) || state.skipped.contains(name)) {
        return TPTRACKER_CHECK_OBTAINED;
    }
    const auto it = state.accessible.find(name);
    if (it == state.accessible.end()) return TPTRACKER_CHECK_UNKNOWN;
    switch (it->second) {
    case tracker::Truth::yes: return TPTRACKER_CHECK_ACCESSIBLE;
    case tracker::Truth::no: return TPTRACKER_CHECK_INACCESSIBLE;
    default: return TPTRACKER_CHECK_UNKNOWN;
    }
}

uint32_t revision(ModContext*) { return g_revision; }

ModResult stage_checks(ModContext*, const char* stage, TpTrackerCheck* out, uint32_t capacity,
                       uint32_t* outCount) {
    if (stage == nullptr || outCount == nullptr) return MOD_INVALID_ARGUMENT;
    const tracker::Model* state = /* TPTracker's current model, or nullptr without a seed */;
    if (state == nullptr) return MOD_UNAVAILABLE;
    g_names.clear();
    uint32_t n = 0;
    // For each check TPTracker would draw on `stage`'s map (the same loop and filters as the
    // map markers, with obtained checks kept):
    //   Position p = ...;                                   // stage, room, x, y, z
    //   BE(Vec) pos = Vec{p.x, p.y, p.z};
    //   dMapInfo_n::correctionOriginPos(static_cast<s8>(p.room), &pos);
    //   const int floor = dungeon ? dMapInfo_c::calcFloorNo(p.y, true, p.room) : INT32_MIN;
    //   if (n < capacity && out != nullptr) {
    //       g_names.push_back(name);
    //       out[n].name = g_names.back().c_str();
    //       out[n].map_x = pos.x;
    //       out[n].map_z = pos.z;
    //       out[n].floor = floor;
    //       out[n].status = status_of(*state, name);
    //   }
    //   n++;
    *outCount = n;
    return MOD_OK;
}

constexpr TpTrackerChecksService g_checksService{
    .header = SERVICE_HEADER(TpTrackerChecksService, TPTRACKER_CHECKS_SERVICE_MAJOR,
                             TPTRACKER_CHECKS_SERVICE_MINOR),
    .revision = revision,
    .stage_checks = stage_checks,
};

}  // namespace

EXPORT_SERVICE(g_checksService);
```

Notes for the provider:

- `g_names.push_back` can reallocate; reserve `capacity` first, or keep the names somewhere
  stable (the strings only need to live until the next `stage_checks` call).
- Everything runs on the game thread, like TPTracker's own map drawing.
- Within major version 1, fields and functions are only ever appended; `struct_size` on both
  sides lets each tell what the other knows.

## On the companion's side

- `src/tracker/tptracker_source.cpp` reads the service and turns entries into map markers.
- `src/companion/companion_pages.cpp` (`currentStageMarkers`, `drawTrackerChecks`) draws them:
  gold for reachable, pale gold for unknown, dark grey for not reachable yet, small grey for
  obtained.
- `tests/desktop_host` runs the consumer against a stand-in service (three checks, three states).
