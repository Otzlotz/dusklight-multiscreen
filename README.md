# Dusklight Multiscreen

> **Note:** this mod was developed with the help of Claude (Anthropic's AI assistant).

A [Dusklight](https://github.com/TwilitRealm/dusklight) mod that puts a companion dashboard in a
second window for a second monitor on Windows, macOS and Linux, in the spirit of the Wii U GamePad
in *Twilight Princess HD*: HUD status strip, hearts, button cluster, interactive map (pan, wheel,
pinch, zoom buttons, whole-world view), items, quest and collection pages, an offline walkthrough
reader, touch/mouse item buttons, warp and transform buttons, randomizer checks on the map, screen
dimming in step with the main screen.

**This is the desktop continuation of an Android mod.** Dusklight Multiscreen is built on the
groundwork and inspiration of the
[Dual Screen Companion](https://github.com/SiggeMcKvack/dusklight-dualscreen-companion) by
SiggeMcKvack, a port of the dual-screen companion from the
[igawa6/dusklight](https://github.com/igawa6/dusklight) fork into a **pure mod** (no changes to
Dusklight itself) for dual-screen Android handhelds such as the AYN Thor. That mod is what to use
on Android; this one is desktop only and does not build for Android or iOS.

## Requirements

- Dusklight **v2.0.1** (the hooks are matched to that release's binary).
- A second monitor, or any space to put a second window. The dashboard lays itself out from the
  window's aspect ratio.
- To build: a C++20 compiler, CMake >= 3.25, Ninja. No Android SDK or JDK.

## Building

```bash
git clone --recurse-submodules=extern/dusklight <this repo>
cd dusklight-multiscreen
git -C extern/dusklight submodule update --init extern/aurora   # Dawn header provider
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
# -> build/mods/com.otzlotz.dusklight_multiscreen.dusk
```

The SDK downloads a link stub for the game binary automatically. Copy the `.dusk` into Dusklight's
`mods/` folder (Linux: `~/.local/share/TwilitRealm/Dusklight/mods`) and enable it in the Mods
panel.

### Releases

Every merge into `main` publishes a GitHub release with the `.dusk` for Linux, Windows and macOS
attached (`.github/workflows/release.yml`), tagged `v<version>-b<commit count>`. The Linux
builds contain `libtouchveil`, built from [Touchveil](https://github.com/Otzlotz/Touchveil) at the
commit named in the workflow. On a pull request the same file is attached to the workflow run as
`mod-combined`. A release for only your own platform can be made without GitHub Actions, from any
machine with a signed-in `gh`:

```bash
scripts/release.sh             # --dry-run builds and checks without publishing
```

## Desktop

- A window titled *Dusklight - Second Screen* opens. Drag it onto your second monitor and size it;
  position and size are remembered. *Borderless window* in the Mods panel removes the title bar.
- Closing the window turns the second screen off and puts the HUD back on the main screen; turn it
  back on with *Open window* in the Mods panel.
- The dashboard lays itself out from the window's aspect ratio.
- Mouse: click = tap, drag = pan or scroll, wheel = zoom the map or scroll the list under the
  pointer. The strip on the map's right edge has + and - with Reset (the target) between them. On a touch screen, two fingers pinch-zoom
  the map.
- **The map fills its window.** The second screen renders its own map in the shape and resolution of
  the map window instead of enlarging the game's square minimap, in the field and in dungeons. It
  starts with the room you are in fitted to the window. Zoom out (wheel, pinch, -) until the whole
  area is visible, zoom in up to 6x, drag anywhere on it to move. In stages made of several outdoor
  rooms, such as Hyrule Field, every room you have visited is drawn, not only the current one. A
  view you moved stays where it is when you walk into the next room; Reset returns to the current
  room. The minimap on the main window is not affected. (Not yet checked in the real game.)
- **Map: Area / World.** In the field, the switch top-right of the map shows either the local area
  map or the whole world map: the pause map's region pictures, unvisited regions dimmed, with a
  marker where you are. Zoom, pan and Reset work on both. Tap a region to glide onto it and see
  its name; tap it again, empty space or Reset for the whole world. (Not yet checked in the real
  game.)
- The window never takes keyboard focus, so clicking it does not pause the game ("Pause on focus
  lost") or take keys away from it.

How the window works (`src/desktop_window.cpp`, `src/desktop_mouse.cpp`):

- `WindowService` + `register_window_present_target` give the window; `present.cpp` blits the
  dashboard into it with a letterbox fit and a dim.
- **UI size** (Mods panel): *100 %* (default) draws the 448-unit-tall layout at the window's
  full height, so buttons and text grow with the window and nothing overlaps beyond what the
  layout was designed for; a wider window gives the content area (map, items, pages) more room.
  *75 %* and *60 %* shrink the elements to give the content more room. The picture always has
  the window's shape, so there are no black bars. *Fit window* keeps the handheld behaviour of
  the original: the whole dashboard zoomed to the window, letterboxed if the shape is outside
  what it can follow. The rule lives in `src/canvas_layout.hpp`.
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
- Not available: the in-app guide browser the Android mod has (guides import from
  `guides/import`), haptics, battery display.
- The hooks were matched to the v2.0.1 binary and the window has been run on Linux with it; the
  Windows and macOS paths are untested.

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
scripts/ingame_check.sh path/to/dusklight build/mods/com.otzlotz.dusklight_multiscreen.dusk \
    path/to/game.rvz            # add --headless to run on Xvfb, --keep to keep playing
```

It checks that the loader reports the mod active with no failure, the second-screen window
appears, it shows the dashboard (not a flat colour), a click on the tab row changes it, and the
mouse bridge resolved SDL from the symbol manifest. Screenshots and Dusklight's log are kept.
Linux/X11; on Windows or macOS check the same points by hand.

The Touchveil output has a test of its own on the same host:
[`tests/desktop_host/touchveil_test.py`](tests/desktop_host/touchveil_test.py) plays Touchveil's
part (a private PipeWire, the touch socket, a stand-in for Touchveil's socket) and checks the
picture that arrives, taps, drags, pinches, shown/hidden, a new picture size and switching back
to the window. It needs a built `libtouchveil.so`:

```sh
python3 tests/desktop_host/touchveil_test.py build-host/desktop_host path/to/libtouchveil.so
```

Host-side unit tests (the guide converter, the finger gestures) run without any of that:

```sh
cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests
```

## Touchveil (Linux)

On Linux the second screen can also be a **[Touchveil](https://github.com/Otzlotz/Touchveil)
touch app** instead of a window: Touchveil (a touch manager for Hyprland) shows the dashboard
fullscreen on its touchscreen and hands every finger on it to the mod, multitouch included. It
lists the dashboard under *Touch apps* as **Dusklight** and, when the game starts, asks whether
to show it (*Show*, *Always show*, *Not now*). Touchveil's panel gesture lays its panel
over the dashboard, which keeps running; *Leave app* there leaves it, and the HUD goes back to
the main window until the dashboard is shown again.

- **Show second screen on** (Mods panel): *Auto* (default on Linux) offers the dashboard to
  Touchveil while it runs and looks again every few seconds, so starting or quitting Touchveil
  while the game runs is noticed. *Touchveil* always offers it, *Window* never does. Either way
  the window stays until Touchveil actually shows the dashboard (*Show* in its box, or picked
  under *Touch apps*), so *Not now* does not leave the dashboard nowhere; after that Touchveil is
  the second screen until it goes away.
- **Picture size**: *Automatic* (default) takes the touchscreen's size, at most 2560
  pixels on the longer side, and follows it when it changes while the dashboard is not shown. That
  needs a Touchveil and a `libtouchveil.so` with `tv_screen_size` (version 5); with older ones it
  is 1280 x 720. Otherwise pick the shape of the touchscreen (16:9, 16:10, 32:9 for a Xeneon Edge,
  ...); Touchveil fits the picture into the screen keeping its shape, so another one leaves black
  bars. *Custom* takes `touchveil_width` / `touchveil_height` from the config file. **UI size**
  applies here too.
- **Ask to show at game start**, **Frame rate** (30 by default; 15 or 60).
- Needs PipeWire and `libtouchveil.so`, Touchveil's SDK (`cargo build -p touchveil-sdk
  --profile sdk`, `target/sdk/`; with `--release` an internal error would end the game, in the Touchveil repository). The mod never links it: it loads it when Touchveil is wanted, from
  `$DUSKLIGHT_TOUCHVEIL_LIBRARY`, then from the mod's own package, then from the system. Build
  the mod with `-DDSC_TOUCHVEIL_LIBRARY=path/to/libtouchveil.so` to put it in the `.dusk`; the
  released one has it.
  Without it (or without PipeWire) the window is used, as before.

How it works (`src/screen.cpp`, `src/touchveil/`):

- `screen.cpp` picks the output; exactly one of them owns the dashboard (its size and whether it
  is shown). Everything else in the mod only hands it the dashboard's picture and takes touches.
- `frame_readback.cpp` reads the dashboard back from the GPU: a compute task on the game's own
  frame encoder (`GfxService::push_compute`) scales it into the picture size (same letterbox fit
  as the window), applies the dim and packs RGBA8 into a buffer that is mapped once the frame is
  submitted; the same pattern as Aurora's depth peek. Nothing waits on the GPU.
- `touchveil_screen.cpp` owns the Touchveil surface (`tv_open`, `tv_submit_rgba`, events):
  shown/hidden switch the dashboard, fingers go through `touch_input.hpp`'s `FingerGestures`,
  which turns them into the companion's pointer, cancel and pinch.
- `touchveil_lib.cpp` loads libtouchveil with `dlopen` (header `src/include/touchveil/touchveil.h`,
  MIT OR Apache-2.0, from touchveil-ai).

## Settings (Mods panel)

**HUD**

- **Second screen layout**: *Wii U style* (the whole HUD on the second screen) or *3DS style*
  (hearts and A/B are left to the main window, the second screen becomes a control surface).
- **HUD on main window**: *Hide all* (with 3DS style, which has no hearts, the same as the next
  one), *Hearts and A/B* (nothing else of the HUD; the default), *Hearts, A/B and X/Y* (the X/Y item
  buttons and Midna stay beside them, with ammo count and oil gauge, in the game's own
  arrangement) or
  *Show all* (the game's own HUD untouched as without this mod, for HUD mods such as Twilight
  HD). The second screen shows everything its layout has either way.

**Map and guide**

- **Randomizer checks on map**, **Item Tracker port**, **Walkthrough guide**.

**Display**

- **Show second screen on** (Linux: *Auto*, *Touchveil*, *Window*; see Touchveil above).
- **Open window**, **Borderless window** (greyed out while Touchveil shows the dashboard),
  **UI size**.

**Touchveil** (Linux; greyed out while Touchveil is not in use)

- **Picture size**, **Ask to show at game start**, **Frame rate**.

**Diagnostics**

- **FPS counter on second screen** (besides Dusklight's own).

## Randomizer checks on the map

The second screen's maps mark every randomizer check of the current area, with PopTracker's
colours:

| Mark | Meaning |
|---|---|
| **green** | in logic: can be collected now |
| **yellow** | can be reached, but only with a trick the seed's logic does not expect |
| **red** (a little smaller) | not reachable with your items yet |
| **light grey** | nothing can tell (no seed found, or it depends on a shuffled entrance) |
| **small, dark** | collected |

Inside a house or cave the map marks the checks of the room and floor you are in. On the area map
outside, the checks of an interior sit at its entrance.

Checks at the same spot (everything inside a cave sits at its entrance) share a mark. It is split
in two when they differ: the best one's colour left, the worst one's right.

**Tap a mark** to open its entry in the TPTracker check guide (see *Second-screen view options*);
*Back* returns to the map. Where several checks are under your finger a list opens first, each
with its colour. The world map shows a mark, the collected/total tally and, in green, how many
checks are in logic for each loading zone of the selected region.

Works on the area map and on dungeon maps (the floor being shown). Toggle with **Randomizer checks
on map**.

What to install:

- **Dusklight Randomizer**: [TPTracker](https://github.com/mtrevor2/TP_Tracker) (mikey022, in the
  mod installer).
- **Archipelago**: the Dusklight Archipelago mod 1.9 or later, and TPTracker for the places and the
  guide.
- With only the
  [Dusklight Item Tracker](https://github.com/Aldeus-Vip/Item_Tracker_Mod_for_Dusklight_Randomizer)
  (Aldeus-Vip), open checks are light grey: it knows where they are, not whether they can be
  reached. If you changed its port in its own panel, set **Item Tracker port** to match.

Not yet checked in the real game.

### How it works (`src/tracker/`)

Sources, best first:

1. **TPTracker's service**, once it exports one: this repository proposes it in
   [`integrations/tptracker/README.md`](integrations/tptracker/README.md) (interface in
   `tptracker_api.h`, imported as optional).
2. **TPTracker's data**: `res/catalogue.json` and `res/positions.json` are read straight from its
   `.dusk` in the mods folder (`zip_read.cpp`, `tptracker_data.cpp`). Collected comes from the
   save's chest, item, switch and event flags. Whether an open check can be reached comes from
   - the **Archipelago mod's tracker service** while one of its saves is played
     (`ap_tracker_api.h`): only the room's checks are shown, with that mod's own answers. Its "not
     yet" turns yellow where this mod's logic finds a way with a trick;
   - otherwise this mod's own logic (`rando_logic.cpp`). It follows the randomizer generator's
     rules over the catalogue's world graph, with the settings of the loaded slot's seed and the
     items in the save (`check_inventory.cpp`). It solves three times: strictly, with tricks
     (*Back Slice as Sword*, *Ball and Chain Webs* and the generator's niche and difficult combat
     rules), and assuming the best about everything it cannot know. A shuffled entrance's
     destination is not read, so what lies behind one is never called unreachable.
3. **The Item Tracker**, over plain HTTP on the loopback interface (default
   `http://127.0.0.1:38100/`, its `docs/protocol.md`). Dusklight's `HttpService` only speaks HTTPS,
   so `tracker_client.cpp` sends the GET itself over the optional `NetService`. It asks
   `/check-places` every few seconds while the tracker is still reading the game files, then keeps
   the places. With no tracker running it retries every 15 seconds, quietly.

`tests/` covers the logic, the mapping to colours, the grouping and the parsers; the desktop
self-test runs the client against a fake tracker.

## Issues from the original Dual Screen Companion (SiggeMcKvack/dusklight-dualscreen-companion)

| Issue | Status here |
|---|---|
| #1 real item slots for I/II | Slot I was already fixed upstream (v0.1.3). Slot II stays the X/Y exchange: its natural button bit is B, which the game uses. |
| #2 guide marker jumps to the wrong chapter | Fixed: the story progress sets the chapter range, the place only picks within it (`src/guide/progress.hpp`, unit-tested with the reported cases). |
| #3 Midna button fires the Z item when Call Midna is moved | Fixed: with Call Midna bound, the button presses that action (`midna_bind` in `src/hooks.cpp`). |
| #3 option to keep the HUD on the main screen | Added: *Show all* in *HUD on main window*. |
| #3 the Z item shows on slot I with Twilight HD | Both mods use save slot index 2 for a third item button, so slot I *is* Twilight HD's Z slot. Twilight HD only detects a companion compiled into the game (igawa6's fork), not this mod, so it cannot hand the slot over. Open. |
| #3 missing A/B/Z graphics with Twilight HD in the Wii U layout | Not reproduced (needs the game and Twilight HD). Open. |


## How it works

- `src/present.cpp` — the window's `WGPUSurface`, registered as a GfxService present target;
  aspect-fit blit with the dim as a blend constant.
- `src/multiscreen/` — the fork's companion sources, ported; `multiscreen_display.cpp` renders the dashboard into a
  GfxService offscreen pass from the `FRAME_BEFORE_HUD` / `FRAME_AFTER_HUD` stage hooks.
- `src/include/dusk/game_access.h` + `src/game_access.cpp` — the fork's added game-class accessors on
  data-free "access" subclasses (`ga::cast(x)->method()`).
- `src/hooks.cpp` — the fork's game-source edits as pre/post hooks (HUD partition, pulses, A/B corner
  shift, meter lifecycle, contextual panels, map render size, pad injection, scene changes, gear reload pump).
- `src/slots.cpp` — slot I/II substitute (see below). `src/config.cpp` — settings + Mods panel.

## Differences from the fork

- **No swap-screens.** The guide reader is ported without its in-app browser; the import worker
  does not fetch images over HTTP.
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

CC0 (public domain, see `LICENSE.md`), like Dusklight, the original Dual Screen Companion and the
fork it came from, so the whole source is open as Dusklight mods are required to be. The companion
code this mod grew from is igawa6's and SiggeMcKvack's work; the additions here (desktop window,
world map, randomizer checks, pinch input) are Otzlotz's, written with Claude.

## Credits

- **igawa6**: the original dual-screen companion in a fork of Dusklight.
- **SiggeMcKvack**: the port of it to a pure Dusklight mod, the Android version and the guide
  reader ([dusklight-dualscreen-companion](https://github.com/SiggeMcKvack/dusklight-dualscreen-companion)).
- **Otzlotz**: Dusklight Multiscreen, the continuation.
- [OTPR26/twilight-hd-hud](https://github.com/OTPR26/twilight-hd-hud) for the third item slot idea;
  TPTracker (mikey022) and the Dusklight Archipelago mod (NoahsMaximum) for the integrations above.

## Second-screen view options

- **World map**: tap a region to zoom into it; each loading zone in it (Hyrule Field, Temple of
  Time, ...) shows its collected/total randomizer checks (needs TPTracker's data). Tap another
  region to switch, tap the selected one or empty space to go back. The name plate shows the
  region's tally. What is inside a house or cave counts at its entrance, and a dungeon has
  its own mark there.
- **Wii U layout**: World / Area, the context button (Warp, Floor, ...) and the transform button
  are stacked in a column left of the window, a third of its height each.
- Zoom (pinch, wheel) keeps the point under your fingers or cursor fixed.
- **TPTracker check guide**: with TPTracker installed, its bundled collection guide (how to reach
  every check, adapted from Gleed's Tracker, MIT) is queued for the walkthrough reader as
  "TPTracker Check Guide", one section per area or dungeon. It is written once to the guide
  import folder (`tptracker-check-guide.html`); delete it from `import/done` to regenerate.
- **Only the checks your seed randomizes**: the Dusklight Randomizer's `settings.yaml` switches
  groups off (Golden Bugs, Sky Characters, Gifts From NPCs, Shop Items, Hidden Skills, Hidden
  Rupees, Freestanding Rupees, Poe Souls); those checks are vanilla and are not marked on the maps.
  Hint signs and Twilit Insects are never marked. The settings are those of the seed the loaded save slot was
  started with (the randomizer's per-slot seed name, then that seed's Anti-Spoiler Log); without
  that, the last generated seed's `settings.yaml`. Loading another slot re-reads them. In an
  Archipelago save the room decides instead.
