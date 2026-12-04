import sys, re, collections, datetime
pid = sys.argv[1]
groups = collections.OrderedDict([
    ("NVIDIA EGL/GL vendor libs", re.compile(r"/libnvidia-|/libEGL_nvidia|/libGLX_nvidia")),
    ("libLLVM", re.compile(r"/libLLVM")),
    ("libgallium (Mesa)", re.compile(r"/libgallium")),
    ("other Mesa/glvnd/EGL/GL", re.compile(r"/(libEGL|libGLES|libGL|libglapi|libgbm|libdrm|libvulkan|dri/)")),
    ("Qt6", re.compile(r"/libQt6")),
    ("quickshell binary", re.compile(r"/quickshell$|/qs$")),
    ("ICU", re.compile(r"/libicu")),
    ("fonts (*.ttf/*.otf/*.ttc)", re.compile(r"\.(ttf|otf|ttc|woff2?)$", re.I)),
    ("other file-backed", re.compile(r"^/")),
    ("anonymous/heap/stack", re.compile(r".*")),
])
acc = {g: [0, 0] for g in groups}
cur = None
for line in open(f"/proc/{pid}/smaps"):
    parts = line.split()
    if re.match(r"^[0-9a-f]+-[0-9a-f]+ ", line):
        path = parts[5] if len(parts) > 5 else "[anon]"
        cur = next(g for g, rx in groups.items() if rx.search(path))
    elif parts[0] == "Rss:":
        acc[cur][0] += int(parts[1])
    elif parts[0] == "Pss:":
        acc[cur][1] += int(parts[1])
print(f"# captured {datetime.datetime.now().isoformat(timespec='seconds')}; /proc/<qs>/smaps grouped by mapping path; MiB")
tr = sum(v[0] for v in acc.values()); tp = sum(v[1] for v in acc.values())
for g, (r, p) in acc.items():
    print(f"{g:32s} RSS {r/1024:7.1f}  PSS {p/1024:7.1f}")
print(f"{'TOTAL':32s} RSS {tr/1024:7.1f}  PSS {tp/1024:7.1f}")
