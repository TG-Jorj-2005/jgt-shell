import json, os, subprocess, sys, time
from pathlib import Path
def q(r): return json.loads(subprocess.check_output(["niri","msg","--json",r], text=True, timeout=5))
def focus(): return [(w["app_id"], w["is_focused"], w["workspace_id"]) for w in q("windows")], q("focused-window")
time.sleep(3)
print("before shell:", focus())
cfg = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell"; cfg.mkdir(mode=0o700, exist_ok=True)
(cfg / "config.json").write_text(json.dumps({"schemaVersion": 1, "bar": {"position": sys.argv[2]}}))
p = subprocess.Popen([sys.argv[1]], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(4)
print("after shell:", focus())
try:
    print("layers:", [(l.get("namespace"), l.get("layer"), l.get("keyboard_interactivity")) for l in q("layers")])
except Exception as e: print("layers n/a", e)
p.terminate(); p.wait(10)
time.sleep(1)
print("after exit:", focus())
