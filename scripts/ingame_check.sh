#!/usr/bin/env bash
# In-game check of the desktop second screen, in a real Dusklight with a real disc.
#
# tests/desktop_host covers the window, presentation and input without the game. What only the
# game can show is whether the mod loads in Dusklight, its game hooks install, the dashboard
# draws, and clicks reach it. Dusklight loads mods only after a valid disc is selected, so this
# needs your own disc image.
#
# Usage:
#   scripts/ingame_check.sh <dusklight-binary> <mod.dusk> <disc-image> [--headless] [--keep]
#
#   --headless  run on a private Xvfb display with software rendering (Linux; needs Xvfb,
#               mesa-vulkan-drivers). Without it the game opens on your current X11 desktop.
#   --keep      leave the game running at the end instead of closing it
#
# It runs Dusklight with a throwaway data folder (your config and saves are not touched), only
# this mod in the mods folder, and --stage F_SP103 (Ordon Village) so it lands in gameplay
# without menus. Then it checks:
#   1. the loader reports the mod active and the mod logs no failure
#   2. the second-screen window appears
#   3. it draws: the window is not a flat colour (the dashboard is on it)
#   4. a click in the window changes what is drawn (the dashboard reacts to touch)
#   5. the mouse bridge resolved SDL from the symbol manifest
# Screenshots and Dusklight's log are left in the work folder it prints.
#
# Needs: xdotool, ImageMagick (import, compare), Linux/X11.

set -euo pipefail

if [[ $# -lt 3 ]]; then
    sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
fi
GAME=$(realpath "$1")
MOD=$(realpath "$2")
DISC=$(realpath "$3")
shift 3
HEADLESS=0
KEEP=0
for arg in "$@"; do
    case "$arg" in
        --headless) HEADLESS=1 ;;
        --keep) KEEP=1 ;;
        *) echo "unknown option $arg" >&2; exit 2 ;;
    esac
done

MOD_ID=dev.siggemckvack.dualscreen_companion
TITLE="Dusklight - Second Screen"
WORK=$(mktemp -d -t dusk_ingame_XXXX)
mkdir -p "$WORK/home" "$WORK/mods"
cp "$MOD" "$WORK/mods/"
echo "work folder: $WORK"

failures=0
ok()   { echo "  ok   $*"; }
fail() { echo "  FAIL $*"; failures=$((failures + 1)); }

XVFB_PID=""
GAME_PID=""
cleanup() {
    if [[ $KEEP -eq 0 && -n "$GAME_PID" ]]; then kill "$GAME_PID" 2>/dev/null || true; fi
    if [[ -n "$XVFB_PID" ]]; then kill "$XVFB_PID" 2>/dev/null || true; fi
}
trap cleanup EXIT

if [[ $HEADLESS -eq 1 ]]; then
    export DISPLAY=:93
    Xvfb "$DISPLAY" -screen 0 3200x1200x24 >/dev/null 2>&1 &
    XVFB_PID=$!
    sleep 1
    export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json
    export SDL_AUDIO_DRIVER=dummy
fi

LOG_DIR="$WORK/home/.local/share/TwilitRealm/Dusklight/logs"
HOME="$WORK/home" XDG_DATA_HOME="$WORK/home/.local/share" XDG_CONFIG_HOME="$WORK/home/.config" \
    "$GAME" --dvd "$DISC" --mods "$WORK/mods" --stage F_SP103 >"$WORK/stdout.log" 2>&1 &
GAME_PID=$!

game_log() { cat "$LOG_DIR"/*.log 2>/dev/null || true; }

echo "waiting for the game and the second screen (software rendering can take a minute)..."
WID=""
for _ in $(seq 1 180); do
    if ! kill -0 "$GAME_PID" 2>/dev/null; then break; fi
    if grep -q "failed validation" "$WORK/stdout.log"; then
        fail "Dusklight rejected the disc image (it only loads mods after a valid disc):"
        grep "failed validation" "$WORK/stdout.log" | head -1 | sed 's/^/         /'
        echo
        echo "logs: $WORK"
        exit 1
    fi
    WID=$(xdotool search --name "$TITLE" 2>/dev/null | tail -1 || true)
    [[ -n "$WID" ]] && break
    sleep 1
done

# 1. loaded and active (the other log checks only mean something once it is)
loaded=0
if game_log | grep -qE "[1-9][0-9]*/[0-9]+ mod\(s\) active"; then
    ok "loader reports the mod active"
    loaded=1
else
    fail "loader did not report the mod active"
fi
if game_log | grep -E "$MOD_ID" | grep -qiE "failed|error"; then
    fail "mod logged a failure:"
    game_log | grep -E "$MOD_ID" | grep -iE "failed|error" | head -5 | sed 's/^/         /'
elif [[ $loaded -eq 1 ]]; then
    ok "no mod failure in the log"
fi

# 2. window
if [[ -z "$WID" ]]; then
    fail "second-screen window did not appear"
    kill -0 "$GAME_PID" 2>/dev/null || fail "the game exited (see $WORK/stdout.log)"
else
    ok "second-screen window appeared"
    sleep 8  # let the stage load and the dashboard settle
    eval "$(xdotool getwindowgeometry --shell "$WID")"
    import -window root -crop "${WIDTH}x${HEIGHT}+${X}+${Y}" "$WORK/second-screen.png"
    import -window root "$WORK/desktop-before-click.png"

    # 3. draws: more than a handful of distinct colours means the dashboard, not a clear
    colours=$(convert "$WORK/second-screen.png" -format "%k" info:)
    if [[ "$colours" -gt 50 ]]; then
        ok "window draws the dashboard ($colours distinct colours)"
    else
        fail "window looks empty ($colours distinct colours)"
    fi

    # 4. responds: click the bottom tab row (the pages switch there), compare
    xdotool mousemove $((X + WIDTH * 3 / 4)) $((Y + HEIGHT * 15 / 16)) click 1
    sleep 2
    import -window root -crop "${WIDTH}x${HEIGHT}+${X}+${Y}" "$WORK/second-screen-after-click.png"
    import -window root "$WORK/desktop-after-click.png"
    changed=$(compare -metric AE "$WORK/second-screen.png" "$WORK/second-screen-after-click.png" \
        null: 2>&1 || true)
    if [[ "${changed%%.*}" -gt 1000 ]]; then
        ok "dashboard reacted to the click ($changed pixels changed)"
    else
        fail "dashboard did not visibly react to the click ($changed pixels changed)"
    fi
fi

# 5. mouse bridge (desktop_mouse.cpp logs a warning when it cannot resolve SDL)
if game_log | grep -q "SDL not in the symbol manifest\|SDL_AddEventWatch failed"; then
    fail "mouse bridge unavailable: SDL could not be resolved (window shows, but takes no clicks)"
elif [[ $loaded -eq 1 ]]; then
    ok "mouse bridge resolved SDL"
fi

cp "$LOG_DIR"/*.log "$WORK/" 2>/dev/null || true
echo
echo "screenshots and logs: $WORK"
if [[ $failures -gt 0 ]]; then
    echo "$failures check(s) failed"
    exit 1
fi
echo "all checks passed"
