"""A private NetworkManager fixture for the native proxy."""

from mock_service import GLib, Properties, dbus, run

NM = "org.freedesktop.NetworkManager"
ROOT = "/org/freedesktop/NetworkManager"
DEVICE = NM + ".Device"
WIFI = DEVICE + ".Wireless"
AP = NM + ".AccessPoint"
ACTIVE = NM + ".Connection.Active"
SETTINGS = NM + ".Settings"
WLAN = ROOT + "/Devices/1"
ETHERNET = ROOT + "/Devices/2"
POINT = ROOT + "/AccessPoint/1"
EXTRA_POINT = ROOT + "/AccessPoint/2"
PRIMARY = ROOT + "/ActiveConnection/1"
ACTIVATED = ROOT + "/ActiveConnection/2"
SAVED = ROOT + "/Settings/1"


class Wireless(Properties):
    def __init__(self, bus, values):
        super().__init__(bus, WLAN, values)
        self.points = [POINT]
        self.delay_next_scan = False
        self.delayed_reply_sent = False

    @dbus.service.method(WIFI, out_signature="ao")
    def GetAllAccessPoints(self):
        return self.points

    @dbus.service.method(WIFI, in_signature="a{sv}", out_signature="", async_callbacks=("reply", "error"))
    def RequestScan(self, options, reply, error):
        if options:
            error(dbus.exceptions.DBusException("unexpected options"))
            return
        if self.delay_next_scan:
            self.delay_next_scan = False

            def late_reply():
                reply()
                self.delayed_reply_sent = True
                return GLib.SOURCE_REMOVE

            GLib.timeout_add(750, late_reply)
            return
        self.points.append(EXTRA_POINT)
        self.AccessPointAdded(EXTRA_POINT)
        reply()

    @dbus.service.signal(WIFI, signature="o")
    def AccessPointAdded(self, path):
        pass

    @dbus.service.signal(WIFI, signature="o")
    def AccessPointRemoved(self, path):
        pass


class Settings(Properties):
    @dbus.service.method(SETTINGS, out_signature="ao")
    def ListConnections(self):
        return [SAVED]


class SavedConnection(Properties):
    @dbus.service.method(SETTINGS + ".Connection", out_signature="a{sa{sv}}")
    def GetSettings(self):
        return {"connection": {"id": "fixture Wi-Fi", "type": "802-11-wireless"}}


class Network(Properties):
    def __init__(self, bus):
        super().__init__(bus, ROOT, {NM: {
            "State": dbus.UInt32(70), "Connectivity": dbus.UInt32(4),
            "WirelessEnabled": True, "WirelessHardwareEnabled": True, "NetworkingEnabled": True,
            "PrimaryConnection": dbus.ObjectPath(PRIMARY),
            "ActiveConnections": dbus.Array([PRIMARY], signature="o"),
        }})
        self.devices = [WLAN]
        self.wireless = Wireless(bus, {DEVICE: {"Interface": "wlan0", "DeviceType": dbus.UInt32(2),
                                                "State": dbus.UInt32(100)}})
        self.objects = [
            Properties(bus, ETHERNET, {DEVICE: {"Interface": "eth0", "DeviceType": dbus.UInt32(1),
                                               "State": dbus.UInt32(30)}}),
            Properties(bus, POINT, {AP: {"Ssid": dbus.ByteArray(b"\xffx"), "Strength": dbus.Byte(72),
                                        "Flags": dbus.UInt32(1), "WpaFlags": dbus.UInt32(0),
                                        "RsnFlags": dbus.UInt32(8)}}),
            Properties(bus, EXTRA_POINT, {AP: {"Ssid": dbus.ByteArray(b"fixture ap"), "Strength": dbus.Byte(50),
                                              "Flags": dbus.UInt32(0), "WpaFlags": dbus.UInt32(0),
                                              "RsnFlags": dbus.UInt32(0)}}),
            Properties(bus, PRIMARY, {ACTIVE: {"Id": "fixture", "Type": "802-11-wireless",
                                                "State": dbus.UInt32(2),
                                                "Connection": dbus.ObjectPath(ROOT + "/Settings/2")}}),
            Properties(bus, ACTIVATED, {ACTIVE: {"Connection": dbus.ObjectPath(SAVED)}}),
            SavedConnection(bus, SAVED, {}),
            Settings(bus, ROOT + "/Settings", {}),
        ]

    @dbus.service.method(NM, out_signature="ao")
    def GetDevices(self):
        return self.devices

    @dbus.service.method(NM, in_signature="ooo", out_signature="o")
    def ActivateConnection(self, connection, device, specific):
        if (connection, device, specific) != (SAVED, WLAN, "/"):
            raise dbus.exceptions.DBusException("unexpected activation")
        self.change(NM, "ActiveConnections", dbus.Array([PRIMARY, ACTIVATED], signature="o"))
        return ACTIVATED

    @dbus.service.method(NM, in_signature="o", out_signature="")
    def DeactivateConnection(self, connection):
        if connection != ACTIVATED:
            raise dbus.exceptions.DBusException("unexpected deactivation")
        self.change(NM, "ActiveConnections", dbus.Array([PRIMARY], signature="o"))

    @dbus.service.signal(NM, signature="o")
    def DeviceAdded(self, device):
        pass

    @dbus.service.signal(NM, signature="o")
    def DeviceRemoved(self, device):
        pass

    def step(self, step):
        if step == "change":
            self.change(NM, "Connectivity", dbus.UInt32(3))
        elif step == "add":
            self.devices.append(ETHERNET)
            self.DeviceAdded(ETHERNET)
        elif step == "remove":
            self.devices.remove(ETHERNET)
            self.DeviceRemoved(ETHERNET)
        elif step == "remove-ap":
            self.wireless.points.remove(EXTRA_POINT)
            self.wireless.AccessPointRemoved(EXTRA_POINT)
        elif step == "malformed":
            self.PropertiesChanged(NM, {"WirelessEnabled": "wrong"}, [])
        elif step == "delay-scan":
            self.wireless.delay_next_scan = True
        elif step == "check-late-reply":
            if not self.wireless.delayed_reply_sent:
                raise dbus.exceptions.DBusException("delayed reply was not sent")
        else:
            raise dbus.exceptions.DBusException("unknown step")


if __name__ == "__main__":
    raise SystemExit(run(Network, NM, "network"))
