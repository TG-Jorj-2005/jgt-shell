"""Supervision, recovery escalation, Safe Mode and watchdog over a private headless Sway (Task 4).

Requires a shell built with JGT_FAULT_INJECTION=ON. Every run uses the private XDG directories
created by headless-sway.sh; nothing here touches the user's session, systemd or real state.
"""

import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import resource
import shutil
import signal
import socket
import subprocess
import sys
import time

from shell_e2e import (OUTPUT, Skip, Sway, VirtualKeyboard, launcher_fixture, outputs, private_socket, read_exact,
                       runtime_paths, shell_request, shell_status, sway_socket, wait_for, wait_status)
from shell_soak import HELLO, STATUS, check_hello

FAULT_EXIT = -signal.SIGABRT
REFUSED_EXIT = 78


def no_core():
    # The injected aborts must not leave core files behind.
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def base_env():
    env = dict(os.environ, LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe", LP_NUM_THREADS="2")
    for name in ("NOTIFY_SOCKET", "WAYLAND_SOCKET", "__EGL_VENDOR_LIBRARY_FILENAMES", "JGT_FAULT",
                 "WATCHDOG_USEC", "WATCHDOG_PID", "NIRI_SOCKET"):
        env.pop(name, None)
    return env


def state_dir():
    return Path(os.environ["XDG_STATE_HOME"]) / "jgt-shell"


def startup():
    return json.loads((state_dir() / "startup.json").read_text())


def history():
    path = state_dir() / "recovery.jsonl"
    return [json.loads(line) for line in path.read_text().splitlines()] if path.exists() else []


def codes(entries):
    return [entry["code"] for entry in entries]


def run_once(shell, env, log, args=(), timeout=20):
    with log.open("ab") as output:
        result = subprocess.run([shell, *args], env=env, stdout=output, stderr=subprocess.STDOUT,
                                timeout=timeout, preexec_fn=no_core)
    return result.returncode


class Shell:
    """A running shell with its private NOTIFY_SOCKET."""

    def __init__(self, stack, shell, env, log, runtime, args=()):
        self.runtime = runtime
        path = runtime / "notify.sock"
        path.unlink(missing_ok=True)
        self.notify = stack.enter_context(private_socket(socket.SOCK_DGRAM, path))
        env = dict(env, NOTIFY_SOCKET=str(path))
        self.output = stack.enter_context(log.open("ab"))
        self.process = subprocess.Popen([shell, *args], env=env, stdout=self.output, stderr=subprocess.STDOUT,
                                        preexec_fn=no_core)
        stack.callback(self.stop)
        self.messages = []

    def stop(self):
        if self.process.poll() is None:
            self.process.kill()
            self.process.wait()

    def receive(self, timeout):
        self.notify.settimeout(timeout)
        try:
            data = self.notify.recv(4096)
        except TimeoutError:
            return None
        self.messages.append((time.monotonic(), data.splitlines()))
        return data.splitlines()

    def wait_ready(self, timeout=15):
        wait_for(lambda remaining: b"READY=1" in (self.receive(min(0.1, remaining)) or []),
                 "READY=1 on NOTIFY_SOCKET", timeout, self.process)

    def status(self, predicate=lambda item: item["ready"], description="shell ready", timeout=15):
        return wait_status(self.runtime, self.process, predicate, description, timeout)

    def terminate(self, timeout=10):
        self.process.send_signal(signal.SIGTERM)
        return self.process.wait(timeout=timeout)


def escalation(shell, runtime, log, jgtctl=None):
    """Two aborted starts select Recovery, then Safe Mode; a failing Safe Mode is refused with 78."""
    env = dict(base_env(), JGT_FAULT="startup-abort")
    assert run_once(shell, env, log) == FAULT_EXIT
    first = startup()
    assert first["consecutiveFailures"] == 0 and first["mode"] == "normal" and first["phase"] == "starting", first
    assert (state_dir() / "crash-marker").exists(), "fatal signal handler left no crash marker"

    assert run_once(shell, env, log) == FAULT_EXIT
    second = startup()
    assert second["consecutiveFailures"] == 1 and second["mode"] == "recovery", second
    assert second["lastExit"]["kind"] == "crash" and second["lastExit"]["signal"] == signal.SIGABRT, second

    assert run_once(shell, env, log) == REFUSED_EXIT
    third = startup()
    assert third["mode"] == "refused" and third["consecutiveFailures"] == 3, third
    assert third["lastExit"] == {**third["lastExit"], "kind": "startup-failure", "status": REFUSED_EXIT}, third

    # A refused state persists across starts, with or without the fault, until it is cleared offline.
    before = (state_dir() / "startup.json").read_bytes()
    assert run_once(shell, base_env(), log) == REFUSED_EXIT
    assert (state_dir() / "startup.json").read_bytes() == before, "a refused start rewrote startup.json"
    assert not (runtime / "jgt-shell/ipc.sock").exists(), "a refused start opened the shell IPC socket"

    recorded = codes(history())
    for expected in ("JGT-SUP-001", "JGT-SUP-005", "JGT-SUP-003", "JGT-SUP-004"):
        assert expected in recorded, (expected, recorded)
    assert recorded.index("JGT-SUP-003") < recorded.index("JGT-SUP-004"), recorded
    assert "JGT-SUP-004" in log.read_text(errors="replace"), "refusal was not reported on stderr"
    if not jgtctl:
        return

    # The offline TTY repair path: clear, then the next start is normal and counts no failure.
    clear = [jgtctl, "recovery", "safe-mode", "--clear"]
    result = subprocess.run(clear, env=base_env(), capture_output=True, text=True, timeout=10)
    assert result.returncode == 0, (result.returncode, result.stdout, result.stderr)
    cleared = startup()
    assert cleared["mode"] == "normal" and cleared["consecutiveFailures"] == 0, cleared
    assert not cleared["safeMode"] and "phase" not in cleared, cleared
    with ExitStack() as stack:
        running = Shell(stack, shell, base_env(), log, runtime)
        running.wait_ready()
        assert running.status()["mode"] == "normal"
        # A running shell owns the state directory; clearing now would be overwritten at exit.
        busy = subprocess.run(clear, env=base_env(), capture_output=True, text=True, timeout=10)
        assert busy.returncode == 2 and "JGT-SUP-007" in busy.stderr, (busy.returncode, busy.stderr)
        assert running.terminate() == 0
    assert startup()["consecutiveFailures"] == 0 and startup()["phase"] == "stopped", startup()


def clean_reset(shell, runtime, log):
    """One failed start selects Recovery with built-in defaults; a clean exit clears the counter."""
    assert run_once(shell, dict(base_env(), JGT_FAULT="startup-abort"), log) == FAULT_EXIT
    with ExitStack() as stack:
        running = Shell(stack, shell, base_env(), log, runtime)
        running.wait_ready()
        status = running.status()
        assert status["mode"] == "recovery" and not status["safe_mode"], status
        assert status["health"]["supervisor"]["state"] == "Ready", status["health"]["supervisor"]
        assert startup()["phase"] == "ready", startup()
        assert running.terminate() == 0
        assert any(b"STOPPING=1" in lines for _, lines in running.messages) or \
            b"STOPPING=1" in (running.receive(1) or []), "no STOPPING=1 on NOTIFY_SOCKET"
    cleared = startup()
    assert cleared["consecutiveFailures"] == 0 and cleared["phase"] == "stopped", cleared
    assert cleared["lastExit"]["kind"] == "clean" and cleared["lastExit"]["status"] == 0, cleared
    selected = [entry for entry in history() if entry["code"] == "JGT-SUP-002"]
    assert selected and selected[-1]["detail"] == "built-in-defaults", history()

    with ExitStack() as stack:
        running = Shell(stack, shell, base_env(), log, runtime)
        running.wait_ready()
        assert running.status()["mode"] == "normal"
        assert running.terminate() == 0


def last_known_good(shell, runtime, log):
    """Recovery prefers the last-known-good configuration backup over the active file."""
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
    config.parent.mkdir(mode=0o700)
    config.write_text('{"schemaVersion":1,"dock":{"enabled":true}}')
    backups = state_dir() / "backups"
    backups.mkdir(mode=0o700, parents=True)
    state_dir().chmod(0o700)
    backup = backups / "config.last-known-good.json"
    backup.write_text('{"schemaVersion":1,"dock":{"enabled":false}}')
    backup.chmod(0o600)

    assert run_once(shell, dict(base_env(), JGT_FAULT="startup-abort"), log) == FAULT_EXIT
    with ExitStack() as stack:
        running = Shell(stack, shell, base_env(), log, runtime)
        running.wait_ready()
        status = running.status()
        assert status["mode"] == "recovery", status
        assert running.terminate() == 0
    selected = [entry for entry in history() if entry["code"] == "JGT-SUP-002"]
    assert selected and selected[-1]["detail"] == "config-backup", history()
    assert backup.read_text() == '{"schemaVersion":1,"dock":{"enabled":false}}', "recovery changed the backup"


def safe_flags(shell, runtime, log):
    """--no-extensions and --no-effects apply alone; --safe-mode implies both and disables providers."""
    with ExitStack() as stack:
        running = Shell(stack, shell, base_env(), log, runtime, ("--no-extensions", "--no-effects"))
        running.wait_ready()
        status = running.status()
        assert status["mode"] == "normal" and status["no_extensions"] and status["no_effects"], status
        assert status["theme"]["reduced_motion"] is True, status["theme"]
        providers = status["extension_providers"]
        assert providers["applications"] and not any(value for key, value in providers.items()
                                                     if key != "applications"), providers
        assert isinstance(status["rss_bytes"], int) and status["rss_bytes"] > 0, status["rss_bytes"]
        assert isinstance(status["revision"], str) and status["revision"], status["revision"]
        assert running.terminate() == 0
    with ExitStack() as stack:
        running = Shell(stack, shell, base_env(), log, runtime, ("--safe-mode",))
        running.wait_ready()
        status = running.status()
        assert status["mode"] == "safe" and status["safe_mode"], status
        assert status["no_extensions"] and status["no_effects"], status
        assert running.terminate() == 0
    # An explicit Safe Mode request that exits cleanly is not a failure, and it lasts for that start only.
    after = startup()
    assert after["consecutiveFailures"] == 0 and after["phase"] == "stopped", after
    assert after["mode"] == "normal" and not after["safeMode"], after
    with ExitStack() as stack:
        running = Shell(stack, shell, base_env(), log, runtime)
        running.wait_ready()
        assert running.status()["mode"] == "normal", "explicit --safe-mode latched Safe Mode"
        assert running.terminate() == 0
    # An explicit Safe Mode start that fails counts as an ordinary startup failure, never a refusal.
    assert run_once(shell, dict(base_env(), JGT_FAULT="startup-abort"), log, ("--safe-mode",)) == 1
    failed = startup()
    assert failed["mode"] == "safe" and not failed["safeMode"], failed
    assert failed["lastExit"]["kind"] == "startup-failure", failed
    with ExitStack() as stack:
        running = Shell(stack, shell, base_env(), log, runtime)
        running.wait_ready()
        assert running.status()["mode"] == "recovery"
        assert running.terminate() == 0


def watchdog(shell, runtime, log):
    """WATCHDOG=1 flows at half the interval and stops while the main loop hangs; the stall is recorded."""
    interval = 1.0
    hang = 3.5
    env = dict(base_env(), WATCHDOG_USEC=str(int(interval * 1_000_000)),
               JGT_FAULT=f"hang-main-loop={int(hang * 1000)}")
    with ExitStack() as stack:
        running = Shell(stack, shell, env, log, runtime)
        running.wait_ready()
        ready = time.monotonic()
        deadline = ready + 2 + hang + 3
        while time.monotonic() < deadline:
            running.receive(0.2)
            assert running.process.poll() is None, f"shell exited with {running.process.returncode}"
        beats = [when for when, lines in running.messages if b"WATCHDOG=1" in lines]
        assert len(beats) >= 4, f"too few watchdog pings: {len(beats)}"
        gaps = [later - earlier for earlier, later in zip(beats, beats[1:])]
        # Before the hang the pings arrive every ~0.5 s; a real supervisor would kill the stalled shell.
        assert max(gaps) >= hang - 0.5, f"watchdog kept pinging during the hang: {gaps}"
        assert max(gaps) > interval, gaps
        steady = [gap for gap, when in zip(gaps, beats[1:]) if when < ready + 1.9]
        assert steady and max(steady) < interval, f"watchdog pings too slow before the hang: {steady}"
        assert beats[-1] > ready + 2 + hang, "watchdog pings did not resume after the hang"
        status = shell_status(runtime, 5)
        assert status["health"]["supervisor"]["state"] == "Ready", status["health"]["supervisor"]
        assert running.terminate() == 0
    stalls = [entry for entry in history() if entry["code"] == "JGT-CORE-002"]
    assert len(stalls) == 1 and stalls[0]["strategy"] == "watchdog", history()


def watchdog_disabled(shell, runtime, log):
    """A mismatched WATCHDOG_PID disables pings without failing startup."""
    env = dict(base_env(), WATCHDOG_USEC="1000000", WATCHDOG_PID="1")
    with ExitStack() as stack:
        running = Shell(stack, shell, env, log, runtime)
        running.wait_ready()
        end = time.monotonic() + 2
        while time.monotonic() < end:
            running.receive(0.2)
        assert not any(b"WATCHDOG=1" in lines for _, lines in running.messages), running.messages
        assert running.terminate() == 0


def runtime_audio(shell, runtime, log):
    env = dict(base_env(), PIPEWIRE_RUNTIME_DIR=str(runtime), PIPEWIRE_REMOTE="missing-r3-pipewire",
               JGT_FAULT="audio-backoff-ms=50")
    with ExitStack() as stack:
        running = Shell(stack, shell, env, log, runtime)
        running.wait_ready()
        shell_request(runtime, 5, "controlCenter.toggle", {})
        status = running.status(lambda item: item["health"]["audio"]["code"] == "JGT-AUDIO-004",
                                "audio reconnect budget exhausted", timeout=10)
        audio = status["health"]["audio"]
        assert audio["state"] == "Degraded" and audio["cause"] == "Dependency", audio
        assert audio["recovery"] == {"attempt": 6, "result": "failed"}, audio
        assert running.terminate() == 0
    entries = [item for item in history() if item["strategy"] == "audio-reconnect"]
    assert [item["attempt"] for item in entries if item["code"] == "JGT-AUDIO-003"] == list(range(1, 7)), entries
    assert [item["attempt"] for item in entries
            if item["code"] == "JGT-AUDIO-001" and item["result"] == "failed"] == list(range(7)), entries
    assert codes(entries).count("JGT-RECOVERY-001") == codes(entries).count("JGT-AUDIO-004") == 1, entries


def runtime_provider(shell, runtime, log):
    record, _, system_data = launcher_fixture(runtime)
    env = dict(base_env(), JGT_FAULT="provider-failure", XDG_DATA_DIRS=system_data)
    _, wayland = runtime_paths()
    with ExitStack() as stack:
        sock = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM))
        keyboard = VirtualKeyboard(sock, wayland, 5)
        running = Shell(stack, shell, env, log, runtime)
        running.wait_ready()
        shell_request(runtime, 5, "launcher.toggle", {})
        running.status(lambda item: item["launcher"]["index"] == "ready" and
                       any(out["launcher_keyboard"] for out in item["output_details"]), "launcher keyboard")
        for key in (19, 18, 46):  # rec
            keyboard.tap(key)
        status = running.status(lambda item: not item["extension_providers"]["calculator"] and
                                item["launcher"]["results"] > 0, "isolated calculator and application results")
        calculator = status["extension_provider_health"]["calculator"]
        assert calculator["state"] == "Disabled" and calculator["code"] == "JGT-EXT-001", calculator
        assert calculator["recovery"] == {"attempt": 3, "result": "succeeded"}, calculator
        assert status["extension_providers"]["applications"], status
        keyboard.tap(28)  # Return activates Recorder Fixture.
        wait_for(lambda _: record.is_file(), "application launched after provider isolation", 5, running.process)
        assert running.terminate() == 0
    entries = [item for item in history() if item.get("detail") == "calculator"]
    assert [item["result"] for item in entries] == ["failed", "failed", "failed", "succeeded"], entries


def runtime_wallpaper(shell, runtime, log):
    image = runtime / "private-corrupt-wallpaper.png"
    image.write_bytes(b"corrupt")
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
    config.parent.mkdir(mode=0o700, exist_ok=True)
    config.write_text(json.dumps({"schemaVersion": 1, "wallpaper": {"path": str(image)}}))
    with ExitStack() as stack:
        running = Shell(stack, shell, base_env(), log, runtime)
        running.wait_ready()
        report = running.status()["health"]["wallpaper"]
        assert report["state"] == "Degraded" and report["code"] == "JGT-IMG-001", report
        assert report["recovery"] == {"attempt": 1, "result": "succeeded"}, report
        initial_rebuilds = running.status()["wallpaper_rebuilds"]
        sway = Sway(wait_for(lambda _: sway_socket(runtime), "private Sway IPC socket", 5))
        sway.command("output", OUTPUT, "scale", "1.5")
        rebuilt = running.status(lambda item: item["wallpaper_rebuilds"] > initial_rebuilds,
                                 "solid wallpaper rebuilt at the new scale", timeout=5)
        assert rebuilt["health"]["wallpaper"] == report, rebuilt
        assert running.terminate() == 0
    entries = [item for item in history() if item["strategy"] == "wallpaper-fallback"]
    assert len(entries) == 1 and entries[0]["detail"] == "solid-color", entries
    assert image.name not in json.dumps(entries), entries


def runtime_memory(shell, runtime, log):
    env = dict(base_env(), JGT_FAULT="runtime-memory-pressure")
    with ExitStack() as stack:
        running = Shell(stack, shell, env, log, runtime)
        running.wait_ready()
        status = running.status(lambda item: item["health"]["memory"]["state"] == "Degraded", "memory shedding")
        assert status["health"]["memory"]["code"] == "JGT-MEM-002", status["health"]
        assert status["health"]["memory"]["recovery"]["result"] == "succeeded", status["health"]
        status = running.status(lambda item: item["health"]["memory"]["state"] == "Ready", "memory restored")
        assert status["ready"] and status["health"]["memory"]["recovery"]["result"] == "succeeded", status
        assert running.terminate() == 0
    entries = [item for item in history() if item["code"] == "JGT-MEM-002"]
    assert [item.get("detail") for item in entries] == [None, "restored"], entries


def storage_latch(shell, runtime, log):
    """A storage fault never re-enables a normal start: an unreadable crash marker keeps the refusal."""
    env = dict(base_env(), JGT_FAULT="startup-abort")
    for expected in (FAULT_EXIT, FAULT_EXIT, REFUSED_EXIT):
        assert run_once(shell, env, log) == expected
    assert startup()["mode"] == "refused", startup()
    marker = state_dir() / "crash-marker"
    marker.write_bytes(b"bad")
    marker.chmod(0o600)
    before = log.stat().st_size
    assert run_once(shell, base_env(), log) == REFUSED_EXIT
    assert startup()["mode"] == "refused", startup()
    output = log.read_bytes()[before:]
    assert b"JGT-SUP-007" in output and b"JGT-SUP-004" in output, output[-4000:]
    assert not (runtime / "jgt-shell/ipc.sock").exists(), "a refused start opened the shell IPC socket"


def partial_ipc(shell, runtime, log):
    if not shutil.which("swaymsg"):
        raise Skip("swaymsg unavailable")
    sway = Sway(wait_for(lambda _: sway_socket(runtime), "private Sway IPC socket", 5))
    with ExitStack() as stack:
        child = Shell(stack, shell, dict(base_env(), HOME=str(runtime)), log, runtime)
        child.wait_ready()
        before = outputs(child.status())[OUTPUT]
        peer = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM))
        peer.settimeout(1)
        peer.connect(str(runtime / "jgt-shell/ipc.sock"))
        peer.sendall(HELLO)
        deadline = time.monotonic() + 1
        length = int.from_bytes(read_exact(peer, 4, deadline), "little")
        check_hello(json.loads(read_exact(peer, length, deadline)))
        started = time.monotonic()
        peer.sendall(STATUS[:len(STATUS) // 2])

        sway.command("output", OUTPUT, "mode", "--custom", "1024x768")
        child.status(lambda status: (
            (bar := outputs(status)[OUTPUT])["bar_logical_size"][0] == 1024
            and bar["bar_frames"] > before["bar_frames"]), "new frame with a stalled IPC peer", timeout=1.5)
        assert time.monotonic() - started < 2, "bar did not render before the stalled IPC deadline"
        peer.settimeout(4)
        assert peer.recv(1) == b"", "stalled IPC peer was not disconnected"
        assert time.monotonic() - started >= 1.9, "stalled IPC peer was disconnected before the frame deadline"
        wait_for(lambda _: b'"code":"JGT-IPC-004"' in log.read_bytes(), "partial frame diagnostic", 2, child.process)
        child.status(timeout=1)
        assert child.terminate() == 0


def audio_disconnect(shell, runtime, log):
    pipewire = shutil.which("pipewire")
    if not pipewire or not Path("/usr/bin/pw-dump").is_file():
        raise Skip("pipewire or pw-dump unavailable")
    env = dict(base_env(), HOME=str(runtime), PIPEWIRE_RUNTIME_DIR=str(runtime), PIPEWIRE_REMOTE="pipewire-0")
    snippets = Path(env["XDG_CONFIG_HOME"]) / "pipewire/pipewire.conf.d"
    snippets.mkdir(parents=True, mode=0o700)
    (snippets / "jgt-test.conf").write_text("""
        context.properties = {
            support.dbus = false
            module.jackdbus-detect = false
        }
        context.objects = [
            { factory = adapter
              args = {
                  factory.name = support.null-audio-sink
                  node.name = jgt-test-sink
                  media.class = Audio/Sink
                  audio.position = [ FL FR ]
              }
            }
        ]
    """)
    daemon_env = {key: value for key, value in env.items()
                  if key.startswith(("XDG_", "DBUS_")) or key in ("HOME", "PIPEWIRE_RUNTIME_DIR")}

    def stop(process):
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)

    def start_daemon(stack):
        with (runtime / "pipewire.log").open("ab") as output:
            daemon = subprocess.Popen([pipewire], env=daemon_env, stdout=output, stderr=subprocess.STDOUT)
        stack.callback(stop, daemon)
        wait_for(lambda _: (runtime / "pipewire-0").is_socket(), "private PipeWire socket", 5, daemon)
        return daemon

    with ExitStack() as stack:
        daemon = start_daemon(stack)
        child = Shell(stack, shell, env, log, runtime)
        child.wait_ready()
        shell_request(runtime, 5, "controlCenter.toggle", {})
        child.status(lambda item: item["health"]["audio"]["state"] == "Ready", "initial PipeWire graph")
        daemon.terminate()
        assert daemon.wait(timeout=5) in (0, -signal.SIGTERM)
        child.status(lambda item: item["health"]["audio"]["state"] == "Unavailable"
                     and item["health"]["audio"]["code"] == "JGT-AUDIO-001", "PipeWire disconnect", timeout=5)
        assert not (runtime / "pipewire-0").exists(), "old PipeWire socket survived daemon shutdown"
        start_daemon(stack)
        child.status(lambda item: item["health"]["audio"]["state"] == "Ready"
                     and item["health"]["audio"]["recovery"]["result"] == "succeeded", "PipeWire reconnect")
        assert child.terminate() == 0
    recovered = [entry["result"] for entry in history() if entry["code"] == "JGT-AUDIO-001"]
    assert "failed" in recovered and recovered[-1] == "succeeded", recovered


MODES = {"escalation": escalation, "clean-reset": clean_reset, "last-known-good": last_known_good,
         "safe-flags": safe_flags, "watchdog": watchdog, "watchdog-disabled": watchdog_disabled,
         "runtime-audio": runtime_audio, "runtime-provider": runtime_provider,
         "runtime-wallpaper": runtime_wallpaper, "runtime-memory": runtime_memory,
         "partial-ipc": partial_ipc, "audio-disconnect": audio_disconnect,
         "storage-latch": storage_latch}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("shell")
    parser.add_argument("mode", choices=tuple(MODES))
    parser.add_argument("--jgtctl")
    args = parser.parse_args()
    runtime, _ = runtime_paths()
    log = runtime / "supervision-e2e.log"
    try:
        if args.mode == "escalation":
            escalation(args.shell, runtime, log, args.jgtctl)
        else:
            MODES[args.mode](args.shell, runtime, log)
    except Skip as error:
        print(f"SKIP: {error}", file=sys.stderr)
        return 77
    except BaseException:
        if log.is_file():
            print(f"--- {log.name} ---\n{log.read_text(errors='replace')[-20000:]}", file=sys.stderr)
        for name in ("startup.json", "recovery.jsonl"):
            path = state_dir() / name
            if path.is_file():
                print(f"--- {name} ---\n{path.read_text(errors='replace')}", file=sys.stderr)
        raise
    return 0


if __name__ == "__main__":
    sys.exit(main())
