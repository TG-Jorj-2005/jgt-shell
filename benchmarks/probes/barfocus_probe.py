import json, os, subprocess, sys, time
from pathlib import Path
shell, ctl = sys.argv[1], sys.argv[2]
def q(r): return json.loads(subprocess.check_output(["niri","msg","--json",r], text=True, timeout=5))
def fw():
    w = q("focused-window"); return w["app_id"] if w else None
def bk():
    s = json.loads(subprocess.check_output([ctl, "status"], text=True, timeout=5))
    return [o["bar_keyboard"] for o in s["output_details"]]
cfg = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell"; cfg.mkdir(mode=0o700, exist_ok=True)
(cfg / "config.json").write_text('{"schemaVersion":1}')
time.sleep(2)
print("before shell:", fw())
p = subprocess.Popen([shell], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(4)
print("after map:", fw(), bk())
r = subprocess.run([ctl, "bar", "focus"], capture_output=True, text=True, timeout=5)
print("bar focus rc:", r.returncode, r.stdout.strip()[:80])
time.sleep(1)
print("in keyboard mode:", fw(), bk())
r = subprocess.run([ctl, "bar", "focus", "no-such-output"], capture_output=True, text=True, timeout=5)
print("unknown output rc:", r.returncode, (r.stdout + r.stderr).strip()[:100])
time.sleep(10.5)
print("after 10 s idle:", fw(), bk())
p.terminate(); p.wait(10)
