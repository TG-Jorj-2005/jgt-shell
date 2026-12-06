#!/usr/bin/env python3
"""Exercise the fake-auth locker on the private headless Sway fixture."""
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
from pathlib import Path

from shell_e2e import Sway, VirtualKeyboard, runtime_paths, sway_socket, wait_for


TIMEOUT = 8
PASSWORD = (19, 18, 46)  # rec in VirtualKeyboard's keymap
UNLOCKED = bytes.fromhex("fa21e7")


def pixels(output, env):
    result = subprocess.run(["grim", "-s", "1", "-o", output, "-t", "ppm", "-"], env=env,
                            capture_output=True, timeout=3, check=True)
    magic, dimensions, maximum, data = result.stdout.split(b"\n", 3)
    assert magic == b"P6" and maximum == b"255", result.stdout[:80]
    width, height = map(int, dimensions.split())
    assert len(data) == width * height * 3, (width, height, len(data))
    return data


def lock_color(data):
    red, green, blue = data[:3]
    return 13 <= red <= 16 and 20 <= green <= 23 and 29 <= blue <= 33


def unlocked_color(data):
    return data[:3] == UNLOCKED


def rejected_color(data):
    # The rejected view draws its explanation in orange. Scan aligned RGB samples only.
    return any(red > 220 and 130 <= green <= 185 and 95 <= blue <= 145
               for red, green, blue in zip(data[::3], data[1::3], data[2::3]))


def show(sway, env, predicate, description, process=None):
    def check(_):
        outputs = sway.outputs()
        return bool(outputs) and all(predicate(pixels(name, env)) for name in outputs)

    wait_for(check, description, TIMEOUT, process)


def add_output(sway):
    before = set(sway.outputs())
    sway.command("create_output")
    added = wait_for(lambda _: set(sway.outputs()) - before, "new private output", TIMEOUT)
    assert len(added) == 1, added
    return next(iter(added))


def confirmed(log, process):
    wait_for(lambda _: b"locked" in log.read_bytes().splitlines(), "compositor locked event", TIMEOUT, process)


def type_keys(keyboard, keys):
    for key in (*keys, 28):
        keyboard.tap(key)


def with_locker(binary, mode, runtime, wayland, sway, env):
    sway.command("output", "*", "bg", "#fa21e7", "solid_color")
    if mode == "flow":
        add_output(sway)
    assert len(sway.outputs()) == (2 if mode == "flow" else 1)
    show(sway, env, unlocked_color, "unlocked marker on every output")

    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as peer:
        keyboard = VirtualKeyboard(peer, wayland, TIMEOUT)
        wait_for(lambda _: sway.has_capability(2), "virtual keyboard", TIMEOUT)
        log = runtime / "lock.log"
        with log.open("wb") as stream, subprocess.Popen(
                [binary, "--pam-service", "other"], env=env, stdout=stream, stderr=stream) as process:
            try:
                confirmed(log, process)
                show(sway, env, lock_color, "initial lock surfaces", process)
                if mode == "crash":
                    process.kill()
                    assert process.wait(timeout=TIMEOUT) == -signal.SIGKILL
                    # A second locker could succeed on an unlocked compositor too. Instead
                    # capture the abandoned lock, then require a solid compositor frame with
                    # no pixels from the previously observed, solid unlocked client.
                    def abandoned(data):
                        return data[:3] != UNLOCKED and data == data[:3] * (len(data) // 3)

                    show(sway, env, abandoned, "abandoned lock obscures the unlocked background")
                    return

                if mode == "editing":
                    keyboard.tap(46)
                    keyboard.tap(1)  # Escape discards the prefix.
                    type_keys(keyboard, (*PASSWORD, 46, 14))  # Backspace discards the extra character.
                    assert process.wait(timeout=TIMEOUT) == 0, log.read_text()
                    show(sway, env, unlocked_color, "compositor resumed normal output")
                    return

                hotplug = add_output(sway)
                assert len(sway.outputs()) == 3
                show(sway, env, lock_color, f"lock surface on {hotplug}", process)

                type_keys(keyboard, (46,))
                show(sway, env, rejected_color, "visible wrong-password rejection", process)
                show(sway, env, lock_color, "session stays locked after wrong password", process)
                wait_for(lambda _: all(not rejected_color(pixels(name, env)) for name in sway.outputs()),
                         "backoff ends", TIMEOUT, process)
                keyboard.tap(46)
                keyboard.tap(1)  # Escape must discard the prefix.
                type_keys(keyboard, PASSWORD)
                assert process.wait(timeout=TIMEOUT) == 0, log.read_text()
                show(sway, env, unlocked_color, "compositor resumed normal output")
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=TIMEOUT)


def main():
    binary, mode = sys.argv[1:]
    runtime, wayland = runtime_paths()
    assert "WAYLAND_SOCKET" not in os.environ
    assert b"JGT_LOCK_TEST_PASSWORD_FILE" in Path(binary).read_bytes(), "requires the test-auth build"
    env = dict(os.environ)
    fixture = runtime / "lock-test-password"
    fd = os.open(fixture, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    with os.fdopen(fd, "wb") as file:
        file.write(b"rec")
    env["JGT_LOCK_TEST_PASSWORD_FILE"] = str(fixture)

    if mode == "missing-pam":
        with tempfile.TemporaryDirectory(prefix="jgt-lock-missing-pam-", dir=runtime) as suffix:
            service = Path(suffix).name.lower()
            assert not (Path("/etc/pam.d") / service).exists()
            # If preflight accidentally reaches Wayland, the deliberately missing socket
            # makes that ordering error observable without sending a lock request.
            env["WAYLAND_DISPLAY"] = "missing-lock-preflight"
            result = subprocess.run([binary, "--pam-service", service], env=env, capture_output=True,
                                    timeout=TIMEOUT, check=False)
        assert result.returncode == 2 and b"JGT-LOCK-002" in result.stderr, result
        assert b"locked" not in result.stdout.splitlines(), result
        return 0

    assert mode in ("flow", "crash", "editing")
    if any(shutil.which(tool) is None for tool in ("swaymsg", "swaybg", "grim")) or not Path("/etc/pam.d/other").is_file():
        print("SKIP: requires swaymsg, swaybg, grim and an existing PAM service file for preflight", file=sys.stderr)
        return 77
    sway = Sway(wait_for(lambda _: sway_socket(runtime), "private Sway IPC socket", TIMEOUT))
    with_locker(binary, mode, runtime, wayland, sway, env)
    return 0


if __name__ == "__main__":
    sys.exit(main())
