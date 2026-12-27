// What the player has, read from the save for the check logic (rando_logic.hpp) under the
// randomizer's item names. Only reads.
//
// Where the randomizer keeps an item differently from the vanilla game (portals and gate keys are
// stage switches, hidden skills event bits, ...) follows its src/item.cpp and src/tools.cpp, as
// the Dusklight Item Tracker (Aldeus-Vip, MIT) and TPTracker (mikey022) read them too.

#include "check_markers.hpp"
#include "tracker_client.hpp"

#include "d/d_com_inf_game.h"
#include "d/d_item.h"
#include "d/d_item_data.h"
#include "d/d_menu_ring.h"
#include "d/d_save.h"
#include "d/d_stage.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>

namespace dsc::tracker {
namespace {

constexpr int kFramesBetweenReads = 30;
constexpr int kStageFaron = 0x02;  // save regions (dSv_save_c)
constexpr int kStageForestTemple = 0x10;
constexpr int kStageGoronMines = 0x11;
constexpr int kStageLakebed = 0x12;
constexpr int kStageSnowpeak = 0x14;
constexpr int kStageDesert = 0x0A;

struct Flag {
    const char* name;
    int stage;
    int flag;
};
constexpr Flag kSwitches[] = {
    {"Ordon Spring Portal", 0x0, 0x34},
    {"South Faron Portal", 0x2, 0x47},
    {"North Faron Portal", 0x2, 0x02},
    {"Sacred Grove Portal", 0x7, 0x64},
    {"Kakariko Gorge Portal", 0x6, 0x15},
    {"Kakariko Village Portal", 0x3, 0x1F},
    {"Death Mountain Portal", 0x3, 0x15},
    {"Bridge of Eldin Portal", 0x6, 0x63},
    {"Castle Town Portal", 0x6, 0x03},
    {"Upper Zoras River Portal", 0x4, 0x15},
    {"Zoras Domain Portal", 0x4, 0x02},
    {"Lake Hylia Portal", 0x4, 0x0A},
    {"Snowpeak Portal", 0x8, 0x15},
    {"Gerudo Desert Portal", 0xA, 0x15},
    {"Mirror Chamber Portal", 0xA, 0x28},
    {"North Faron Woods Gate Key", kStageFaron, 0x14},
    {"Faron Woods Coro Key", kStageFaron, 0x0C},
    // Facts TPTracker's rules ask for beside the items: a door already unlocked, water released.
    {"Forest Temple Second Monkey Door Unlocked", kStageForestTemple, 0x0B},
    {"Lakebed Temple East Water Released", kStageLakebed, 0x08},
};

struct SimpleItem {
    const char* name;
    u8 item;
};
// Read from the save's "obtained" bits: the item query answers no for some of them in places
// where the randomizer hands them out again.
constexpr SimpleItem kObtained[] = {
    {"Ordon Shield", dItemNo_WOOD_SHIELD_e},
    {"Hylian Shield", dItemNo_HYLIA_SHIELD_e},
    {"Hawkeye", dItemNo_HAWK_EYE_e},
    {"Ordon Pumpkin", dItemNo_TOMATO_PUREE_e},
    {"Ordon Cheese", dItemNo_TASTE_e},
};
constexpr SimpleItem kQueried[] = {
    {"Zora Armor", dItemNo_WEAR_ZORA_e},
    {"Magic Armor", dItemNo_ARMOR_e},
    {"Renados Letter", dItemNo_LETTER_e},
    {"Invoice", dItemNo_BILL_e},
    {"Wooden Statue", dItemNo_WOOD_STATUE_e},
    {"Ilias Charm", dItemNo_IRIAS_PENDANT_e},
};

struct Dungeon {
    const char* name;
    int stage;
    int doors[8];  // switches of the small-key doors; 0 ends the list
};
constexpr Dungeon kDungeons[] = {
    {"Forest Temple", kStageForestTemple, {0x07, 0x0B, 0x2B, 0x3E}},
    {"Goron Mines", kStageGoronMines, {0x33, 0x3D, 0x3F}},
    {"Lakebed Temple", kStageLakebed, {0x23, 0x24, 0x34}},
    {"Arbiters Grounds", 0x13, {0x27, 0x46, 0x4D, 0x5A, 0x5B}},
    {"Snowpeak Ruins", kStageSnowpeak, {0x2B, 0x2C, 0x2F, 0x30}},
    {"Temple of Time", 0x15, {0x1B, 0x1C, 0x1D}},
    {"City in the Sky", 0x16, {0x06}},
    {"Palace of Twilight", 0x17, {0x06, 0x07, 0x08, 0x23, 0x24, 0x25, 0x33}},
    {"Hyrule Castle", 0x18, {0x4C, 0x6F, 0x7C}},
};

constexpr u16 kHiddenSkills[] = {0x2904, 0x2908, 0x2902, 0x2901, 0x2A80, 0x2A40, 0x2A20};
constexpr u16 kEventShadowCrystal = 0x0D04;
constexpr u16 kEventRodRestored = 0x2580;
constexpr u16 kEventMemoDelivered = 0x2680;
constexpr u16 kEventSketchDelivered = 0x3B80;
constexpr u16 kEventCannonRepaired = 0x3B08;
constexpr u16 kEventGateKeys = 0x0810;
constexpr int kDesertRegion = 5;
constexpr int kSkyCharacters = 6;

// The event bits as they are saved: the randomizer changes what isEventBit answers in some places.
bool event(u16 flag) {
    const u8* bytes = static_cast<const u8*>(dComIfGs_getSaveData()->getEvent().getPEventBit());
    return (bytes[flag >> 8] & (flag & 0xFF)) != 0;
}

bool obtained(u8 item) {
    return dComIfGs_isItemFirstBit(item) != 0;
}

bool stage_switch(int stage, int flag) {
    return dComIfGs_isStageSwitch(stage, flag) != 0;
}

// Small keys in hand. The stage being played keeps its count outside the save table.
int keys_held(int stage) {
    stage_stag_info_class* info = dComIfGp_getStageStagInfo();
    if (info != NULL && dStage_stagInfo_GetSaveTbl(info) == stage) {
        return dComIfGs_getKeyNum();
    }
    return dComIfGs_getSaveData()->getSave(stage).getBit().getKeyNum();
}

// The highest step of a progressive item whose "obtained" bit is set.
template <size_t N>
int steps(const u8 (&items)[N]) {
    int n = 0;
    for (size_t i = 0; i < N; i++) {
        n = obtained(items[i]) ? static_cast<int>(i) + 1 : n;
    }
    return n;
}

// The characters filled into the sky book. The randomizers keep that count in their own save data
// and hook the item wheel's counter to show it, so asking the wheel gives it. The function only
// reads the save: a blank object stands in for the menu.
int sky_characters(int slot) {
    alignas(dMenu_Ring_c) static unsigned char blank[sizeof(dMenu_Ring_c)] = {};
    const int n = reinterpret_cast<dMenu_Ring_c*>(blank)->getItemNum(static_cast<u8>(slot));
    return std::min(n, kSkyCharacters);
}

void read_item_wheel(Inventory& inv) {
    int bow = 0, rod = 0, claw = 0, dominion = 0, bags = 0, bottles = 0, sky = -1;
    bool memo = false, sketch = false, lantern = false, boomerang = false, boots = false;
    bool slingshot = false, spinner = false, ball = false;
    for (int i = 0; i < MAX_ITEM_SLOTS; i++) {
        const u8 item = dComIfGs_getItem(i, false);
        switch (item) {
        case dItemNo_BOW_e: bow = 1; break;
        case dItemNo_FISHING_ROD_1_e:
        case dItemNo_BEE_ROD_e:
        case dItemNo_WORM_ROD_e: rod = std::max(rod, 1); break;
        case dItemNo_JEWEL_ROD_e:
        case dItemNo_JEWEL_BEE_ROD_e:
        case dItemNo_JEWEL_WORM_ROD_e: rod = 2; break;
        case dItemNo_HOOKSHOT_e: claw = std::max(claw, 1); break;
        case dItemNo_W_HOOKSHOT_e: claw = 2; break;
        case dItemNo_COPY_ROD_e: dominion = event(kEventRodRestored) ? 2 : 1; break;
        case dItemNo_BOMB_BAG_LV1_e:
        case dItemNo_NORMAL_BOMB_e:
        case dItemNo_WATER_BOMB_e:
        case dItemNo_POKE_BOMB_e: bags++; break;
        case dItemNo_RAFRELS_MEMO_e: memo = true; break;
        case dItemNo_ASHS_SCRIBBLING_e: sketch = true; break;
        case dItemNo_KANTERA_e: lantern = true; break;
        case dItemNo_BOOMERANG_e: boomerang = true; break;
        case dItemNo_HVY_BOOTS_e: boots = true; break;
        case dItemNo_PACHINKO_e: slingshot = true; break;
        case dItemNo_SPINNER_e: spinner = true; break;
        case dItemNo_IRONBALL_e: ball = true; break;
        case dItemNo_ANCIENT_DOCUMENT_e:
        case dItemNo_AIR_LETTER_e:
        case dItemNo_ANCIENT_DOCUMENT2_e: sky = i; break;
        default:
            bottles += item != dItemNo_NONE_e && isBottleItem(item) ? 1 : 0;
            break;
        }
    }
    const int arrows = dComIfGs_getArrowMax();
    inv["Progressive Bow"] = bow == 0 ? 0 : arrows >= 100 ? 3 : arrows >= 60 ? 2 : 1;
    inv["Progressive Fishing Rod"] = rod;
    inv["Progressive Clawshot"] = claw;
    inv["Progressive Dominion Rod"] = dominion;
    inv["Bomb Bag"] = bags;
    inv["Empty Bottle"] = bottles;
    inv["Aurus Memo"] = memo || event(kEventMemoDelivered);
    inv["Asheis Sketch"] = sketch || event(kEventSketchDelivered);
    inv["Lantern"] = lantern;
    inv["Gale Boomerang"] = boomerang;
    inv["Iron Boots"] = boots;
    inv["Slingshot"] = slingshot;
    inv["Spinner"] = spinner;
    inv["Ball and Chain"] = ball;

    int book = sky < 0 ? 0 : 1 + sky_characters(sky);
    if (event(kEventCannonRepaired) ||
        (sky >= 0 && dComIfGs_getItem(sky, false) == dItemNo_ANCIENT_DOCUMENT2_e))
    {
        book = 1 + kSkyCharacters;
    }
    inv["Progressive Sky Book"] = book;
}

void read_dungeons(Inventory& inv) {
    for (const Dungeon& d : kDungeons) {
        const std::string name = d.name;
        const int held = keys_held(d.stage);
        int keys = held;
        for (const int door : d.doors) {
            keys += door != 0 && stage_switch(d.stage, door) ? 1 : 0;
        }
        inv[name + " Small Key"] = keys;
        const bool boss = dComIfGs_isDungeonItemBossKey(d.stage) != 0;
        inv[name + (d.stage == kStageSnowpeak ? " Bedroom Key" : " Big Key")] = boss;
        if (d.stage == kStageForestTemple) {
            inv["Forest Temple Small Keys Available"] = held;
        }
        if (d.stage == kStageLakebed) {
            // The two doors on the way to the east water supply, both to be paid for.
            const int locked =
                (stage_switch(d.stage, 0x34) ? 0 : 1) + (stage_switch(d.stage, 0x24) ? 0 : 1);
            inv["Lakebed Temple East Water Route Openable"] = held >= locked;
        }
        if (d.stage == kStageGoronMines) {
            // The whole key only leaves the last shard's flag.
            constexpr u8 kShards[] = {
                dItemNo_L2_KEY_PIECES1_e, dItemNo_L2_KEY_PIECES2_e, dItemNo_L2_KEY_PIECES3_e};
            inv["Goron Mines Key Shard"] = boss ? 3 : steps(kShards);
        }
    }
}

Inventory read_inventory() {
    Inventory inv;
    for (const Flag& f : kSwitches) {
        inv[f.name] = stage_switch(f.stage, f.flag);
    }
    for (const SimpleItem& i : kObtained) {
        inv[i.name] = obtained(i.item);
    }
    for (const SimpleItem& i : kQueried) {
        inv[i.name] = checkItemGet(i.item, 1) != 0;
    }
    read_item_wheel(inv);
    read_dungeons(inv);

    constexpr u8 kSwords[] = {
        dItemNo_WOOD_STICK_e, dItemNo_SWORD_e, dItemNo_MASTER_SWORD_e, dItemNo_LIGHT_SWORD_e};
    inv["Progressive Sword"] = steps(kSwords);
    inv["Progressive Wallet"] = static_cast<int>(dComIfGs_getWalletSize());
    inv["Progressive Hidden Skill"] = static_cast<int>(
        std::count_if(std::begin(kHiddenSkills), std::end(kHiddenSkills), event));
    int shadows = 0;
    for (u8 i = 0; i < 3; i++) {
        shadows += dComIfGs_isCollectCrystal(i) ? 1 : 0;
    }
    inv["Progressive Fused Shadow"] = shadows;
    int shards = 0;
    for (u8 i = 0; i < 4; i++) {
        shards += dComIfGs_isCollectMirror(i) ? 1 : 0;
    }
    inv["Progressive Mirror Shard"] = shards;
    inv["Shadow Crystal"] = event(kEventShadowCrystal);
    inv["Gate Keys"] = event(kEventGateKeys);
    inv["Sky Cannon Repaired"] = event(kEventCannonRepaired);
    inv["Desert Map Unlocked"] = dComIfGs_isRegionBit(kDesertRegion) != 0;
    // Used up at the camp's gate, which then stays open.
    inv["Gerudo Desert Bulblin Camp Key"] =
        keys_held(kStageDesert) + (stage_switch(kStageDesert, 0x00) ? 1 : 0);
    inv["Poe Soul"] = static_cast<int>(dComIfGs_getPohSpiritNum());
    inv["Heart Count"] = static_cast<int>(dComIfGs_getMaxLife()) / 5;
    constexpr const char* kProvinces[] = {"Faron", "Eldin", "Lanayru"};
    for (u8 i = 0; i < 3; i++) {
        inv[std::string(kProvinces[i]) + " Twilight Tear"] =
            static_cast<int>(dComIfGs_getLightDropNum(i));
    }
    // Item numbers 0xC0-0xD7: male and female of each kind, in this order.
    constexpr const char* kBugs[] = {"Beetle", "Butterfly", "Stag Beetle", "Grasshopper", "Phasmid",
        "Pill Bug", "Mantis", "Ladybug", "Snail", "Dragonfly", "Ant", "Dayfly"};
    for (size_t i = 0; i < std::size(kBugs) * 2; i++) {
        inv[std::string(i % 2 == 0 ? "Male " : "Female ") + kBugs[i / 2]] =
            checkItemGet(static_cast<u8>(dItemNo_M_BEETLE_e + i), 1) != 0;
    }
    return inv;
}

// A save is being played: not the title screen, whose stages carry a blank one.
bool in_game() {
    const char* stage = dComIfGp_getStartStageName();
    if (dComIfGp_getStageStagInfo() == NULL || stage == NULL || strcmp(stage, "S_MV000") == 0) {
        return false;
    }
    return strcmp(stage, "F_SP102") != 0 || dComIfG_play_c::getLayerNo(0) != 10;
}

}  // namespace

void update_inventory() {
    static int s_wait = 0;
    if (!enabled() || --s_wait > 0 || !in_game()) {
        return;
    }
    s_wait = kFramesBetweenReads;
    set_inventory(read_inventory());
}

}  // namespace dsc::tracker
