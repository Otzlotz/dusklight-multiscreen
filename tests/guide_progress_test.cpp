// Guide "you are here" chapter (src/guide/progress.hpp).
//
// The marker used the current place alone, and Twilight Princess revisits places across
// chapters: upstream issue #2 reported it jumping back to 1.8 after 2.3 and ahead to chapter 5
// at the end of chapter 3. These pin the reported cases and the ones the fix must not break.

#include "guide/progress.hpp"

#include <gtest/gtest.h>

namespace {

using dusk::guide::ceilingFor;
using dusk::guide::ChapterInputs;
using dusk::guide::resolveChapter;

// Chapters with a progress signal, as multiscreen_guide.cpp builds them: sections mapped for 1-4,
// dungeon clears opening 5, 8, 11, 14, 16, 18, 20, 21.
constexpr int kSignals[] = {1, 2, 3, 4, 5, 8, 11, 14, 16, 18, 20, 21};
constexpr int kSignalCount = static_cast<int>(sizeof(kSignals) / sizeof(kSignals[0]));

int chapter(int stageChapter, bool dungeon, int floor) {
    return resolveChapter(
        ChapterInputs{stageChapter, dungeon, floor, ceilingFor(floor, kSignals, kSignalCount)});
}

TEST(GuideChapter, Issue2_BackInOrdonAfterMeetingZelda) {
    // 2.3 done (floor 2); Midna drops you at the Ordon Spring, a chapter 1 place.
    EXPECT_EQ(chapter(1, false, 2), 2);
}

TEST(GuideChapter, Issue2_HyruleFieldAtTheEndOfChapter3) {
    // Chapter 3 progress (floor 3); the field outside Faron Woods is a chapter 5 place.
    EXPECT_EQ(chapter(5, false, 3), 3);
}

TEST(GuideChapter, FaronWoodsDuringChapter1) {
    // You rescue Talo in Faron Woods (a chapter 3 place) while still in chapter 1.
    EXPECT_EQ(chapter(3, false, 1), 1);
}

TEST(GuideChapter, EnteringADungeonCountsBeforeItsFirstItem) {
    // In the Forest Temple with only chapter 3 done: being inside is proof of chapter 4.
    EXPECT_EQ(chapter(4, true, 3), 4);
}

TEST(GuideChapter, AClearedDungeonRevisitedDoesNotDragTheMarkerBack) {
    EXPECT_EQ(chapter(4, true, 8), 8);
}

TEST(GuideChapter, PlacesWithinTheCurrentStretchStillRefine) {
    // Forest Temple cleared (floor 5); chapters 5-7 have no signal of their own.
    EXPECT_EQ(chapter(5, false, 5), 5);  // Kakariko
    EXPECT_EQ(chapter(7, true, 5), 7);   // Goron Mines
    EXPECT_EQ(chapter(9, false, 5), 5);  // Lake Hylia, too early: stays on the story
}

TEST(GuideChapter, FreshSave) {
    EXPECT_EQ(chapter(1, false, 0), 1);  // Ordon, nothing done yet
    EXPECT_EQ(chapter(3, false, 0), 1);  // the game starts in chapter 1
    EXPECT_EQ(chapter(0, false, 0), 0);  // unlisted place, nothing known
}

TEST(GuideChapter, UnlistedPlaceShowsTheStoryChapter) {
    EXPECT_EQ(chapter(0, false, 11), 11);
}

TEST(GuideChapter, CeilingIsOneBeforeTheNextSignalledChapter) {
    EXPECT_EQ(ceilingFor(0, kSignals, kSignalCount), 1);
    EXPECT_EQ(ceilingFor(1, kSignals, kSignalCount), 1);
    EXPECT_EQ(ceilingFor(4, kSignals, kSignalCount), 4);
    EXPECT_EQ(ceilingFor(5, kSignals, kSignalCount), 7);
    EXPECT_EQ(ceilingFor(21, kSignals, kSignalCount), 0);  // nothing left: no bound
}

}  // namespace
