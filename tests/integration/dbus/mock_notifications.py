#!/usr/bin/env python3
"""Exercise the notification server and bridge on a private dbus-run-session bus."""

import os
import select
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

NAME = "org.freedesktop.Notifications"
PATH = "/org/freedesktop/Notifications"
DAEMON = "org.freedesktop.DBus"
MAKO = "fr.emersion.Mako"


class Mako(dbus.service.Object):
    def __init__(self, connection):
        super().__init__(connection, "/fr/emersion/Mako")
        self.modes = ["default", "other"]
        self.dismissed = False

    @dbus.service.method(MAKO, in_signature="", out_signature="as")
    def ListModes(self):
        return self.modes

    @dbus.service.method(MAKO, in_signature="as", out_signature="")
    def SetModes(self, modes):
        self.modes = list(modes)

    @dbus.service.method(MAKO, in_signature="a{sv}", out_signature="")
    def DismissNotifications(self, options):
        self.dismissed = options == {"all": dbus.Boolean(True)}
        assert self.dismissed


def until(predicate):
    end = time.monotonic() + 5
    context = GLib.MainContext.default()
    while time.monotonic() < end:
        while context.pending():
            context.iteration(False)
        if predicate():
            return
        time.sleep(0.01)
    raise AssertionError("Private notification bus scenario timed out")


def marker(child, expected):
    until(lambda: select.select([child.stdout], [], [], 0)[0])
    assert child.stdout.readline().strip() == expected, f"Missing child marker {expected}"


def endpoint(client):
    return client.get_object(NAME, PATH, introspect=False)


def notify(server, summary, hints=None, actions=(), replace=0, timeout=0):
    return server.Notify("private-test-app", replace, "", summary, "<b>A &amp; B</b>", actions,
                         hints or {}, timeout, signature="susssasa{sv}i", dbus_interface=NAME)


def expect_error(name, code, call):
    try:
        call()
    except dbus.DBusException as error:
        assert error.get_dbus_name() == name
        assert error.get_dbus_message() == code
    else:
        raise AssertionError(f"Expected {code}")


def server_case(client, child, address):
    marker(child, "ready")
    server = endpoint(client)
    assert set(server.GetCapabilities(dbus_interface=NAME)) == {"body", "actions", "icon-static", "persistence"}
    assert server.GetServerInformation(dbus_interface=NAME)[3] == "1.2"
    invalid_args = "org.freedesktop.DBus.Error.InvalidArgs"
    expect_error(invalid_args, "JGT-DBUS-003",
                 lambda: server.GetCapabilities("wrong signature", signature="s", dbus_interface=NAME))

    events = []
    client.add_signal_receiver(lambda *args: events.append(("action", *args)), "ActionInvoked",
                               NAME, NAME, PATH)
    client.add_signal_receiver(lambda *args: events.append(("closed", *args)), "NotificationClosed",
                               NAME, NAME, PATH)
    hints = {
        "urgency": dbus.Byte(2), "resident": dbus.Boolean(True), "transient": dbus.Boolean(True),
        "action-icons": dbus.Boolean(False), "suppress-sound": dbus.Boolean(True),
        "category": dbus.String("fixture"), "desktop-entry": dbus.String("fixture"),
        "image-path": dbus.String("fixture"), "sound-file": dbus.String("fixture"),
        "sound-name": dbus.String("fixture"), "x": dbus.Int32(20), "y": dbus.Int32(22),
        "image-data": dbus.Struct((1, 1, 4, True, 8, 4, dbus.ByteArray(bytes((1, 2, 3, 4)))),
                                  signature="iiibiiay"),
        "vendor": dbus.Array([dbus.String("fixture")], signature="s"),
    }
    original = notify(server, "original")
    expect_error(invalid_args, "JGT-DBUS-003", lambda: notify(
        server, "malformed", {"image-data": dbus.String("wrong signature")}, replace=original))
    foreign = dbus.bus.BusConnection(address)
    try:
        expect_error("org.freedesktop.DBus.Error.Failed", "JGT-NOTIF-002", lambda:
                     endpoint(foreign).CloseNotification(original, signature="u", dbus_interface=NAME))
    finally:
        foreign.close()
    assert notify(server, "resident", hints, ["open", "Open"], original) == original
    until(lambda: ("action", original, "open") in events)
    assert ("closed", original, 2) not in events
    server.CloseNotification(original, signature="u", dbus_interface=NAME)
    until(lambda: ("closed", original, 3) in events)

    nonresident = notify(server, "invoke", actions=["open", "Open"])
    until(lambda: ("closed", nonresident, 2) in events)
    assert [event for event in events if event[1] == nonresident] == [
        ("action", nonresident, "open"), ("closed", nonresident, 2),
    ]
    dismissed = notify(server, "dismiss")
    until(lambda: ("closed", dismissed, 2) in events)
    retained = notify(server, "retain")
    cleared = notify(server, "dismiss-all")
    until(lambda: ("closed", retained, 2) in events and ("closed", cleared, 2) in events)

    expiring = notify(server, "expiring", timeout=40)
    until(lambda: ("closed", expiring, 1) in events)

    # Each malformed request reaches admission. Stay within the global refill rate
    # while making more unique connections than the server's admission table holds.
    for index in range(257):
        if index and index % 32 == 0:
            time.sleep(0.64)
        sender = dbus.bus.BusConnection(address)
        try:
            expect_error(invalid_args, "JGT-DBUS-003", lambda: notify(
                endpoint(sender), "malformed", {"image-data": dbus.String("wrong signature")}))
        finally:
            sender.close()
    notify(server, "finish")


def main(executable, scenario):
    address = os.environ.pop("DBUS_SESSION_BUS_ADDRESS", "")
    os.environ.pop("DBUS_SYSTEM_BUS_ADDRESS", None)
    if not address.startswith("unix:"):
        raise RuntimeError("dbus-run-session did not supply a private Unix address")
    DBusGMainLoop(set_as_default=True)
    client = dbus.bus.BusConnection(address)
    if scenario != "server":
        flags = dbus.bus.NAME_FLAG_DO_NOT_QUEUE | dbus.bus.NAME_FLAG_ALLOW_REPLACEMENT
        assert client.request_name(NAME, flags) == dbus.bus.REQUEST_NAME_REPLY_PRIMARY_OWNER
    mock = Mako(client) if scenario == "bridge" else None
    with tempfile.TemporaryDirectory(prefix="jgt-notifications-") as directory:
        env = os.environ.copy()
        for key in ("RUNTIME_DIR", "CONFIG_HOME", "STATE_HOME", "CACHE_HOME", "DATA_HOME"):
            location = os.path.join(directory, key.lower())
            os.mkdir(location, 0o700)
            env["XDG_" + key] = location
        child = subprocess.Popen([executable, address, scenario], env=env, text=True, stdout=subprocess.PIPE)
        try:
            if scenario == "server":
                server_case(client, child, address)
            elif scenario == "incumbent":
                marker(child, "occupied")
                daemon = client.get_object(DAEMON, "/org/freedesktop/DBus")
                assert daemon.GetNameOwner(NAME, dbus_interface=DAEMON) == client.get_unique_name()
                assert list(daemon.ListQueuedOwners(NAME, dbus_interface=DAEMON)) == [client.get_unique_name()]
                client.release_name(NAME)
                marker(child, "ready")
                notify(endpoint(client), "finish")
            else:
                marker(child, "bridge-complete")
                until(lambda: mock.dismissed)
                assert mock.modes == ["default", "other", "dnd"]
                assert client.get_name_owner(NAME) == client.get_unique_name()
            return child.wait(timeout=12)
        finally:
            if child.poll() is None:
                child.kill()
                child.wait()


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
