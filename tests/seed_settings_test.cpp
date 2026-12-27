#include "tracker/seed_settings.hpp"

#include <gtest/gtest.h>

using namespace dsc::tracker;

TEST(SeedSettings, ParsesTheSettingsBlock) {
    const SeedSettings s = seed_settings_from(parse_settings_map(
        "Seed: X\r\nGolden Bugs: Off\nSky Characters: Off\nGifts From NPCs: On\n"
        "Shop Items: On\nHidden Skills: Off\nHidden Rupees: On\nFreestanding Rupees: Off\n"
        "Poe Souls: Overworld\n"));
    EXPECT_FALSE(s.goldenBugs);
    EXPECT_FALSE(s.skyCharacters);
    EXPECT_TRUE(s.gifts);
    EXPECT_FALSE(s.hiddenSkills);
    EXPECT_FALSE(s.freeRupees);
    EXPECT_EQ(s.poes, PoeSouls::Overworld);
}

TEST(SeedSettings, UnknownSettingsShowEverythingButNonChecks) {
    const SeedSettings s = seed_settings_from({});
    for (const char* c : {"Golden Bug", "Shop", "Poe", "Golden Wolf", "Rupee - Hidden"}) {
        EXPECT_TRUE(check_included(category_bit(c), s)) << c;
    }
    EXPECT_FALSE(check_included(category_bit("Hint Sign"), s));
    EXPECT_FALSE(check_included(category_bit("Non-Item Location"), s));
    EXPECT_FALSE(check_included(category_bit("Twilit Insect"), s));
}

TEST(SeedSettings, GroupsFollowTheirSetting) {
    SeedSettings s;
    s.goldenBugs = false;
    s.shop = false;
    s.poes = PoeSouls::Dungeon;
    EXPECT_FALSE(check_included(category_bit("Bug Reward"), s));
    // A shop purchase sold by an NPC answers to Shop Items, not Gifts From NPCs.
    s.gifts = true;
    EXPECT_FALSE(check_included(CatNpc | CatShop, s));
    s.shop = true;
    s.gifts = false;
    EXPECT_TRUE(check_included(CatNpc | CatShop, s));
    EXPECT_FALSE(check_included(CatNpc, s));
    EXPECT_TRUE(check_included(CatPoe | CatDungeon, s));
    EXPECT_FALSE(check_included(CatPoe | CatOverworld, s));
}
