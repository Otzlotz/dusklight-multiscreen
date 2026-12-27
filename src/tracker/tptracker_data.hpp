#pragma once

// TPTracker's own data files (res/catalogue.json and res/positions.json inside its bundle): every
// randomizer check with where it lies in its stage and which save flag says it is collected.
// They do not depend on the seed or on which randomizer is playing (Dusklight Randomizer or
// Archipelago): the checks are places in the game, and "collected" is read from the save.
// Pure parsing, so tests/ exercises it; the game side is in tptracker_source.cpp.

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace dsc::tracker {

enum class FlagKind { None, Chest, Item, Switch, Event };

struct TpCheck {
    std::string name;
    int room = -1;
    float pos[3] = {0.0f, 0.0f, 0.0f};  // stage coordinates, before the room offset
    FlagKind kind = FlagKind::None;
    int flag = -1;
    uint16_t cats = 0;  // CheckCat bits from the catalogue categories (seed_settings.hpp)
    bool inSeed = true;  // the seed randomizes it (seed_settings.hpp); vanilla otherwise
    int save = -1;  // save region of the stage's flags (chest, item, switch); -1 for events
};

// Stage name -> the checks drawn on that stage's map. A check inside a building or cave is listed
// under the overworld stage too, at the entrance (TPTracker's "overworld" position).
using TpStageChecks = std::unordered_map<std::string, std::vector<TpCheck>>;

// False when either JSON is malformed or has no checks.
// `labels`, when given, receives the catalogue's stage -> area name ("F_SP108" -> "Faron Woods").
bool parse_tptracker_data(std::string_view catalogue, std::string_view positions,
    TpStageChecks& out, std::unordered_map<std::string, std::string>* labels = nullptr);

}  // namespace dsc::tracker
