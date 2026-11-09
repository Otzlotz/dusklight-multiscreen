#pragma once

// TPTracker's collection guide (res/check_guides.json: how to reach every check, adapted from
// Gleed's Tracker, MIT) as one HTML page for the walkthrough reader. Dropped into the guide
// import folder it goes through the same converter as a saved walkthrough, so it is archived,
// re-converted and browsed like any other guide. Pure, so tests/ can check it.

#include <string>
#include <string_view>

namespace dsc::tracker {

// One section per check group (area, dungeon), one heading per check with its steps as a list,
// in catalogue order. Empty when either JSON is malformed or no check has directions.
std::string build_check_guide_html(std::string_view catalogue, std::string_view guides);

}  // namespace dsc::tracker
