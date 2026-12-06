"""Isolated D-Bus and T4 PipeWire providers for the desktop surface test."""

from contextlib import contextmanager
import os
from pathlib import Path
import select
import shutil
import subprocess
import sys
import time


class FixtureUnavailable(Exception):
    pass


@contextmanager
def process(args, env, log, **kwargs):
    with log.open("wb") as stream, subprocess.Popen(args, env=env, stderr=stream, **kwargs) as child:
        try:
            yield child
        finally:
            if child.poll() is None:
                child.terminate()
                try:
                    child.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    child.kill()
                    child.wait()


def private_bus(stack, runtime, env, name):
    config = runtime / (name + ".conf")
    config.write_text(f"""<busconfig>
  <type>session</type>
  <listen>unix:path={runtime / (name + '.sock')}</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*"/>
    <allow receive_sender="*"/>
    <allow own="*"/>
  </policy>
</busconfig>""")
    daemon = stack.enter_context(process(
        ["dbus-daemon", "--nofork", "--print-address=1", "--config-file=" + str(config)], env,
        runtime / (name + ".log"), stdout=subprocess.PIPE, text=True))
    assert select.select([daemon.stdout], [], [], 5)[0], "private bus did not print its address"
    address = daemon.stdout.readline().strip()
    assert address.startswith("unix:path=" + str(runtime)), "missing private bus address"
    return address


def wait_path(path, child):
    deadline = time.monotonic() + 5
    while not path.exists():
        if child.poll() == 77:
            raise FixtureUnavailable("private D-Bus mock dependencies are unavailable")
        assert child.poll() is None and time.monotonic() < deadline, f"fixture failed to create {path.name}"
        time.sleep(0.02)


def provision(stack, runtime, env):
    for program in ("dbus-daemon", "busctl", "pipewire", "wireplumber", "pw-dump", "wpctl"):
        if shutil.which(program) is None:
            raise FixtureUnavailable(f"{program} unavailable")
    fixture_env = {key: env[key] for key in ("XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_STATE_HOME",
                                           "XDG_CACHE_HOME", "XDG_DATA_HOME")}
    home = runtime / "home"
    home.mkdir(mode=0o700)
    fixture_env.update(PATH="/usr/bin:/bin", HOME=str(home), LC_ALL="C", PIPEWIRE_RUNTIME_DIR=str(runtime),
                       GIO_USE_VFS="local", GVFS_DISABLE_FUSE="1")
    session = private_bus(stack, runtime, fixture_env, "desktop-session")
    system = private_bus(stack, runtime, fixture_env, "desktop-system")
    fixture_env.update(DBUS_SESSION_BUS_ADDRESS=session, DBUS_SYSTEM_BUS_ADDRESS=system)
    ready = runtime / "desktop-mocks.ready"
    mock = Path(__file__).with_name("dbus") / "mock_desktop.py"
    mocks = stack.enter_context(process([sys.executable, "-B", str(mock), session, system, str(ready)],
                                         fixture_env, runtime / "desktop-mocks.log"))
    wait_path(ready, mocks)

    pw_config = Path(env["XDG_CONFIG_HOME"]) / "pipewire" / "pipewire.conf.d"
    pw_config.mkdir(parents=True)
    (pw_config / "jgt-test.conf").write_text("""
context.properties = { support.dbus = false
                       module.jackdbus-detect = false }
context.objects = [
    { factory = adapter
      args = { factory.name = support.null-audio-sink
               node.name = jgt-test-sink
               media.class = Audio/Sink
               audio.position = [ FL FR ] }
    }
]
""")
    pipewire = stack.enter_context(process(["pipewire"], fixture_env, runtime / "desktop-pipewire.log"))
    wait_path(runtime / "pipewire-0", pipewire)
    policy = stack.enter_context(process(["wireplumber", "--profile", "policy"], fixture_env,
                                         runtime / "desktop-wireplumber.log"))
    deadline = time.monotonic() + 5
    while True:
        result = subprocess.run(["wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", "0.60"], env=fixture_env,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=2)
        if result.returncode == 0:
            break
        assert policy.poll() is None and time.monotonic() < deadline, "private default audio sink unavailable"
        time.sleep(0.05)
    return {key: fixture_env[key] for key in ("HOME", "PIPEWIRE_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS",
                                              "DBUS_SYSTEM_BUS_ADDRESS")}


def actions(env):
    name = "org.jgt.Test.Desktop"
    reply = subprocess.check_output(
        ["busctl", "--address=" + env["DBUS_SYSTEM_BUS_ADDRESS"], "call",
         name, "/org/jgt/Test/Desktop", name, "Actions"], env=env, text=True, timeout=2).split()
    assert reply[0] == "uu", reply
    return tuple(map(int, reply[1:]))
