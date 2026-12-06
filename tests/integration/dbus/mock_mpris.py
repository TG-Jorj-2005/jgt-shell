#!/usr/bin/env python3
"""Run the MPRIS fixture on dbus-run-session's private bus."""

import os
import subprocess
import sys
import tempfile

try:
    import dbus
    import dbus.service
    from dbus.mainloop.glib import DBusGMainLoop
    from gi.repository import GLib
except ImportError as error:
    print(f"SKIP: D-Bus mock dependencies unavailable ({error})")
    sys.exit(77)

ROOT = "org.mpris.MediaPlayer2"
PLAYER = ROOT + ".Player"
PROPERTIES = "org.freedesktop.DBus.Properties"
PATH = "/org/mpris/MediaPlayer2"
CONTROL = "org.jgt.Test.Mpris"
CONTROL_PATH = "/org/jgt/Test/Mpris"


def acquire(connection, name):
    if connection.request_name(name, dbus.bus.NAME_FLAG_DO_NOT_QUEUE) != (
        dbus.bus.REQUEST_NAME_REPLY_PRIMARY_OWNER
    ):
        raise RuntimeError("Could not register fixture name")


def metadata(suffix):
    return dbus.Dictionary({
        "mpris:trackid": dbus.ObjectPath("/track/" + suffix),
        "xesam:title": "PRIVATE_MOCK_TRACK_" + suffix,
        "xesam:artist": dbus.Array(["fixture"], signature="s"),
        "xesam:album": "fixture",
        "mpris:length": dbus.Int64(20_000_000),
        "mpris:artUrl": "file:///fixture/art",
        "ignored:key": dbus.Array([dbus.UInt32(1)], signature="u"),
    }, signature="sv")


class Player(dbus.service.Object):
    def __init__(self, address, name, identity, status):
        self.bus_connection = dbus.bus.BusConnection(address)
        super().__init__(self.bus_connection, PATH)
        self.root = {"Identity": identity, "DesktopEntry": "fixture"}
        self.model = {
            "PlaybackStatus": status, "LoopStatus": "None", "Shuffle": False,
            "Volume": 1.5, "Rate": 1.0, "CanPlay": True, "CanPause": True,
            "CanGoNext": False, "CanGoPrevious": True, "CanSeek": True,
            "CanControl": True, "Metadata": metadata("initial"),
        }
        self.position = 4_000_000
        self.position_reads = 0
        self.play_pause_calls = 0
        self.next_calls = 0
        acquire(self.bus_connection, ROOT + "." + name)

    @dbus.service.method(PROPERTIES, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        if interface == ROOT:
            return self.root
        if interface == PLAYER:
            return self.model
        raise dbus.exceptions.DBusException("Unexpected interface")

    @dbus.service.method(PROPERTIES, in_signature="ss", out_signature="v")
    def Get(self, interface, name):
        if interface == PLAYER and name == "Position":
            self.position_reads += 1
            return dbus.Int64(self.position)
        return self.GetAll(interface)[name]

    @dbus.service.method(PROPERTIES, in_signature="ssv", out_signature="")
    def Set(self, interface, name, value):
        if interface != PLAYER or name != "Volume":
            raise dbus.exceptions.DBusException("Unexpected property")
        self.change({"Volume": value})

    @dbus.service.signal(PROPERTIES, signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, invalidated):
        pass

    @dbus.service.signal(PLAYER, signature="x")
    def Seeked(self, position):
        pass

    def change(self, fields):
        self.model.update(fields)
        self.PropertiesChanged(PLAYER, fields, [])

    @dbus.service.method(PLAYER, in_signature="", out_signature="")
    def PlayPause(self):
        self.play_pause_calls += 1
        status = "Paused" if self.model["PlaybackStatus"] == "Playing" else "Playing"
        self.change({"PlaybackStatus": status})

    @dbus.service.method(PLAYER, in_signature="", out_signature="")
    def Next(self):
        self.next_calls += 1

    @dbus.service.method(PLAYER, in_signature="x", out_signature="")
    def Seek(self, offset):
        self.position += offset
        self.Seeked(self.position)

    @dbus.service.method(PLAYER, in_signature="ox", out_signature="")
    def SetPosition(self, track, position):
        if track != self.model["Metadata"]["mpris:trackid"]:
            raise dbus.exceptions.DBusException("Unexpected track")
        self.position = position
        self.Seeked(position)


class Fixture(dbus.service.Object):
    def __init__(self, address):
        self.address = address
        self.bus_connection = dbus.bus.BusConnection(address)
        super().__init__(self.bus_connection, CONTROL_PATH)
        acquire(self.bus_connection, CONTROL)
        self.first = Player(address, "mock.instance1", "first", "Playing")
        self.second = Player(address, "mock.instance2", "second", "Paused")
        self.proxy = Player(address, "playerctld", "proxy", "Playing")
        # A second name for the same object must not create a duplicate player.
        acquire(self.first.bus_connection, ROOT + ".mock_alias")

    @dbus.service.method(CONTROL, in_signature="s", out_signature="")
    def Stage(self, step):
        if step == "update":
            self.second.change({"PlaybackStatus": "Playing", "Metadata": metadata("updated")})
        elif step == "seeked":
            self.second.Seeked(self.second.position)
        elif step == "bad":
            bad = dbus.Dictionary({"xesam:title": dbus.UInt32(1)}, signature="sv")
            self.second.change({"Metadata": bad})
        elif step == "restore":
            self.second.change({"Metadata": metadata("restored")})
        elif step == "drop-alias":
            self.first.bus_connection.release_name(ROOT + ".mock_alias")
        elif step in ("vanish-first", "vanish-second"):
            player = self.first if step == "vanish-first" else self.second
            player.remove_from_connection()
            player.bus_connection.close()
        elif step == "restart":
            self.second = Player(self.address, "mock.instance2", "restarted", "Playing")
        else:
            raise dbus.exceptions.DBusException("Unknown fixture stage")

    @dbus.service.method(CONTROL, in_signature="", out_signature="uuu")
    def Counts(self):
        return tuple(dbus.UInt32(count) for count in (
            self.second.play_pause_calls, self.second.next_calls, self.second.position_reads,
        ))


def main(executable):
    address = os.environ.pop("DBUS_SESSION_BUS_ADDRESS", "")
    os.environ.pop("DBUS_SYSTEM_BUS_ADDRESS", None)
    if not address.startswith("unix:"):
        raise RuntimeError("dbus-run-session did not supply a private Unix address")
    DBusGMainLoop(set_as_default=True)
    fixture = Fixture(address)
    loop = GLib.MainLoop()
    with tempfile.TemporaryDirectory(prefix="jgt-mpris-") as directory:
        env = os.environ.copy()
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "NIRI_SOCKET", "PIPEWIRE_REMOTE", "PIPEWIRE_RUNTIME_DIR"):
            env.pop(key, None)
        for key in ("RUNTIME_DIR", "CONFIG_HOME", "STATE_HOME", "CACHE_HOME", "DATA_HOME"):
            value = os.path.join(directory, key.lower())
            os.mkdir(value, 0o700)
            env["XDG_" + key] = value
        with subprocess.Popen([executable, fixture.address], env=env) as child:
            def poll():
                if child.poll() is None:
                    return GLib.SOURCE_CONTINUE
                loop.quit()
                return GLib.SOURCE_REMOVE

            GLib.timeout_add(10, poll)
            loop.run()
            return child.returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
