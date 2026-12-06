#!/usr/bin/env python3
"""Exercise the tray against isolated Python SNI and dbusmenu providers."""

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

WATCHER = "org.kde.StatusNotifierWatcher"
WATCHER_PATH = "/StatusNotifierWatcher"
ITEM = "org.kde.StatusNotifierItem"
FIRST = "org.jgt.Test.TrayItem"
SECOND = "org.jgt.Test.TraySecond"
MENU = "com.canonical.dbusmenu"
PROPERTIES = "org.freedesktop.DBus.Properties"
CONTROL = "org.jgt.Test.Tray"
CONTROL_PATH = "/org/jgt/Test/Tray"


def own(bus, name, extra_flags=0):
    if bus.request_name(name, dbus.bus.NAME_FLAG_DO_NOT_QUEUE | extra_flags) != dbus.bus.REQUEST_NAME_REPLY_PRIMARY_OWNER:
        raise RuntimeError("Could not request mock name")


class Item(dbus.service.Object):
    def __init__(self, bus, path, item_id, menu="/"):
        super().__init__(bus, path)
        self.item_id = item_id
        self.title = "PRIVATE_TRAY_INITIAL"
        self.menu = menu
        self.width = 1
        self.reads = 0
        self.actions = []

    @dbus.service.method(PROPERTIES, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        if interface != ITEM:
            raise ValueError("Unexpected item interface")
        self.reads += 1
        icon = dbus.Array([(dbus.Int32(self.width), dbus.Int32(1), dbus.ByteArray(b"\xff\x01\x02\x03"))],
                          signature="(iiay)")
        tooltip = dbus.Struct(("mock-icon", dbus.Array([], signature="(iiay)"), "PRIVATE_TRAY_TOOLTIP", ""),
                              signature="sa(iiay)ss")
        return {"Id": self.item_id, "Title": self.title, "Status": "Active", "Category": "ApplicationStatus",
                "IconName": "mock-icon", "AttentionIconName": "mock-attention", "IconThemePath": "/mock/theme",
                "IconPixmap": icon, "ToolTip": tooltip, "Menu": dbus.ObjectPath(self.menu),
                "ItemIsMenu": dbus.Boolean(False)}

    @dbus.service.signal(ITEM, signature="")
    def NewTitle(self):
        pass

    @dbus.service.signal(ITEM, signature="")
    def NewIcon(self):
        pass

    @dbus.service.method(ITEM, in_signature="ii", out_signature="")
    def Activate(self, x, y):
        if (x, y) != (12, -9):
            raise ValueError("Unexpected coordinates")
        self.actions.append("activate")

    @dbus.service.method(ITEM, in_signature="ii", out_signature="")
    def SecondaryActivate(self, x, y):
        if (x, y) != (12, -9):
            raise ValueError("Unexpected coordinates")
        self.actions.append("secondary")

    @dbus.service.method(ITEM, in_signature="ii", out_signature="")
    def ContextMenu(self, x, y):
        if (x, y) != (12, -9):
            raise ValueError("Unexpected coordinates")
        self.actions.append("context")

    @dbus.service.method(ITEM, in_signature="is", out_signature="")
    def Scroll(self, delta, orientation):
        if (delta, orientation) != (-120, "vertical"):
            raise ValueError("Unexpected scroll")
        self.actions.append("scroll")


class Menu(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, "/Menu")
        self.clicked = 0
        self.revision = 12

    @dbus.service.method(MENU, in_signature="iias", out_signature="u(ia{sv}av)")
    def GetLayout(self, root, depth, keys):
        if (root, depth) != (0, 8) or set(keys) != {"label", "enabled", "visible", "toggle-state", "type"}:
            raise ValueError("Unexpected layout request")

        def node(item, properties, children=(), variant_level=1):
            return dbus.Struct((item, dbus.Dictionary(properties, signature="sv"),
                                dbus.Array(children, signature="v")), signature="ia{sv}av",
                               variant_level=variant_level)

        leaf = node(7, {"label": "PRIVATE_TRAY_LABEL", "toggle-state": dbus.Int32(1)})
        submenu = node(6, {"label": "PRIVATE_TRAY_SUBMENU"}, (leaf,))
        separator = node(8, {"type": "separator", "enabled": False})
        return dbus.UInt32(self.revision), node(0, {}, (submenu, separator), variant_level=0)

    @dbus.service.signal(MENU, signature="ui")
    def LayoutUpdated(self, revision, parent):
        pass

    @dbus.service.method(MENU, in_signature="isvu", out_signature="")
    def Event(self, item, event, data, timestamp):
        if (item, event, data, timestamp) != (7, "clicked", 0, 15):
            raise ValueError("Unexpected menu event")
        self.clicked += 1


class Watcher(dbus.service.Object):
    def __init__(self, bus, second):
        super().__init__(bus, WATCHER_PATH)
        self.second = second
        self.host = None
        self.keys = [FIRST]

    @dbus.service.method(WATCHER, in_signature="s", out_signature="", sender_keyword="sender")
    def RegisterStatusNotifierHost(self, service, sender):
        if not service.startswith("org.kde.StatusNotifierHost-") or self.connection.get_name_owner(service) != sender:
            raise ValueError("Unexpected host identity")
        self.host = service

    @dbus.service.method(PROPERTIES, in_signature="ss", out_signature="v")
    def Get(self, interface, name):
        if (interface, name) != (WATCHER, "RegisteredStatusNotifierItems") or not self.host:
            raise ValueError("Unexpected watcher property request")
        # A bare well-known name falls back to the default item path.
        return dbus.Array(self.keys, signature="s")

    @dbus.service.signal(WATCHER, signature="s")
    def StatusNotifierItemRegistered(self, key):
        pass

    @dbus.service.signal(WATCHER, signature="s")
    def StatusNotifierItemUnregistered(self, key):
        pass


class Fixture(dbus.service.Object):
    def __init__(self, address):
        self.address = address
        self.control = dbus.bus.BusConnection(address)
        self.watcher_bus = dbus.bus.BusConnection(address)
        self.first_bus = dbus.bus.BusConnection(address)
        self.second_bus = dbus.bus.BusConnection(address)
        super().__init__(self.control, CONTROL_PATH)
        own(self.control, CONTROL)
        own(self.first_bus, FIRST)
        own(self.second_bus, SECOND)
        own(self.watcher_bus, WATCHER, dbus.bus.NAME_FLAG_ALLOW_REPLACEMENT)
        self.first = Item(self.first_bus, "/StatusNotifierItem", "first", "/Menu")
        self.second = Item(self.second_bus, "/Custom", "second")
        self.menu = Menu(self.first_bus)
        self.watcher = Watcher(self.watcher_bus, self.second_bus.get_unique_name() + "/Custom")

    @dbus.service.method(CONTROL, in_signature="s", out_signature="")
    def Stage(self, step):
        if step == "register":
            if self.control.get_name_owner(WATCHER) != self.watcher_bus.get_unique_name():
                raise ValueError("The tray replaced the incumbent")
            self.watcher.keys.append(self.watcher.second)
            self.watcher.StatusNotifierItemRegistered(self.watcher.second)
        elif step == "unregister":
            self.watcher.keys.remove(self.watcher.second)
            self.watcher.StatusNotifierItemUnregistered(self.watcher.second)
        elif step == "title":
            self.first.title = "PRIVATE_TRAY_UPDATE"
            self.first.NewTitle()
            self.first.NewTitle()
        elif step == "oversized":
            self.second.width = 257
            self.second.NewIcon()
        elif step == "invalidate-menu":
            self.menu.LayoutUpdated(13, 0)
        elif step == "update-menu":
            self.menu.revision = 13
        elif step == "vanish":
            self.second.remove_from_connection()
            self.second_bus.close()
        elif step == "release":
            self.watcher_bus.release_name(WATCHER)
        elif step == "embedded-register":
            self.second_bus = dbus.bus.BusConnection(self.address)
            own(self.second_bus, SECOND)
            self.second = Item(self.second_bus, "/Custom", "second")
            for bus, arg in ((self.first_bus, FIRST), (self.second_bus, "/Custom")):
                bus.call_blocking(WATCHER, WATCHER_PATH, WATCHER, "RegisterStatusNotifierItem", "s", (arg,),
                                  timeout=2)
            items = self.control.call_blocking(WATCHER, WATCHER_PATH, PROPERTIES, "Get", "ss",
                                               (WATCHER, "RegisteredStatusNotifierItems"), timeout=2)
            if set(items) != {FIRST + "/StatusNotifierItem", self.second_bus.get_unique_name() + "/Custom"}:
                raise ValueError("Unexpected embedded watcher item list")
            host = self.control.call_blocking(WATCHER, WATCHER_PATH, PROPERTIES, "Get", "ss",
                                              (WATCHER, "IsStatusNotifierHostRegistered"), timeout=2)
            if not host:
                raise ValueError("Embedded watcher has no registered host")
            try:
                self.second_bus.call_blocking(WATCHER, WATCHER_PATH, WATCHER, "RegisterStatusNotifierItem",
                                              "s", (FIRST,), timeout=2)
            except dbus.exceptions.DBusException as error:
                if error.get_dbus_name() != "org.freedesktop.DBus.Error.AccessDenied":
                    raise
            else:
                raise ValueError("Watcher accepted a registration from the wrong owner")
        else:
            raise ValueError("Unknown mock stage")

    @dbus.service.method(CONTROL, out_signature="")
    def CheckActions(self):
        if self.first.actions != ["activate", "secondary", "context", "scroll"] or self.menu.clicked != 1:
            raise ValueError("Unexpected gesture or menu click sequence")
        if self.first.reads != 2:
            raise ValueError("Expected one initial item read and one coalesced refresh")


def main(executable):
    address = os.environ.pop("DBUS_SESSION_BUS_ADDRESS", "")
    os.environ.pop("DBUS_SYSTEM_BUS_ADDRESS", None)
    if not address.startswith("unix:"):
        raise RuntimeError("dbus-run-session did not provide a private Unix address")
    DBusGMainLoop(set_as_default=True)
    fixture = Fixture(address)
    loop = GLib.MainLoop()
    with tempfile.TemporaryDirectory(prefix="jgt-tray-") as directory:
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
