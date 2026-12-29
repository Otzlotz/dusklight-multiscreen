#pragma once

// TPTracker's own data files (res/catalogue.json and res/positions.json inside its bundle): every
// randomizer check with where it lies in its stage and which save flag says it is collected.
// They do not depend on the seed or on which randomizer is playing (Dusklight Randomizer or
// Archipelago): the checks are places in the game, and "collected" is read from the save.
// Pure parsing, so tests/ exercises it; the game side is in tptracker_source.cpp.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace dsc::tracker {

enum class FlagKind { None, Chest, Item, Switch, Event };

// A version of a stage by room and layer: caves share stages that differ only in these.
struct TpScene {
    int room = -1;
    int layer = -1;
};

struct TpCheck {
    std::string name;
    int room = -1;
    // Where the game puts it, before the room's offset on the map. For an entrance the offset is
    // already in it.
    float pos[3] = {0.0f, 0.0f, 0.0f};
    float mapPos[3] = {0.0f, 0.0f, 0.0f};  // with the room's offset, where the data has it
    bool entrance = false;  // the way in to the interior the check is in, not the check itself
    std::vector<TpScene> scenes;  // when not empty, the only versions of the stage that have it
    FlagKind kind = FlagKind::None;
    int flag = -1;
    uint16_t cats = 0;  // CheckCat bits from the catalogue categories (seed_settings.hpp)
    bool inSeed = true;  // the seed randomizes it (seed_settings.hpp); vanilla otherwise
    int save = -1;  // save region of the stage's flags (chest, item, switch); -1 for events
};

// Stage name -> the checks drawn on that stage's map. A check inside a building or cave is listed
// under the overworld stage too, at the entrance (TPTracker's "overworld" position). One check can
// be there several times, for the places it moves between: on_map() leaves the ones to draw, and
// the first of those is the one to take. Entrances come after everything else.
using TpStageChecks = std::unordered_map<std::string, std::vector<TpCheck>>;

// False when either JSON is malformed or has no checks.
// `labels`, when given, receives the catalogue's stage -> area name ("F_SP108" -> "Faron Woods").
bool parse_tptracker_data(std::string_view catalogue, std::string_view positions,
    TpStageChecks& out, std::unordered_map<std::string, std::string>* labels = nullptr);

// What of a stage its map is showing.
struct MapScene {
    std::string_view stage;
    int room = -1;   // the player's
    int layer = -1;  // the player's
    bool wholeStage = false;  // the stage's rooms lie side by side on one map
    std::function<bool(int room)> visited;
};

// Whether a room is part of the map. Every house of a village is a room of the same stage, all in
// the same spot, so an interior shows the player's room only.
bool room_on_map(int room, const MapScene& scene);

// Whether a check is in a room, and a version of the stage, that the map shows.
bool on_map(const TpCheck& check, const MapScene& scene);

// A dungeon's way in from the overworld (TPTracker's res/temples.json), in map coordinates.
struct TpTemple {
    std::string name;
    std::string stage;    // the overworld stage the entrance is in
    std::string dungeon;  // "D_MN05"; its arenas are "D_MN05A", ...
    float x = 0.0f;
    float z = 0.0f;
};

// `labels` is what parse_tptracker_data filled in: it says which stage a dungeon's name means.
std::vector<TpTemple> parse_temples(
    std::string_view temples, const std::unordered_map<std::string, std::string>& labels);

}  // namespace dsc::tracker
