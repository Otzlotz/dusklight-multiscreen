#pragma once

// Which of TPTracker's checks a Dusklight Randomizer seed actually randomizes. The catalogue lists
// every check; the seed's settings (settings.yaml in the randomizer's data folder, or a seed's
// Anti-Spoiler Log header) switch whole groups off, and an off group is vanilla: nothing to find
// there, so the map should not mark it. Pure, so tests/ checks it.

#include "rando_logic.hpp"

#include <cstdint>
#include <string>

namespace dsc::tracker {

// Catalogue categories the settings govern (TpCheck::cats).
enum CheckCat : uint16_t {
    CatGoldenBug = 1,      // "Golden Bug", "Bug Reward"  <- Golden Bugs
    CatSkyCharacter = 2,   // "Sky Character"             <- Sky Characters
    CatNpc = 4,            // "Npc"                       <- Gifts From NPCs
    CatShop = 8,           // "Shop"                      <- Shop Items
    CatHiddenRupee = 16,   // "Rupee - Hidden"            <- Hidden Rupees
    CatFreeRupee = 32,     // "Rupee - Freestanding"      <- Freestanding Rupees
    CatPoe = 64,           // "Poe"                       <- Poe Souls
    CatOverworld = 128,    // "Overworld"
    CatDungeon = 256,      // "Dungeon"
    CatGoldenWolf = 512,   // "Golden Wolf"               <- Hidden Skills
    CatNeverCheck = 1024,  // "Hint Sign", "Non-Item Location", "Twilit Insect" (its tear is always
                           // its own, and the game marks it): not item checks at all
};

inline uint16_t category_bit(const std::string& c) {
    if (c == "Golden Bug" || c == "Bug Reward") return CatGoldenBug;
    if (c == "Sky Character") return CatSkyCharacter;
    if (c == "Npc") return CatNpc;
    if (c == "Shop") return CatShop;
    if (c == "Rupee - Hidden") return CatHiddenRupee;
    if (c == "Rupee - Freestanding") return CatFreeRupee;
    if (c == "Poe") return CatPoe;
    if (c == "Overworld") return CatOverworld;
    if (c == "Dungeon") return CatDungeon;
    if (c == "Golden Wolf") return CatGoldenWolf;
    if (c == "Hint Sign" || c == "Non-Item Location" || c == "Twilit Insect") {
        return CatNeverCheck;
    }
    return 0;
}

enum class PoeSouls { Vanilla, Overworld, Dungeon, All };

// Unknown settings count as on: show a check rather than hide one that exists.
struct SeedSettings {
    bool goldenBugs = true;
    bool skyCharacters = true;
    bool gifts = true;
    bool shop = true;
    bool hiddenSkills = true;
    bool hiddenRupees = true;
    bool freeRupees = true;
    PoeSouls poes = PoeSouls::All;
};

// The groups out of a seed's settings (parse_settings_map, rando_logic.hpp).
inline SeedSettings seed_settings_from(const SettingsMap& all) {
    SeedSettings s;
    const auto on = [&](const char* key) {
        const auto it = all.find(key);
        return it == all.end() || it->second == "On";
    };
    s.goldenBugs = on("Golden Bugs");
    s.skyCharacters = on("Sky Characters");
    s.gifts = on("Gifts From NPCs");
    s.shop = on("Shop Items");
    s.hiddenSkills = on("Hidden Skills");
    s.hiddenRupees = on("Hidden Rupees");
    s.freeRupees = on("Freestanding Rupees");
    if (const auto it = all.find("Poe Souls"); it != all.end()) {
        s.poes = it->second == "Vanilla" ? PoeSouls::Vanilla
            : it->second == "Overworld"  ? PoeSouls::Overworld
            : it->second == "Dungeon"    ? PoeSouls::Dungeon
                                         : PoeSouls::All;
    }
    return s;
}

// Whether a check with these categories is randomized under `s`. A shop purchase answers to Shop
// Items even when an NPC sells it; other NPC checks answer to Gifts From NPCs.
inline bool check_included(uint16_t cats, const SeedSettings& s) {
    if (cats & CatNeverCheck) return false;
    if ((cats & CatGoldenBug) && !s.goldenBugs) return false;
    if ((cats & CatSkyCharacter) && !s.skyCharacters) return false;
    if (cats & CatShop) {
        if (!s.shop) return false;
    } else if ((cats & CatNpc) && !s.gifts) {
        return false;
    }
    if ((cats & CatHiddenRupee) && !s.hiddenRupees) return false;
    if ((cats & CatFreeRupee) && !s.freeRupees) return false;
    if ((cats & CatGoldenWolf) && !s.hiddenSkills) return false;
    if (cats & CatPoe) {
        switch (s.poes) {
        case PoeSouls::Vanilla: return false;
        case PoeSouls::Overworld: return (cats & CatOverworld) != 0;
        case PoeSouls::Dungeon: return (cats & CatDungeon) != 0;
        case PoeSouls::All: break;
        }
    }
    return true;
}

}  // namespace dsc::tracker
