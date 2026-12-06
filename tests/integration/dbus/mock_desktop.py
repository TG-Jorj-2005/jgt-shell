"""Host existing desktop provider mocks on two explicitly supplied private buses."""

import sys
from pathlib import Path

from mock_service import dbus, DBusGMainLoop, GLib
import mock_bluez
import mock_mpris
import mock_network
import mock_power


CONTROL = "org.jgt.Test.Desktop"
PATH = "/org/jgt/Test/Desktop"


class Radio(mock_network.Network):
    def __init__(self, bus):
        super().__init__(bus)
        self.wifi_sets = 0

    @dbus.service.method("org.freedesktop.DBus.Properties", in_signature="ssv")
    def Set(self, interface, name, value):
        super().Set(interface, name, value)
        if interface == mock_network.NM and name == "WirelessEnabled":
            self.wifi_sets += 1


class Counts(dbus.service.Object):
    def __init__(self, bus, radio, media):
        super().__init__(bus, PATH)
        mock_mpris.acquire(bus, CONTROL)
        self.radio = radio
        self.media = media

    @dbus.service.method(CONTROL, out_signature="uu")
    def Actions(self):
        return dbus.UInt32(self.radio.wifi_sets), dbus.UInt32(self.media.second.play_pause_calls)


def main(session, system, ready):
    if not all(address.startswith("unix:") for address in (session, system)) or session == system:
        raise ValueError("two distinct private Unix buses required")
    DBusGMainLoop(set_as_default=True)
    system_bus = dbus.bus.BusConnection(system)
    radio = Radio(system_bus)
    bluez = mock_bluez.Bluez(system_bus)
    mock_mpris.acquire(system_bus, mock_network.NM)
    mock_mpris.acquire(system_bus, "org.bluez")
    power = mock_power.Fixture(system)
    power.Stage("start-modern")
    media = mock_mpris.Fixture(session)
    media.first.change({"PlaybackStatus": "Paused"})
    media.second.change({"PlaybackStatus": "Playing"})
    counts = Counts(system_bus, radio, media)
    Path(ready).touch()
    GLib.MainLoop().run()
    return counts, bluez


if __name__ == "__main__":
    main(*sys.argv[1:])
