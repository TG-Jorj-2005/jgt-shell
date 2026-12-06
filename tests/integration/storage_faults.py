"""Reproduce storage failures at atomic publication using disposable XDG paths."""

import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time

from shell_e2e import OUTPUT, Skip, outputs, runtime_paths, wait_for
from supervision_e2e import Shell, base_env, state_dir


def inject(env, library, target, fault):
    return dict(env, LD_PRELOAD=library, JGT_TEST_STORAGE_TARGET=target, JGT_TEST_STORAGE_FAULT=fault)


def preserved(path, previous):
    assert path.read_bytes() == previous, f"{path.name} changed after failed publication"
    assert not list(path.parent.glob(".jgt-tmp-*")), f"temporary file left next to {path.name}"


def degraded(status, module, code):
    health = status["health"][module]
    return health["state"] == "Degraded" and health["code"] == code


def shell_storage(args, runtime):
    env = dict(base_env(), HOME=str(runtime))
    log = runtime / "storage-faults.log"
    state = state_dir()
    startup = state / "startup.json"
    history = state / "recovery.jsonl"
    theme = state / "theme/theme-active.json"
    backup = state / "backups/config.last-known-good.json"
    config = Path(env["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
    config.parent.mkdir(mode=0o700)

    def configure(theme_id, bar_height):
        config.write_text(json.dumps({"schemaVersion": 1, "general": {"theme": theme_id},
                                      "graphics": {"eglVendor": "mesa", "softwareRendering": "allow"},
                                      "bar": {"height": bar_height}}))

    def start(stack, path=None, options=()):
        child_env = inject(env, args.library, path.name, args.mode) if path else env
        child = Shell(stack, args.shell, child_env, log, runtime, options)
        child.wait_ready()
        return child

    configure("builtin:jgt-light", 47)
    with ExitStack() as stack:
        child = start(stack, options=("--safe-mode",))
        assert child.terminate() == 0
    with ExitStack() as stack:
        child = start(stack)
        wait_for(lambda _: backup.is_file(), "initial last-known-good config", 16, child.process)
        assert child.terminate() == 0

    original = startup.read_bytes()
    with ExitStack() as stack:
        child = start(stack, startup)
        child.status(lambda status: degraded(status, "supervisor", "JGT-SUP-007"), "startup write failure")
        assert child.terminate() == 0
    preserved(startup, original)

    # A refusal read from startup.json survives a failed rewrite: the start is refused (exit 78), never
    # normal (R8 audit). The file keeps the refused state.
    normal = startup.read_bytes()
    refused = dict(json.loads(normal), mode="refused", safeMode=True, consecutiveFailures=3)
    startup.write_text(json.dumps(refused))
    original = startup.read_bytes()
    before = log.stat().st_size
    with log.open("ab") as output:
        result = subprocess.run([args.shell], env=inject(env, args.library, startup.name, args.mode),
                                stdout=output, stderr=subprocess.STDOUT, timeout=20)
    assert result.returncode == 78, result.returncode
    written = log.read_bytes()[before:]
    assert b"JGT-SUP-007" in written and b"JGT-SUP-004" in written, written[-4000:]
    preserved(startup, original)
    startup.write_bytes(normal)

    original = history.read_bytes()
    with ExitStack() as stack:
        child = start(stack, history, ("--safe-mode",))
        child.status(lambda status: degraded(status, "supervisor", "JGT-SUP-007"), "history write failure")
        assert child.terminate() == 0
    preserved(history, original)

    original = backup.read_bytes()
    configure("builtin:jgt-light", 53)
    candidate = config.read_bytes()
    with ExitStack() as stack:
        before = log.stat().st_size
        child = start(stack, backup)
        wait_for(lambda _: b'"code":"JGT-CONFIG-002"' in log.read_bytes()[before:],
                 "config promotion diagnostic", 16, child.process)
        child.status(lambda status: degraded(status, "config", "JGT-CONFIG-002") and
                     status["health"]["config"]["cause"] == "Dependency", "config promotion failure")
        child.status(lambda status: outputs(status)[OUTPUT]["bar_height"] == 53,
                     "shell still serving the new configuration")
        preserved(backup, original)
        assert config.read_bytes() == candidate
        child.status(lambda status: status["health"]["config"]["state"] == "Ready" and
                     status["health"]["config"]["code"] is None and
                     status["health"]["config"]["cause"] == "None", "config promotion retry", timeout=16)
        assert backup.read_bytes() == candidate
        assert child.terminate() == 0

    original = theme.read_bytes()
    configure("builtin:jgt-dark", 53)
    with ExitStack() as stack:
        child = start(stack, theme)
        status = child.status(lambda status: degraded(status, "theme", "JGT-THEME-001"), "theme write failure")
        assert status["theme"]["id"] == "builtin:jgt-light"
        preserved(theme, original)
        assert child.terminate() == 0


def offline_env(root):
    env = {"HOME": str(root), "PATH": str(root), "LC_ALL": "C"}
    for kind in ("CONFIG_HOME", "STATE_HOME", "DATA_HOME", "CACHE_HOME", "RUNTIME_DIR"):
        directory = root / kind.lower()
        directory.mkdir(mode=0o700)
        env["XDG_" + kind] = str(directory)
    return env


def cli(command, env):
    return subprocess.run(command, env=env, capture_output=True, timeout=15)


def report_storage(args, root, env):
    previous = root / "previous"
    command = [args.jgtctl, "report", "create", "--redact", "--output"]
    baseline = cli([*command, previous], env)
    assert baseline.returncode == 0, baseline.stderr
    contents = {entry.name: entry.read_bytes() for entry in previous.iterdir()}
    assert "manifest.json" in contents
    for fault in ("enospc", "eacces"):
        failed = root / fault
        result = cli([*command, failed], inject(env, args.library, "manifest.json", fault))
        assert result.returncode == 2 and result.stderr.startswith(b"JGT-REPORT-003 "), result
        assert b"Could not write support bundle manifest" in result.stderr, result
        assert not result.stdout
        assert not (failed / "manifest.json").exists()
        assert not list(failed.glob(".jgt-tmp-*"))
        assert {entry.name: entry.read_bytes() for entry in previous.iterdir()} == contents
    assert cli([*command, root / "retry"], env).returncode == 0


def interrupted_migration(args, root, env):
    config_dir = Path(env["XDG_CONFIG_HOME"]) / "jgt-shell"
    config_dir.mkdir(mode=0o700)
    config = config_dir / "config.json"
    original = b'{"schemaVersion":1,"bar":{"height":54,"position":"top"}}'
    config.write_bytes(original)
    source = Path(__file__).resolve().parents[1] / "unit/config/fixtures/qml"
    command = [args.jgtctl, "migrate", "--from", source, "--apply"]
    result = cli(command, inject(env, args.library, "config.json", "interrupt"))
    assert result.returncode == -signal.SIGKILL, result
    assert config.read_bytes() == original
    assert cli([args.jgtctl, "config", "validate"], env).returncode == 0

    pending = list(config_dir.glob(".jgt-tmp-*"))
    assert len(pending) == 1, "interruption should leave one file linked for publication"
    stale = config_dir / ".jgt-tmp-stale"
    stale.write_bytes(b"stale temporary contents")
    old = time.time() - 11 * 60
    for path in [*pending, stale]:
        os.utime(path, (old, old))
    fresh = config_dir / ".jgt-tmp-fresh"
    fresh.write_bytes(b"concurrent writer")

    result = cli(command, env)
    assert result.returncode == 0 and b"Applied changes" in result.stdout, result
    assert config.read_bytes() != original
    assert cli([args.jgtctl, "config", "validate"], env).returncode == 0
    assert list(config_dir.glob(".jgt-tmp-*")) == [fresh], "retry left a stale temporary file"
    assert fresh.read_bytes() == b"concurrent writer"
    fresh.unlink()
    assert not list(config_dir.glob(".jgt-tmp-*"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("enospc", "eacces", "report", "interrupt"))
    parser.add_argument("library")
    parser.add_argument("--shell")
    parser.add_argument("--jgtctl")
    args = parser.parse_args()
    if args.shell:
        runtime, _ = runtime_paths()
        try:
            shell_storage(args, runtime)
        except Skip as error:
            print(f"SKIP: {error}", file=sys.stderr)
            return 77
        except Exception:
            log = runtime / "storage-faults.log"
            if log.is_file():
                print(log.read_text(errors="replace")[-20000:], file=sys.stderr)
            raise
    else:
        with tempfile.TemporaryDirectory(prefix="jgt-storage-faults-") as directory:
            root = Path(directory)
            action = report_storage if args.mode == "report" else interrupted_migration
            action(args, root, offline_env(root))
    return 0


if __name__ == "__main__":
    sys.exit(main())
