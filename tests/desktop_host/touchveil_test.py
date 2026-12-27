#!/usr/bin/env python3
"""End-to-end test of the Touchveil output (src/touchveil, src/screen.cpp) without Touchveil.

desktop_host runs the mod's real second-screen code; this script plays Touchveil's part around
it, through the same channels Touchveil uses:

  - a private PipeWire (and WirePlumber), where libtouchveil puts the dashboard as a video
    stream with the touch-app properties (touchveil.mode=app, touchveil.input=unix:...);
  - a stand-in for Touchveil's daemon socket ($XDG_RUNTIME_DIR/touchveil.sock), so that the
    mod's "Auto" output finds Touchveil running;
  - GStreamer's pipewiresrc to look at the picture the mod sends;
  - the touch socket the mod listens on: the script connects to it as Touchveil does when it
    shows the picture, and sends hello / shown / down / move / up / cancel / hidden.

Checks:
   1. Auto offers the dashboard to Touchveil when its socket is there, and keeps the window
      until Touchveil shows it; then the window closes
   2. the dashboard is listed as a touch app named "Dusklight" that asks to be shown
   3. the picture is the dashboard: right colours in each quadrant, at 1280x720
   4. shown / hidden switch the dashboard on and off (the HUD's display state)
   5. a tap arrives as down + up at the right place, and the dashboard reacts (marker)
   6. a drag arrives as down / move / up
   7. two fingers become a cancelled press and a pinch with the right factor and middle
   8. a finger Touchveil takes back (cancel) ends the press without a release
   9. Automatic takes the touchscreen's size once Touchveil says it, without asking again
   9b. a new picture size (2560x720) reopens the surface, the dashboard follows it
  10. "Window" as the output closes the stream (cancelling a press still held) and opens the
      window; "Auto" without Touchveil's socket uses the window
  11. clean shutdown: no WebGPU errors, nothing left registered

Needs: pipewire, wireplumber, pw-dump, gst-launch-1.0 with pipewiresrc, Xvfb, dbus-daemon, and
libtouchveil.so (touchveil-ai: cargo build -p touchveil-sdk --profile sdk).

  python3 tests/desktop_host/touchveil_test.py build-host/desktop_host path/to/libtouchveil.so
"""

import argparse
import json
import re
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

FAILURES = []


def check(ok, what, detail=""):
    print(("  ok   " if ok else "  FAIL ") + what + (f" ({detail})" if detail else ""))
    if not ok:
        FAILURES.append(what)
    return ok


class Host:
    """desktop_host with its output collected line by line."""

    def __init__(self, exe, env, work, config, name):
        self.control = os.path.join(work, name + ".control")
        open(self.control, "w").close()
        self.log_path = os.path.join(work, name + ".log")
        self.log = open(self.log_path, "w")
        self.proc = subprocess.Popen(
            [exe, "--config", config, "--control", self.control],
            stdout=self.log, stderr=subprocess.STDOUT, env=env)
        self.seen = 0

    def lines(self):
        with open(self.log_path) as f:
            return f.read().splitlines()

    def send(self, command):
        with open(self.control, "a") as f:
            f.write(command + "\n")

    def wait_for(self, predicate, timeout=10.0, since_now=True):
        """Waits for a new output line (after the last call) that predicate accepts."""
        start = self.seen if since_now else 0
        deadline = time.time() + timeout
        while time.time() < deadline:
            lines = self.lines()
            for i in range(start, len(lines)):
                if predicate(lines[i]):
                    self.seen = i + 1
                    return lines[i]
            if self.proc.poll() is not None:
                break
            time.sleep(0.05)
        return None

    def mark(self):
        self.seen = len(self.lines())

    def quit(self, timeout=15):
        self.send("quit")
        try:
            return self.proc.wait(timeout)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            return None


def pw_dump(env):
    out = subprocess.run(["pw-dump"], env=env, capture_output=True, text=True, timeout=10).stdout
    try:
        return json.loads(out)
    except json.JSONDecodeError:
        return []


def touch_app_node(env):
    for o in pw_dump(env):
        if o.get("type", "").endswith(":Node"):
            props = o.get("info", {}).get("props", {})
            if props.get("touchveil.mode") == "app":
                return o
    return None


def wait_node(env, present=True, timeout=10.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        node = touch_app_node(env)
        if (node is not None) == present:
            return node
        time.sleep(0.2)
    return touch_app_node(env)


def grab_frame(env, node, work, name):
    """The newest of a few RGBA frames of the stream, through GStreamer: (width, height, bytes)
    or None."""
    path = os.path.join(work, name + ".rgba")
    props = node["info"]["props"]
    target = str(props.get("object.serial", node["id"]))
    cmd = ["gst-launch-1.0", "-v", "pipewiresrc", f"target-object={target}", "num-buffers=6",
           "!", "videoconvert", "!", "video/x-raw,format=RGBA", "!", "filesink",
           f"location={path}"]
    try:
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=20)
    except subprocess.TimeoutExpired:
        return None
    log = " ".join(cmd) + "\n" + r.stdout + r.stderr
    with open(os.path.join(work, name + ".gst.log"), "w") as f:
        f.write(log)
    m = re.search(r"format=\(string\)RGBA, width=\(int\)(\d+), height=\(int\)(\d+)", log)
    if m is None or not os.path.exists(path):
        return None
    w, h = int(m.group(1)), int(m.group(2))
    data = open(path, "rb").read()
    os.remove(path)
    size = w * h * 4
    if len(data) < size:
        return None
    return w, h, data[(len(data) // size - 1) * size:][:size]


def pixel(frame, u, v):
    w, h, data = frame
    x = min(w - 1, int(u * w))
    y = min(h - 1, int(v * h))
    i = (y * w + x) * 4
    return tuple(data[i:i + 3])


def near(a, b, tol=40):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def connect_touch(path, timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.connect(path)
            return s
        except OSError:
            time.sleep(0.1)
    return None


def touch_line(prefix):
    return lambda l: l.startswith(prefix)


def parse_touch(line):
    parts = line.split()
    return int(parts[1]), float(parts[2]), float(parts[3])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("host")
    ap.add_argument("libtouchveil")
    ap.add_argument("--keep", action="store_true", help="keep the work directory")
    args = ap.parse_args()
    exe = os.path.abspath(args.host)
    lib = os.path.abspath(args.libtouchveil)
    for tool in ["pipewire", "wireplumber", "pw-dump", "gst-launch-1.0", "Xvfb", "dbus-daemon"]:
        if shutil.which(tool) is None:
            print(f"missing: {tool}")
            return 2

    work = tempfile.mkdtemp(prefix="touchveil-test-")
    run = os.path.join(work, "run")
    os.mkdir(run, 0o700)
    env = dict(os.environ)
    for k in ["WAYLAND_DISPLAY", "PIPEWIRE_REMOTE", "DBUS_SESSION_BUS_ADDRESS"]:
        env.pop(k, None)
    env.update({
        "XDG_RUNTIME_DIR": run,
        "XDG_STATE_HOME": os.path.join(work, "state"),
        "XDG_CONFIG_HOME": os.path.join(work, "config"),
        "DISPLAY": ":97",
        "VK_ICD_FILENAMES": "/usr/share/vulkan/icd.d/lvp_icd.json",
        "DUSKLIGHT_TOUCHVEIL_LIBRARY": lib,
    })
    procs = []

    def start(cmd, name):
        log = open(os.path.join(work, name + ".log"), "w")
        p = subprocess.Popen(cmd, env=env, stdout=log, stderr=subprocess.STDOUT)
        procs.append(p)
        return p

    def wait_path(path, timeout=10.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
            if os.path.exists(path):
                return True
            time.sleep(0.1)
        return False

    fake_daemon = None
    code = 1
    try:
        start(["Xvfb", ":97", "-screen", "0", "1920x1080x24", "-nolisten", "tcp"], "xvfb")
        start(["dbus-daemon", "--session", "--nofork", "--nopidfile",
               f"--address=unix:path={run}/bus"], "dbus")
        wait_path(f"{run}/bus")
        env["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path={run}/bus"
        start(["pipewire"], "pipewire")
        if not wait_path(f"{run}/pipewire-0"):
            print("FAIL: pipewire did not start")
            return 1
        # No Bluetooth: its logind check fails without systemd and stops WirePlumber (0.4 reads
        # the Lua file, 0.5 the conf file), and then nothing links the stream to a reader.
        lua = os.path.join(env["XDG_CONFIG_HOME"], "wireplumber", "bluetooth.lua.d")
        os.makedirs(lua)
        with open(os.path.join(lua, "80-off.lua"), "w") as f:
            f.write("bluez_monitor.enabled = false\n")
        wp = os.path.join(env["XDG_CONFIG_HOME"], "wireplumber", "wireplumber.conf.d")
        os.makedirs(wp)
        with open(os.path.join(wp, "90-off.conf"), "w") as f:
            f.write("wireplumber.profiles = {\n  main = {\n    monitor.bluez = disabled\n"
                    "    monitor.bluez-midi = disabled\n  }\n}\n")
        start(["wireplumber"], "wireplumber")
        time.sleep(1.0)

        # Touchveil "running": its daemon's socket exists.
        fake_daemon = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        fake_daemon.bind(os.path.join(run, "touchveil.sock"))
        fake_daemon.listen(4)

        config = os.path.join(work, "host.cfg")
        print("run 1: Auto finds Touchveil")
        host = Host(exe, env, work, config, "host1")
        node = wait_node(env, timeout=15)
        if not check(node is not None, "the dashboard is a touch app on PipeWire"):
            return 1
        props = node["info"]["props"]
        check(props.get("node.description") == "Dusklight", "listed as \"Dusklight\"",
              props.get("node.description"))
        check(props.get("touchveil.show") == "ask", "asks to be shown")
        check(host.wait_for(lambda l: l.startswith("[frame]") and " windows=1 " in l, 10, False)
              is not None, "the window stays until Touchveil shows the dashboard")
        check(not any(l == "[output] touchveil" for l in host.lines()),
              "not shown yet: the window is still the output")

        frame = grab_frame(env, node, work, "first")
        if check(frame is not None, "a picture arrives through PipeWire"):
            check((frame[0], frame[1]) == (1280, 720), "at 1280x720", f"{frame[0]}x{frame[1]}")
            for name, (u, v), want in [("red", (0.25, 0.25), (255, 0, 0)),
                                       ("green", (0.75, 0.25), (0, 255, 0)),
                                       ("blue", (0.25, 0.75), (0, 0, 255)),
                                       ("yellow", (0.75, 0.75), (255, 255, 0))]:
                got = pixel(frame, u, v)
                check(near(got, want), f"{name} quadrant at ({u}, {v})", got)
            check(near(pixel(frame, 0.01, 0.01), (255, 0, 0)) and
                  near(pixel(frame, 0.99, 0.99), (255, 255, 0)),
                  "the dashboard fills the picture edge to edge")

        input_path = props.get("touchveil.input", "").removeprefix("unix:")
        conn = connect_touch(input_path)
        if not check(conn is not None, "Touchveil can connect to the touch socket", input_path):
            return 1
        host.mark()
        before = host.seen
        conn.sendall(b"hello 3 1280 720\nshown\n")
        check(host.wait_for(lambda l: l == "[output] touchveil", 5) is not None,
              "shown: Touchveil becomes the output")
        # The window hands the dashboard over (display 0) and Touchveil takes it (display 1).
        check("[display] 1" in host.lines()[before:host.seen],
              "shown: the dashboard is switched on")
        check(host.wait_for(lambda l: l.startswith("[frame]") and " windows=0 " in l, 5)
              is not None, "the window closes")
        check(any(l.startswith("[surface] 1280x720") for l in host.lines()),
              "the dashboard lays itself out for the 1280x720 picture")

        conn.sendall(b"down 1 0.25 0.25\nup 1\n")
        down = host.wait_for(touch_line("[touch] 0 "), 5)
        up = host.wait_for(touch_line("[touch] 2 "), 5)
        if check(down is not None and up is not None, "a tap arrives as down + up"):
            a, u, v = parse_touch(down)
            check(abs(u - 0.25) < 0.01 and abs(v - 0.25) < 0.01, "at the tapped place",
                  f"{u} {v}")
        time.sleep(0.5)
        frame = grab_frame(env, node, work, "tap")
        if frame is not None:
            check(near(pixel(frame, 0.25, 0.25), (255, 255, 255)),
                  "the dashboard reacts: marker under the finger", pixel(frame, 0.25, 0.25))

        host.mark()
        conn.sendall(b"down 1 0.5 0.5\nmove 1 0.6 0.55\nmove 1 0.7 0.6\nup 1\n")
        d = host.wait_for(touch_line("[touch] 0 "), 5)
        m = host.wait_for(touch_line("[touch] 1 "), 5)
        u_ = host.wait_for(touch_line("[touch] 2 "), 5)
        ok = d is not None and m is not None and u_ is not None
        if check(ok, "a drag arrives as down / move / up"):
            check(abs(parse_touch(u_)[1] - 0.7) < 0.01, "the release is where the drag ended",
                  u_)

        host.mark()
        conn.sendall(b"down 1 0.4 0.5\ndown 2 0.6 0.5\nmove 2 0.8 0.5\nup 1\nup 2\n")
        check(host.wait_for(touch_line("[touch] 0 "), 5) is not None, "pinch: first finger down")
        check(host.wait_for(touch_line("[touch] 3 "), 5) is not None,
              "pinch: the second finger cancels the press")
        pinch = host.wait_for(touch_line("[pinch] "), 5)
        if check(pinch is not None, "two fingers spreading are a pinch"):
            _, pu, pv, factor = pinch.split()
            check(abs(float(factor) - 2.0) < 0.02, "with the right factor", factor)
            check(abs(float(pu) - 0.6) < 0.01 and abs(float(pv) - 0.5) < 0.01,
                  "about the fingers' middle", f"{pu} {pv}")
        time.sleep(0.3)
        check(not any(l.startswith("[touch] 2 ") for l in host.lines()[host.seen:]),
              "no release after the pinch")

        host.mark()
        conn.sendall(b"down 5 0.3 0.3\ncancel 5\n")
        check(host.wait_for(touch_line("[touch] 0 "), 5) is not None and
              host.wait_for(touch_line("[touch] 3 "), 5) is not None,
              "a finger Touchveil takes back ends the press without a release")

        host.mark()
        conn.sendall(b"hidden\n")
        check(host.wait_for(lambda l: l == "[display] 0", 5) is not None,
              "hidden: the dashboard is switched off (HUD back on the main window)")
        conn.close()

        print("run 1: Automatic picture size")
        host.mark()
        # As Touchveil's overlay writes it (tv_screen_size reads it).
        with open(os.path.join(run, "touchveil-screen"), "w") as f:
            f.write("1920 720\n")
        check(host.wait_for(lambda l: l.startswith("[surface] 1920x720"), 10) is not None,
              "Automatic takes the touchscreen's size once it is known")
        time.sleep(1.0)
        node = wait_node(env)
        frame = grab_frame(env, node, work, "auto") if node is not None else None
        check(frame is not None and (frame[0], frame[1]) == (1920, 720),
              "the picture has the touchscreen's size", frame and f"{frame[0]}x{frame[1]}")
        check(node is not None and node["info"]["props"].get("touchveil.show") != "ask",
              "it does not ask again after the player left it")

        print("run 1: another picture size")
        host.mark()
        host.send("set touchveil_size=4")
        check(host.wait_for(lambda l: l.startswith("[surface] 2560x720"), 10) is not None,
              "the dashboard follows the new size")
        time.sleep(1.0)
        node = wait_node(env)
        frame = grab_frame(env, node, work, "wide") if node is not None else None
        if check(frame is not None, "a picture arrives after reopening"):
            check((frame[0], frame[1]) == (2560, 720), "the surface reopens at 2560x720",
                  f"{frame[0]}x{frame[1]}")
            if True:
                check(near(pixel(frame, 0.02, 0.5), (255, 0, 0)) or
                      near(pixel(frame, 0.02, 0.5), (0, 0, 255)),
                      "it fills the wide picture (no black bars)", pixel(frame, 0.02, 0.5))

        check(not any(l == "[output] window" for l in host.lines()[host.seen:]),
              "a new picture size keeps Touchveil as the output")

        print("run 1: back to the window")
        node = touch_app_node(env)
        conn = connect_touch(node["info"]["props"]["touchveil.input"].removeprefix("unix:")) \
            if node is not None else None
        if check(conn is not None, "Touchveil can connect to the reopened surface"):
            host.mark()
            conn.sendall(b"hello 3 2560 720\nshown\ndown 9 0.5 0.5\n")
            check(host.wait_for(touch_line("[touch] 0 "), 5) is not None,
                  "a finger is down on the reopened surface")
        host.mark()
        host.send("set screen_output=0")
        check(host.wait_for(touch_line("[touch] 3 "), 10) is not None,
              "leaving Touchveil with a finger down cancels the press (no stuck drag)")
        check(host.wait_for(lambda l: l == "[output] window", 10) is not None,
              "Window as the output switches to the window")
        check(wait_node(env, present=False) is None, "the touch app's stream goes away")
        check(host.wait_for(lambda l: l.startswith("[frame]") and " windows=1 " in l, 10)
              is not None, "the window opens")
        rc = host.quit()
        lines = host.lines()
        result = next((l for l in reversed(lines) if l.startswith("[result]")), None)
        check(rc == 0 and result == "[result] errors=0",
              "clean shutdown, no WebGPU errors, nothing left registered", result)

        print("run 2: Auto without Touchveil")
        fake_daemon.close()
        os.remove(os.path.join(run, "touchveil.sock"))
        fake_daemon = None
        host = Host(exe, env, work, config, "host2")
        host.send("set screen_output=2")
        check(host.wait_for(lambda l: l.startswith("[frame]") and " windows=1 " in l, 15, False)
              is not None, "Auto without Touchveil's socket opens the window")
        time.sleep(1.0)
        check(touch_app_node(env) is None, "and no touch app")
        rc = host.quit()
        check(rc == 0, "clean shutdown (exit 0)")
        code = 0 if not FAILURES else 1
    finally:
        if fake_daemon is not None:
            fake_daemon.close()
        for p in reversed(procs):
            p.terminate()
        for p in procs:
            try:
                p.wait(5)
            except subprocess.TimeoutExpired:
                p.kill()
        if args.keep or FAILURES:
            print(f"logs in {work}")
        else:
            shutil.rmtree(work, ignore_errors=True)
    print("\nall checks passed" if code == 0 else f"\n{len(FAILURES)} check(s) failed")
    return code


if __name__ == "__main__":
    sys.exit(main())
