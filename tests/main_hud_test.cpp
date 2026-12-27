#include "main_hud.hpp"

#include <gtest/gtest.h>

using dsc::effective_main_hud;
using dsc::MainHud;

TEST(MainHud, HeartsAreAlwaysOnOneOfTheScreens) {
    EXPECT_EQ(effective_main_hud(MainHud::HideAll, true), MainHud::HeartsAndButtons);
    // The Wii U layout shows them itself.
    EXPECT_EQ(effective_main_hud(MainHud::HideAll, false), MainHud::HideAll);
}

TEST(MainHud, OtherLevelsAreKept) {
    for (const bool layout3ds : {false, true}) {
        for (const MainHud m : {MainHud::HeartsAndButtons, MainHud::ShowAll,
                 MainHud::HeartsAndItemButtons}) {
            EXPECT_EQ(effective_main_hud(m, layout3ds), m);
        }
    }
}

TEST(MainHud, ItemButtonsStayOnlyWithTheirLevel) {
    EXPECT_TRUE(dsc::keeps_item_buttons(MainHud::HeartsAndItemButtons));
    EXPECT_TRUE(dsc::keeps_hearts_and_buttons(MainHud::HeartsAndItemButtons));
    EXPECT_TRUE(dsc::keeps_hearts_and_buttons(MainHud::HeartsAndButtons));
    for (const MainHud m : {MainHud::HideAll, MainHud::HeartsAndButtons, MainHud::ShowAll}) {
        EXPECT_FALSE(dsc::keeps_item_buttons(m));
    }
}

// The levels are stored in the user's config by number.
TEST(MainHud, StoredValuesAreStable) {
    EXPECT_EQ(static_cast<int>(MainHud::HideAll), 0);
    EXPECT_EQ(static_cast<int>(MainHud::HeartsAndButtons), 1);
    EXPECT_EQ(static_cast<int>(MainHud::ShowAll), 2);
    EXPECT_EQ(static_cast<int>(MainHud::HeartsAndItemButtons), 3);
}
