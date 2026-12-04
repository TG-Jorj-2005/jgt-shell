import json, sys
d = json.load(sys.stdin)
for name, o in d.items():
    modes = o.get("modes", [])
    cm = o.get("current_mode")
    cur = modes[cm] if cm is not None and cm < len(modes) else None
    lg = o.get("logical") or {}
    curs = "%dx%d@%.3f" % (cur["width"], cur["height"], cur["refresh_rate"] / 1000) if cur else None
    print(name, "|", o.get("make"), o.get("model"), "| phys_mm", o.get("physical_size"),
          "| current", curs, "| modes", len(modes), "| scale", lg.get("scale"),
          "| logical %sx%s" % (lg.get("width"), lg.get("height")), "| transform", lg.get("transform"),
          "| vrr_supported", o.get("vrr_supported"), "vrr_enabled", o.get("vrr_enabled"))
    if cur:
        rr = sorted({round(m["refresh_rate"] / 1000, 2) for m in modes
                     if (m["width"], m["height"]) == (cur["width"], cur["height"])})
        print("   refresh rates at current res:", rr)
