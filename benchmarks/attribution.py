"""Privacy-filtered Linux procfs attribution for a benchmark target."""

import os
from pathlib import Path
import re
import stat


MAP_HEADER = re.compile(r"^[0-9a-f]+-[0-9a-f]+\s+[-r][-w][-x][ps]\s+"
                        r"[0-9a-f]+\s+[0-9a-f]+:[0-9a-f]+\s+\d+(?:\s+(.*))?$")
MAPPING_IDENTITY = re.compile(r"^[0-9a-f]+-[0-9a-f]+\s+\S+\s+\S+\s+"
                              r"([0-9a-f]+):([0-9a-f]+)\s+(\d+)(?:\s+(.*))?$")
MAP_FIELD = re.compile(r"^([A-Za-z_]+):\s+(\d+) kB$")
MEMORY_FIELDS = {"rss": "Rss", "pss": "Pss", "private": "Private",
                 "anonymous": "Anonymous", "swap": "Swap"}
CATEGORIES = ("heap_anon", "stacks", "gl_egl", "drm_gpu_buffers", "wayland_shm",
              "text_fonts", "image_svg", "qt", "glib", "c_cpp_runtime", "executable", "other")
DRIVER_LIBRARY = re.compile(
    r"^(?:lib(?:EGL_mesa|EGL_nvidia|nvidia-[\w-]+|gallium(?:-[\w.-]+)?|LLVM(?:-[\w.-]+)?)"
    r"|(?:lib)?(?:iris|i915)(?:_dri)?|[\w]+_dri)\.so(?:\..*)?$"
)
GL_LIBRARY = re.compile(r"^lib(?:EGL|GLES\w*|glapi|GL|GLX[\w_]*|GLdispatch|OpenGL|"
                        r"gbm|drm(?:_\w+)?)\.so(?:\..*)?$")
RUNTIME_LIBRARY = re.compile(r"^(?:ld-(?:linux[^.]*|musl[^.]*)|lib(?:c|m|mvec|dl|rt|pthread|resolv|"
                             r"stdc\+\+|c\+\+(?:abi)?|gcc_s|unwind|atomic))\.so(?:\..*)?$")
FONT_EXTENSIONS = (".ttf", ".otf", ".ttc", ".pcf", ".pcf.gz")
TEXT_LIBRARIES = ("libpango", "libharfbuzz", "libfreetype", "libfontconfig", "libcairo",
                  "libfribidi", "libgraphite", "libpng")
IMAGE_LIBRARIES = ("librsvg", "liblunasvg", "libplutovg", "libjpeg", "libwebp", "libgdk_pixbuf",
                   "libgdk-pixbuf")
GLIB_LIBRARIES = ("libglib-", "libgio-", "libgobject-", "libgmodule-", "libgthread-")
DRM_MEMORY = re.compile(r"^drm-(?:total|resident|shared)-[a-zA-Z0-9_-]+$")
DRM_VALUE = re.compile(r"^(\d+)(?:\s+(B|KiB|MiB|GiB))?$")
BYTE_UNITS = {None: 1, "B": 1, "KiB": 1 << 10, "MiB": 1 << 20, "GiB": 1 << 30}
PCI_ADDRESS = re.compile(r"(?<![\da-f])(?:[\da-f]{4,8}:)?[\da-f]{2}:[\da-f]{2}\.[0-7](?![\da-f])",
                         re.IGNORECASE)
HARDWARE_ID = re.compile(r"\b(?:0x[0-9a-f]+|(?:uuid|serial(?: number)?)\s*[:=]\s*[\w-]+)",
                         re.IGNORECASE)
QML_GL_FIELDS = re.compile(r"(?:^|\s)GL_(VENDOR|RENDERER|VERSION)\s*[:=]\s*(.+)$")
QML_GL_COMBINED = re.compile(r"\bOpenGL VENDOR:\s*(.+?)\s+RENDERER:\s*(.+?)\s+VERSION:\s*(.+)$")
GL_KEYS = ("gl_vendor", "gl_renderer", "gl_version")
SOFTWARE_NAMES = ("llvmpipe", "softpipe", "swrast", "swiftshader", "software rasterizer")


def redact_home(value):
    prefix = str(Path.home()).rstrip("/") + "/"
    return value.replace(prefix, "~/") if prefix != "/" else value


def graphics_text(value):
    return HARDWARE_ID.sub("<redacted>", PCI_ADDRESS.sub("<redacted>", redact_home(value.strip())))[:256]


def qml_gl_fields(line):
    if match := QML_GL_COMBINED.search(line):
        return {key: graphics_text(value) for key, value in zip(GL_KEYS, match.groups())}
    if match := QML_GL_FIELDS.search(line):
        return {f"gl_{match[1].lower()}": graphics_text(match[2])}
    return {}


def mapping_category(path, executable):
    name = Path(path).name
    lower = path.lower()
    if path == executable:
        return "executable"
    if path.startswith("[stack") or lower.startswith(("[anon: stack", "[anon:stack")):
        return "stacks"
    if not path or path == "[heap]" or path.startswith("[anon:"):
        return "heap_anon"
    if lower.startswith(("/dev/dri/", "/dev/nvidia")) or "dmabuf" in lower:
        return "drm_gpu_buffers"
    if lower.startswith(("/memfd:", "/dev/shm/")) and any(
        name in lower for name in ("wayland-shm", "wl_shm", "wayland-shared", "weston-shared")
    ):
        return "wayland_shm"
    if re.match(r"^/memfd:(?:gbm|dma-buf|gpu|drm|mesa|amdgpu|i915|iris)(?:[\s_-]|$)", lower):
        return "drm_gpu_buffers"
    if DRIVER_LIBRARY.fullmatch(name) or GL_LIBRARY.fullmatch(name):
        return "gl_egl"
    if name.startswith(TEXT_LIBRARIES) or lower.endswith(FONT_EXTENSIONS) or (
        "/fontconfig/" in lower and ".cache-" in name
    ):
        return "text_fonts"
    if name.startswith(IMAGE_LIBRARIES):
        return "image_svg"
    if name.startswith("libQt6") or lower.endswith((".qmlc", ".jsc")) or "/qmlcache/" in lower:
        return "qt"
    if name.startswith(GLIB_LIBRARIES):
        return "glib"
    if RUNTIME_LIBRARY.fullmatch(name):
        return "c_cpp_runtime"
    return "other"


def mapping_name(path, category):
    if path.startswith(("[anon:", "[anon_shmem:")) or not path:
        return f"[{category}]"
    if path.startswith(("/dev/dri/", "/dev/nvidia", "/dev/shm/", "/memfd:", "anon_inode:")):
        return f"[{category}]"
    return graphics_text(Path(path).name)


def parse_smaps(lines, executable):
    rows = []
    path, fields = None, {}

    def finish_mapping():
        if path is None:
            return
        if not all(name in fields for name in ("Rss", "Pss", "Private_Clean", "Private_Dirty", "Anonymous", "Swap")):
            raise ValueError("incomplete memory fields in /proc smaps")
        fields["Private"] = fields["Private_Clean"] + fields["Private_Dirty"]
        category = mapping_category(path, executable)
        rows.append({"mapping": mapping_name(path, category), "category": category,
                     **{f"{key}_kib": fields[field] for key, field in MEMORY_FIELDS.items()}})

    for line in lines:
        if match := MAP_HEADER.fullmatch(line.rstrip("\n")):
            finish_mapping()
            path, fields = (match[1] or "").removesuffix(" (deleted)"), {}
        elif match := MAP_FIELD.fullmatch(line.rstrip("\n")):
            fields[match[1]] = int(match[2])
    finish_mapping()
    if not rows:
        raise ValueError("no mappings in /proc smaps")

    totals = {category: {f"{field}_kib": 0 for field in MEMORY_FIELDS} for category in CATEGORIES}
    for row in rows:
        category = totals[row["category"]]
        for field in category:
            category[field] += row[field]
    return {"categories": totals, "top_25_by_pss": sorted(rows, key=lambda row: -row["pss_kib"])[:25]}


def private_memory(lines, is_regular):
    """Partition smaps private pages once per VMA, independent of RSS and PSS."""
    excluded = included = 0
    identity, private = None, {}

    def finish():
        nonlocal excluded, included
        if identity is None:
            return
        if private.keys() != {"Private_Clean", "Private_Dirty"}:
            raise ValueError("incomplete private memory fields in /proc smaps")
        clean = private["Private_Clean"]
        included += private["Private_Dirty"]
        if clean:
            if is_regular(*identity):
                excluded += clean
            else:
                included += clean

    for line in lines:
        if match := MAPPING_IDENTITY.fullmatch(line.rstrip("\n")):
            finish()
            major, minor, inode, path = match.groups()
            identity = (int(major, 16), int(minor, 16), int(inode), path or "")
            private = {}
        elif line.startswith(("Private_Clean:", "Private_Dirty:")):
            if match := MAP_FIELD.fullmatch(line.rstrip("\n")):
                private[match[1]] = int(match[2])
    finish()
    if identity is None:
        raise ValueError("no mappings in /proc smaps")
    return {"private_excluding_clean_file_kib": included, "private_clean_file_kib": excluded}


def process_private_memory(process):
    shmem_devices = set()
    with (process / "mountinfo").open() as mounts:
        for line in mounts:
            mount, filesystem = line.split(" - ", 1)
            if filesystem.split()[0] in ("tmpfs", "ramfs", "devtmpfs"):
                shmem_devices.add(tuple(map(int, mount.split()[2].split(":"))))
    cached = {}

    def is_regular(major, minor, inode, path):
        if not inode or not path.startswith("/") or path.startswith(
            ("/memfd:", "/SYSV", "/dev/zero", "/dev/shm/", "/dev/hugepages/")
        ) or (major, minor) in shmem_devices:
            return False
        identity = (major, minor, inode)
        if identity not in cached:
            absolute = (process / "root") / path.removesuffix(" (deleted)").replace(r"\012", "\n")[1:]
            try:
                info = absolute.stat()
                matches = (os.major(info.st_dev), os.minor(info.st_dev), info.st_ino) == identity
                cached[identity] = stat.S_ISREG(info.st_mode) if matches else not path.startswith("/dev/")
            except OSError:
                # Deleted or inaccessible mappings retain a kernel pathname and inode.
                cached[identity] = not path.startswith("/dev/")
        return cached[identity]

    with (process / "smaps").open(encoding="utf-8", errors="surrogateescape") as mappings:
        return private_memory(mappings, is_regular)


def parse_maps(lines):
    libraries = set()
    found = False
    for line in lines:
        if match := MAP_HEADER.fullmatch(line.rstrip("\n")):
            found = True
            name = Path((match[1] or "").removesuffix(" (deleted)")).name
            if DRIVER_LIBRARY.fullmatch(name) or GL_LIBRARY.fullmatch(name):
                libraries.add(graphics_text(name))
    if not found:
        raise ValueError("no mappings in /proc maps")
    return sorted(libraries)


def parse_drm_fdinfo(raw):
    fields = dict(line.split(":", 1) for line in raw.splitlines() if ":" in line)
    driver = fields.get("drm-driver", "").strip()
    if not re.fullmatch(r"[a-zA-Z][a-zA-Z0-9_-]{0,31}", driver):
        driver = None
    memory = {}
    for field, value in fields.items():
        if DRM_MEMORY.fullmatch(field) and (match := DRM_VALUE.fullmatch(value.strip())):
            memory[field] = int(match[1]) * BYTE_UNITS[match[2]]
    return driver, memory


def process_graphics_fds(process):
    drm_fds, by_driver, clients = [], {}, set()
    nvidia_fds = 0
    for fd in sorted((process / "fd").iterdir(), key=lambda fd: int(fd.name)):
        try:
            target = os.readlink(fd)
            if target.startswith("/dev/nvidia"):
                nvidia_fds += 1
            if not target.startswith("/dev/dri/"):
                continue
            raw = (process / "fdinfo" / fd.name).read_text(errors="replace")
            device = fd.stat().st_rdev
        except FileNotFoundError:
            continue  # Closed while enumerating.
        driver, memory = parse_drm_fdinfo(raw)
        drm_fds.append({"fd": int(fd.name), "drm_driver": driver, "memory_bytes": memory})
        if driver is None:
            continue
        # A dup() of the same fd reports identical accounting. Keep identifiers
        # internal and fall back to per-fd accounting when a client ID is absent.
        client = re.search(r"^drm-client-id:\s*(\d+)$", raw, re.MULTILINE)
        identity = (device, client[1]) if client else (device, fd.name, None)
        if identity not in clients:
            clients.add(identity)
            aggregate = by_driver.setdefault(driver, {})
            for key, value in memory.items():
                aggregate[key] = aggregate.get(key, 0) + value
    return {"drm_fds": drm_fds, "drm_memory_by_driver_bytes": by_driver, "nvidia_fd_count": nvidia_fds}


def validate_process_binary(process, binary):
    # Check the inode behind the running image, including a binary replaced
    # between verification and exec. Never export procfs link targets or IDs.
    running, expected = (process / "exe").stat(), binary.stat()
    if not stat.S_ISREG(running.st_mode) or not os.path.samestat(running, expected):
        raise ValueError("running target does not match the verified executable")
