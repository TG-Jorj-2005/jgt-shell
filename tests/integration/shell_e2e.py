"""Exercise the shell over private Sway, Wayland, niri and shell IPC sockets."""

import argparse
from array import array
from contextlib import ExitStack, closing, contextmanager
from datetime import datetime
import errno
import json
import os
from pathlib import Path
import re
import select
import shutil
import signal
import socket
import stat
import struct
import subprocess
import sys
import time
import zipfile
import zlib

from fake_niri import FakeNiri
import desktop_fixture


OUTPUT = "HEADLESS-1"
MONITOR_KEY = f"JGT|Benchmark fixture|{OUTPUT}"
EXPECTED_ACTIONS = [{"Action": {"FocusWorkspace": {"reference": {"Id": 2}}}}]


class Skip(Exception):
    pass


class ShellRequestError(AssertionError):
    pass


def private_socket(kind, path):
    try:
        sock = socket.socket(socket.AF_UNIX, kind)
        try:
            sock.bind(str(path))
        except OSError:
            sock.close()
            raise
        return sock
    except OSError as error:
        if error.errno in (errno.EPERM, errno.EACCES, errno.EAFNOSUPPORT, errno.EPROTONOSUPPORT):
            raise Skip(f"cannot bind a private Unix socket: {error.strerror}") from error
        raise


def read_exact(sock, size, deadline):
    data = bytearray()
    while len(data) < size:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("socket read deadline exceeded")
        sock.settimeout(remaining)
        chunk = sock.recv(size - len(data))
        if not chunk:
            raise RuntimeError("unexpected end of socket reply")
        data.extend(chunk)
    return data


def wayland_message(sender, opcode, payload=b""):
    return struct.pack("=II", sender, ((8 + len(payload)) << 16) | opcode) + payload


def wayland_events(sock, deadline):
    while True:
        sender, header = struct.unpack("=II", read_exact(sock, 8, deadline))
        size, opcode = header >> 16, header & 0xFFFF
        assert size >= 8 and size % 4 == 0, f"invalid Wayland message size: {size}"
        payload = read_exact(sock, size - 8, deadline)
        if sender == 1 and opcode == 0:  # wl_display.error
            raise RuntimeError(f"Wayland protocol error: {payload!r}")
        yield sender, opcode, payload


def wayland_globals(sock, path, timeout):
    sock.settimeout(timeout)
    sock.connect(str(path))
    registry, sync = 2, 3
    sock.sendall(wayland_message(1, 1, struct.pack("=I", registry)) +  # wl_display.get_registry
                 wayland_message(1, 0, struct.pack("=I", sync)))  # wl_display.sync
    globals_by_interface = {}
    for sender, opcode, payload in wayland_events(sock, time.monotonic() + timeout):
        if sender == sync:
            break
        if sender == registry and opcode == 0:  # wl_registry.global
            name, length = struct.unpack_from("=II", payload)
            interface = bytes(payload[8:8 + length])
            padded_length = length + (-length % 4)
            version, = struct.unpack_from("=I", payload, 8 + padded_length)
            globals_by_interface.setdefault(interface, []).append((name, version))
    return registry, globals_by_interface


def registry_bind(registry, interface, entry, object_id, version):
    name, advertised_version = entry
    assert advertised_version >= version, (interface, advertised_version, version)
    padded_interface = interface + b"\0" * (-len(interface) % 4)
    bind = struct.pack("=II", name, len(interface)) + padded_interface + struct.pack("=II", version, object_id)
    return wayland_message(registry, 0, bind)


def bind_global(registry, globals_by_interface, interface, object_id, version=1):
    interface += b"\0"
    entries = globals_by_interface.get(interface, [])
    assert len(entries) == 1, (interface, entries)
    return registry_bind(registry, interface, entries[0], object_id, version)


def enable_virtual_pointer(sock, path, timeout):
    """Give Sway's empty headless seat the pointer capability for its IPC commands."""
    registry, globals_by_interface = wayland_globals(sock, path, timeout)
    manager, pointer = 4, 5
    sock.sendall(bind_global(registry, globals_by_interface, b"zwlr_virtual_pointer_manager_v1", manager) +
                 wayland_message(manager, 0, struct.pack("=II", 0, pointer)))  # create for the default seat


class OutputPointer:
    def __init__(self, sock, path, output, timeout):
        self.sock = sock
        registry, globals_by_interface = wayland_globals(sock, path, timeout)
        output_interface = b"wl_output\0"
        entries = globals_by_interface.get(output_interface, [])
        output_ids = range(4, 4 + len(entries))
        sync = output_ids.stop
        binds = b"".join(registry_bind(registry, output_interface, entry, object_id, 4)
                         for object_id, entry in zip(output_ids, entries))
        sock.sendall(binds + wayland_message(1, 0, struct.pack("=I", sync)))  # wl_display.sync

        target = None
        output_name = output.encode() + b"\0"
        for sender, opcode, payload in wayland_events(sock, time.monotonic() + timeout):
            if sender == sync:
                break
            if sender in output_ids and opcode == 4:  # wl_output.name (since v4)
                length, = struct.unpack_from("=I", payload)
                if payload[4:4 + length] == output_name:
                    target = sender
        assert target is not None, f"no wl_output named {output}"

        manager, self.object_id = sync + 1, sync + 2
        # create_virtual_pointer_with_output on the default seat
        sock.sendall(bind_global(registry, globals_by_interface, b"zwlr_virtual_pointer_manager_v1", manager, 2) +
                     wayland_message(manager, 2, struct.pack("=III", 0, target, self.object_id)))

    def click(self, x, y, width, height):
        self.move(x, y, width, height)
        now = time.monotonic_ns() // 1_000_000 & 0xFFFFFFFF
        frame = wayland_message(self.object_id, 4)
        button = 272  # BTN_LEFT
        press = wayland_message(self.object_id, 2, struct.pack("=III", now, button, 1))
        release = wayland_message(self.object_id, 2, struct.pack("=III", now, button, 0))
        self.sock.sendall(press + frame + release + frame)

    def move(self, x, y, width, height):
        now = time.monotonic_ns() // 1_000_000 & 0xFFFFFFFF
        motion = wayland_message(self.object_id, 1, struct.pack("=IIIII", now, x, y, width, height))
        self.sock.sendall(motion + wayland_message(self.object_id, 4))


class VirtualKeyboard:
    def __init__(self, sock, path, timeout):
        self.sock = sock
        registry, globals_by_interface = wayland_globals(sock, path, timeout)
        seat, manager, self.object_id = 4, 5, 6
        sock.sendall(bind_global(registry, globals_by_interface, b"wl_seat", seat) +
                     bind_global(registry, globals_by_interface, b"zwp_virtual_keyboard_manager_v1", manager) +
                     wayland_message(manager, 0, struct.pack("=II", seat, self.object_id)))
        # XKB keycodes are evdev keycodes plus eight.
        keymap = b"""xkb_keymap {
            xkb_keycodes { minimum = 8; maximum = 255; <ESC> = 9; <BKSP> = 22; <TAB> = 23; <AD03> = 26;
                           <AD04> = 27; <RTRN> = 36; <AB03> = 54;
                           <UP> = 111; <LEFT> = 113; <RGHT> = 114; <DOWN> = 116; };
            xkb_types { type "ONE_LEVEL" { modifiers = None; map[None] = Level1; }; };
            xkb_compatibility {};
            xkb_symbols { key <ESC> { [ Escape ] }; key <BKSP> { [ BackSpace ] }; key <TAB> { [ Tab ] };
                          key <AD03> { [ e ] }; key <AD04> { [ r ] }; key <RTRN> { [ Return ] };
                          key <AB03> { [ c ] }; key <UP> { [ Up ] }; key <LEFT> { [ Left ] };
                          key <RGHT> { [ Right ] }; key <DOWN> { [ Down ] }; };
        };\0"""
        with os.fdopen(os.memfd_create("jgt-e2e-keymap", os.MFD_CLOEXEC), "wb") as file:
            file.write(keymap)
            file.flush()
            message = wayland_message(self.object_id, 0, struct.pack("=II", 1, len(keymap)))
            written = sock.sendmsg([message], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array("i", [file.fileno()]))])
            if written != len(message):
                sock.sendall(message[written:])

    def tap(self, key):
        now = time.monotonic_ns() // 1_000_000 & 0xFFFFFFFF
        self.sock.sendall(b"".join(wayland_message(self.object_id, 1, struct.pack("=III", now, key, state))
                                  for state in (1, 0)))


def shell_request(runtime, timeout, method, params, *, expected_error=None):
    deadline = time.monotonic() + timeout
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as peer:
        peer.settimeout(timeout)
        peer.connect(str(runtime / "jgt-shell/ipc.sock"))
        for request_id, name, arguments in ((1, "hello", {"min": 1, "max": 1}), (2, method, params)):
            data = json.dumps({"id": request_id, "method": name, "params": arguments}).encode()
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError("shell IPC deadline exceeded")
            peer.settimeout(remaining)
            peer.sendall(len(data).to_bytes(4, "little") + data)
            size = int.from_bytes(read_exact(peer, 4, deadline), "little")
            assert 0 < size <= 1024 * 1024, f"invalid shell IPC frame length: {size}"
            reply = json.loads(read_exact(peer, size, deadline))
            assert reply["id"] == request_id, reply
            if request_id == 2 and expected_error:
                assert reply.get("error", {}).get("code") == expected_error, reply
                return
            if request_id == 2 and "error" in reply:
                assert "result" not in reply, reply
                raise ShellRequestError(reply["error"])
            assert "result" in reply, reply
    return reply["result"]


def shell_status(runtime, timeout):
    return shell_request(runtime, timeout, "status", {})


def running(process):
    assert process.poll() is None, f"shell exited early with code {process.returncode}"


def wait_for(check, description, timeout, process=None):
    deadline = time.monotonic() + timeout
    while (remaining := deadline - time.monotonic()) > 0:
        if process is not None:
            running(process)
        result = check(remaining)
        if result:
            return result
        time.sleep(min(0.05, max(0, deadline - time.monotonic())))
    raise AssertionError(f"timed out waiting for {description}")


def wait_status(runtime, process, predicate, description, timeout):
    last = None

    def check(remaining):
        nonlocal last
        try:
            last = shell_status(runtime, min(remaining, 1))
        except (FileNotFoundError, ConnectionRefusedError, TimeoutError):
            return None
        return last if predicate(last) else None

    try:
        return wait_for(check, description, timeout, process)
    except AssertionError as error:
        raise AssertionError(f"{error}\nlast status: {last}") from error


def wait_ready(notify, process, timeout):
    def check(remaining):
        notify.settimeout(min(0.1, remaining))
        try:
            return b"READY=1" in notify.recv(4096).splitlines()
        except TimeoutError:
            return False

    wait_for(check, "READY=1 on NOTIFY_SOCKET", timeout, process)


def runtime_paths():
    runtime = Path(os.environ["JGT_HEADLESS_SWAY_RUNTIME"])
    wayland = os.environ["WAYLAND_DISPLAY"]
    assert runtime.is_absolute() and runtime == Path(os.environ["XDG_RUNTIME_DIR"])
    assert runtime.stat().st_uid == os.getuid() and stat.S_IMODE(runtime.stat().st_mode) == 0o700
    assert wayland == Path(wayland).name and wayland.startswith("wayland-")
    assert (runtime / wayland).is_socket()
    for kind in ("CONFIG", "STATE", "CACHE", "DATA"):
        path = Path(os.environ[f"XDG_{kind}_HOME"])
        assert path.parent == runtime and path.is_dir() and not path.is_symlink()
    return runtime, runtime / wayland


class Sway:
    def __init__(self, path):
        self.path = path

    def request(self, *args):
        result = subprocess.run(["swaymsg", "-s", str(self.path), "-r", *args],
                                capture_output=True, text=True, timeout=5)
        assert result.returncode == 0, f"swaymsg {args}: {result.stdout} {result.stderr}"
        return json.loads(result.stdout)

    def command(self, *command):
        result = self.request("--", *command)
        assert result and all(item["success"] for item in result), (command, result)

    def outputs(self):
        return {item["name"]: item["rect"] for item in self.request("-t", "get_outputs")
                if item["active"]}

    def has_pointer(self):
        return self.has_capability(1)

    def has_capability(self, flag):
        return any(seat["name"] == "seat0" and seat["capabilities"] & flag
                   for seat in self.request("-t", "get_seats"))

    @contextmanager
    def press(self, x, y):
        self.command("seat", "seat0", "cursor", "set", str(x), str(y))
        self.command("seat", "seat0", "cursor", "press", "button1")
        try:
            yield
        finally:
            self.command("seat", "seat0", "cursor", "release", "button1")


def sway_socket(runtime):
    paths = [path for path in runtime.glob("sway-ipc.*.sock") if path.is_socket()]
    assert len(paths) <= 1, f"multiple Sway sockets in private runtime directory: {paths}"
    return paths[0] if paths else None


def outputs(status):
    details = {entry["name"]: entry for entry in status["output_details"]}
    assert status["outputs"] == len(details), status
    return details


def desktop_matches(status, count):
    output = outputs(status).get(OUTPUT)
    return (status["ready"] and status["compositor_available"]
            and status["niri"] == {"link": "ready", "workspaces": count, "windows": count,
                                   "overview_open": False, "casts_active": 0, "focused_output": OUTPUT}
            and output is not None and output["workspaces"] == count and output["dock_apps"] == count
            and output["surfaces"] == 3 and output["bar_frames"] > 0 and output["app_label_width"] > 0)


def popup_matches(status, opened):
    output = outputs(status)[OUTPUT]
    return output["popup_open"] is opened and output["surfaces"] == (4 if opened else 3)


def interact(sway, rect, fake, expect):
    status = expect(lambda item: desktop_matches(item, 2), "two workspace pills and two dock apps")
    assert fake.received_actions() == [], "unexpected action before clicking"
    # Default bar metrics put the second 32px pill at x=44..76.
    with sway.press(rect["x"] + 60, rect["y"] + 20):
        pass
    wait_for(lambda _: fake.received_actions(), "workspace action", 5)
    assert fake.received_actions() == EXPECTED_ACTIONS, fake.received_actions()

    x, y, width, height = outputs(status)[OUTPUT]["clock_bounds"]
    assert width > 0 and height > 0, "clock has no hit region"
    with sway.press(rect["x"] + int(x + width / 2), rect["y"] + int(y + height / 2)):
        expect(lambda item: popup_matches(item, True), "calendar popup to map")
    expect(lambda item: popup_matches(item, True), "calendar popup to stay open after release")
    with sway.press(rect["x"] + rect["width"] // 2, rect["y"] + rect["height"] // 2):
        pass
    expect(lambda item: popup_matches(item, False), "outside click to dismiss the calendar")


def rendered_outputs(status, names):
    details = outputs(status)
    return (status["ready"] and details.keys() == names
            and all(item["surfaces"] == 3 and item["bar_frames"] > 0 for item in details.values()))


def write_png(path, width, height):
    """Opaque RGB gradient PNG, written with the standard library only."""
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        rows.extend(bytes((40 + y * 120 // height, 60, 160 - y * 120 // height)) * width)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                     chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b""))


def pss_anon_kib(pid):
    with open(f"/proc/{pid}/smaps_rollup") as rollup:
        return next(int(line.split()[1]) for line in rollup if line.startswith("Pss_Anon:"))


def wallpaper_reconfigure(sway, process, expect):
    """A wallpaper rebuild must not leave its decode buffer behind as free heap.

    Before the fixed mmap threshold (apps/shell/main.cpp), glibc raised its threshold to the first
    freed decode buffer. The next decode then came from a worker arena whose freed top chunk
    malloc_trim does not release, so each reconfigure kept one decoded image (3.5 MiB at 1280x720)
    as free anonymous memory.
    """
    def settled(generation):
        def check(item):
            detail = outputs(item)[OUTPUT]
            return (item["wallpaper_rebuilds"] == generation and detail["wallpaper_state"] == "current"
                    and item["render"]["malloc_trim_calls"] > trims)
        return check

    trims = -1
    status = expect(settled(0), "image wallpaper on the original output")
    assert outputs(status)[OUTPUT]["wallpaper_size"] == [1280, 720], outputs(status)[OUTPUT]
    time.sleep(1)
    before = expect(lambda _: True, "status before the reconfigure")
    baseline = pss_anon_kib(process.pid), before["memory_attribution"]["mallinfo2_bytes"]["fordblks"]
    for generation, scale in ((1, "1.5"), (2, "1")):
        trims = expect(lambda _: True, "trim count before the scale change")["render"]["malloc_trim_calls"]
        sway.command("output", OUTPUT, "scale", scale)
        expect(settled(generation), f"wallpaper rebuilt at scale {scale} and memory trimmed")
    time.sleep(1)
    after = expect(lambda _: True, "status after two reconfigures")
    anon, free = pss_anon_kib(process.pid), after["memory_attribution"]["mallinfo2_bytes"]["fordblks"]
    # One retained 1280x720 decode buffer is 3600 KiB. Allow less than half of it as noise.
    assert anon - baseline[0] < 1536, f"Pss_Anon grew {anon - baseline[0]} KiB over two rebuilds"
    assert free - baseline[1] < 1536 * 1024, f"free heap grew {(free - baseline[1]) // 1024} KiB over two rebuilds"


def assert_settled_idle(expect, seconds=3.0):
    """Phase 2 exit: the settled idle frame counter does not increase without input."""
    time.sleep(1.0)  # Let focus, press and popup transitions finish.
    # The bar clock legitimately repaints once per minute; keep the window off that boundary.
    remaining = 60 - time.time() % 60
    if remaining < seconds + 1.0:
        time.sleep(remaining + 0.5)
    first = expect(lambda _: True, "status before the settled window")["render"]["frames_rendered"]
    time.sleep(seconds)
    last = expect(lambda _: True, "status after the settled window")["render"]["frames_rendered"]
    assert last == first, f"{last - first} frames rendered in a {seconds} s settled window"


def hotplug(sway, expect):
    before = expect(lambda item: rendered_outputs(item, {OUTPUT}), "original output before hotplug")
    sway.command("create_output")
    added = wait_for(lambda _: set(sway.outputs()) - {OUTPUT}, "new Sway output", 5)
    assert len(added) == 1 and next(iter(added)).startswith("HEADLESS-"), added
    both = expect(lambda item: rendered_outputs(item, {OUTPUT} | added), "surfaces on both headless outputs")
    memory = both["memory_attribution"]
    # ADR-0014: every retained wallpaper shm byte is charged to the aggregate image ledger.
    assert memory["image_ledger_used_bytes"] >= memory["wallpaper_shm_bytes"] > 0, memory
    sway.command("output", added.pop(), "unplug")
    after = expect(lambda item: rendered_outputs(item, {OUTPUT}), "only the original output after unplug")
    assert set(sway.outputs()) == {OUTPUT}, "the new output was not removed from Sway"
    # Sway arranges the original output again without changing its size or scale.
    assert before["wallpaper_rebuilds"] == both["wallpaper_rebuilds"] == after["wallpaper_rebuilds"], (
        before["wallpaper_rebuilds"], both["wallpaper_rebuilds"], after["wallpaper_rebuilds"])


def add_scaled_output(sway, timeout):
    sway.command("create_output")
    added = wait_for(lambda _: set(sway.outputs()) - {OUTPUT}, "new Sway output", timeout)
    assert len(added) == 1, added
    output = next(iter(added))
    assert output.startswith("HEADLESS-"), output
    original = sway.outputs()[OUTPUT]
    sway.command("output", output, "mode", "--custom", "1200x720", "scale", "1.5", "position",
                 str(original["x"] + original["width"]), str(original["y"]))
    expected = {"x": original["x"] + original["width"], "y": original["y"], "width": 800, "height": 480}
    wait_for(lambda _: sway.outputs()[output] == expected, "scaled Sway output", timeout)
    return output


def assert_bar_wire_damage(log, buffer_sizes, *, full_repaint=False):
    output_name = re.compile(r'\bwl_output#(\d+)\.name\("([^"]+)"\)$')
    delete_id = re.compile(r'\bwl_display#\d+\.delete_id\((\d+)\)$')
    destroy = re.compile(r' -> (?:wl_surface#(\d+)\.destroy|wl_output#(\d+)\.release)\(\)$')
    layer = re.compile(
        r' -> zwlr_layer_shell_v1#\d+\.get_layer_surface\(new id zwlr_layer_surface_v1#\d+, '
        r'wl_surface#(\d+), wl_output#(\d+), \d+, "jgt-bar"\)$')
    request = re.compile(r' -> wl_surface#(\d+)\.(damage_buffer|commit)\(([^()]*)\)$')
    names, bars, pending, last_commit = {}, {}, {}, {}
    seen = set()
    with log.open() as stream:
        for line in stream:
            if not line.startswith("["):
                continue
            if (match := delete_id.search(line)) or (match := destroy.search(line)):
                object_id = next(value for value in match.groups() if value is not None)
                for objects in (names, bars, pending, last_commit):
                    objects.pop(object_id, None)
            elif match := output_name.search(line):
                names[match[1]] = match[2]
            elif match := layer.search(line):
                surface, output_id = match.groups()
                name = names[output_id]
                assert surface not in bars and name not in bars.values(), (surface, name, bars)
                bars[surface] = name
                seen.add(name)
            elif (match := request.search(line)) and match[1] in bars:
                surface, method, arguments = match.groups()
                name = bars[surface]
                width, height = buffer_sizes[name]
                if method == "commit":
                    last_commit[surface] = pending.pop(surface, [])
                else:
                    rect = [int(value) for value in arguments.split(",")]
                    x, y, w, h = rect
                    assert 0 <= x and 0 <= y and 0 < w <= width - x and 0 < h <= height - y, \
                        (name, rect, [width, height])
                    pending.setdefault(surface, []).append(rect)
    assert seen == buffer_sizes.keys(), seen
    if full_repaint:
        assert len(bars) == len(buffer_sizes) and set(bars.values()) == buffer_sizes.keys(), bars
        for surface, name in bars.items():
            assert last_commit[surface] == [[0, 0, *buffer_sizes[name]]], (name, last_commit[surface])


def test_wire_damage_id_reuse(log):
    log.write_text(
        '[0] wl_output#7.name("HEADLESS-1")\n'
        '[0]  -> zwlr_layer_shell_v1#4.get_layer_surface(new id zwlr_layer_surface_v1#9, '
        'wl_surface#8, wl_output#7, 2, "jgt-bar")\n'
        '[0]  -> wl_surface#8.damage_buffer(0, 0, 1, 1)\n'
        '[0]  -> wl_surface#8.destroy()\n'
        '[0]  -> wl_surface#8.damage_buffer(0, 0, 100, 100)\n'
        '[0] wl_display#1.delete_id(8)\n'
        '[0]  -> wl_output#7.release()\n'
        '[0] wl_display#1.delete_id(7)\n'
        '[0] wl_output#7.name("HEADLESS-1")\n'
        '[0]  -> zwlr_layer_shell_v1#4.get_layer_surface(new id zwlr_layer_surface_v1#9, '
        'wl_surface#8, wl_output#7, 2, "jgt-bar")\n'
        '[0]  -> wl_surface#8.damage_buffer(0, 0, 2, 1)\n'
        '[0]  -> wl_surface#8.commit()\n')
    sizes = {OUTPUT: [2, 1]}
    assert_bar_wire_damage(log, sizes, full_repaint=True)
    with log.open("a") as stream:
        stream.write('[0] wl_display#1.delete_id(8)\n'
                     '[0]  -> wl_surface#8.damage_buffer(0, 0, 100, 100)\n')
    assert_bar_wire_damage(log, sizes)


def interact_scaled(sway, output, pointer, keyboard, fake, runtime, log, expect, timeout):
    rects = sway.outputs()
    sizes = {OUTPUT: ([1280, 40], [1280, 40]), output: ([800, 40], [1200, 60])}

    def bars_match(status):
        return (rendered_outputs(status, set(sizes))
                and all((item["bar_logical_size"], item["bar_buffer_size"]) == sizes[name]
                        for name, item in outputs(status).items())
                and outputs(status)[output]["workspaces"] == 2)

    status = expect(bars_match, "two bars with their output's logical and buffer sizes")
    for name, item in outputs(status).items():
        # Phase 2: a full repaint posts damage_buffer covering exactly the buffer in buffer
        # pixels, including at 1.5x (render.partialRedraw is off by default).
        assert item["bar_last_swap_damage"] == [0, 0, *sizes[name][1]], (name, item["bar_last_swap_damage"])
    buffer_sizes = {name: item["bar_buffer_size"] for name, item in outputs(status).items()}
    assert_bar_wire_damage(log, buffer_sizes, full_repaint=True)
    assert fake.received_actions() == [], "unexpected action before clicking"
    rect = rects[output]
    # The first pill is at x=8..40 in surface-local coordinates. It starts
    # active so the click does not rebuild the pills before the Tab test.
    pointer.click(24, 20, rect["width"], rect["height"])
    first_action = {"Action": {"FocusWorkspace": {"reference": {"Id": 1}}}}
    wait_for(lambda _: fake.received_actions(), "workspace click on the scaled bar", timeout)
    assert fake.received_actions() == [first_action], fake.received_actions()
    status = shell_status(runtime, timeout)
    assert all(item["bar_keyboard"] == "none" for item in outputs(status).values()), status
    default_output = status["output_details"][0]["name"]

    def wait_keyboard(name, mode, limit=timeout):
        expect(lambda item: outputs(item)[name]["bar_keyboard"] == mode, f"{name} bar keyboard {mode}", limit)

    for params in ({"output": 1}, {"output": ""}, {"output": "x" * 256},
                   {"output": "\0"}, {"output": output, "extra": True}):
        shell_request(runtime, timeout, "bar.focus", params, expected_error="JGT-IPC-002")
    shell_request(runtime, timeout, "bar.focus", {"output": "missing-output"}, expected_error="JGT-IPC-006")
    assert shell_request(runtime, timeout, "bar.focus", {"output": output}) == {"output": output}
    wait_keyboard(output, "exclusive")
    keyboard.tap(15)  # KEY_TAB: the next workspace pill should receive focus.
    keyboard.tap(28)  # KEY_ENTER: activate the focused pill.
    wait_for(lambda _: len(fake.received_actions()) >= 2, "keyboard activation on the scaled bar", timeout)
    assert fake.received_actions() == [first_action, *EXPECTED_ACTIONS], fake.received_actions()
    wait_keyboard(output, "none")

    assert shell_request(runtime, timeout, "bar.focus", {}) == {"output": default_output}
    wait_keyboard(default_output, "exclusive")
    keyboard.tap(1)  # KEY_ESC
    wait_keyboard(default_output, "none", 3)

    # Re-focusing the same bar right after a release races the compositor's wl_keyboard.leave
    # for the old session; that stale leave must not end the new session.
    for _ in range(6):
        shell_request(runtime, timeout, "bar.focus", {"output": default_output})
        wait_keyboard(default_output, "exclusive")
        time.sleep(0.2)
        assert outputs(shell_status(runtime, timeout))[default_output]["bar_keyboard"] == "exclusive", \
            "a stale keyboard leave ended a new bar keyboard session"
        keyboard.tap(1)  # KEY_ESC
        wait_keyboard(default_output, "none", 3)

    # Allow two new sessions even when the eight earlier requests ran in one burst.
    time.sleep(4)
    shell_request(runtime, timeout, "bar.focus", {"output": OUTPUT})
    wait_keyboard(OUTPUT, "exclusive")
    pointer.click(rect["width"] // 2, 20, rect["width"], rect["height"])
    wait_keyboard(OUTPUT, "none", 3)

    active = None
    for attempt in range(10):
        requested = OUTPUT if attempt % 2 == 0 else output
        try:
            assert shell_request(runtime, timeout, "bar.focus", {"output": requested}) == {"output": requested}
        except ShellRequestError as error:
            assert error.args[0] == {"code": "JGT-IPC-002", "message": "bar.focus rate limit exceeded"}, error
            break
        active = requested
        time.sleep(0.05)  # Let Sway process the focus switch before switching again.
    else:
        raise AssertionError("bar.focus accepted 10 new or switched sessions without rate limiting")
    assert active is not None
    modes = outputs(shell_status(runtime, timeout))
    assert modes[active]["bar_keyboard"] == "exclusive" and modes[requested]["bar_keyboard"] == "none", modes
    assert shell_request(runtime, timeout, "bar.focus", {"output": active}) == {"output": active}
    time.sleep(2.2)
    assert shell_request(runtime, timeout, "bar.focus", {"output": requested}) == {"output": requested}
    wait_keyboard(requested, "exclusive")
    time.sleep(0.2)  # Let Sway deliver the keyboard enter after the output switch.
    keyboard.tap(1)  # KEY_ESC
    wait_keyboard(requested, "none", 3)
    assert shell_status(runtime, timeout)["bar_focus_cooldown_ms"] == 0

    time.sleep(2.2)  # Refill the token used by the switch immediately before Escape.
    start = time.monotonic()
    shell_request(runtime, timeout, "bar.focus", {"output": output})
    wait_keyboard(output, "exclusive")
    time.sleep(max(0, start + 5 - time.monotonic()))
    assert shell_request(runtime, timeout, "bar.focus", {"output": output}) == {"output": output}
    wait_keyboard(output, "exclusive")
    assert shell_request(runtime, timeout, "bar.focus", {"output": OUTPUT}) == {"output": OUTPUT}
    wait_keyboard(output, "none")
    wait_keyboard(OUTPUT, "exclusive")
    wait_keyboard(OUTPUT, "none", start + 11 - time.monotonic())
    elapsed = time.monotonic() - start
    assert 9.5 <= elapsed <= 11, f"bar keyboard timeout after {elapsed:.2f} s from the first request"
    assert 0 < shell_status(runtime, timeout)["bar_focus_cooldown_ms"] <= 30000
    try:
        shell_request(runtime, timeout, "bar.focus", {"output": output})
    except ShellRequestError as error:
        assert error.args[0] == {"code": "JGT-IPC-002",
                                 "message": "bar.focus cooling down after an unattended session"}, error
    else:
        raise AssertionError("bar.focus accepted during the unattended cooldown")
    return buffer_sizes


def resources(pid):
    process = Path("/proc") / str(pid)
    fields = dict(line.split(":", 1) for line in (process / "status").read_text().splitlines())
    return len(list((process / "fd").iterdir())), int(fields["Threads"]), int(fields["VmRSS"].split()[0])


def wallpaper_memory(item):
    memory = item["memory_attribution"]
    return memory["wallpaper_shm_bytes"], memory["image_ledger_used_bytes"]


def hotplug_cycles(sway, process, expect, sanitized):
    hotplug(sway, expect)  # Warm up the second output's llvmpipe and EGL allocations.
    time.sleep(0.25)
    baseline = resources(process.pid)
    ledger = wallpaper_memory(expect(lambda item: rendered_outputs(item, {OUTPUT}), "one rendered output"))
    for _ in range(20):
        hotplug(sway, expect)
    # A removed output's buffers can still be resident for a moment after unplug: a 200-cycle
    # probe showed RSS alternating between baseline and about +10 MiB and always returning to
    # baseline. Sample until the process settles (up to 3 s), so a single sample taken during
    # that release cannot fail the test. Persistent growth (a leak) still fails.
    deadline = time.monotonic() + 3
    while True:
        time.sleep(0.25)
        final = resources(process.pid)
        settled = abs(final[0] - baseline[0]) <= 1 and abs(final[1] - baseline[1]) <= 1 and (
            sanitized or final[2] - baseline[2] < 2048)
        if settled or time.monotonic() >= deadline:
            break
    print(f"20 hotplug cycles, baseline -> final (FDs, threads, RSS KiB): {baseline} -> {final}")
    # A removed output's wallpaper buffer and its ledger reservation must be released, not leaked.
    expect(lambda item: wallpaper_memory(item) == ledger,
           f"wallpaper shm and image-ledger bytes to return to {ledger} after unplug")
    assert abs(final[0] - baseline[0]) <= 1, "file descriptor count did not return to baseline"
    assert abs(final[1] - baseline[1]) <= 1, "thread count did not return to baseline"
    if not sanitized:
        assert final[2] - baseline[2] < 2048, "resident memory grew by at least 2 MiB"


LARGE = [2560, 1440]


def add_large_outputs(sway, count, timeout):
    """Create outputs before the shell starts so it only ever sees their final size."""
    names = []
    x = sway.outputs()[OUTPUT]["width"]
    for _ in range(count):
        before = set(sway.outputs())
        sway.command("create_output")
        added = wait_for(lambda _: set(sway.outputs()) - before, "new Sway output", timeout)
        assert len(added) == 1, added
        name = added.pop()
        sway.command("output", name, "mode", "--custom", "x".join(map(str, LARGE)), "position", str(x), "0")
        expected = {"x": x, "y": 0, "width": LARGE[0], "height": LARGE[1]}
        wait_for(lambda _: sway.outputs()[name] == expected, f"{name} at its final size", timeout)
        names.append(name)
        x += LARGE[0]
    return names


def ledger_pressure(sway, large, log, expect):
    """ADR-0014 without wp_viewporter: a solid wallpaper needs a full-size shm buffer, so the Lite
    image ledger cannot hold one for every output. RES-002 must leave the output blank or keep its
    previous backdrop, never exceed the ledger, and release everything on unplug."""
    small = 1280 * 720 * 4
    big = LARGE[0] * LARGE[1] * 4

    def settled(status, names):
        details = outputs(status)
        return (status["ready"] and details.keys() == names
                and all(item["bar_frames"] > 0 and item["wallpaper_state"] != "pending"
                        for item in details.values()))

    def within_limit(memory):
        assert memory["image_ledger_used_bytes"] <= memory["image_ledger_peak_bytes"] \
            <= memory["image_ledger_limit_bytes"], memory

    status = expect(lambda item: settled(item, {OUTPUT, *large}), "three outputs with settled wallpapers")
    memory = status["memory_attribution"]
    limit = memory["image_ledger_limit_bytes"]
    assert status["lite"] and small + big <= limit < small + 2 * big, (status["lite"], limit)
    within_limit(memory)
    details = outputs(status)
    # With wp_viewporter hidden the solid fill is a full-size buffer, not a scaled 1x1 one.
    assert details[OUTPUT]["wallpaper_state"] == "current", details[OUTPUT]
    assert details[OUTPUT]["wallpaper_size"] == [1280, 720], details[OUTPUT]
    holders = [name for name in large if details[name]["wallpaper_state"] == "current"]
    blocked = [name for name in large if details[name]["wallpaper_state"] == "budget-blocked"]
    assert len(holders) == len(blocked) == 1, details
    assert details[holders[0]]["wallpaper_size"] == LARGE, details
    assert details[blocked[0]]["wallpaper_size"] is None and details[blocked[0]]["surfaces"] == 2, details
    assert memory["wallpaper_shm_bytes"] == small + big, memory
    other = memory["image_ledger_used_bytes"] - memory["wallpaper_shm_bytes"]
    def logged_codes():
        return [json.loads(line).get("code") for line in log.read_text().splitlines() if line.startswith("{")]

    assert "JGT-RES-002" in logged_codes(), "missing JGT-RES-002 for the refused wallpaper reservation"
    refusals = logged_codes().count("JGT-RES-002")

    # Unplugging the holder releases its reservation; the blank output retries and recovers.
    sway.command("output", holders[0], "unplug")
    status = expect(lambda item: settled(item, {OUTPUT, blocked[0]})
                    and outputs(item)[blocked[0]]["wallpaper_state"] == "current",
                    "the budget-blocked output to recover its wallpaper after unplug")
    assert outputs(status)[blocked[0]]["wallpaper_size"] == LARGE, outputs(status)
    within_limit(status["memory_attribution"])

    # A new output fits at 1280x720; growing it past the budget keeps its previous backdrop.
    before = set(sway.outputs())
    sway.command("create_output")
    extra = wait_for(lambda _: set(sway.outputs()) - before, "runtime Sway output", 5).pop()
    expect(lambda item: settled(item, {OUTPUT, blocked[0], extra})
           and outputs(item)[extra]["wallpaper_state"] == "current", "a wallpaper on the runtime output")
    sway.command("output", extra, "mode", "--custom", "x".join(map(str, LARGE)),
                 "position", str(1280 + LARGE[0]), "0")
    status = expect(lambda item: settled(item, {OUTPUT, blocked[0], extra})
                    and outputs(item)[extra]["bar_logical_size"][0] == LARGE[0],
                    "the runtime output resized past the image budget")
    details = outputs(status)
    assert details[extra]["wallpaper_state"] == "previous", details[extra]
    assert logged_codes().count("JGT-RES-002") > refusals, "missing JGT-RES-002 for the resized output"
    assert details[extra]["wallpaper_size"] == [1280, 720], details[extra]
    assert status["memory_attribution"]["wallpaper_shm_bytes"] == 2 * small + big, status["memory_attribution"]
    within_limit(status["memory_attribution"])

    # Unplugging everything but the original output returns the ledger to its earlier usage.
    for name in (blocked[0], extra):
        sway.command("output", name, "unplug")
    status = expect(lambda item: settled(item, {OUTPUT})
                    and item["memory_attribution"]["wallpaper_shm_bytes"] == small
                    and item["memory_attribution"]["image_ledger_used_bytes"] == small + other,
                    f"wallpaper shm {small} and ledger {small + other} bytes after unplug")
    within_limit(status["memory_attribution"])


def niri_loss_and_recovery(fake, replacement, path, expect):
    before = expect(lambda item: desktop_matches(item, 2), "initial niri state")
    cast = {"stream_id": 1, "session_id": 1, "kind": "PipeWire", "target": {"Output": {"name": OUTPUT}},
            "is_dynamic_target": False, "is_active": True}
    assert fake.set_cast(cast)
    expect(lambda item: item["niri"]["casts_active"] == 1, "active niri cast")
    assert fake.stop_cast(cast["stream_id"])
    expect(lambda item: item["niri"]["casts_active"] == 0, "stopped niri cast")
    assert fake.set_cast(cast)
    expect(lambda item: item["niri"]["casts_active"] == 1, "active niri cast before loss")
    fake.close()

    def disconnected(item):
        output = outputs(item).get(OUTPUT)
        return (item["ready"] and not item["compositor_available"]
                and item["niri"]["link"] in {"unavailable", "recovering"}
                and item["niri"]["workspaces"] == item["niri"]["windows"] == 0
                and all(item["niri"][key] is None for key in ("overview_open", "casts_active", "focused_output"))
                and output is not None and output["workspaces"] == output["dock_apps"] == 0
                and output["surfaces"] == 3 and output["bar_frames"] > outputs(before)[OUTPUT]["bar_frames"])

    expect(disconnected, "niri unavailable while the bar continues to paint")
    replacement.start(path)
    expect(lambda item: desktop_matches(item, 1)
           and item["health"]["niri"]["recovery"]["result"] == "succeeded",
           "fresh niri snapshot and recorded recovery after reconnect", timeout=5)
    assert fake.received_actions() == EXPECTED_ACTIONS, fake.received_actions()
    assert replacement.received_actions() == [], "an action was replayed after reconnect"


def monitor_layout_and_privacy(fake, expect):
    def configured(status):
        output = outputs(status).get(OUTPUT)
        return (status["ready"] and output and output["monitor_key_kind"] == "edid+connector"
                and output["bar_position"] == "top" and output["bar_enabled"]
                and output["bar_height"] == 48 and output["bar_frames"] > 0
                and not output["dock_enabled"] and output["dock_apps"] == 0
                and output["surfaces"] == 2)

    def privacy(state, visible):
        def matches(status):
            return (configured(status) and outputs(status)[OUTPUT]["bar_privacy"] == state
                    and outputs(status)[OUTPUT]["bar_privacy_visible"] is visible)
        return matches

    status = expect(privacy("none", False), "per-monitor bar and dock settings with no active cast")
    output = outputs(status)[OUTPUT]
    assert output["bar_widgets"] == ["privacy", "clock", "workspaces"], output
    assert output["bar_refused"] == [{"id": "network", "reason": "service-unavailable"}], output
    assert MONITOR_KEY not in json.dumps(status), "raw monitor key in status"

    cast = {"stream_id": 1, "session_id": 1, "kind": "PipeWire", "target": {"Output": {"name": OUTPUT}},
            "is_dynamic_target": False, "is_active": True}
    assert fake.set_cast(cast)
    expect(privacy("active", True), "visible privacy indicator during active cast")
    assert fake.stop_cast(cast["stream_id"])
    expect(privacy("none", False), "hidden privacy indicator after cast stops")
    assert fake.set_cast(cast)
    expect(privacy("active", True), "visible privacy indicator before compositor loss")
    fake.close()
    expect(privacy("unknown", True), "neutral privacy indicator after compositor loss")


def control_center_and_osd(args, env, sway, fake, pointer, keyboard, expect, timeout):
    def ctl_toggle():
        return json.loads(subprocess.check_output([args.jgtctl, "control-center", "toggle"],
                                                  env=env, text=True, timeout=timeout))

    def audio_action(action, value):
        subprocess.run(["wpctl", action, "@DEFAULT_AUDIO_SINK@", value], env=env, check=True, timeout=timeout)

    status = expect(lambda item: item["desktop_controls"]["audio_available"]
                    and item["desktop_controls"]["media_playing"]
                    and outputs(item)[OUTPUT]["media_visible"], "T4 sink and bar media widget")
    assert status["desktop_controls"]["demanded_services"] == 2, status["desktop_controls"]
    assert not outputs(status)[OUTPUT]["osd_visible"], "startup must suppress OSD"
    assert ctl_toggle() == {"open": True}
    status = expect(lambda item: outputs(item)[OUTPUT]["control_center_open"]
                    and item["desktop_controls"]["wifi_enabled"] is True
                    and item["desktop_controls"]["bluetooth_adapters"] == 1
                    and item["desktop_controls"]["power_profiles"] == 2
                    and item["desktop_controls"]["media_play_pause"], "panel and four private D-Bus mocks")
    assert status["desktop_controls"]["demanded_services"] == 5
    assert "PRIVATE_MOCK_TRACK_" not in json.dumps(status)
    # Sway grants on-demand layer keyboard focus on an explicit click. Click the
    # heading, then Tab to the first enabled control and activate by keyboard.
    pointer.click(1000, 156, 1280, 720)
    expect(lambda item: outputs(item)[OUTPUT]["control_center_keyboard"], "on-demand keyboard focus")
    keyboard.tap(15)  # Tab, Wi-Fi
    keyboard.tap(28)  # Return
    expect(lambda item: item["desktop_controls"]["wifi_enabled"] is False, "Wi-Fi toggle applied")
    assert desktop_fixture.actions(env) == (1, 0), "the mock must receive Properties.Set"
    # Bluetooth, volume down/up, mute, previous, then Play/Pause.
    for _ in range(6):
        keyboard.tap(15)
    keyboard.tap(28)
    wait_for(lambda _: desktop_fixture.actions(env) == (1, 1), "MPRIS PlayPause method", timeout)

    audio_action("set-volume", "0.37")
    status = expect(lambda item: outputs(item)[OUTPUT]["osd_visible"], "visible volume OSD")
    assert outputs(status)[OUTPUT]["control_center_keyboard"]
    assert status["desktop_controls"]["osd_keyboard_enters"] == 0
    keyboard.tap(1)  # Escape, delivered to the Control Center even while the OSD is mapped.
    status = expect(lambda item: not outputs(item)[OUTPUT]["control_center_open"],
                    "Escape closes Control Center while OSD is active")
    assert status["desktop_controls"]["osd_keyboard_enters"] == 0
    status = expect(lambda item: not outputs(item)[OUTPUT]["osd_visible"], "OSD auto-dismisses")
    assert status["desktop_controls"]["demanded_services"] == 2
    assert status["desktop_controls"]["osd_keyboard_enters"] == 0

    other = add_scaled_output(sway, timeout)
    expect(lambda item: rendered_outputs(item, {OUTPUT, other}), "two rendered outputs")
    with fake.lock:
        fake.output = other
        assert fake.emit({"WorkspacesChanged": {"workspaces": fake.workspaces()}})
    expect(lambda item: item["niri"]["focused_output"] == other, "focus on the scaled output")
    assert ctl_toggle() == {"open": True}
    status = expect(lambda item: outputs(item)[other]["control_center_open"], "panel on the scaled output")
    assert not outputs(status)[OUTPUT]["control_center_open"]
    audio_action("set-mute", "toggle")
    status = expect(lambda item: outputs(item)[other]["osd_visible"], "mute OSD on the scaled output")
    assert not outputs(status)[OUTPUT]["osd_visible"]
    sway.command("output", other, "unplug")
    expect(lambda item: rendered_outputs(item, {OUTPUT}) and item["desktop_controls"]["demanded_services"] == 2,
           "panel and OSD removed with their output")


@contextmanager
def desktop_test_bus(path, timeout):
    address = f"unix:path={path}"
    with subprocess.Popen(["dbus-daemon", "--session", "--nofork", "--nopidfile",
                           f"--address={address}", "--print-address=1"],
                          stdout=subprocess.PIPE, text=True) as daemon:
        try:
            assert select.select([daemon.stdout], [], [], timeout)[0], "private bus startup timed out"
            assert daemon.stdout.readline().strip().split(",")[0] == address, "unexpected private bus address"
            yield address
        finally:
            if daemon.poll() is None:
                daemon.terminate()
                try:
                    daemon.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    daemon.kill()


def desktop_test_config(runtime):
    directory = runtime / "data/wallpapers"
    directory.mkdir()
    write_png(directory / "a.png", 64, 36)
    write_png(directory / "b.png", 32, 18)
    outside = directory.parent / "outside.png"
    write_png(outside, 16, 9)
    (directory / "escape.png").symlink_to(outside)
    config = runtime / "config/jgt-shell/config.json"
    config.parent.mkdir(mode=0o700, exist_ok=True)
    config.write_text(json.dumps({
        "schemaVersion": 1,
        "bar": {"widgetOrder": ["workspaces", "notifications"]},
        "notifications": {"mode": "server", "output": OUTPUT},
        "dock": {"enabled": False},
        "monitors": {MONITOR_KEY: {"dock": {"enabled": True, "autoHide": True, "hideDelayMs": 150},
                                   "wallpaper": {"directory": str(directory), "path": str(directory / "a.png")}}},
    }))


def notifications_dock_wallpaper(runtime, fake, pointer, rect, expect, timeout, client, mock):
    def output_matches(predicate, description):
        return outputs(expect(lambda status: OUTPUT in outputs(status)
                              and predicate(outputs(status)[OUTPUT]), description))[OUTPUT]

    def action(method, **params):
        assert shell_request(runtime, timeout, method, params)["accepted"]

    def dock_hidden(output):
        return not output["dock_visible"] and output["dock_trigger"]

    def move(x, y):
        pointer.move(x, y, rect["width"], rect["height"])

    output_matches(lambda out: out["notifications_state"] == "server" and dock_hidden(out),
                   "notification server and hidden dock")
    server = mock.endpoint(client)
    signals = []
    client.add_signal_receiver(lambda *args: signals.append(args), "ActionInvoked", mock.NAME, mock.NAME, mock.PATH)
    marker = "jgt-private-notification-summary"
    mock.notify(server, marker, timeout=2200)
    output_matches(lambda out: out["notification_popups"] == 1 and out["notifications_unread"] == 1,
                   "timed notification popup and unread widget count")
    output_matches(lambda out: out["notification_popups"] == 0, "expired popup")
    action("notifications.toggle")
    output_matches(lambda out: out["notification_center_open"] and out["notification_center_entries"] == 1
                   and out["notifications_unread"] == 0, "expired notification in center history")
    assert marker not in json.dumps(shell_status(runtime, timeout)), "private summary in status"
    action("notifications.toggle")
    output_matches(lambda out: not out["notification_center_open"], "closed notification center")

    notification_id = mock.notify(server, marker, actions=["default", "Open"])
    output_matches(lambda out: out["notification_popups"] == 1, "actionable notification popup")
    pointer.click(rect["width"] - 150, 25, rect["width"], rect["height"])
    mock.until(lambda: signals == [(notification_id, "default")])
    output_matches(lambda out: out["notification_popups"] == 0, "popup dismissed after default action")

    move(rect["width"] // 2, rect["height"] - 1)
    output_matches(lambda out: out["dock_visible"], "dock revealed on edge motion")
    move(rect["width"] // 2, rect["height"] // 2)
    output_matches(dock_hidden, "dock hidden after pointer leaves")
    windows = fake.windows()
    for window in windows:
        window["is_fullscreen"] = window["is_focused"]
    assert fake.emit({"WindowsChanged": {"windows": windows}})
    output_matches(lambda out: not out["dock_trigger"] and not out["dock_visible"], "fullscreen suppresses dock")
    assert fake.emit({"WindowsChanged": {"windows": fake.windows()}})
    output_matches(dock_hidden, "dock trigger restored after fullscreen")

    before = output_matches(lambda out: out["wallpaper_state"] == "current", "initial wallpaper")["wallpaper_id"]
    action("wallpaper.next")
    after = output_matches(lambda out: out["wallpaper_id"] != before, "next wallpaper committed")["wallpaper_id"]
    action("wallpaper.set", path="escape.png")
    output_matches(lambda out: out["wallpaper_selection"] == "unavailable" and out["wallpaper_id"] == after,
                   "symlink selection rejected without changing wallpaper")
    action("wallpaper.gallery")
    output_matches(lambda out: out["wallpaper_gallery_open"] and out["wallpaper_gallery_count"] == 2
                   and out["wallpaper_thumbnails"] == 2, "gallery rendered with worker-decoded thumbnails")


@contextmanager
def start_shell(binary, env, log, *, stats=False, safe_mode=False):
    with log.open("wb") as output:
        command = [binary, "--stats-on-exit"] if stats else [binary]
        if safe_mode:
            command.append("--safe-mode")
        process = subprocess.Popen(command, env=env, stdout=output, stderr=subprocess.STDOUT)
        try:
            yield process
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


def corrupt_config():
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
    config.parent.mkdir(mode=0o700)
    invalid = b'{"schemaVersion":1,"dock":{"enabled":false},"bar":{"height":99},'
    config.write_bytes(invalid)
    return config, invalid


def check_invalid_archive(config, invalid):
    archive, = config.parent.glob("config.json.invalid-*")
    stamp, separator, suffix = archive.name.removeprefix("config.json.invalid-").partition("-")
    datetime.strptime(stamp, "%Y%m%dT%H%M%SZ")
    assert not separator or suffix.isdecimal(), archive.name
    assert archive.read_bytes() == invalid, "invalid configuration archive differs from the original"


LAUNCHER_KEYS = {"r": 19, "e": 18, "c": 46}  # evdev codes in the test keymap


def launcher_fixture(runtime):
    """Two private desktop entries whose Exec is a recorder inside the test runtime."""
    data = Path(os.environ["XDG_DATA_HOME"])
    applications = data / "applications"
    applications.mkdir(mode=0o700, parents=True, exist_ok=True)
    record = runtime / "launcher-record.txt"
    recorder = runtime / "launcher-recorder.sh"
    recorder.write_text(f"#!/bin/sh\nprintf '%s\\n' \"$@\" > '{record}.tmp' && mv '{record}.tmp' '{record}'\n")
    recorder.chmod(0o700)
    (applications / "jgt-e2e-recorder.desktop").write_text(
        "[Desktop Entry]\nType=Application\nName=Recorder Fixture\n"
        f"Exec={recorder} --flag \"two words\" %f\n")
    (applications / "jgt-e2e-other.desktop").write_text(
        f"[Desktop Entry]\nType=Application\nName=Unrelated Fixture\nExec={recorder} other\n")
    system = runtime / "launcher-system-data"  # keep the host's /usr/share/applications out of the index
    system.mkdir(mode=0o700, exist_ok=True)
    return record, recorder, str(system)


def launcher_pickers(args, env, pointer, keyboard, record, recorder, log, expect, timeout):
    def ctl(command):
        return json.loads(subprocess.check_output([args.jgtctl, command, "toggle"], env=env, text=True,
                                                  timeout=timeout))

    status = expect(lambda item: item["launcher"]["index"] == "unscanned", "no application scan at startup")
    assert status["launcher"]["mode"] is None and not status["launcher"]["capture_enabled"], status["launcher"]
    assert ctl("launcher") == {"open": True}
    status = expect(lambda item: outputs(item)[OUTPUT]["launcher_open"] and item["launcher"]["index"] == "ready",
                    "launcher open with a scanned index")
    assert status["launcher"]["mode"] == "launcher" and status["launcher"]["applications"] == 2, status["launcher"]
    # Sway grants on-demand layer keyboard focus on an explicit click inside the panel.
    pointer.click(1000, 60, 1280, 720)
    expect(lambda item: outputs(item)[OUTPUT]["launcher_keyboard"], "launcher keyboard focus")
    for key in "rec":
        keyboard.tap(LAUNCHER_KEYS[key])
    expect(lambda item: item["launcher"]["results"] >= 1, "query results")
    keyboard.tap(28)  # Return activates the first result, the recorder entry.
    wait_for(lambda _: record.is_file(), "recorder launched through the desktop entry", timeout)
    assert record.read_text().splitlines() == ["--flag", "two words"], record.read_text()
    expect(lambda item: not outputs(item)[OUTPUT]["launcher_open"], "activation closes the launcher")

    # Clipboard capture is opt-in and off here; the picker opens with its disabled state.
    assert ctl("clipboard") == {"open": True}
    status = expect(lambda item: outputs(item)[OUTPUT]["launcher_open"] and item["launcher"]["mode"] == "clipboard",
                    "clipboard picker open")
    assert status["launcher"]["clipboard_entries"] == 0 and status["launcher"]["results"] == 0
    assert ctl("emoji") == {"open": True}
    expect(lambda item: outputs(item)[OUTPUT]["launcher_open"] and item["launcher"]["mode"] == "emoji",
           "switching from the clipboard picker to the emoji picker")
    pointer.click(1000, 60, 1280, 720)
    expect(lambda item: outputs(item)[OUTPUT]["launcher_keyboard"], "emoji picker keyboard focus")
    keyboard.tap(1)  # Escape
    expect(lambda item: not outputs(item)[OUTPUT]["launcher_open"] and item["launcher"]["mode"] is None,
           "Escape closes the emoji picker")
    assert ctl("emoji") == {"open": True}
    assert ctl("emoji") == {"open": False}
    expect(lambda item: not outputs(item)[OUTPUT]["launcher_open"], "a second toggle closes the picker")
    status = shell_status(Path(env["XDG_RUNTIME_DIR"]), timeout)
    for private in ("Recorder Fixture", str(recorder), "two words"):
        assert private not in json.dumps(status) and private not in log.read_text(), private


CLIPBOARD_SEEDED = "seeded clipboard entry"
CLIPBOARD_FRESH = "fresh clipboard entry"
CLIPBOARD_SECOND = "second clipboard entry"


def clipboard_state():
    return Path(os.environ["XDG_STATE_HOME"]) / "jgt-shell/clipboard.json"


def clipboard_history(env, log, expect, timeout):
    # Restore runs as a size probe and a bounded load on workers; the save is reserved first.
    state = clipboard_state()
    expect(lambda item: item["launcher"]["capture_enabled"] and item["launcher"]["clipboard_entries"] == 1,
           "persisted clipboard history restored")
    subprocess.run(["wl-copy", "--", CLIPBOARD_FRESH], env=env, check=True, timeout=timeout)
    expect(lambda item: item["launcher"]["clipboard_entries"] == 2, "a new copy recorded")
    # A second copy while the first save may still run is saved by the deferred follow-up save.
    subprocess.run(["wl-copy", "--", CLIPBOARD_SECOND], env=env, check=True, timeout=timeout)
    expect(lambda item: item["launcher"]["clipboard_entries"] == 3, "a second copy recorded")

    def saved(_):
        entries = json.loads(state.read_text())["entries"]
        return len(entries) == 3 and entries

    entries = wait_for(saved, "history saved with both new entries", timeout)
    texts = sorted(bytes.fromhex(entry["bytes"]).decode() for entry in entries)
    assert texts == sorted((CLIPBOARD_FRESH, CLIPBOARD_SECOND, CLIPBOARD_SEEDED)), texts
    assert stat.S_IMODE(state.stat().st_mode) == 0o600
    status = shell_status(Path(env["XDG_RUNTIME_DIR"]), timeout)
    for private in (CLIPBOARD_FRESH, CLIPBOARD_SECOND, CLIPBOARD_SEEDED):
        assert private not in json.dumps(status) and private not in log.read_text(), private


def studio_file_action(runtime, timeout, expect, action, params):
    reply = shell_request(runtime, timeout, f"studio.{action}", params)
    request = reply["request"]
    assert reply == {"request": request} and type(request) is int and request > 0, reply

    def finished(item):
        status = item["studio"]["file_action"]
        return status and status["request"] == request and status["state"] in ("done", "failed")

    status = expect(finished, f"Studio {action} completed")["studio"]["file_action"]
    assert status["action"] == action, status
    return status


def studio_settings(args, env, pointer, keyboard, log, expect, timeout):
    runtime = Path(env["XDG_RUNTIME_DIR"])
    data = Path(env["XDG_DATA_HOME"]) / "jgt-shell"
    config_path = Path(env["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"

    def toggle(panel):
        return json.loads(subprocess.check_output([args.jgtctl, panel, "toggle"], env=env, text=True,
                                                  timeout=timeout))

    def config():
        return json.loads(config_path.read_text())

    def focus(panel):
        pointer.click(1000, 60, 1280, 720)
        expect(lambda item: outputs(item)[OUTPUT][f"{panel}_keyboard"], f"{panel} keyboard focus")

    def select_setting(setting):
        status = expect(lambda item: item["settings"]["entries"] > 0, "Settings model loaded")
        for _ in range(status["settings"]["entries"]):
            selected = status["settings"]["selected"]
            if selected == setting:
                return
            keyboard.tap(15)  # Tab
            status = expect(lambda item: item["settings"]["selected"] != selected, "Settings selection moved")
        raise AssertionError(f"Setting missing from panel: {setting}")

    start = expect(lambda item: item["ready"], "shell ready")["theme"]
    assert toggle("studio") == {"open": True}
    studio = expect(lambda item: outputs(item)[OUTPUT]["studio_open"] and item["studio"]["themes"] > 1,
                    "Studio open with the theme catalogue")["studio"]
    assert studio["selected"] == start["id"], studio
    focus("studio")
    keyboard.tap(108)  # Down
    preview = expect(lambda item: item["theme"]["id"] != start["id"] and
                     item["theme"]["switches"] > start["switches"] and item["studio"]["previewing"],
                     "Studio previews the next theme")["theme"]["id"]
    keyboard.tap(LAUNCHER_KEYS["c"])
    expect(lambda item: item["theme"]["id"] == start["id"] and not item["studio"]["previewing"],
           "cancel restores the committed theme")

    keyboard.tap(108)
    expect(lambda item: item["theme"]["id"] == preview and item["studio"]["previewing"], "preview before apply")
    keyboard.tap(28)  # Return
    wait_for(lambda _: config().get("general", {}).get("theme") == preview, "theme saved in config", timeout)
    expect(lambda item: item["studio"]["commits"] == 1 and not item["studio"]["previewing"],
           "Studio commit completed")
    keyboard.tap(LAUNCHER_KEYS["r"])
    wait_for(lambda _: config()["general"]["theme"] == start["id"], "rolled back config theme", timeout)
    expect(lambda item: item["theme"]["id"] == start["id"] and item["studio"]["commits"] == 2,
           "Studio rollback completed")

    import_path = runtime / "private-studio-import.json"
    import_path.write_text(json.dumps({"schemaVersion": 1, "name": "E2E Import", "id": "user:e2e-import",
                                      "inherits": "builtin:jgt-dark", "geometry": {"iconSize": 20}}))
    imported_file = data / "themes/e2e-import.json"
    validated = studio_file_action(runtime, timeout, expect, "import", {"path": str(import_path)})
    assert validated["state"] == "done" and validated["id"] == "user:e2e-import", validated
    assert validated["installed"] is False and validated["error"] is None, validated
    assert not imported_file.exists()
    installed = studio_file_action(runtime, timeout, expect, "import", {"path": str(import_path), "install": True})
    assert installed["request"] > validated["request"], installed
    assert installed["state"] == "done" and installed["id"] == "user:e2e-import", installed
    assert installed["installed"] is True and installed["error"] is None, installed
    assert imported_file.is_file()
    expect(lambda item: item["studio"]["themes"] == studio["themes"] + 1, "Studio catalogue refresh after import")
    archive_path = runtime / "archive-input/private-studio-archive.json"
    archive_path.parent.mkdir(mode=0o700)
    sentinels = [parent / "outside-theme-registry.json" for parent in (runtime, data)]
    for sentinel in sentinels:
        sentinel.write_bytes(b"fixture intact")
    original = imported_file.read_bytes()
    with zipfile.ZipFile(archive_path, "w") as archive:
        archive.writestr("../outside-theme-registry.json", import_path.read_bytes())
        archive.writestr("e2e-import.json", b"would overwrite existing theme")
    refused = studio_file_action(runtime, timeout, expect, "import", {"path": str(archive_path), "install": True})
    assert refused["state"] == "failed" and refused["error"] == "JGT-THEME-003", refused
    assert imported_file.read_bytes() == original
    assert all(sentinel.read_bytes() == b"fixture intact" for sentinel in sentinels)
    expect(lambda item: item["studio"]["themes"] == studio["themes"] + 1 and item["theme"]["id"] == start["id"],
           "rejected archive left the catalogue and active theme intact")
    shell_request(runtime, timeout, "studio.import", {"path": import_path.name}, expected_error="JGT-IPC-002")
    shell_request(runtime, timeout, "studio.import", {"path": str(import_path), "install": 1},
                  expected_error="JGT-IPC-002")
    shell_request(runtime, timeout, "studio.export", {"id": "user:../escape"}, expected_error="JGT-IPC-002")
    export = data / "exports/builtin-nord.json"
    export_target = runtime / "studio-export-target"
    export_target.mkdir(mode=0o700)
    export.parent.symlink_to(export_target, target_is_directory=True)
    refused = studio_file_action(runtime, timeout, expect, "export", {"id": "builtin:nord"})
    assert refused["state"] == "failed" and refused["error"] == "JGT-THEME-003", refused
    assert not export.exists()
    export.parent.unlink()
    exported = studio_file_action(runtime, timeout, expect, "export", {"id": "builtin:nord"})
    assert exported["state"] == "done" and exported["id"] == "builtin:nord", exported
    assert exported["installed"] is False and exported["error"] is None, exported
    assert stat.S_IMODE(export.parent.stat().st_mode) == 0o700
    assert stat.S_IMODE(export.stat().st_mode) == 0o600
    assert json.loads(export.read_text())["id"] == "builtin:nord"
    user_export = export.parent / "user-e2e-import.json"
    export.parent.chmod(0o750)
    refused = studio_file_action(runtime, timeout, expect, "export", {"id": "user:e2e-import"})
    assert refused["state"] == "failed" and refused["error"] == "JGT-THEME-003", refused
    assert not user_export.exists()
    export.parent.chmod(0o700)
    exported = studio_file_action(runtime, timeout, expect, "export", {"id": "user:e2e-import"})
    assert exported["state"] == "done" and exported["id"] == json.loads(user_export.read_text())["id"], exported

    keyboard.tap(108)
    expect(lambda item: item["studio"]["previewing"], "preview before close")
    keyboard.tap(1)  # Escape
    expect(lambda item: not outputs(item)[OUTPUT]["studio_open"] and not item["studio"]["previewing"] and
           item["theme"]["id"] == start["id"], "closing Studio cancels the preview")

    assert toggle("settings") == {"open": True}
    expect(lambda item: outputs(item)[OUTPUT]["settings_open"], "Settings open")
    focus("settings")
    select_setting("accessibility.reduceMotion")
    keyboard.tap(28)
    expect(lambda item: item["theme"]["reduced_motion"], "live reduced motion")
    wait_for(lambda _: config().get("accessibility", {}).get("reduceMotion") is True,
             "reduced motion saved in config", timeout)
    expect(lambda item: item["settings"]["commits"] == 1, "Settings debounce commit completed")

    # Change the durable revision behind the open model. Closing must flush the attempted
    # edit, report the conflict, and restore the durable accessibility state with no panel.
    edited = config()
    edited["accessibility"]["highContrast"] = True
    replacement = config_path.with_suffix(".external")
    replacement.write_text(json.dumps(edited))
    replacement.chmod(0o600)
    replacement.replace(config_path)
    keyboard.tap(28)
    keyboard.tap(1)
    status = expect(lambda item: not item["settings"]["open"] and
                    item["settings"]["error"] == "JGT-CONFIG-004" and
                    item["theme"]["reduced_motion"] and item["theme"]["high_contrast"],
                    "closed Settings recovers its live state after a stale commit")
    for private in (str(runtime), str(data), str(config_path), import_path.name, "E2E Import"):
        assert private not in json.dumps(status) and private not in log.read_text(), private


def studio_quota(shell, env, runtime, log, timeout):
    env = dict(env, XDG_DATA_HOME=str(runtime / "studio-quota-data"))
    themes = Path(env["XDG_DATA_HOME"]) / "jgt-shell/themes"
    themes.mkdir(mode=0o700, parents=True)
    for index in range(256):
        (themes / f"existing-{index}.json").write_text("{}")
    with start_shell(shell, env, log) as process:
        def expect(predicate, description):
            return wait_status(runtime, process, predicate, description, timeout)

        expect(lambda item: item["ready"], "shell ready for Studio quota check")
        status = studio_file_action(runtime, timeout, expect, "import",
                                    {"path": str(runtime / "private-studio-import.json"), "install": True})
        assert status["state"] == "failed" and status["error"] == "JGT-THEME-003", status
        assert status["id"] is None and status["installed"] is False, status
        assert not (themes / "e2e-import.json").exists()


def run(args, runtime, wayland, log):
    with private_socket(socket.SOCK_STREAM, runtime / "bind-probe"):
        pass
    if args.mode != "gpu-failure" and not Path(args.mesa_vendor).is_file():
        raise Skip("Mesa glvnd vendor file unavailable")
    timeout = 20 if args.sanitized else 8
    vendor = "/nonexistent.json" if args.mode == "gpu-failure" else args.mesa_vendor
    env = dict(os.environ, LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe", LP_NUM_THREADS="2",
               __EGL_VENDOR_LIBRARY_FILENAMES=vendor)
    for name in ("NIRI_SOCKET", "NOTIFY_SOCKET", "WAYLAND_SOCKET"):
        env.pop(name, None)
    if not args.sanitized:
        # glibc's dynamic mmap threshold moves the ~3.5 MiB llvmpipe buffers of a hot-plugged
        # output between mmap and the brk heap, so RSS alternated between baseline and +10 MiB
        # across cycles (probe of 200 cycles, 2026-12-05). A fixed threshold removes that
        # allocator noise; 800 cycles then plateaued at +2.4 MiB with no linear growth. The leak
        # assertion below is unchanged.
        env["GLIBC_TUNABLES"] = ":".join(filter(None, (env.get("GLIBC_TUNABLES"),
                                                         "glibc.malloc.mmap_threshold=1048576")))
    if args.sanitized:
        for name in ("ASAN_OPTIONS", "UBSAN_OPTIONS"):
            env[name] = ":".join(filter(None, (env.get(name), "halt_on_error=1")))

    with ExitStack() as stack:
        if args.mode == "gpu-failure":
            process = stack.enter_context(start_shell(args.shell, env, log))
            result = process.wait(timeout=timeout)
            assert result > 0, f"expected a controlled failure, got exit status {result}"
            assert "JGT-GPU-001" in log.read_text(), "missing EGL initialization diagnostic"
            return

        if args.mode in ("lifecycle", "fractional", "ledger-pressure", "wallpaper-reconfigure",
                         "notifications_dock_wallpaper", "launcher_pickers", "studio_settings",
                         "clipboard_history"):
            sway = Sway(wait_for(lambda _: sway_socket(runtime), "private Sway IPC socket", timeout))
            assert set(sway.outputs()) == {OUTPUT}, "expected one initial headless output"
            if args.mode == "lifecycle" and not sway.has_capability(1):
                pointer = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM))
                enable_virtual_pointer(pointer, wayland, timeout)
                wait_for(lambda _: sway.has_capability(1), "pointer capability on seat0", timeout)
        if args.mode == "notifications_dock_wallpaper":
            if not shutil.which("dbus-daemon"):
                raise Skip("dbus-daemon unavailable")
            sys.path.insert(0, str(Path(__file__).parent / "dbus"))
            try:
                import mock_notifications as mock
            except SystemExit as error:
                if error.code == 77:
                    raise Skip("notification mock dependencies unavailable") from error
                raise
            finally:
                sys.path.pop(0)
            session = stack.enter_context(desktop_test_bus(runtime / "session-bus", timeout))
            system = stack.enter_context(desktop_test_bus(runtime / "system-bus", timeout))
            env.update(DBUS_SESSION_BUS_ADDRESS=session, DBUS_SYSTEM_BUS_ADDRESS=system)
            mock.DBusGMainLoop(set_as_default=True)
            client = stack.enter_context(closing(mock.dbus.bus.BusConnection(session)))
            sock = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM))
            pointer = OutputPointer(sock, wayland, OUTPUT, timeout)
            wait_for(lambda _: sway.has_capability(1), "pointer capability on seat0", timeout)
            desktop_test_config(runtime)
        workspace_output = OUTPUT
        if args.mode == "control_center_and_osd":
            try:
                env.update(desktop_fixture.provision(stack, runtime, env))
            except desktop_fixture.FixtureUnavailable as error:
                raise Skip(str(error)) from error
            sway = Sway(wait_for(lambda _: sway_socket(runtime), "private Sway IPC socket", timeout))
            pointer = OutputPointer(stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)),
                                    wayland, OUTPUT, timeout)
            keyboard = VirtualKeyboard(stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)),
                                       wayland, timeout)
            wait_for(lambda _: sway.has_capability(1) and sway.has_capability(2),
                     "private pointer and keyboard", timeout)
        if args.mode in ("launcher_pickers", "studio_settings"):
            if args.mode == "launcher_pickers":
                record, recorder, env["XDG_DATA_DIRS"] = launcher_fixture(runtime)
            pointer = OutputPointer(stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)),
                                    wayland, OUTPUT, timeout)
            keyboard = VirtualKeyboard(stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)),
                                       wayland, timeout)
            wait_for(lambda _: sway.has_capability(1) and sway.has_capability(2),
                     "private pointer and keyboard", timeout)
        if args.mode == "ledger-pressure":
            if not args.preload or not Path(args.preload).is_file():
                raise Skip("the no-viewporter preload library is unavailable")
            env["LD_PRELOAD"] = args.preload
            large = add_large_outputs(sway, 2, timeout)
        if args.mode == "fractional":
            test_wire_damage_id_reuse(runtime / "wire-damage-id-reuse.log")
            # Only the shell connected to the private compositor and fake niri emits this trace.
            env["WAYLAND_DEBUG"] = "client"
            workspace_output = add_scaled_output(sway, timeout)
            sock = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM))
            pointer = OutputPointer(sock, wayland, workspace_output, timeout)
            wait_for(lambda _: sway.has_capability(1), "pointer capability on seat0", timeout)
            sock = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM))
            keyboard = VirtualKeyboard(sock, wayland, timeout)
            wait_for(lambda _: sway.has_capability(2), "keyboard capability on seat0", timeout)

        if args.mode == "corrupt-config":
            config, invalid = corrupt_config()
        else:
            path = runtime / "fake-niri.sock"
            app_ids = ("اختبار",) if args.mode == "unicode" else ("test-a", "test-b")
            fake = stack.enter_context(closing(FakeNiri(workspace_output, 1280, 720, app_ids)))
            fake.start(path)
            env["NIRI_SOCKET"] = str(path)

        notify_path = runtime / "notify.sock"
        notify = stack.enter_context(private_socket(socket.SOCK_DGRAM, notify_path))
        env["NOTIFY_SOCKET"] = str(notify_path)
        check_startup = args.mode == "fractional"
        process = stack.enter_context(start_shell(args.shell, env, log, stats=check_startup))
        wait_ready(notify, process, timeout)

        def expect(predicate, description, timeout=timeout):
            return wait_status(runtime, process, predicate, description, timeout)

        if check_startup:
            initial_outputs = set(sway.outputs())
            status = expect(lambda item: rendered_outputs(item, initial_outputs)
                            and item["startup"]["first_presentation"] is not None,
                            "first presentation of all initial surfaces")
            startup = status["startup"]
            sample = startup["first_presentation"]
            assert sample["views"] == sum(item["surfaces"] for item in outputs(status).values()), sample
            assert sample["ns"] > 0 and sample["proxy"] is False, sample

        if args.mode == "lifecycle":
            interact(sway, sway.outputs()[OUTPUT], fake, expect)
            assert_settled_idle(expect)
            hotplug_cycles(sway, process, expect, args.sanitized)
            replacement = stack.enter_context(closing(FakeNiri(OUTPUT, 1280, 720, ("test-reconnected",))))
            niri_loss_and_recovery(fake, replacement, path, expect)
        elif args.mode == "fractional":
            buffer_sizes = interact_scaled(sway, workspace_output, pointer, keyboard, fake, runtime, log, expect,
                                           timeout)
            assert_settled_idle(expect)
        elif args.mode == "ledger-pressure":
            ledger_pressure(sway, large, log, expect)
        elif args.mode == "wallpaper-reconfigure":
            wallpaper_reconfigure(sway, process, expect)
        elif args.mode == "control_center_and_osd":
            fixture_env = dict(env)
            fixture_env.pop("__EGL_VENDOR_LIBRARY_FILENAMES", None)
            control_center_and_osd(args, fixture_env, sway, fake, pointer, keyboard, expect, timeout)
            assert "PRIVATE_MOCK_TRACK_" not in log.read_text()
        elif args.mode == "monitor-layout-privacy":
            monitor_layout_and_privacy(fake, expect)
        elif args.mode == "launcher_pickers":
            launcher_env = dict(env)
            launcher_env.pop("__EGL_VENDOR_LIBRARY_FILENAMES", None)
            launcher_pickers(args, launcher_env, pointer, keyboard, record, recorder, log, expect, timeout)
        elif args.mode == "clipboard_history":
            if not shutil.which("wl-copy"):
                raise Skip("wl-copy unavailable")
            copy_env = dict(env)
            copy_env.pop("__EGL_VENDOR_LIBRARY_FILENAMES", None)
            clipboard_history(copy_env, log, expect, timeout)
        elif args.mode == "studio_settings":
            panel_env = dict(env)
            panel_env.pop("__EGL_VENDOR_LIBRARY_FILENAMES", None)
            studio_settings(args, panel_env, pointer, keyboard, log, expect, timeout)
        elif args.mode == "notifications_dock_wallpaper":
            notifications_dock_wallpaper(runtime, fake, pointer, sway.outputs()[OUTPUT], expect, timeout, client, mock)
        elif args.mode == "corrupt-config":
            status = expect(lambda item: item["ready"] and outputs(item).get(OUTPUT, {}).get("bar_frames", 0) > 0
                            and outputs(item)[OUTPUT]["surfaces"] == 2 and outputs(item)[OUTPUT]["dock_trigger"],
                            "default shell surfaces and hidden dock")
            assert outputs(status)[OUTPUT]["bar_height"] == 40 and not status["safe_mode"], status
            check_invalid_archive(config, invalid)
            assert "JGT-CONFIG-001" in log.read_text(), "missing invalid config diagnostic"
        else:
            status = expect(lambda item: desktop_matches(item, 1), "rendered non-Latin app label with positive width")
            assert status["theme"]["id"] == "builtin:dracula", status["theme"]
            assert status["theme"]["text_scale"] == 1.25 and status["theme"]["high_contrast"], status["theme"]
            state = Path(os.environ["XDG_STATE_HOME"]) / "jgt-shell/theme"
            assert state.is_dir() and stat.S_IMODE(state.stat().st_mode) == 0o700, "private theme state directory"

        process.send_signal(signal.SIGTERM)
        assert process.wait(timeout=timeout) == 0, f"SIGTERM produced exit status {process.returncode}"
        if args.mode == "studio_settings":
            studio_quota(args.shell, env, runtime, log.with_name("desktop-studio-quota.log"), timeout)
        if args.mode == "notifications_dock_wallpaper":
            shell_log = log.read_text()
            assert "jgt-private-notification-summary" not in shell_log and "A & B" not in shell_log
        if check_startup:
            payloads = (json.loads(line) for line in log.read_text().splitlines() if line.startswith("{"))
            stats = next((payload for payload in payloads if "frames_rendered" in payload), {})
            assert stats.get("startup") == startup, stats
        if args.mode == "fractional":
            assert_bar_wire_damage(log, buffer_sizes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("shell")
    parser.add_argument("mode", choices=("lifecycle", "fractional", "corrupt-config", "gpu-failure", "unicode",
                                         "ledger-pressure", "wallpaper-reconfigure", "monitor-layout-privacy",
                                         "control_center_and_osd", "notifications_dock_wallpaper",
                                         "launcher_pickers", "studio_settings", "clipboard_history"))
    parser.add_argument("--mesa-vendor", required=True)
    parser.add_argument("--jgtctl")
    parser.add_argument("--sanitized", action="store_true")
    parser.add_argument("--preload", help="test-only LD_PRELOAD library (ledger-pressure)")
    args = parser.parse_args()
    runtime, wayland = runtime_paths()
    log = runtime / "shell-e2e.log"
    try:
        if (args.mode in ("lifecycle", "fractional", "ledger-pressure", "wallpaper-reconfigure",
                           "control_center_and_osd", "notifications_dock_wallpaper", "launcher_pickers",
                           "studio_settings", "clipboard_history")
                and not shutil.which("swaymsg")):
            raise Skip("swaymsg unavailable")
        run(args, runtime, wayland, log)
    except Skip as error:
        print(f"SKIP: {error}", file=sys.stderr)
        return 77
    except Exception:
        for path in (log, runtime / "sway.log", *runtime.glob("desktop-*.log")):
            if path.is_file():
                print(f"--- {path.name} ---\n{path.read_text(errors='replace')}", file=sys.stderr)
        raise
    return 0


def test_config_contract(shell, jgtctl):
    title = "private-window-title-marker - Editor"

    class TitledNiri(FakeNiri):
        def initial_events(self):
            events = super().initial_events()
            windows, = (event["WindowsChanged"]["windows"] for event in events if "WindowsChanged" in event)
            windows[0]["title"] = title
            return events

    runtime, wayland = runtime_paths()
    with private_socket(socket.SOCK_STREAM, runtime / "bind-probe"):
        pass
    if not shutil.which("swaymsg"):
        raise Skip("swaymsg unavailable")
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
    config.parent.mkdir(mode=0o700)
    promoted = (Path(os.environ["XDG_STATE_HOME"])
                / "jgt-shell/backups/config.last-known-good.json")
    log = runtime / "shell-e2e.log"
    env = dict(os.environ, LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe", LP_NUM_THREADS="2")
    for name in ("NOTIFY_SOCKET", "WAYLAND_SOCKET", "__EGL_VENDOR_LIBRARY_FILENAMES"):
        env.pop(name, None)
    with start_shell(shell, env, log, safe_mode=True) as process:
        status = wait_status(runtime, process, lambda item: item["ready"], "Safe Mode shell ready", 8)
        assert status["safe_mode"] and status["theme"]["id"] == "builtin:jgt-dark", status
        assert status["studio"]["file_action"] is None, status
        for method, params in (("studio.toggle", {}), ("settings.toggle", {}),
                               ("studio.import", {"path": str(runtime / "unused.json"), "install": True}),
                               ("studio.export", {"id": "builtin:nord"})):
            shell_request(runtime, 5, method, params, expected_error="JGT-IPC-002")
    # Safe Mode neither creates nor rewrites theme selection state (its log fallback may still write).
    assert not (Path(env["XDG_STATE_HOME"]) / "jgt-shell/theme").exists()
    sway = Sway(wait_for(lambda _: sway_socket(runtime), "private Sway IPC socket", 5))
    with ExitStack() as stack:
        if not sway.has_pointer():
            pointer = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM))
            enable_virtual_pointer(pointer, wayland, 5)
            wait_for(lambda _: sway.has_pointer(), "virtual pointer", 5)
        rect = sway.outputs()[OUTPUT]
        for position in ("top", "bottom"):
            document = {"schemaVersion": 1, "bar": {"position": position, "height": 48},
                        "dock": {"enabled": False}, "graphics": {"softwareRendering": "allow"},
                        "diagnostics": {"verbosity": {"graphics": "error", "desktop": "info"}}}
            config.write_text(json.dumps(document))
            with closing(TitledNiri(OUTPUT, 1280, 720, ("test-a", "test-b"))) as fake:
                path = runtime / "fake-niri-config.sock"
                fake.start(path)
                env["NIRI_SOCKET"] = str(path)
                with start_shell(shell, env, log) as process:
                    status = wait_status(runtime, process, lambda item: (
                        item["ready"] and item["niri"]["link"] == "ready"
                        and outputs(item)[OUTPUT]["workspaces"] == 2), "configured bar", 8)
                    assert outputs(status)[OUTPUT]["bar_height"] == 48, status
                    assert status["graphics_health"]["state"] == "Ready", status
                    y = rect["y"] + (24 if position == "top" else rect["height"] - 24)
                    with sway.press(rect["x"] + 60, y):
                        pass
                    wait_for(lambda _: fake.received_actions(), f"workspace action on {position} bar", 5)
                    assert fake.received_actions() == EXPECTED_ACTIONS, fake.received_actions()
                    logged = log.read_text()
                    assert '"module":"desktop"' in logged
                    assert '"egl_vendor"' not in logged
                    assert title not in logged
                    if position == "top":
                        assert not promoted.exists(), "configuration was promoted before the healthy interval"
                        result = subprocess.run([jgtctl, "doctor", "--json"], env=env, text=True,
                                                capture_output=True, timeout=5)
                        doctor = json.loads(result.stdout)
                        assert doctor["schema"] == "jgt.doctor.v2" and doctor["exitCode"] == result.returncode, doctor
                        checks = {entry["id"]: entry for entry in doctor["checks"]}
                        graphics = checks["graphics.shell-health"]["observed"]
                        assert graphics["state"] == "Ready" and graphics["recovery"]["attempt"] == 0, doctor
                        assert graphics["cause"] == status["graphics_health"]["cause"], doctor
                        assert graphics["recovery"] == status["graphics_health"]["recovery"], doctor
                        assert graphics["vendorSelection"] == status["egl_selection"], doctor
                        assert checks["graphics.egl-gles"]["status"] == "skipped", doctor
                        assert checks["wayland.socket"]["observed"]["connectable"], doctor
                        assert checks["niri.version"]["observed"]["version"] == "26.04", doctor
                        wait_for(lambda _: promoted.exists(), "last-known-good promotion", 15, process)
                        assert json.loads(promoted.read_text()) == document
                    process.terminate()
                    assert process.wait(timeout=5) == 0


def test_graphics_recovery(shell, fault_library):
    runtime, _ = runtime_paths()
    with private_socket(socket.SOCK_STREAM, runtime / "bind-probe"):
        pass
    log = runtime / "shell-e2e.log"
    env = dict(os.environ, LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe", LP_NUM_THREADS="2",
               LD_PRELOAD=fault_library)
    for name in ("NIRI_SOCKET", "NOTIFY_SOCKET", "WAYLAND_SOCKET", "__EGL_VENDOR_LIBRARY_FILENAMES"):
        env.pop(name, None)
    history_path = Path(env["XDG_STATE_HOME"]) / "jgt-shell/recovery.jsonl"

    def graphics_history():
        return [entry for entry in map(json.loads, history_path.read_text().splitlines())
                if entry["strategy"] == "graphics-recreation"]

    for fault in ("context-once", "bad-surface-once"):
        env["JGT_TEST_EGL_SWAP_FAULT"] = fault
        with start_shell(shell, env, log) as process:
            status = wait_status(runtime, process, lambda item: item["ready"], "recovered shell", 8)
            assert status["graphics_health"]["recovery"] == {"attempt": 1, "result": "succeeded"}, status
            assert status["health"]["graphics"] == status["graphics_health"], status
            process.terminate()
            assert process.wait(timeout=5) == 0
        assert graphics_history()[-1]["result"] == "succeeded", graphics_history()
    for fault, code in (("context-twice", "JGT-GPU-003"), ("bad-surface", "JGT-GPU-007")):
        env["JGT_TEST_EGL_SWAP_FAULT"] = fault
        with start_shell(shell, env, log) as process:
            assert process.wait(timeout=8) == 1, (fault, process.returncode)
        assert any(line.startswith(code + " ") for line in log.read_text().splitlines()), fault
        assert '"attempt":1,"result":"failed"' in log.read_text(), fault
        entry = graphics_history()[-1]
        assert (entry["code"], entry["attempt"], entry["result"]) == (code, 1, "failed"), entry


if __name__ == "__main__":
    extra_tests = {"config-contract": test_config_contract, "graphics-recovery": test_graphics_recovery}
    if len(sys.argv) == 4 and sys.argv[2] in extra_tests:
        try:
            extra_tests[sys.argv[2]](sys.argv[1], sys.argv[3])
        except Skip as error:
            print(f"SKIP: {error}", file=sys.stderr)
            sys.exit(77)
    else:
        if len(sys.argv) > 2 and sys.argv[2] in ("lifecycle", "fractional"):
            # These modes click the top bar at fixed surface coordinates; the schema default is bottom.
            config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
            config.parent.mkdir(mode=0o700, exist_ok=True)
            config.write_text('{"schemaVersion":1,"bar":{"position":"top"},"dock":{"autoHide":false}}')
        elif len(sys.argv) > 2 and sys.argv[2] == "wallpaper-reconfigure":
            config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
            config.parent.mkdir(mode=0o700, exist_ok=True)
            image = Path(os.environ["XDG_DATA_HOME"]) / "wallpaper.png"
            image.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
            write_png(image, 1280, 720)
            config.write_text(json.dumps({"schemaVersion": 1, "profiles": {"graphics": {"mode": "lite"}},
                                          "wallpaper": {"path": str(image)}}))
        elif len(sys.argv) > 2 and sys.argv[2] == "monitor-layout-privacy":
            config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
            config.parent.mkdir(mode=0o700, exist_ok=True)
            config.write_text(json.dumps({"schemaVersion": 1, "monitors": {
                MONITOR_KEY: {"bar": {"position": "top", "height": 48,
                                      "widgetOrder": ["privacy", "network", "clock", "workspaces"]},
                              "dock": {"enabled": False}}
            }}))
        elif len(sys.argv) > 2 and sys.argv[2] == "ledger-pressure":
            # The Lite profile has the smallest image ledger (ADR-0014).
            config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
            config.parent.mkdir(mode=0o700, exist_ok=True)
            config.write_text('{"schemaVersion":1,"profiles":{"graphics":{"mode":"lite"}},"dock":{"autoHide":false}}')
        elif len(sys.argv) > 2 and sys.argv[2] == "clipboard_history":
            config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
            config.parent.mkdir(mode=0o700, exist_ok=True)
            config.write_text('{"schemaVersion":1,"dock":{"autoHide":false},'
                              '"clipboard":{"enabled":true,"persist":true}}')
            state = clipboard_state()
            state.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
            seeded = {"kind": "text", "pinned": True, "bytes": CLIPBOARD_SEEDED.encode().hex()}
            state.write_text(json.dumps({"schemaVersion": 1, "entries": [seeded]}))
            state.chmod(0o600)
        elif len(sys.argv) > 2 and sys.argv[2] in ("unicode", "control_center_and_osd", "studio_settings"):
            # rendered_outputs() counts a mapped dock; the schema default hides it.
            config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
            config.parent.mkdir(mode=0o700, exist_ok=True)
            if sys.argv[2] == "unicode":
                # Startup theme and accessibility wiring: a non-default theme, larger text, high contrast.
                config.write_text('{"schemaVersion":1,"general":{"theme":"builtin:dracula"},"dock":{"autoHide":false},'
                                  '"accessibility":{"textScale":1.25,"highContrast":true}}')
            else:
                config.write_text('{"schemaVersion":1,"dock":{"autoHide":false}}')
        sys.exit(main())
