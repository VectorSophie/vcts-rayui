#!/usr/bin/env python3
"""Mock StatusNotifierWatcher + tray host for testing the Linux tray backend on a private session bus.

It owns org.kde.StatusNotifierWatcher, and when an item registers it behaves like a panel: reads the item's
properties, fetches the dbusmenu layout, clicks the icon, chooses a menu entry, then restarts itself (drops and
re-acquires the watcher name) to check that the item registers again, and finally waits for a tooltip change.
Prints one 'CHECK name ok|FAIL detail' line per check and exits 0 only if all passed.
"""
import sys
import dbus
import dbus.service
import dbus.mainloop.glib
from gi.repository import GLib

WATCHER = "org.kde.StatusNotifierWatcher"
results = []
state = {"registrations": 0, "item": None, "phase": "first"}


def check(name, cond, detail=""):
    results.append(cond)
    print(f"CHECK {name} {'ok' if cond else 'FAIL ' + str(detail)}", flush=True)


class Watcher(dbus.service.Object):
    def __init__(self, bus):
        self.bus = bus
        self.name = dbus.service.BusName(WATCHER, bus, do_not_queue=True)
        super().__init__(self.name, "/StatusNotifierWatcher")

    @dbus.service.method(WATCHER, in_signature="s", out_signature="", sender_keyword="sender")
    def RegisterStatusNotifierItem(self, service, sender=None):
        state["registrations"] += 1
        state["item"] = str(service)
        GLib.idle_add(on_registered, self.bus, str(service))

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="ss", out_signature="v")
    def Get(self, iface, prop):
        return {"IsStatusNotifierHostRegistered": True, "ProtocolVersion": 0,
                "RegisteredStatusNotifierItems": dbus.Array([], signature="s")}[str(prop)]


def on_registered(bus, service):
    if state["phase"] == "first":
        GLib.timeout_add(50, first_pass, bus, service)
    elif state["phase"] == "restarting":
        check("reregistered_after_host_restart", state["registrations"] == 2, state["registrations"])
        state["phase"] = "tooltip"
        item = bus.get_object(service, "/StatusNotifierItem")
        bus.add_signal_receiver(lambda *a: on_tooltip(bus, service), "NewToolTip", "org.kde.StatusNotifierItem",
                                bus_name=None, path="/StatusNotifierItem")
        item.Activate(dbus.Int32(1), dbus.Int32(2), dbus_interface="org.kde.StatusNotifierItem")  # ask for a tooltip change
    return False


def first_pass(bus, service):
    item = bus.get_object(service, "/StatusNotifierItem")
    props = item.GetAll("org.kde.StatusNotifierItem", dbus_interface=dbus.PROPERTIES_IFACE)
    check("id", str(props.get("Id")) == "rayui-test", props.get("Id"))
    check("status", str(props.get("Status")) == "Active", props.get("Status"))
    tip = props.get("ToolTip")
    check("tooltip", tip is not None and str(tip[2]) == "Test tray ✓", tip)
    pix = props.get("IconPixmap")
    check("icon_pixmap", pix is not None and len(pix) == 1 and int(pix[0][0]) == 16 and len(pix[0][2]) == 16 * 16 * 4,
          None if pix is None else (len(pix), pix[0][0] if pix else None))
    # first pixel is red (255,0,0,255) in RGBA: ARGB network order is FF FF 00 00
    if pix:
        b = bytes(pix[0][2][:4])
        check("icon_argb_order", b == b"\xff\xff\x00\x00", b.hex())
    check("menu_path", str(props.get("Menu")) == "/MenuBar", props.get("Menu"))
    intro = item.Introspect(dbus_interface="org.freedesktop.DBus.Introspectable")
    check("introspect", "org.kde.StatusNotifierItem" in str(intro))

    menu = bus.get_object(service, "/MenuBar")
    ver = menu.Get("com.canonical.dbusmenu", "Version", dbus_interface=dbus.PROPERTIES_IFACE)
    check("menu_version", int(ver) == 3, ver)
    rev, layout = menu.GetLayout(0, -1, dbus.Array([], signature="s"), dbus_interface="com.canonical.dbusmenu")
    kids = layout[2]
    labels = [str(k[1].get("label", "")) for k in kids]
    types = [str(k[1].get("type", "")) for k in kids]
    check("menu_labels", labels[0] == "Open" and labels[2] == "Quit 종료", labels)
    check("menu_separator", types[1] == "separator", types)
    check("menu_checkmark", int(kids[3][1].get("toggle-state", -1)) == 1, dict(kids[3][1]))
    props2 = menu.GetGroupProperties(dbus.Array([3], signature="i"), dbus.Array([], signature="s"),
                                     dbus_interface="com.canonical.dbusmenu")
    check("group_properties", len(props2) == 1 and int(props2[0][0]) == 3, props2)

    # interact: click the icon, then choose "Quit" (id 3)
    item.Activate(dbus.Int32(10), dbus.Int32(20), dbus_interface="org.kde.StatusNotifierItem")
    menu.Event(dbus.Int32(3), "clicked", dbus.Int32(0, variant_level=1), dbus.UInt32(0), dbus_interface="com.canonical.dbusmenu")
    menu.Event(dbus.Int32(99), "clicked", dbus.Int32(0, variant_level=1), dbus.UInt32(0), dbus_interface="com.canonical.dbusmenu")  # unknown: ignored
    GLib.timeout_add(200, restart_host, bus)
    return False


def restart_host(bus):
    state["phase"] = "restarting"
    bus.release_name(WATCHER)
    GLib.timeout_add(200, lambda: (bus.request_name(WATCHER, dbus.bus.NAME_FLAG_DO_NOT_QUEUE), False)[1])
    return False


def on_tooltip(bus, service):
    if state["phase"] != "tooltip":
        return
    state["phase"] = "done"
    item = bus.get_object(service, "/StatusNotifierItem")
    tip = item.Get("org.kde.StatusNotifierItem", "ToolTip", dbus_interface=dbus.PROPERTIES_IFACE)
    check("tooltip_updated", str(tip[2]) == "Updated", tip[2])
    GLib.timeout_add(100, loop.quit)


def timeout():
    check("finished_in_time", False, state)
    loop.quit()
    return False


dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
watcher = Watcher(bus)
loop = GLib.MainLoop()
GLib.timeout_add(8000, timeout)
print("READY", flush=True)
loop.run()
sys.exit(0 if results and all(results) else 1)
