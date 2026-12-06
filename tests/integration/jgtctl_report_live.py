"""Verify that a running shell's support bundle includes only allowlisted diagnostics."""

import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys

from fake_niri import FakeNiri
from jgtctl_report import verify_bundle
from shell_e2e import OUTPUT, Skip, private_socket, runtime_paths
from supervision_e2e import Shell, base_env


class TitledNiri(FakeNiri):
    def windows(self):
        windows = super().windows()
        windows[0]["title"] = "MARKER-title"
        return windows

    def reply(self, request):
        # A labelled build: only the numeric version and the revision may reach the bundle.
        if request == "Version":
            return {"Ok": {"Version": "niri 26.04 (abc1234) MARKER-label"}}, None
        return super().reply(request)


def report(jgtctl, runtime, env, name):
    directory = runtime / name
    result = subprocess.run([jgtctl, "report", "create", "--redact", "--output", str(directory)],
                            env=env, capture_output=True, text=True, timeout=15)
    assert result.returncode == 0, (result.stdout, result.stderr)
    return directory, verify_bundle(directory)


def read_json(directory, name):
    return json.loads((directory / name).read_text())


def read_logs(path):
    return [json.loads(line) for line in path.read_text().splitlines()]


def identity(record):
    if isinstance(record, str):
        record = json.loads(record)
    return record["seq"], record["ts_mono"], record["code"]


def check_logs(directory, manifest, status, state):
    entries = read_logs(directory / "logs.jsonl")
    recent = status.get("recent_logs")
    if isinstance(recent, list):
        assert manifest["logSource"] == "ipc", manifest
        assert bool(entries) == bool(recent), recent
        source = recent
    else:
        logdir = state / "logs"
        source = [record for path in logdir.glob("shell.jsonl*") for record in read_logs(path)]
        if source:
            assert manifest["logSource"] == "state-files", manifest
            assert entries, "bundle omitted logs written by the running shell"
        else:
            assert not entries
            return
    assert {identity(record) for record in entries} <= {identity(record) for record in source}


def shell_proc(runtime, process):
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as peer:
        peer.settimeout(2)
        peer.connect(str(runtime / "jgt-shell/ipc.sock"))
        size = struct.calcsize("3i")
        pid, uid, _ = struct.unpack("3i", peer.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, size))
    assert (pid, uid) == (process.pid, os.geteuid())
    return Path("/proc") / str(pid)


def run(shell, jgtctl, runtime, log, mesa_vendor):
    with private_socket(socket.SOCK_STREAM, runtime / "bind-probe"):
        pass
    home = runtime / "MARKER-home"
    home.mkdir(mode=0o700)
    env = dict(base_env(), HOME=str(home), JGT_LOG="info", JGT_TEST_SECRET="MARKER-env")
    config = Path(env["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
    config.parent.mkdir(mode=0o700)
    config.write_text(json.dumps({
        "schemaVersion": 1,
        "graphics": {"eglVendor": "mesa", "softwareRendering": "allow"},
        "clipboard": {"enabled": True, "persist": True},
    }))
    state = Path(env["XDG_STATE_HOME"]) / "jgt-shell"
    with ExitStack() as stack:
        fake = stack.enter_context(closing(TitledNiri(OUTPUT, 1280, 720, ("test-a",))))
        niri_path = runtime / "fake-niri.sock"
        fake.start(niri_path)
        env["NIRI_SOCKET"] = str(niri_path)
        # ADR-0016 permits a vendor pin for the shell in this private test runtime.
        print(f"Test shell pins EGL to {mesa_vendor}")
        shell_env = dict(env, __EGL_VENDOR_LIBRARY_FILENAMES=str(mesa_vendor))
        running = Shell(stack, shell, shell_env, log, runtime)
        running.wait_ready()
        status = running.status(lambda item: item["ready"] and item["niri"]["windows"] == 1
                                and item["graphics_health"]["state"] == "Ready"
                                and item["render"]["frames_rendered"] > 0, "window and rendered frame")
        if (wl_copy := shutil.which("wl-copy")) is not None:
            running.status(lambda item: item["launcher"]["capture_enabled"], "clipboard capture")
            subprocess.run([wl_copy, "--", "MARKER-clipboard"], env=env, check=True, timeout=5)
            running.status(lambda item: item["launcher"]["clipboard_entries"] > 0, "marker clipboard entry")

        # The offline privacy test exercises coredumpctl via a stub. This test uses no host journal.
        report_env = dict(env, PATH=str(runtime))
        proc = shell_proc(runtime, running.process)
        threads = next(int(line.split()[1]) for line in (proc / "status").read_text().splitlines()
                       if line.startswith("Threads:"))
        fds_before = len(list((proc / "fd").iterdir()))
        directory, manifest = report(jgtctl, runtime, report_env, "report-live")
        fds_after = len(list((proc / "fd").iterdir()))

        health = read_json(directory, "health.json")
        assert health.keys() == status["health"].keys()
        assert all(item.keys() == {"state", "cause", "code", "recovery"} for item in health.values())
        assert all(item["recovery"].keys() == {"attempt", "result"} for item in health.values())
        graphics = read_json(directory, "graphics.json")
        assert {key: graphics.get(key) for key in health["graphics"]} == health["graphics"]
        assert graphics["state"] == "Ready" and graphics["vendorSelection"] == status["egl_selection"]
        assert graphics["vendorSelection"]["policy"] == "mesa"
        assert graphics["vendorSelection"]["reason"] == "user-environment"
        assert status["graphics_stack"]["software"] is True
        assert read_json(directory, "system.json")["niriVersion"] == "26.04 (abc1234)"

        performance = read_json(directory, "performance.json")
        assert performance["rss_bytes"] > 0, performance
        assert performance["render"]["frames_rendered"] >= status["render"]["frames_rendered"], performance
        assert all(performance["render"][key] >= 0 for key in ("draw_calls", "texture_bytes")), performance
        assert performance["threads"] == threads > 0, performance
        # The report can hold an accepted IPC fd while it samples the shell's descriptors.
        assert min(fds_before, fds_after) - 1 <= performance["fds"] <= max(fds_before, fds_after) + 1
        check_logs(directory, manifest, status, state)
        assert running.terminate() == 0

        directory, manifest = report(jgtctl, runtime, report_env, "report-offline")
        assert read_json(directory, "health.json") == {}
        assert read_json(directory, "graphics.json")["state"] is None
        assert read_json(directory, "performance.json") == {}
        skipped = {item["item"] for item in manifest["skipped"] if item["code"] == "JGT-REPORT-002"}
        assert {"shell IPC status", "module health", "live graphics health or vendor selection",
                "render counters", "shell RSS", "process counts"} <= skipped, skipped


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("shell")
    parser.add_argument("jgtctl")
    parser.add_argument("--mesa-vendor", type=Path, required=True)
    args = parser.parse_args()
    runtime, _ = runtime_paths()
    log = runtime / "jgtctl-report-live.log"
    try:
        if not args.mesa_vendor.is_file():
            raise Skip("Mesa glvnd vendor file unavailable")
        run(args.shell, args.jgtctl, runtime, log, args.mesa_vendor)
    except Skip as error:
        print(f"SKIP: {error}", file=sys.stderr)
        return 77
    except BaseException:
        if log.is_file():
            print(log.read_text(errors="replace")[-20000:], file=sys.stderr)
        raise
    return 0


if __name__ == "__main__":
    sys.exit(main())
