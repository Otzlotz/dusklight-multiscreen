#!/usr/bin/env python3
"""End-to-end self-test for the desktop second screen.

Starts desktop_host on a virtual X display (Xvfb, software Vulkan via lavapipe) and checks, the
way a person sitting at the second monitor would:

  1. the window appears with the configured title and default size
  2. it draws the canvas correctly (quadrant colours at the expected spots, edge to edge)
  3. a click arrives as a touch at the right normalised position, and the canvas reacts
  4. a drag arrives as down / move / up, the mouse wheel as notches at the pointer
  5. resizing the window resizes the canvas (the dashboard follows the window's aspect)
  6. moving and resizing are saved, and a second run reopens the window where it was left
  7. toggling borderless recreates the window, which keeps drawing
  8. switching the window off and on in the config, and closing it, work and are reported
  9. the host saw no WebGPU errors and the mod left no window or present target behind
 10. the randomizer tracker client fetches /check-places from a fake Item Tracker, waits while
     it is still reading, and keeps quiet when no tracker is running

Needs: Xvfb, xdotool, ImageMagick (import), the Vulkan lavapipe ICD (mesa-vulkan-drivers).

Usage: selftest.py path/to/desktop_host [--keep] [--screenshots DIR]
"""

import argparse
import http.server
import threading
import ctypes
import ctypes.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

TITLE = "Dusklight - Second Screen"
SCREEN_W, SCREEN_H = 2560, 1080
LAVAPIPE = "/usr/share/vulkan/icd.d/lvp_icd.json"

RED, GREEN, BLUE, YELLOW, WHITE = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (255, 255, 255)

failures = []


def check(condition, message):
    print(("  ok   " if condition else "  FAIL ") + message)
    if not condition:
        failures.append(message)
    return condition


class Display:
    """A private Xvfb server."""

    def __init__(self):
        self.number = 90 + os.getpid() % 9
        self.name = f":{self.number}"
        self.proc = subprocess.Popen(
            ["Xvfb", self.name, "-screen", "0", f"{SCREEN_W}x{SCREEN_H}x24"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.0)

    def env(self):
        env = dict(os.environ, DISPLAY=self.name)
        if os.path.exists(LAVAPIPE):
            env["VK_ICD_FILENAMES"] = LAVAPIPE
        return env

    def close(self):
        self.proc.terminate()
        self.proc.wait()


class Host:
    """One run of desktop_host, steered through its control file."""

    def __init__(self, exe, display, workdir, config, extra=()):
        self.display = display
        self.control = os.path.join(workdir, "control.txt")
        open(self.control, "w").close()
        self.log_path = os.path.join(workdir, f"host-{time.time_ns()}.log")
        self.log_file = open(self.log_path, "w")
        self.proc = subprocess.Popen(
            [exe, "--config", config, "--control", self.control, *extra],
            stdout=self.log_file, stderr=subprocess.STDOUT, env=display.env())

    def log(self):
        with open(self.log_path) as f:
            return f.read()

    def command(self, line):
        with open(self.control, "a") as f:
            f.write(line + "\n")

    def wait_log(self, pattern, timeout=10.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
            match = re.search(pattern, self.log())
            if match:
                return match
            if self.proc.poll() is not None:
                break
            time.sleep(0.1)
        return None

    def quit(self, timeout=15.0):
        self.command("quit")
        try:
            code = self.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            code = None
        self.log_file.close()
        return code


class FakeTracker:
    """Stands in for the Dusklight Item Tracker mod's HTTP server (its docs/protocol.md): the first
    /check-places answer says it is still reading the game files, later ones carry the places."""

    def __init__(self):
        self.requests = []
        fake = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                fake.requests.append((self.path, self.headers.get("Host")))
                if self.path != "/check-places":
                    self.send_error(404)
                    return
                if len(fake.requests) == 1:
                    body = b'{"done":false,"read":10,"total":300}'
                else:
                    body = (b'{"done":true,"read":300,"total":300,"stages":{"D_MN05":['
                            b'{"key":"chest:D_MN05:3","room":2,"x":-1200,"y":0,"z":340,"floor":0},'
                            b'{"key":"freestanding:D_MN05:129","room":4,"x":10,"y":0,"z":20,'
                            b'"floor":0}],"F_SP103":[{"key":"poe:F_SP103:7","room":0,"x":1,'
                            b'"y":2,"z":3,"floor":0}]}}')
                self.send_response(200)
                self.send_header("Content-Type", "application/json; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        self.server = http.server.HTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def close(self):
        self.server.shutdown()
        self.server.server_close()


def xdotool(display, *args):
    out = subprocess.run(["xdotool", *map(str, args)], env=display.env(),
                         capture_output=True, text=True)
    return out.stdout.strip()


def find_window(display, timeout=10.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        ids = xdotool(display, "search", "--name", TITLE).split()
        if ids:
            geometry = dict(line.split("=") for line in
                            xdotool(display, "getwindowgeometry", "--shell", ids[-1]).splitlines())
            if int(geometry["WIDTH"]) > 0:
                return ids[-1], int(geometry["X"]), int(geometry["Y"]), \
                    int(geometry["WIDTH"]), int(geometry["HEIGHT"])
        time.sleep(0.2)
    return None


def window_gone(display, timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if not xdotool(display, "search", "--name", TITLE):
            return True
        time.sleep(0.2)
    return False


class Screenshot:
    """The whole virtual screen as raw RGB, via ImageMagick."""

    def __init__(self, display, save_as=None):
        raw = subprocess.run(["import", "-window", "root", "-depth", "8", "rgb:-"],
                             env=display.env(), capture_output=True, check=True).stdout
        self.data = raw
        if save_as:
            subprocess.run(["import", "-window", "root", save_as], env=display.env(), check=True)

    def pixel(self, x, y):
        i = (y * SCREEN_W + x) * 3
        return tuple(self.data[i:i + 3])


def close_enough(a, b, tolerance=24):
    return all(abs(x - y) <= tolerance for x, y in zip(a, b))


def check_canvas(shot, win, label):
    """Quadrant colours at 25%/75% of the window, and the canvas reaching the window edges."""
    _, x, y, w, h = win
    ok = True
    for (u, v), colour, name in (((0.25, 0.25), RED, "red"), ((0.75, 0.25), GREEN, "green"),
                                 ((0.25, 0.75), BLUE, "blue"), ((0.75, 0.75), YELLOW, "yellow")):
        px = shot.pixel(x + int(u * w), y + int(v * h))
        ok &= check(close_enough(px, colour), f"{label}: {name} quadrant at ({u}, {v}) is {px}")
    corners = (shot.pixel(x + 2, y + 2), shot.pixel(x + w - 3, y + h - 3))
    ok &= check(close_enough(corners[0], RED) and close_enough(corners[1], YELLOW),
                f"{label}: canvas fills the window edge to edge (corners {corners})")
    return ok


def send_close_request(display, window_id):
    """What a window manager sends when the user clicks the close button: WM_DELETE_WINDOW."""
    x11 = ctypes.CDLL(ctypes.util.find_library("X11"))
    x11.XOpenDisplay.restype = ctypes.c_void_p
    x11.XInternAtom.restype = ctypes.c_ulong
    x11.XInternAtom.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
    x11.XSendEvent.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_long,
                               ctypes.c_void_p]
    x11.XFlush.argtypes = [ctypes.c_void_p]
    x11.XCloseDisplay.argtypes = [ctypes.c_void_p]

    class ClientMessage(ctypes.Structure):
        _fields_ = [("type", ctypes.c_int), ("serial", ctypes.c_ulong),
                    ("send_event", ctypes.c_int), ("display", ctypes.c_void_p),
                    ("window", ctypes.c_ulong), ("message_type", ctypes.c_ulong),
                    ("format", ctypes.c_int), ("data", ctypes.c_long * 5),
                    ("pad", ctypes.c_long * 24)]

    dpy = x11.XOpenDisplay(display.name.encode())
    event = ClientMessage()
    event.type = 33  # ClientMessage
    event.window = int(window_id)
    event.message_type = x11.XInternAtom(dpy, b"WM_PROTOCOLS", 0)
    event.format = 32
    event.data[0] = x11.XInternAtom(dpy, b"WM_DELETE_WINDOW", 0)
    event.data[1] = 0  # CurrentTime
    x11.XSendEvent(dpy, int(window_id), 0, 0, ctypes.byref(event))
    x11.XFlush(dpy)
    x11.XCloseDisplay(dpy)


def touches(log):
    return [(int(a), float(u), float(v))
            for a, u, v in re.findall(r"\[touch\] (\d) ([\d.]+) ([\d.]+)", log)]


def run(exe, workdir, shots_dir):
    display = Display()
    config = os.path.join(workdir, "config.txt")

    def shot(name):
        return Screenshot(display, os.path.join(shots_dir, name) if shots_dir else None)

    try:
        # ---------------- run 1: fresh config ----------------
        print("run 1: fresh config")
        host = Host(exe, display, workdir, config)
        win = find_window(display)
        if not check(win is not None, "window appears"):
            print(host.log())
            return
        wid, x, y, w, h = win
        check((w, h) == (1280, 720), f"default size 1280x720 (got {w}x{h})")
        check(host.wait_log(r"\[surface\] 1280x720") is not None, "mod reports the surface size")
        check(host.wait_log(r"\[display\] 1") is not None, "mod reports the display as available")
        check(host.wait_log(r"windows=1 unfocusable=1") is not None,
              "the second screen never takes keyboard focus from the game window")
        time.sleep(0.5)
        check_canvas(shot("01-initial.png"), win, "initial")

        # click
        xdotool(display, "mousemove", x + int(0.75 * w), y + int(0.25 * h), "click", "1")
        check(host.wait_log(r"\[touch\] 2 ") is not None, "click arrives as touch down + up")
        t = touches(host.log())
        check(len(t) >= 2 and t[0][0] == 0 and t[-1][0] == 2 and
              abs(t[0][1] - 0.75) < 0.01 and abs(t[0][2] - 0.25) < 0.01,
              f"click position maps to (0.75, 0.25): {t[:2]}")
        time.sleep(0.5)
        px = shot("02-click.png").pixel(x + int(0.75 * w), y + int(0.25 * h))
        check(close_enough(px, WHITE), f"canvas reacts: tap marker drawn at the click ({px})")

        # drag
        before = len(touches(host.log()))
        xdotool(display, "mousemove", x + int(0.2 * w), y + int(0.6 * h), "mousedown", "1")
        for step in range(1, 6):
            xdotool(display, "mousemove", x + int((0.2 + 0.04 * step) * w),
                    y + int((0.6 + 0.02 * step) * h))
            time.sleep(0.05)
        xdotool(display, "mouseup", "1")
        time.sleep(0.5)
        drag = touches(host.log())[before:]
        check(len(drag) >= 3 and drag[0][0] == 0 and drag[-1][0] == 2 and
              any(a == 1 for a, _, _ in drag), f"drag arrives as down, move(s), up ({len(drag)} events)")
        check(bool(drag) and abs(drag[-1][1] - 0.4) < 0.02 and abs(drag[-1][2] - 0.7) < 0.02,
              f"drag ends at (0.4, 0.7): {drag[-1] if drag else None}")

        # wheel: two notches up, at the pointer (still where the drag ended); the companion then
        # zooms the map or scrolls a list by where that is (companion::wheelEvent)
        xdotool(display, "click", "4")
        xdotool(display, "click", "4")
        time.sleep(0.5)
        wheel = [(float(u), float(v), float(n)) for u, v, n in
                 re.findall(r"\[wheel\] ([\d.]+) ([\d.]+) (-?[\d.]+)", host.log())]
        total = sum(n for _, _, n in wheel)
        check(abs(total - 2.0) < 0.01, f"two wheel notches arrive as 2 (got {total:.2f})")
        check(bool(wheel) and abs(wheel[-1][0] - 0.4) < 0.02 and abs(wheel[-1][1] - 0.7) < 0.02,
              f"wheel arrives at the pointer (0.4, 0.7): {wheel[-1] if wheel else None}")

        # clicks on the game's main window (top-left stand-in) and on the bare desktop are not ours
        before = len(touches(host.log()))
        xdotool(display, "mousemove", 20, 20, "click", "1")
        xdotool(display, "mousemove", SCREEN_W - 20, SCREEN_H - 20, "click", "1")
        time.sleep(0.3)
        check(len(touches(host.log())) == before,
              "clicks on the main window or the desktop are ignored")

        # resize: the canvas follows the window
        xdotool(display, "windowsize", wid, 800, 800)
        check(host.wait_log(r"\[surface\] 800x800") is not None, "resize reaches the mod (800x800)")
        time.sleep(0.8)
        win = find_window(display)
        check_canvas(shot("03-resized.png"), win, "after resize")

        # move: geometry is saved once the window has been still for a moment
        xdotool(display, "windowmove", wid, 100, 150)
        saved = host.wait_log(r"window_x=100 window_y=150 window_width=800 window_height=800")
        check(saved is not None, "moved and resized geometry is saved to the config")
        with open(config) as f:
            stored = f.read()
        check("window_x=100" in stored and "window_width=800" in stored,
              "geometry persisted to the config file")

        # letterbox: a window far wider than the dashboard's canvas may get (the canvas width
        # is clamped, and above 2048 px it renders at 2x the canvas). The picture is then drawn
        # with black bars, and a click must land where the picture is, not where it would be
        # if it filled the window.
        host.command("set window_ui_size=0")  # "Fit window": the zoomed, letterboxed layout
        check(host.wait_log(r"\[unitpx\] 0\.000") is not None, "UI size 'Fit window' reaches the mod")
        xdotool(display, "windowsize", wid, 2400, 600)
        check(host.wait_log(r"\[surface\] 2400x600") is not None, "resize to 2400x600 reaches the mod")
        time.sleep(1.0)
        win = find_window(display)
        _, x, y, w, h = win
        wide = shot("04-letterboxed.png")
        row = y + h // 2
        lit = [px for px in range(x, x + w) if wide.pixel(px, row) != (0, 0, 0)]
        if check(bool(lit), "letterboxed picture is visible"):
            left, right = lit[0], lit[-1] + 1
            content_w = right - left
            check(left - x > 50 and (x + w) - right > 50,
                  f"picture is pillarboxed: bars of {left - x} and {x + w - right} px")
            # the picture keeps the dashboard's aspect (2048x896 here), so its height is the window's
            content_h = h
            # inside the green quadrant, away from the points check_canvas samples later (the
            # tap marker stays on the picture)
            tx = left + int(0.6 * content_w)
            ty = y + int(0.4 * content_h)
            before = len(touches(host.log()))
            xdotool(display, "mousemove", tx, ty, "click", "1")
            time.sleep(0.5)
            t = touches(host.log())[before:]
            check(len(t) >= 2 and abs(t[0][1] - 0.6) < 0.01 and abs(t[0][2] - 0.4) < 0.01,
                  f"click on the drawn green quadrant maps to (0.6, 0.4) of the picture: {t[:1]}")
            px = shot("05-letterboxed-click.png").pixel(tx, ty)
            check(close_enough(px, WHITE), f"tap marker drawn right under the mouse ({px})")
            before = len(touches(host.log()))
            xdotool(display, "mousemove", x + (left - x) // 2, row, "click", "1")
            time.sleep(0.3)
            check(len(touches(host.log())) == before, "clicks on the black bars are ignored")
        # expanding layout (the default "Normal" UI size): the same wide window gets more layout
        # room instead of black bars, and clicks still land where the picture is drawn
        host.command("set window_ui_size=2")
        # "Normal" draws the 448-unit-tall layout at the window's full height (600 / 448 px per
        # unit), and the width follows the window's shape: 2400 / (600 / 448) = 1792
        check(host.wait_log(r"\[canvas\] 1792x448 units") is not None,
              "'Normal' gives the 2400x600 window a 1792x448-unit layout, no bars")
        time.sleep(1.0)
        wide = shot("06-expanded.png")
        check_canvas(wide, find_window(display), "expanded")
        win = find_window(display)
        _, x, y, w, h = win
        tx, ty = x + int(0.9 * w), y + int(0.1 * h)
        before = len(touches(host.log()))
        xdotool(display, "mousemove", tx, ty, "click", "1")
        time.sleep(0.5)
        t = touches(host.log())[before:]
        check(len(t) >= 2 and abs(t[0][1] - 0.9) < 0.01 and abs(t[0][2] - 0.1) < 0.01,
              f"click near the edge of the expanded layout maps to (0.9, 0.1): {t[:1]}")

        # "Normal" scales with the window height: a taller window keeps the 448-unit layout and
        # draws it bigger, its width following the window's shape (1600 / (1000 / 448) = 717)
        xdotool(display, "windowsize", wid, 1600, 1000)
        check(host.wait_log(r"\[canvas\] 717x448 units") is not None,
              "'Normal' keeps the 1600x1000 window's layout 448 units tall (717x448)")
        # "Roomy" (0.6) makes the units smaller, so the same window gets more layout room:
        # 1000 / 448 * 0.6 px per unit gives about 1195x747
        host.command("set window_ui_size=3")
        # (+-1 for float rounding; waits for the new size rather than reading the last one)
        roomy = host.wait_log(r"\[canvas\] (119[4-6])x(74[6-8]) units")
        check(roomy is not None,
              "'Roomy' gives the same window smaller units and more room (about 1195x747)")
        host.command("set window_ui_size=2")

        xdotool(display, "windowsize", wid, 800, 800)
        check(host.wait_log(r"\[surface\] 800x800[\s\S]*\[surface\] 800x800") is not None,
              "resize back to 800x800 reaches the mod")
        time.sleep(1.5)  # the geometry is stored once the window has been still for a moment

        # borderless: recreates the window, which keeps drawing at the same place
        host.command("set window_borderless=true")
        check(host.wait_log(r"window 2 created") is not None, "borderless toggle recreates the window")
        time.sleep(1.0)
        win = find_window(display)
        check(win is not None and win[1:] == (100, 150, 800, 800),
              f"recreated window keeps position and size {win[1:] if win else None}")
        if win:
            check_canvas(shot("07-borderless.png"), win, "borderless")

        # off and on again
        host.command("set window_show=false")
        check(window_gone(display), "switching the window off closes it")
        check(host.wait_log(r"\[display\] 0") is not None, "mod reports the display as gone")
        host.command("set window_show=true")
        win = find_window(display)
        check(win is not None, "switching it back on reopens it")
        time.sleep(1.0)
        if win:
            check_canvas(shot("08-reopened.png"), win, "reopened")

        # the close button
        if win:
            send_close_request(display, win[0])
        check(window_gone(display), "closing the window (WM_DELETE_WINDOW) closes it")
        time.sleep(0.5)
        with open(config) as f:
            stored = f.read()
        check("window_show=0" in stored, "closing turns the second screen off in the config")
        check(host.proc.poll() is None, "closing the second screen does not end the game")

        code = host.quit()
        log = host.log()
        check(code == 0 and "[result] errors=0" in log,
              f"clean shutdown, no WebGPU errors, nothing leaked (exit {code})")

        # ---------------- run 2: same config ----------------
        print("run 2: reopens where it was left")
        host = Host(exe, display, workdir, config)
        time.sleep(1.5)
        check(not xdotool(display, "search", "--name", TITLE),
              "window stays closed after the user closed it")
        host.command("set window_show=true")
        win = find_window(display)
        check(win is not None and win[1:] == (100, 150, 800, 800),
              f"window reopens at the saved position and size {win[1:] if win else None}")
        time.sleep(1.0)
        if win:
            check_canvas(shot("09-second-run.png"), win, "second run")
        code = host.quit()
        log = host.log()
        check(code == 0 and "[result] errors=0" in log, f"clean shutdown (exit {code})")
        check("[tracker] available" not in log,
              "without an Item Tracker running, no checks are claimed")
        check("[tptracker] not available" in log,
              "without TPTracker's service, its source reports itself absent")

        # ---------------- run 3: randomizer tracker ----------------
        print("run 3: randomizer tracker integration")
        fake = FakeTracker()
        try:
            host = Host(exe, display, workdir, config,
                        ("--tracker-port", str(fake.port), "--fake-tptracker"))
            tp = host.wait_log(r"\[tptracker\] (\d+) markers: accessible=(\d+) unknown=(\d+) "
                               r"inaccessible=(\d+) done=(\d+) floor1=(-?\d+)")
            check(tp is not None and tp.groups() == ("3", "1", "0", "1", "1", "1"),
                  f"TPTracker's service reads as markers with reachability: "
                  f"{tp.groups() if tp else None}")
            got = host.wait_log(r"\[tracker\] available, (\d+) checks in D_MN05", timeout=20)
            check(got is not None and got.group(1) == "2",
                  f"places fetched from the tracker: {got.group(1) if got else None} checks in D_MN05")
            check(len(fake.requests) >= 2,
                  f"kept asking while the tracker was still reading ({len(fake.requests)} requests)")
            check(all(path == "/check-places" and hostname == "127.0.0.1"
                      for path, hostname in fake.requests),
                  "requests carry the loopback Host header the tracker requires")
            asked = len(fake.requests)
            time.sleep(4.0)
            check(len(fake.requests) == asked, "no more requests once the places are in")
            code = host.quit()
            check(code == 0 and "[result] errors=0" in host.log(), f"clean shutdown (exit {code})")
        finally:
            fake.close()
    finally:
        display.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("exe", help="path to the desktop_host executable")
    parser.add_argument("--keep", action="store_true", help="keep the work directory (logs)")
    parser.add_argument("--screenshots", help="save screenshots of each step into this directory")
    args = parser.parse_args()

    for tool in ("Xvfb", "xdotool", "import"):
        if shutil.which(tool) is None:
            sys.exit(f"selftest: {tool} not found")
    if args.screenshots:
        os.makedirs(args.screenshots, exist_ok=True)

    workdir = tempfile.mkdtemp(prefix="desktop_host_")
    try:
        run(os.path.abspath(args.exe), workdir, args.screenshots)
    finally:
        if args.keep or failures:
            print(f"logs kept in {workdir}")
        else:
            shutil.rmtree(workdir)

    print()
    if failures:
        print(f"{len(failures)} check(s) failed")
        sys.exit(1)
    print("all checks passed")


if __name__ == "__main__":
    main()
