# desktop_host: testing the desktop second screen without the game

Dusklight only runs a mod's `mod_update` from the game's frame loop, so without a game disc the
desktop second screen never executes. `desktop_host` is a small stand-in for Dusklight that runs
the mod's desktop code anyway, against the real libraries:

| Mod source (compiled in unchanged) | What it does | Exercised against |
|---|---|---|
| `src/desktop_window.cpp` | the window: create, show, remember position/size, borderless, close | real SDL3 windows |
| `src/present.cpp` | blitting the companion canvas into the window | real Dawn (WebGPU), Vulkan via lavapipe |
| `src/desktop_mouse.cpp` | mouse → touch, wheel → zoom, via an SDL event watch | real X11 input from xdotool |

| `src/screen.cpp`, `src/touchveil/*` | the output choice; the Touchveil touch app (GPU readback, libtouchveil, fingers) | real Dawn compute, real libtouchveil and PipeWire (`touchveil_test.py`) |

The services those files call are implemented in `host_services.cpp` the way Dusklight
implements them (v2.0.1, `src/dusk/mods/svc/window.cpp` and `gfx.cpp`): `WindowService` is a thin
layer over SDL3, a present target is a Dawn surface configured to the window's pixel size, and
the render callback records into a frame encoder that is submitted and presented afterwards.
`HookService::resolve` hands out the real SDL3 functions, just as the game's symbol manifest
would.

The test picture is rendered at exactly the size the dashboard would be
(`dsc::layout::aux_canvas`, shared with `multiscreen_display.cpp`), so windows whose shape the dashboard
cannot follow are letterboxed here just as they are in the game.

Where the companion dashboard would draw, `main.cpp` draws a test pattern instead: red, green,
blue and yellow quadrants, plus a white square wherever the last tap landed. Everything between
that texture and the pixels on screen is the mod's real code.

**Not covered here:** the dashboard itself, the game hooks and anything else that needs the game
running. That still has to be tried in Dusklight with a real disc.

## Running the self-test

Needs Linux with `Xvfb`, `xdotool`, ImageMagick (`import`), the lavapipe Vulkan driver
(`mesa-vulkan-drivers`) and the X11 development headers for SDL. Run from the repository root,
with the Dusklight checkout in `extern/dusklight` (see the main README):

```sh
sudo apt-get install xvfb xdotool imagemagick mesa-vulkan-drivers libx11-dev libxext-dev
cmake -S tests/desktop_host -B build-host -G Ninja
cmake --build build-host
python3 tests/desktop_host/selftest.py build-host/desktop_host --screenshots shots/
```

`selftest.py` starts a private Xvfb display and checks, as a person at the second monitor would:

1. the window appears with its title and default size, and the mod reports the surface size
2. it draws correctly: each quadrant has the right colour, and the canvas reaches the window edges
3. a click arrives as touch down + up at the right normalised position, and the canvas reacts
4. a drag arrives as down / move / up, two wheel notches as a 1.21× zoom
5. clicks on the game's main window or the bare desktop are ignored
6. resizing the window resizes the canvas, which keeps filling it
7. in a window too wide for the dashboard's canvas (2400x600) the picture is letterboxed, a
   click lands where the picture is drawn (not where it would be if it filled the window), the
   marker appears under the mouse, and clicks on the black bars are ignored (UI size *Fit window*);
   with the default *Normal* the same window gets a wider layout instead of bars, a taller window
   draws the 448-unit layout bigger, and *Roomy* gives the same window smaller units and more room
8. moving and resizing are saved, and a second run reopens the window where it was left
9. turning on *Borderless window* recreates the window, which keeps drawing in the same place
10. switching the window off and on works; the close button turns it off without ending the game
11. no WebGPU errors, and the mod leaves no window or present target behind

`--screenshots DIR` saves the screen after each step; `--keep` keeps the logs.

## Testing the Touchveil output

`touchveil_test.py` runs the same host with the Touchveil output and plays Touchveil around it:
a private PipeWire and WirePlumber, a stand-in for Touchveil's daemon socket (so *Auto* picks
Touchveil), GStreamer's `pipewiresrc` to look at the picture, and the touch socket the mod
listens on, where it sends what Touchveil sends (`hello`, `shown`, `down`/`move`/`up`, `cancel`,
`hidden`). `GfxService::push_compute` is implemented here as in Dusklight (the task gets an
encoder that is submitted before the frame's presents).

```sh
sudo apt-get install pipewire wireplumber gstreamer1.0-pipewire gstreamer1.0-tools dbus
python3 tests/desktop_host/touchveil_test.py build-host/desktop_host path/to/libtouchveil.so
```

## Running it by hand

```sh
Xvfb :99 -screen 0 2560x1080x24 &
DISPLAY=:99 VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json \
  build-host/desktop_host --config /tmp/host.cfg --frames 600 --set 120:window_borderless=true
```

On a desktop with a real X11 session, drop the `Xvfb`/`DISPLAY`/`VK_ICD_FILENAMES` parts. A
second window titled *Dusklight - Second Screen* opens next to an empty stand-in for the game's main
window. Click into it and the white marker follows. Options:

| Option | Meaning |
|---|---|
| `--frames N` | quit after N frames (default: run until told to quit) |
| `--config FILE` | persist the mod's config vars between runs, like Dusklight's `config.json` |
| `--set FRAME:NAME=VALUE` | at frame FRAME, set a config var as the Mods panel would (`true`/`false` or an integer) |
| `--control FILE` | poll FILE for appended `set NAME=VALUE` / `quit` lines (used by the self-test) |

The config vars are `window_show`, `window_borderless` (both on the Mods panel), and
`window_placed`, `window_x`, `window_y`, `window_width`, `window_height` (written by the mod after a drag).
