#pragma once

// Which of TPTracker's checks a Dusklight Randomizer seed actually randomizes. The catalogue lists
// every check; the seed's settings (settings.yaml in the randomizer's data folder, or a seed's
// Anti-Spoiler Log header) switch whole groups off, and an off group is vanilla: nothing to find
// there, so the map should not mark it. Pure, so tests/ checks it.

#include <cstdint>
#include <string>
#include <string_view>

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
    CatNeverCheck = 1024,  // "Hint Sign", "Non-Item Location": not item checks at all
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
    if (c == "Hint Sign" || c == "Non-Item Location") return CatNeverCheck;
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

// Reads the "Name: value" lines of a settings file (the settings block of an Anti-Spoiler Log
// has the same shape); other lines are ignored.
inline SeedSettings parse_seed_settings(std::string_view text) {
    SeedSettings s;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
            line.remove_suffix(1);
        }
        const size_t colon = line.find(": ");
        if (colon == std::string_view::npos) {
            continue;
        }
        const std::string_view key = line.substr(0, colon);
        const std::string_view val = line.substr(colon + 2);
        const bool on = val == "On";
        if (key == "Golden Bugs") s.goldenBugs = on;
        else if (key == "Sky Characters") s.skyCharacters = on;
        else if (key == "Gifts From NPCs") s.gifts = on;
        else if (key == "Shop Items") s.shop = on;
        else if (key == "Hidden Skills") s.hiddenSkills = on;
        else if (key == "Hidden Rupees") s.hiddenRupees = on;
        else if (key == "Freestanding Rupees") s.freeRupees = on;
        else if (key == "Poe Souls") {
            s.poes = val == "Vanilla" ? PoeSouls::Vanilla
                : val == "Overworld"  ? PoeSouls::Overworld
                : val == "Dungeon"    ? PoeSouls::Dungeon
                                      : PoeSouls::All;
        }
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
