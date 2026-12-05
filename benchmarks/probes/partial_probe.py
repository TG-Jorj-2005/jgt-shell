"""Partial-redraw evaluation probe (ADR-0004, Phase 3 scope), run inside the private fixture:
  tests/integration/niri_real/run.sh -- python3 -I <this file> build/release/apps/shell/jgt-shell
ABBA blocks of render.partialRedraw off/on. Each run: start the shell, settle, then 40 niri
workspace switches 250 ms apart. Reports the shell's own exit statistics and DRM render-engine
time from its fdinfo during the switch window.
"""

import json
import os
from pathlib import Path
import subprocess
import sys
import time

SWITCHES = 40


def engine_ns(pid):
    total = 0
    for fd in Path(f"/proc/{pid}/fdinfo").iterdir():
        try:
            for line in fd.read_text().splitlines():
                if line.startswith("drm-engine-render:"):
                    value, unit = line.split()[1:3]
                    if unit == "ns":
                        total += int(value)
        except OSError:
            continue
    return total


def niri(*args):
    subprocess.run(["niri", "msg", "action", *args], check=True, timeout=5,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def run(shell, partial):
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell"
    config.mkdir(mode=0o700, parents=True, exist_ok=True)
    (config / "config.json").write_text(json.dumps({
        "schemaVersion": 1, "profiles": {"graphics": {"mode": "lite"}},
        "render": {"partialRedraw": partial}, "bar": {"showSeconds": False}}))
    env = dict(os.environ)
    env.pop("__EGL_VENDOR_LIBRARY_FILENAMES", None)
    process = subprocess.Popen([shell, "--stats-on-exit"], env=env, stdin=subprocess.DEVNULL,
                               stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    time.sleep(6)
    niri("focus-workspace", "1")
    time.sleep(1)
    before = engine_ns(process.pid)
    start = time.monotonic()
    for index in range(SWITCHES):
        niri("focus-workspace", str(2 - index % 2))
        time.sleep(0.25)
    time.sleep(0.5)
    gpu = engine_ns(process.pid) - before
    elapsed = time.monotonic() - start
    process.terminate()
    _, err = process.communicate(timeout=10)
    stats = None
    for line in err.splitlines():
        if line.startswith("{") and "frame_cpu_us" in line:
            stats = json.loads(line)
    if stats is None:
        raise SystemExit("no exit statistics")
    cpu = stats["frame_cpu_us"]
    return {"partial": partial, "frames": stats["frames_rendered"], "full": stats["full_frames"],
            "partial_frames": stats["partial_frames"], "repaired": round(stats["last_repaired_area_fraction"], 3),
            "cpu_p50_us": round(cpu["p50"]), "cpu_p95_us": round(cpu["p95"]),
            "gpu_render_ms": round(gpu / 1e6, 2), "gpu_us_per_switch": round(gpu / 1e3 / SWITCHES, 1),
            "window_s": round(elapsed, 1)}


def main():
    shell = sys.argv[1]
    runtime = os.environ.get("XDG_RUNTIME_DIR", "")
    if not runtime.startswith("/tmp/jgt-parity-"):
        raise SystemExit("run inside the private fixture")
    for partial in (False, True, True, False, False, True):
        print(json.dumps(run(shell, partial)), flush=True)


if __name__ == "__main__":
    main()
