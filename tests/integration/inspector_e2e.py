"""Exercise the development inspector in a disposable Sway session."""

import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import pty
import socket
import subprocess
import sys

from jgtctl_report_live import TitledNiri, report
from shell_e2e import OUTPUT, Skip, private_socket, runtime_paths, shell_request
from supervision_e2e import Shell, base_env

METHODS = ("summary", "scene", "resources", "recovery", "windows", "overlay")
REFUSED = "JGT-INSPECT-001"


def cli(jgtctl, env, *args):
    return subprocess.run([jgtctl, "inspect", *args], env=env, capture_output=True,
                          text=True, timeout=5)


def tty_titles(jgtctl, env):
    master, slave = pty.openpty()
    try:
        shown = subprocess.run([jgtctl, "inspect", "windows", "--titles", "--json"],
                               env=env, stdout=slave, stderr=subprocess.PIPE, timeout=5)
        assert shown.returncode == 0, shown.stderr
        return json.loads(os.read(master, 4096))
    finally:
        os.close(slave)
        os.close(master)


def disabled(args, runtime, env):
    offline = cli(args.jgtctl, env, "--json")
    assert offline.returncode == 4 and "offline" in offline.stderr, offline
    with ExitStack() as stack:
        shell = Shell(stack, args.shell, env, runtime / "inspector-off.log", runtime)
        shell.wait_ready()
        for method in (*METHODS, "unsupported"):
            params = {"enabled": True} if method == "overlay" else {}
            shell_request(runtime, 2, f"inspect.{method}", params, expected_error=REFUSED)
        result = cli(args.jgtctl, env, "--json")
        assert result.returncode == 6 and REFUSED in result.stderr and "--inspect" in result.stderr
        assert shell.terminate() == 0


def enabled(args, runtime, env):
    marker = b"MARKER-title"
    state = Path(env["XDG_STATE_HOME"])
    log = runtime / "inspector-on.log"
    with ExitStack() as stack:
        fake = stack.enter_context(closing(TitledNiri(OUTPUT, 1280, 720, ("test-a",))))
        path = runtime / "fake-inspect-niri.sock"
        fake.start(path)
        # Inspect is enabled via argv here and via the environment in the budget test.
        env = dict(env, NIRI_SOCKET=str(path), JGT_LOG="info")
        shell = Shell(stack, args.shell, env, log, runtime, ("--inspect",))
        shell.wait_ready()
        shell.status(lambda item: item["niri"]["windows"] == 1
                     and item["render"]["frames_rendered"] > 0, "fake window and rendered frame")

        def query(method, **params):
            return shell_request(runtime, 2, f"inspect.{method}", params)

        summary = query("summary")
        assert all(summary[field] for field in ("version", "revision", "compiler", "build_type"))
        assert summary["uptime_ms"] >= 0
        latency = summary["timer_lateness_us"]
        assert 0 <= latency["samples"] <= latency["capacity"] == 1024
        assert 0 <= latency["p50"] <= latency["p95"] <= latency["p99"] <= latency["max"]
        default = cli(args.jgtctl, env, "--json")
        assert default.returncode == 0 and "timer_lateness_us" in json.loads(default.stdout)

        scene = query("scene")
        assert scene["overlay"] is False
        assert isinstance(scene["focus"], list)
        views = [surface["view"] for output in scene["outputs"] for surface in output["surfaces"]
                 if "view" in surface]
        assert views and {"dirty_region", "last_swap_damage_px", "focused_node"} <= views[0].keys()
        assert views[0]["nodes"] and "rect" in views[0]["nodes"][0]
        assert query("overlay", enabled=True) == {"enabled": True}
        assert query("scene")["overlay"] is True
        assert query("overlay", enabled=False) == {"enabled": False}
        shell_request(runtime, 2, "inspect.overlay", {"enabled": 1}, expected_error=REFUSED)

        resources = query("resources")
        assert resources["process"]["threads"] > 0
        assert set(resources["process"]["fds_by_type"]) == {"socket", "pipe", "memfd", "dmabuf", "other"}
        assert {"active", "completed", "timeouts", "interactive_queued", "background_queued"} <= resources["workers"].keys()
        assert set(resources["caches"]) == {"textures", "glyphs", "atlas"}
        assert resources["image_ledger"]["limit_bytes"] > 0
        assert set(resources["services"]["dbus_matches"]) >= {"system", "session"}

        recovery = query("recovery")
        assert isinstance(recovery["history"], list) and "niri-resync" in recovery["budgets"]
        visible = cli(args.jgtctl, env, "windows", "--json")
        assert visible.returncode == 0
        assert json.loads(visible.stdout)["windows"] == [{"app_id": "test-a"}]
        assert query("windows", titles=False)["windows"] == [{"app_id": "test-a"}]
        assert tty_titles(args.jgtctl, env)["windows"] == [{"app_id": "test-a", "title": marker.decode()}]
        redirected = cli(args.jgtctl, env, "windows", "--titles", "--json")
        assert redirected.returncode == 6 and marker not in redirected.stdout.encode()
        assert marker not in json.dumps(scene).encode()
        assert marker not in json.dumps(shell.status()).encode()

        directory, _ = report(args.jgtctl, runtime, dict(env, PATH=str(runtime)), "report-inspector")
        assert shell.terminate() == 0
        assert marker not in log.read_bytes()
        for root in (state, directory):
            for file in root.rglob("*"):
                if file.is_file():
                    assert marker not in file.read_bytes(), file.name


def budgets(args, runtime, env):
    measurements = []
    for on in (False, True):
        label = "on" if on else "off"
        with ExitStack() as stack:
            shell = Shell(stack, args.shell, dict(env, JGT_INSPECT=str(int(on))),
                          runtime / f"budget-{label}.log", runtime)
            shell.wait_ready()
            status = shell.status(lambda item: item["ready"] and item["render"]["frames_rendered"] > 0)
            memory = status["diagnostics_memory"]
            assert memory["inspection_enabled"] is on
            assert 0 <= memory["ring_used_bytes"] <= memory["ring_capacity_bytes"] <= 512 * 1024
            assert memory["tracked_retained_bytes"] < 5 * 1024 * 1024
            assert (memory["inspector_timer_bytes"] > 0) is on
            if on:
                assert shell_request(runtime, 2, "inspect.summary", {})["timer_lateness_us"]["capacity"] == 1024
            measurements.append(memory["tracked_retained_bytes"])
            print(json.dumps({"inspection": label, "rss_bytes": status["rss_bytes"], **memory}, sort_keys=True))
            assert shell.terminate() == 0
    print(f"Tracked retained diagnostics delta: {measurements[1] - measurements[0]} bytes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("shell")
    parser.add_argument("jgtctl")
    parser.add_argument("mode", choices=("disabled", "enabled", "budgets"))
    parser.add_argument("--mesa-vendor", type=Path, required=True)
    args = parser.parse_args()
    runtime, _ = runtime_paths()
    try:
        if not args.mesa_vendor.is_file():
            raise Skip("Mesa glvnd vendor file unavailable")
        with private_socket(socket.SOCK_STREAM, runtime / "inspector-bind-probe"):
            pass
        env = dict(base_env(), __EGL_VENDOR_LIBRARY_FILENAMES=str(args.mesa_vendor))
        env.pop("JGT_INSPECT", None)
        print(f"Private test shell pins EGL to {args.mesa_vendor}")
        config = Path(env["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
        config.parent.mkdir(mode=0o700)
        config.write_text(json.dumps({"schemaVersion": 1,
            "graphics": {"eglVendor": "mesa", "softwareRendering": "allow"}}))
        {"disabled": disabled, "enabled": enabled, "budgets": budgets}[args.mode](args, runtime, env)
    except Skip as error:
        print(f"SKIP: {error}", file=sys.stderr)
        return 77
    return 0


if __name__ == "__main__":
    sys.exit(main())
