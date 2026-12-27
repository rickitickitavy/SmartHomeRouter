"""Deterministic synthetic household dataset for the Mini-HA router mock.

Everything here is invented for development only. The builder is seeded so the
same seed produces byte-identical JSON across runs, screens, restarts and
screenshot sessions.

Domain model (derived from data/index.html + src/WebConsole.cpp contracts):

  users        login accounts with the product's real permission flags
  devices      Zigbee / MQTT / user-data devices, each in a room
  consoles     control panels that bind devices and automations
  automations  trigger/condition/action rules referencing device ieee
  scenes       3D floor plans with room zones and device pins
  cameras      ONVIF cameras
  history      per-device measurement series (dashboard charts)
  activity     gateway journal shown on Status
"""

from __future__ import annotations

import math
import random
from datetime import datetime, timedelta, timezone

# Frozen "now" for deterministic screenshots: Sat 2026-12-12 19:42 Europe/Moscow.
NOW = int(datetime(2026, 12, 12, 19, 42, tzinfo=timezone(timedelta(hours=3))).timestamp())
DAY = 86400

ROOMS = [
    ("living", "Living room", "Ground floor"),
    ("kitchen", "Kitchen", "Ground floor"),
    ("dining", "Dining room", "Ground floor"),
    ("hall", "Hallway", "Ground floor"),
    ("study", "Study", "Ground floor"),
    ("laundry", "Laundry", "Ground floor"),
    ("garage", "Garage", "Ground floor"),
    ("bedroom", "Bedroom", "First floor"),
    ("kids", "Kids room", "First floor"),
    ("bath", "Bathroom", "First floor"),
    ("terrace", "Terrace", "Outside"),
]

# IEEE prefixes are plausible vendor OUIs, not a vendor database claim.
OUI = {
    "Aqara": "00:15:8d",
    "IKEA": "84:2e:14",
    "Philips": "00:17:88",
    "Sonoff": "00:12:4b",
    "Danfoss": "00:0b:57",
    "Legrand": "00:04:74",
    "Tuya": "18:69:d8",
    "Bosch": "00:0d:6f",
    "Shelly": "84:cc:a8",
    "ESPHome": "02:1a:c5",
}


def _msk(ts: int) -> str:
    return datetime.fromtimestamp(ts, timezone(timedelta(hours=3))).strftime("%Y-%m-%d %H:%M:%S")


def _iso(ts: int) -> str:
    return datetime.fromtimestamp(ts, timezone(timedelta(hours=3))).isoformat(timespec="seconds")


class Dataset:
    """A coherent household. Mutations are applied to the same object."""

    def __init__(self, seed: int = 42, profile: str = "default"):
        self.seed = seed
        self.profile = profile
        self.rng = random.Random(seed)
        self.now = NOW
        self.revision = 0
        self.rooms = [{"id": rid, "name": name, "floor": floor} for rid, name, floor in ROOMS]
        self.users = self._users()
        self.devices = self._devices()
        self.consoles = self._consoles()
        self.automations = self._automations()
        self.scenes = self._scenes()
        self.cameras = self._cameras()
        self.activity = self._activity()
        self.notifications = self._notifications()
        self.settings = self._settings()
        self.interconnect = {
            "role": "Standalone",
            "peers": [],
            "networks": [],
            "localNetwork": "Sokolniki townhouse",
            "lastSyncSec": NOW - 4120,
        }
        self.update = {
            "phase": "idle",
            "needsReboot": False,
            "hostPercent": 0,
            "slavePercent": 0,
            "message": "",
            "hostVersion": "5.0.138",
            "slaveVersion": "5.0.40",
        }
        self._apply_profile(profile)

    # ------------------------------------------------------------------ users
    def _users(self) -> list:
        return [
            {
                "userName": "dmitry",
                "addedAt": NOW - 380 * DAY,
                "isAdmin": True,
                "editDevices": True,
                "addDevices": True,
                "removeDevices": True,
                "editUsers": True,
                "editConsoles": True,
                "editScenes": True,
                "monitor": True,
                "controlDevices": True,
                "isBlocked": False,
                "theme": "dark",
                "consoles": ["home", "evening", "energy"],
            },
            {
                "userName": "anna",
                "addedAt": NOW - 372 * DAY,
                "isAdmin": False,
                "editDevices": False,
                "addDevices": False,
                "removeDevices": False,
                "editUsers": False,
                "editConsoles": True,
                "editScenes": True,
                "monitor": True,
                "controlDevices": True,
                "isBlocked": False,
                "theme": "light",
                "consoles": ["home", "evening"],
            },
            {
                "userName": "mira",
                "addedAt": NOW - 210 * DAY,
                "isAdmin": False,
                "editDevices": False,
                "addDevices": False,
                "removeDevices": False,
                "editUsers": False,
                "editConsoles": False,
                "editScenes": False,
                "monitor": True,
                "controlDevices": True,
                "isBlocked": False,
                "theme": "dark",
                "consoles": ["kids"],
            },
            {
                "userName": "guest",
                "addedAt": NOW - 64 * DAY,
                "isAdmin": False,
                "editDevices": False,
                "addDevices": False,
                "removeDevices": False,
                "editUsers": False,
                "editConsoles": False,
                "editScenes": False,
                "monitor": True,
                "controlDevices": False,
                "isBlocked": False,
                "theme": "dark",
                "consoles": ["home"],
            },
            {
                "userName": "elena",
                "addedAt": NOW - 120 * DAY,
                "isAdmin": False,
                "editDevices": False,
                "addDevices": False,
                "removeDevices": False,
                "editUsers": False,
                "editConsoles": False,
                "editScenes": False,
                "monitor": False,
                "controlDevices": True,
                "isBlocked": False,
                "theme": "light",
                "consoles": ["home"],
            },
            {
                "userName": "service",
                "addedAt": NOW - 21 * DAY,
                "isAdmin": False,
                "editDevices": True,
                "addDevices": True,
                "removeDevices": True,
                "editUsers": False,
                "editConsoles": False,
                "editScenes": False,
                "monitor": True,
                "controlDevices": True,
                "isBlocked": False,
                "theme": "dark",
                "consoles": [],
            },
            {
                "userName": "archive",
                "addedAt": NOW - 300 * DAY,
                "isAdmin": False,
                "editDevices": False,
                "addDevices": False,
                "removeDevices": False,
                "editUsers": False,
                "editConsoles": False,
                "editScenes": False,
                "monitor": True,
                "controlDevices": False,
                "isBlocked": True,
                "theme": "light",
                "consoles": [],
            },
        ]

    # ---------------------------------------------------------------- devices
    def _ieee(self, vendor: str, index: int) -> str:
        prefix = OUI.get(vendor, "00:11:22")
        tail = [(index >> shift) & 0xFF for shift in (16, 8, 0)]
        return "%s:%02x:%02x:%02x" % (prefix, *tail)

    def _devices(self) -> list:
        devices = []

        def add(
            name,
            room,
            vendor,
            model,
            *,
            dtype="router",
            state=None,
            status=None,
            battery=None,
            online=True,
            rssi=-58,
            reportable=None,
            custom_commands=None,
            user_fields=None,
            transport="zigbee",
            configurable=True,
            added_days=180,
            firmware=None,
            last_seen_sec=None,
            link="good",
        ):
            if last_seen_sec is None:
                last_seen_sec = 8 + (len(devices) * 53) % 2700
            ieee = self._ieee(vendor, len(devices) + 1)
            topic_base = "z2m/" + name.lower().replace(" ", "-").replace("'", "")
            dev = {
                "ieee": ieee,
                "name": name,
                "friendlyName": name,
                "type": dtype,
                "manufacturer": vendor,
                "model": model,
                "online": online,
                "rssi": rssi,
                "linkquality": 118 if link == "good" else 42,
                "battery": battery,
                "routerId": (len(devices) % 3),
                "addedAt": NOW - added_days * DAY - (len(devices) * 733 % 4000),
                "state": state or {},
                "status": status or [{"ep": 1, "state": "ON"}],
                "endpoints": [{"endpoint": 1, "clusters": ["0x0006", "0x0008", "0x0300"]}]
                if dtype in ("router", "enddevice")
                else [],
                "topics": {"state": topic_base + "/state", "set": topic_base + "/set"}
                if transport == "zigbee"
                else {"state": topic_base + "/state", "set": topic_base + "/set"},
                "transport": transport,
                "channels": 1,
                "publishToMqtt": True,
                "configurable": configurable,
                "customCommands": custom_commands or [],
                "userDataFields": user_fields or [],
                "reportableData": reportable or [],
                "reportableValues": reportable or [],
                "firmware": firmware,
                "lastSeen": NOW - last_seen_sec,
                "lastSeenText": _msk(NOW - last_seen_sec),
                "roomId": room,
                "room": next(r["name"] for r in self.rooms if r["id"] == room),
            }
            if battery is not None:
                dev["battery"] = battery
            devices.append(dev)
            return dev

        add(
            "Living room ceiling",
            "living",
            "IKEA",
            "TRADFRI bulb E27 WS globe 1055lm",
            state={"state": "ON", "brightness": 180, "color_temp": 2700},
            status=[{"ep": 1, "state": "ON"}],
            reportable=[
                {"ep": 1, "cluster": "0x0008", "attribute": "0x0000", "value": "180", "type": "uint8"}
            ],
            added_days=340,
            firmware="2.3.093",
        )
        add(
            "Floor lamp",
            "living",
            "Philips",
            "Hue color lamp LCA001",
            state={"state": "OFF", "brightness": 0},
            status=[{"ep": 1, "state": "OFF"}],
            rssi=-63,
            added_days=300,
            firmware="1.88.1",
        )
        add(
            "Bookshelf strip",
            "living",
            "Aqara",
            "LED strip T1",
            state={"state": "ON", "brightness": 64, "color_temp": 3300},
            battery=None,
            rssi=-71,
            added_days=120,
        )
        add(
            "Living room curtains",
            "living",
            "Aqara",
            "Curtain driver E1",
            state={"state": "OPEN", "position": 100},
            status=[{"ep": 1, "state": "OPEN", "position": 100}],
            battery=86,
            rssi=-66,
            dtype="enddevice",
            reportable=[
                {"ep": 1, "cluster": "0x0102", "attribute": "0x0008", "value": "100", "type": "uint8"}
            ],
            added_days=200,
        )
        add(
            "Living room sensor",
            "living",
            "Aqara",
            "Motion sensor P1",
            state={"occupancy": True, "temperature": 21.6, "illuminance": 184},
            status=[{"ep": 1, "state": "ON"}],
            battery=74,
            rssi=-69,
            dtype="enddevice",
            reportable=[
                {"ep": 1, "cluster": "0x0406", "attribute": "0x0000", "value": "1", "type": "bool"},
                {"ep": 1, "cluster": "0x0402", "attribute": "0x0000", "value": "21.6", "type": "float"},
                {"ep": 1, "cluster": "0x0400", "attribute": "0x0000", "value": "184", "type": "uint16"},
            ],
            added_days=150,
        )
        add(
            "Kitchen counter",
            "kitchen",
            "IKEA",
            "TRADFRI bulb GU10 WS 400lm",
            state={"state": "ON", "brightness": 220, "color_temp": 4000},
            rssi=-55,
            added_days=280,
        )
        add(
            "Dining pendant",
            "dining",
            "IKEA",
            "TRADFRI bulb E27 opal 1000lm",
            state={"state": "ON", "brightness": 140, "color_temp": 2400},
            rssi=-52,
            added_days=280,
        )
        add(
            "Kitchen socket",
            "kitchen",
            "Shelly",
            "Plus Plug S",
            state={"state": "ON", "power": 8.4, "voltage": 231, "energy": 1.84},
            dtype="mqtt",
            rssi=0,
            transport="mqtt",
            reportable=[
                {"ep": 1, "cluster": "0x0b04", "attribute": "0x050b", "value": "8.4", "type": "float"}
            ],
            added_days=95,
        )
        add(
            "Coffee machine",
            "kitchen",
            "Sonoff",
            "S31 Lite",
            state={"state": "OFF", "power": 0.4, "energy": 0.31},
            dtype="router",
            rssi=-74,
            added_days=420,
        )
        add(
            "Kitchen sensor",
            "kitchen",
            "Aqara",
            "Temperature and humidity sensor T1",
            state={"temperature": 22.9, "humidity": 51},
            status=[{"ep": 1, "state": "ON"}],
            battery=91,
            rssi=-61,
            dtype="enddevice",
            reportable=[
                {"ep": 1, "cluster": "0x0402", "attribute": "0x0000", "value": "22.9", "type": "float"},
                {"ep": 1, "cluster": "0x0405", "attribute": "0x0000", "value": "51", "type": "float"},
            ],
            added_days=220,
        )
        add(
            "Dishwasher leak",
            "kitchen",
            "Aqara",
            "Water leak sensor T1",
            state={"water_leak": False, "battery_low": False},
            status=[{"ep": 1, "state": "OFF"}],
            battery=63,
            rssi=-77,
            dtype="enddevice",
            reportable=[
                {"ep": 1, "cluster": "0x0500", "attribute": "0x0000", "value": "0", "type": "bool"}
            ],
            added_days=190,
        )
        add(
            "Hallway ceiling",
            "hall",
            "IKEA",
            "TRADFRI bulb E27 WS 1055lm",
            state={"state": "ON", "brightness": 90, "color_temp": 3000},
            rssi=-64,
            added_days=330,
        )
        add(
            "Front door",
            "hall",
            "Aqara",
            "Smart lock A100",
            state={"state": "LOCKED", "battery_low": False},
            status=[{"ep": 1, "state": "LOCKED"}],
            battery=58,
            rssi=-73,
            dtype="enddevice",
            reportable=[
                {"ep": 1, "cluster": "0x0101", "attribute": "0x0000", "value": "1", "type": "bool"}
            ],
            added_days=410,
        )
        add(
            "Hallway motion",
            "hall",
            "Tuya",
            "PIR sensor ZY-M100",
            state={"occupancy": False},
            status=[{"ep": 1, "state": "OFF"}],
            battery=44,
            rssi=-81,
            dtype="enddevice",
            reportable=[
                {"ep": 1, "cluster": "0x0406", "attribute": "0x0000", "value": "0", "type": "bool"}
            ],
            added_days=75,
            link="weak",
        )
        add(
            "Hallway thermostat",
            "hall",
            "Danfoss",
            "Ally thermostat",
            state={"occupied_heating_setpoint": 21.5, "running_state": "heat"},
            status=[{"ep": 1, "state": "ON"}],
            battery=72,
            rssi=-67,
            dtype="enddevice",
            reportable=[
                {"ep": 1, "cluster": "0x0201", "attribute": "0x0012", "value": "21.5", "type": "float"}
            ],
            added_days=260,
        )
        add(
            "Study desk lamp",
            "study",
            "Philips",
            "Hue desk lamp",
            state={"state": "ON", "brightness": 132, "color_temp": 2900},
            rssi=-59,
            added_days=170,
        )
        add(
            "Study monitor backlight",
            "study",
            "Aqara",
            "LED strip T1",
            state={"state": "ON", "brightness": 42, "color_temp": 4700},
            rssi=-70,
            added_days=88,
        )
        add(
            "Study CO2",
            "study",
            "ESPHome",
            "SCD41 air quality node",
            state={"co2": 782, "temperature": 22.1, "humidity": 43},
            dtype="mqtt",
            rssi=0,
            transport="mqtt",
            reportable=[
                {"ep": 1, "cluster": "0x0402", "attribute": "0x0000", "value": "22.1", "type": "float"},
                {"ep": 1, "cluster": "0x0405", "attribute": "0x0000", "value": "43", "type": "float"},
                {"ep": 1, "cluster": "0x040d", "attribute": "0x0000", "value": "782", "type": "uint16"},
            ],
            added_days=60,
        )
        add(
            "Bedroom ceiling",
            "bedroom",
            "IKEA",
            "TRADFRI bulb E27 WS globe 1055lm",
            state={"state": "OFF", "brightness": 0},
            rssi=-62,
            added_days=310,
        )
        add(
            "Bedside reading",
            "bedroom",
            "Aqara",
            "LED bulb T1",
            state={"state": "OFF", "brightness": 0},
            rssi=-72,
            added_days=130,
            link="weak",
        )
        add(
            "Bedroom blinds",
            "bedroom",
            "Aqara",
            "Roller shade driver E1",
            state={"state": "CLOSED", "position": 0},
            status=[{"ep": 1, "state": "CLOSED", "position": 0}],
            battery=79,
            rssi=-68,
            dtype="enddevice",
            added_days=205,
        )
        add(
            "Bedroom thermostat",
            "bedroom",
            "Danfoss",
            "Ally thermostat",
            state={"occupied_heating_setpoint": 19.0, "running_state": "heat"},
            status=[{"ep": 1, "state": "ON"}],
            battery=68,
            rssi=-76,
            dtype="enddevice",
            added_days=260,
        )
        add(
            "Kids night light",
            "kids",
            "Legrand",
            "Smart plug",
            state={"state": "ON", "power": 1.2},
            rssi=-58,
            added_days=240,
        )
        add(
            "Bathroom fan",
            "bath",
            "Sonoff",
            "ZBMINI relay",
            state={"state": "OFF"},
            rssi=-79,
            added_days=390,
            link="weak",
        )
        add(
            "Bathroom humidity",
            "bath",
            "Aqara",
            "Temperature and humidity sensor T1",
            state={"temperature": 23.8, "humidity": 68},
            status=[{"ep": 1, "state": "ON"}],
            battery=81,
            rssi=-70,
            dtype="enddevice",
            reportable=[
                {"ep": 1, "cluster": "0x0402", "attribute": "0x0000", "value": "23.8", "type": "float"},
                {"ep": 1, "cluster": "0x0405", "attribute": "0x0000", "value": "68", "type": "float"},
            ],
            added_days=195,
        )
        add(
            "Washing machine",
            "laundry",
            "Shelly",
            "Plus Plug S",
            state={"state": "ON", "power": 412.6, "voltage": 229, "energy": 0.74},
            dtype="mqtt",
            rssi=0,
            transport="mqtt",
            added_days=45,
            reportable=[
                {"ep": 1, "cluster": "0x0b04", "attribute": "0x050b", "value": "412.6", "type": "float"}
            ],
        )
        add(
            "Laundry leak",
            "laundry",
            "Aqara",
            "Water leak sensor T1",
            state={"water_leak": False},
            status=[{"ep": 1, "state": "OFF"}],
            battery=55,
            rssi=-84,
            dtype="enddevice",
            added_days=150,
            link="weak",
        )
        add(
            "Garage door",
            "garage",
            "Bosch",
            "Door/window contact II",
            state={"contact": True, "battery_low": False},
            status=[{"ep": 1, "state": "ON"}],
            battery=37,
            rssi=-88,
            dtype="enddevice",
            reportable=[
                {"ep": 1, "cluster": "0x0405", "attribute": "0x0000", "value": "37", "type": "float"}
            ],
            added_days=360,
            link="weak",
        )
        add(
            "Garage heater",
            "garage",
            "Tuya",
            "Smart relay 16A",
            state={"state": "ON", "power": 1180},
            rssi=-80,
            added_days=100,
        )
        add(
            "Terrace light",
            "terrace",
            "Sonoff",
            "ZBMINI-L",
            state={"state": "OFF"},
            rssi=-91,
            online=False,
            added_days=220,
            last_seen_sec=6 * 3600,
            link="weak",
        )
        add(
            "EV charger",
            "garage",
            "Shelly",
            "Pro 3EM",
            state={"state": "OFF", "power": 0, "energy": 184.6},
            dtype="mqtt",
            rssi=0,
            transport="mqtt",
            added_days=30,
        )
        add(
            "Terrace soil",
            "terrace",
            "Tuya",
            "Soil moisture sensor",
            state={"soil_moisture": 31},
            status=[{"ep": 1, "state": "ON"}],
            battery=18,
            rssi=-93,
            dtype="enddevice",
            added_days=130,
            link="weak",
            reportable=[
                {"ep": 1, "cluster": "0x0408", "attribute": "0x0000", "value": "31", "type": "uint8"}
            ],
        )
        add(
            "Scene controller",
            "living",
            "Aqara",
            "Wireless mini switch T1",
            state={},
            status=[{"ep": 1, "state": "OFF"}],
            battery=92,
            rssi=-60,
            dtype="enddevice",
            custom_commands=[
                {"id": "single", "label": "Single press", "command": "single"},
                {"id": "double", "label": "Double press", "command": "double"},
                {"id": "hold", "label": "Hold", "command": "hold"},
            ],
            added_days=110,
        )
        # A user-data device demonstrates the custom attribute cluster.
        add(
            "Workshop panel",
            "study",
            "ESPHome",
            "Custom attributes node",
            state={"contacts": 2},
            dtype="mqtt",
            transport="mqtt",
            rssi=0,
            added_days=14,
            user_fields=[
                {"id": "0x0001", "name": "Tool count", "value": "12"},
                {"id": "0x0002", "name": "Filter life", "value": "68%"},
            ],
        )
        return devices

    # --------------------------------------------------------------- consoles
    def _consoles(self) -> list:
        ieee = {d["name"]: d["ieee"] for d in self.devices}

        def cell(name, param, title, view="icon", icon="mdi:lightbulb", **extra):
            binding = {
                "ieee": ieee[name],
                "channel": 1,
                "param": param,
                "title": title,
                "viewStyle": view,
                "icon": icon,
                "showTitle": True,
                "titlePosition": "below",
                "decimals": 0,
            }
            binding.update(extra)
            return binding

        return [
            {
                "id": "home",
                "name": "Home",
                "active": True,
                "columns": 3,
                "owner": "dmitry",
                "sharedWith": ["anna", "guest"],
                "updatedAt": NOW - 51 * DAY,
                "widgets": [
                    {
                        "title": "Living room",
                        "showGroupOnOff": False,
                        "fullWidth": False,
                        "viewport": "vertical",
                        "devices": [
                            cell("Living room ceiling", "state", "Ceiling"),
                            cell("Living room curtains", "position", "Curtains", "gauge",
                                 gauge={"type": "arc", "min": 0, "max": 100}),
                            cell("Living room sensor", "reportable:0x0402/0x0000", "Temp", "default",
                                 unit={"value": "°C"}, decimals=1),
                        ],
                    },
                    {
                        "title": "Kitchen",
                        "showGroupOnOff": True,
                        "fullWidth": False,
                        "viewport": "vertical",
                        "devices": [
                            cell("Kitchen counter", "state", "Counter"),
                            cell("Kitchen sensor", "reportable:0x0402/0x0000", "Indoor", "default",
                                 unit={"value": "°C"}, decimals=1),
                            cell("Coffee machine", "state", "Coffee"),
                        ],
                    },
                    {
                        "title": "Bedroom",
                        "showGroupOnOff": False,
                        "fullWidth": False,
                        "viewport": "vertical",
                        "devices": [
                            cell("Bedroom ceiling", "state", "Ceiling"),
                            cell("Bedroom blinds", "position", "Blinds", "gauge",
                                 gauge={"type": "arc", "min": 0, "max": 100}),
                            cell("Bedroom thermostat", "reportable:0x0201/0x0012", "Setpoint", "default",
                                 unit={"value": "°C"}, decimals=1),
                        ],
                    },
                    {
                        "title": "House",
                        "showGroupOnOff": False,
                        "fullWidth": True,
                        "viewport": "horizontal",
                        "devices": [
                            cell("Front door", "state", "Front door", "icon",
                                 icon="mdi:door-closed-lock"),
                            cell("Garage door", "state", "Garage", "icon",
                                 icon="mdi:garage", iconOffColor="#d97706"),
                            cell("EV charger", "power", "EV charge", "default",
                                 unit={"value": "W"}, decimals=0),
                        ],
                    },
                ],
            },
            {
                "id": "evening",
                "name": "Evening",
                "active": True,
                "columns": 2,
                "owner": "anna",
                "sharedWith": ["dmitry"],
                "updatedAt": NOW - 12 * DAY,
                "widgets": [
                    {
                        "title": "Downstairs",
                        "showGroupOnOff": True,
                        "fullWidth": False,
                        "viewport": "vertical",
                        "devices": [
                            cell("Living room ceiling", "brightness", "Ceiling", "default"),
                            cell("Floor lamp", "state", "Floor lamp"),
                            cell("Bookshelf strip", "brightness", "Shelf", "default"),
                        ],
                    },
                    {
                        "title": "Wind down",
                        "showGroupOnOff": False,
                        "fullWidth": False,
                        "viewport": "vertical",
                        "devices": [
                            cell("Bedside reading", "state", "Reading"),
                            cell("Living room curtains", "position", "Curtains", "gauge",
                                 gauge={"type": "arc", "min": 0, "max": 100}),
                        ],
                    },
                ],
            },
            {
                "id": "energy",
                "name": "Energy",
                "active": True,
                "columns": 2,
                "owner": "dmitry",
                "sharedWith": [],
                "updatedAt": NOW - 3 * DAY,
                "widgets": [
                    {
                        "title": "Load",
                        "showGroupOnOff": False,
                        "fullWidth": True,
                        "viewport": "horizontal",
                        "devices": [
                            cell("Kitchen socket", "power", "Kitchen", "default", unit={"value": "W"}),
                            cell("Washing machine", "power", "Laundry", "default", unit={"value": "W"}),
                            cell("EV charger", "power", "Charger", "default", unit={"value": "W"}),
                        ],
                    }
                ],
            },
            {
                "id": "kids",
                "name": "Mira's room",
                "active": True,
                "columns": 1,
                "owner": "mira",
                "sharedWith": ["dmitry"],
                "updatedAt": NOW - 40 * DAY,
                "widgets": [
                    {
                        "title": "Mira",
                        "showGroupOnOff": False,
                        "fullWidth": False,
                        "viewport": "vertical",
                        "devices": [
                            cell("Kids night light", "state", "Night light", "icon",
                                 icon="mdi:weather-night"),
                        ],
                    }
                ],
            },
        ]

    # ------------------------------------------------------------- automations
    def _automations(self) -> list:
        d = {x["name"]: x["ieee"] for x in self.devices}
        return [
            {
                "name": "Hallway light on motion",
                "group": "Lighting",
                "active": True,
                "triggers": [{"kind": "device", "ieee": d["Hallway motion"], "key": "occupancy", "value": "true"}],
                "conditions": [{"kind": "time", "after": "17:00", "before": "07:00"}],
                "actions": [{"kind": "command", "ieee": d["Hallway ceiling"], "command": "state=ON"}],
                "lastRun": NOW - 2 * 3600,
                "runCount": 1841,
                "updatedAt": NOW - 80 * DAY,
            },
            {
                "name": "Morning blinds",
                "group": "Lighting",
                "active": True,
                "triggers": [{"kind": "time", "at": "07:20"}],
                "conditions": [{"kind": "weekday"}],
                "actions": [
                    {"kind": "command", "ieee": d["Bedroom blinds"], "command": "position=100"},
                    {"kind": "command", "ieee": d["Living room curtains"], "command": "position=100"},
                ],
                "lastRun": NOW - 12 * 3600,
                "runCount": 312,
                "updatedAt": NOW - 140 * DAY,
            },
            {
                "name": "Bathroom fan on humidity",
                "group": "Climate",
                "active": True,
                "triggers": [{"kind": "device", "ieee": d["Bathroom humidity"], "key": "humidity", "value": "70"}],
                "conditions": [],
                "actions": [{"kind": "command", "ieee": d["Bathroom fan"], "command": "state=ON"}],
                "lastRun": NOW - 26 * 3600,
                "runCount": 96,
                "updatedAt": NOW - 200 * DAY,
            },
            {
                "name": "Leak alarm and shutoff",
                "group": "Safety",
                "active": True,
                "triggers": [
                    {"kind": "device", "ieee": d["Dishwasher leak"], "key": "water_leak", "value": "true"},
                    {"kind": "device", "ieee": d["Laundry leak"], "key": "water_leak", "value": "true"},
                ],
                "conditions": [],
                "actions": [
                    {"kind": "command", "ieee": d["Kitchen socket"], "command": "state=OFF"},
                    {"kind": "command", "ieee": d["Washing machine"], "command": "state=OFF"},
                    {"kind": "email", "to": "dmitry@example.test", "subject": "Water leak detected"},
                ],
                "lastRun": None,
                "runCount": 0,
                "updatedAt": NOW - 220 * DAY,
            },
            {
                "name": "Away mode",
                "group": "Presence",
                "active": False,
                "triggers": [{"kind": "manual"}],
                "conditions": [],
                "actions": [
                    {"kind": "command", "ieee": d["Living room ceiling"], "command": "state=OFF"},
                    {"kind": "command", "ieee": d["Hallway ceiling"], "command": "state=OFF"},
                    {"kind": "command", "ieee": d["Front door"], "command": "state=LOCK"},
                ],
                "lastRun": NOW - 5 * DAY,
                "runCount": 28,
                "updatedAt": NOW - 30 * DAY,
            },
            {
                "name": "Night dimming",
                "group": "Lighting",
                "active": True,
                "triggers": [{"kind": "time", "at": "23:30"}],
                "conditions": [],
                "actions": [
                    {"kind": "command", "ieee": d["Kitchen counter"], "command": "brightness=12"},
                    {"kind": "command", "ieee": d["Hallway ceiling"], "command": "brightness=8"},
                ],
                "lastRun": NOW - 20 * 3600,
                "runCount": 402,
                "updatedAt": NOW - 90 * DAY,
            },
            {
                "name": "Coffee warm-up",
                "group": "Morning",
                "active": True,
                "triggers": [{"kind": "time", "at": "06:55"}],
                "conditions": [{"kind": "weekday"}],
                "actions": [{"kind": "command", "ieee": d["Coffee machine"], "command": "state=ON"}],
                "lastRun": NOW - 13 * 3600,
                "runCount": 511,
                "updatedAt": NOW - 170 * DAY,
            },
            {
                "name": "Terrace light at dusk",
                "group": "Lighting",
                "active": True,
                "triggers": [{"kind": "sun", "event": "sunset", "offsetMin": -20}],
                "conditions": [],
                "actions": [{"kind": "command", "ieee": d["Terrace light"], "command": "state=ON"}],
                "lastRun": NOW - 4 * 3600,
                "runCount": 268,
                "updatedAt": NOW - 120 * DAY,
            },
            {
                "name": "Garage heater below 4°C",
                "group": "Climate",
                "active": True,
                "triggers": [
                    {"kind": "device", "ieee": d["Garage door"], "key": "temperature", "value": "4", "op": "below"}
                ],
                "conditions": [],
                "actions": [{"kind": "command", "ieee": d["Garage heater"], "command": "state=ON"}],
                "lastRun": NOW - 9 * DAY,
                "runCount": 7,
                "updatedAt": NOW - 18 * DAY,
            },
            {
                "name": "Kids bedtime",
                "group": "Family",
                "active": True,
                "triggers": [{"kind": "time", "at": "20:30"}],
                "conditions": [],
                "actions": [
                    {"kind": "command", "ieee": d["Kids night light"], "command": "state=ON"},
                    {"kind": "command", "ieee": d["Kids night light"], "command": "brightness=20"},
                ],
                "lastRun": NOW - 22 * 3600,
                "runCount": 355,
                "updatedAt": NOW - 240 * DAY,
            },
            {
                "name": "CO₂ ventilation",
                "group": "Climate",
                "active": False,
                "triggers": [{"kind": "device", "ieee": d["Study CO2"], "key": "co2", "value": "1100"}],
                "conditions": [],
                "actions": [{"kind": "http", "url": "http://192.168.1.40/vent?on=1", "method": "POST"}],
                "lastRun": NOW - 11 * DAY,
                "runCount": 44,
                "updatedAt": NOW - 25 * DAY,
            },
            {
                "name": "Shabbat lights",
                "group": "Family",
                "active": False,
                "triggers": [{"kind": "time", "at": "18:05"}],
                "conditions": [{"kind": "weekday", "days": ["fri"]}],
                "actions": [{"kind": "command", "ieee": d["Dining pendant"], "command": "state=ON"}],
                "lastRun": NOW - 8 * DAY,
                "runCount": 30,
                "updatedAt": NOW - 60 * DAY,
            },
        ]

    # ------------------------------------------------------------------ scenes
    def _scenes(self) -> list:
        return [
            {
                "id": 1,
                "name": "Ground floor",
                "hasBake": True,
                "sceneSize": 1.0,
                "updatedAt": NOW - 34 * DAY,
                "floors": [{"name": "Ground", "height": 0.01}],
                "walls": [{"x1": 0, "y1": 0, "x2": 6, "y2": 0}],
                "windows": [],
                "doors": [],
                "zones": [
                    {"name": "Living room", "points": [[0, 0], [4, 0], [4, 4], [0, 4]]},
                    {"name": "Kitchen", "points": [[4, 0], [8, 0], [8, 3], [4, 3]]},
                ],
                "pins": [
                    {
                        "id": "p1",
                        "ieee": next(d["ieee"] for d in self.devices if d["name"] == "Living room ceiling"),
                        "x": 2.0,
                        "y": 2.0,
                        "z": 0.9,
                        "viewStyle": "icon",
                        "icon": "mdi:ceiling-light",
                        "title": "Ceiling",
                    },
                    {
                        "id": "p2",
                        "ieee": next(d["ieee"] for d in self.devices if d["name"] == "Living room curtains"),
                        "x": 3.1,
                        "y": 0.2,
                        "z": 0.4,
                        "viewStyle": "gauge",
                        "title": "Curtains",
                        "gauge": {"type": "arc", "min": 0, "max": 100},
                    },
                ],
                "sceneModel": {"version": 2, "style": "plan"},
            },
            {
                "id": 2,
                "name": "First floor",
                "hasBake": False,
                "sceneSize": 0.82,
                "updatedAt": NOW - 61 * DAY,
                "floors": [{"name": "First", "height": 0.01}],
                "walls": [],
                "windows": [],
                "doors": [],
                "zones": [],
                "pins": [],
                "sceneModel": {"version": 2, "style": "plan"},
            },
            {
                "id": 3,
                "name": "Garden and terrace",
                "hasBake": True,
                "sceneSize": 1.4,
                "updatedAt": NOW - 9 * DAY,
                "floors": [{"name": "Outside", "height": 0.01}],
                "walls": [],
                "windows": [],
                "doors": [],
                "zones": [],
                "pins": [
                    {
                        "id": "p1",
                        "ieee": next(d["ieee"] for d in self.devices if d["name"] == "Terrace light"),
                        "x": 4.0,
                        "y": 3.2,
                        "z": 0.6,
                        "viewStyle": "icon",
                        "icon": "mdi:outdoor-light",
                        "title": "Terrace",
                    }
                ],
                "sceneModel": {"version": 2, "style": "plan"},
            },
        ]

    # ----------------------------------------------------------------- cameras
    def _cameras(self) -> list:
        return [
            {
                "id": "cam-entry",
                "name": "Front entrance",
                "host": "192.168.10.21",
                "port": 554,
                "manufacturer": "Reolink",
                "model": "RLC-810A",
                "active": True,
                "url": "rtsp://192.168.10.21:554/h264Preview_01_main",
                "subStreamUrl": "rtsp://192.168.10.21:554/h264Preview_01_sub",
                "username": "viewer",
                "snapshotUrl": "/api/cameras/media?id=cam-entry",
                "status": "online",
                "lastSeen": NOW - 4,
                "users": ["dmitry", "anna"],
            },
            {
                "id": "cam-drive",
                "name": "Driveway",
                "host": "192.168.10.22",
                "port": 554,
                "manufacturer": "Dahua",
                "model": "IPC-HFW2431T",
                "active": True,
                "url": "rtsp://192.168.10.22:554/cam/realmonitor?channel=1&subtype=0",
                "subStreamUrl": "",
                "username": "viewer",
                "snapshotUrl": "/api/cameras/media?id=cam-drive",
                "status": "online",
                "lastSeen": NOW - 9,
                "users": ["dmitry"],
            },
            {
                "id": "cam-yard",
                "name": "Back yard",
                "host": "192.168.10.23",
                "port": 554,
                "manufacturer": "Hikvision",
                "model": "DS-2CD2043G2",
                "active": True,
                "url": "rtsp://192.168.10.23:554/Streaming/Channels/101",
                "subStreamUrl": "",
                "username": "viewer",
                "snapshotUrl": "/api/cameras/media?id=cam-yard",
                "status": "offline",
                "lastSeen": NOW - 3 * 3600,
                "users": [],
            },
            {
                "id": "cam-nursery",
                "name": "Mira's room",
                "host": "192.168.10.24",
                "port": 554,
                "manufacturer": "Reolink",
                "model": "E1 Pro",
                "active": False,
                "url": "rtsp://192.168.10.24:554/h264Preview_01_main",
                "subStreamUrl": "",
                "username": "viewer",
                "snapshotUrl": "/api/cameras/media?id=cam-nursery",
                "status": "disabled",
                "lastSeen": NOW - 40 * DAY,
                "users": ["anna"],
            },
        ]

    # ---------------------------------------------------------------- activity
    def _activity(self) -> list:
        rows = [
            ("info", "host", "Web console signed in by dmitry from 192.168.0.14", 40),
            ("info", "slave", "Zigbee coordinator online, channel 15, PAN 0x1A62", 90),
            ("info", "host", "MQTT connected to broker 192.168.1.10:1883", 92),
            ("warn", "slave", "Hallway motion link quality dropped to 42", 340),
            ("info", "automation", "Hallway light on motion ran (occupancy=true)", 2 * 3600),
            ("warn", "device", "Terrace soil battery at 18%", 5 * 3600),
            ("error", "slave", "Terrace light did not answer after 3 attempts", 6 * 3600 + 120),
            ("info", "automation", "Terrace light at dusk ran (sunset-20m)", 4 * 3600),
            ("info", "host", "History snapshot written to SD card (14.2 MiB)", 26 * 3600),
            ("info", "device", "Garage door rejoined the network", 2 * DAY),
            ("warn", "host", "Heap below 40 KB for 12 s during history encode", 3 * DAY),
            ("info", "host", "Firmware 5.0.138 applied to host", 6 * DAY),
        ]
        return [
            {
                "seq": idx + 1,
                "level": level,
                "source": source,
                "message": message,
                "at": NOW - age,
                "atText": _msk(NOW - age),
            }
            for idx, (level, source, message, age) in enumerate(rows)
        ]

    def _notifications(self) -> list:
        return [
            {
                "id": "n1",
                "kind": "battery",
                "title": "Terrace soil battery low",
                "body": "18% remaining. Replace the cell to keep soil reports running.",
                "at": NOW - 5 * 3600,
                "read": False,
                "ieee": next(d["ieee"] for d in self.devices if d["name"] == "Terrace soil"),
            },
            {
                "id": "n2",
                "kind": "device",
                "title": "Terrace light is unreachable",
                "body": "No answer for 6 hours. Check power or move a router closer.",
                "at": NOW - 6 * 3600,
                "read": False,
                "ieee": next(d["ieee"] for d in self.devices if d["name"] == "Terrace light"),
            },
            {
                "id": "n3",
                "kind": "automation",
                "title": "Leak alarm has never run",
                "body": "The safety rule is armed but has no recorded runs.",
                "at": NOW - 2 * DAY,
                "read": True,
                "ieee": "",
            },
            {
                "id": "n4",
                "kind": "system",
                "title": "Backup completed",
                "body": "Full backup written to SD card at 03:14.",
                "at": NOW - 16 * 3600,
                "read": True,
                "ieee": "",
            },
        ]

    # ---------------------------------------------------------------- settings
    def _settings(self) -> dict:
        return {
            "wifi": {
                "bssid": "z2m-gateway",
                "password": "00000000",
                "deviceName": "mini-ha-router",
                "apIp": "192.168.0.1",
                "mode": "STA",
                "otgEnabled": False,
                "staIp": "192.168.1.62",
                "staRssi": -54,
                "apClients": 0,
                "connected": True,
            },
            "mqtt": {
                "serverType": "local",
                "server": "192.168.1.10",
                "port": 1883,
                "username": "home",
                "password": "",
                "baseTopic": "z2m",
                "reconnectIntervalMs": 3000,
                "clientTimeoutMs": 200,
                "serverBornTopic": "",
                "connected": True,
                "clients": 3,
            },
            "zigbee": {"channel": 15, "permitJoinOnBootSec": 180, "panId": "0x1A62", "permitJoin": False},
            "hardware": {
                "spiSpeedHz": 500000,
                "rfUpdateSpiSpeedHz": 1000000,
                "blueLedBrightness": 82,
                "greenLedBrightness": 76,
                "historyMaxStoreDays": 14,
                "historySweepIntervalMin": 10,
                "historyMaxSizeKiB": 8192,
                "historyMaxSizeKiBMax": 65534,
                "historyEntrySize": 1024,
                "lowMemoryThresholdKb": 16,
                "timeZone": "Europe/Moscow",
                "timeZoneOffsetMin": 180,
                "wsBroadcastRateLimitMs": 200,
                "statusBroadcastMinIntervalMs": 1000,
                "bornIntervalMin": 30,
                "sdCardPresent": True,
                "sdCardFreeMb": 24118,
                "sdCardTotalMb": 30436,
            },
            "datetime": {
                "timeZone": "Europe/Moscow",
                "routerDateTime": _msk(NOW),
                "ntpAvailable": True,
                "ntpServer": "pool.ntp.org",
            },
            "email": {
                "enabled": True,
                "server": "smtp.example.test",
                "port": 587,
                "username": "gateway@example.test",
                "password": "",
                "from": "Mini-HA <gateway@example.test>",
                "to": "dmitry@example.test",
                "lastResult": "sent",
                "lastSentAt": NOW - 4 * DAY,
            },
        }

    # ---------------------------------------------------------------- profiles
    def _apply_profile(self, profile: str) -> None:
        """Scenario transforms applied after the base household is built."""
        if profile == "default":
            return
        if profile == "empty":
            self.devices = []
            self.consoles = []
            self.automations = []
            self.scenes = []
            self.cameras = []
            self.activity = self.activity[:3]
            self.notifications = []
            self._drop_console_refs()
            return
        if profile == "first-run":
            self.devices = []
            self.consoles = []
            self.automations = []
            self.scenes = []
            self.cameras = []
            self.notifications = []
            self._drop_console_refs()
            self.users = [u for u in self.users if u["userName"] in ("dmitry",)]
            return
        if profile == "sparse":
            self.devices = self.devices[:3]
            self.consoles = self.consoles[:1]
            self.automations = self.automations[:1]
            self.scenes = self.scenes[:1]
            self.cameras = self.cameras[:1]
            self.notifications = self.notifications[:1]
            self._drop_console_refs()
            return
        if profile == "dense":
            self._expand()
            return
        if profile == "content-stress":
            self._stress_content()
            return
        if profile == "cover-mid":
            changed = 0
            for device in self.devices:
                state = device.get("state") or {}
                if "position" not in state:
                    continue
                state["position"] = 43 if changed == 0 else 67
                state["state"] = "OPEN"
                for entry in device.get("status") or []:
                    if "position" in entry:
                        entry["position"] = state["position"]
                        entry["state"] = "OPEN"
                changed += 1
            return

    def _drop_console_refs(self) -> None:
        """Keep users/consoles pointers consistent after pruning."""
        valid = {c["id"] for c in self.consoles}
        for user in self.users:
            user["consoles"] = [cid for cid in user.get("consoles", []) if cid in valid]
        for console in self.consoles:
            for widget in console.get("widgets", []):
                widget["devices"] = [
                    b for b in widget.get("devices", []) if any(d["ieee"] == b.get("ieee") for d in self.devices)
                ]

    def _expand(self) -> None:
        """Dense household: many realistic devices, a long console, more rules."""
        base_len = len(self.devices)
        patterns = [
            ("Ceiling light", "IKEA", "TRADFRI bulb E27 WS globe 1055lm", "router",
             {"state": "ON", "brightness": 170, "color_temp": 3000},
             [{"ep": 1, "cluster": "0x0008", "attribute": "0x0000", "value": "170", "type": "uint8"}]),
            ("Desk lamp", "Philips", "Hue color lamp LCA001", "router",
             {"state": "OFF", "brightness": 0},
             [{"ep": 1, "cluster": "0x0008", "attribute": "0x0000", "value": "0", "type": "uint8"}]),
            ("Socket", "Shelly", "Plus Plug S", "mqtt",
             {"state": "ON", "power": 14.2, "voltage": 231, "energy": 2.4},
             [{"ep": 1, "cluster": "0x0b04", "attribute": "0x050b", "value": "14.2", "type": "float"}]),
            ("Radiator valve", "Danfoss", "Ally thermostat", "enddevice",
             {"occupied_heating_setpoint": 20.5, "running_state": "heat"},
             [{"ep": 1, "cluster": "0x0201", "attribute": "0x0012", "value": "20.5", "type": "float"}]),
            ("Motion sensor", "Aqara", "Motion sensor P1", "enddevice",
             {"occupancy": False, "temperature": 21.2},
             [{"ep": 1, "cluster": "0x0406", "attribute": "0x0000", "value": "0", "type": "bool"}]),
            ("Curtain", "Aqara", "Curtain driver E1", "enddevice",
             {"state": "OPEN", "position": 100},
             [{"ep": 1, "cluster": "0x0102", "attribute": "0x0008", "value": "100", "type": "uint8"}]),
            ("Leak sensor", "Aqara", "Water leak sensor T1", "enddevice",
             {"water_leak": False},
             [{"ep": 1, "cluster": "0x0500", "attribute": "0x0000", "value": "0", "type": "bool"}]),
        ]
        for idx in range(64):
            room = self.rooms[idx % len(self.rooms)]
            label, vendor, model, dtype, state, reportable = patterns[idx % len(patterns)]
            name = "%s %s %d" % (room["name"], label.lower(), 2 + idx // len(self.rooms))
            if any(d["name"] == name for d in self.devices):
                name = "%s %s %d" % (room["name"], label, 100 + idx)
            self.devices.append(
                {
                    "ieee": self._ieee(vendor, base_len + idx + 1),
                    "name": name,
                    "friendlyName": name,
                    "type": dtype,
                    "manufacturer": vendor,
                    "model": model,
                    "online": idx % 11 != 0,
                    "rssi": -50 - (idx % 40),
                    "battery": None if dtype == "router" or dtype == "mqtt" else 12 + (idx * 7) % 88,
                    "routerId": idx % 3,
                    "addedAt": NOW - (idx + 2) * DAY,
                    "state": dict(state),
                    "status": [{"ep": 1, "state": "ON" if state.get("state") == "ON" or state.get("position") == 100 else "OFF"}],
                    "endpoints": [{"endpoint": 1, "clusters": ["0x0006", "0x0008"]}] if dtype != "mqtt" else [],
                    "topics": {"state": "z2m/%s/%02d/state" % (room["id"], idx), "set": "z2m/%s/%02d/set" % (room["id"], idx)},
                    "transport": "mqtt" if dtype == "mqtt" else "zigbee",
                    "channels": 1,
                    "publishToMqtt": True,
                    "configurable": True,
                    "customCommands": [],
                    "userDataFields": [],
                    "reportableData": reportable,
                    "reportableValues": reportable,
                    "firmware": "1.%d.%d" % (idx % 5, idx % 9),
                    "lastSeen": NOW - (idx * 37) % 2400,
                    "lastSeenText": _msk(NOW - (idx * 37) % 2400),
                    "roomId": room["id"],
                    "room": room["name"],
                }
            )
        widget_devices = []
        for idx, dev in enumerate(self.devices[:40]):
            widget_devices.append(
                {
                    "ieee": dev["ieee"],
                    "channel": 1,
                    "param": "state",
                    "title": dev["name"],
                    "viewStyle": "icon",
                    "icon": "mdi:lightbulb",
                    "showTitle": True,
                    "decimals": 0,
                }
            )
        self.consoles.append(
            {
                "id": "dense",
                "name": "Every circuit",
                "active": True,
                "columns": 6,
                "owner": "dmitry",
                "sharedWith": [],
                "updatedAt": NOW - DAY,
                "widgets": [
                    {"title": "All circuits", "showGroupOnOff": True, "fullWidth": True,
                     "viewport": "horizontal", "devices": widget_devices}
                ],
            }
        )
        self.automations = self.automations * 2
        for idx, rule in enumerate(self.automations):
            rule["name"] = "%s %d" % (rule["name"], idx + 1)
        self.notifications = self.notifications * 3

    def _stress_content(self) -> None:
        long = (
            "Свет в гостиной — основной потолочный светильник с регулировкой "
            "яркости и цветовой температуры (сцена «Вечер», группа «Первый этаж»)"
        )
        self.devices[0]["name"] = long
        self.devices[0]["friendlyName"] = long
        self.devices[1]["name"] = "Lamp — Круглый торшер у окна ✦ (brass, 1958)"
        self.devices[1]["friendlyName"] = self.devices[1]["name"]
        self.devices[2]["name"] = "Strip"
        self.devices[3]["battery"] = 0
        self.devices[3]["lastSeenText"] = "2024-01-02 03:04"
        self.devices[4]["reportableData"] = []
        self.devices[4]["state"] = {}
        self.devices[4]["battery"] = None
        self.devices[5]["name"] = "Кухня / Kitchen — counter light"
        self.devices[5]["friendlyName"] = self.devices[5]["name"]
        self.devices[6]["rssi"] = -104
        self.devices[7]["state"] = {"state": "ON", "power": 1234567.89, "energy": 987654.3}
        self.scenes[0]["name"] = "Ground floor — реконструкция 2026 (final, approved v12)"
        self.automations[0]["name"] = (
            "Hallway light on motion after sunset but only when the house is occupied "
            "and the TV is off — winter variant"
        )
        self.users[1]["consoles"] = [c["id"] for c in self.consoles]
        self.users[1]["userName"] = "anna-maria-kovalenko-very-long-username"
        self.notifications[0]["title"] = "Battery low: " + long
        self.notifications[0]["body"] = "x" * 260

    # ------------------------------------------------------------------ history
    def history_series(self, ieee: str, param: str, start: int, end: int) -> list:
        """Deterministic measurement series derived from the device state."""
        rng = random.Random("%s|%s|%s" % (self.seed, ieee, param))
        dev = next((d for d in self.devices if d["ieee"] == ieee), None)
        base = 20.0
        amp = 1.8
        unit = "float"
        if dev:
            state = dev.get("state") or {}
            for key in ("temperature", "humidity", "power", "brightness", "co2", "soil_moisture", "position"):
                if key in state and isinstance(state[key], (int, float)):
                    base = float(state[key])
                    break
            if param.startswith("reportable:"):
                key = param.split(":", 1)[1]
                cluster = key.split("/")[0].lower()
                base = {
                    "0x0402": float(state.get("temperature", 21.0)),
                    "0x0405": float(state.get("humidity", 48.0)),
                    "0x040d": float(state.get("co2", 780)),
                    "0x0201": float(state.get("occupied_heating_setpoint", 21.0)),
                    "0x0008": float(state.get("brightness", 120)),
                    "0x0102": float(state.get("position", 60)),
                    "0x0b04": float(state.get("power", 12.0)),
                }.get(cluster, base)
        if param in ("state", "occupancy", "contact", "water_leak"):
            unit = "bool"
        step = max(300, (end - start) // 240)
        points = []
        t = start - (start % step)
        while t <= end:
            hour = ((t + 3 * 3600) % DAY) / 3600.0
            if unit == "bool":
                value = 1 if (math.sin(t / 5400.0) > 0.2) else 0
            else:
                value = base + amp * math.sin((hour - 6) / 24 * 2 * math.pi) + rng.uniform(-0.35, 0.35) * max(1.0, abs(base) * 0.04)
                if param in ("power", "brightness", "co2"):
                    value = max(0.0, value)
            points.append({"t": t, "v": round(value, 2)})
            t += step
        return {"valueType": unit, "points": points, "param": param, "ieee": ieee}

    # ------------------------------------------------------------------ status
    def status(self) -> dict:
        zigbee = [d for d in self.devices if d["transport"] == "zigbee"]
        mqtt = [d for d in self.devices if d["transport"] == "mqtt"]
        online = [d for d in self.devices if d["online"]]
        console_count = len(self.consoles)
        return {
            "version": "5.0.138",
            "hostVersion": "5.0.138",
            "masterVersion": "5.0.138",
            "slaveVersion": "5.0.40",
            "hostedC6Version": "2.12.11",
            "board": "ESP32-P4",
            "zigbeeDevices": len(zigbee),
            "zigbeeOnline": len([d for d in zigbee if d["online"]]),
            "mqttDevices": len(mqtt),
            "mqttOnline": len([d for d in mqtt if d["online"]]),
            "totalDevices": len(self.devices),
            "devicesOnline": len(online),
            "consoles": console_count,
            "scenes": len(self.scenes),
            "automations": len(self.automations),
            "automationsActive": len([a for a in self.automations if a.get("active")]),
            "cameras": len(self.cameras),
            "camerasOnline": len([c for c in self.cameras if c.get("status") == "online"]),
            "packetsTx": 138402,
            "packetsRx": 291738,
            "mqttPacketsTx": 41822,
            "mqttPacketsRx": 9021,
            "repeaterPacketsTx": 0,
            "repeaterPacketsRx": 0,
            "actionQueue": 2,
            "heapFreeKb": 184320,
            "heapFreePercent": 76,
            "psramFreeKb": 1400832,
            "psramFreePercent": 91,
            "psramPresent": True,
            "historyEntries": 4812,
            "historyPages": 12,
            "historyPsramKiB": 912,
            "historyValuesStored": 18420,
            "historyFlashSecondsToSave": 0,
            "historySdSecondsToSave": 4,
            "historyIngestMode": "live",
            "hostCpu0Percent": 7,
            "hostCpu1Percent": 5,
            "mqttConnectionCount": 3,
            "mqttInboundConnections": 2,
            "mqttOutboundConnections": 1,
            "mqttServerType": "local",
            "mqttConnected": True,
            "mqttBrokerListening": True,
            "zigbeePermitJoin": bool(self.settings["zigbee"].get("permitJoin")),
            "mqttTopicCount": len(self.devices) * 2 + 5,
            "totalInboundConnections": 12,
            "totalOutboundConnections": 3,
            "webActiveConnections": 2,
            "wifiBssid": self.settings["wifi"]["bssid"],
            "wifiMode": self.settings["wifi"]["mode"],
            "wifiStaMac": "02:00:00:12:34:56",
            "wifiStaRssi": self.settings["wifi"]["staRssi"],
            "staIp": self.settings["wifi"].get("staIp", ""),
            "onlineSec": 9 * DAY + 4 * 3600 + 128,
            "routerDateTime": _msk(NOW),
            "uptimeText": "9d 04:02",
            "freeSdMb": self.settings["hardware"]["sdCardFreeMb"],
            "lowMemory": False,
            "slaveConnected": True,
            "lastHistorySaveAt": NOW - 16 * 3600,
            "lastHistorySaveText": _msk(NOW - 16 * 3600),
        }

    # ------------------------------------------------------------------- views
    def device_types(self) -> list:
        return [
            {"id": "unknown", "label": "Unknown"},
            {"id": "enddevice", "label": "End device"},
            {"id": "router", "label": "Router"},
            {"id": "mqtt", "label": "MQTT"},
        ]

    def log_text(self) -> str:
        lines = []
        for row in sorted(self.activity, key=lambda r: r["at"]):
            lines.append("%s [%s] %s" % (_msk(row["at"]), row["source"], row["message"]))
        lines.append("%s [host] mock backend served this log; synthetic content only" % _msk(NOW))
        return "\n".join(lines) + "\n"

    def snapshot(self) -> dict:
        return {
            "revision": self.revision,
            "users": len(self.users),
            "devices": len(self.devices),
            "consoles": len(self.consoles),
            "automations": len(self.automations),
            "scenes": len(self.scenes),
            "cameras": len(self.cameras),
            "seed": self.seed,
            "profile": self.profile,
            "now": self.now,
        }
