#!/usr/bin/env python3
"""Measure the prototype and its Quickshell counterpart in a private compositor."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
import errno
import json
import math
import os
from pathlib import Path
import platform
import re
import select
import shutil
import signal
import socket
from stat import S_ISCHR
import statistics
import subprocess
import sys
import tempfile
import threading
import time

sys.dont_write_bytecode = True  # The runner must leave the measured checkout untouched.

from attribution import (CATEGORIES, GL_KEYS, MEMORY_FIELDS, SOFTWARE_NAMES, graphics_text,
                         parse_drm_fdinfo, parse_maps, parse_smaps, process_graphics_fds,
                         process_private_memory, qml_gl_fields, redact_home, validate_process_binary)
from gate import (AFTER_TICK, COLD_LABEL, FRESH_XDG_LABEL, GATE_RUNS, MEMORY_OFFSETS, PAIRS, SETTLED_SECONDS,
                  SETTLING_SECONDS, cold_eviction, dgpu_changes, idle_schedule, process_maps, rss_budgets,
                  safe_idle_delay, sampled_frames, variant_samples)
from provenance import check_unchanged, executable_info, git, verify_build, verify_version

MESA_VENDOR = "/usr/share/glvnd/egl_vendor.d/50_mesa.json"

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests/integration"))
from fake_niri import FakeNiri, json_line

PROC = Path("/proc")
PCI = Path("/sys/bus/pci/devices")
TICKS = os.sysconf("SC_CLK_TCK")
NIRI_CONFIG = """input {}
hotkey-overlay { skip-at-startup; }
xwayland-satellite { off; }
prefer-no-csd
screenshot-path null
output "winit" { scale 1; }
layout {}
"""
OUTPUT, WIDTH, HEIGHT = "HEADLESS-1", 1920, 1080
SWAY_CONFIG = f"output {OUTPUT} resolution {WIDTH}x{HEIGHT} scale 1\n"
APP_IDS = ("bench-a", "bench-b")
SWITCH_INTERVAL = 0.25
FRAME_QUERY_TIMEOUT = 0.05
STARTUP_PRESENTATION_TIMEOUT = 5
HOST_STALL_TIMEOUT = 5
FRAME_REQUEST = re.compile(rb"wl_surface[@#]\d+\.frame\(new id wl_callback[@#](\d+)\)")
FRAME_DONE = re.compile(rb"wl_callback[@#](\d+)\.done\(")
FOOT_HEARTBEAT = r"""import time
mark = 0
while True:
    mark = 1 - mark
    print(f"\rBenchmark {mark}", end="", flush=True)
    time.sleep(1)
"""
METRICS = {
    "rss_kib": "VmRSS",
    "pss_kib": "Pss",
    "pss_anon_kib": "Pss_Anon",
    "pss_file_kib": "Pss_File",
    "pss_shmem_kib": "Pss_Shmem",
    "anonymous_kib": "Anonymous",
    "threads": "Threads",
}


def read(path):
    try:
        return path.read_text()
    except OSError:
        return ""


def proc_stat(path):
    raw = read(path)
    return raw[raw.rfind(")") + 2:].split() if raw else []


def fields(raw):
    return dict(line.split(":", 1) for line in raw.splitlines() if ":" in line)


def number(value):
    words = value.split()
    return int(words[0]) if words and words[0].isdigit() else None


def total(values):
    return sum(values) if all(value is not None for value in values) else None


def entries(path):
    try:
        return list(path.iterdir())
    except OSError:
        return []


def process_tree(pid):
    pending, seen = [pid], set()
    while pending:
        current = pending.pop()
        if current in seen:
            continue
        seen.add(current)
        path = PROC / str(current)
        stat = proc_stat(path / "stat")
        if len(stat) <= 19 or stat[0] == "Z":
            continue
        tasks = entries(path / "task")
        for task in tasks:
            pending.extend(int(child) for child in read(task / "children").split())
        yield current, path, stat, tasks


def counters(pid, *, idle=False, rss=False):
    sample = {"timestamp_s": time.monotonic(), "cpu": {}, "switches": {}, "gpu": {}, "processes": {}}
    for current, path, stat, tasks in process_tree(pid):
        identity = (current, int(stat[19]))
        sample["cpu"][identity] = int(stat[11]) + int(stat[12])
        if not idle and not rss:
            continue
        status = fields(read(path / "status"))
        sample["processes"][current] = {"rss_kib": number(status.get("VmRSS", ""))}
        if not idle:
            continue
        for task in tasks:
            task_stat = stat if task.name == str(current) else proc_stat(task / "stat")
            if len(task_stat) <= 19:
                continue
            thread = status if task.name == str(current) else fields(read(task / "status"))
            switches = total([number(thread.get(field, "")) for field in
                              ("voluntary_ctxt_switches", "nonvoluntary_ctxt_switches")])
            if switches is not None:
                sample["switches"][(current, int(task.name), int(task_stat[19]))] = switches
        for fd in entries(path / "fdinfo"):
            info = fields(read(fd))
            engine = info.get("drm-engine-render", "").split()
            if len(engine) != 2 or engine[1] != "ns" or not engine[0].isdigit():
                continue
            client, device = info.get("drm-client-id"), info.get("drm-pdev")
            key = (device.strip(), client.strip()) if device and client else (*identity, fd.name)
            sample["gpu"][key] = max(sample["gpu"].get(key, 0), int(engine[0]))
    if not any(identity[0] == pid for identity in sample["cpu"]):
        raise RuntimeError("target exited during measurement")
    return sample


def delta(before, after):
    changes = [after[key] - value for key, value in before.items()
               if key in after and after[key] >= value]
    return sum(changes) if changes else None


def window_delta(samples, name):
    parts = [delta(before[name], after[name]) for before, after in zip(samples, samples[1:])]
    return total(parts)


def dgpu_active():
    active = {}
    for device in entries(PCI):
        pci_class = read(device / "class").strip().lower()
        vendor = read(device / "vendor").strip().lower()
        # Include NVIDIA display controllers and non-boot PCI GPUs with a DRM render node.
        has_render_node = any(node.name.startswith("renderD") for node in entries(device / "drm"))
        if pci_class.startswith("0x03") and (
            vendor == "0x10de" or (read(device / "boot_vga").strip() == "0" and has_render_node)
        ):
            value = number(read(device / "power/runtime_active_time"))
            if value is not None:
                active[device.name] = value
    return active


def memory_tree(processes):
    keys = sorted({key for data in processes.values() for key in data})
    return {key: total([data.get(key) for data in processes.values()]) for key in keys}


def memory_sample(pid):
    processes = {}
    for current, path, _, _ in process_tree(pid):
        status = fields(read(path / "status"))
        status.update(fields(read(path / "smaps_rollup")))
        data = {metric: number(status.get(field, "")) for metric, field in METRICS.items()}
        data["uss_kib"] = total([number(status.get(field, ""))
                                 for field in ("Private_Clean", "Private_Dirty")])
        fds = entries(path / "fd")
        data["fds"] = len(fds) if fds else None
        try:
            data.update(process_private_memory(path))
        except FileNotFoundError:
            if current == pid or (path / "stat").exists():
                raise
            continue
        processes[current] = data
    if pid not in processes:
        raise RuntimeError("target exited during memory sampling")
    return {"main": processes[pid], "tree": memory_tree(processes), "processes": processes}


def memory_medians(samples):
    result = {"samples": samples}
    for scope in ("main", "tree", "niri", "target_tree_plus_niri"):
        if scope not in samples[0]:
            continue
        result[scope] = {}
        for key in samples[0][scope]:
            values = [sample[scope].get(key) for sample in samples]
            result[scope][key] = statistics.median(values) if all(v is not None for v in values) else None
    return result


def rss_slope(samples):
    points = [(item["elapsed_s"] / 60, item["rss_kib"]) for item in samples
              if item["rss_kib"] is not None]
    return statistics.linear_regression(*zip(*points)).slope if len(points) >= 2 else None


def wait_for(check, description, processes=(), timeout=10, monitor=lambda: None):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        monitor()
        for process in processes:
            if process.poll() is not None:
                raise RuntimeError(f"{description}: a required process exited ({process.returncode})")
        result = check()
        if result is not None:
            return result
        time.sleep(0.05)
    raise RuntimeError(f"timed out waiting for {description}")


def nested_socket(directory, pattern):
    return next((path for path in sorted(directory.glob(pattern)) if path.is_socket()), None)


def sleep_until(deadline):
    time.sleep(max(0, deadline - time.monotonic()))


def render_node(dev=Path("/dev/dri"), sysfs=Path("/sys"), explicit=None):
    """Return (node, driver, boot_vga) for the private compositor.

    Use the explicitly requested node, or else the boot-VGA render node. Never fall back to the
    first node: on hybrid systems it can be a discrete GPU, and the harness must not wake it
    (ADR-0016). Without a boot-VGA node and without an explicit choice, return (None, None, False).
    """
    if explicit is not None:
        invalid = f"--render-node requires an existing DRM render character device ({explicit})"
        try:
            node = Path(explicit).resolve(strict=True)
            status = os.stat(node)
            if not S_ISCHR(status.st_mode):
                raise SystemExit(invalid)
            device_number = f"{os.major(status.st_rdev)}:{os.minor(status.st_rdev)}"
            identity = (sysfs / "dev/char" / device_number).resolve(strict=True)
        except (OSError, RuntimeError) as error:
            raise SystemExit(invalid) from error
        if not re.fullmatch(r"renderD[0-9]+", identity.name):
            raise SystemExit(invalid)
        device = identity / "device"
        boot = read(device / "boot_vga").strip() == "1"
    else:
        drm = sysfs / "class/drm"
        nodes = sorted((node for node in entries(dev) if re.fullmatch(r"renderD[0-9]+", node.name)),
                       key=lambda node: int(node.name[7:]))
        node = next((node for node in nodes if read(drm / node.name / "device/boot_vga").strip() == "1"), None)
        if node is None:
            return None, None, False
        device = drm / node.name / "device"
        boot = True
    try:
        driver = (device / "driver").readlink().name
    except OSError:
        driver = None
    if explicit is not None and driver == "nvidia":
        raise SystemExit("--render-node requires a Mesa-compatible device for the private compositor (driver: nvidia)")
    return node, driver, boot


class HostLocked(RuntimeError):
    pass


def swaylock_running():
    uid = os.getuid()
    for path in entries(PROC):
        if path.name.isdecimal() and read(path / "comm").strip() == "swaylock":
            status = fields(read(path / "status"))
            state = status.get("State", "").strip()
            if state and state[0] != "Z" and number(status.get("Uid", "")) == uid:
                return True
    return False


class Session:
    def __init__(self, directory, args, settings, node, allow_fallback, app_ids=APP_IDS):
        self.directory = directory
        self.args = args
        self.settings = settings
        self.node = node
        self.allow_fallback = allow_fallback
        self.processes = []
        self.required = []
        self.target = None
        self.fake_niri = None
        self.niri = None
        self.parent_wayland = None
        self.app_ids = app_ids
        self.last_lock_check = -math.inf
        self.heartbeat_started = None
        self.last_frame = {}
        self.qml_graphics = {}
        self.env = os.environ.copy()
        for key in (
            "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "WAYLAND_DEBUG", "DISPLAY", "SWAYSOCK",
            "I3SOCK", "NIRI_SOCKET", "NIRI_CONFIG", "NOTIFY_SOCKET", "DBUS_SESSION_BUS_ADDRESS",
            "PIPEWIRE_REMOTE", "PIPEWIRE_RUNTIME_DIR", "PULSE_SERVER", "QT_QPA_PLATFORM",
            "QS_CONFIG_NAME", "QS_CONFIG_PATH", "QS_MANIFEST", "QT_FORCE_STDERR_LOGGING",
            "WLR_BACKENDS", "WLR_RENDERER", "WLR_LIBINPUT_NO_DEVICES", "LIBGL_ALWAYS_SOFTWARE",
            "WLR_RENDER_DRM_DEVICE", "WLR_RENDERER_ALLOW_SOFTWARE", "WLR_HEADLESS_OUTPUTS",
            "DRI_PRIME", "GBM_BACKEND", "MESA_LOADER_DRIVER_OVERRIDE", "__NV_PRIME_RENDER_OFFLOAD",
            "LIBGL_ALWAYS_INDIRECT", "GALLIUM_DRIVER", "QSG_RHI_BACKEND", "QT_QUICK_BACKEND",
            "QSG_INFO", "QT_LOGGING_RULES", "QT_LOGGING_CONF", "QT_MESSAGE_PATTERN",
            "__EGL_VENDOR_LIBRARY_FILENAMES", "__EGL_VENDOR_LIBRARY_DIRS",
        ):
            self.env.pop(key, None)
        self.env["XDG_RUNTIME_DIR"] = str(directory)
        self.set_xdg(self.env, directory)
        self.env["XDG_DATA_DIRS"] = "/usr/local/share:/usr/share"

    @staticmethod
    def set_xdg(env, directory):
        env["XDG_RUNTIME_DIR"] = str(directory)
        for key in ("config", "state", "cache", "data"):
            path = directory / key
            path.mkdir(mode=0o700)
            env[f"XDG_{key.upper()}_HOME"] = str(path)
        env["XDG_CONFIG_DIRS"] = env["XDG_CONFIG_HOME"]
        env["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path={directory / 'no-session-bus'}"
        env["PIPEWIRE_RUNTIME_DIR"] = str(directory)
        env["PULSE_SERVER"] = f"unix:{directory / 'no-pulse-server'}"

    def begin_target_run(self, args, index):
        self.target = None
        self.args = args
        self.target_directory = self.directory / f"r{index}"
        self.target_directory.mkdir(mode=0o700)
        self.target_env = self.env.copy()
        self.set_xdg(self.target_env, self.target_directory)
        self.qml_graphics = {}
        if args.target == "jgt":
            config = Path(self.target_env["XDG_CONFIG_HOME"]) / "jgt-shell"
            config.mkdir(mode=0o700)
            (config / "config.json").write_text(json.dumps({
                "schemaVersion": 1,
                # ADR-0013 defines the gate on the Lite subset (CONFIG_SCHEMA profiles.graphics.mode).
                "profiles": {"graphics": {"mode": "lite"}},
                "graphics": {"eglVendor": "auto" if args.egl_vendor == "product" else "system"},
            }))
        if any(process.poll() is not None for process in self.required):
            raise RuntimeError("the compositor or a fixture window exited")
        if self.fake_niri is not None:
            with self.fake_niri.lock:
                self.fake_niri.active = 1
                if self.fake_niri.stream is not None:
                    self.fake_niri.stream.close()
                    self.fake_niri.stream = None
        else:
            self.ipc(["niri", "msg", "action", "focus-workspace", "1"])

    def spawn(self, command, name, env=None, *, directory=None, stdout=None, stderr=None):
        with ((directory or self.directory) / f"{name}.log").open("wb") as log:
            started_ns = time.clock_gettime_ns(time.CLOCK_MONOTONIC)
            process = subprocess.Popen(command, env=self.env if env is None else env,
                                       stdin=subprocess.DEVNULL, stdout=stdout or log,
                                       stderr=stderr or log, start_new_session=True)
            self.processes.append(process)
        return process, started_ns

    def ipc(self, command):
        result = subprocess.run(command, env=self.env, stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=5)
        if result.returncode:
            raise RuntimeError(f"{command[0]} IPC command failed ({result.returncode})")
        return result.stdout

    def start_compositor(self, fake_factory=FakeNiri):
        if self.args.compositor != "nested-niri":
            try:
                self.start_sway(self.settings["renderer"])
            except (OSError, RuntimeError, subprocess.SubprocessError):
                if self.settings["software"] or not self.allow_fallback:
                    raise
                self.settings.update(renderer="pixman", software=True,
                                     compositor_egl_vendor="system",
                                     software_reason="gles2 compositor startup failed")
                self.start_sway("pixman")
            if self.args.compositor == "headless-niri":
                self.start_niri(self.parent_wayland, headless=True)
                return
            self.fake_niri = fake_factory(OUTPUT, WIDTH, HEIGHT, self.app_ids)
            path = self.directory / "fixture.sock"
            self.fake_niri.start(path)
            self.env["NIRI_SOCKET"] = str(path)
            if self.settings["software"]:
                self.env.update(LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe")
            return

        self.check_host()
        display = os.environ.get("WAYLAND_DISPLAY")
        runtime = os.environ.get("XDG_RUNTIME_DIR")
        if not display or (not Path(display).is_absolute() and not runtime):
            raise RuntimeError("nested-niri requires the host WAYLAND_DISPLAY and XDG_RUNTIME_DIR")
        host = Path(display) if Path(display).is_absolute() else Path(runtime) / display
        if not host.is_absolute() or not host.is_socket():
            raise RuntimeError("the host Wayland endpoint is not an absolute Unix socket")
        self.start_niri(host, headless=False)

    def start_niri(self, host, *, headless):
        config = self.directory / "niri.kdl"
        config.write_text(NIRI_CONFIG)
        env = dict(self.env, WAYLAND_DISPLAY=str(host))
        env.pop("NIRI_SOCKET", None)
        env.pop("SWAYSOCK", None)
        if headless and self.settings.get("niri_egl_vendor") == "mesa":
            env["__EGL_VENDOR_LIBRARY_FILENAMES"] = MESA_VENDOR
        self.niri, _ = self.spawn(["niri", "-c", str(config)], "compositor", env)
        self.required.append(self.niri)
        wayland = self.wait_for(lambda: nested_socket(self.directory, "wayland-*"),
                                "private Wayland socket")
        ipc = self.wait_for(lambda: nested_socket(self.directory, "niri.*.sock"),
                            "private niri IPC socket")
        self.env.update(WAYLAND_DISPLAY=str(wayland), NIRI_SOCKET=str(ipc))
        if headless:
            def window_id():
                tree = json.loads(self.ipc(["swaymsg", "-s", self.env["SWAYSOCK"], "-r", "-t", "get_tree"]))
                pending = [tree]
                while pending:
                    node = pending.pop()
                    if node.get("pid") == self.niri.pid:
                        return node["id"]
                    pending.extend(node["nodes"] + node["floating_nodes"])

            window = self.wait_for(window_id, "niri's winit window in private Sway")
            self.sway_command(f"[con_id={window}]", "fullscreen", "enable")

            def configured_output():
                outputs = json.loads(self.ipc(["niri", "msg", "--json", "outputs"]))
                if len(outputs) == 1:
                    output = next(iter(outputs.values())).get("logical") or {}
                    if (output.get("width"), output.get("height"), output.get("scale")) == (WIDTH, HEIGHT, 1):
                        return True

            self.wait_for(configured_output, "one private niri output at 1920x1080 scale 1")

    def sway_command(self, *command):
        events = json.loads(self.ipc(["swaymsg", "-s", self.env["SWAYSOCK"], "-r", *command]))
        if not events or not all(item["success"] for item in events):
            raise RuntimeError("private Sway rejected the command")

    def start_sway(self, renderer):
        runtime = self.directory / renderer
        runtime.mkdir(mode=0o700)
        env = self.env.copy()
        env.update(XDG_RUNTIME_DIR=str(runtime), WLR_BACKENDS="headless", WLR_RENDERER=renderer,
                   WLR_LIBINPUT_NO_DEVICES="1", WLR_HEADLESS_OUTPUTS="1")
        if renderer == "gles2":
            env["WLR_RENDER_DRM_DEVICE"] = str(self.node)
            # Measured 2026-12-05: with the default glvnd vendor order, wlroots' EGL device
            # enumeration loads every vendor library and keeps a non-boot discrete GPU awake for
            # the whole run. Restrict only this private test compositor to Mesa (it renders on a
            # Mesa render node anyway). The target's own EGL environment is the variable under
            # test and is left untouched.
            if self.settings["compositor_egl_vendor"] == "mesa":
                env["__EGL_VENDOR_LIBRARY_FILENAMES"] = MESA_VENDOR
        config = runtime / "sway.conf"
        config.write_text(SWAY_CONFIG)
        compositor, _ = self.spawn(["sway", "-c", str(config)], renderer, env)
        try:
            wayland = wait_for(lambda: nested_socket(runtime, "wayland-*"),
                               "private Wayland socket", [compositor])
            ipc = wait_for(lambda: nested_socket(runtime, "sway-ipc.*.sock"),
                           "private sway IPC socket", [compositor])
            outputs = json.loads(self.ipc(["swaymsg", "-s", str(ipc), "-t", "get_outputs"]))
            if len(outputs) != 1:
                raise RuntimeError("sway did not report one headless output")
            output = outputs[0]
            mode = output.get("current_mode") or {}
            if (output.get("name"), mode.get("width"), mode.get("height"), output.get("scale")) != (
                OUTPUT, WIDTH, HEIGHT, 1
            ):
                raise RuntimeError("sway did not configure HEADLESS-1 at 1920x1080 scale 1")
        except BaseException:
            self.stop_processes([compositor])
            self.processes.remove(compositor)
            raise
        self.required.append(compositor)
        self.parent_wayland = wayland
        self.env.update(WAYLAND_DISPLAY=str(wayland), SWAYSOCK=str(ipc))

    def check_host(self, *, force=False):
        if self.args.compositor != "nested-niri":
            return
        now = time.monotonic()
        if force or now - self.last_lock_check >= 0.5:
            self.last_lock_check = now
            if swaylock_running():
                raise HostLocked("swaylock is running for the current user")
        if self.heartbeat_started is not None and all(p.poll() is None for p in self.required):
            latest = max(self.last_frame.copy().values(), default=self.heartbeat_started)
            if now - latest >= HOST_STALL_TIMEOUT:
                raise HostLocked("no nested Wayland frame callback for 5 s")

    def wait_for(self, check, description):
        return wait_for(check, description, self.required, monitor=self.check_host)

    def sleep_until(self, deadline):
        if self.args.compositor != "nested-niri":
            sleep_until(deadline)
            return
        while time.monotonic() < deadline:
            self.check_host()
            sleep_until(min(deadline, time.monotonic() + 0.25))
        self.check_host()

    def watch_frames(self, process):
        requested = set()
        with process.stderr:
            for line in process.stderr:
                match = FRAME_REQUEST.search(line)
                if match:
                    requested.add(match[1])
                    continue
                match = FRAME_DONE.search(line)
                if match and match[1] in requested:
                    requested.remove(match[1])
                    self.last_frame[process.pid] = time.monotonic()

    def start_fixture(self):
        if self.fake_niri is not None:
            return
        heartbeat = self.args.compositor == "nested-niri"
        env = self.env.copy()
        if heartbeat:
            self.heartbeat_started = time.monotonic()
            env["WAYLAND_DEBUG"] = "client"
        script = FOOT_HEARTBEAT if heartbeat else "import time; time.sleep(86400)"
        for index, app in enumerate(self.app_ids, 1):
            command = ["foot", "-c", "/dev/null", "--app-id", app, "--hold", "--",
                       sys.executable, "-c", script]
            foot, _ = self.spawn(command, f"foot-{index}", env, stderr=subprocess.PIPE if heartbeat else None)
            self.required.append(foot)
            if heartbeat:
                threading.Thread(target=self.watch_frames, args=(foot,), daemon=True).start()

        def windows():
            by_app = {item["app_id"]: item for item in json.loads(self.ipc(["niri", "msg", "--json", "windows"]))
                      if item["app_id"] in self.app_ids}
            return by_app if len(by_app) == len(self.app_ids) else None

        initial = self.wait_for(windows, "both foot windows")
        self.ipc(["niri", "msg", "action", "move-window-to-workspace", "--window-id",
                  str(initial[self.app_ids[1]]["id"]), "--focus", "false", "2"])

        def separate_workspaces():
            fixture = windows()
            if fixture and len({window["workspace_id"] for window in fixture.values()} - {None}) == 2:
                return True

        self.wait_for(separate_workspaces, "foot windows on separate workspaces")
        self.ipc(["niri", "msg", "action", "focus-workspace", "1"])
        if heartbeat:
            self.wait_for(lambda: True if self.last_frame else None, "nested frame heartbeat")

    def start_target(self, notify, overrides=None, name="target"):
        env = self.target_env.copy()
        env.update(overrides or {}, NOTIFY_SOCKET=notify.getsockname())
        if self.args.egl_vendor == "mesa":
            # Fixture-only comparison under an externally selected GLVND policy.
            env["__EGL_VENDOR_LIBRARY_FILENAMES"] = MESA_VENDOR
            env.pop("__EGL_VENDOR_LIBRARY_DIRS", None)
        if self.args.target == "jgt":
            command = [str(self.args.target_binary), "--stats-on-exit"]
            target, started_ns = self.spawn(command, name, env, directory=self.target_directory)
            self.target = target
            deadline = started_ns / 1e9 + 15
            while time.monotonic() < deadline and target.poll() is None:
                self.check_host()
                if select.select([notify], [], [], 0.05)[0] and b"READY=1" in notify.recv(4096).splitlines():
                    ready_ns = time.clock_gettime_ns(time.CLOCK_MONOTONIC)
                    return target, {"startup_ms": (ready_ns - started_ns) / 1e6,
                                    **measure_first_presentation(self.target_directory, started_ns, self.check_host)}
        else:
            env["QT_QPA_PLATFORM"] = "wayland"
            env["QSG_RHI_BACKEND"] = "opengl"
            env["QSG_INFO"] = "1"
            ready = threading.Event()
            ready_at = []

            def read_stdout():
                with target.stdout:
                    for line in target.stdout:
                        self.qml_graphics.update(qml_gl_fields(line.decode(errors="replace").rstrip()))
                        if not ready_at and line.rstrip().endswith(b"JGT-QML-READY"):
                            ready_at.append(time.clock_gettime_ns(time.CLOCK_MONOTONIC))
                            ready.set()

            command = [str(self.args.target_binary), "--no-color", "--log-rules",
                       "qml.debug=true;qt.rhi.general=true;qt.scenegraph.general=true",
                       "--path", str(ROOT / "benchmarks/qml-subset/shell.qml")]
            target, started_ns = self.spawn(command, name, env, directory=self.target_directory,
                                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            self.target = target
            threading.Thread(target=read_stdout, daemon=True).start()
            deadline = started_ns / 1e9 + 15
            while time.monotonic() < deadline and target.poll() is None:
                self.check_host()
                if ready.wait(0.05):
                    return target, {"startup_ms": (ready_at[0] - started_ns) / 1e6,
                                    "first_presentation_ms": None, "first_presentation_error": "no shell IPC"}
        raise RuntimeError(f"target did not signal readiness (exit status {target.poll()})")

    def cleanup(self):
        if self.fake_niri is not None:
            self.fake_niri.close()
        self.stop_processes(self.processes)

    def stop_targets(self, first):
        self.stop_processes(self.processes[first:])
        del self.processes[first:]

    @staticmethod
    def stop_processes(processes):
        for sig in (signal.SIGTERM, signal.SIGKILL):
            for process in reversed(processes):
                if process.returncode is not None:
                    continue
                try:
                    os.killpg(process.pid, sig)
                except ProcessLookupError:
                    pass
            if sig == signal.SIGTERM:
                deadline = time.monotonic() + 2
                for process in processes:
                    try:
                        process.wait(timeout=max(0, deadline - time.monotonic()))
                    except subprocess.TimeoutExpired:
                        break
        for process in processes:
            process.wait()


def trace_frame(directory):
    wall = time.time()
    frames, sampled_at, latency, error = frame_snapshot(directory)
    return {"frames": frames, "monotonic_s": sampled_at, "wall_start_s": wall,
            "wall_end_s": time.time(), "ipc_ms": latency, "error": error}


def frame_trace(samples, minute, settled, ticks, settled_start=0):
    first, last = samples[settled_start], samples[settled_start + settled]
    frames, error = sampled_frames(first, last, minute, minute)
    if error is None and abs(last["monotonic_s"] - first["monotonic_s"] - settled) > 0.25:
        frames, error = None, "settled window sample missed its deadline"
    settled_result = {"frames_in_settled_window": frames, "settled_frame_error": error,
                      "settled_window_pass": None if frames is None else frames == 0,
                      "settled_samples": [first, last]}
    tick_results = []
    for boundary, (start, end) in ticks:
        before, after = samples[start], samples[end]
        count, error = sampled_frames(before, after, boundary - 60, boundary)
        if error is None and not (
            0 < boundary - before["wall_start_s"] < 1 and
            AFTER_TICK - 0.1 <= after["wall_end_s"] - boundary < 2
        ):
            count, error = None, "clock tick sample missed its bracket"
        tick_results.append({"boundary_unix_s": boundary, "frames": count, "error": error,
                             "samples": [before, after]})
    return {**settled_result, "clock_tick_frames_estimate": total([tick["frames"] for tick in tick_results]),
            "clock_tick_windows": tick_results}


def measure_idle(pid, duration, session):
    native = session.args.target == "jgt"
    start = time.monotonic()
    wall = time.time()
    settled, ticks = idle_schedule(wall, duration)
    settled_start = safe_idle_delay(wall, settled)
    minute = int(wall + settled_start) // 60 * 60
    regular_offsets = {0, *range(5, math.ceil(duration), 5), duration}
    memory_offsets = {offset for offset in MEMORY_OFFSETS if offset <= duration}
    frame_offsets = {settled_start, settled_start + settled,
                     *(offset for _, window in ticks for offset in window)} if native else set()
    samples, trace, memory = [], {}, []
    names = ("pss_kib", "uss_kib", "anonymous_kib", "pss_anon_kib")
    start_gpu = dgpu_active()
    for offset in sorted(regular_offsets | frame_offsets | memory_offsets):
        session.sleep_until(start + offset)
        if offset in frame_offsets:
            trace[offset] = trace_frame(session.target_directory)
        if offset in regular_offsets:
            samples.append(counters(pid, idle=True))
            if offset == duration:
                end_gpu = dgpu_active()
        if offset in memory_offsets:
            sample_time = time.monotonic()
            sample = memory_sample(pid)
            sample.update(offset_s=offset, elapsed_s=sample_time - start, sampled_at=utc_timestamp())
            if session.niri is not None:
                niri = memory_sample(session.niri.pid)["main"]
                sample["niri"] = {name: niri[name] for name in names}
                sample["target_tree_plus_niri"] = {
                    name: total([sample["tree"][name], niri[name]]) for name in names}
            memory.append(sample)
    start = samples[0]["timestamp_s"]
    elapsed = samples[-1]["timestamp_s"] - start
    rss = [{"elapsed_s": sample["timestamp_s"] - start,
            "rss_kib": memory_tree(sample["processes"])["rss_kib"],
            "pids": sorted(sample["processes"])} for sample in samples]
    cpu, switches = (window_delta(samples, name) for name in ("cpu", "switches"))
    idle = {
        "elapsed_s": elapsed,
        "cpu_pct": 100 * cpu / TICKS / elapsed if cpu is not None else None,
        "context_switches_per_s": switches / elapsed if switches is not None else None,
        "rss_growth_kib_per_min": rss_slope(rss),
        "gpu_render_busy_ns": window_delta(samples, "gpu"),
        "dgpu_runtime_active_ms": delta(start_gpu, end_gpu),
        "rss_samples": rss,
        **(frame_trace(trace, minute, settled, ticks, settled_start) if native else {}),
    }
    return idle, memory_medians(memory)


def read_exact(conn, size, deadline):
    data = bytearray()
    while len(data) < size:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError
        conn.settimeout(remaining)
        chunk = conn.recv(size - len(data))
        if not chunk:
            raise ValueError("short IPC reply")
        data.extend(chunk)
    return data


def status_snapshot(directory, timeout=FRAME_QUERY_TIMEOUT):
    started = time.monotonic()
    deadline = started + timeout
    status, error = None, None
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as conn:
            conn.settimeout(timeout)
            conn.connect(str(directory / "jgt-shell/ipc.sock"))
            for request_id, method, params in ((1, "hello", {"min": 1, "max": 1}), (2, "status", {})):
                data = json_line({"id": request_id, "method": method, "params": params}).rstrip(b"\n")
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError
                conn.settimeout(remaining)
                conn.sendall(len(data).to_bytes(4, "little") + data)
                size = int.from_bytes(read_exact(conn, 4, deadline), "little")
                if not 0 < size <= 65536:
                    raise ValueError("invalid IPC reply length")
                reply = json.loads(read_exact(conn, size, deadline))
                if reply["id"] != request_id:
                    raise ValueError("unexpected IPC reply ID")
            status = reply["result"]
            if not isinstance(status, dict):
                raise ValueError("invalid status reply")
    except TimeoutError:
        error = "timeout"
    except (OSError, ValueError, TypeError, KeyError, RecursionError):
        error = "invalid or unavailable status reply"
    finished = time.monotonic()
    return status if error is None else None, finished, (finished - started) * 1000, error


def measure_first_presentation(directory, started_ns, monitor):
    deadline = time.monotonic() + STARTUP_PRESENTATION_TIMEOUT
    while True:
        monitor()
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            return {"first_presentation_ms": None,
                    "first_presentation_error": "first presentation was not reported within 5 s"}
        status, _, _, _ = status_snapshot(directory, timeout=min(remaining, FRAME_QUERY_TIMEOUT))
        startup = (status or {}).get("startup")
        sample = startup.get("first_presentation") if isinstance(startup, dict) else None
        if sample is not None:
            if isinstance(sample, dict):
                clock, ns, proxy = (sample.get(key) for key in ("clock_id", "ns", "proxy"))
                if type(clock) is int and clock != time.CLOCK_MONOTONIC:
                    return {"first_presentation_ms": None,
                            "first_presentation_error": f"presentation clock {clock} is not CLOCK_MONOTONIC"}
                if type(clock) is int and type(ns) is int and ns >= started_ns and type(proxy) is bool:
                    return {"first_presentation_ms": (ns - started_ns) / 1e6, "first_presentation_proxy": proxy}
            return {"first_presentation_ms": None, "first_presentation_error": "invalid first presentation sample"}
        sleep_until(min(deadline, time.monotonic() + FRAME_QUERY_TIMEOUT))


def frame_snapshot(directory):
    status, finished, latency, error = status_snapshot(directory)
    if status is None:
        return None, finished, latency, error
    render = status.get("render")
    frames = render.get("frames_rendered") if isinstance(render, dict) else None
    if type(frames) is not int or frames < 0:
        return None, finished, latency, "invalid frame counter"
    return frames, finished, latency, None


def nested_switch(session, index):
    started = time.monotonic()
    error, reply_ms = None, None
    try:
        result = subprocess.run(["niri", "msg", "action", "focus-workspace", str(index)],
                                env=session.env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL, timeout=2)
        reply_ms = (time.monotonic() - started) * 1000
        if result.returncode:
            error = f"niri msg exited with status {result.returncode}"
    except subprocess.TimeoutExpired:
        error = "timeout"
    except OSError:
        error = "niri msg could not start"
    return {"ipc_reply_ms": reply_ms, "ipc_wait_ms": (time.monotonic() - started) * 1000,
            "ipc_error": error}


def measure_switches(pid, session):
    native = session.args.target == "jgt"
    initial_frame = frame_snapshot(session.target_directory) if native else None
    before_frame = initial_frame[0] if native else None
    switches = []
    pending = []
    with ThreadPoolExecutor(max_workers=20) as replies:
        before = counters(pid, rss=True)
        rss = [memory_tree(before["processes"])["rss_kib"]]
        start = time.monotonic()
        for count in range(20):
            index = 2 if count % 2 == 0 else 1
            switched_at = time.monotonic()
            item = {"workspace": index, "offset_ms": (switched_at - start) * 1000}
            if session.fake_niri is not None:
                if not session.fake_niri.switch(index):
                    raise RuntimeError("target disconnected from the fake niri EventStream")
                item["event_dispatch_ms"] = (time.monotonic() - switched_at) * 1000
            else:
                pending.append((item, replies.submit(nested_switch, session, index)))

            deadline = start + (count + 1) * SWITCH_INTERVAL
            if native:
                # Leave time for the status reply before emitting the next switch.
                session.sleep_until(deadline - FRAME_QUERY_TIMEOUT - 0.01)
                frame, sampled_at, latency, error = frame_snapshot(session.target_directory)
                item.update(frames_rendered=frame - before_frame if frame is not None
                            and before_frame is not None and frame >= before_frame else None,
                            frame_sample_offset_ms=(sampled_at - start) * 1000,
                            frame_ipc_ms=latency, frame_ipc_error=error)
                before_frame = frame
            session.sleep_until(deadline)
            after = counters(pid, rss=True)
            rss.append(memory_tree(after["processes"])["rss_kib"])
            ticks = delta(before["cpu"], after["cpu"])
            item.update(cpu_ms=1000 * ticks / TICKS if ticks is not None else None,
                        cpu_window_end_ms=(after["timestamp_s"] - start) * 1000)
            switches.append(item)
            before = after
    for item, reply in pending:
        item.update(reply.result())
    return {**interaction_metrics(switches, initial_frame),
            "rss_peak_kib": max(rss) if all(value is not None for value in rss) else None}


def interaction_metrics(switches, initial_frame):
    result = {"switches": switches}
    for source, metric in (("cpu_ms", "cpu_ms_per_switch"), ("frames_rendered", "frames_per_switch"),
                           ("ipc_reply_ms", "ipc_reply_ms"), ("frame_ipc_ms", "frame_ipc_ms"),
                           ("event_dispatch_ms", "event_dispatch_ms")):
        values = [item[source] for item in switches if item.get(source) is not None]
        if source == "cpu_ms" or any(source in item for item in switches):
            result[metric] = statistics.mean(values) if values else None
    for name in ("ipc_error", "frame_ipc_error"):
        if any(name in item for item in switches):
            result[f"{name}s"] = sum(item.get(name) is not None for item in switches)
    if initial_frame is not None:
        frame, _, latency, error = initial_frame
        result["initial_frame_sample"] = {"frames_rendered": frame, "frame_ipc_ms": latency,
                                          "frame_ipc_error": error}
    return result


def read_stats(path):
    for line in reversed(read(path).splitlines()):
        if line.startswith("{"):
            try:
                payload = json.loads(line)
            except ValueError:
                continue
            if isinstance(payload, dict) and "frames_rendered" in payload:
                return payload
    raise RuntimeError("jgt-shell exited without frame statistics")


def native_graphics(stack):
    keys = (*GL_KEYS, "egl_vendor", "egl_version")
    if not isinstance(stack, dict) or type(stack.get("software")) is not bool or not all(
        isinstance(stack.get(key), str) and stack[key].strip() for key in keys
    ):
        raise ValueError("jgt-shell did not report complete EGL and GL context information")
    return {**{key: graphics_text(stack[key]) for key in keys}, "software": stack["software"]}


def collect_attribution(session, target, record):
    proc = PROC / str(target.pid)
    validate_process_binary(proc, session.args.target_binary)
    if session.args.target == "jgt":
        status, _, _, error = status_snapshot(session.target_directory)
        if status is None:
            raise RuntimeError(f"post-warmup status query failed ({error})")
        stack = native_graphics(status.get("graphics_stack"))
        if status.get("lite") is not True:
            raise ValueError("jgt-shell did not activate the Lite profile")
        # jgt-shell reports graphics.eglVendor resolution as egl_selection (ADR-0016).
        decision = status.get("egl_selection")
        if isinstance(decision, dict):
            record["egl_vendor_decision"] = {
                key: graphics_text(value) for key, value in decision.items()
                if key in ("policy", "main_device_driver", "driver", "chosen_vendor", "selected_vendor",
                           "vendor", "reason") and isinstance(value, str)}
        memory = status.get("memory_attribution")
        if not isinstance(memory, dict):
            raise ValueError("jgt-shell did not report memory attribution")
        record["native_memory"] = memory
    else:
        stack = session.qml_graphics.copy()
        if not all(stack.get(key) for key in GL_KEYS):
            raise ValueError("Qt startup log did not report GL vendor, renderer and version")
        stack.update(egl_vendor=None, egl_version=None,
                     software=any(name in stack["gl_renderer"].lower() for name in SOFTWARE_NAMES))
    with (proc / "maps").open(errors="replace") as stream:
        libraries = parse_maps(stream)
    record["graphics_stack"] = {**stack, "mapped_gl_libraries": libraries,
                                **process_graphics_fds(proc)}
    record["graphics_stack"]["drm_residency_observable"] = any(
        name.startswith("drm-resident-") for totals in record["graphics_stack"]["drm_memory_by_driver_bytes"].values()
        for name in totals)
    with (proc / "smaps").open(errors="replace") as stream:
        record["memory"]["attribution"] = parse_smaps(stream, str(session.args.target_binary))


def measure_cold(session, candidates, target_identity, record):
    overrides = {}
    for kind in ("CACHE", "STATE"):
        path = session.target_directory / f"cold-{kind.lower()}"
        path.mkdir(mode=0o700)
        overrides[f"XDG_{kind}_HOME"] = str(path)
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as notify:
        notify.bind(str(session.target_directory / "notify-cold"))
        record["cold_start"] = cold_eviction(candidates, target_identity)
        target, startup = session.start_target(notify, overrides, name="target-cold")
    validate_process_binary(PROC / str(target.pid), session.args.target_binary)
    record["cold_start"].update(startup)


def run_once(args, record, session):
    first = len(session.processes)
    try:
        session.begin_target_run(args, record["global_run"])
        if session.niri is not None:
            record["niri_compositor"] = {"pid": session.niri.pid,
                                         "version": session.settings["versions"]["niri"]}
            baseline = memory_sample(session.niri.pid)["main"]
        with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as notify:
            notify.bind(str(session.target_directory / "notify"))
            target, startup = session.start_target(notify)
        record.update(startup)
        record["ready"] = True
        native = args.target == "jgt"
        maps = PROC / str(target.pid) / "maps"
        candidates = process_maps(maps) if native else {}
        if native:
            executable = args.target_binary.stat()
            target_identity = (executable.st_dev, executable.st_ino)
        if session.fake_niri is not None:
            wait_for(lambda: True if session.fake_niri.stream is not None else None,
                     "the target's fake niri EventStream", [target, *session.required])
        session.sleep_until(time.monotonic() + args.warmup)
        record["idle"], record["memory"] = measure_idle(target.pid, args.idle, session)
        record["idle_survived"] = target.poll() is None
        collect_attribution(session, target, record)
        if args.matrix and any(record["memory"]["tree"].get(key) is None for key in
                               ("pss_anon_kib", "private_excluding_clean_file_kib")):
            raise RuntimeError("required process-tree memory counters are unavailable")
        if session.niri is not None:
            combined = record["memory"]["target_tree_plus_niri"]
            record["memory"]["niri_baseline_without_target"] = {name: baseline[name] for name in combined}
            record["memory"]["target_tree_plus_niri_delta"] = {
                name: value - baseline[name] if value is not None and baseline[name] is not None else None
                for name, value in combined.items()}
        record["interaction_scope"] = "fake-niri" if session.fake_niri is not None else "niri-real"
        record["interaction"] = measure_switches(target.pid, session)
        session.check_host(force=True)
        if native:
            candidates.update(process_maps(maps))
            candidates[target_identity] = str(args.target_binary)
        if target.poll() is not None:
            raise RuntimeError("target exited before SIGTERM")
        target.send_signal(signal.SIGTERM)
        record["exit_code"] = wait_for(target.poll, "target exit after SIGTERM", session.required,
                                       monitor=session.check_host)
        if record["exit_code"] not in ((0,) if native else (0, -signal.SIGTERM)):
            raise RuntimeError(f"unexpected target exit status {record['exit_code']} after SIGTERM")
        record["terminated"] = True
        if native:
            stats = read_stats(session.target_directory / "target.log")
            stats["graphics_stack"] = native_graphics(stats.get("graphics_stack"))
            record["frame_stats"] = stats
            measure_cold(session, candidates, target_identity, record)
        if any(process.poll() is not None for process in session.required):
            raise RuntimeError("the compositor or a fixture window exited during the run")
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError):
        session.check_host(force=True)
        raise
    finally:
        session.stop_targets(first)
        if record["exit_code"] is None and session.target is not None:
            record["exit_code"] = session.target.returncode


def scalar_metrics(run):
    result = {key: run[key] for key in ("startup_ms", "first_presentation_ms", "exit_code") if key in run}
    if "cold_start" in run:
        probe = run["cold_start"]
        prefix = "cold_start" if probe.get("target_binary_evicted") is True else "fresh_xdg_start"
        result[f"{prefix}.startup_ms"] = probe.get("startup_ms")
        if "first_presentation_ms" in probe:
            result[f"{prefix}.first_presentation_ms"] = probe["first_presentation_ms"]
    for scope in ("main", "tree", "niri", "target_tree_plus_niri", "niri_baseline_without_target",
                  "target_tree_plus_niri_delta"):
        result.update({f"{scope}.{name}": value
                       for name, value in run.get("memory", {}).get(scope, {}).items()})
    result.update({f"idle.{name}": value for name, value in run.get("idle", {}).items()
                   if type(value) in (int, float) or (value is None and not name.endswith("_error")
                                                      and not name.endswith("_pass"))})
    result.update({f"interaction.{name}": value for name, value in run.get("interaction", {}).items()
                   if isinstance(value, (int, float)) or value is None})
    for name, value in (run.get("frame_stats") or {}).items():
        if name in ("graphics_stack", "memory_attribution", "egl_selection", "startup"):
            continue
        if isinstance(value, dict):
            result.update({f"frames.{name}.{stat}": metric for stat, metric in value.items()
                           if metric is None or type(metric) in (int, float)})
        elif value is None and name == "presented_interval_us":
            result.update({f"frames.{name}.{stat}": None for stat in ("p50", "p95", "p99", "samples")})
        else:
            result[f"frames.{name}"] = value
    return result


def run_order(records):
    keys = ("global_run", "target", "egl_vendor", "sample", "attempt", "started_at", "finished_at", "status",
            "pair", "session_id", "target_policy", "compositor_policy", "graphics_stack",
            "egl_vendor_decision", "measurement_scope")
    cold_keys = ("label", "target_binary_evicted", "first_presentation_ms", "first_presentation_proxy",
                 "first_presentation_error")
    return [dict({key: run.get(key) for key in keys},
                 cold_start={key: run["cold_start"].get(key) for key in cold_keys} if "cold_start" in run else None)
            for run in records if "global_run" in run]


def order_table(order):
    lines = ["## Actual run order (UTC)", "",
             "| Global run | Pair | Target | Target policy | Compositor policy | Sample | Attempt | Started | Finished | Status | GL / EGL identity | Scope |",
             "|---:|---|---|---|---|---:|---:|---|---|---|---|---|"]
    keys = ("global_run", "pair", "target", "target_policy", "compositor_policy", "sample",
            "attempt", "started_at", "finished_at", "status")
    for run in order:
        graphics = run["graphics_stack"] or {}
        identity = " / ".join(graphics[key] for key in (*GL_KEYS, "egl_vendor", "egl_version")
                              if graphics.get(key))
        if run["egl_vendor_decision"]:
            identity += " / " + json.dumps(run["egl_vendor_decision"], sort_keys=True)
        policy = run["compositor_policy"]
        row = dict(run, compositor_policy=", ".join(f"{key}={value}" for key, value in policy.items()))
        cells = [row[key] for key in keys] + [identity or "unavailable", run["measurement_scope"]]
        lines.append("| " + " | ".join(str(cell if cell is not None else "—").replace("|", "&#124;")
                                      .replace("\n", " ") for cell in cells) + " |")
    return [*lines, ""]


def summarize(records, settings):
    grouped = {target: [run for run in records if run["target"] == target]
               for target in sorted({run["target"] for run in records})}
    result = {"settings": settings, "targets": {}, "run_order": run_order(records),
              "invalid_runs": [{key: run[key] for key in ("run", "sample", "attempt", "target", "status", "error")}
                               for run in records if run["status"] != "ok"]}
    for target, runs in grouped.items():
        successful = [run for run in runs if run["status"] == "ok"]
        samples = [scalar_metrics(run) for run in successful]
        metrics = {}
        for name in sorted({name for sample in samples for name in sample}):
            values = [sample[name] for sample in samples if sample.get(name) is not None]
            metrics[name] = {
                "median": statistics.median(values) if values else None,
                "min": min(values) if values else None,
                "max": max(values) if values else None,
                "n": len(values),
            }
        budgets = {}
        if target == "jgt":
            for label, metric, limit in (*rss_budgets(), ("Idle CPU (%)", "idle.cpu_pct", 0.1)):
                values = [sample[metric] for sample in samples if sample.get(metric) is not None]
                budgets[label] = {"limit": limit, "over": sum(value > limit for value in values),
                                  "n": len(values)}
        attribution = [run["memory"]["attribution"]["categories"] for run in successful
                       if "attribution" in run.get("memory", {})]
        settled = [run.get("idle", {}).get("settled_window_pass") for run in successful]
        result["targets"][target] = {"completed": len(samples), "attempted": len(runs),
                                     "settled_window_gate": {label: sum(value is expected for value in settled)
                                                             for label, expected in (("pass", True), ("fail", False),
                                                                                     ("unverified", None))}
                                     if target == "jgt" else None,
                                     "metrics": metrics, "budget_comparisons": budgets,
                                     "memory_attribution_median_kib": {
                                         category: {f"{key}_kib": statistics.median(
                                             sample[category][f"{key}_kib"] for sample in attribution
                                         ) for key in MEMORY_FIELDS}
                                         for category in CATEGORIES
                                     } if attribution else {}}
    return result


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2, sort_keys=True, allow_nan=False) + "\n")


def summary_lines(summary, *, include_order=True):
    settings = summary["settings"]
    renderer = settings["renderer"] + (" (software)" if settings["software"] else "")
    lines = [f"{settings['compositor']}, renderer {renderer}, requested EGL policy {settings['egl_vendor']}, "
             f"{settings['warmup_s']} s warmup, {settings['idle_s']} s idle.", "",
             "RSS budgets are non-gating. Idle CPU budget is 0.1% of one logical CPU.", ""]
    if settings.get("software_reason"):
        lines.extend([f"Software rendering selection — {settings['software_reason']}.", ""])
    if summary.get("session_error"):
        detail = " ".join(summary["session_error"].splitlines())
        lines.extend([f"Private session failed — {detail}.", ""])
    if include_order and summary["run_order"]:
        lines.extend(order_table(summary["run_order"]))
    for target, data in summary["targets"].items():
        lines.extend([f"## {target} / {settings['egl_vendor']}", "",
                      f"{data['completed']} of {data['attempted']} runs completed.", ""])
        if gate := data["settled_window_gate"]:
            lines.extend([f"Zero-frame settled window — {gate['pass']} pass, {gate['fail']} fail, "
                          f"{gate['unverified']} unverified.", ""])
        for label, metric in ((COLD_LABEL, "cold_start.startup_ms"),
                              (FRESH_XDG_LABEL, "fresh_xdg_start.startup_ms")):
            if metric in data["metrics"]:
                lines.extend([f"{label} — {data['metrics'][metric]['n']} samples.", ""])
        lines.extend(["| Metric | Median | Min | Max | Samples |", "|---|---:|---:|---:|---:|"])
        for name, stats in data["metrics"].items():
            values = ["—" if stats[key] is None else f"{stats[key]:.6g}"
                      for key in ("median", "min", "max", "n")]
            lines.append(f"| {name} | {' | '.join(values)} |")
        lines.append("")
        if data["memory_attribution_median_kib"]:
            lines.extend(["### Main-process memory attribution (median KiB)", "",
                          "| Category | RSS | PSS | Private | Anonymous | Swap |",
                          "|---|---:|---:|---:|---:|---:|"])
            for category, values in data["memory_attribution_median_kib"].items():
                columns = " | ".join(f"{values[f'{key}_kib']:g}" for key in MEMORY_FIELDS)
                lines.append(f"| {category} | {columns} |")
            lines.append("")
        for label, stats in data["budget_comparisons"].items():
            lines.append(f"- {stats['over']} of {stats['n']} samples exceeded the "
                         f"{label} budget of {stats['limit']:g}.")
        lines.append("")
    if summary["invalid_runs"]:
        lines.extend(["## Invalid attempts", ""])
        for run in summary["invalid_runs"]:
            reason = " ".join(run["error"].splitlines())
            lines.append(f"- Run {run['run']} ({run['target']}, sample {run['sample']}, "
                         f"attempt {run['attempt']}) **{run['status']}** — {reason}")
        lines.append("")
    return lines


def write_summary(out, summary):
    write_json(out / "summary.json", summary)
    (out / "summary.md").write_text("\n".join(["# JGT subset benchmark", "", *summary_lines(summary)]))


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    targets = parser.add_mutually_exclusive_group()
    targets.add_argument("--target", choices=("jgt", "qml"))
    targets.add_argument("--matrix", action="store_true", help="run both targets in matched EGL policy pairs")
    parser.add_argument("--egl-pair", choices=PAIRS,
                        help="matrix policy pair (default: system and Mesa fixture)")
    parser.add_argument("--order", choices=("interleaved", "grouped"), default="interleaved",
                        help="matrix variant order (default: interleaved)")
    parser.add_argument("--runs", type=int, default=GATE_RUNS)
    parser.add_argument("--warmup", type=float, default=SETTLING_SECONDS, metavar="S")
    parser.add_argument("--idle", type=float, default=MEMORY_OFFSETS[-1], metavar="S")
    parser.add_argument("--compositor", choices=("headless-gpu", "headless-niri", "nested-niri", "headless-sway"),
                        default="headless-gpu", help="compositor mode (default: headless-gpu)")
    parser.add_argument("--allow-software", action="store_true",
                        help="allow pixman with llvmpipe for headless runs")
    parser.add_argument("--repeat-invalid", type=int, default=2, metavar="N",
                        help="retry each invalid run up to N times (default: 2)")
    parser.add_argument("--egl-vendor", choices=("system", "mesa", "product"))
    parser.add_argument("--compositor-egl-vendor", choices=("system", "mesa"),
                        help="GLVND policy for private GLES2 Sway and headless niri")
    parser.add_argument("--render-node", type=Path, metavar="PATH",
                        help="DRM render node for the headless-gpu compositor (default: the boot-VGA node; "
                             "the harness never falls back to another node by itself)")
    parser.add_argument("--jgt-binary", type=Path, default=ROOT / "build/release/apps/shell/jgt-shell")
    parser.add_argument("--allow-dirty", action="store_true", help="permit and record an uncommitted build")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--self-test", action="store_true", help="test the fixture and metrics without a compositor")
    args = parser.parse_args()
    if args.self_test:
        return args
    if (args.target is None and not args.matrix) or args.out is None:
        parser.error("--target or --matrix, and --out, are required for benchmark runs")
    if args.matrix and args.egl_vendor:
        parser.error("select matrix target policies with --egl-pair")
    if not args.matrix and args.egl_pair:
        parser.error("--egl-pair requires --matrix")
    args.egl_vendor = args.egl_vendor or "system"
    if args.target == "qml" and args.egl_vendor == "product":
        parser.error("the product EGL policy applies to JGT")
    if args.runs < 1:
        parser.error("--runs must be positive")
    if not math.isfinite(args.warmup) or args.warmup < 0:
        parser.error("--warmup must be finite and nonnegative")
    if not math.isfinite(args.idle) or args.idle <= 0:
        parser.error("--idle must be finite and positive")
    if args.repeat_invalid < 0:
        parser.error("--repeat-invalid must be nonnegative")
    if args.compositor == "headless-sway" and not args.allow_software:
        parser.error("headless-sway requires --allow-software")
    if args.compositor == "headless-niri" and (args.allow_software or args.render_node is not None):
        parser.error("headless-niri requires GLES2 on the boot-VGA node")
    if (args.egl_vendor == "mesa" or (args.matrix and args.egl_pair not in ("system", "product-system"))
            or args.compositor_egl_vendor == "mesa") and not Path(MESA_VENDOR).is_file():
        parser.error(f"this configuration requires {MESA_VENDOR}")
    if args.compositor_egl_vendor == "mesa" and args.compositor in ("headless-sway", "nested-niri"):
        parser.error("Mesa compositor pinning requires private GLES2 Sway")
    return args


def test_attribution():
    cases = (
        ("[heap]", "heap_anon"), ("", "heap_anon"), ("[stack]", "stacks"),
        ("[anon: stack and tls:123]", "stacks"), ("/test/libEGL_mesa.so.0", "gl_egl"),
        ("/test/libEGL_nvidia.so.0", "gl_egl"), ("/test/libnvidia-glcore.so.1", "gl_egl"),
        ("/test/libgallium-26.0.so", "gl_egl"), ("/test/libLLVM.so.22", "gl_egl"),
        ("/test/iris_dri.so", "gl_egl"), ("/test/i915_dri.so", "gl_egl"),
        ("/test/libdrm_intel.so.1", "gl_egl"), ("/dev/dri/renderD128", "drm_gpu_buffers"),
        ("/dmabuf (deleted)", "drm_gpu_buffers"), ("/memfd:gbm-buffer (deleted)", "drm_gpu_buffers"),
        ("/memfd:jgt-wayland-shm (deleted)", "wayland_shm"),
        ("/dev/shm/wl_shm-private-token (deleted)", "wayland_shm"),
        ("/test/libharfbuzz.so.0", "text_fonts"), ("/test/private/Test Font.ttc", "text_fonts"),
        ("/test/fontconfig/test.cache-8", "text_fonts"), ("/test/librsvg-2.so.2", "image_svg"),
        ("/test/libQt6Core.so.6", "qt"), ("/test/qmlcache/test.qmlc", "qt"),
        ("/test/libgio-2.0.so.0", "glib"), ("/test/libc.so.6", "c_cpp_runtime"),
        ("/test/jgt-shell", "executable"), ("/test/libmount.so.1", "other"),
        ("/memfd:0000:01:00.0 (deleted)", "other"),
    )
    mappings = [
        f"{i:x}1000-{i:x}2000 r--p 00000000 00:01 2 {path}\n"
        f"Rss: {i + 10} kB\nPss: {i} kB\nPrivate_Clean: 2 kB\nPrivate_Dirty: 3 kB\n"
        "Anonymous: 4 kB\nSwap: 1 kB\n"
        for i, (path, _) in enumerate(cases, 1)
    ]
    result = parse_smaps("".join(mappings).splitlines(), "/test/jgt-shell")
    for category, values in result["categories"].items():
        indices = [i for i, (_, expected) in enumerate(cases, 1) if expected == category]
        assert values == {"rss_kib": sum(i + 10 for i in indices), "pss_kib": sum(indices),
                          "private_kib": 5 * len(indices), "anonymous_kib": 4 * len(indices),
                          "swap_kib": len(indices)}
    top = result["top_25_by_pss"]
    assert [row["pss_kib"] for row in top] == list(range(len(cases), len(cases) - 25, -1))
    top_json = json.dumps(top)
    assert "Test Font.ttc" in top_json and all(
        value not in top_json for value in ("/test", "0000:01:00.0", "renderD128", "private-token")
    )
    assert parse_maps("".join(mappings).splitlines()) == sorted(
        Path(path).name for path, category in cases if category == "gl_egl"
    )
    try:
        parse_smaps([mappings[0].splitlines()[0]], "/test/jgt-shell")
    except ValueError:
        pass
    else:
        raise AssertionError("incomplete smaps was accepted")

    raw = ("drm-driver:\ti915\ndrm-pdev:\t0000:01:00.0\ndrm-client-id:\t12\n"
           "drm-total-system:\t8 KiB\ndrm-resident-stolen:\t1 MiB\ndrm-shared-vram:\t42 B\n"
           "drm-total-invalid:\t5 ns\ndrm-engine-render:\t1000 ns\nserial:\tprivate\n")
    assert parse_drm_fdinfo(raw) == ("i915", {"drm-total-system": 8192,
                                           "drm-resident-stolen": 1048576, "drm-shared-vram": 42})
    assert qml_gl_fields("DEBUG qt.scenegraph.general: GL_VENDOR:   Mesa") == {"gl_vendor": "Mesa"}
    assert qml_gl_fields("INFO qt.rhi.general: OpenGL VENDOR: Mesa RENDERER: Intel (0000:01:00.0) "
                         "VERSION: 4.6 Mesa 26") == {"gl_vendor": "Mesa", "gl_renderer": "Intel (<redacted>)",
                                                    "gl_version": "4.6 Mesa 26"}

    head = "a" * 40
    version = f"jgt-shell 0.1.0 revision={head} describe=v0.1.0 dirty=false build_type=Release"
    assert verify_version(version, head, False, "Release") == "v0.1.0"
    for details in (("b" * 40, False, "Release"), (head, True, "Release"), (head, False, "Debug")):
        try:
            verify_version(version, *details)
        except ValueError:
            pass
        else:
            raise AssertionError("mismatched build provenance was accepted")
    return result


def test_gate():
    from io import BytesIO
    from unittest.mock import Mock, patch

    slots = list(variant_samples(GATE_RUNS, interleaved=True))
    assert [target for target, _ in slots] == ["jgt", "qml", "qml", "jgt"] * 3
    assert [sample for target, sample in slots if target == "qml"] == list(range(1, 7))
    assert list(variant_samples(2, interleaved=False)) == [("jgt", 1), ("jgt", 2), ("qml", 1), ("qml", 2)]
    assert safe_idle_delay(118, SETTLED_SECONDS) == 3 and safe_idle_delay(120, SETTLED_SECONDS) == 1
    assert safe_idle_delay(125, SETTLED_SECONDS) == 0
    settled, ticks = idle_schedule(100, 140)
    assert settled == 5 and ticks == [(120, (19.5, 21)), (180, (79.5, 81)), (240, (139.5, 141))]
    assert idle_schedule(110, 2) == (2, [])

    def frame(offset, count):
        return {"frames": count, "wall_start_s": 100 + offset, "wall_end_s": 100 + offset + 0.01,
                "monotonic_s": 200 + offset + 0.01, "error": None}

    trace = {offset: frame(offset, count) for offset, count in zip(
        (0, 5, 19.5, 21, 79.5, 81, 139.5, 141), (7, 7, 8, 9, 10, 11, 12, 14)
    )}
    result = frame_trace(trace, 60, settled, ticks)
    assert result["settled_window_pass"] is True and result["clock_tick_frames_estimate"] == 4
    trace[5]["frames"] = 8
    assert frame_trace(trace, 60, settled, ticks)["settled_window_pass"] is False
    trace[5]["wall_end_s"] = 120
    trace[19.5]["error"] = "timeout"
    result = frame_trace(trace, 60, settled, ticks)
    assert result["frames_in_settled_window"] is None and result["clock_tick_frames_estimate"] is None
    assert result["clock_tick_windows"][1]["frames"] == 1
    assert dgpu_changes({"a": 8, "b": 1}, {"a": 11, "c": 2}) == {"a": 3}

    with tempfile.TemporaryDirectory() as scratch:
        path = Path(scratch)
        proc = path / "proc"
        files = {}
        for name in ("shared", "private copy", "partial", "removed (deleted)"):
            candidate = path / name
            candidate.write_bytes(b"fixture")
            st = candidate.stat()
            files[name] = (st.st_dev, st.st_ino)

        def line(identity, filename):
            device, inode = identity
            return f"10-20 r--p 00 {os.major(device):x}:{os.minor(device):x} {inode} {filename}\n"

        for pid, uid in ((10, 1000), (11, 1001), (12, 1000)):
            process = proc / str(pid)
            process.mkdir(parents=True)
            (process / "status").write_text(f"Uid:\t{uid}\t{uid}\t{uid}\t{uid}\n")
        (proc / "10/maps").write_text(line(files["shared"], "/usr/lib/another hard link"))
        (proc / "11/maps").write_text(line(files["private copy"], "/usr/lib/another hard link"))
        (proc / "12/maps").mkdir()  # A maps read fails even when the self-test runs as root.
        mapped = path / "target-maps"
        mapped.write_text("".join(line(identity, path / name) for name, identity in files.items()))

        for target, label, evicted in (("private copy", COLD_LABEL, True), ("partial", FRESH_XDG_LABEL, False)):
            requested = set()

            def advise(descriptor):
                requested.add(os.fstat(descriptor).st_ino)

            def residency(descriptor, size):
                assert size == len(b"fixture")
                inode = os.fstat(descriptor).st_ino
                if inode not in requested:
                    return 8192
                return 4096 if inode == files["partial"][1] else 0

            report = cold_eviction(process_maps(mapped), files[target], proc=proc, uid=1000,
                                   advise=advise, residency=residency)
            assert report["unreadable_proc_pids"] == [12]
            assert report["skipped_shared"] == [redact_home(str(path / "shared"))]
            assert requested == {files[name][1] for name in ("private copy", "partial")}
            assert report["skipped_other"][0]["reason"] == "mapping was deleted"
            assert report["evicted"] == [{"path": redact_home(str(path / "private copy")),
                                          "resident_bytes_before": 8192,
                                          "resident_bytes_after": 0}]
            assert report["partially_resident"] == [{"path": redact_home(str(path / "partial")),
                                                     "resident_bytes_before": 8192,
                                                     "resident_bytes_after": 4096}]
            assert report["evicted_bytes"] == 12288 and report["residual_resident_bytes"] == 4096
            assert report["label"] == label and report["target_binary_evicted"] is evicted
            report["startup_ms"] = 20
            metric = "cold_start.startup_ms" if evicted else "fresh_xdg_start.startup_ms"
            assert scalar_metrics({"cold_start": report}) == {metric: 20}

        settings = {"compositor": "headless-gpu", "renderer": "gles2", "software": False,
                    "egl_vendor": "system", "warmup_s": 0, "idle_s": 1}
        args = argparse.Namespace(target="jgt", egl_vendor="system", out=path, runs=2, repeat_invalid=5,
                                  matrix=False, allow_software=False)
        gpu_readings = iter({"gpu": reading} for reading in (0, 1, 2, 2, 2, 2, 5, 5))

        def fake_run(_args, record, *_):
            if record["global_run"] in (2, 3):
                raise RuntimeError("fixture failure")
            record.update(startup_ms=20 * record["global_run"], idle={"settled_window_pass": True})

        verified = []
        key = ("jgt", "system")
        variants = {key: (args, settings, [])}
        with patch(__name__ + ".dgpu_active", side_effect=lambda: next(gpu_readings)), \
                patch(__name__ + ".run_once", side_effect=fake_run), \
                patch.object(Session, "start_fixture"), patch.object(Session, "start_compositor") as compositor:
            assert measure(args, variants, [(key, 1), (key, 2)], None,
                           lambda *_: verified.append(True)) == 1
            compositor.assert_called_once()
        summary = json.loads((path / "summary.json").read_text())
        assert [run["status"] for run in summary["run_order"]] == ["contaminated", "invalid", "invalid", "ok"]
        assert [run["global_run"] for run in summary["run_order"]] == [1, 2, 3, 4]
        assert len({run["session_id"] for run in summary["run_order"]}) == 1
        assert all(run["started_at"].endswith("+00:00") and run["finished_at"] >= run["started_at"]
                   for run in summary["run_order"])
        assert summary["targets"]["jgt"]["metrics"]["startup_ms"]["median"] == 80
        assert len(verified) == 8

        runtime = path / "runtime"
        runtime.mkdir()
        with patch.dict(os.environ, {"WAYLAND_DISPLAY": "live", "NIRI_SOCKET": "/live/niri.sock",
                                     "__EGL_VENDOR_LIBRARY_FILENAMES": "forced"}):
            session = Session(runtime, argparse.Namespace(compositor="headless-niri"),
                              {"niri_egl_vendor": "mesa", "compositor_egl_vendor": "system"}, None, False)
        assert not {"WAYLAND_DISPLAY", "NIRI_SOCKET", "__EGL_VENDOR_LIBRARY_FILENAMES"} & session.env.keys()
        host = runtime / "gles2/wayland-1"
        session.env["SWAYSOCK"] = str(host.with_name("sway-ipc.test.sock"))
        child = Mock(pid=99, **{"poll.return_value": None})
        tree = {"nodes": [{"pid": 99, "id": 7}], "floating_nodes": []}
        output = {"winit": {"logical": {"width": 1920, "height": 1080, "scale": 1}}}
        with patch.object(session, "spawn", return_value=(child, 0)) as spawn, \
                patch.object(session, "ipc", side_effect=map(json.dumps, (tree, [{"success": True}], output))), \
                patch.object(session, "wait_for", side_effect=lambda check, _: check()), \
                patch(__name__ + ".nested_socket", side_effect=(runtime / "wayland-1", runtime / "niri.1.sock")):
            session.start_niri(host, headless=True)
        command, _, env = spawn.call_args.args
        assert command == ["niri", "-c", str(runtime / "niri.kdl")]
        assert env["WAYLAND_DISPLAY"] == str(host) and env["XDG_RUNTIME_DIR"] == str(runtime)
        assert "NIRI_SOCKET" not in env and env["__EGL_VENDOR_LIBRARY_FILENAMES"] == MESA_VENDOR
        assert session.env["NIRI_SOCKET"] == str(runtime / "niri.1.sock")
        assert "__EGL_VENDOR_LIBRARY_FILENAMES" not in session.env
        session.settings["niri_egl_vendor"] = "system"
        with patch.object(session, "spawn", return_value=(child, 0)) as spawn, \
                patch.object(session, "ipc", side_effect=map(json.dumps, (tree, [{"success": True}], output))), \
                patch.object(session, "wait_for", side_effect=lambda check, _: check()), \
                patch(__name__ + ".nested_socket", side_effect=(runtime / "wayland-1", runtime / "niri.1.sock")):
            session.start_niri(host, headless=True)
        assert "__EGL_VENDOR_LIBRARY_FILENAMES" not in spawn.call_args.args[2]
        with patch.object(session, "spawn", return_value=(child, 0)) as spawn, \
                patch.object(session, "ipc", return_value=json.dumps([
                    {"name": OUTPUT, "current_mode": {"width": WIDTH, "height": HEIGHT}, "scale": 1}])), \
                patch(__name__ + ".nested_socket", side_effect=(host, host.with_name("sway-ipc.test.sock"))):
            session.start_sway("gles2")
        assert "__EGL_VENDOR_LIBRARY_FILENAMES" not in spawn.call_args.args[2]
        target = argparse.Namespace(compositor="headless-niri", target="jgt", egl_vendor="product",
                                    target_binary=Path("/fixture/jgt"))
        with patch.object(session, "ipc"):
            session.begin_target_run(target, 1)
        config = session.target_directory / "config/jgt-shell/config.json"
        assert json.loads(config.read_text())["graphics"]["eglVendor"] == "auto"
        notify = Mock(**{"getsockname.return_value": "/fixture/notify", "recv.return_value": b"READY=1"})
        spawn_ns = time.clock_gettime_ns(time.CLOCK_MONOTONIC)
        with patch("time.clock_gettime_ns", return_value=spawn_ns) as clock, \
                patch("subprocess.Popen", return_value=child) as popen, \
                patch("select.select", return_value=([notify], [], [])), \
                patch(__name__ + ".status_snapshot", return_value=(
                    {"startup": {"first_presentation": {"clock_id": time.CLOCK_MONOTONIC,
                                                        "ns": spawn_ns + 15_000_000, "proxy": False}}},
                    0, 0, None)):
            calls = Mock()
            calls.attach_mock(clock, "clock")
            calls.attach_mock(popen, "popen")
            process, startup = session.start_target(notify)
        assert clock.call_args.args == (time.CLOCK_MONOTONIC,)
        assert [call[0] for call in calls.mock_calls] == ["clock", "popen", "clock"]
        assert process is child and startup == {"startup_ms": 0, "first_presentation_ms": 15,
                                               "first_presentation_proxy": False}
        assert "__EGL_VENDOR_LIBRARY_FILENAMES" not in popen.call_args.kwargs["env"]
        for policy in ("system", "mesa"):
            target.egl_vendor = policy
            with patch.object(session, "ipc"):
                session.begin_target_run(target, 2 if policy == "system" else 3)
            with patch.object(session, "spawn", return_value=(child, spawn_ns)) as spawn, \
                    patch("select.select", return_value=([notify], [], [])), \
                    patch(__name__ + ".measure_first_presentation", return_value={}):
                session.start_target(notify)
            assert ("__EGL_VENDOR_LIBRARY_FILENAMES" in spawn.call_args.args[2]) == (policy == "mesa")

        target.target = "qml"
        child.stdout = BytesIO(b"JGT-QML-READY\n")
        with patch.object(session, "ipc"):
            session.begin_target_run(target, 4)
        with patch.object(session, "spawn", return_value=(child, time.clock_gettime_ns(time.CLOCK_MONOTONIC))), \
                patch(__name__ + ".status_snapshot") as status:
            process, startup = session.start_target(notify)
        assert process is child and startup["startup_ms"] >= 0
        assert startup["first_presentation_ms"] is None and startup["first_presentation_error"] == "no shell IPC"
        status.assert_not_called()


def test_startup_presentation():
    from unittest.mock import patch

    def snapshot(sample):
        return {"startup": {"first_presentation": sample}}, 0, 0, None

    directory = Path("/fixture")
    started = 1_000_000_000
    sample = {"clock_id": time.CLOCK_MONOTONIC, "ns": started + 20_000_000, "proxy": False}
    with patch(__name__ + ".status_snapshot", side_effect=[snapshot(None), snapshot(sample)]) as status, \
            patch(__name__ + ".sleep_until"):
        assert measure_first_presentation(directory, started, lambda: None) == {
            "first_presentation_ms": 20, "first_presentation_proxy": False}
        assert status.call_count == 2
    for fields, expected in (
        ({"proxy": True}, {"first_presentation_ms": 20, "first_presentation_proxy": True}),
        ({"clock_id": time.CLOCK_REALTIME}, {"first_presentation_ms": None,
                                            "first_presentation_error": "presentation clock 0 is not CLOCK_MONOTONIC"}),
        ({"ns": started - 1}, {"first_presentation_ms": None,
                              "first_presentation_error": "invalid first presentation sample"}),
    ):
        with patch(__name__ + ".status_snapshot", return_value=snapshot({**sample, **fields})):
            assert measure_first_presentation(directory, started, lambda: None) == expected

    with patch(__name__ + ".status_snapshot", return_value=snapshot(None)) as status, \
            patch("time.monotonic", side_effect=(10, 14.99, 14.99, 15)), patch(__name__ + ".sleep_until") as sleep:
        assert measure_first_presentation(directory, started, lambda: None) == {
            "first_presentation_ms": None, "first_presentation_error": "first presentation was not reported within 5 s"}
        assert 0 < status.call_args.kwargs["timeout"] < FRAME_QUERY_TIMEOUT
        sleep.assert_called_once_with(15)


def test_memory_sampling():
    from unittest.mock import patch

    now = [100.0]
    readings = iter((1, 90, 3))

    def fake_memory(_pid):
        memory = {"pss_anon_kib": next(readings)}
        return {"main": memory, "tree": memory, "processes": {42: memory}}

    def fake_counters(_pid, **_mode):
        return {"timestamp_s": now[0], "cpu": {42: 1}, "switches": {}, "gpu": {},
                "processes": {42: {"rss_kib": 100}}}

    def sleep(deadline):
        now[0] = deadline

    session = argparse.Namespace(args=argparse.Namespace(target="qml"), niri=None, sleep_until=sleep)
    with patch("time.monotonic", side_effect=lambda: now[0]), \
            patch("time.time", side_effect=lambda: now[0]), \
            patch(__name__ + ".dgpu_active", return_value={}), \
            patch(__name__ + ".memory_sample", side_effect=fake_memory), \
            patch(__name__ + ".counters", side_effect=fake_counters):
        idle, memory = measure_idle(42, 60, session)
    assert idle["elapsed_s"] == 60 and memory["tree"]["pss_anon_kib"] == 3
    assert [sample["elapsed_s"] for sample in memory["samples"]] == [0, 30, 60]

    with tempfile.TemporaryDirectory() as scratch:
        process = Path(scratch)
        (process / "mountinfo").write_text("1 0 0:27 / /shmem rw - tmpfs tmpfs rw\n")
        (process / "smaps").write_text("".join(
            f"10-20 rw-p 0 {device} {inode} {name}\nPrivate_Clean: {clean} kB\nPrivate_Dirty: 2 kB\n"
            for device, inode, name, clean in (
                ("08:02", 123, "/usr/lib/file (deleted)", 100),
                ("00:00", 0, "[heap]", 3),
                ("00:01", 24, "/memfd:test (deleted)", 4),
                ("00:1b", 25, "/shmem/fixture", 5),
                ("00:1b", 26, "/dev/shm/shared", 6),
            )
        ))
        assert process_private_memory(process) == {
            "private_clean_file_kib": 100, "private_excluding_clean_file_kib": 28}


def self_test():
    attribution = test_attribution()
    print("PASS smaps, maps, DRM fdinfo, Qt GL logs, and build provenance")
    assert delta({1: 2, 2: 5}, {1: 6, 3: 4}) == 4
    assert window_delta([{"cpu": {1: ticks}} for ticks in (2, 5, 9)], "cpu") == 7
    assert rss_slope([{"elapsed_s": 0, "rss_kib": 100}, {"elapsed_s": 60, "rss_kib": 103}]) == 3
    switches = interaction_metrics([{"cpu_ms": 4, "frames_rendered": 2, "ipc_reply_ms": 310},
                                    {"cpu_ms": None, "frames_rendered": None, "ipc_error": "timeout"}], None)
    assert switches["cpu_ms_per_switch"] == 4
    assert switches["frames_per_switch"] == 2
    assert switches["ipc_reply_ms"] == 310 and switches["ipc_errors"] == 1
    records = [{"target": "jgt", "status": "ok", "startup_ms": value, "first_presentation_ms": value + 5,
                "memory": {"attribution": attribution}} for value in (10, 30)]
    records[0]["cold_start"] = {"startup_ms": 8, "first_presentation_ms": 10, "target_binary_evicted": True}
    records[1]["cold_start"] = {"startup_ms": 25, "first_presentation_ms": 28, "target_binary_evicted": False}
    invalid = {"run": 2, "sample": 2, "attempt": 1, "target": "jgt", "startup_ms": 500,
               "status": "invalid-host-locked", "error": "no nested Wayland frame callback for 5 s"}
    summary = summarize([*records, invalid], {"compositor": "nested-niri", "renderer": "niri",
                                              "software": None, "egl_vendor": "system",
                                              "warmup_s": 0, "idle_s": 1})
    stats = summary["targets"]["jgt"]["metrics"]["startup_ms"]
    assert stats == {"median": 20, "min": 10, "max": 30, "n": 2}
    assert summary["invalid_runs"][0]["error"] == invalid["error"]
    with tempfile.TemporaryDirectory() as scratch:
        path = Path(scratch)
        write_summary(path, summary)
        rendered = read(path / "summary.md")
        assert invalid["status"] in rendered and "| stacks | 27 | 7 | 10 | 8 | 2 |" in rendered
        assert COLD_LABEL in rendered and FRESH_XDG_LABEL in rendered
        assert "| first_presentation_ms | 25 | 15 | 35 | 2 |" in rendered
        assert "| cold_start.startup_ms | 8 | 8 | 8 | 1 |" in rendered
        assert "| cold_start.first_presentation_ms | 10 | 10 | 10 | 1 |" in rendered
        assert "| fresh_xdg_start.startup_ms | 25 | 25 | 25 | 1 |" in rendered
        assert "| fresh_xdg_start.first_presentation_ms | 28 | 28 | 28 | 1 |" in rendered
        dev = path / "dev"
        sysfs = path / "sys"
        fake_chars = sysfs / "dev/char"
        fake_chars.mkdir(parents=True)
        drm = sysfs / "class/drm"
        drm.mkdir(parents=True)
        directory = dev / "renderD128"
        directory.mkdir(parents=True)
        alias = directory / "renderD128"
        alias.symlink_to("/dev/zero")
        (dev / "renderD129").symlink_to("/dev/zero")
        non_render = dev / "card0"
        non_render.symlink_to("/dev/null")
        for node, name in ((alias, "renderD129"), (non_render, "card0")):
            identity = sysfs / "devices" / name
            (identity / "device").mkdir(parents=True)
            (drm / name).symlink_to(identity)
            number = os.stat(node).st_rdev
            (fake_chars / f"{os.major(number)}:{os.minor(number)}").symlink_to(identity)
        # No boot-VGA node: refuse rather than take the first (possibly discrete) node.
        assert render_node(dev, sysfs) == (None, None, False)
        for invalid_node in (directory, non_render):
            try:
                render_node(dev, sysfs, explicit=invalid_node)
            except SystemExit as error:
                assert "DRM render character device" in str(error)
            else:
                raise AssertionError(f"invalid render node was accepted: {invalid_node.name}")
        device = drm / "renderD129/device"
        (device / "boot_vga").write_text("1\n")
        (device / "driver").symlink_to("/sys/bus/pci/drivers/test_driver")
        assert render_node(dev, sysfs) == (dev / "renderD129", "test_driver", True)
        assert render_node(dev, sysfs, explicit=alias) == (Path("/dev/zero").resolve(), "test_driver", True)
        (device / "driver").unlink()
        (device / "driver").symlink_to("/sys/bus/pci/drivers/nvidia")
        try:
            render_node(dev, sysfs, explicit=alias)
        except SystemExit as error:
            assert "nvidia" in str(error)
        else:
            raise AssertionError("a proprietary NVIDIA render node was accepted")
    print("PASS statistics, invalid-run summary, and render-node selection")
    test_gate()
    print("PASS ABBA schedule, settled and tick sampling, cold mapping filter, contamination retries, and niri isolation")
    test_startup_presentation()
    print("PASS first-presentation polling, clock checks, proxies, and deadline")
    test_memory_sampling()
    print("PASS 0/30/60 s memory medians and private-file exclusion")
    server = FakeNiri(OUTPUT, WIDTH, HEIGHT, APP_IDS)
    try:
        test_fake_niri(server)
    except OSError as error:
        if error.errno not in (errno.EPERM, errno.EACCES):
            raise
        print("SKIP fake niri socketpair is unavailable in this sandbox")
    else:
        print("PASS fake niri wire protocol")
    finally:
        server.close()
    return 0


def test_fake_niri(server):
    def request(data):
        client, peer = socket.socketpair()
        with client:
            client.settimeout(0.5)
            client.sendall(data)
            server.handle(peer)
            with client.makefile("rb") as stream:
                return json.loads(stream.readline())

    # Literal request bytes emitted by niri msg 26.04.
    assert request(b'"Version"\n') == {"Ok": {"Version": "26.04"}}
    outputs = request(b'"Outputs"\n')["Ok"]["Outputs"]
    assert outputs.keys() == {OUTPUT}
    assert outputs[OUTPUT]["is_custom_mode"] is False
    output = outputs[OUTPUT]["logical"]
    assert (output["width"], output["height"], output["scale"]) == (WIDTH, HEIGHT, 1)
    workspaces = request(b'"Workspaces"\n')["Ok"]["Workspaces"]
    windows = request(b'"Windows"\n')["Ok"]["Windows"]
    assert [workspace["idx"] for workspace in workspaces] == [1, 2]
    assert tuple(window["app_id"] for window in windows) == APP_IDS
    assert windows[0]["layout"].keys() == {
        "pos_in_scrolling_layout", "tile_size", "window_size",
        "tile_pos_in_workspace_view", "window_offset_in_tile",
    }
    assert request(b"{\n") == {"Err": "error parsing request"}
    client, peer = socket.socketpair()
    with client, client.makefile("rb") as stream:
        client.settimeout(0.5)
        client.sendall(json_line("EventStream"))
        server.handle(peer)
        assert json.loads(stream.readline()) == {"Ok": "Handled"}
        burst = [json.loads(stream.readline()) for _ in range(6)]
        assert [next(iter(event)) for event in burst] == [
            "WorkspacesChanged", "WindowsChanged", "KeyboardLayoutsChanged", "OverviewOpenedOrClosed",
            "ConfigLoaded", "CastsChanged"
        ]
        assert [item["output"] for item in burst[0]["WorkspacesChanged"]["workspaces"]] == [OUTPUT, OUTPUT]
        assert tuple(item["app_id"] for item in burst[1]["WindowsChanged"]["windows"]) == APP_IDS
        assert workspaces == burst[0]["WorkspacesChanged"]["workspaces"]
        assert windows == burst[1]["WindowsChanged"]["windows"]
        for action, index in (({"FocusWorkspace": {"reference": {"Id": 2}}}, 2),
                              ({"FocusWindow": {"id": 1}}, 1)):
            assert request(json_line({"Action": action})) == {"Ok": "Handled"}
            assert json.loads(stream.readline()) == {"WorkspaceActivated": {"id": index, "focused": True}}
            assert json.loads(stream.readline()) == {"WindowFocusChanged": {"id": index}}
            workspaces = request(b'"Workspaces"\n')["Ok"]["Workspaces"]
            windows = request(b'"Windows"\n')["Ok"]["Windows"]
            assert [item["id"] for item in workspaces if item["is_focused"]] == [index]
            assert [item["id"] for item in windows if item["is_focused"]] == [index]
        for index in (2, 1) * 10:
            assert server.switch(index)
            assert json.loads(stream.readline()) == {"WorkspaceActivated": {"id": index, "focused": True}}
            assert json.loads(stream.readline()) == {"WindowFocusChanged": {"id": index}}


def interrupt(_signum, _frame):
    raise KeyboardInterrupt


def compositor_settings(args, env):
    commands = []
    if args.compositor != "nested-niri":
        commands.extend(("sway", "swaymsg"))
    if args.compositor in ("nested-niri", "headless-niri"):
        commands.extend(("foot", "niri"))
    for command in commands:
        if not shutil.which(command):
            raise ValueError(f"required program unavailable: {command}")
    versions = {command: subprocess.check_output([command, "--version"], env=env, text=True, timeout=5).strip()
                for command in commands if command != "swaymsg"}
    if "sway" in versions and not re.match(r"sway version 1\.12\b", versions["sway"]):
        raise ValueError("the headless harness requires sway 1.12")
    if args.compositor == "headless-niri" and not re.match(r"niri 26\.04\b", versions["niri"]):
        raise ValueError("the headless-niri harness requires niri 26.04")

    node = None
    settings = {"compositor": args.compositor, "compositor_egl_vendor": "system", "versions": versions,
                "compositor_config": NIRI_CONFIG if args.compositor == "nested-niri" else SWAY_CONFIG}
    if args.compositor == "nested-niri":
        settings.update(renderer="niri", software=None)
    elif args.compositor == "headless-sway":
        settings.update(renderer="pixman", software=True, software_reason="headless-sway requested")
    else:
        if args.compositor == "headless-niri":
            if args.allow_software or args.render_node is not None:
                raise ValueError("headless-niri requires the boot-VGA node")
            settings["nested_compositor_config"] = NIRI_CONFIG
        node, driver, boot = render_node(explicit=args.render_node)
        if node is None and not args.allow_software:
            raise ValueError(f"no boot-VGA DRM render node found for {args.compositor}")
        settings.update(renderer="gles2" if node else "pixman", software=node is None,
                        drm_driver=driver, boot_vga_matched=boot,
                        render_node_source=None if node is None else
                        "explicit" if args.render_node is not None else "boot_vga")
        if node is None:
            settings["software_reason"] = "no boot-VGA DRM render node"
        elif args.compositor_egl_vendor is not None or Path(MESA_VENDOR).is_file():
            settings["compositor_egl_vendor"] = args.compositor_egl_vendor or "mesa"
    if args.compositor in ("headless-niri", "nested-niri"):
        settings["niri_egl_vendor"] = settings["compositor_egl_vendor"]
    return settings, node


def utc_timestamp():
    return datetime.now(timezone.utc).isoformat(timespec="microseconds")


def apply_contamination(record, changes):
    record["dgpu_runtime_active_by_device_ms"] = changes
    record["dgpu_contaminated"] = any(changes.values()) if changes else None
    if record["dgpu_contaminated"] and record["status"] != "interrupted":
        if record["status"] != "ok":
            record["measurement_failure"] = {"status": record["status"], "error": record["error"]}
        record.update(status="contaminated", error="device-wide dGPU runtime-active counter changed")


def run_attempt(args, settings, session, record, verify):
    provenance_failed = False
    record["started_at"] = utc_timestamp()
    try:
        verify(args, settings)
        start_gpu = dgpu_active()
        try:
            run_once(args, record, session)
        except KeyboardInterrupt:
            record.update(status="interrupted", error="interrupted")
        except HostLocked as error:
            record.update(status="invalid-host-locked", error=redact_home(str(error)))
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
            record.update(status="invalid", error=redact_home(str(error)))
        finally:
            apply_contamination(record, dgpu_changes(start_gpu, dgpu_active()))
        verify(args, settings)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        provenance_failed = True
        record.update(status="invalid-provenance", error=redact_home(str(error)))
    record["finished_at"] = utc_timestamp()
    record["settings"] = settings.copy()
    return provenance_failed


def run_plan(args, variants, plan, verify, session, records):
    policy = {key: session.settings[key] for key in
              ("compositor", "renderer", "compositor_egl_vendor", "niri_egl_vendor", "drm_driver",
               "render_node_source", "boot_vga_matched", "software") if key in session.settings}
    for key, sample in plan:
        variant, settings, records_for_variant = variants[key]
        settings.update(policy)
        if "software_reason" in session.settings:
            settings["software_reason"] = session.settings["software_reason"]
        # Contaminated samples have at most two retries even with a larger invalid-run limit.
        contaminated_sample = False
        for attempt in range(1, args.repeat_invalid + 2):
            index = len(records_for_variant) + 1
            record = {"target": variant.target, "egl_vendor": variant.egl_vendor,
                      "target_policy": variant.egl_vendor, "compositor_policy": policy,
                      "session_id": session.directory.name, "pair": settings.get("pair"),
                      "measurement_scope": "fixture only" if variant.egl_vendor == "mesa" else "no target injection",
                      "global_run": len(records) + 1, "run": index, "sample": sample,
                      "attempt": attempt, "status": "ok", "exit_code": None, "frame_stats": None,
                      "ready": False, "idle_survived": False, "terminated": False}
            provenance_failed = run_attempt(variant, settings, session, record, verify)
            records.append(record)
            records_for_variant.append(record)
            write_json(variant.out / f"run-{index:03d}.json", record)
            contaminated_sample |= record.get("dgpu_contaminated") is True
            if record["status"] == "interrupted":
                raise KeyboardInterrupt
            if provenance_failed:
                return False
            if record["status"] == "ok" or (contaminated_sample and attempt >= 3):
                break
            if record["status"] == "invalid-host-locked" and attempt <= args.repeat_invalid:
                deadline = time.monotonic() + 30
                while time.monotonic() < deadline and swaylock_running():
                    time.sleep(0.5)
        if any(process.poll() is not None for process in session.required):
            raise RuntimeError("the private compositor session exited during the matrix")
    return True


def measure(args, variants, plan, node, verify):
    records = []
    failed, interrupted = False, False
    session_error = None
    signal.signal(signal.SIGTERM, interrupt)
    with tempfile.TemporaryDirectory(prefix="jgt-bench-", dir="/tmp") as scratch:
        _, settings, _ = next(iter(variants.values()))
        session = Session(Path(scratch), args, settings.copy(), node, args.allow_software)
        try:
            session.start_compositor()
            session.start_fixture()
            failed = not run_plan(args, variants, plan, verify, session, records)
        except KeyboardInterrupt:
            interrupted = True
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
            failed = True
            session_error = redact_home(str(error))
            print(f"Private benchmark session: {session_error}", file=sys.stderr)
        finally:
            session.cleanup()
    summaries = []
    for variant, settings, attempts in variants.values():
        summary = summarize(attempts, settings)
        summary["session_error"] = session_error
        write_summary(variant.out, summary)
        summaries.append(summary)
        results = summary["targets"].get(variant.target)
        if results is None or results["completed"] < args.runs:
            failed = True
        elif (gate := results["settled_window_gate"]) and (gate["fail"] or gate["unverified"]):
            failed = True
    if args.matrix:
        order = run_order(records)
        build = summaries[0]["settings"]["jgt_build"]
        binaries = {variant.target: settings["target_binary"] for variant, settings, _ in variants.values()}
        write_json(args.out / "summary.json", {"order": args.order, "run_order": order,
                                              "pairs": list(dict.fromkeys(settings["pair"] for _, settings, _
                                                                         in variants.values())),
                                              "session_error": session_error,
                                              "warmup_s": args.warmup, "idle_s": args.idle,
                                              "variants": {variant.out.name: summary["targets"].get(variant.target)
                                                           for (variant, _, _), summary in
                                                           zip(variants.values(), summaries)},
                                              "jgt_build": build, "target_binaries": binaries})
        lines = ["# Release benchmark matrix", "", f"Requested order: {args.order}.", "",
                 f"Git HEAD `{build['git_head']}`. Dirty `{build['git_dirty']}`. "
                 f"Allow dirty `{build['allow_dirty']}`. JGT SHA-256 `{binaries['jgt']['sha256']}`. "
                 f"Quickshell SHA-256 `{binaries['qml']['sha256']}`.", "",
                 *order_table(order)]
        for variant, _, _ in variants.values():
            lines.extend([f"- [{variant.target} / {variant.egl_vendor}]"
                          f"({variant.out.name}/summary.md)"])
        for summary in summaries:
            lines.extend(["", *summary_lines(summary, include_order=False)])
        (args.out / "summary.md").write_text("\n".join([*lines, ""]))
    return 130 if interrupted else int(failed)


def main():
    args = parse_args()
    if args.self_test:
        return self_test()
    args.jgt_binary = args.jgt_binary.resolve()
    args.out = args.out.resolve()
    env = os.environ.copy()
    env.pop("__EGL_VENDOR_LIBRARY_FILENAMES", None)
    env.pop("__EGL_VENDOR_LIBRARY_DIRS", None)
    status_args = ("status", "--porcelain", "--untracked-files=normal", "--ignore-submodules=none")
    try:
        jgt_build = verify_build(args.jgt_binary, ROOT, env, args.allow_dirty)
        tree = git(ROOT, *status_args) if args.matrix else None
        if args.out.is_relative_to(ROOT):
            try:
                git(ROOT, "check-ignore", "--", str(args.out))
            except subprocess.CalledProcessError:
                raise ValueError("--out inside the checkout must be Git-ignored") from None
        pairs = (args.egl_pair,) if args.egl_pair else ("system", "mesa")
        policies = {(target, PAIRS[pair][target]): pair for pair in pairs for target in ("jgt", "qml")} \
            if args.matrix else {(args.target, args.egl_vendor): None}
        jgt_info = {key: jgt_build[key] for key in ("path", "sha256", "version_output")}
        binaries = {"jgt": (args.jgt_binary, jgt_info)}
        common, node = compositor_settings(args, env)
        if args.matrix or args.target == "qml":
            executable = shutil.which("quickshell")
            if executable is None:
                raise ValueError("required program unavailable: quickshell")
            qml = Path(executable).resolve()
            qml_info = executable_info(qml, ROOT, env)
            if not re.match(r"quickshell 0\.2\.1\b", qml_info["version_output"]):
                raise ValueError("the QML subset requires Quickshell 0.2.1")
            binaries["qml"] = (qml, qml_info)
        variants = {}
        for (target, vendor), pair in policies.items():
            path, info = binaries[target]
            out = args.out / f"{target}-{vendor}" if args.matrix else args.out
            variant = argparse.Namespace(**vars(args))
            variant.target, variant.target_binary, variant.egl_vendor, variant.out = target, path, vendor, out
            settings = dict(common, egl_vendor=vendor, warmup_s=args.warmup, idle_s=args.idle,
                            requested_runs=args.runs, repeat_invalid=args.repeat_invalid,
                            versions=dict(common["versions"]), jgt_build=jgt_build, target_binary=info,
                            kernel=platform.release(), machine=platform.machine(), clock_ticks_per_second=TICKS)
            if target == "qml":
                settings["versions"]["quickshell"] = info["version_output"]
            if args.matrix:
                settings.update(matrix_order=args.order, pair=pair)
            variants[target, vendor] = variant, settings, []

        for out in {args.out, *(variant.out for variant, _, _ in variants.values())}:
            if any((out / name).exists() for name in ("summary.json", "summary.md")) or any(out.glob("run-*.json")):
                raise ValueError("choose a fresh --out directory to preserve previous results")
        for variant, _, _ in variants.values():
            variant.out.mkdir(parents=True, exist_ok=True)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        raise SystemExit(redact_home(str(error))) from None

    def verify(variant, settings):
        if not args.matrix:
            check_unchanged(variant, settings, ROOT)
            return
        if git(ROOT, *status_args) != tree:
            raise ValueError("benchmark checkout changed during the matrix")
        # A QML provenance check verifies both binaries, even for a native slot.
        qml_variant, qml_settings, _ = variants["qml", PAIRS[settings["pair"]]["qml"]]
        check_unchanged(qml_variant, qml_settings, ROOT)

    samples = (list(variant_samples(args.runs, args.order == "interleaved")) if args.matrix
               else [(args.target, sample) for sample in range(1, args.runs + 1)])
    plan = [((target, PAIRS[pair][target]), sample) for pair in pairs for target, sample in samples] \
        if args.matrix else [((args.target, args.egl_vendor), sample) for _, sample in samples]
    return measure(args, variants, plan, node, verify)


if __name__ == "__main__":
    raise SystemExit(main())
