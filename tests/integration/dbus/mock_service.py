"""Shared private-bus harness for NetworkManager and BlueZ tests."""

import os
import subprocess
import sys
import tempfile

try:
    import dbus
    import dbus.exceptions
    import dbus.service
    from dbus.mainloop.glib import DBusGMainLoop
    from gi.repository import GLib
except ImportError as error:
    print(f"SKIP: D-Bus mock dependencies unavailable ({error})")
    sys.exit(77)

PROPS = "org.freedesktop.DBus.Properties"
CONTROL = "org.jgt.Test.Service"
CONTROL_PATH = "/org/jgt/Test/Service"


class Properties(dbus.service.Object):
    def __init__(self, bus, path, values):
        super().__init__(bus, path)
        self.values = values

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        return self.values[interface]

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, interface, name):
        return self.values[interface][name]

    @dbus.service.method(PROPS, in_signature="ssv")
    def Set(self, interface, name, value):
        if name not in self.values.get(interface, {}):
            raise dbus.exceptions.DBusException("unknown property",
                                                name="org.freedesktop.DBus.Error.UnknownProperty")
        self.change(interface, name, value)

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, invalidated):
        pass

    def change(self, interface, name, value):
        self.values[interface][name] = value
        self.PropertiesChanged(interface, {name: value}, [])


def run(provider_type, name, mode):
    address = os.environ.pop("DBUS_SESSION_BUS_ADDRESS", "")
    os.environ.pop("DBUS_SYSTEM_BUS_ADDRESS", None)
    if not address.startswith("unix:"):
        raise RuntimeError("private Unix D-Bus address required")

    DBusGMainLoop(set_as_default=True)
    control_bus = dbus.bus.BusConnection(address)

    def acquire(connection, bus_name):
        result = connection.request_name(bus_name, dbus.bus.NAME_FLAG_DO_NOT_QUEUE)
        if result != dbus.bus.REQUEST_NAME_REPLY_PRIMARY_OWNER:
            raise RuntimeError("could not own mock name " + bus_name)

    def start_provider():
        connection = dbus.bus.BusConnection(address)
        instance = provider_type(connection)
        acquire(connection, name)
        return connection, instance

    provider_bus, provider = start_provider()

    class Control(dbus.service.Object):
        @dbus.service.method(CONTROL, in_signature="s", out_signature="")
        def Step(self, step):
            nonlocal provider_bus, provider
            if step == "drop" and provider is not None:
                provider_bus.close()
                provider_bus = provider = None
            elif step == "rebind" and provider is None:
                provider_bus, provider = start_provider()
            elif provider is not None:
                provider.step(step)
            else:
                raise dbus.exceptions.DBusException("mock provider is absent")

    control = Control(control_bus, CONTROL_PATH)
    acquire(control_bus, CONTROL)
    loop = GLib.MainLoop()
    with tempfile.TemporaryDirectory(prefix="jgt-dbus-service-") as directory:
        env = os.environ.copy()
        for key in ("RUNTIME_DIR", "CONFIG_HOME", "STATE_HOME", "CACHE_HOME", "DATA_HOME"):
            path = os.path.join(directory, key.lower())
            os.mkdir(path, 0o700)
            env["XDG_" + key] = path
        with subprocess.Popen([sys.argv[1], address, mode], env=env) as child:
            def poll():
                if child.poll() is None:
                    return GLib.SOURCE_CONTINUE
                loop.quit()
                return GLib.SOURCE_REMOVE

            GLib.timeout_add(10, poll)
            loop.run()
            return child.returncode
