#!/usr/bin/env python3
"""Exercise the tray against isolated Python SNI and dbusmenu providers."""

import os
import subprocess
import sys
import tempfile
import time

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
CROWDED = "org.jgt.Test.CrowdedTray"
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
        self.large = False
        self.reads = 0
        self.actions = []

    @dbus.service.method(PROPERTIES, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        if interface != ITEM:
            raise ValueError("Unexpected item interface")
        self.reads += 1
        icon = dbus.Array([(dbus.Int32(self.width), dbus.Int32(1), dbus.ByteArray(b"\xff\x01\x02\x03"))],
                          signature="(iiay)")
        tooltip_icons = dbus.Array([], signature="(iiay)")
        if self.large:
            image = (dbus.Int32(256), dbus.Int32(256), dbus.ByteArray(b"\xff\x01\x02\x03" * (256 * 256)))
            icon = dbus.Array([image] * 4, signature="(iiay)")
            tooltip_icons = icon
        tooltip = dbus.Struct(("mock-icon", tooltip_icons, "PRIVATE_TRAY_TOOLTIP", ""),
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
        self.crowded_bus = dbus.bus.BusConnection(address)
        own(self.crowded_bus, CROWDED)
        paths = [f"/Item{i:02}" for i in range(64)]
        self.crowded_items = [Item(self.crowded_bus, path, "crowded") for path in paths]
        self.watcher.keys = [CROWDED + path for path in paths] + self.watcher.keys
        self.extra = []
        self.large_items = []

    def register_item(self, bus, argument):
        bus.call_blocking(WATCHER, WATCHER_PATH, WATCHER, "RegisterStatusNotifierItem", "s", (argument,), timeout=2)

    def check_fd_rejected(self, destination, path, interface, method):
        with open(os.devnull, "rb") as descriptor:
            try:
                self.first_bus.call_blocking(destination, path, interface, method, "h",
                                             (dbus.types.UnixFd(descriptor.fileno()),), timeout=1)
            except dbus.exceptions.DBusException as error:
                if error.get_dbus_name() != "org.freedesktop.DBus.Error.NotSupported":
                    raise
            else:
                raise ValueError("FD-bearing message was accepted")

    @dbus.service.method(CONTROL, in_signature="s", out_signature="")
    def CheckNoFds(self, destination):
        self.check_fd_rejected(destination, CONTROL_PATH, CONTROL, "NoDescriptors")

    @dbus.service.method(CONTROL, in_signature="s", out_signature="")
    def Stage(self, step):
        if step == "close-crowded-owner":
            self.watcher.keys = [FIRST]
            for item in self.crowded_items:
                item.remove_from_connection()
            self.crowded_bus.close()
        elif step == "register":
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
            self.check_fd_rejected(WATCHER, WATCHER_PATH, WATCHER, "RegisterStatusNotifierItem")
            self.register_item(self.first_bus, FIRST)
            self.register_item(self.second_bus, "/Custom")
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
        elif step == "owner-limit":
            for i in range(7):
                path = f"/Extra{i}"
                self.extra.append(Item(self.first_bus, path, f"extra{i}"))
                self.register_item(self.first_bus, path)
            self.register_item(self.first_bus, FIRST)
            try:
                self.register_item(self.first_bus, "/OverLimit")
            except dbus.exceptions.DBusException as error:
                if error.get_dbus_name() != "org.freedesktop.DBus.Error.LimitsExceeded":
                    raise
            else:
                raise ValueError("Watcher accepted a ninth item from the same owner")
        elif step == "refresh-flood":
            owner_items = [self.first, *self.extra]
            self.flood_started = time.monotonic()
            self.flood_initial_reads = sum(item.reads for item in owner_items)
            rounds = 0

            def flood():
                nonlocal rounds
                for item in owner_items:
                    item.NewIcon()
                rounds += 1
                if rounds < 9:
                    return GLib.SOURCE_CONTINUE
                self.second.title = "PRIVATE_TRAY_FLOOD_DONE"
                self.second.NewTitle()
                return GLib.SOURCE_REMOVE

            GLib.timeout_add(75, flood)
        elif step == "large-items":
            for i in range(7):
                bus = dbus.bus.BusConnection(self.address)
                item = Item(bus, "/Large", f"large{i}")
                item.large = True
                self.large_items.append((bus, item))
                self.register_item(bus, "/Large")
        elif step == "pixel-overflow":
            owner_bus, _ = self.large_items[0]
            self.owner_overflow = Item(owner_bus, "/Overflow", "owner-overflow")
            self.register_item(owner_bus, "/Overflow")
            self.probe_bus = dbus.bus.BusConnection(self.address)
            self.probe = Item(self.probe_bus, "/Large", "global-overflow")
            self.probe.large = True
            self.register_item(self.probe_bus, "/Large")
        elif step == "release-pixels":
            bus, item = self.large_items[0]
            self.owner_overflow.remove_from_connection()
            item.remove_from_connection()
            bus.close()
        elif step == "refill-pixels":
            self.probe.NewIcon()
        else:
            raise ValueError("Unknown mock stage")

    @dbus.service.method(CONTROL, out_signature="")
    def CheckActions(self):
        if self.first.actions != ["activate", "secondary", "context", "scroll"] or self.menu.clicked != 1:
            raise ValueError("Unexpected gesture or menu click sequence")
        if self.first.reads != 2:
            raise ValueError("Expected one initial item read and one coalesced refresh")

    @dbus.service.method(CONTROL, out_signature="")
    def CheckRefreshLimit(self):
        elapsed = time.monotonic() - self.flood_started
        reads = self.first.reads + sum(item.reads for item in self.extra) - self.flood_initial_reads
        if not 0 < reads <= 8 + int(elapsed / 0.125) + 1:
            raise ValueError("Tray did not limit GetAll requests across the owner's paths")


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
