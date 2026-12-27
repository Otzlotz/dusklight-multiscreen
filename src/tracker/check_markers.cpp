#include "check_markers.hpp"

#include <algorithm>

namespace dsc::tracker {

std::vector<MarkerGroup> group_markers(const std::vector<MapMarker>& markers, int floor) {
    std::vector<MarkerGroup> groups;
    for (size_t i = 0; i < markers.size(); i++) {
        const MapMarker& m = markers[i];
        if (floor != INT_MIN && m.floor != INT_MIN && m.floor != floor) {
            continue;
        }
        const auto at = std::find_if(groups.begin(), groups.end(), [&](const MarkerGroup& g) {
            return g.x == m.x && g.z == m.z;  // the same entrance, not merely close
        });
        MarkerGroup& g = at == groups.end() ? groups.emplace_back() : *at;
        g.x = m.x;
        g.z = m.z;
        g.counts[static_cast<int>(m.state)]++;
        g.members.push_back(static_cast<int>(i));
    }
    std::stable_sort(groups.begin(), groups.end(), [](const MarkerGroup& a, const MarkerGroup& b) {
        return marker_draw_rank(a.best()) < marker_draw_rank(b.best());
    });
    return groups;
}

}  // namespace dsc::tracker
