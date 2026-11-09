#pragma once

// Which guide chapter the player is in, from where they are AND how far the story has got.
//
// The place alone is not enough: Twilight Princess sends you back to earlier areas and through
// later ones early. After meeting Zelda (2.3) Midna returns you to the Ordon Spring, a chapter 1
// place; in chapter 3 the way out of Faron Woods crosses Hyrule Field, a chapter 5 place; in
// chapter 1 you already rescue Talo in Faron Woods, a chapter 3 place. Going by the stage put the
// marker on 1.8 and on chapter 5 in exactly those spots (upstream issue #2).
//
// So the story sets the range and the place only picks within it:
//   floor    the furthest chapter the save shows progress in: a completed section of it, or the
//            dungeon before it cleared. At least 1, the game starts in chapter 1.
//   ceiling  one before the next chapter that has its own progress signal and has not started.
//            Before any chapter 2 section is done you are in chapter 1, wherever you walk.
//   stage    used when it falls inside [floor, ceiling]. Being inside a dungeon is proof on its
//            own, so a dungeon's chapter counts from the moment you enter (before its first
//            item), as long as the story is not already past it.
//
// Pure: no game headers, so tests/ checks the reported cases directly.

namespace dusk::guide {

struct ChapterInputs {
    int stageChapter;    // chapter of the current place, 0 if the place is not listed
    bool stageIsDungeon; // the current place is a dungeon
    int storyFloor;      // furthest chapter with progress in the save, 0 if none
    int ceiling;         // last chapter reachable without new progress, 0 = no upper bound
};

// 0 only when nothing is known at all (unlisted place on a save with no progress).
inline int resolveChapter(const ChapterInputs& in) {
    const int floor = in.storyFloor > 0 ? in.storyFloor : (in.stageChapter > 0 ? 1 : 0);
    if (in.stageChapter > 0 && in.stageChapter >= floor) {
        if (in.stageIsDungeon) {
            return in.stageChapter;  // standing in it: no doubt which chapter this is
        }
        if (in.ceiling == 0 || in.stageChapter <= in.ceiling) {
            return in.stageChapter;
        }
    }
    return floor;  // an earlier area revisited, a later area crossed early, an unlisted place
}

// The ceiling for a given floor: one before the first chapter above it that has a progress
// signal. `signalChapters` lists every chapter that has one (sections mapped, or a milestone that
// opens it), in any order. 0 when no such chapter lies above the floor.
inline int ceilingFor(int floor, const int* signalChapters, int count) {
    if (floor < 1) {
        floor = 1;  // the game starts in chapter 1; never read "no progress" as "no bound"
    }
    int next = 0;
    for (int i = 0; i < count; ++i) {
        const int c = signalChapters[i];
        if (c > floor && (next == 0 || c < next)) {
            next = c;
        }
    }
    return next > 0 ? next - 1 : 0;
}

}  // namespace dusk::guide
