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
        for (const MainHud m : {MainHud::HeartsAndButtons, MainHud::ShowAll}) {
            EXPECT_EQ(effective_main_hud(m, layout3ds), m);
        }
    }
}
