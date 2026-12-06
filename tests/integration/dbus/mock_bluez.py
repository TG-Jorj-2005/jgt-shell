"""A private BlueZ fixture for the native proxy."""

from mock_service import Properties, dbus, run

BLUEZ = "org.bluez"
OBJECTS = "org.freedesktop.DBus.ObjectManager"
ADAPTER = BLUEZ + ".Adapter1"
DEVICE = BLUEZ + ".Device1"
BATTERY = BLUEZ + ".Battery1"
HCI = "/org/bluez/hci0"
HEADSET = HCI + "/dev_00_00_00_00_00_01"
EXTRA = HCI + "/dev_00_00_00_00_00_02"

class Adapter(Properties):
    @dbus.service.method(ADAPTER, out_signature="")
    def StartDiscovery(self):
        self.change(ADAPTER, "Discovering", True)

    @dbus.service.method(ADAPTER, out_signature="")
    def StopDiscovery(self):
        if not self.values[ADAPTER]["Discovering"]:
            raise dbus.exceptions.DBusException("no active discovery")
        self.change(ADAPTER, "Discovering", False)


class Device(Properties):
    @dbus.service.method(DEVICE, out_signature="")
    def Connect(self):
        self.change(DEVICE, "Connected", True)


class Bluez(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, "/")
        self.adapter = Adapter(bus, HCI, {ADAPTER: {"Alias": "fixture adapter", "Powered": True,
                                                  "Discovering": False, "Pairable": False}})
        values = {"Adapter": dbus.ObjectPath(HCI), "Alias": "fixture device", "Icon": "audio-headset",
                  "Paired": True, "Connected": False, "Trusted": True}
        self.headset = Device(bus, HEADSET, {DEVICE: values, BATTERY: {"Percentage": dbus.Byte(55)}})
        self.extra = Device(bus, EXTRA, {DEVICE: dict(values, Paired=False)})
        self.include_extra = False

    @dbus.service.method(OBJECTS, out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        objects = {HCI: self.adapter.values, HEADSET: self.headset.values}
        if self.include_extra:
            objects[EXTRA] = self.extra.values
        return objects

    @dbus.service.signal(OBJECTS, signature="oa{sa{sv}}")
    def InterfacesAdded(self, path, interfaces):
        pass

    @dbus.service.signal(OBJECTS, signature="oas")
    def InterfacesRemoved(self, path, interfaces):
        pass

    def step(self, step):
        if step == "change":
            self.headset.change(BATTERY, "Percentage", dbus.Byte(60))
        elif step == "add":
            self.include_extra = True
            self.InterfacesAdded(EXTRA, self.extra.values)
        elif step == "remove":
            self.include_extra = False
            self.InterfacesRemoved(EXTRA, [DEVICE])
        elif step == "malformed":
            self.headset.PropertiesChanged(BATTERY, {"Percentage": dbus.UInt32(61)}, [])
        else:
            raise dbus.exceptions.DBusException("unknown step")


if __name__ == "__main__":
    raise SystemExit(run(Bluez, BLUEZ, "bluetooth"))
