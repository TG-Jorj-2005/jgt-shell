#!/usr/bin/env python3
"""Measure the prototype and its Quickshell counterpart in a private compositor."""

import argparse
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
import statistics
import subprocess
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parent.parent
PROC = Path("/proc")
PCI = Path("/sys/bus/pci/devices")
TICKS = os.sysconf("SC_CLK_TCK")
MESA = Path("/usr/share/glvnd/egl_vendor.d/50_mesa.json")
NIRI_CONFIG = """input {}
hotkey-overlay { skip-at-startup; }
xwayland-satellite { off; }
prefer-no-csd
layout {}
"""
SWAY_CONFIG = "output HEADLESS-1 resolution 1280x720\n"
APP_IDS = ("jgt-bench-1", "jgt-bench-2")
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


def wait_for(check, description, processes=(), timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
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


class Session:
    def __init__(self, directory, args):
        self.directory = directory
        self.args = args
        self.processes = []
        self.required = []
        self.target = None
        self.env = os.environ.copy()
        for key in (
            "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "WAYLAND_DEBUG", "DISPLAY", "SWAYSOCK",
            "I3SOCK", "NIRI_SOCKET", "NOTIFY_SOCKET", "DBUS_SESSION_BUS_ADDRESS",
            "PIPEWIRE_REMOTE", "PIPEWIRE_RUNTIME_DIR", "PULSE_SERVER", "QT_QPA_PLATFORM",
            "QS_CONFIG_NAME", "QS_CONFIG_PATH", "QS_MANIFEST", "QT_FORCE_STDERR_LOGGING",
            "WLR_BACKENDS", "WLR_RENDERER", "WLR_LIBINPUT_NO_DEVICES", "LIBGL_ALWAYS_SOFTWARE",
            "GALLIUM_DRIVER", "QSG_RHI_BACKEND", "QT_QUICK_BACKEND",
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

    def spawn(self, command, name, env=None, stdout=None):
        with (self.directory / f"{name}.log").open("wb") as log:
            process = subprocess.Popen(command, env=self.env if env is None else env,
                                       stdin=subprocess.DEVNULL, stdout=stdout or log,
                                       stderr=log, start_new_session=True)
            self.processes.append(process)
        return process

    def ipc(self, command):
        result = subprocess.run(command, env=self.env, stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=5)
        if result.returncode:
            raise RuntimeError(f"{command[0]} IPC command failed ({result.returncode})")
        return result.stdout

    def start_compositor(self):
        env = self.env.copy()
        if self.args.compositor == "nested-niri":
            display = os.environ.get("WAYLAND_DISPLAY")
            runtime = os.environ.get("XDG_RUNTIME_DIR")
            if not display or (not Path(display).is_absolute() and not runtime):
                raise RuntimeError("nested-niri requires the host WAYLAND_DISPLAY and XDG_RUNTIME_DIR")
            host = Path(display) if Path(display).is_absolute() else Path(runtime) / display
            if not host.is_absolute() or not host.is_socket():
                raise RuntimeError("the host Wayland endpoint is not an absolute Unix socket")
            env["WAYLAND_DISPLAY"] = str(host)
            config = self.directory / "niri.kdl"
            config.write_text(NIRI_CONFIG)
            command = ["niri", "-c", str(config)]
        else:
            env.update(WLR_BACKENDS="headless", WLR_RENDERER="pixman", WLR_LIBINPUT_NO_DEVICES="1")
            config = self.directory / "sway.conf"
            config.write_text(SWAY_CONFIG)
            command = ["sway", "-c", str(config)]
        compositor = self.spawn(command, "compositor", env)
        self.required.append(compositor)
        wayland = wait_for(lambda: nested_socket(self.directory, "wayland-*"),
                           "private Wayland socket", self.required)
        self.env["WAYLAND_DISPLAY"] = wayland.name
        if self.args.compositor == "nested-niri":
            ipc = wait_for(lambda: nested_socket(self.directory, "niri.*.sock"),
                           "private niri IPC socket", self.required)
            self.env["NIRI_SOCKET"] = str(ipc)
        else:
            ipc = wait_for(lambda: nested_socket(self.directory, "sway-ipc.*.sock"),
                           "private sway IPC socket", self.required)
            self.env["SWAYSOCK"] = str(ipc)

    def workspace(self, index):
        if self.args.compositor == "nested-niri":
            self.ipc(["niri", "msg", "action", "focus-workspace", str(index)])
        else:
            self.ipc(["swaymsg", "workspace", "number", str(index)])

    def start_fixture(self):
        for index, app in enumerate(APP_IDS, 1):
            foot = self.spawn(["foot", "-c", "/dev/null", "--app-id", app, "--hold", "true"], f"foot-{index}")
            self.required.append(foot)

        if self.args.compositor == "nested-niri":
            def windows():
                by_app = {item["app_id"]: item for item in json.loads(self.ipc(["niri", "msg", "--json", "windows"]))
                          if item["app_id"] in APP_IDS}
                return by_app if len(by_app) == len(APP_IDS) else None

            initial = wait_for(windows, "both foot windows", self.required)
            self.ipc(["niri", "msg", "action", "move-window-to-workspace", "--window-id",
                      str(initial[APP_IDS[1]]["id"]), "--focus", "false", "2"])

            def separate_workspaces():
                fixture = windows()
                if fixture and len({window["workspace_id"] for window in fixture.values()} - {None}) == 2:
                    return True

            wait_for(separate_workspaces, "foot windows on separate workspaces", self.required)
        else:
            def fixture_visible():
                tree = json.loads(self.ipc(["swaymsg", "-t", "get_tree"]))
                pending, found = [tree], set()
                while pending:
                    node = pending.pop()
                    found.add(node.get("app_id"))
                    pending.extend(node.get("nodes", []) + node.get("floating_nodes", []))
                return True if set(APP_IDS) <= found else None

            wait_for(fixture_visible, "both foot windows", self.required)
            self.ipc(["swaymsg", f'[app_id="{APP_IDS[1]}"] move container to workspace number 2'])
        self.workspace(1)

    def start_target(self, notify):
        env = self.env.copy()
        env["NOTIFY_SOCKET"] = str(self.directory / "notify")
        if self.args.egl_vendor == "mesa":
            env["__EGL_VENDOR_LIBRARY_FILENAMES"] = str(MESA)
        if self.args.compositor == "headless-sway":
            env.update(LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe")
        if self.args.target == "jgt":
            command = [str(self.args.jgt_binary), "--stats-on-exit"]
            started = time.monotonic()
            self.target = target = self.spawn(command, "target", env)
            deadline = started + 15
            while time.monotonic() < deadline and target.poll() is None:
                if select.select([notify], [], [], 0.05)[0] and b"READY=1" in notify.recv(4096).splitlines():
                    return target, (time.monotonic() - started) * 1000
        else:
            env["QT_QPA_PLATFORM"] = "wayland"
            env["QSG_RHI_BACKEND"] = "opengl"
            ready = threading.Event()
            ready_at = []

            def read_stdout():
                with target.stdout:
                    for line in target.stdout:
                        if not ready_at and line.rstrip().endswith(b"JGT-QML-READY"):
                            ready_at.append(time.monotonic())
                            ready.set()

            started = time.monotonic()
            command = ["quickshell", "--no-color", "--log-rules", "qml.debug=true",
                       "--path", str(ROOT / "benchmarks/qml-subset/shell.qml")]
            self.target = target = self.spawn(command, "target", env, stdout=subprocess.PIPE)
            threading.Thread(target=read_stdout, daemon=True).start()
            deadline = started + 15
            while time.monotonic() < deadline and target.poll() is None:
                if ready.wait(0.05):
                    return target, (ready_at[0] - started) * 1000
        raise RuntimeError(f"target did not signal readiness (exit status {target.poll()})")

    def cleanup(self):
        for sig in (signal.SIGTERM, signal.SIGKILL):
            for process in reversed(self.processes):
                try:
                    os.killpg(process.pid, sig)
                except ProcessLookupError:
                    pass
            if sig == signal.SIGTERM:
                deadline = time.monotonic() + 2
                for process in self.processes:
                    try:
                        process.wait(timeout=max(0, deadline - time.monotonic()))
                    except subprocess.TimeoutExpired:
                        break
        for process in self.processes:
            process.wait()


def measure_idle(pid, duration):
    start_gpu = dgpu_active()
    first = counters(pid, idle=True)
    samples = [first]
    start = first["timestamp_s"]
    for offset in range(5, math.ceil(duration), 5):
        sleep_until(start + offset)
        samples.append(counters(pid, idle=True))
    sleep_until(start + duration)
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


def measure_switches(pid, session):
    start = time.monotonic()
    switches = []
    before = counters(pid)
    for count in range(20):
        switched_at = time.monotonic()
        index = 2 if count % 2 == 0 else 1
        session.workspace(index)
        deadline = start + (count + 1) * 0.25
        if time.monotonic() > deadline:
            raise RuntimeError("workspace switch exceeded the 250 ms interval")
        sleep_until(deadline)
        after = counters(pid)
        ticks = delta(before["cpu"], after["cpu"])
        switches.append({"workspace": index, "offset_ms": (switched_at - start) * 1000,
                         "cpu_ms": 1000 * ticks / TICKS if ticks is not None else None})
        before = after
    return switches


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


def run_once(args, record):
    with tempfile.TemporaryDirectory(prefix="jgt-bench-", dir="/tmp") as scratch:
        directory = Path(scratch)
        session = Session(directory, args)
        try:
            session.start_compositor()
            session.start_fixture()
            with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as notify:
                notify.bind(str(directory / "notify"))
                target, record["startup_ms"] = session.start_target(notify)
            time.sleep(args.warmup)
            memory = counters(target.pid, idle=True, memory=True)["processes"]
            record["memory"] = {"main": memory[target.pid], "tree": memory_tree(memory),
                                "processes": memory}
            record["idle"] = measure_idle(target.pid, args.idle)
            if args.compositor != "nested-niri":
                # Sway has no niri EventStream. Its switches measure fixture activity only.
                record["interaction_scope"] = "sway-only"
            else:
                record["interaction_scope"] = "niri"
            switches = measure_switches(target.pid, session)
            observed = [item["cpu_ms"] for item in switches if item["cpu_ms"] is not None]
            record["interaction"] = {"switches": switches,
                                     "cpu_ms_per_switch": statistics.mean(observed) if observed else None}
            target.send_signal(signal.SIGTERM)
            record["exit_code"] = target.wait(timeout=10)
            if args.target == "jgt":
                record["frame_stats"] = read_stats(directory / "target.log")
            if record["exit_code"] not in ((0,) if args.target == "jgt" else (0, -signal.SIGTERM)):
                raise RuntimeError(f"unexpected target exit status {record['exit_code']}")
            if any(process.poll() is not None for process in session.required):
                raise RuntimeError("the compositor or a foot window exited during the run")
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
    if "interaction" in run:
        result["interaction.cpu_ms_per_switch"] = run["interaction"]["cpu_ms_per_switch"]
    for name, value in (run.get("frame_stats") or {}).items():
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
    result = {"settings": settings, "targets": {}}
    for target, runs in grouped.items():
        samples = [scalar_metrics(run) for run in runs if run["status"] == "ok"]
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
        result["targets"][target] = {"completed": len(samples), "attempted": len(runs),
                                     "metrics": metrics, "budget_comparisons": budgets}
    return result


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2, sort_keys=True, allow_nan=False) + "\n")


def write_summary(out, summary):
    write_json(out / "summary.json", summary)
    settings = summary["settings"]
    lines = ["# JGT subset benchmark", "",
             f"{settings['compositor']}, EGL vendor {settings['egl_vendor']}, "
             f"{settings['warmup_s']} s warmup, {settings['idle_s']} s idle.", "",
             "Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. "
             "Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.", ""]
    if settings["compositor"] == "headless-sway":
        lines.extend(["Sway exercises the headless fallback. Its workspace changes have no niri events.", ""])
    for target, data in summary["targets"].items():
        lines.extend([f"## {target}", "",
                      f"{data['completed']} of {data['attempted']} runs completed.", "",
                      "| Metric | Median | Min | Max | Samples |", "|---|---:|---:|---:|---:|"])
        for name, stats in data["metrics"].items():
            values = ["—" if stats[key] is None else f"{stats[key]:.6g}"
                      for key in ("median", "min", "max", "n")]
            lines.append(f"| {name} | {' | '.join(values)} |")
        lines.append("")
        for label, stats in data["budget_comparisons"].items():
            lines.append(f"- {stats['over']} of {stats['n']} samples exceeded the "
                         f"{label} budget of {stats['limit']:g}.")
        lines.append("")
    (out / "summary.md").write_text("\n".join(lines))


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=("jgt", "qml"), required=True)
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--warmup", type=float, default=10, metavar="S")
    parser.add_argument("--idle", type=float, default=60, metavar="S")
    parser.add_argument("--compositor", choices=("nested-niri", "headless-sway"), default="nested-niri")
    parser.add_argument("--egl-vendor", choices=("system", "mesa"), default="system")
    parser.add_argument("--jgt-binary", type=Path, default=ROOT / "build/release/apps/shell/jgt-shell")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("--runs must be positive")
    if not math.isfinite(args.warmup) or args.warmup < 0:
        parser.error("--warmup must be finite and nonnegative")
    if not math.isfinite(args.idle) or args.idle <= 0:
        parser.error("--idle must be finite and positive")
    return args


def interrupt(_signum, _frame):
    raise KeyboardInterrupt


def main():
    args = parse_args()
    args.jgt_binary = args.jgt_binary.resolve()
    commands = ["foot", "niri"] if args.compositor == "nested-niri" else ["foot", "sway", "swaymsg"]
    if args.target == "qml":
        commands.append("quickshell")
    elif not args.jgt_binary.is_file() or not os.access(args.jgt_binary, os.X_OK):
        raise SystemExit("jgt-shell is unavailable or not executable. Build release or pass --jgt-binary.")
    if args.egl_vendor == "mesa" and not MESA.is_file():
        raise SystemExit("the Mesa EGL vendor manifest is unavailable")
    for command in commands:
        if not shutil.which(command):
            raise SystemExit(f"required program unavailable: {command}")
    versions = {command: subprocess.check_output([command, "--version"], text=True, timeout=5).strip()
                for command in commands if command != "swaymsg"}
    if "quickshell" in versions and not re.match(r"quickshell 0\.2\.1\b", versions["quickshell"]):
        raise SystemExit("the QML subset requires Quickshell 0.2.1")
    if "sway" in versions and not re.match(r"sway version 1\.12\b", versions["sway"]):
        raise SystemExit("the headless harness requires sway 1.12")

    args.out.mkdir(parents=True, exist_ok=True)
    if any((args.out / name).exists() for name in ("summary.json", "summary.md")) or any(args.out.glob("run-*.json")):
        raise SystemExit("choose a fresh --out directory to preserve previous results")
    settings = {"compositor": args.compositor, "egl_vendor": args.egl_vendor,
                "warmup_s": args.warmup, "idle_s": args.idle, "requested_runs": args.runs,
                "versions": versions, "kernel": platform.release(), "machine": platform.machine(),
                "clock_ticks_per_second": TICKS,
                "compositor_config": NIRI_CONFIG if args.compositor == "nested-niri" else SWAY_CONFIG}
    records = []
    signal.signal(signal.SIGTERM, interrupt)
    for index in range(1, args.runs + 1):
        record = {"target": args.target, "run": index, "settings": settings, "status": "ok",
                  "exit_code": None, "frame_stats": None}
        try:
            run_once(args, record)
        except KeyboardInterrupt:
            record.update(status="interrupted", error="interrupted")
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
            record.update(status="failed", error=str(error))
        records.append(record)
        write_json(args.out / f"run-{index:03d}.json", record)
        if record["status"] == "interrupted":
            break
    write_summary(args.out, summarize(records, settings))
    if any(run["status"] == "interrupted" for run in records):
        return 130
    return int(any(run["status"] != "ok" for run in records))


if __name__ == "__main__":
    raise SystemExit(main())
