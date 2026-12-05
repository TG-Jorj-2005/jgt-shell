#!/usr/bin/env python3
"""Run mock power providers and the native test on the bus supplied by dbus-run-session."""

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

PROPERTIES = "org.freedesktop.DBus.Properties"
UPOWER = "org.freedesktop.UPower"
DEVICE = UPOWER + ".Device"
UPOWER_PATH = "/org/freedesktop/UPower"
DEVICE_PATH = UPOWER_PATH + "/devices/DisplayDevice"
MODERN = UPOWER + ".PowerProfiles"
LEGACY = "net.hadess.PowerProfiles"
CONTROL = "org.jgt.Test.Power"
CONTROL_PATH = "/org/jgt/Test/Power"
INCUMBENT = "org.jgt.Test.Incumbent"


def acquire(connection, name):
    flags = dbus.bus.NAME_FLAG_DO_NOT_QUEUE
    if name == INCUMBENT:
        flags |= dbus.bus.NAME_FLAG_ALLOW_REPLACEMENT
    if connection.request_name(name, flags) != dbus.bus.REQUEST_NAME_REPLY_PRIMARY_OWNER:
        raise RuntimeError(f"Could not own mock name {name}")


class PropertyObject(dbus.service.Object):
    def __init__(self, connection, path, interface, properties, names=()):
        super().__init__(connection, path)
        self.interface = interface
        self.properties = properties
        self.names = names
        self.set_count = 0

    @dbus.service.method(PROPERTIES, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        if interface != self.interface:
            raise dbus.exceptions.DBusException("Unknown interface")
        return self.properties

    @dbus.service.method(PROPERTIES, in_signature="ss", out_signature="v")
    def Get(self, interface, key):
        return self.GetAll(interface)[key]

    @dbus.service.method(PROPERTIES, in_signature="ssv", out_signature="")
    def Set(self, interface, key, value):
        if interface != self.interface or key != "ActiveProfile" or value not in self.names:
            raise dbus.exceptions.DBusException("Invalid profile request")
        self.set_count += 1
        self.update({key: value})

    @dbus.service.signal(PROPERTIES, signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, invalidated):
        pass

    def update(self, values, invalidated=()):
        self.properties.update(values)
        changed = {key: value for key, value in values.items() if key not in invalidated}
        self.PropertiesChanged(self.interface, changed, invalidated)


class Fixture(dbus.service.Object):
    def __init__(self, address):
        self.address = address
        self.control = dbus.bus.BusConnection(address)
        super().__init__(self.control, CONTROL_PATH)
        acquire(self.control, CONTROL)
        acquire(self.control, INCUMBENT)
        self.providers = {}
        self.delayed_reply = None
        self.start_upower(True, 42.5)

    def start_upower(self, on_battery, percentage):
        connection = dbus.bus.BusConnection(self.address)
        root = PropertyObject(connection, UPOWER_PATH, UPOWER, {"OnBattery": on_battery})
        display = PropertyObject(connection, DEVICE_PATH, DEVICE, {
            "IsPresent": True, "Type": dbus.UInt32(2), "State": dbus.UInt32(2),
            "Percentage": percentage, "TimeToEmpty": dbus.Int64(1200), "TimeToFull": dbus.Int64(0),
            "NativePath": "PRIVATE_MOCK_DEVICE_NAME",
        })
        acquire(connection, UPOWER)
        self.providers[UPOWER] = (connection, root, display)

    def start_profiles(self, name, path, names):
        connection = dbus.bus.BusConnection(self.address)
        profiles = dbus.Array([
            dbus.Dictionary({
                "Profile": profile, "Driver": "mock",
                "Ignored": dbus.Array([dbus.UInt32(1)], signature="u"),
            }, signature="sv") for profile in names
        ], signature="a{sv}")
        model = PropertyObject(connection, path, name, {
            "ActiveProfile": names[0], "Profiles": profiles,
        }, names)
        acquire(connection, name)
        self.providers[name] = (connection, model)

    def stop_provider(self, name):
        connection, *objects = self.providers.pop(name)
        for obj in objects:
            obj.remove_from_connection()
        connection.close()

    @dbus.service.method(CONTROL, in_signature="s", out_signature="")
    def Stage(self, step):
        if step == "update":
            _, root, display = self.providers[UPOWER]
            display.update({"Percentage": 57.0})
            root.update({"OnBattery": False}, ("OnBattery",))
        elif step == "bad-percentage":
            _, _, display = self.providers[UPOWER]
            display.PropertiesChanged(DEVICE, {"Percentage": "wrong wire type"}, [])
        elif step == "restore-percentage":
            _, _, display = self.providers[UPOWER]
            display.update({"Percentage": 58.0})
        elif step == "start-legacy":
            self.start_profiles(LEGACY, "/net/hadess/PowerProfiles", ("power-saver", "balanced"))
        elif step == "start-modern":
            self.start_profiles(MODERN, UPOWER_PATH + "/PowerProfiles", ("balanced", "performance"))
        elif step == "stop-upower":
            self.stop_provider(UPOWER)
        elif step == "restart-upower":
            self.start_upower(True, 75.0)
        elif step == "stop-modern":
            self.stop_provider(MODERN)
        elif step == "stop-legacy":
            self.stop_provider(LEGACY)
        elif step == "release-incumbent":
            self.control.release_name(INCUMBENT)
        else:
            raise dbus.exceptions.DBusException("Unknown test stage")

    @dbus.service.method(CONTROL, out_signature="u")
    def SetCount(self):
        return dbus.UInt32(sum(self.providers[name][1].set_count for name in (MODERN, LEGACY)))

    @dbus.service.method(CONTROL, out_signature="s", async_callbacks=("reply", "error"))
    def Hold(self, reply, error):
        self.delayed_reply = reply

    @dbus.service.method(CONTROL, in_signature="", out_signature="")
    def ReleaseDelayed(self):
        if self.delayed_reply is None:
            raise dbus.exceptions.DBusException("No delayed call arrived")
        reply, self.delayed_reply = self.delayed_reply, None
        reply("late reply")


def main(executable):
    address = os.environ.pop("DBUS_SESSION_BUS_ADDRESS", "")
    os.environ.pop("DBUS_SYSTEM_BUS_ADDRESS", None)
    if not address.startswith("unix:"):
        raise RuntimeError("dbus-run-session did not supply a private Unix address")

    DBusGMainLoop(set_as_default=True)
    fixture = Fixture(address)
    loop = GLib.MainLoop()
    with tempfile.TemporaryDirectory(prefix="jgt-dbus-") as directory:
        env = os.environ.copy()
        for key in ("RUNTIME_DIR", "CONFIG_HOME", "STATE_HOME", "CACHE_HOME", "DATA_HOME"):
            path = os.path.join(directory, key.lower())
            os.mkdir(path, 0o700)
            env["XDG_" + key] = path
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
