"""Memory sensitivity probe: JGT idle memory with a cold vs warm Mesa shader cache.

Run inside the private fixture:
  tests/integration/niri_real/run.sh -- python3 -I <this file> build/release/apps/shell/jgt-shell
Each start reuses the fixture's private XDG_CACHE_HOME, so start 1 compiles GLSL cold
and later starts can hit Mesa's on-disk shader cache. Nothing outside the fixture is touched.
"""

import os
from pathlib import Path
import subprocess
import sys
import time

SETTLE_S = 40


def rollup(pid):
    values = {}
    with open(f"/proc/{pid}/smaps_rollup") as handle:
        for line in handle:
            parts = line.split()
            if len(parts) >= 3 and parts[-1] == "kB":
                values[parts[0].rstrip(":")] = int(parts[1])
    return values


def cache_bytes(root):
    return sum(path.stat().st_size for path in root.rglob("*") if path.is_file()) if root.exists() else 0


def main():
    shell = sys.argv[1]
    for name in ("XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR", "NIRI_SOCKET", "WAYLAND_DISPLAY"):
        if name not in os.environ:
            raise SystemExit(f"missing {name}; run inside the private fixture")
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    cache = Path(os.environ["XDG_CACHE_HOME"])
    if not str(runtime).startswith("/tmp/jgt-parity-") or not str(cache).startswith(str(runtime)):
        raise SystemExit("refusing to run outside the private fixture")
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell"
    config.mkdir(mode=0o700, parents=True, exist_ok=True)
    (config / "config.json").write_text(
        '{"schemaVersion":1,"profiles":{"graphics":{"mode":"lite"}},"graphics":{"eglVendor":"auto"}}')
    env = dict(os.environ)
    env.pop("__EGL_VENDOR_LIBRARY_FILENAMES", None)
    print("start label   rss_kib pss_kib pss_anon_kib anon_kib private_dirty_kib cache_bytes")
    for index, label in enumerate(("cold", "warm", "warm"), 1):
        before = cache_bytes(cache)
        process = subprocess.Popen([shell], env=env, stdin=subprocess.DEVNULL,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            time.sleep(SETTLE_S)
            if process.poll() is not None:
                raise SystemExit(f"shell exited early with {process.returncode}")
            r = rollup(process.pid)
        finally:
            process.terminate()
            process.wait(timeout=10)
        print(f"{index:5} {label:5} {r['Rss']:9} {r['Pss']:7} {r.get('Pss_Anon', -1):12} {r['Anonymous']:8} "
              f"{r['Private_Dirty']:17} {before}->{cache_bytes(cache)}")


if __name__ == "__main__":
    main()
