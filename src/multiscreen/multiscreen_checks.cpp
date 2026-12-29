#include "dusk/multiscreen_internal.h"
#include "dusk/multiscreen_strings.h"
#include "../tracker/tracker_client.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Randomizer checks on the companion's maps, read the way PopTracker shows them: a square per
// spot, green when a check there is in logic, yellow when it can only be had with a trick the seed
// does not expect, red when it cannot be reached yet, light grey when nothing can tell, small and
// dark once everything is collected.
//
// Where the checks come from, best first:
//   - TPTracker's (proposed) service, tracker/tptracker_api.h; absent until TPTracker exports it.
//   - TPTracker's own check data, read from its bundle (tracker/tptracker_data.hpp). The state is
//     the Archipelago mod's in an Archipelago game, else this mod's logic (tracker/rando_logic.hpp).
//   - The Dusklight Item Tracker (tracker/tracker_client): places only. The flags its keys name
//     tell collected from open.
// Not yet checked against the real game.

namespace dusk::companion {

using dsc::tracker::MapMarker;
using dsc::tracker::MarkerGroup;
using dsc::tracker::MarkerState;

bool s_checkTapReq = false;
f32 s_checkTapX = 0.0f;
f32 s_checkTapY = 0.0f;
f32 s_scrollCheckList = 0.0f;

namespace {

// The checks behind a tapped marker, while their list is open.
std::vector<MapMarker> s_listed;
char s_listedStage[16];

constexpr f32 TAP_RADIUS = 14.0f;  // canvas units around the finger
constexpr f32 LIST_ROW_H = 28.0f;
constexpr f32 LIST_HEAD_H = 28.0f;
constexpr f32 LIST_TEXT = 13.0f;

bool trackerCheckCollected(const dsc::tracker::CheckPlace& place,
    const dsc::tracker::CheckRef& ref) {
    switch (ref.kind) {
    case dsc::tracker::CheckKind::Chest:
        return dComIfGs_isTbox(ref.number) != 0;
    case dsc::tracker::CheckKind::Freestanding:
        return dComIfGs_isItem(ref.number, -1);
    case dsc::tracker::CheckKind::Poe:
        return place.room >= 0 && dComIfGs_isSwitch(ref.number, place.room) != 0;
    default:
        return false;  // a check the save cannot tell us about: shown as open
    }
}

bool tpCheckCollected(const dsc::tracker::TpCheck& c, bool loaded) {
    using dsc::tracker::FlagKind;
    switch (c.kind) {
    case FlagKind::Chest:
        return dComIfGs_isStageTbox(c.save, c.flag) != 0;
    case FlagKind::Switch:
        return dComIfGs_isStageSwitch(c.save, c.flag) != 0;
    case FlagKind::Item:
        // Stage item bits are only readable for the stage being played.
        return loaded && dComIfGs_isItem(c.flag, -1);
    case FlagKind::Event:
        return dComIfGs_isEventBit((u16)c.flag) != 0;
    default:
        return false;  // nothing in the save tells: shown as open
    }
}

// What the page's map is showing. `o_floor`: the only floor to draw checks of, INT_MIN for all.
dsc::tracker::MapScene currentScene(const char* stage, int* o_floor) {
    dsc::tracker::MapScene scene;
    scene.stage = stage;
    scene.room = dComIfGp_roomControl_getStayNo();
    scene.layer = dComIfG_play_c::getLayerNo(scene.room);
    scene.wholeStage = s_dmapAvailable || areaMapShowsWholeStage();
    scene.visited = [](int room) { return dMapInfo_n::isVisitedRoom(room); };
    // The dungeon map goes by the floor that is picked (drawStageChecks). Indoors the area map
    // draws the player's floor; outdoors heights say little, and every check stays visible.
    *o_floor = s_dmapAvailable || scene.stage.starts_with("F_") ? INT_MIN
                                                                : dMapInfo_c::getNowStayFloorNo();
    return scene;
}

void appendTpTrackerMarkers(const std::vector<dsc::tracker::TpCheck>& checks,
    const dsc::tracker::MapScene& scene, int floor, std::vector<MapMarker>& out) {
    out.reserve(checks.size());
    std::set<std::pair<std::string_view, int>> drawn;
    for (const dsc::tracker::TpCheck& c : checks) {
        MapMarker m;
        if (!dsc::tracker::on_map(c, scene) || !tpCheckState(c, true, m.state)) {
            continue;
        }
        m.floor = INT_MIN;
        if (!c.entrance && (s_dmapAvailable || floor != INT_MIN)) {
            m.floor = (int)dMapInfo_c::calcFloorNo(c.pos[1], true, c.room);
        }
        if (floor != INT_MIN && m.floor != INT_MIN && m.floor != floor) {
            continue;
        }
        if (!drawn.insert({c.name, m.floor}).second) {
            continue;  // another place the same check can be at
        }
        m.x = c.mapPos[0];
        m.z = c.mapPos[2];
        if (!c.entrance) {
            // The same step the game takes for its own markers (d_tresure): the room's offset and
            // rotation into map coordinates. It changes nothing for a room that has none or is not
            // loaded yet; mapPos is right for both.
            BE(Vec) p;
            p.x = c.pos[0];
            p.y = c.pos[1];
            p.z = c.pos[2];
            dMapInfo_n::correctionOriginPos((s8)c.room, &p);
            if (std::fabs(p.x - c.pos[0]) > 1.0f || std::fabs(p.z - c.pos[2]) > 1.0f) {
                m.x = p.x;
                m.z = p.z;
            }
        }
        m.name = c.name;
        out.push_back(std::move(m));
    }
}

void appendItemTrackerMarkers(const char* stage, const dsc::tracker::MapScene& scene, int floor,
    std::vector<MapMarker>& out) {
    const std::vector<dsc::tracker::CheckPlace>* places =
        dsc::tracker::available() ? dsc::tracker::places_for(stage) : NULL;
    if (places == NULL) {
        return;
    }
    out.reserve(places->size());
    for (const dsc::tracker::CheckPlace& place : *places) {
        if ((place.room >= 0 && !dsc::tracker::room_on_map(place.room, scene)) ||
            (floor != INT_MIN && place.floor != floor))
        {
            continue;
        }
        MapMarker m;
        m.x = place.x;
        m.z = place.z;
        m.floor = place.floor;
        m.state = trackerCheckCollected(place, dsc::tracker::parse_check_key(place.key))
            ? MarkerState::Done
            : MarkerState::Unknown;
        out.push_back(std::move(m));
    }
}

// The current stage's markers from the best source there is (see above); empty when none.
const std::vector<MapMarker>& currentStageMarkers() {
    static std::vector<MapMarker> markers;
    markers.clear();
    const char* stage = dComIfGp_getStartStageName();
    if (!dsc::tracker::enabled() || dsc::tracker::tptracker_markers(stage, markers)) {
        return markers;
    }
    if (stage == NULL) {
        return markers;
    }
    int floor = INT_MIN;
    const dsc::tracker::MapScene scene = currentScene(stage, &floor);
    if (const auto* checks = dsc::tracker::tptracker_data_checks(stage)) {
        appendTpTrackerMarkers(*checks, scene, floor, markers);
    } else {
        appendItemTrackerMarkers(stage, scene, floor, markers);
    }
    return markers;
}

GXColor markerColor(MarkerState state) {
    // PopTracker's default palette for the first three.
    switch (state) {
    case MarkerState::Accessible:
        return {32, 224, 32, 255};
    case MarkerState::OutOfLogic:
        return {255, 230, 32, 255};
    case MarkerState::Inaccessible:
        return {207, 16, 16, 255};
    case MarkerState::Unknown:
        return {205, 205, 205, 255};
    default:
        return {92, 90, 86, 230};
    }
}

// The checks under a tap: a single one's guide entry, else their list. Also for a single one
// without an entry, whose name is still worth showing.
void openChecks(std::vector<MapMarker> checks) {
    if (checks.empty()) {
        return;
    }
    queueSound(Z2SE_SY_CURSOR_OK, HAPTIC_LIGHT);
    if (checks.size() == 1 && guideOpenCheck(checks[0].name)) {
        return;
    }
    s_listed = std::move(checks);
    // What can be fetched now first, collected ones last.
    std::stable_sort(s_listed.begin(), s_listed.end(), [](const MapMarker& a, const MapMarker& b) {
        return dsc::tracker::marker_draw_rank(a.state) > dsc::tracker::marker_draw_rank(b.state);
    });
    s_scrollCheckList = 0.0f;
    std::snprintf(s_listedStage, sizeof(s_listedStage), "%s", dComIfGp_getStartStageName());
}

}  // namespace

bool tpCheckState(const dsc::tracker::TpCheck& c, bool loaded, MarkerState& out) {
    return dsc::tracker::check_state(c, tpCheckCollected(c, loaded), out);
}

void drawCheckMarker(f32 x, f32 y, MarkerState best, MarkerState worst) {
    constexpr GXColor kOutline = {0, 0, 0, 255};
    constexpr f32 kBorder = 1.5f;
    // Size carries the state too, for eyes that do not tell the colours apart.
    const f32 r = best == MarkerState::Done ? 3.0f
        : best == MarkerState::Inaccessible ? 4.5f
                                            : 6.0f;
    fillRect(x - r - kBorder, y - r - kBorder, x + r + kBorder, y + r + kBorder, kOutline);
    if (best == worst) {
        fillRect(x - r, y - r, x + r, y + r, markerColor(best));
    } else {
        fillRect(x - r, y - r, x, y + r, markerColor(best));
        fillRect(x, y - r, x + r, y + r, markerColor(worst));
    }
}

void drawStageChecks(const std::function<bool(f32, f32, f32*, f32*)>& project, int floor) {
    const std::vector<MapMarker>& markers = currentStageMarkers();
    const bool tapped = s_checkTapReq && !checkListOpen();
    std::vector<MapMarker> hit;
    for (const MarkerGroup& g : dsc::tracker::group_markers(markers, floor)) {
        f32 sx = 0.0f;
        f32 sy = 0.0f;
        if (!project(g.x, g.z, &sx, &sy)) {
            continue;
        }
        drawCheckMarker(sx, sy, g.best(), g.worst());
        const f32 dx = sx - s_checkTapX;
        const f32 dy = sy - s_checkTapY;
        if (!tapped || dx * dx + dy * dy > TAP_RADIUS * TAP_RADIUS) {
            continue;
        }
        for (const int m : g.members) {
            if (!markers[(std::size_t)m].name.empty()) {
                hit.push_back(markers[(std::size_t)m]);
            }
        }
    }
    if (tapped) {
        s_checkTapReq = false;
        openChecks(std::move(hit));
    }
    // An open list keeps up with what is collected meanwhile.
    for (MapMarker& listed : s_listed) {
        const auto now = std::find_if(markers.begin(), markers.end(),
            [&](const MapMarker& m) { return m.name == listed.name; });
        if (now != markers.end()) {
            listed.state = now->state;
        }
    }
}

bool checkListOpen() {
    return !s_listed.empty() && s_page.load() == PAGE_MAP;
}

void closeCheckList() {
    s_listed.clear();
    s_checkTapReq = false;
}

void drawCheckList(f32 x0, f32 y0, f32 x1, f32 y1) {
    if (s_listed.empty()) {
        s_checkTapReq = false;  // nothing was drawn that could have taken it
        return;
    }
    if (std::strcmp(s_listedStage, dComIfGp_getStartStageName()) != 0) {
        closeCheckList();
        return;
    }
    // Centred in the map window, as tall as its rows need.
    const f32 w = std::min(x1 - x0 - 24.0f, 420.0f);
    const f32 contentH = (f32)s_listed.size() * LIST_ROW_H;
    const f32 h = std::min(y1 - y0 - 24.0f, LIST_HEAD_H + contentH + 8.0f);
    const f32 lx0 = (x0 + x1 - w) * 0.5f;
    const f32 lx1 = lx0 + w;
    const f32 ly0 = (y0 + y1 - h) * 0.5f;
    const f32 ly1 = ly0 + h;
    const f32 rowsY0 = ly0 + LIST_HEAD_H;
    const f32 rowsY1 = ly1 - 6.0f;
    const f32 viewH = rowsY1 - rowsY0;
    const f32 maxScroll = clampListScroll(&s_scrollCheckList, contentH, viewH);

    if (s_checkTapReq) {
        s_checkTapReq = false;
        const f32 tx = s_checkTapX;
        const f32 ty = s_checkTapY;
        if (tx < lx0 || tx > lx1 || ty < ly0 || ty > ly1) {
            closeCheckList();
            queueSound(Z2SE_SY_CURSOR_CANCEL, HAPTIC_LIGHT);
            return;
        }
        const f32 at = ty - rowsY0 + s_scrollCheckList;
        const std::size_t row = at < 0.0f ? s_listed.size() : (std::size_t)(at / LIST_ROW_H);
        if (ty <= rowsY1 && row < s_listed.size()) {
            // The list stays open under the reader, so Back leads to the next check of the spot.
            const bool opened = guideOpenCheck(s_listed[row].name);
            queueSound(opened ? Z2SE_SY_CURSOR_OK : Z2SE_SYS_ERROR,
                opened ? HAPTIC_LIGHT : HAPTIC_DENY);
        }
    }

    fillChamferRect(lx0, ly0, lx1, ly1, 10.0f, COL_WINDOW, 1 | 2 | 4 | 8);
    drawChamferFrame(lx0, ly0, lx1, ly1, 10.0f, 1.5f, COL_FRAME, 1 | 2 | 4 | 8);
    drawText(lx0 + 12.0f, ly0 + 19.0f, 14.0f, TEXT_ACCENT, "%s", txt(STR_CHECKS));
    fillRect(lx0 + 6.0f, rowsY0 - 2.0f, lx1 - 6.0f, rowsY0 - 1.0f, COL_FRAME);

    setWinScissor(lx0 + 2.0f, rowsY0, lx1 - 2.0f, rowsY1);
    f32 y = rowsY0 - s_scrollCheckList;
    for (const MapMarker& m : s_listed) {
        if (y + LIST_ROW_H > rowsY0 && y < rowsY1) {
            const f32 textX = lx0 + 32.0f;
            const f32 textW = lx1 - 16.0f - textX;
            drawCheckMarker(lx0 + 18.0f, y + LIST_ROW_H * 0.5f, m.state, m.state);
            drawTextEllipsized(textX, y + 19.0f, fittedTextSize(LIST_TEXT, 9.0f, textW, m.name.c_str()),
                textW, m.state == MarkerState::Done ? TEXT_DIM : TEXT_MAIN, m.name.c_str());
        }
        y += LIST_ROW_H;
    }
    applyWinClip();
    drawListScrollHint(lx1, rowsY0, rowsY1, s_scrollCheckList, maxScroll, viewH, contentH);
}

}  // namespace dusk::companion
