"""Soak the shell with niri reconnects and hostile IPC peers, then check that it did not leak.

Runs inside headless-sway.sh, against a private Sway, a private fake niri socket and the shell's
own IPC socket in the private runtime directory. It never touches the live session.
"""

import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import signal
import socket
import sys
import time

from fake_niri import FakeNiri
from shell_e2e import (OUTPUT, Skip, desktop_matches, outputs, private_socket, resources, runtime_paths,
                       shell_request, start_shell, wait_ready, wait_status)


MAX_REQUEST = 64 * 1024  # ipc::maxRequest
MAX_CONNECTIONS = 16  # ipc.cpp maxConnections
LOG_BURST = 8  # LoggerOptions::burst; one token refills per LoggerOptions::refillInterval (1 s)


def frame(value):
    data = value if isinstance(value, bytes) else json.dumps(value).encode()
    return len(data).to_bytes(4, "little") + data


HELLO = frame({"id": 1, "method": "hello", "params": {"min": 1, "max": 1}})
STATUS = frame({"id": 2, "method": "status", "params": {}})


def parse_frames(data):
    replies = []
    offset = 0
    while offset < len(data):
        assert len(data) - offset >= 4, f"reply stream ends inside a header: {bytes(data[offset:])!r}"
        size = int.from_bytes(data[offset:offset + 4], "little")
        assert 0 < size <= 1024 * 1024, f"invalid reply frame length {size}"
        body = data[offset + 4:offset + 4 + size]
        assert len(body) == size, "reply stream ends inside a frame"
        replies.append(json.loads(body))
        offset += 4 + size
    return replies


def exchange(path, payload, timeout):
    """Send a payload, half-close, and return every reply frame read before the server closes."""
    deadline = time.monotonic() + timeout
    data = bytearray()
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as peer:
        peer.settimeout(timeout)
        peer.connect(str(path))
        if payload:
            peer.sendall(payload)
        peer.shutdown(socket.SHUT_WR)
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError("the shell did not close the IPC connection in time")
            peer.settimeout(remaining)
            chunk = peer.recv(65536)
            if not chunk:
                break
            data.extend(chunk)
    return parse_frames(data)


def is_result(reply, request_id):
    return reply.get("id") == request_id and "result" in reply and "error" not in reply


def is_error(reply, request_id, code):
    return reply.get("id") == request_id and reply.get("error", {}).get("code") == code and "result" not in reply


def check_hello(reply):
    assert is_result(reply, 1) and reply["result"] == {"version": 1, "protocol": "jgt.ipc.v1"}, reply


# Each case sends one payload on a fresh connection and checks the complete reply stream. Every
# reconnect cycle runs each case once.
def case_status(replies):
    assert len(replies) == 2, replies
    check_hello(replies[0])
    assert is_result(replies[1], 2) and replies[1]["result"]["ready"], replies[1]


def case_malformed(replies):
    assert len(replies) == 2, replies
    check_hello(replies[0])
    assert is_error(replies[1], None, "JGT-IPC-004"), replies[1]


def case_truncated(replies):
    # Replies to complete requests before a frame cut off by end-of-stream are delivered (T9a).
    case_status(replies)


def case_truncated_body(replies):
    assert len(replies) == 1, replies
    check_hello(replies[0])


def case_unknown_method(replies):
    assert len(replies) == 2, replies
    check_hello(replies[0])
    assert is_error(replies[1], 2, "JGT-IPC-004"), replies[1]


def case_no_hello(replies):
    assert len(replies) == 1 and is_error(replies[0], 2, "JGT-IPC-003"), replies


def case_empty(replies):
    assert replies == [], replies


CASES = (
    ("status", HELLO + STATUS, case_status),
    ("malformed", HELLO + frame(b"[]"), case_malformed),
    ("invalid-json", HELLO + frame(b'{"id":2,'), case_malformed),
    ("unknown-method", HELLO + frame({"id": 2, "method": "no.such.method", "params": {}}), case_unknown_method),
    ("second-hello", HELLO + frame({"id": 2, "method": "hello", "params": {"min": 1, "max": 1}}),
     case_unknown_method),
    ("oversized-header", HELLO + (MAX_REQUEST + 1).to_bytes(4, "little"), case_malformed),
    ("zero-length", HELLO + (0).to_bytes(4, "little"), case_malformed),
    ("truncated-header", HELLO + STATUS + b"\x10", case_truncated),
    ("truncated-body", HELLO + (100).to_bytes(4, "little") + b"x" * 10, case_truncated_body),
    ("no-hello", STATUS, case_no_hello),
    ("empty", b"", case_empty),
)


def ipc_round(path, index, timeout):
    name, payload, check = CASES[index % len(CASES)]
    try:
        check(exchange(path, payload, timeout))
    except AssertionError as error:
        raise AssertionError(f"IPC case {name}: {error}") from error


def connection_limit(path, runtime, timeout):
    """Fill every connection slot, check that one more is refused, then release them all."""
    with ExitStack() as stack:
        held = []
        for _ in range(MAX_CONNECTIONS):
            peer = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_STREAM))
            peer.settimeout(timeout)
            peer.connect(str(path))
            held.append(peer)
        # The shell accepts in batches. A completed hello on every held peer proves it holds them all.
        for peer in held:
            peer.sendall(HELLO)
        for peer in held:
            data = bytearray()
            while len(data) < 4 or len(data) < 4 + int.from_bytes(data[:4], "little"):
                chunk = peer.recv(65536)
                assert chunk, "a held IPC peer was closed"
                data.extend(chunk)
            check_hello(parse_frames(data)[0])
        # The refused peer sends nothing: the shell may close it before a request could be written.
        replies = exchange(path, b"", timeout)
        assert len(replies) == 1 and is_error(replies[0], None, "JGT-IPC-005"), replies
    # Released slots are usable again once the shell has seen the closes.
    deadline = time.monotonic() + timeout
    while True:
        try:
            return shell_request(runtime, timeout, "status", {})
        except (AssertionError, RuntimeError, ConnectionError):
            if time.monotonic() >= deadline:
                raise
            time.sleep(0.05)


def disconnected(item):
    output = outputs(item).get(OUTPUT)
    return (item["ready"] and not item["compositor_available"]
            and item["niri"]["link"] in {"unavailable", "recovering"}
            and output is not None and output["surfaces"] == 3)


def settle(pid, baseline, sanitized, seconds=3.0):
    # Allocator and llvmpipe buffers can be released a moment after the last change. Sample until
    # the process is back within the limits or the time is up; persistent growth still fails.
    deadline = time.monotonic() + seconds
    while True:
        time.sleep(0.25)
        final = resources(pid)
        if within_limits(baseline, final, sanitized) or time.monotonic() >= deadline:
            return final


def within_limits(baseline, final, sanitized):
    return (abs(final[0] - baseline[0]) <= 1 and abs(final[1] - baseline[1]) <= 1
            and (sanitized or final[2] - baseline[2] < 2048))


def check_log_rate(log, offset, elapsed):
    """Every diagnostic is rate limited per (module, code): at most a burst plus one per second."""
    with log.open("rb") as stream:
        stream.seek(offset)
        lines = stream.read().decode(errors="replace").splitlines()
    counts = {}
    for line in lines:
        if line.startswith("{"):
            record = json.loads(line)
            key = (record["module"], record["code"])
            counts[key] = counts.get(key, 0) + 1
    limit = LOG_BURST + int(elapsed) + 1
    for key, count in counts.items():
        assert count <= limit, f"{count} log lines for {key} in {elapsed:.1f} s exceed the limit of {limit}"
    return counts


def soak(args, runtime, log):
    with private_socket(socket.SOCK_STREAM, runtime / "bind-probe"):
        pass
    (runtime / "bind-probe").unlink()
    if not Path(args.mesa_vendor).is_file():
        raise Skip("Mesa glvnd vendor file unavailable")
    timeout = 20 if args.sanitized else 8
    env = dict(os.environ, LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe", LP_NUM_THREADS="2",
               __EGL_VENDOR_LIBRARY_FILENAMES=args.mesa_vendor)
    for name in ("NIRI_SOCKET", "NOTIFY_SOCKET", "WAYLAND_SOCKET"):
        env.pop(name, None)
    if args.sanitized:
        for name in ("ASAN_OPTIONS", "UBSAN_OPTIONS"):
            env[name] = ":".join(filter(None, (env.get(name), "halt_on_error=1")))
    else:
        # Same fixed mmap threshold as shell_e2e.py: it removes glibc's dynamic-threshold RSS
        # noise around large llvmpipe buffers. The leak limit itself is unchanged.
        env["GLIBC_TUNABLES"] = ":".join(filter(None, (env.get("GLIBC_TUNABLES"),
                                                         "glibc.malloc.mmap_threshold=1048576")))

    # Keep the dock mapped (the schema default auto-hides it) so every cycle exercises the
    # same three surfaces as the Task 3 soak baseline.
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "jgt-shell/config.json"
    config.parent.mkdir(mode=0o700, exist_ok=True)
    config.write_text('{"schemaVersion":1,"dock":{"autoHide":false}}')

    with ExitStack() as stack:
        path = runtime / "fake-niri.sock"
        fake = stack.enter_context(closing(FakeNiri(OUTPUT, 1280, 720, ("soak-a", "soak-b"))))
        fake.start(path)
        env["NIRI_SOCKET"] = str(path)
        notify_path = runtime / "notify.sock"
        notify = stack.enter_context(private_socket(socket.SOCK_DGRAM, notify_path))
        env["NOTIFY_SOCKET"] = str(notify_path)
        process = stack.enter_context(start_shell(args.shell, env, log))
        wait_ready(notify, process, timeout)
        ipc = runtime / "jgt-shell/ipc.sock"

        def expect(predicate, description):
            return wait_status(runtime, process, predicate, description, timeout)

        expect(lambda item: desktop_matches(item, 2), "initial niri state")
        rounds = 0

        def cycle(index):
            nonlocal fake, rounds
            fake.close()
            expect(disconnected, f"niri unavailable (cycle {index})")
            count = 1 + index % 2
            fake = stack.enter_context(closing(FakeNiri(OUTPUT, 1280, 720,
                                                        tuple(f"soak-{index}-{n}" for n in range(count)))))
            fake.start(path)
            expect(lambda item: desktop_matches(item, count), f"niri state after reconnect (cycle {index})")
            for _ in CASES:
                ipc_round(ipc, rounds, timeout)
                rounds += 1

        # Warm up: the first reconnects and every IPC case allocate their one-time caches.
        for index in range(2):
            cycle(index)
        connection_limit(ipc, runtime, timeout)
        time.sleep(0.25)
        baseline = resources(process.pid)
        log_before = log.stat().st_size
        started = time.monotonic()
        for index in range(2, 2 + args.cycles):
            cycle(index)
            if index % 10 == 0:
                connection_limit(ipc, runtime, timeout)
        connection_limit(ipc, runtime, timeout)
        expect(lambda item: desktop_matches(item, 1 + (1 + args.cycles) % 2), "healthy desktop after the soak")
        final = settle(process.pid, baseline, args.sanitized)
        elapsed = time.monotonic() - started
        counts = check_log_rate(log, log_before, elapsed)
        print(f"{args.cycles} niri reconnects and {rounds} IPC rounds in {elapsed:.1f} s; "
              f"baseline -> final (FDs, threads, RSS KiB): {baseline} -> {final}; "
              f"log lines per (module, code): {sorted(counts.items())}")
        assert abs(final[0] - baseline[0]) <= 1, "file descriptor count did not return to baseline"
        assert abs(final[1] - baseline[1]) <= 1, "thread count did not return to baseline"
        # A 1,500-cycle probe (2026-12-06) rose by two steps of 1,028 KiB near cycles 400 and 800
        # and then stayed flat to cycle 1,500. gdb traced both steps to Mesa llvmpipe constant-upload
        # buffers (st_upload_constants), not JGT allocations. The default run stays far from this
        # limit. The sanitized run checks leaks directly: LeakSanitizer fails the exit status below.
        if not args.sanitized:
            assert final[2] - baseline[2] < 2048, "resident memory grew by at least 2 MiB"

        process.send_signal(signal.SIGTERM)
        assert process.wait(timeout=timeout) == 0, f"SIGTERM produced exit status {process.returncode}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("shell")
    parser.add_argument("--mesa-vendor", required=True)
    parser.add_argument("--cycles", type=int, default=40, help="measured niri reconnect cycles")
    parser.add_argument("--sanitized", action="store_true")
    args = parser.parse_args()
    if args.cycles < 1:
        parser.error("--cycles must be positive")
    runtime, _ = runtime_paths()
    log = runtime / "shell-soak.log"
    try:
        soak(args, runtime, log)
    except Skip as error:
        print(f"SKIP: {error}", file=sys.stderr)
        return 77
    except Exception:
        for path in (log, runtime / "sway.log"):
            if path.is_file():
                text = path.read_text(errors="replace")
                print(f"--- {path.name} (last 64 KiB) ---\n{text[-65536:]}", file=sys.stderr)
        raise
    return 0


if __name__ == "__main__":
    sys.exit(main())
