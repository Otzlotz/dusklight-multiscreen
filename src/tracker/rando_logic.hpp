#pragma once

// Which randomizer checks can be reached with the items the player has: a small evaluator for the
// Dusklight Randomizer's world graph (areas, exits, events, macros), as TPTracker bundles it in
// res/catalogue.json. The rules are those of the randomizer's own search
// (generator/logic/search.cpp and requirement.cpp): areas are reached per form (human / wolf) and
// time of day, uncleared provinces only in twilight.
//
// Pure: no game, no SDK, so tests/ exercises it. The items come from check_inventory.cpp.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace dsc::tracker {

// How many of an item the player has. `maybe`: the most it could be when the save does not say
// exactly; equal to `have` otherwise.
struct ItemCount {
    int have = 0;
    int maybe = 0;

    ItemCount() = default;
    ItemCount(int n) : have(n), maybe(n) {}  // NOLINT(google-explicit-constructor)
    ItemCount(int least, int most) : have(least), maybe(most) {}
    bool operator==(const ItemCount&) const = default;
};

// By the randomizer's item names ("Progressive Sword"), plus "Heart Count" (whole hearts). A name
// the logic asks for that is not in here is "cannot tell", not "missing".
using Inventory = std::unordered_map<std::string, ItemCount>;

// Setting name -> chosen option ("Small Keys" -> "Keysy").
using SettingsMap = std::unordered_map<std::string, std::string>;

// The "Name: value" lines of a settings.yaml or of a seed log's settings block. Nested and list
// lines are skipped, YAML quotes removed.
SettingsMap parse_settings_map(std::string_view text);

enum class Reach : uint8_t {
    No,       // not reachable, whatever the unknowns turn out to be
    Unknown,  // depends on something that cannot be read (an unknown item, a shuffled entrance)
    Tricks,   // reachable, but only with a trick the seed's logic does not expect
    Yes,      // in logic
};

class RandoLogic {
public:
    RandoLogic();
    ~RandoLogic();
    RandoLogic(RandoLogic&&) noexcept;
    RandoLogic& operator=(RandoLogic&&) noexcept;

    // Compiles the catalogue's logic for a seed's settings. False when the catalogue has no usable
    // world graph or the settings are not a randomizer's.
    bool load(std::string_view catalogue, const SettingsMap& settings);
    bool loaded() const;

    // Works out every check for these items.
    void solve(const Inventory& items);
    // The result for a check; Unknown for a name the catalogue lacks or before solve().
    Reach reach(const std::string& check) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace dsc::tracker
