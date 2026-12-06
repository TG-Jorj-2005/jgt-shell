#!/usr/bin/env python3
"""Try jgt-shell in a nested niri window without touching the running desktop.

niri runs as an ordinary window of the current Wayland session (no --session) with a
disposable configuration. jgt-shell, jgtctl and a terminal run inside it. HOME, every XDG
directory, the Wayland and niri sockets, the PipeWire runtime and, by default, both D-Bus
buses (without service activation) are private and removed on exit. Live session endpoints
(niri, Sway, PipeWire, Pulse, SSH agent, X11) are removed from the environment. The live
compositor, its shell, its configuration and the user's home are never read or written.

With --real-dbus the shell uses the session's D-Bus and PipeWire, so the Control Center,
media, audio and notification bridge show real data, and their actions (Wi-Fi, Bluetooth,
volume, media) act on this machine.
"""

import argparse
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
# Endpoints and settings of the live session that must not reach the nested one.
HIDDEN = ("NIRI_SOCKET", "SWAYSOCK", "I3SOCK", "NOTIFY_SOCKET", "WAYLAND_SOCKET", "DISPLAY", "XAUTHORITY",
          "__EGL_VENDOR_LIBRARY_FILENAMES", "PIPEWIRE_REMOTE", "PIPEWIRE_RUNTIME_DIR", "PULSE_SERVER",
          "PULSE_RUNTIME_PATH", "SSH_AUTH_SOCK", "GNOME_KEYRING_CONTROL", "ZDOTDIR", "HISTFILE",
          "DBUS_SESSION_BUS_ADDRESS", "DBUS_SYSTEM_BUS_ADDRESS")
# A bus without service directories: nothing on it can be activated with host settings.
BUS_CONFIG = """<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:path={path}</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
"""
# In a nested (winit) niri, Mod is Alt.
NIRI_CONFIG = """input {{ keyboard {{ xkb {{ layout "{layout}"; }} }} }}
hotkey-overlay {{ skip-at-startup; }}
xwayland-satellite {{ off; }}
prefer-no-csd
screenshot-path null
layout {{ gaps 8; }}
binds {{
    Mod+Space {{ spawn "jgtctl" "launcher" "toggle"; }}
    Mod+V {{ spawn "jgtctl" "clipboard" "toggle"; }}
    Mod+Period {{ spawn "jgtctl" "emoji" "toggle"; }}
    Mod+A {{ spawn "jgtctl" "control-center" "toggle"; }}
    Mod+N {{ spawn "jgtctl" "notifications" "toggle"; }}
    Mod+S {{ spawn "jgtctl" "studio" "toggle"; }}
    Mod+Comma {{ spawn "jgtctl" "settings" "toggle"; }}
    Mod+W {{ spawn "jgtctl" "wallpaper" "gallery"; }}
    Mod+T {{ spawn "{terminal}"; }}
    Mod+Q {{ close-window; }}
    Mod+Left {{ focus-column-left; }}
    Mod+Right {{ focus-column-right; }}
    Mod+Up {{ focus-workspace-up; }}
    Mod+Down {{ focus-workspace-down; }}
    Mod+O {{ toggle-overview; }}
    Mod+Shift+E {{ quit skip-confirmation=true; }}
}}
"""
KEYS = """Keys inside the niri window (Mod is Alt):
  Alt+Space launcher    Alt+V clipboard     Alt+. emoji        Alt+A Control Center
  Alt+N notifications   Alt+S JGT Studio    Alt+, Settings     Alt+W wallpaper gallery
  Alt+T terminal        Alt+Q close window  Alt+O overview     Alt+Shift+E quit"""


def wait_for(check, description, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if (result := check()):
            return result
        time.sleep(0.05)
    raise RuntimeError(f"timed out waiting for {description}")


def socket_in(directory, pattern):
    return next((path for path in sorted(directory.glob(pattern)) if path.is_socket()), None)


def host_wayland():
    display = os.environ.get("WAYLAND_DISPLAY")
    runtime = os.environ.get("XDG_RUNTIME_DIR")
    if not display or not runtime:
        raise RuntimeError("run this from a Wayland session (WAYLAND_DISPLAY and XDG_RUNTIME_DIR)")
    path = Path(display) if display.startswith("/") else Path(runtime) / display
    if not path.is_socket():
        raise RuntimeError("the session's Wayland socket was not found")
    return path, Path(runtime)


def private_bus(path, env, processes):
    config = path.with_suffix(".conf")
    config.write_text(BUS_CONFIG.format(path=path))
    process = subprocess.Popen(["dbus-daemon", f"--config-file={config}", "--nofork", "--nopidfile"],
                               env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                               start_new_session=True)
    processes.append(process)
    wait_for(path.is_socket, "a private D-Bus socket")
    return f"unix:path={path}"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=Path, default=ROOT / "build/release",
                        help="CMake build directory with apps/shell/jgt-shell and bin/jgtctl (default: build/release)")
    parser.add_argument("--real-dbus", action="store_true",
                        help="use the session's D-Bus and PipeWire (real data; actions affect this machine)")
    parser.add_argument("--layout", default="us", help="XKB layout inside the nested niri (default: us)")
    parser.add_argument("--keep", action="store_true", help="keep the private directory after exit")
    args = parser.parse_args()

    shell = args.build / "apps/shell/jgt-shell"
    jgtctl = args.build / "bin/jgtctl"
    for binary in (shell, jgtctl):
        if not os.access(binary, os.X_OK):
            parser.error(f"missing {binary.name} in the build directory; build it first")
    for tool in ("niri",) + (() if args.real_dbus else ("dbus-daemon",)):
        if not shutil.which(tool):
            parser.error(f"{tool} is not installed")
    terminal = shutil.which("foot") or shutil.which("alacritty") or "foot"
    host, host_runtime = host_wayland()

    scratch = Path(tempfile.mkdtemp(prefix="jgt-demo-"))
    processes = []
    try:
        dirs = {name: scratch / name for name in ("home", "runtime", "config", "state", "data", "cache")}
        for path in dirs.values():
            path.mkdir(mode=0o700)
        home = Path.home()

        def system_dirs(name, default):
            # Keep system search roots; drop any under the real home (for example user flatpak exports).
            entries = os.environ.get(name, default).split(os.pathsep)
            return os.pathsep.join(entry for entry in entries
                                   if entry and not Path(entry).resolve().is_relative_to(home))

        env = {key: value for key, value in os.environ.items() if key not in HIDDEN}
        env.update(HOME=str(dirs["home"]), XDG_RUNTIME_DIR=str(dirs["runtime"]),
                   XDG_CONFIG_HOME=str(dirs["config"]), XDG_STATE_HOME=str(dirs["state"]),
                   XDG_DATA_HOME=str(dirs["data"]), XDG_CACHE_HOME=str(dirs["cache"]),
                   XDG_DATA_DIRS=system_dirs("XDG_DATA_DIRS", "/usr/local/share:/usr/share"),
                   XDG_CONFIG_DIRS=system_dirs("XDG_CONFIG_DIRS", "/etc/xdg"),
                   PATH=f"{args.build / 'bin'}{os.pathsep}{os.environ.get('PATH', '/usr/bin')}")
        if args.real_dbus:
            env["PIPEWIRE_RUNTIME_DIR"] = str(host_runtime)
            env["DBUS_SESSION_BUS_ADDRESS"] = os.environ.get("DBUS_SESSION_BUS_ADDRESS",
                                                             f"unix:path={host_runtime / 'bus'}")
            if "DBUS_SYSTEM_BUS_ADDRESS" in os.environ:
                env["DBUS_SYSTEM_BUS_ADDRESS"] = os.environ["DBUS_SYSTEM_BUS_ADDRESS"]
        else:
            # No PipeWire in the private runtime: audio reports unavailable instead of using the host's.
            env["PIPEWIRE_RUNTIME_DIR"] = str(dirs["runtime"])
            env["DBUS_SESSION_BUS_ADDRESS"] = private_bus(dirs["runtime"] / "session-bus", env, processes)
            env["DBUS_SYSTEM_BUS_ADDRESS"] = private_bus(dirs["runtime"] / "system-bus", env, processes)

        config = dirs["config"] / "jgt-shell/config.json"
        config.parent.mkdir(mode=0o700)
        config.write_text(json.dumps({"schemaVersion": 1, "bar": {"position": "top"},
                                      "dock": {"autoHide": False}}))
        niri_config = scratch / "niri.kdl"
        niri_config.write_text(NIRI_CONFIG.format(layout=args.layout, terminal=terminal))

        niri = subprocess.Popen(["niri", "-c", str(niri_config)], env=dict(env, WAYLAND_DISPLAY=str(host)),
                                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                stderr=open(scratch / "niri.log", "wb"), start_new_session=True)
        processes.append(niri)
        wayland = wait_for(lambda: socket_in(dirs["runtime"], "wayland-*"), "the nested Wayland socket")
        ipc = wait_for(lambda: socket_in(dirs["runtime"], "niri.*.sock"), "the nested niri socket")
        env.update(WAYLAND_DISPLAY=str(wayland), NIRI_SOCKET=str(ipc))

        log = open(scratch / "jgt-shell.log", "wb")
        processes.append(subprocess.Popen([str(shell)], env=env, stdin=subprocess.DEVNULL,
                                          stdout=log, stderr=log, start_new_session=True))
        if shutil.which(terminal):
            processes.append(subprocess.Popen([terminal], env=env, stdin=subprocess.DEVNULL,
                                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                              start_new_session=True))
        mode = "the session's D-Bus and PipeWire" if args.real_dbus else "private D-Bus buses (empty services)"
        print(f"jgt-shell is running in a nested niri window with {mode}.\n{KEYS}\n"
              f"Close the niri window or press Ctrl+C here to stop. Logs: {scratch}", flush=True)
        try:
            niri.wait()
        except KeyboardInterrupt:
            pass
        return 0
    except (OSError, RuntimeError) as error:
        print(f"nested-demo: {error}", file=sys.stderr)
        return 1
    finally:
        for process in reversed(processes):
            if process.poll() is None:
                try:
                    os.killpg(process.pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass
        for process in processes:
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                os.killpg(process.pid, signal.SIGKILL)
                process.wait()
        if args.keep:
            print(f"Kept {scratch}", file=sys.stderr)
        else:
            shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
