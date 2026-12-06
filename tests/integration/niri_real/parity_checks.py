"""Check the Phase 3 native subset against either private niri fixture."""

import argparse
import json
import os
from pathlib import Path
import signal
import socket
import stat
import subprocess
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from shell_e2e import Sway, enable_virtual_pointer, shell_request, shell_status, wait_for, wait_ready, wait_status

from run import APP_IDS
from gate import AFTER_TICK, BEFORE_TICK, SETTLED_SECONDS, safe_idle_delay


BAR_HEIGHT = 44
TIMEOUT = 8
PILL_CENTERS = (24, 60)  # Default theme: 8px inset, 32px pills, 4px gap.


def fixture_paths():
    label = os.environ.get("JGT_PARITY_FIXTURE")
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    wayland = Path(os.environ["WAYLAND_DISPLAY"])
    niri = Path(os.environ["NIRI_SOCKET"])
    sway = Path(os.environ["SWAYSOCK"])
    parent = Path(os.environ["JGT_PARITY_PARENT_WAYLAND"])
    shell_config = Path(os.environ["XDG_CONFIG_HOME"])
    if not (
        label in ("niri-real", "fake-niri")
        and runtime.parent == Path("/tmp") and runtime.name.startswith("jgt-parity-")
        and runtime == runtime.resolve() and runtime.stat().st_uid == os.getuid()
        and stat.S_IMODE(runtime.stat().st_mode) == 0o700
        and niri.parent == runtime
        and sway.parent in (runtime / "gles2", runtime / "pixman")
        and parent.parent == sway.parent
        and wayland.parent in (runtime, sway.parent)
        and all(path == path.resolve() and path.is_socket() for path in (niri, sway, parent, wayland))
        and shell_config == runtime / "config" and shell_config == shell_config.resolve()
    ):
        raise RuntimeError("launch parity_checks.py through the private fixture run.sh")
    return label, runtime, shell_config, sway, parent


def niri_query(request):
    # The caller validates NIRI_SOCKET before issuing any command.
    return json.loads(subprocess.check_output(["niri", "msg", "--json", request], text=True, timeout=5))


def run_checks(runtime, process, sway, rect):
    def expect(predicate, description):
        return wait_status(runtime, process, predicate, description, TIMEOUT)

    def details(status):
        entry, = status["output_details"]
        return entry

    output, = niri_query("outputs")
    short, long = APP_IDS
    windows = wait_for(lambda _: (items if len(items := niri_query("windows")) == 3 else None),
                       "three fixture windows", TIMEOUT, process)
    assert sorted(item["app_id"] for item in windows) == sorted((short, short, long))
    workspaces = sorted((item for item in niri_query("workspaces") if item["output"] == output),
                        key=lambda item: item["idx"])
    assert [item["idx"] for item in workspaces[:2]] == [1, 2]

    initial = expect(lambda item: item["ready"] and item["outputs"] == 1
                     and item["niri"]["link"] == "ready" and item["niri"]["windows"] == len(windows)
                     and details(item)["workspaces"] == len(workspaces)
                     and details(item)["dock_apps"] == 2 and details(item)["surfaces"] == 3
                     and details(item)["bar_frames"] > 0 and details(item)["app_label_width"] > 0,
                     "bar, workspace pills, focused app, dock and wallpaper")
    bar = details(initial)
    assert bar["name"] == output and bar["bar_height"] == BAR_HEIGHT
    memory = initial["memory_attribution"]
    buffers = {item["surface"]: item for item in memory["surface_buffers"]}
    assert buffers.keys() == {"bar", "dock", "wallpaper"}
    assert (buffers["bar"]["width_px"], buffers["bar"]["height_px"]) == (rect["width"], BAR_HEIGHT)
    wallpaper = buffers["wallpaper"]
    assert (wallpaper["width_px"], wallpaper["height_px"], wallpaper["swap_buffers"]) == (1, 1, 1)
    assert memory["image_ledger_used_bytes"] >= memory["wallpaper_shm_bytes"] > 0

    def focus_matches(app, workspace):
        return (any(win["is_focused"] and win["app_id"] == app for win in niri_query("windows"))
                and any(ws["is_focused"] and ws["idx"] == workspace
                        for ws in niri_query("workspaces")))

    def click(x, y):
        with sway.press(rect["x"] + x, rect["y"] + y):
            pass

    wait_for(lambda _: focus_matches(short, 1), "initial app on workspace 1", TIMEOUT, process)
    click(PILL_CENTERS[1], BAR_HEIGHT // 2)
    wait_for(lambda _: focus_matches(long, 2), "second pill to focus workspace 2", TIMEOUT, process)
    selected = expect(lambda item: details(item)["app_label_width"] > bar["app_label_width"],
                      "longer focused app ID to lay out in the bar")
    assert details(selected)["bar_frames"] > bar["bar_frames"]
    # The two centered dock tiles have centers 18px either side of the midpoint.
    click(rect["width"] // 2 - 18, rect["height"] - buffers["dock"]["height_px"] // 2)
    wait_for(lambda _: focus_matches(short, 1), "first dock tile to focus its running app", TIMEOUT, process)
    expect(lambda item: details(item)["app_label_width"] == bar["app_label_width"],
           "shorter focused app ID to return")

    click(PILL_CENTERS[1], BAR_HEIGHT // 2)
    wait_for(lambda _: focus_matches(long, 2), "workspace 2 to be focused again", TIMEOUT, process)
    click(PILL_CENTERS[0], BAR_HEIGHT // 2)
    wait_for(lambda _: focus_matches(short, 1), "first pill to focus workspace 1", TIMEOUT, process)

    x, y, width, height = bar["clock_bounds"]
    assert x >= 0 and y >= 0 and width > 0 and height > 0
    with sway.press(rect["x"] + int(x + width / 2), rect["y"] + int(y + height / 2)):
        expect(lambda item: details(item)["popup_open"] and details(item)["surfaces"] == 4,
               "calendar to map on the clock press")
    expect(lambda item: details(item)["popup_open"], "calendar to stay open after release")
    click(rect["width"] // 2, rect["height"] // 2)
    expect(lambda item: not details(item)["popup_open"] and details(item)["surfaces"] == 3,
           "outside click to dismiss the calendar")

    # Move off the controls before checking the minute-aligned clock.
    sway.command("seat", "seat0", "cursor", "set", str(rect["x"] + rect["width"] // 2),
                 str(rect["y"] + rect["height"] // 2))
    time.sleep(1)
    if delay := safe_idle_delay(time.time(), SETTLED_SECONDS):
        time.sleep(delay)
    start = time.time()
    minute = int(start) // 60 * 60
    baseline = details(shell_status(runtime, 1))["bar_frames"]
    time.sleep(SETTLED_SECONDS)
    assert int(time.time()) // 60 * 60 == minute, "settled clock check crossed a minute"
    assert details(shell_status(runtime, 1))["bar_frames"] == baseline, "bar rendered before the minute"
    boundary = minute + 60
    time.sleep(max(0, boundary - BEFORE_TICK - time.time()))
    assert details(shell_status(runtime, 1))["bar_frames"] == baseline, "clock rendered early"
    time.sleep(max(0, boundary + AFTER_TICK - time.time()))
    assert details(shell_status(runtime, 1))["bar_frames"] == baseline + 1, "expected one clock redraw"
    print("PASS bar, workspace pills, focused app ID, minute clock, running-app dock, solid wallpaper, calendar")


def panel_checks(runtime, process, real):
    """Keyboard panels map on demand, take niri's keyboard focus on map and close on a second toggle.

    Private Sway grants on-demand layer focus only on a click, so the focus check needs real niri.
    """
    def details(status):
        entry, = status["output_details"]
        return entry

    for method, name in (("launcher.toggle", "launcher"), ("studio.toggle", "studio"),
                         ("settings.toggle", "settings")):
        assert shell_request(runtime, TIMEOUT, method, {}) == {"open": True}, method
        wait_status(runtime, process, lambda item: details(item)[f"{name}_open"] and
                    (not real or details(item)[f"{name}_keyboard"]),
                    f"{name} panel mapped" + (" with keyboard focus" if real else ""), TIMEOUT)
        assert shell_request(runtime, TIMEOUT, method, {}) == {"open": False}, method
        wait_status(runtime, process, lambda item: not details(item)[f"{name}_open"] and
                    details(item)["surfaces"] == 3, f"{name} panel closed", TIMEOUT)
    focus = "keyboard focus on map, " if real else ""
    print(f"PASS launcher, Studio and Settings panels: {focus}close on a second toggle")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path, help="jgt-shell executable")
    args = parser.parse_args()
    label, runtime, config, sway_path, parent = fixture_paths()
    sway = Sway(sway_path)
    rect, = sway.outputs().values()
    config = config / "jgt-shell"
    config.mkdir(mode=0o700)
    # The dock auto-hides by default since T6c; the parity checks inspect its running apps.
    (config / "config.json").write_text(json.dumps({"schemaVersion": 1,
        "bar": {"position": "top", "height": BAR_HEIGHT, "showSeconds": False}, "wallpaper": {"path": None},
        "dock": {"autoHide": False}}))
    with socket.socket(socket.AF_UNIX) as pointer, socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as notify:
        enable_virtual_pointer(pointer, parent, TIMEOUT)
        wait_for(lambda _: sway.has_pointer(), "private virtual pointer", TIMEOUT)
        notify_path = str(runtime / "notify")
        notify.bind(notify_path)
        env = dict(os.environ, NOTIFY_SOCKET=notify_path)
        process = subprocess.Popen([str(args.binary.resolve()), "--stats-on-exit"], env=env)
        try:
            wait_ready(notify, process, TIMEOUT)
            focused = niri_query("focused-window")
            assert focused is not None and focused["app_id"] == APP_IDS[0], focused
            run_checks(runtime, process, sway, rect)
            panel_checks(runtime, process, label == "niri-real")
        finally:
            if process.poll() is None:
                process.send_signal(signal.SIGTERM)
                try:
                    process.wait(timeout=TIMEOUT)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                    raise
        assert process.returncode == 0, f"{label} shell exited with status {process.returncode}"


if __name__ == "__main__":
    main()
