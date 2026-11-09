// Reads TPTracker's checks through its (proposed) service, tptracker_api.h. Imported as optional
// in mod.cpp: until TPTracker exports the service, svc_tptracker stays NULL and this reports
// "not available", so the Item Tracker path is used instead.
#include "check_markers.hpp"
#include "tptracker_api.h"

#include "mods/service.hpp"

#include <climits>

namespace dsc::tracker {

bool tptracker_markers(const char* stage, std::vector<MapMarker>& out) {
    out.clear();
    if (svc_tptracker == nullptr || stage == nullptr ||
        svc_tptracker->header.struct_size < sizeof(TpTrackerChecksService))
    {
        return false;
    }
    uint32_t count = 0;
    if (svc_tptracker->stage_checks(mod_ctx, stage, nullptr, 0, &count) != MOD_OK) {
        return false;
    }
    if (count == 0) {
        return true;  // TPTracker is there and this stage has no checks to mark
    }
    // Reused between frames: the map asks every frame.
    static std::vector<TpTrackerCheck> buf;
    buf.assign(count, TpTrackerCheck{});
    for (TpTrackerCheck& c : buf) {
        c.struct_size = sizeof(TpTrackerCheck);
    }
    uint32_t written = 0;
    if (svc_tptracker->stage_checks(mod_ctx, stage, buf.data(), count, &written) != MOD_OK) {
        return false;
    }
    if (written > count) {
        written = count;
    }
    out.reserve(written);
    for (uint32_t i = 0; i < written; i++) {
        const TpTrackerCheck& c = buf[i];
        MapMarker m;
        m.x = c.map_x;
        m.z = c.map_z;
        m.floor = c.floor == INT32_MIN ? INT_MIN : static_cast<int>(c.floor);
        m.state = marker_state_from_tptracker(c.status);
        out.push_back(m);
    }
    return true;
}

}  // namespace dsc::tracker
