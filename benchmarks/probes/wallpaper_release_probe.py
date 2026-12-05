"""A-1 observation (ADR-0014): does niri release a full-size wallpaper shm buffer early?

Run inside the private fixture:
  tests/integration/niri_real/run.sh -- python3 -I <this file> build/release/apps/shell/jgt-shell
Writes an opaque PNG into the fixture's private data directory, points wallpaper.path at it,
then samples the shell's release counters, shell memory and the fixture niri's memory while
idle, after workspace switches, after toggling the overview (niri repaints the background) and
after an output scale change (a reconfigure that rebuilds the buffer). The fixture niri is found
by the private NIRI_SOCKET it listens on, so the live session's niri is never selected.
"""

import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import time
import zlib

WIDTH, HEIGHT = 1920, 1080


def png(path):
    rows = bytearray()
    for y in range(HEIGHT):
        rows.append(0)
        shade = 40 + y * 120 // HEIGHT
        rows.extend(bytes((shade, 60, 200 - shade)) * WIDTH)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", WIDTH, HEIGHT, 8, 2, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                     chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b""))


def read_exact(peer, size):
    data = b""
    while len(data) < size:
        part = peer.recv(size - len(data))
        if not part:
            raise ConnectionError("shell closed IPC")
        data += part
    return data


def status(runtime):
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as peer:
        peer.settimeout(5)
        peer.connect(str(runtime / "jgt-shell/ipc.sock"))
        for request_id, name, params in ((1, "hello", {"min": 1, "max": 1}), (2, "status", {})):
            data = json.dumps({"id": request_id, "method": name, "params": params}).encode()
            peer.sendall(len(data).to_bytes(4, "little") + data)
            reply = json.loads(read_exact(peer, int.from_bytes(read_exact(peer, 4), "little")))
    return reply["result"]


def rollup(pid):
    values = {}
    with open(f"/proc/{pid}/smaps_rollup") as handle:
        for line in handle:
            parts = line.split()
            if len(parts) >= 3 and parts[-1] == "kB":
                values[parts[0].rstrip(":")] = int(parts[1])
    return values


def fixture_niri_pid():
    """PID of the niri process listening on this fixture's private NIRI_SOCKET."""
    path = os.environ["NIRI_SOCKET"]
    inodes = set()
    with open("/proc/net/unix") as table:
        next(table)
        for line in table:
            fields = line.split()
            if len(fields) >= 8 and fields[7] == path:
                inodes.add(fields[6])
    for entry in Path("/proc").iterdir():
        if not entry.name.isdecimal():
            continue
        try:
            if (entry / "comm").read_text().strip() != "niri":
                continue
            for fd in (entry / "fd").iterdir():
                link = os.readlink(fd)
                if link.startswith("socket:[") and link[8:-1] in inodes:
                    return int(entry.name)
        except OSError:
            continue
    raise SystemExit("fixture niri not found")


def niri(*args):
    subprocess.run(["niri", "msg", "action", *args], check=True, timeout=5,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def niri_output(*args):
    subprocess.run(["niri", "msg", "output", *args], check=True, timeout=5,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def sample(label, runtime, pid, start, niri_pid):
    item = status(runtime)
    memory = item["memory_attribution"]
    details = [(o["name"], o.get("wallpaper_state"), o.get("wallpaper_size")) for o in item["output_details"]]
    r = rollup(pid)
    n = rollup(niri_pid)
    print(json.dumps({
        "t_s": round(time.monotonic() - start, 1), "label": label, "outputs": details,
        "released": item["wallpaper_buffer_released"], "retained": item["wallpaper_buffers_retained"],
        "awaiting_release": item["wallpaper_buffers_awaiting_release"], "rebuilds": item["wallpaper_rebuilds"],
        "wallpaper_shm_bytes": memory["wallpaper_shm_bytes"], "ledger_used": memory["image_ledger_used_bytes"],
        "shell_pss_anon_kib": r.get("Pss_Anon"), "shell_rss_kib": r["Rss"],
        "shell_shmem_kib": r.get("Pss_Shmem"), "niri_pss_kib": n["Pss"],
        "niri_pss_anon_kib": n.get("Pss_Anon"), "niri_pss_shmem_kib": n.get("Pss_Shmem"),
        "mallinfo2_bytes": memory.get("mallinfo2_bytes"), "texture_cache_bytes": memory.get("texture_cache_bytes"),
        "malloc_trim_calls": item["render"].get("malloc_trim_calls"),
        "last_malloc_trim": item["render"].get("last_malloc_trim")}), flush=True)


def main():
    shell = sys.argv[1]
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    if not str(runtime).startswith("/tmp/jgt-parity-"):
        raise SystemExit("run inside the private fixture")
    data = Path(os.environ["XDG_DATA_HOME"])
    data.mkdir(mode=0o700, parents=True, exist_ok=True)
    image = data / "a1-wallpaper.png"
    png(image)
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell"
    config.mkdir(mode=0o700, parents=True, exist_ok=True)
    (config / "config.json").write_text(json.dumps({
        "schemaVersion": 1, "profiles": {"graphics": {"mode": "lite"}},
        "wallpaper": {"path": str(image)}, "bar": {"showSeconds": False}}))
    niri_pid = fixture_niri_pid()
    output = json.loads(subprocess.check_output(["niri", "msg", "--json", "outputs"], text=True, timeout=5))
    output_name = next(iter(output))
    env = dict(os.environ)
    env.pop("__EGL_VENDOR_LIBRARY_FILENAMES", None)
    process = subprocess.Popen([shell], env=env, stdin=subprocess.DEVNULL,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    start = time.monotonic()
    try:
        for seconds in (3, 10, 30, 60):
            time.sleep(max(0.0, seconds - (time.monotonic() - start)))
            sample(f"idle {seconds} s", runtime, process.pid, start, niri_pid)
        for index in range(10):
            niri("focus-workspace", str(2 - index % 2))
            time.sleep(0.25)
        niri("focus-workspace", "1")
        time.sleep(2)
        sample("after 10 workspace switches", runtime, process.pid, start, niri_pid)
        for _ in range(2):
            niri("toggle-overview")
            time.sleep(1.5)
        sample("after overview open and close", runtime, process.pid, start, niri_pid)
        time.sleep(20)
        sample("idle 20 s later", runtime, process.pid, start, niri_pid)
        niri_output(output_name, "scale", "1.5")
        time.sleep(3)
        sample("after scale 1.5 (reconfigure)", runtime, process.pid, start, niri_pid)
        niri_output(output_name, "scale", "1")
        time.sleep(3)
        sample("after scale 1 (reconfigure)", runtime, process.pid, start, niri_pid)
        time.sleep(20)
        sample("idle 20 s after reconfigure", runtime, process.pid, start, niri_pid)
        if process.poll() is not None:
            raise SystemExit(f"shell exited with {process.returncode}")
    finally:
        process.terminate()
        process.wait(timeout=10)


if __name__ == "__main__":
    main()
