// The check logic (src/tracker/rando_logic.hpp) on a small world written like TPTracker's catalogue.

#include "tracker/rando_logic.hpp"

#include <gtest/gtest.h>

#include <string>

using namespace dsc::tracker;

namespace {

constexpr const char* kWorld = R"json({
  "macros": {
    "Can Smash": "Ball_and_Chain or Bomb_Bag",
    "Can Cut": "Progressive_Sword or (Back_Slice_as_Sword == On and count(Progressive_Hidden_Skill, 3))",
    "Can Do Niche Stuff": "Impossible",
    "Lantern": "Lantern and Can_Smash"
  },
  "setting_options": {"Barrier": ["Open", "Vanilla", "Closed"]},
  "items": [{"Name": "Male Ant", "Id": 192}, {"Name": "Female Ant", "Id": 193},
            {"Name": "Lantern", "Id": 72}],
  "entrance_edges": [{"id": "Field -> Cave", "type": "Cave"}],
  "areas": [
    {"Name": "Root", "Exits": {"Field": "Nothing"}},
    {"Name": "Field", "Can Change Time": true,
     "Events": {"Bell Rung": "Progressive_Clawshot"},
     "Exits": {"Cave": "Can_Smash", "Tower": "'Bell_Rung'"}},
    {"Name": "Cave", "Can Transform": "Never"},
    {"Name": "Tower"}
  ],
  "checks": [
    {"name": "Open", "access": [{"area": "Field", "requirement": "Nothing"}]},
    {"name": "In Cave", "access": [{"area": "Cave", "requirement": "Nothing"}]},
    {"name": "In Tower", "access": [{"area": "Tower", "requirement": "Nothing"}]},
    {"name": "Cut", "access": [{"area": "Field", "requirement": "Can_Cut"}]},
    {"name": "Niche", "access": [{"area": "Field", "requirement": "Can_Do_Niche_Stuff"}]},
    {"name": "Lit", "access": [{"area": "Field", "requirement": "Lantern"}]},
    {"name": "Bugs", "access": [{"area": "Field", "requirement": "golden_bugs(2)"}]},
    {"name": "Two Bows", "access": [{"area": "Field", "requirement": "count(Progressive_Bow, 2)"}]},
    {"name": "Barrier", "access": [{"area": "Field", "requirement": "Barrier <= Vanilla"}]},
    {"name": "As Wolf", "access": [{"area": "Cave", "requirement": "Wolf_Link"}]},
    {"name": "Nonsense", "access": [{"area": "Field", "requirement": "some_function(3"}]}
  ]
})json";

SettingsMap settings() {
    return {{"Logic Rules", "All Locations Reachable"}, {"Back Slice as Sword", "Off"},
        {"Barrier", "Vanilla"}};
}

Inventory empty_handed() {
    return {{"Ball and Chain", 0}, {"Bomb Bag", 0}, {"Progressive Sword", 0},
        {"Progressive Hidden Skill", 0}, {"Lantern", 0}, {"Progressive Clawshot", 0},
        {"Male Ant", 0}, {"Female Ant", 0}, {"Progressive Bow", 0}, {"Shadow Crystal", 0}};
}

Reach reach(const char* check, const Inventory& items, const SettingsMap& s = settings()) {
    RandoLogic logic;
    EXPECT_TRUE(logic.load(kWorld, s));
    logic.solve(items);
    return logic.reach(check);
}

}  // namespace

TEST(RandoLogic, ItemsOpenTheWay) {
    Inventory have = empty_handed();
    EXPECT_EQ(reach("Open", have), Reach::Yes);
    EXPECT_EQ(reach("In Cave", have), Reach::No);
    EXPECT_EQ(reach("In Tower", have), Reach::No);
    have["Bomb Bag"] = 1;
    EXPECT_EQ(reach("In Cave", have), Reach::Yes);
    have["Progressive Clawshot"] = 1;
    EXPECT_EQ(reach("In Tower", have), Reach::Yes);  // through the event it lets happen
}

TEST(RandoLogic, TricksOutsideTheSeedsLogic) {
    Inventory have = empty_handed();
    EXPECT_EQ(reach("Cut", have), Reach::No);
    have["Progressive Hidden Skill"] = 3;
    EXPECT_EQ(reach("Cut", have), Reach::Tricks);
    SettingsMap s = settings();
    s["Back Slice as Sword"] = "On";
    EXPECT_EQ(reach("Cut", have, s), Reach::Yes);
    have["Progressive Sword"] = 1;
    EXPECT_EQ(reach("Cut", have), Reach::Yes);
    EXPECT_EQ(reach("Niche", have), Reach::Tricks);
}

TEST(RandoLogic, WhatCannotBeToldIsUnknown) {
    Inventory have = empty_handed();
    EXPECT_EQ(reach("Nonsense", have), Reach::Unknown);
    have.erase("Bomb Bag");
    EXPECT_EQ(reach("In Cave", have), Reach::Unknown);
    have["Progressive Bow"] = ItemCount(1, 3);
    EXPECT_EQ(reach("Two Bows", have), Reach::Unknown);
    EXPECT_EQ(reach("No Such Check", have), Reach::Unknown);
}

TEST(RandoLogic, ShuffledEntrancesNeverClaimUnreachable) {
    SettingsMap s = settings();
    s["Randomize Cave Entrances"] = "On";
    Inventory have = empty_handed();
    EXPECT_EQ(reach("In Cave", have, s), Reach::Unknown);
    have["Bomb Bag"] = 1;
    EXPECT_EQ(reach("In Cave", have, s), Reach::Unknown);  // that entrance leads elsewhere
}

TEST(RandoLogic, CountsFormsAndSettings) {
    Inventory have = empty_handed();
    have["Male Ant"] = 1;
    EXPECT_EQ(reach("Bugs", have), Reach::No);
    have["Female Ant"] = 1;
    EXPECT_EQ(reach("Bugs", have), Reach::Yes);
    EXPECT_EQ(reach("Barrier", have), Reach::Yes);
    SettingsMap s = settings();
    s["Barrier"] = "Closed";
    EXPECT_EQ(reach("Barrier", have, s), Reach::No);
    // A macro named after its own item means the item inside itself.
    have["Lantern"] = 1;
    EXPECT_EQ(reach("Lit", have), Reach::No);
    have["Ball and Chain"] = 1;
    EXPECT_EQ(reach("Lit", have), Reach::Yes);
}

TEST(RandoLogic, NoLogicAndNoSeed) {
    SettingsMap s = settings();
    s["Logic Rules"] = "No Logic";
    EXPECT_EQ(reach("In Tower", empty_handed(), s), Reach::Yes);
    RandoLogic logic;
    EXPECT_FALSE(logic.load(kWorld, {}));  // not a randomizer save
    EXPECT_FALSE(logic.load("{}", settings()));
    EXPECT_FALSE(logic.load("not json", settings()));
    EXPECT_EQ(logic.reach("Open"), Reach::Unknown);
}

TEST(RandoLogic, SettingsText) {
    const SettingsMap s = parse_settings_map(
        "Seed: X\r\nPlain: On\r\n  Nested: 1\nQuoted: \"On + Hyrule Castle\"\n- item: 2\n");
    EXPECT_EQ(s.at("Plain"), "On");
    EXPECT_EQ(s.at("Quoted"), "On + Hyrule Castle");
    EXPECT_EQ(s.size(), 3u);
}
