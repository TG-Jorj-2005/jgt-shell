#!/usr/bin/env python3
"""Measure the prototype and its Quickshell counterpart in a private compositor."""

import argparse
from concurrent.futures import ThreadPoolExecutor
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
                         qml_gl_fields, redact_home, validate_process_binary)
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
layout {}
"""
OUTPUT, WIDTH, HEIGHT = "HEADLESS-1", 1920, 1080
SWAY_CONFIG = f"output {OUTPUT} resolution {WIDTH}x{HEIGHT} scale 1\n"
APP_IDS = ("bench-a", "bench-b")
SWITCH_INTERVAL = 0.25
FRAME_QUERY_TIMEOUT = 0.05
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


def counters(pid, *, idle=False, memory=False):
    sample = {"timestamp_s": time.monotonic(), "cpu": {}, "switches": {}, "gpu": {}, "processes": {}}
    for current, path, stat, tasks in process_tree(pid):
        identity = (current, int(stat[19]))
        sample["cpu"][identity] = int(stat[11]) + int(stat[12])
        if not idle:
            continue
        status = fields(read(path / "status"))
        data = {"rss_kib": number(status.get("VmRSS", ""))}
        if memory:
            status.update(fields(read(path / "smaps_rollup")))
            data.update({metric: number(status.get(field, "")) for metric, field in METRICS.items()})
            data["uss_kib"] = total([number(status.get(field, ""))
                                     for field in ("Private_Clean", "Private_Dirty")])
            fds = entries(path / "fd")
            data["fds"] = len(fds) if fds else None
        sample["processes"][current] = data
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
        if read(device / "vendor").strip().lower() == "0x10de":
            value = number(read(device / "power/runtime_active_time"))
            if value is not None:
                active[device.name] = value
    return active


def memory_tree(processes):
    keys = sorted({key for data in processes.values() for key in data})
    return {key: total([data.get(key) for data in processes.values()]) for key in keys}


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
    def __init__(self, directory, args, settings, node, allow_fallback):
        self.directory = directory
        self.args = args
        self.settings = settings
        self.node = node
        self.allow_fallback = allow_fallback
        self.processes = []
        self.required = []
        self.target = None
        self.fake_niri = None
        self.last_lock_check = -math.inf
        self.heartbeat_started = None
        self.last_frame = {}
        self.qml_graphics = {}
        self.env = os.environ.copy()
        for key in (
            "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "WAYLAND_DEBUG", "DISPLAY", "SWAYSOCK",
            "I3SOCK", "NIRI_SOCKET", "NOTIFY_SOCKET", "DBUS_SESSION_BUS_ADDRESS",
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
        for key in ("config", "state", "cache", "data"):
            path = directory / key
            path.mkdir(mode=0o700)
            self.env[f"XDG_{key.upper()}_HOME"] = str(path)
        self.env["XDG_CONFIG_DIRS"] = self.env["XDG_CONFIG_HOME"]
        self.env["XDG_DATA_DIRS"] = "/usr/local/share:/usr/share"
        self.env["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path={directory / 'no-session-bus'}"
        self.env["PIPEWIRE_RUNTIME_DIR"] = str(directory)
        self.env["PULSE_SERVER"] = f"unix:{directory / 'no-pulse-server'}"

    def spawn(self, command, name, env=None, *, stdout=None, stderr=None):
        with (self.directory / f"{name}.log").open("wb") as log:
            process = subprocess.Popen(command, env=self.env if env is None else env,
                                       stdin=subprocess.DEVNULL, stdout=stdout or log,
                                       stderr=stderr or log, start_new_session=True)
            self.processes.append(process)
        return process

    def ipc(self, command):
        result = subprocess.run(command, env=self.env, stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=5)
        if result.returncode:
            raise RuntimeError(f"{command[0]} IPC command failed ({result.returncode})")
        return result.stdout

    def start_compositor(self):
        if self.args.compositor != "nested-niri":
            try:
                self.start_sway(self.settings["renderer"])
            except (OSError, RuntimeError, subprocess.SubprocessError):
                if self.settings["software"] or not self.allow_fallback:
                    raise
                self.settings.update(renderer="pixman", software=True,
                                     software_reason="gles2 compositor startup failed")
                self.start_sway("pixman")
            self.fake_niri = FakeNiri(OUTPUT, WIDTH, HEIGHT, APP_IDS)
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
        config = self.directory / "niri.kdl"
        config.write_text(NIRI_CONFIG)
        env = dict(self.env, WAYLAND_DISPLAY=str(host))
        compositor = self.spawn(["niri", "-c", str(config)], "compositor", env)
        self.required.append(compositor)
        wayland = self.wait_for(lambda: nested_socket(self.directory, "wayland-*"),
                                "private Wayland socket")
        ipc = self.wait_for(lambda: nested_socket(self.directory, "niri.*.sock"),
                            "private niri IPC socket")
        self.env.update(WAYLAND_DISPLAY=str(wayland), NIRI_SOCKET=str(ipc))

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
            mesa = Path(MESA_VENDOR)
            if mesa.is_file():
                env["__EGL_VENDOR_LIBRARY_FILENAMES"] = str(mesa)
                env.pop("__EGL_VENDOR_LIBRARY_DIRS", None)
                self.compositor_egl_vendor = "mesa"
            else:
                self.compositor_egl_vendor = "system"
        config = runtime / "sway.conf"
        config.write_text(SWAY_CONFIG)
        compositor = self.spawn(["sway", "-c", str(config)], renderer, env)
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
        self.heartbeat_started = time.monotonic()
        env = dict(self.env, WAYLAND_DEBUG="client")
        for index, app in enumerate(APP_IDS, 1):
            command = ["foot", "-c", "/dev/null", "--app-id", app, "--hold", "--",
                       sys.executable, "-c", FOOT_HEARTBEAT]
            foot = self.spawn(command, f"foot-{index}", env, stderr=subprocess.PIPE)
            self.required.append(foot)
            threading.Thread(target=self.watch_frames, args=(foot,), daemon=True).start()

        def windows():
            by_app = {item["app_id"]: item for item in json.loads(self.ipc(["niri", "msg", "--json", "windows"]))
                      if item["app_id"] in APP_IDS}
            return by_app if len(by_app) == len(APP_IDS) else None

        initial = self.wait_for(windows, "both foot windows")
        self.ipc(["niri", "msg", "action", "move-window-to-workspace", "--window-id",
                  str(initial[APP_IDS[1]]["id"]), "--focus", "false", "2"])

        def separate_workspaces():
            fixture = windows()
            if fixture and len({window["workspace_id"] for window in fixture.values()} - {None}) == 2:
                return True

        self.wait_for(separate_workspaces, "foot windows on separate workspaces")
        self.ipc(["niri", "msg", "action", "focus-workspace", "1"])
        self.wait_for(lambda: True if self.last_frame else None, "nested frame heartbeat")

    def start_target(self, notify):
        env = self.env.copy()
        env["NOTIFY_SOCKET"] = str(self.directory / "notify")
        if self.args.egl_vendor == "mesa":
            # What-if measurement of the ADR-0016 eglVendor=mesa configuration, applied identically
            # to both targets through glvnd's documented variable. jgt-shell does not yet pin the
            # vendor itself (it logs JGT-GPU-006); results are labelled with the variant.
            env["__EGL_VENDOR_LIBRARY_FILENAMES"] = MESA_VENDOR
            env.pop("__EGL_VENDOR_LIBRARY_DIRS", None)
        if self.args.target == "jgt":
            command = [str(self.args.target_binary), "--stats-on-exit"]
            started = time.monotonic()
            self.target = target = self.spawn(command, "target", env)
            deadline = started + 15
            while time.monotonic() < deadline and target.poll() is None:
                self.check_host()
                if select.select([notify], [], [], 0.05)[0] and b"READY=1" in notify.recv(4096).splitlines():
                    return target, (time.monotonic() - started) * 1000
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
                            ready_at.append(time.monotonic())
                            ready.set()

            started = time.monotonic()
            command = [str(self.args.target_binary), "--no-color", "--log-rules",
                       "qml.debug=true;qt.rhi.general=true;qt.scenegraph.general=true",
                       "--path", str(ROOT / "benchmarks/qml-subset/shell.qml")]
            self.target = target = self.spawn(command, "target", env, stdout=subprocess.PIPE,
                                              stderr=subprocess.STDOUT)
            threading.Thread(target=read_stdout, daemon=True).start()
            deadline = started + 15
            while time.monotonic() < deadline and target.poll() is None:
                self.check_host()
                if ready.wait(0.05):
                    return target, (ready_at[0] - started) * 1000
        raise RuntimeError(f"target did not signal readiness (exit status {target.poll()})")

    def cleanup(self):
        if self.fake_niri is not None:
            self.fake_niri.close()
        self.stop_processes(self.processes)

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


def measure_idle(pid, duration, session):
    start_gpu = dgpu_active()
    first = counters(pid, idle=True)
    samples = [first]
    start = first["timestamp_s"]
    for offset in range(5, math.ceil(duration), 5):
        session.sleep_until(start + offset)
        samples.append(counters(pid, idle=True))
    session.sleep_until(start + duration)
    samples.append(counters(pid, idle=True))
    elapsed = samples[-1]["timestamp_s"] - start
    rss = [{"elapsed_s": sample["timestamp_s"] - start,
            "rss_kib": memory_tree(sample["processes"])["rss_kib"],
            "pids": sorted(sample["processes"])} for sample in samples]
    cpu, switches = (window_delta(samples, name) for name in ("cpu", "switches"))
    return {
        "elapsed_s": elapsed,
        "cpu_pct": 100 * cpu / TICKS / elapsed if cpu is not None else None,
        "context_switches_per_s": switches / elapsed if switches is not None else None,
        "rss_growth_kib_per_min": rss_slope(rss),
        "gpu_render_busy_ns": window_delta(samples, "gpu"),
        "dgpu_runtime_active_ms": delta(start_gpu, dgpu_active()),
        "rss_samples": rss,
    }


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


def status_snapshot(directory):
    started = time.monotonic()
    deadline = started + FRAME_QUERY_TIMEOUT
    status, error = None, None
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as conn:
            conn.settimeout(FRAME_QUERY_TIMEOUT)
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
    initial_frame = frame_snapshot(session.directory) if native else None
    before_frame = initial_frame[0] if native else None
    switches = []
    pending = []
    with ThreadPoolExecutor(max_workers=20) as replies:
        before = counters(pid)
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
                frame, sampled_at, latency, error = frame_snapshot(session.directory)
                item.update(frames_rendered=frame - before_frame if frame is not None
                            and before_frame is not None and frame >= before_frame else None,
                            frame_sample_offset_ms=(sampled_at - start) * 1000,
                            frame_ipc_ms=latency, frame_ipc_error=error)
                before_frame = frame
            session.sleep_until(deadline)
            after = counters(pid)
            ticks = delta(before["cpu"], after["cpu"])
            item.update(cpu_ms=1000 * ticks / TICKS if ticks is not None else None,
                        cpu_window_end_ms=(after["timestamp_s"] - start) * 1000)
            switches.append(item)
            before = after
    for item, reply in pending:
        item.update(reply.result())
    return interaction_metrics(switches, initial_frame)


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
        status, _, _, error = status_snapshot(session.directory)
        if status is None:
            raise RuntimeError(f"post-warmup status query failed ({error})")
        stack = native_graphics(status.get("graphics_stack"))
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
    with (proc / "smaps").open(errors="replace") as stream:
        record["memory"]["attribution"] = parse_smaps(stream, str(session.args.target_binary))


def run_once(args, record, settings, node, allow_fallback):
    with tempfile.TemporaryDirectory(prefix="jgt-bench-", dir="/tmp") as scratch:
        directory = Path(scratch)
        session = Session(directory, args, settings, node, allow_fallback)
        try:
            session.start_compositor()
            session.start_fixture()
            with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as notify:
                notify.bind(str(directory / "notify"))
                target, record["startup_ms"] = session.start_target(notify)
            record["ready"] = True
            if session.fake_niri is not None:
                wait_for(lambda: True if session.fake_niri.stream is not None else None,
                         "the target's fake niri EventStream", [target, *session.required])
            session.sleep_until(time.monotonic() + args.warmup)
            memory = counters(target.pid, idle=True, memory=True)["processes"]
            record["memory"] = {"main": memory[target.pid], "tree": memory_tree(memory),
                                "processes": memory}
            collect_attribution(session, target, record)
            record["idle"] = measure_idle(target.pid, args.idle, session)
            record["idle_survived"] = target.poll() is None
            record["interaction_scope"] = "fake-niri" if session.fake_niri is not None else "niri"
            record["interaction"] = measure_switches(target.pid, session)
            session.check_host(force=True)
            target.send_signal(signal.SIGTERM)
            if target.returncode is not None:
                raise RuntimeError("target exited before SIGTERM")
            record["exit_code"] = wait_for(target.poll, "target exit after SIGTERM", session.required,
                                          monitor=session.check_host)
            if record["exit_code"] not in ((0,) if args.target == "jgt" else (0, -signal.SIGTERM)):
                raise RuntimeError(f"unexpected target exit status {record['exit_code']} after SIGTERM")
            record["terminated"] = True
            if args.target == "jgt":
                stats = read_stats(directory / "target.log")
                stats["graphics_stack"] = native_graphics(stats.get("graphics_stack"))
                record["frame_stats"] = stats
            if any(process.poll() is not None for process in session.required):
                raise RuntimeError("the compositor or a fixture window exited during the run")
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError):
            session.check_host(force=True)
            raise
        finally:
            session.cleanup()
            if session.target is not None:
                record["exit_code"] = session.target.returncode


def scalar_metrics(run):
    result = {key: run[key] for key in ("startup_ms", "exit_code") if key in run}
    for scope in ("main", "tree"):
        result.update({f"{scope}.{name}": value
                       for name, value in run.get("memory", {}).get(scope, {}).items()})
    result.update({f"idle.{name}": value for name, value in run.get("idle", {}).items()
                   if name != "rss_samples"})
    result.update({f"interaction.{name}": value for name, value in run.get("interaction", {}).items()
                   if isinstance(value, (int, float)) or value is None})
    for name, value in (run.get("frame_stats") or {}).items():
        if name in ("graphics_stack", "memory_attribution"):
            continue
        if isinstance(value, dict):
            result.update({f"frames.{name}.{stat}": metric for stat, metric in value.items()})
        elif value is None and name == "presented_interval_us":
            result.update({f"frames.{name}.{stat}": None for stat in ("p50", "p95", "p99", "samples")})
        else:
            result[f"frames.{name}"] = value
    return result


def summarize(records, settings):
    grouped = {target: [run for run in records if run["target"] == target]
               for target in sorted({run["target"] for run in records})}
    result = {"settings": settings, "targets": {},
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
            for label, metric, limit in (
                ("Lite RSS (KiB)", "tree.rss_kib", 45 * 1024),
                ("Balanced RSS (KiB)", "tree.rss_kib", 60 * 1024),
                ("Idle CPU (%)", "idle.cpu_pct", 0.1),
            ):
                values = [sample[metric] for sample in samples if sample.get(metric) is not None]
                budgets[label] = {"limit": limit, "over": sum(value > limit for value in values),
                                  "n": len(values)}
        attribution = [run["memory"]["attribution"]["categories"] for run in successful
                       if "attribution" in run.get("memory", {})]
        result["targets"][target] = {"completed": len(samples), "attempted": len(runs),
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


def write_summary(out, summary):
    write_json(out / "summary.json", summary)
    settings = summary["settings"]
    renderer = settings["renderer"] + (" (software)" if settings["software"] else "")
    lines = ["# JGT subset benchmark", "",
             f"{settings['compositor']}, renderer {renderer}, requested EGL policy {settings['egl_vendor']}, "
             f"{settings['warmup_s']} s warmup, {settings['idle_s']} s idle.", "",
             "Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. "
             "Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.", ""]
    if settings.get("software_reason"):
        lines.extend([f"Software rendering selection — {settings['software_reason']}.", ""])
    for target, data in summary["targets"].items():
        lines.extend([f"## {target} / {settings['egl_vendor']}", "",
                      f"{data['completed']} of {data['attempted']} runs completed.", "",
                      "| Metric | Median | Min | Max | Samples |", "|---|---:|---:|---:|---:|"])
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
    (out / "summary.md").write_text("\n".join(lines))


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=("jgt", "qml"))
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--warmup", type=float, default=10, metavar="S")
    parser.add_argument("--idle", type=float, default=60, metavar="S")
    parser.add_argument("--compositor", choices=("headless-gpu", "nested-niri", "headless-sway"),
                        default="headless-gpu", help="compositor mode (default: headless-gpu)")
    parser.add_argument("--allow-software", action="store_true",
                        help="allow pixman with llvmpipe for headless runs")
    parser.add_argument("--repeat-invalid", type=int, default=2, metavar="N",
                        help="retry each invalid run up to N times (default: 2)")
    parser.add_argument("--egl-vendor", choices=("system", "mesa"), default="system")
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
    if args.target is None or args.out is None:
        parser.error("--target and --out are required for benchmark runs")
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
    if args.egl_vendor == "mesa" and not Path(MESA_VENDOR).is_file():
        parser.error(f"--egl-vendor mesa requires {MESA_VENDOR}")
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
    records = [{"target": "jgt", "status": "ok", "startup_ms": value,
                "memory": {"attribution": attribution}} for value in (10, 30)]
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

    assert request(json_line("Version")) == {"Ok": {"Version": "26.04"}}
    output = request(json_line("Outputs"))["Ok"]["Outputs"][OUTPUT]["logical"]
    assert (output["width"], output["height"], output["scale"]) == (WIDTH, HEIGHT, 1)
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
        for action, index in (({"FocusWorkspace": {"reference": {"Id": 2}}}, 2),
                              ({"FocusWindow": {"id": 1}}, 1)):
            assert request(json_line({"Action": action})) == {"Ok": "Handled"}
            assert json.loads(stream.readline()) == {"WorkspaceActivated": {"id": index, "focused": True}}
            assert json.loads(stream.readline()) == {"WindowFocusChanged": {"id": index}}
        for index in (2, 1) * 10:
            assert server.switch(index)
            assert json.loads(stream.readline()) == {"WorkspaceActivated": {"id": index, "focused": True}}
            assert json.loads(stream.readline()) == {"WindowFocusChanged": {"id": index}}


def interrupt(_signum, _frame):
    raise KeyboardInterrupt


def main():
    args = parse_args()
    if args.self_test:
        return self_test()
    args.jgt_binary = args.jgt_binary.resolve()
    args.out = args.out.resolve()
    commands = ["foot", "niri"] if args.compositor == "nested-niri" else ["sway", "swaymsg"]
    env = os.environ.copy()
    env.pop("__EGL_VENDOR_LIBRARY_FILENAMES", None)
    env.pop("__EGL_VENDOR_LIBRARY_DIRS", None)
    try:
        jgt_build = verify_build(args.jgt_binary, ROOT, env, args.allow_dirty)
        if args.out.is_relative_to(ROOT):
            try:
                git(ROOT, "check-ignore", "--", str(args.out))
            except subprocess.CalledProcessError:
                raise ValueError("--out inside the checkout must be Git-ignored") from None
        args.target_binary = args.jgt_binary
        target_binary = {key: jgt_build[key] for key in ("path", "sha256", "version_output")}
        if args.target == "qml":
            executable = shutil.which("quickshell")
            if executable is None:
                raise ValueError("required program unavailable: quickshell")
            args.target_binary = Path(executable).resolve()
            target_binary = executable_info(args.target_binary, ROOT, env)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        raise SystemExit(redact_home(str(error))) from None

    for command in commands:
        if not shutil.which(command):
            raise SystemExit(f"required program unavailable: {command}")
    versions = {command: subprocess.check_output([command, "--version"], env=env, text=True, timeout=5).strip()
                for command in commands if command != "swaymsg"}
    if args.target == "qml":
        versions["quickshell"] = target_binary["version_output"]
        if not re.match(r"quickshell 0\.2\.1\b", versions["quickshell"]):
            raise SystemExit("the QML subset requires Quickshell 0.2.1")
    if "sway" in versions and not re.match(r"sway version 1\.12\b", versions["sway"]):
        raise SystemExit("the headless harness requires sway 1.12")

    node = None
    settings = {"compositor": args.compositor, "egl_vendor": args.egl_vendor,
                "compositor_egl_vendor": "mesa" if args.compositor == "headless-gpu" and Path(MESA_VENDOR).is_file() else "system",
                "warmup_s": args.warmup, "idle_s": args.idle, "requested_runs": args.runs,
                "repeat_invalid": args.repeat_invalid, "versions": versions,
                "jgt_build": jgt_build, "target_binary": target_binary,
                "kernel": platform.release(), "machine": platform.machine(),
                "clock_ticks_per_second": TICKS,
                "compositor_config": NIRI_CONFIG if args.compositor == "nested-niri" else SWAY_CONFIG}
    if args.compositor == "nested-niri":
        settings.update(renderer="niri", software=None)
    elif args.compositor == "headless-sway":
        settings.update(renderer="pixman", software=True, software_reason="headless-sway requested")
    else:
        node, driver, boot = render_node(explicit=args.render_node)
        if node is None and not args.allow_software:
            raise SystemExit("no boot-VGA DRM render node found for headless-gpu; pass --render-node "
                             "/dev/dri/renderDN to choose one explicitly, or --allow-software for pixman")
        settings.update(renderer="gles2" if node else "pixman", software=node is None,
                        drm_driver=driver, boot_vga_matched=boot,
                        render_node_source=None if node is None else
                        "explicit" if args.render_node is not None else "boot_vga")
        if node is None:
            settings["software_reason"] = "no boot-VGA DRM render node"

    args.out.mkdir(parents=True, exist_ok=True)
    if any((args.out / name).exists() for name in ("summary.json", "summary.md")) or any(args.out.glob("run-*.json")):
        raise SystemExit("choose a fresh --out directory to preserve previous results")
    records = []
    completed = 0
    interrupted = False
    provenance_failed = False
    signal.signal(signal.SIGTERM, interrupt)
    try:
        for sample in range(1, args.runs + 1):
            for attempt in range(1, args.repeat_invalid + 2):
                index = len(records) + 1
                record = {"target": args.target, "run": index, "sample": sample,
                          "attempt": attempt, "status": "ok", "exit_code": None, "frame_stats": None,
                          "ready": False, "idle_survived": False, "terminated": False}
                try:
                    check_unchanged(args, settings, ROOT)
                    try:
                        run_once(args, record, settings, node, args.allow_software and completed == 0)
                    except KeyboardInterrupt:
                        record.update(status="interrupted", error="interrupted")
                    except HostLocked as error:
                        record.update(status="invalid-host-locked", error=redact_home(str(error)))
                    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
                        record.update(status="invalid", error=redact_home(str(error)))
                    check_unchanged(args, settings, ROOT)
                except (OSError, ValueError, subprocess.SubprocessError) as error:
                    provenance_failed = True
                    record.update(status="invalid-provenance", error=redact_home(str(error)))
                record["settings"] = settings.copy()
                records.append(record)
                write_json(args.out / f"run-{index:03d}.json", record)
                if provenance_failed:
                    break
                if record["status"] == "ok":
                    completed += 1
                    break
                if record["status"] == "interrupted":
                    raise KeyboardInterrupt
                if record["status"] == "invalid-host-locked" and attempt <= args.repeat_invalid:
                    deadline = time.monotonic() + 30
                    while time.monotonic() < deadline and swaylock_running():
                        time.sleep(0.5)
            if provenance_failed:
                break
    except KeyboardInterrupt:
        interrupted = True
    write_summary(args.out, summarize(records, settings))
    if interrupted:
        return 130
    return int(provenance_failed or completed < args.runs)


if __name__ == "__main__":
    raise SystemExit(main())
