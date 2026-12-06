import hashlib
import json
import os
from pathlib import Path
import re
import stat
import struct
import subprocess
import sys
import tempfile

FILES = {
    "manifest.json", "build.json", "system.json", "hardware.json", "graphics.json",
    "health.json", "config.sanitized.json", "logs.jsonl", "performance.json",
    "recovery.json", "crash.json", "REPORT.md",
}


def verify_bundle(directory):
    assert stat.S_IMODE(directory.stat().st_mode) == 0o700
    entries = {item.name: item for item in directory.iterdir()}
    assert entries.keys() == FILES, entries.keys()
    for entry in entries.values():
        assert stat.S_IMODE(entry.stat().st_mode) == 0o600, entry.name
        assert b"MARKER" not in entry.read_bytes(), entry.name
    manifest = json.loads(entries["manifest.json"].read_text())
    assert manifest["schema"] == "jgt.report.v1"
    assert manifest["jgtctl"]["version"] and manifest["jgtctl"]["revision"]
    assert re.fullmatch(r"\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z", manifest["generated"])
    assert manifest["files"].keys() == FILES - {"manifest.json"}
    for name, metadata in manifest["files"].items():
        contents = entries[name].read_bytes()
        assert metadata["size"] == len(contents)
        assert metadata["sha256"] == hashlib.sha256(contents).hexdigest()
    assert all(item["code"] == "JGT-REPORT-002" for item in manifest["skipped"])
    assert sum(entry.stat().st_size for entry in entries.values()) <= 8 * 1024 * 1024
    return manifest


def run_test(jgtctl, root):
    home = root / "MARKER-home"
    tools = root / "tools"
    tools.mkdir(mode=0o700)
    shell = tools / "jgt-shell"
    shell.touch(mode=0o700)
    coredumpctl = tools / "coredumpctl"

    def coredump_stub(script):
        coredumpctl.write_text(f"#!{sys.executable}\n{script}")
        coredumpctl.chmod(0o700)

    uid = os.geteuid()
    row = {"exe": str(shell), "uid": uid, "time": 1767323045000000, "sig": "SIGSEGV",
           "pid": 42, "corefile": "/tmp/MARKER-core", "other": "MARKER-coredump"}
    rows = [row, dict(row, exe="/tmp/MARKER-other"), dict(row, uid=uid + 1), dict(row, sig="MARKER-signal")]
    expected_args = ["--no-pager", "--json=short", "list", str(shell), f"COREDUMP_UID={uid}"]
    coredump_stub(f"import json, os, sys\nassert sys.argv[1:] == {expected_args!r}\n"
                  f"assert 'JGT_TEST_SECRET' not in os.environ\nprint(json.dumps({rows!r}))\n")
    env = {"HOME": str(home), "PATH": str(tools), "LC_ALL": "C",
           "WAYLAND_DISPLAY": "MARKER-display", "JGT_TEST_SECRET": "MARKER-env"}
    for name in ("config", "cache", "data", "state", "runtime"):
        storage = home / name / "jgt-shell"
        storage.mkdir(mode=0o700, parents=True)
        env[f"XDG_{name.upper()}_HOME" if name != "runtime" else "XDG_RUNTIME_DIR"] = str(storage.parent)
    config = home / "config/jgt-shell"
    state = home / "state/jgt-shell"
    (config / "config.json").write_text(json.dumps({
        "schemaVersion": 1,
        "wallpaper": {"path": "/tmp/MARKER-wallpaper"},
        "dock": {"pinnedApps": ["MARKER-pinned.desktop", "auto"], "enabled": True, "iconSize": 40},
        "graphics": {"eglVendor": "auto"},
        "bar": {"widgetOrder": ["clock", "MARKER-widget"]},
        "accessibility": {"reduceMotion": True},
        "MARKER-unknown-key": {"extra": "MARKER-unknown-value"},
        "monitors": {"MARKER-monitor-key": {"bar": {"position": "top"},
                                            "wallpaper": {"path": "MARKER-relative-path"}}},
    }))
    (config / "MARKER-unrelated-file.json").write_text('"MARKER-unrelated-content"')
    (state / "clipboard.json").write_text('"MARKER-clipboard"')
    (state / "startup.json").write_text(json.dumps({
        "schema": "jgt.startup.v1", "consecutiveFailures": 3, "safeMode": True,
        "phase": "starting", "mode": "safe", "lastStart": "2026-01-02T03:04:05Z",
        "detail": "MARKER-startup",
    }))
    (state / "recovery.jsonl").write_text("".join(
        json.dumps({"schema": "jgt.recovery.v1", "code": "JGT-SUP-003", "seq": seq,
                    "result": "succeeded", "detail": "MARKER-recovery"}) + "\n"
        for seq in range(60)
    ))
    marker = state / "crash-marker"
    marker.write_bytes(struct.pack("=qii", 0, 0, 11))
    marker.chmod(0o600)
    (state / "logs").mkdir(mode=0o700)
    log = state / "logs/shell.jsonl"
    record = {"seq": 1, "ts_wall": 1000, "ts_mono": 100, "level": "WARN", "module": "graphics",
              "code": "JGT-REPORT-001", "op": "render", "msg": "MARKER-log-msg",
              "unrelated": "MARKER-log-key", "fields": {"count": 2, "app_id": "MARKER-log-field"}}
    canonical = dict(record, seq=2, msg="Local support bundle created")
    log.write_text(json.dumps(record) + "\ninvalid\n" + json.dumps(canonical) + "\n")
    log.chmod(0o600)

    def invoke(*args, expected=0):
        result = subprocess.run([jgtctl, "report", "create", *args], env=env, cwd=root,
                                capture_output=True, text=True, timeout=12)
        assert result.returncode == expected, (args, result.returncode, result.stdout, result.stderr)
        return result

    assert "Unredacted bundles are not supported" in invoke(expected=64).stderr
    result = invoke("--redact")
    assert "Review the files before sharing. Nothing was uploaded." in result.stdout
    assert "~/state/" in result.stdout and "MARKER-home" not in result.stdout
    directory, = (state / "reports").iterdir()
    assert re.fullmatch(r"jgt-report-\d{8}T\d{6}Z", directory.name)
    manifest = verify_bundle(directory)
    sanitized = json.loads((directory / "config.sanitized.json").read_text())
    assert sanitized["wallpaper"]["path"] == "<redacted:path>"
    assert sanitized["dock"]["pinnedApps"] == ["<redacted:string>"] * 2
    assert sanitized["dock"]["enabled"] and sanitized["dock"]["iconSize"] == 40
    assert sanitized["graphics"]["eglVendor"] == "auto"
    assert sanitized["bar"]["widgetOrder"] == ["clock", "<redacted:string>"]
    assert sanitized["accessibility"]["reduceMotion"] is True
    assert sanitized["monitors"] == {"monitor-1": {"bar": {"position": "top"},
                                                  "wallpaper": {"path": "<redacted:path>"}}}
    assert json.loads((directory / "system.json").read_text())["waylandDisplayPresent"]
    assert "probe" not in json.loads((directory / "graphics.json").read_text())
    recovery = json.loads((directory / "recovery.json").read_text())
    assert recovery["startup"]["safeMode"] is True
    assert [entry["seq"] for entry in recovery["history"]["records"]] == list(range(10, 60))
    assert recovery["crashMarker"] == {"present": True, "signal": 11}
    assert json.loads((directory / "crash.json").read_text())["coredumps"] == [
        {"timestamp": row["time"], "signal": 11, "executable": "jgt-shell"}
    ]
    logs = [json.loads(line) for line in (directory / "logs.jsonl").read_text().splitlines()]
    assert len(logs) == 2 and "msg" not in logs[0] and logs[0]["fields"] == {"count": 2}
    assert logs[0]["ts_mono"] == 100 and logs[1]["msg"] == "Local support bundle created"
    assert any(item["reason"] == "invalid lines" and item["count"] == 1 for item in manifest["skipped"])
    assert any(item["reason"] == "fields outside allowlist" and item["count"] == 5
               for item in manifest["skipped"])
    assert manifest["logSource"] == "state-files"
    assert any(item["item"] == "coredumpctl summary" and item["count"] == 3 for item in manifest["skipped"])
    summary = (directory / "REPORT.md").read_text()
    for section in ("Build", "System", "Graphics", "Module health", "Recent error codes by count",
                    "Recovery history", "Included", "Excluded", "Residual privacy risks"):
        assert f"## {section}\n" in summary, section
    assert "Inspect the files before sharing." in summary

    bad_parent = root / "symlink"
    bad_parent.symlink_to(home, target_is_directory=True)
    invoke("--redact", "--output", str(bad_parent / "state" / "rejected"), expected=2)
    assert not (home / "state/rejected").exists()
    invoke("--redact", "--output", str(directory), expected=2)
    invoke("--redact", "--output", "missing/inner", expected=2)
    leaf = root / "leaf"
    leaf.symlink_to(root / "missing", target_is_directory=True)
    invoke("--redact", "--output", str(leaf), expected=2)
    # A parent that other accounts can write to, without the sticky bit, allows the new report
    # directory to be swapped before it is opened. Group-writable and world-writable are refused.
    shared = root / "shared"
    shared.mkdir(mode=0o700)
    for mode in (0o770, 0o777):
        shared.chmod(mode)
        refused = invoke("--redact", "--output", str(shared / "rejected"), expected=2)
        assert refused.stderr.startswith("JGT-REPORT-003 "), refused.stderr
        assert not (shared / "rejected").exists()
    shared.chmod(0o1777)
    invoke("--redact", "--output", str(shared / "sticky"))
    verify_bundle(shared / "sticky")
    shared.chmod(0o700)

    with log.open("wb") as stream:
        line = (json.dumps(canonical) + "\n").encode()
        stream.write(line * ((5 * 1024 * 1024 + len(line) - 1) // len(line)))
    coredump_stub("print('x' * (64 * 1024 + 1))\n")
    bounded = root / "bounded"
    invoke("--redact", "--output", "bounded")
    manifest = verify_bundle(bounded)
    exported = (bounded / "logs.jsonl").read_bytes()
    assert 0 < exported.count(b"\n") <= 2000 and len(exported) <= 2 * 1024 * 1024
    assert any(item["item"] == "logs.jsonl" and item["reason"] == "collection limit"
               for item in manifest["skipped"])
    assert any(item["item"] == "coredumpctl summary" and item["reason"] == "byte limit"
               for item in manifest["skipped"])

    coredump_stub("import time\ntime.sleep(10)\n")
    timed = root / "timed"
    invoke("--redact", "--output", str(timed))
    manifest = verify_bundle(timed)
    assert any(item["item"] == "coredumpctl summary" and item["reason"] == "deadline"
               for item in manifest["skipped"])


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="jgt-report-test-") as directory:
        run_test(os.path.abspath(sys.argv[1]), Path(directory))
