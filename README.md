# Dusklight Dual Screen Companion

> **Note:** this mod was developed with the help of Claude (Anthropic's AI assistant): the port of
> the fork's companion code, the hook layer and the Android plumbing were written with it and
> verified on hardware.

A [Dusklight](https://github.com/TwilitRealm/dusklight) mod that puts a companion dashboard on the
second screen of dual-screen Android handhelds (developed and tested on the AYN Thor): HUD status strip, hearts,
button cluster, interactive map (pan/pinch), items, quest and collection pages, an offline walkthrough
reader with an in-app browser to fetch guides, touch item buttons, warp and transform buttons, screen
dimming in step with the main screen.

It is a port of the dual-screen companion from the [igawa6/dusklight](https://github.com/igawa6/dusklight)
fork into a **pure mod**: no changes to Dusklight itself. The fork's game-source edits are replaced by
HookService hooks, its aurora aux window by a GfxService present target on an `android.app.Presentation`,
and its Java by a DEX that the mod loads at runtime.

**Desktop (experimental):** on Windows, macOS and Linux the second screen is a window you drag onto
another monitor, in the spirit of the Wii U GamePad in *Twilight Princess HD*. The mouse stands in for
touch (click = tap, drag = pan, wheel = zoom). See [Desktop](#desktop) below.

## Requirements

- Dusklight **v2.0.1** installed on the device (the hooks are matched to that release's binary).
- A dual-screen Android device whose second screen is a normal secondary display (as on the Thor).
  The dashboard lays itself out from the second screen's aspect ratio and renders at its native
  resolution (clamped to 320–2048 px per side); only the Thor's 8:7 panel has been tested.
- To build: Android SDK (a `build-tools` with `d8`, a `platforms/android-*`), NDK r27, a JDK 17, CMake ≥ 3.25, Ninja.

## Building

```bash
git clone --recurse-submodules=extern/dusklight <this repo>
cd dusklight-dualscreen-companion
git -C extern/dusklight submodule update --init extern/aurora   # Dawn header provider
export ANDROID_HOME=~/Library/Android/sdk
cmake -S . -B build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$ANDROID_HOME/ndk/27.2.12479018/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
# -> build/mods/dev.siggemckvack.dualscreen_companion.dusk
```

The SDK downloads a link stub for the game binary automatically. Install the `.dusk` by copying it
into Dusklight's `mods/` folder (with a shared data folder: `adb push build/mods/dev.siggemckvack.dualscreen_companion.dusk
/sdcard/Dusklight/mods/`) and enable it in the Mods panel.

## Desktop

Build as above without the Android toolchain (`cmake -S . -B build -G Ninja && cmake --build build`;
no Android SDK or JDK needed) and copy the `.dusk` into Dusklight's `mods/` folder.

- A window titled *Dusklight - Second Screen* opens. Drag it onto your second monitor and size it;
  position and size are remembered. *Borderless window* in the Mods panel removes the title bar.
- Closing the window turns the second screen off and puts the HUD back on the main screen; turn it
  back on with *Second screen window* in the Mods panel.
- The dashboard lays itself out from the window's aspect ratio, like it does for the Thor's panel.
- Mouse: click = tap, drag = pan or scroll, wheel = zoom the map or scroll the list under the
  pointer. The map also has - / + buttons beside Reset.
- **Map: Area / World.** In the field, the switch top-right of the map shows either the local area
  map or the whole world map: the pause map's region pictures, unvisited regions dimmed, with a
  marker where you are. Zoom, pan and Reset work on both. Tap a region to glide onto it and see
  its name; tap it again, empty space or Reset for the whole world. (Not yet checked in the real
  game.)
- The window never takes keyboard focus, so clicking it does not pause the game ("Pause on focus
  lost") or take keys away from it.

How it differs from Android (`src/desktop_window.cpp`, `src/desktop_mouse.cpp`):

- `WindowService` + `register_window_present_target` replace the Presentation, the DEX and
  `jni_bridge.cpp`; `present.cpp` blits into the window the same way it blits into the panel.
- **UI size** (Mods panel): *Small*, *Normal* (default), *Large* and *Extra large* keep the
  dashboard's buttons and text at a fixed size and let a bigger window give the layout more room:
  header, tabs and the side column stay put, the content area (map, items, pages) grows. The
  picture always has the window's shape, so there are no black bars. Sizes follow the monitor's
  scaling (200% on a 4K screen looks like 100% on a 1080p one). *Fit window* is the handheld
  behaviour: a fixed 448-unit-tall layout zoomed to the window, letterboxed if the shape is
  outside what it can follow. The rule lives in `src/canvas_layout.hpp`; Android is unchanged.
- Clicks are mapped through the same fit the picture is drawn with (`canvas_layout.hpp`, shared
  by `present.cpp` and the mouse code), so they land where things are drawn; clicks on black bars
  are ignored.
- Known limitation: the game's own special-action panels (grass melody, sumo, fishing controls)
  are laid out for the main screen and stretched to the dashboard's width, so on a very wide
  window with an expanding UI size they come out larger than intended.
- Mouse input comes from an SDL event watch resolved from the symbol manifest, because
  `WindowService` reports no pointer events; the window is made non-focusable the same way
  (`SDL_SetWindowFocusable`). Every SDL function used is present in the v2.0.1 Linux binary; if
  one cannot be resolved the window still works, it just takes no clicks or can take focus.
- Not available yet: the in-app guide browser (guides still import from `guides/import`), haptics,
  battery display.
- Not yet tested on real hardware or against a desktop Dusklight build: the hooks were matched to
  the Android binary of v2.0.1.

### Testing the desktop path

Dusklight only runs mods from the game's frame loop, so the desktop window cannot be tried without
a game disc. [`tests/desktop_host`](tests/desktop_host/README.md) is a small stand-in for Dusklight
that runs `desktop_window.cpp`, `desktop_mouse.cpp` and `present.cpp` unchanged against real SDL3
and Dawn. Its self-test (in CI, under Xvfb) checks that the window appears, draws a test canvas
correctly, maps clicks/drags/wheel to the right touch positions, follows resizes, remembers its
place, and closes cleanly. The dashboard itself and the game hooks still need the real game.

### Checking in the game

Dusklight loads mods only after a valid disc has been selected (the prelaunch screen blocks
before `mods_init`), so the in-game half needs your own disc image. One command runs Dusklight
with a throwaway data folder, only this mod, and `--stage F_SP103` (straight into Ordon Village):

```sh
scripts/ingame_check.sh path/to/dusklight build/mods/dev.siggemckvack.dualscreen_companion.dusk \
    path/to/game.rvz            # add --headless to run on Xvfb, --keep to keep playing
```

It checks that the loader reports the mod active with no failure, the second-screen window
appears, it shows the dashboard (not a flat colour), a click on the tab row changes it, and the
mouse bridge resolved SDL from the symbol manifest. Screenshots and Dusklight's log are kept.
Linux/X11; on Windows or macOS check the same points by hand.

Host-side unit tests (the guide converter) run without any of that:

```sh
cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests
```

## Settings (Mods panel)

- **Layout** — *Wii U style* (whole HUD on the bottom screen) or *3DS style* (hearts and A/B stay on
  the main screen, the bottom screen becomes a control surface).
- **Haptic feedback** (Android), **FPS counter on bottom screen**, **Walkthrough guide** (+ *Get a
  guide* opens the in-app browser, Android only).
- **Keep HUD on main screen** — leave the game's own HUD on the main screen as without this mod
  (for HUD mods such as Twilight HD); the second screen still shows everything.
- Desktop only: **Second screen window**, **Borderless window**, **UI size**.

## Randomizer checks on the map (Dusklight Item Tracker)

With the [Dusklight Item Tracker](https://github.com/Aldeus-Vip/Item_Tracker_Mod_for_Dusklight_Randomizer)
by Aldeus-Vip installed (in Dusklight's mod installer; it needs the Dusklight Randomizer), the
second screen's map marks every randomizer check of the current area: **gold** while open,
**grey** once collected. Works on the area map and on dungeon maps (the floor being shown).
Toggle with **Randomizer checks on map**; if you changed the tracker's port in its own panel, set
**Item Tracker port** to match.

How it works (`src/tracker/`):

- The tracker serves its data over plain HTTP on the loopback interface (default
  `http://127.0.0.1:38100/`, its `docs/protocol.md`). Dusklight's `HttpService` only speaks HTTPS,
  so the companion opens a `NetService` TCP stream and sends the GET itself
  (`tracker_client.cpp`); `NetService` is an optional import, so the mod loads without it.
- It asks `/check-places` every few seconds while the tracker is still reading the game files,
  then keeps the places and stops asking. With no tracker running the connection is refused and
  retried every 15 seconds, quietly.
- Where a check is comes from the tracker (map coordinates, the same ones the companion's maps
  use). Whether it is collected is read from the save, with the flags its key names
  (`chest:<stage>:<box>`, `freestanding:<stage>:<item bit>`, `poe:<stage>:<switch>`).
- `tracker_protocol.cpp` (HTTP parsing, the JSON, the keys) has unit tests; the desktop self-test
  runs the client against a fake tracker. Not yet checked against the real tracker in the game.

### With reachability: TPTracker

[TPTracker](https://github.com/mtrevor2/TP_Tracker) (mikey022, also in the mod installer) works out
which checks are reachable with your items and seed settings. It does not share that with other
mods yet, so this repository proposes a small service for it
([`integrations/tptracker/README.md`](integrations/tptracker/README.md), interface in
`src/tracker/tptracker_api.h`). The companion already imports it as optional: as soon as TPTracker
exports it, the map shows **gold** for reachable, **pale gold** for unknown, **dark grey** for not
reachable yet and **small grey** for collected, and prefers it over the Item Tracker. Until then
nothing changes.

## Upstream issues (SiggeMcKvack/dusklight-dualscreen-companion)

| Issue | Status here |
|---|---|
| #1 real item slots for I/II | Slot I was already fixed upstream (v0.1.3). Slot II stays the X/Y exchange: its natural button bit is B, which the game uses. |
| #2 guide marker jumps to the wrong chapter | Fixed: the story progress sets the chapter range, the place only picks within it (`src/guide/progress.hpp`, unit-tested with the reported cases). |
| #3 Midna button fires the Z item when Call Midna is moved | Fixed: with Call Midna bound, the button presses that action (`midna_bind` in `src/hooks.cpp`). |
| #3 option to keep the HUD on the main screen | Added: *Keep HUD on main screen*. |
| #3 the Z item shows on slot I with Twilight HD | Both mods use save slot index 2 for a third item button, so slot I *is* Twilight HD's Z slot. Twilight HD only detects a companion compiled into the game (igawa6's fork), not this mod, so it cannot hand the slot over. Open. |
| #3 missing A/B/Z graphics with Twilight HD in the Wii U layout | Not reproduced (needs the game and Twilight HD). Open. |


## How it works

- `src/jni_bridge.cpp` — obtains a `JavaVM` through `SDL_GetAndroidJNIEnv` (resolved from the symbol
  manifest; falls back to hooking SDL's `Java_*` entry points), loads the embedded DEX with
  `InMemoryDexClassLoader`, binds natives with `RegisterNatives`.
- `java/` — `Presentation` on the secondary display hosting a `SurfaceView` (non-focusable so the
  gamepad stays with the game), touch/pinch forwarding, battery, display hot-plug.
- `src/present.cpp` — `WGPUSurface` from the `ANativeWindow`, registered as a GfxService present target;
  aspect-fit blit with the dim as a blend constant. Surface loss blocks `surfaceDestroyed` until the
  swapchain is dropped (presenting to a dead surface is a fatal device loss).
- `src/companion/` — the fork's companion sources, ported; `dualscreen.cpp` renders the dashboard into a
  GfxService offscreen pass from the `FRAME_BEFORE_HUD` / `FRAME_AFTER_HUD` stage hooks.
- `src/include/dusk/game_access.h` + `src/game_access.cpp` — the fork's added game-class accessors on
  data-free "access" subclasses (`ga::cast(x)->method()`).
- `src/hooks.cpp` — the fork's game-source edits as pre/post hooks (HUD partition, pulses, A/B corner
  shift, meter lifecycle, contextual panels, minimap, pad injection, scene changes, gear reload pump).
- `src/slots.cpp` — slot I/II substitute (see below). `src/config.cpp` — settings + Mods panel.

## Differences from the fork

- **No swap-screens** (needs a launcher Activity). The guide reader and its in-app browser are
  ported; the import worker does not fetch images over HTTP (the browser hands them over when it
  saves a page).
- **Slot I is a real item button; slot II is routed through Y.** Slot I uses save select index 2,
  whose button bit (`BTN_Z`) no item code reads, so the mod injects it after the pad is sampled and
  teaches the small item-button functions in `daAlink_c` about index 2 — the item equips, holds and
  fires like one on X or Y, and the binding lives in the save. (Thanks to the reporter of issue #1
  and to [OTPR26/twilight-hd-hud](https://github.com/OTPR26/twilight-hd-hud), which does the same
  for its third slot. Note that both mods would claim index 2, so they cannot both own it.)
  Slot II has no equivalent: index 3's bit is `BTN_B`, which the game really uses. A slot II press
  therefore *exchanges* the slot's item with the Y button, presses Y and leaves the item there
  (restoring the binding on release would unequip worn items); the item that was on Y takes the
  slot, and pressing again swaps back. The fork's four real item buttons need wider button masks
  and a renumbered bit enum in `daAlink_c` — that part is still a game change, not a mod one.
- The vessel-of-light glow animates per frame rather than per game tick.

## License

CC0, like Dusklight and the fork it is ported from. The companion code is igawa6's work.
