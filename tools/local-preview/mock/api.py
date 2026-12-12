"""REST behaviour for the Mini-HA router mock.

Responses are shaped after src/WebConsole.cpp and the console's own fetch
sites. Mutations update the single in-memory dataset so lists, details,
dashboard counters and history stay consistent after every write.

No handler proxies upstream. Unknown operations return 501 and are recorded in
diagnostics (see server.py) instead of pretending to succeed.
"""

from __future__ import annotations

import hashlib
import io
import json
import struct
import time
import zipfile
import zlib
from urllib.parse import parse_qs

from . import contract


class ApiError(Exception):
    def __init__(self, status, message):
        super().__init__(message)
        self.status = status
        self.message = message


class Response:
    def __init__(self, payload=None, status=200, content_type="application/json", headers=None):
        self.status = status
        self.headers = dict(headers or {})
        if isinstance(payload, (dict, list, tuple)):
            self.body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
            self.content_type = "application/json"
        elif isinstance(payload, bytes):
            self.body = payload
            self.content_type = content_type
        elif payload is None:
            self.body = b""
            self.content_type = content_type
        else:
            self.body = str(payload).encode("utf-8")
            self.content_type = content_type


def _ok(**kw):
    body = {"ok": True}
    body.update(kw)
    return Response(body)


def _int(value, default=0):
    try:
        return int(value)
    except (TypeError, ValueError):
        return default


def _float(value, default=0.0):
    try:
        return float(value)
    except (TypeError, ValueError):
        return default


class Api:
    def __init__(self, ctx):
        self.ctx = ctx
        self.ds = ctx.dataset
        self.user = None
        self.routes = {}
        self._register()

    # ------------------------------------------------------------- plumbing
    def _register(self):
        r = self.routes
        r[("GET", "/api/auth/me")] = self.auth_me
        r[("POST", "/api/auth/touch")] = lambda q, b: _ok()
        r[("GET", "/api/status")] = lambda q, b: Response(self.ds.status())
        r[("GET", "/api/version")] = lambda q, b: Response(
            {"version": "5.0.138", "hostVersion": "5.0.138", "masterVersion": "5.0.138",
             "slaveVersion": "5.0.40", "hostedC6Version": "2.12.11", "board": "ESP32-P4"}
        )
        r[("GET", "/api/theme")] = lambda q, b: Response({"theme": self.user.get("theme", "dark")})
        r[("POST", "/api/theme")] = self.theme_post
        r[("GET", "/api/device-types")] = lambda q, b: Response(self.ds.device_types())

        r[("GET", "/api/devices")] = self.devices_get
        r[("POST", "/api/devices")] = self.devices_post
        r[("DELETE", "/api/devices")] = self.devices_delete
        r[("GET", "/api/devices/store")] = lambda q, b: Response(self.ds.devices)
        r[("GET", "/api/devices/found")] = self.devices_found
        r[("POST", "/api/devices/command")] = self.devices_command
        r[("GET", "/api/devices/configure")] = self.devices_configure_get
        r[("POST", "/api/devices/configure")] = self.devices_configure_post
        r[("POST", "/api/devices/rebind")] = self.devices_rebind
        r[("POST", "/api/devices/search")] = self.devices_search
        r[("POST", "/api/devices/search/stop")] = self.devices_search_stop

        r[("GET", "/api/consoles")] = self.consoles_get
        r[("GET", "/api/consoles/mine")] = self.consoles_mine
        r[("GET", "/api/consoles/item")] = self.console_get
        r[("GET", "/api/consoles/store")] = lambda q, b: Response(self.ds.consoles)
        r[("POST", "/api/consoles")] = self.console_post
        r[("POST", "/api/consoles/update")] = self.console_post
        r[("DELETE", "/api/consoles")] = self.console_delete
        r[("POST", "/api/consoles/restore")] = self.console_restore
        r[("POST", "/api/consoles/run-action")] = self.console_run_action

        r[("GET", "/api/automations")] = lambda q, b: Response(self.ds.automations)
        r[("GET", "/api/automations/item")] = self.automation_get
        r[("GET", "/api/automations/active")] = lambda q, b: Response(
            [{"name": a["name"], "active": a.get("active", False)} for a in self.ds.automations]
        )
        r[("GET", "/api/automations/store")] = lambda q, b: Response(self.ds.automations)
        r[("POST", "/api/automations")] = self.automation_post
        r[("POST", "/api/automations/update")] = self.automation_post
        r[("POST", "/api/automations/active")] = self.automation_active
        r[("DELETE", "/api/automations")] = self.automation_delete
        r[("POST", "/api/automations/restore")] = self.automation_restore

        r[("GET", "/api/scenes")] = lambda q, b: Response(self.ds.scenes)
        r[("GET", "/api/scenes/item")] = self.scene_get
        r[("GET", "/api/scenes/view")] = self.scene_get
        r[("GET", "/api/scenes/store")] = lambda q, b: Response(self.ds.scenes)
        r[("POST", "/api/scenes")] = self.scene_post
        r[("POST", "/api/scenes/update")] = self.scene_post
        r[("DELETE", "/api/scenes")] = self.scene_delete
        r[("GET", "/api/scenes/bake")] = lambda q, b: Response({"ok": True, "baked": True})
        r[("POST", "/api/scenes/restore")] = self.scene_restore

        r[("GET", "/api/cameras")] = lambda q, b: Response(self.ds.cameras)
        r[("GET", "/api/cameras/item")] = self.camera_get
        r[("GET", "/api/cameras/store")] = lambda q, b: Response(self.ds.cameras)
        r[("GET", "/api/cameras/media")] = self.camera_media
        r[("POST", "/api/cameras")] = self.camera_post
        r[("POST", "/api/cameras/update")] = self.camera_post
        r[("DELETE", "/api/cameras")] = self.camera_delete
        r[("POST", "/api/cameras/restore")] = self.camera_restore
        r[("GET", "/api/cameras/discover")] = self.camera_discover_get
        r[("POST", "/api/cameras/discover/start")] = self.camera_discover_start
        r[("POST", "/api/cameras/discover/stop")] = lambda q, b: _ok()
        r[("POST", "/api/cameras/discover/clear")] = self.camera_discover_clear
        r[("POST", "/api/cameras/test")] = self.camera_test
        r[("GET", "/api/cameras/test/status")] = self.camera_test_status
        r[("POST", "/api/cameras/test-snapshots")] = self.camera_test

        r[("GET", "/api/users")] = lambda q, b: Response(self.ds.users)
        r[("POST", "/api/users")] = self.user_post
        r[("POST", "/api/users/update")] = self.user_post
        r[("DELETE", "/api/users")] = self.user_delete

        for path, key in (
            ("/api/wifi", "wifi"), ("/api/mqtt", "mqtt"), ("/api/zigbee", "zigbee"),
            ("/api/hardware", "hardware"), ("/api/email", "email"), ("/api/datetime", "datetime"),
        ):
            r[("GET", path)] = self._settings_get(key)
            r[("POST", path)] = self._settings_post(key)

        r[("GET", "/api/interconnect")] = lambda q, b: Response(self.ds.interconnect)
        r[("POST", "/api/interconnect")] = self.interconnect_post
        r[("GET", "/api/interconnect/export")] = lambda q, b: Response(self.ds.interconnect)
        r[("POST", "/api/interconnect/import")] = self.interconnect_import
        r[("GET", "/api/slave-reset-pause")] = lambda q, b: Response(self.ctx.slave_pause)
        r[("POST", "/api/slave-reset-pause")] = self.slave_pause_post
        r[("GET", "/api/history")] = self.history_get
        r[("GET", "/api/log")] = lambda q, b: Response(self.ds.log_text(), content_type="text/plain; charset=utf-8")
        r[("GET", "/api/log/download")] = self.log_download
        r[("GET", "/api/settings/export")] = lambda q, b: Response(self.export_all())
        r[("POST", "/api/settings/restore")] = self.settings_restore
        r[("POST", "/api/full-backup")] = self.full_backup
        r[("POST", "/api/full-restore")] = lambda q, b: _ok(restored=True)
        r[("GET", "/api/update/status")] = lambda q, b: Response(self.ds.update)
        r[("POST", "/api/update")] = self.update_post
        r[("POST", "/api/reboot")] = self.reboot_post

    def dispatch(self, method, path, query, body, user):
        self.user = user
        handler = self.routes.get((method, path))
        if handler is None:
            return None
        self._guard(method, path)
        data = {}
        if body:
            try:
                data = json.loads(body.decode("utf-8"))
            except Exception:
                try:
                    data = {k: v[0] for k, v in parse_qs(body.decode("utf-8")).items()}
                except Exception:
                    data = {}
        if not isinstance(data, dict):
            data = {}
        return handler(query, data)

    # ---------------------------------------------------------- permissions
    def _require(self, perm):
        u = self.user or {}
        if not u:
            raise ApiError(401, "sign in required")
        if u.get("isBlocked"):
            raise ApiError(403, "account blocked")
        if u.get("isAdmin"):
            return
        if perm and not u.get(perm):
            raise ApiError(403, "Not allowed for this user")

    def _admin(self):
        u = self.user or {}
        if not u:
            raise ApiError(401, "sign in required")
        if not u.get("isAdmin"):
            raise ApiError(403, "Administrator only")

    def _guard(self, method, path):
        for op_method, op_path, access, perm, _screens, _notes in contract.OPS:
            if op_path == path and (op_method == method or method == "POST"):
                if access == "admin":
                    self._admin()
                elif access == "user":
                    self._require("")
                if perm and access != "admin":
                    self._require(perm)
                return

    # ------------------------------------------------------------------ auth
    def auth_me(self, q, b):
        self._require("")
        public = dict(self.user)
        public.pop("password", None)
        return Response(public)

    def theme_post(self, q, b):
        theme = str(b.get("theme") or "").strip()
        if theme not in ("light", "dark"):
            raise ApiError(400, "theme must be light or dark")
        self.user["theme"] = theme
        self.ctx.touch("theme")
        return _ok(theme=theme)

    # --------------------------------------------------------------- devices
    def devices_get(self, q, b):
        self._require("")
        return Response(self.ds.devices)

    def devices_post(self, q, b):
        self._require("addDevices")
        name = str(b.get("name") or b.get("friendlyName") or "").strip()
        if not name:
            raise ApiError(400, "Device name is required")
        ieee = str(b.get("ieee") or "").strip()
        existing = next((d for d in self.ds.devices if d.get("ieee") == ieee), None) if ieee else None
        if ieee and existing is None:
            raise ApiError(404, "No such device")
        if any(d is not existing and d["name"].lower() == name.lower() for d in self.ds.devices):
            raise ApiError(409, "A device with that name already exists")
        if existing is not None:
            existing["name"] = name
            existing["friendlyName"] = name
            existing["type"] = str(b.get("type") or existing.get("type") or "mqtt")
            existing["transport"] = str(b.get("transport") or existing.get("transport") or "mqtt")
            existing["manufacturer"] = str(b.get("manufacturer") or existing.get("manufacturer") or "")
            existing["channels"] = int(b.get("channels") or existing.get("channels") or 1)
            existing["publishToMqtt"] = bool(b.get("publishToMqtt", existing.get("publishToMqtt", False)))
            existing["fullControl"] = bool(b.get("fullControl", existing.get("fullControl", False)))
            existing["debug"] = bool(b.get("debug", existing.get("debug", False)))
            if isinstance(b.get("customCommands"), list):
                existing["customCommands"] = b.get("customCommands")
            if isinstance(b.get("reportableData"), list):
                existing["reportableData"] = b.get("reportableData")
            if isinstance(b.get("userDataFields"), list):
                existing["userDataFields"] = b.get("userDataFields")
            existing["lastSeenText"] = existing.get("lastSeenText") or ""
            self.ctx.bump("device updated")
            self.ctx.activity("info", "device", "Device %s updated" % name)
            self.ctx.broadcast_device(existing)
            return Response(existing)
        dev = {
            "ieee": "mqtt:" + name.lower().replace(" ", "/"),
            "name": name,
            "friendlyName": name,
            "type": "mqtt",
            "manufacturer": str(b.get("manufacturer") or "MQTT"),
            "model": str(b.get("model") or "manual"),
            "online": True,
            "rssi": 0,
            "battery": None,
            "routerId": 0,
            "addedAt": self.ds.now,
            "state": {},
            "status": [{"ep": 1, "state": "OFF"}],
            "endpoints": [],
            "topics": {"state": str(b.get("stateTopic") or ""), "set": str(b.get("commandTopic") or "")},
            "transport": "mqtt",
            "channels": 1,
            "publishToMqtt": True,
            "configurable": True,
            "customCommands": [],
            "userDataFields": [],
            "reportableData": [],
            "firmware": None,
            "lastSeen": self.ds.now,
            "lastSeenText": "",
            "roomId": "living",
            "room": "Living room",
        }
        self.ds.devices.append(dev)
        self.ctx.bump("device created")
        self.ctx.activity("info", "device", "Manual device %s added" % name)
        self.ctx.broadcast_device(dev)
        return Response(dev, status=201)

    def devices_delete(self, q, b):
        self._require("removeDevices")
        ieee = str((q.get("ieee") or [""])[0] or b.get("ieee") or "")
        index = next((i for i, d in enumerate(self.ds.devices) if d["ieee"] == ieee), -1)
        if index < 0:
            raise ApiError(404, "No such device")
        dev = self.ds.devices.pop(index)
        self.ctx.bump("device removed")
        self.ctx.activity("warn", "device", "Device %s removed" % dev["name"])
        self.ctx.broadcast({"op": "remove", "ieee": ieee})
        return _ok(removed=ieee)

    def devices_found(self, q, b):
        self._require("")
        return Response(self.ctx.found_devices)

    def _apply_command(self, ieee, command):
        dev = next((d for d in self.ds.devices if d["ieee"] == ieee), None)
        if dev is None:
            raise ApiError(404, "No such device")
        if not dev.get("online"):
            raise ApiError(409, "Device is offline")
        text = str(command or "").strip()
        changed = {}
        for part in text.split(","):
            if "=" not in part:
                continue
            key, value = part.split("=", 1)
            key, value = key.strip(), value.strip()
            if key in ("state",):
                dev["state"]["state"] = value
                if dev.get("status"):
                    dev["status"][0]["state"] = value
            elif key in ("brightness", "position", "color_temp", "occupied_heating_setpoint"):
                try:
                    dev["state"][key] = int(float(value))
                except ValueError:
                    dev["state"][key] = value
            else:
                dev["state"][key] = value
            changed[key] = value
        dev["lastSeen"] = self.ds.now
        self.ctx.bump("device command")
        self.ctx.activity("info", "device", "%s → %s" % (dev["name"], text or "noop"))
        self.ctx.broadcast_device(dev)
        return {"device": dev, "changed": changed}

    def devices_command(self, q, b):
        self._require("controlDevices")
        ieee = str(b.get("ieee") or "")
        if not ieee:
            raise ApiError(400, "ieee is required")
        return _ok(**self._apply_command(ieee, b.get("command") or ""))

    def devices_configure_get(self, q, b):
        self._require("editDevices")
        ieee = str((q.get("ieee") or [""])[0])
        dev = next((d for d in self.ds.devices if d["ieee"] == ieee), None)
        if dev is None:
            raise ApiError(404, "No such device")
        attrs = []
        for row in dev.get("reportableData", []):
            attrs.append(
                {
                    "ep": row.get("ep", 1),
                    "cluster": row.get("cluster"),
                    "attribute": row.get("attribute"),
                    "value": row.get("value"),
                    "type": row.get("type", "string"),
                    "label": "%s / %s" % (row.get("cluster"), row.get("attribute")),
                }
            )
        return Response({"ieee": ieee, "attrs": attrs, "endpoints": dev.get("endpoints", [])})

    def devices_configure_post(self, q, b):
        self._require("editDevices")
        ieee = str(b.get("ieee") or (q.get("ieee") or [""])[0])
        dev = next((d for d in self.ds.devices if d["ieee"] == ieee), None)
        if dev is None:
            raise ApiError(404, "No such device")
        for row in b.get("attrs") or []:
            for target in dev.get("reportableData", []):
                if target.get("cluster") == row.get("cluster") and target.get("attribute") == row.get("attribute"):
                    target["value"] = str(row.get("value"))
        self.ctx.bump("device configured")
        self.ctx.broadcast_device(dev)
        return _ok()

    def devices_rebind(self, q, b):
        self._require("editDevices")
        ieee = str(b.get("ieee") or (q.get("ieee") or [""])[0])
        if not any(d["ieee"] == ieee for d in self.ds.devices):
            raise ApiError(404, "No such device")
        self.ctx.activity("info", "slave", "Rebind requested for %s" % ieee)
        return _ok()

    def devices_search(self, q, b):
        self._require("addDevices")
        seconds = _int(b.get("seconds") or 180, 180)
        self.ds.settings["zigbee"]["permitJoin"] = True
        self.ctx.found_devices = [
            {
                "ieee": "00:15:8d:00:ff:01:0a:11",
                "name": "",
                "manufacturer": "Aqara",
                "model": "Motion sensor P1",
                "rssi": -58,
                "type": "enddevice",
            },
            {
                "ieee": "84:2e:14:ff:02:0b:22",
                "name": "",
                "manufacturer": "IKEA",
                "model": "TRADFRI bulb E14 WS",
                "rssi": -66,
                "type": "router",
            },
        ]
        self.ctx.activity("info", "slave", "Permit join open for %d s" % seconds)
        return _ok(seconds=seconds)

    def devices_search_stop(self, q, b):
        self._require("addDevices")
        self.ds.settings["zigbee"]["permitJoin"] = False
        return _ok()

    # -------------------------------------------------------------- consoles
    def _console_public(self, console):
        return console

    def consoles_get(self, q, b):
        self._require("editConsoles")
        return Response([self._console_public(c) for c in self.ds.consoles])

    def consoles_mine(self, q, b):
        self._require("")
        ids = set(self.user.get("consoles") or [])
        if self.user.get("isAdmin") and not ids:
            ids = {c["id"] for c in self.ds.consoles}
        return Response([self._console_public(c) for c in self.ds.consoles if c["id"] in ids])

    def console_get(self, q, b):
        self._require("")
        cid = str((q.get("id") or [""])[0])
        console = next((c for c in self.ds.consoles if c["id"] == cid), None)
        if console is None:
            raise ApiError(404, "No such console")
        if not self.user.get("isAdmin") and cid not in (self.user.get("consoles") or []) and not self.user.get("editConsoles"):
            raise ApiError(403, "Console not assigned to this user")
        return Response(console)

    def console_post(self, q, b):
        self._require("editConsoles")
        cid = str(b.get("id") or "").strip()
        name = str(b.get("name") or "").strip()
        if not name:
            raise ApiError(400, "Console name is required")
        existing = next((c for c in self.ds.consoles if c["id"] == cid), None) if cid else None
        if existing is None:
            if any(c["name"].lower() == name.lower() for c in self.ds.consoles):
                raise ApiError(409, "A console with that name already exists")
            cid = "console-" + hashlib.sha1((name + str(self.ds.now)).encode()).hexdigest()[:8]
            console = {
                "id": cid,
                "name": name,
                "active": bool(b.get("active", True)),
                "columns": max(1, min(6, _int(b.get("columns") or 2, 2))),
                "owner": self.user["userName"],
                "sharedWith": [],
                "updatedAt": self.ds.now,
                "widgets": b.get("widgets") or [],
            }
            self.ds.consoles.append(console)
            self.user.setdefault("consoles", []).append(cid)
            self.ctx.bump("console created")
            self.ctx.activity("info", "host", "Console %s created" % name)
            self.ctx.broadcast({"op": "reload"}, "consoles")
            return Response(console, status=201)
        existing.update(
            {
                "name": name,
                "active": bool(b.get("active", existing.get("active", True))),
                "columns": max(1, min(6, _int(b.get("columns") or existing.get("columns", 2)))),
                "widgets": b.get("widgets", existing.get("widgets", [])),
                "updatedAt": self.ds.now,
            }
        )
        self.ctx.bump("console updated")
        self.ctx.broadcast({"op": "reload"}, "consoles")
        return Response(existing)

    def console_delete(self, q, b):
        self._require("editConsoles")
        cid = str((q.get("id") or [""])[0] or b.get("id") or "")
        index = next((i for i, c in enumerate(self.ds.consoles) if c["id"] == cid), -1)
        if index < 0:
            raise ApiError(404, "No such console")
        self.ds.consoles.pop(index)
        for user in self.ds.users:
            user["consoles"] = [x for x in user.get("consoles", []) if x != cid]
        self.ctx.bump("console deleted")
        self.ctx.broadcast({"op": "reload"}, "consoles")
        return _ok()

    def console_restore(self, q, b):
        self._require("editConsoles")
        items = b.get("consoles") if isinstance(b.get("consoles"), list) else b.get("items")
        if not isinstance(items, list):
            raise ApiError(400, "consoles array required")
        self.ds.consoles = items
        self.ctx.bump("consoles restored")
        self.ctx.broadcast({"op": "reload"}, "consoles")
        return _ok(count=len(items))

    def console_run_action(self, q, b):
        self._require("controlDevices")
        if b.get("automation"):
            name = str(b.get("automation"))
            rule = next((a for a in self.ds.automations if a["name"] == name), None)
            if rule is None:
                raise ApiError(404, "No such automation")
            rule["active"] = not rule.get("active", True)
            self.ctx.bump("automation toggled")
            return _ok(automation=rule)
        ieee = str(b.get("ieee") or "")
        command = b.get("command") or ""
        return _ok(**self._apply_command(ieee, command))

    # ----------------------------------------------------------- automations
    def _automation_find(self, name):
        return next((a for a in self.ds.automations if a["name"] == name), None)

    def automation_get(self, q, b):
        self._admin()
        name = str((q.get("name") or [""])[0])
        rule = self._automation_find(name)
        if rule is None:
            raise ApiError(404, "No such automation")
        return Response(rule)

    def automation_post(self, q, b):
        self._admin()
        name = str(b.get("name") or "").strip()
        if not name:
            raise ApiError(400, "Automation name is required")
        existing = self._automation_find(name)
        payload = {
            "name": name,
            "group": str(b.get("group") or "General"),
            "active": bool(b.get("active", True)),
            "triggers": b.get("triggers") or [],
            "conditions": b.get("conditions") or [],
            "actions": b.get("actions") or [],
            "lastRun": existing.get("lastRun") if existing else None,
            "runCount": existing.get("runCount", 0) if existing else 0,
            "updatedAt": self.ds.now,
        }
        if existing is None:
            if len(b.get("triggers") or []) == 0:
                raise ApiError(400, "At least one trigger is required")
            self.ds.automations.append(payload)
            self.ctx.bump("automation created")
            return Response(payload, status=201)
        existing.update(payload)
        self.ctx.bump("automation updated")
        return Response(existing)

    def automation_active(self, q, b):
        self._admin()
        name = str(b.get("name") or "")
        rule = self._automation_find(name)
        if rule is None:
            raise ApiError(404, "No such automation")
        rule["active"] = bool(b.get("active", not rule.get("active")))
        self.ctx.bump("automation toggled")
        return _ok(active=rule["active"])

    def automation_delete(self, q, b):
        self._admin()
        name = str((q.get("name") or [""])[0] or b.get("name") or "")
        index = next((i for i, a in enumerate(self.ds.automations) if a["name"] == name), -1)
        if index < 0:
            raise ApiError(404, "No such automation")
        self.ds.automations.pop(index)
        self.ctx.bump("automation deleted")
        return _ok()

    def automation_restore(self, q, b):
        self._admin()
        items = b.get("automations") if isinstance(b.get("automations"), list) else b.get("items")
        if not isinstance(items, list):
            raise ApiError(400, "automations array required")
        self.ds.automations = items
        self.ctx.bump("automations restored")
        return _ok(count=len(items))

    # ---------------------------------------------------------------- scenes
    def scene_get(self, q, b):
        self._require("")
        sid = _int((q.get("id") or ["0"])[0])
        scene = next((s for s in self.ds.scenes if s["id"] == sid), None)
        if scene is None:
            raise ApiError(404, "No such scene")
        return Response(scene)

    def scene_post(self, q, b):
        self._require("editScenes")
        sid = _int((q.get("id") or ["0"])[0] or b.get("id"))
        name = str(b.get("name") or "").strip()
        if not name:
            raise ApiError(400, "Scene name is required")
        existing = next((s for s in self.ds.scenes if s["id"] == sid), None) if sid else None
        if existing is None:
            sid = max([s["id"] for s in self.ds.scenes] + [0]) + 1
            scene = {
                "id": sid,
                "name": name,
                "hasBake": False,
                "sceneSize": _float(b.get("sceneSize") or 1.0, 1.0),
                "updatedAt": self.ds.now,
                "floors": b.get("floors") or [{"name": "Floor", "height": 0.01}],
                "walls": b.get("walls") or [],
                "windows": b.get("windows") or [],
                "doors": b.get("doors") or [],
                "zones": b.get("zones") or [],
                "pins": b.get("pins") or [],
                "sceneModel": b.get("sceneModel") or {"version": 2, "style": "plan"},
            }
            self.ds.scenes.append(scene)
            self.ctx.bump("scene created")
            return Response(scene, status=201)
        for key in ("name", "sceneSize", "floors", "walls", "windows", "doors", "zones", "pins", "sceneModel", "hasBake"):
            if key in b:
                existing[key] = b[key]
        existing["updatedAt"] = self.ds.now
        self.ctx.bump("scene updated")
        return Response(existing)

    def scene_delete(self, q, b):
        self._require("editScenes")
        sid = _int((q.get("id") or ["0"])[0] or b.get("id"))
        index = next((i for i, s in enumerate(self.ds.scenes) if s["id"] == sid), -1)
        if index < 0:
            raise ApiError(404, "No such scene")
        self.ds.scenes.pop(index)
        self.ctx.bump("scene deleted")
        return _ok()

    def scene_restore(self, q, b):
        self._require("editScenes")
        items = b.get("scenes") if isinstance(b.get("scenes"), list) else b.get("items")
        if not isinstance(items, list):
            raise ApiError(400, "scenes array required")
        self.ds.scenes = items
        self.ctx.bump("scenes restored")
        return _ok(count=len(items))

    # --------------------------------------------------------------- cameras
    def camera_get(self, q, b):
        self._require("")
        cid = str((q.get("id") or [""])[0])
        cam = next((c for c in self.ds.cameras if c["id"] == cid), None)
        if cam is None:
            raise ApiError(404, "No such camera")
        if not self.user.get("isAdmin") and cam.get("users") and self.user["userName"] not in cam["users"]:
            raise ApiError(403, "Camera not shared with this user")
        return Response(cam)

    def camera_post(self, q, b):
        self._admin()
        cid = str(b.get("id") or "").strip()
        name = str(b.get("name") or "").strip()
        if not name:
            raise ApiError(400, "Camera name is required")
        existing = next((c for c in self.ds.cameras if c["id"] == cid), None) if cid else None
        payload = {
            "name": name,
            "host": str(b.get("host") or ""),
            "port": _int(b.get("port") or 554, 554),
            "manufacturer": str(b.get("manufacturer") or "ONVIF"),
            "model": str(b.get("model") or ""),
            "active": bool(b.get("active", True)),
            "url": str(b.get("url") or ""),
            "subStreamUrl": str(b.get("subStreamUrl") or ""),
            "username": str(b.get("username") or ""),
            "status": "online" if b.get("active", True) else "disabled",
            "lastSeen": self.ds.now,
            "users": b.get("users") or [],
        }
        if existing is None:
            cid = "cam-" + hashlib.sha1(name.encode()).hexdigest()[:8]
            cam = {"id": cid, "snapshotUrl": "/api/cameras/media?id=" + cid}
            cam.update(payload)
            self.ds.cameras.append(cam)
            self.ctx.bump("camera created")
            self.ctx.activity("info", "host", "Camera %s added" % name)
            return Response(cam, status=201)
        existing.update(payload)
        self.ctx.bump("camera updated")
        return Response(existing)

    def camera_delete(self, q, b):
        self._admin()
        cid = str((q.get("id") or [""])[0] or b.get("id") or "")
        index = next((i for i, c in enumerate(self.ds.cameras) if c["id"] == cid), -1)
        if index < 0:
            raise ApiError(404, "No such camera")
        self.ds.cameras.pop(index)
        self.ctx.bump("camera deleted")
        return _ok()

    def camera_restore(self, q, b):
        self._admin()
        items = b.get("cameras") if isinstance(b.get("cameras"), list) else b.get("items")
        if not isinstance(items, list):
            raise ApiError(400, "cameras array required")
        self.ds.cameras = items
        self.ctx.bump("cameras restored")
        return _ok(count=len(items))

    def camera_discover_get(self, q, b):
        self._admin()
        return Response(self.ctx.discovered_cameras)

    def camera_discover_start(self, q, b):
        self._admin()
        self.ctx.discovered_cameras = [
            {"host": "192.168.10.31", "port": 554, "manufacturer": "Reolink", "model": "RLC-520A",
             "name": "Porch", "url": "rtsp://192.168.10.31:554/h264Preview_01_main"},
            {"host": "192.168.10.32", "port": 554, "manufacturer": "Dahua", "model": "IPC-HDW2231",
             "name": "Utility", "url": "rtsp://192.168.10.32:554/cam/realmonitor?channel=1&subtype=0"},
        ]
        return _ok(started=True)

    def camera_discover_clear(self, q, b):
        self._admin()
        self.ctx.discovered_cameras = []
        return _ok()

    def camera_test(self, q, b):
        self._admin()
        cid = str(b.get("id") or "")
        cam = next((c for c in self.ds.cameras if c["id"] == cid), None)
        if cam is None:
            raise ApiError(404, "No such camera")
        ok = cam.get("host", "").startswith("192.168.10.2")
        self.ctx.camera_test = {
            "id": cid,
            "phase": "done" if ok else "failed",
            "ok": ok,
            "message": "Snapshot received" if ok else "Connection refused",
            "percent": 100,
        }
        return _ok(**self.ctx.camera_test)

    def camera_test_status(self, q, b):
        self._admin()
        return Response(self.ctx.camera_test or {"phase": "idle"})

    def camera_media(self, q, b):
        self._require("")
        cid = str((q.get("id") or [""])[0])
        if not any(c["id"] == cid for c in self.ds.cameras):
            raise ApiError(404, "No such camera")
        return Response(_snapshot_png(cid), content_type="image/png")

    # ------------------------------------------------------------------ users
    def user_post(self, q, b):
        self._require("editUsers")
        name = str(b.get("userName") or b.get("name") or "").strip()
        if not name:
            raise ApiError(400, "User name is required")
        if len(name) > 24:
            raise ApiError(400, "User name is too long")
        existing = next((u for u in self.ds.users if u["userName"] == name), None)
        password = str(b.get("password") or "")
        if existing is None and len(password) < 4:
            raise ApiError(400, "Password is required")
        flags = {}
        for key in ("isAdmin", "editDevices", "addDevices", "removeDevices", "editUsers",
                    "editConsoles", "editScenes", "monitor", "controlDevices", "isBlocked"):
            if key in b:
                flags[key] = bool(b.get(key))
        if existing is None:
            user = {
                "userName": name,
                "addedAt": self.ds.now,
                "isAdmin": flags.get("isAdmin", False),
                "editDevices": flags.get("editDevices", False),
                "addDevices": flags.get("addDevices", False),
                "removeDevices": flags.get("removeDevices", False),
                "editUsers": flags.get("editUsers", False),
                "editConsoles": flags.get("editConsoles", False),
                "editScenes": flags.get("editScenes", False),
                "monitor": flags.get("monitor", True),
                "controlDevices": flags.get("controlDevices", False),
                "isBlocked": flags.get("isBlocked", False),
                "theme": str(b.get("theme") or "dark"),
                "consoles": list(b.get("consoles") or []),
            }
            self.ds.users.append(user)
            self.ctx.bump("user created")
            return Response(user, status=201)
        existing.update(flags)
        if "consoles" in b:
            existing["consoles"] = list(b.get("consoles") or [])
        if b.get("theme") in ("light", "dark"):
            existing["theme"] = b["theme"]
        self.ctx.bump("user updated")
        return Response(existing)

    def user_delete(self, q, b):
        self._require("editUsers")
        name = str((q.get("userName") or [""])[0] or b.get("userName") or "")
        target = next((u for u in self.ds.users if u["userName"] == name), None)
        if target is None:
            raise ApiError(404, "No such user")
        if target["userName"] == self.user["userName"]:
            raise ApiError(400, "You cannot delete your own account")
        admins = [u for u in self.ds.users if u.get("isAdmin") and not u.get("isBlocked")]
        if target.get("isAdmin") and len(admins) <= 1:
            raise ApiError(409, "The last administrator cannot be removed")
        self.ds.users.remove(target)
        for console in self.ds.consoles:
            console["sharedWith"] = [u for u in console.get("sharedWith", []) if u != name]
        self.ctx.bump("user deleted")
        return _ok()

    # --------------------------------------------------------------- settings
    def _settings_get(self, key):
        def handler(q, b):
            self._require("")
            return Response(self.ds.settings[key])
        return handler

    def _settings_post(self, key):
        def handler(q, b):
            if key in ("wifi", "mqtt", "zigbee", "hardware", "email"):
                self._admin()
            else:
                self._require("")
            payload = self.ds.settings[key]
            for field, value in b.items():
                if field in payload or key in ("hardware", "zigbee", "email", "datetime"):
                    payload[field] = value
            if key == "datetime":
                payload["routerDateTime"] = str(b.get("routerDateTime") or payload.get("routerDateTime"))
            self.ctx.bump("%s settings saved" % key)
            self.ctx.activity("info", "host", "%s settings saved" % key.title())
            return Response(payload)
        return handler

    def interconnect_post(self, q, b):
        self._admin()
        for key in ("role", "routerName", "peers", "networks"):
            if key in b:
                self.ds.interconnect[key] = b[key]
        self.ds.interconnect["queueUsed"] = 0
        self.ds.interconnect["queueDepth"] = 1024
        self.ctx.bump("interconnect saved")
        self.ctx.broadcast({"op": "update", "interconnect": self.ds.interconnect}, "interconnect")
        return Response(self.ds.interconnect)

    def interconnect_import(self, q, b):
        self._admin()
        payload = b.get("interconnect") if isinstance(b.get("interconnect"), dict) else b
        if not isinstance(payload, dict):
            raise ApiError(400, "interconnect object required")
        self.ds.interconnect.update(payload)
        self.ctx.bump("interconnect imported")
        return Response(self.ds.interconnect)

    def slave_pause_post(self, q, b):
        self._admin()
        self.ctx.slave_pause = {
            "active": bool(b.get("active")),
            "remainingSec": 0 if not b.get("active") else 300,
        }
        return Response(self.ctx.slave_pause)

    # ---------------------------------------------------------------- history
    def history_get(self, q, b):
        self._require("")
        ieee = str((q.get("ieee") or [""])[0])
        param = str((q.get("param") or ["state"])[0])
        now = self.ds.now
        end = _int((q.get("to") or [now])[0], now)
        start = _int((q.get("from") or [end - 24 * 3600])[0], end - 24 * 3600)
        if end <= start:
            end = start + 3600
        return Response(self.ds.history_series(ieee, param, start, end))

    def log_download(self, q, b):
        self._require("")
        return Response(
            self.ds.log_text(),
            content_type="text/plain; charset=utf-8",
            headers={"Content-Disposition": 'attachment; filename="mini-ha-router.log"'},
        )

    # --------------------------------------------------------------- backups
    def export_all(self):
        return {
            "schema": 1,
            "exportedAt": self.ds.now,
            "devices": self.ds.devices,
            "consoles": self.ds.consoles,
            "automations": self.ds.automations,
            "scenes": self.ds.scenes,
            "cameras": self.ds.cameras,
            "users": [{k: v for k, v in u.items()} for u in self.ds.users],
            "mqtt": self.ds.settings["mqtt"],
            "zigbee": self.ds.settings["zigbee"],
            "hardware": self.ds.settings["hardware"],
            "email": self.ds.settings["email"],
            "interconnect": self.ds.interconnect,
            "note": "Wi-Fi credentials are never exported (ADR 0006).",
        }

    def settings_restore(self, q, b):
        self._admin()
        applied = []
        for key, store in (("devices", "devices"), ("consoles", "consoles"),
                           ("automations", "automations"), ("scenes", "scenes"), ("cameras", "cameras")):
            if isinstance(b.get(key), list):
                setattr(self.ds, store, b[key])
                applied.append(key)
        if isinstance(b.get("users"), list):
            self.ds.users = b["users"]
            applied.append("users")
        for key in ("mqtt", "zigbee", "hardware", "email", "interconnect"):
            if isinstance(b.get(key), dict):
                target = self.ds.interconnect if key == "interconnect" else self.ds.settings[key]
                target.update(b[key])
                applied.append(key)
        self.ctx.bump("settings restored")
        self.ctx.activity("warn", "host", "Settings restored: %s" % ", ".join(applied))
        return _ok(applied=applied)

    def full_backup(self, q, b):
        self._admin()
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as zf:
            zf.writestr("settings.json", json.dumps(self.export_all(), ensure_ascii=False, indent=1))
            zf.writestr("log.txt", self.ds.log_text())
            zf.writestr("manifest.txt", "Mini-HA router mock backup\nsynthetic content only\n")
        self.ctx.bump("full backup")
        return Response(
            buf.getvalue(),
            content_type="application/zip",
            headers={"Content-Disposition": 'attachment; filename="mini-ha-backup.zip"'},
        )

    def update_post(self, q, b):
        self._admin()
        self.ds.update.update(
            {
                "phase": "staged" if not b.get("dryRun") else "idle",
                "needsReboot": True,
                "hostPercent": 100,
                "slavePercent": 100,
                "message": "Mock upload accepted — no firmware was written",
            }
        )
        self.ctx.bump("update staged")
        return _ok(update=self.ds.update)

    def reboot_post(self, q, b):
        self._admin()
        self.ctx.activity("warn", "host", "Reboot requested from the console (mock: ignored)")
        return _ok(reboot=True)


# --------------------------------------------------------------------- images
def _snapshot_png(seed_text):
    """A deterministic synthetic dusk snapshot, no third-party image library."""
    width, height = 480, 270
    digest = hashlib.sha1(seed_text.encode()).digest()
    rows = []
    for y in range(height):
        row = bytearray([0])
        for x in range(width):
            # Sky gradient with a low warm band near the horizon and grain.
            t = y / float(height)
            r = int(28 + 54 * t + digest[0] % 12)
            g = int(38 + 44 * t + digest[1] % 9)
            b = int(52 + 32 * t + digest[2] % 7)
            if 150 <= y <= 176:
                r += 42
                g += 22
                b += 4
            noise = ((x * 13 + y * 7 + digest[3]) % 11) - 5
            row += bytes((max(0, min(255, r + noise)), max(0, min(255, g + noise)), max(0, min(255, b + noise))))
        rows.append(bytes(row))
    raw = b"".join(rows)

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
