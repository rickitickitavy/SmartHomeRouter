#!/usr/bin/env python3
"""Local preview server for the Mini-HA web console (data/index.html).

The console normally talks to the ESP32 firmware over HTTP + WebSocket.  This
script serves the very same `data/` assets from the repo and answers the REST /
WS calls with demo data so the UI can be clicked through on a laptop without
any board attached.

Usage:
    python3 tools/local-preview/serve_preview.py [--port 8765] [--host 127.0.0.1]

Sign in with any non-empty user name and password (admin/admin works).
Everything is in-memory: saves are acknowledged but not persisted.
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import json
import os
import struct
import sys
import threading
import time
from http import HTTPStatus
from http.cookies import SimpleCookie
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DATA_DIR = os.path.join(ROOT, "data")
SESSION_COOKIE = "preview_session"
WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

STARTED_AT = time.time()
SESSIONS: set[str] = set()
LOCK = threading.Lock()

DEMO_DEVICES = [
    {
        "ieee": "00:11:22:33:44:55:66:01",
        "name": "Kitchen light",
        "friendlyName": "Kitchen light",
        "type": "router",
        "manufacturer": "Demo",
        "model": "SmartPlug 200",
        "online": True,
        "rssi": -54,
        "battery": 100,
        "routerId": 0,
        "addedAt": int(STARTED_AT) - 86400,
        "state": {"state": "ON", "brightness": 180},
        "status": [{"ep": 1, "state": "ON"}],
        "endpoints": [{"endpoint": 1, "clusters": ["0x0006", "0x0008"]}],
        "topics": {"state": "z2m/kitchen/light/state", "set": "z2m/kitchen/light/set"},
    },
    {
        "ieee": "00:11:22:33:44:55:66:02",
        "name": "Hall sensor",
        "friendlyName": "Hall sensor",
        "type": "enddevice",
        "manufacturer": "Demo",
        "model": "MotionSensor",
        "online": True,
        "rssi": -67,
        "battery": 82,
        "routerId": 1,
        "addedAt": int(STARTED_AT) - 7200,
        "state": {"occupancy": True, "temperature": 21.4},
        "status": [{"ep": 1, "state": "ON"}],
        "reportableValues": [
            {"ep": 1, "cluster": "0x0402", "attribute": "0x0000", "value": "21.4"}
        ],
        "endpoints": [{"endpoint": 1, "clusters": ["0x0406", "0x0402"]}],
        "topics": {"state": "z2m/hall/sensor/state"},
    },
    {
        "ieee": "00:11:22:33:44:55:66:03",
        "name": "Garage door",
        "friendlyName": "Garage door",
        "type": "enddevice",
        "manufacturer": "Demo",
        "model": "DoorSensor",
        "online": False,
        "rssi": -81,
        "battery": 47,
        "routerId": 1,
        "addedAt": int(STARTED_AT) - 172800,
        "state": {"contact": False},
        "status": [{"ep": 1, "state": "OFF"}],
        "endpoints": [{"endpoint": 1, "clusters": ["0x0006"]}],
        "topics": {},
    },
    {
        "ieee": "mqtt:lamp/desk",
        "name": "Desk lamp (MQTT)",
        "friendlyName": "Desk lamp",
        "type": "mqtt",
        "manufacturer": "MQTT",
        "model": "lamp",
        "online": True,
        "rssi": 0,
        "battery": 0,
        "routerId": 0,
        "addedAt": int(STARTED_AT) - 3600,
        "state": {"state": "OFF"},
        "status": [{"ep": 1, "state": "OFF"}],
        "endpoints": [],
        "topics": {"state": "z2m/lamp/desk/state", "set": "z2m/lamp/desk/set"},
    },
]

DEMO_USERS = [
    {
        "userName": "admin",
        "addedAt": 1700000000,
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
        "consoles": [],
    },
    {
        "userName": "guest",
        "addedAt": 1700000100,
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
        "theme": "light",
        "consoles": [],
    },
]

DEMO_AUTOMATIONS = [
    {
        "name": "Hall light on motion",
        "group": "Lighting",
        "active": True,
        "triggers": [{"kind": "device", "ieee": "00:11:22:33:44:55:66:02", "key": "occupancy", "value": "true"}],
        "conditions": [],
        "actions": [{"kind": "command", "ieee": "00:11:22:33:44:55:66:01", "command": "state=ON"}],
    },
    {
        "name": "Night lamp off",
        "group": "Lighting",
        "active": False,
        "triggers": [{"kind": "time", "at": "23:00"}],
        "conditions": [],
        "actions": [{"kind": "command", "ieee": "00:11:22:33:44:55:66:01", "command": "state=OFF"}],
    },
]

DEMO_CONSOLES = [
    {
        "id": "demo-home",
        "name": "Home",
        "active": True,
        "columns": 2,
        "widgets": [
            {
                "title": "Kitchen",
                "showGroupOnOff": False,
                "fullWidth": False,
                "viewport": "vertical",
                "devices": [
                    {
                        "ieee": "00:11:22:33:44:55:66:01",
                        "channel": 1,
                        "title": "Kitchen light",
                        "unit": "",
                        "decimals": 0,
                        "param": "state",
                        "viewStyle": "icon",
                        "icon": "mdi:lightbulb",
                    }
                ],
            },
            {
                "title": "Hall",
                "showGroupOnOff": False,
                "fullWidth": False,
                "viewport": "vertical",
                "devices": [
                    {
                        "ieee": "00:11:22:33:44:55:66:02",
                        "channel": 1,
                        "title": "Motion",
                        "unit": "",
                        "decimals": 0,
                        "param": "occupancy",
                        "viewStyle": "icon",
                        "icon": "mdi:motion-sensor",
                    }
                ],
            },
        ],
    }
]

DEMO_SCENES = [
    {
        "id": 1,
        "name": "Ground floor",
        "hasBake": False,
        "pins": [],
        "sceneSize": 1.0,
        "floors": [{"name": "Floor 1", "height": 0.01}],
        "walls": [],
        "windows": [],
        "doors": [],
    }
]


def gateway_status() -> dict:
    uptime = int(time.time() - STARTED_AT)
    return {
        "version": "5.0.138-preview",
        "masterVersion": "5.0.138-preview",
        "slaveVersion": "5.0.40-preview",
        "zigbeeDevices": len([d for d in DEMO_DEVICES if d["type"] != "mqtt"]),
        "zigbeeOnline": len([d for d in DEMO_DEVICES if d["type"] != "mqtt" and d["online"]]),
        "mqttDevices": len([d for d in DEMO_DEVICES if d["type"] == "mqtt"]),
        "mqttOnline": len([d for d in DEMO_DEVICES if d["type"] == "mqtt" and d["online"]]),
        "packetsTx": 1284,
        "packetsRx": 3921,
        "mqttPacketsTx": 412,
        "mqttPacketsRx": 88,
        "repeaterPacketsTx": 0,
        "repeaterPacketsRx": 0,
        "actionQueue": 0,
        "heapFreeKb": 184320,
        "heapFreePercent": 76,
        "psramFreeKb": 1400832,
        "psramFreePercent": 91,
        "psramPresent": True,
        "historyEntries": 0,
        "historyPages": 0,
        "historyPsramKiB": 0,
        "historyValuesStored": 0,
        "historyFlashSecondsToSave": 0,
        "historySdSecondsToSave": 0,
        "historyIngestMode": "stopped",
        "hostCpu0Percent": 7,
        "hostCpu1Percent": 5,
        "mqttConnectionCount": 1,
        "mqttInboundConnections": 1,
        "mqttOutboundConnections": 0,
        "mqttServerType": "local",
        "mqttTopicCount": 6,
        "totalInboundConnections": 12,
        "totalOutboundConnections": 3,
        "webActiveConnections": 2,
        "wifiBssid": "z2m-gateway",
        "wifiMode": "AP",
        "wifiStaMac": "02:00:00:12:34:56",
        "onlineSec": uptime,
        "routerDateTime": time.strftime("%Y-%m-%d %H:%M:%S"),
    }


HARDWARE_SETTINGS = {
    "spiSpeedHz": 500000,
    "rfUpdateSpiSpeedHz": 1000000,
    "blueLedBrightness": 100,
    "greenLedBrightness": 100,
    "historyMaxStoreDays": 7,
    "historySweepIntervalMin": 10,
    "historyMaxSizeKiB": 4096,
    "historyMaxSizeKiBMax": 65534,
    "historyEntrySize": 1024,
    "lowMemoryThresholdKb": 16,
    "timeZone": "Europe/Moscow",
    "timeZoneOffsetMin": 180,
    "wsBroadcastRateLimitMs": 200,
    "statusBroadcastMinIntervalMs": 1000,
    "bornIntervalMin": 30,
}

WIFI_SETTINGS = {
    "bssid": "z2m-gateway",
    "password": "00000000",
    "deviceName": "mini-ha-router",
    "apIp": "192.168.0.1",
    "mode": "AP",
    "otgEnabled": False,
}

MQTT_SETTINGS = {
    "serverType": "local",
    "server": "192.168.0.1",
    "port": 1883,
    "username": "",
    "password": "",
    "baseTopic": "z2m",
    "reconnectIntervalMs": 3000,
    "clientTimeoutMs": 200,
    "serverBornTopic": "",
}

ZIGBEE_SETTINGS = {"channel": 15, "permitJoinOnBootSec": 180}
DATETIME_SETTINGS = {
    "timeZone": "Europe/Moscow",
    "routerDateTime": time.strftime("%Y-%m-%d %H:%M:%S"),
    "ntpAvailable": False,
}
EMAIL_SETTINGS = {
    "enabled": False,
    "server": "",
    "port": 587,
    "username": "",
    "password": "",
    "from": "",
    "to": "",
}
INTERCONNECT_STATE = {"role": "Standalone", "peers": [], "networks": []}
UPDATE_STATUS = {
    "phase": "idle",
    "needsReboot": False,
    "hostPercent": 0,
    "slavePercent": 0,
    "message": "",
}
def log_text() -> str:
    stamp = time.strftime("%Y-%m-%d %H:%M:%S")
    return "\n".join(
        [
            "%s [host] preview server ready" % stamp,
            "%s [host] demo devices loaded (%d)" % (stamp, len(DEMO_DEVICES)),
            "%s [host] mock backend: saves are not persisted" % stamp,
            "",
        ]
    )


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "MiniHAPreview/1.0"

    # ---------- helpers -------------------------------------------------
    def log_message(self, fmt: str, *args) -> None:  # noqa: D401
        sys.stderr.write("[preview] %s %s\n" % (self.address_string(), fmt % args))

    def _session(self) -> str | None:
        raw = self.headers.get("Cookie")
        if not raw:
            return None
        jar = SimpleCookie()
        try:
            jar.load(raw)
        except Exception:
            return None
        morsel = jar.get(SESSION_COOKIE)
        return morsel.value if morsel else None

    def _authed(self) -> bool:
        token = self._session()
        with LOCK:
            return bool(token and token in SESSIONS)

    def _send(self, status: int, body: bytes, content_type: str, extra: dict | None = None) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        for key, value in (extra or {}).items():
            self.send_header(key, value)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def _json(self, payload, status: int = 200, extra: dict | None = None) -> None:
        body = json.dumps(payload).encode("utf-8")
        self._send(status, body, "application/json", extra)

    def _text(self, text: str, status: int = 200) -> None:
        self._send(status, text.encode("utf-8"), "text/plain; charset=utf-8")

    def _read_body(self) -> bytes:
        length = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(length) if length else b""

    def _read_json(self):
        raw = self._read_body()
        if not raw:
            return {}
        try:
            return json.loads(raw)
        except Exception:
            return {}

    def _unauth(self) -> None:
        self._json({"error": "sign in required"}, status=401)

    # ---------- HTTP verbs ----------------------------------------------
    def handle(self) -> None:
        try:
            super().handle()
        except (ConnectionResetError, BrokenPipeError):
            pass

    def do_GET(self) -> None:  # noqa: N802
        parsed = urlparse(self.path)
        path = parsed.path
        if path == "/ws/devices" or path == "/ws/consoles" or path == "/ws/interconnect":
            self._websocket()
            return
        if path.startswith("/api/"):
            self._api_get(path, parse_qs(parsed.query))
            return
        self._static(path)

    def do_POST(self) -> None:  # noqa: N802
        parsed = urlparse(self.path)
        self._api_post(parsed.path, parse_qs(parsed.query))

    def do_HEAD(self) -> None:  # noqa: N802
        self.do_GET()

    # ---------- static ---------------------------------------------------
    def _static(self, path: str) -> None:
        if path == "/favicon.ico":
            self._send(204, b"", "image/x-icon")
            return
        if path in ("", "/"):
            path = "/index.html"
        rel = os.path.normpath(path.lstrip("/"))
        target = os.path.join(DATA_DIR, rel)
        if not target.startswith(DATA_DIR) or not os.path.isfile(target):
            self._text("Not found", status=404)
            return
        ext = os.path.splitext(target)[1].lower()
        types = {
            ".html": "text/html; charset=utf-8",
            ".css": "text/css; charset=utf-8",
            ".js": "application/javascript; charset=utf-8",
            ".json": "application/json",
            ".png": "image/png",
            ".jpg": "image/jpeg",
            ".svg": "image/svg+xml",
            ".ico": "image/x-icon",
            ".woff2": "font/woff2",
        }
        with open(target, "rb") as handle:
            body = handle.read()
        self._send(200, body, types.get(ext, "application/octet-stream"))

    # ---------- REST -----------------------------------------------------
    def _api_get(self, path: str, query: dict) -> None:
        if path == "/api/auth/me":
            if not self._authed():
                self._unauth()
                return
            self._json(DEMO_USERS[0])
            return
        if path == "/api/auth/touch":
            self._json({"ok": True})
            return
        if not self._authed():
            self._unauth()
            return
        if path == "/api/status":
            self._json(gateway_status())
        elif path == "/api/version":
            self._json({"version": "5.0.138-preview", "masterVersion": "5.0.138-preview",
                        "slaveVersion": "5.0.40-preview"})
        elif path == "/api/update/status":
            self._json(UPDATE_STATUS)
        elif path == "/api/theme":
            self._json({"theme": DEMO_USERS[0]["theme"]})
        elif path == "/api/users":
            self._json(DEMO_USERS)
        elif path == "/api/wifi":
            self._json(WIFI_SETTINGS)
        elif path == "/api/mqtt":
            self._json(MQTT_SETTINGS)
        elif path == "/api/zigbee":
            self._json(ZIGBEE_SETTINGS)
        elif path == "/api/hardware":
            self._json(HARDWARE_SETTINGS)
        elif path == "/api/datetime":
            self._json(DATETIME_SETTINGS)
        elif path == "/api/email":
            self._json(EMAIL_SETTINGS)
        elif path == "/api/interconnect":
            self._json(INTERCONNECT_STATE)
        elif path == "/api/interconnect/export":
            self._json(INTERCONNECT_STATE)
        elif path == "/api/devices":
            self._json(DEMO_DEVICES)
        elif path == "/api/devices/found":
            self._json([])
        elif path == "/api/devices/store":
            self._json(DEMO_DEVICES)
        elif path == "/api/device-types":
            self._json([
                {"id": "unknown", "label": "Unknown"},
                {"id": "enddevice", "label": "End device"},
                {"id": "router", "label": "Router"},
                {"id": "mqtt", "label": "MQTT"},
            ])
        elif path == "/api/consoles":
            self._json(DEMO_CONSOLES)
        elif path == "/api/consoles/mine":
            self._json(DEMO_CONSOLES)
        elif path == "/api/consoles/item":
            self._json(DEMO_CONSOLES[0])
        elif path == "/api/consoles/store":
            self._json(DEMO_CONSOLES)
        elif path == "/api/automations":
            self._json(DEMO_AUTOMATIONS)
        elif path == "/api/automations/store":
            self._json(DEMO_AUTOMATIONS)
        elif path == "/api/automations/active":
            self._json([{"name": a["name"], "active": a["active"]} for a in DEMO_AUTOMATIONS])
        elif path == "/api/scenes":
            self._json(DEMO_SCENES)
        elif path == "/api/scenes/item":
            self._json(DEMO_SCENES[0])
        elif path == "/api/scenes/view":
            self._json(DEMO_SCENES[0])
        elif path == "/api/scenes/store":
            self._json(DEMO_SCENES)
        elif path == "/api/cameras":
            self._json([])
        elif path == "/api/cameras/store":
            self._json([])
        elif path == "/api/cameras/discover":
            self._json([])
        elif path == "/api/log":
            self._send(200, log_text().encode("utf-8"), "text/plain; charset=utf-8")
        elif path == "/api/log/download":
            self._send(200, log_text().encode("utf-8"), "text/plain; charset=utf-8",
                       {"Content-Disposition": 'attachment; filename="preview.log"'})
        elif path == "/api/history":
            self._json({"entries": [], "pages": 0})
        elif path == "/api/full-backup":
            self._text("preview backup")
        elif path == "/api/settings/export":
            self._json({"preview": True})
        else:
            self.log_message("UNHANDLED GET %s", path)
            self._json({"error": "not implemented in preview: %s" % path}, status=404)

    def _api_post(self, path: str, query: dict) -> None:
        if path == "/api/auth/login":
            body = self._read_json()
            user = str(body.get("userName") or "").strip()
            password = str(body.get("password") or "")
            if not user or not password:
                self._text("Invalid user name or password", status=401)
                return
            token = base64.urlsafe_b64encode(os.urandom(18)).decode("ascii").rstrip("=")
            with LOCK:
                SESSIONS.add(token)
            cookie = "%s=%s; Path=/; HttpOnly; SameSite=Lax" % (SESSION_COOKIE, token)
            self._json({"ok": True}, extra={"Set-Cookie": cookie})
            return
        if path == "/api/auth/logout":
            token = self._session()
            with LOCK:
                SESSIONS.discard(token or "")
            self._text("ok")
            return
        self._read_body()  # drain
        if not self._authed():
            self._unauth()
            return
        if path == "/api/theme":
            self._json({"ok": True})
        elif path == "/api/devices/command":
            self._json({"ok": True})
        elif path == "/api/devices/search":
            self._json({"ok": True})
        elif path == "/api/devices/search/stop":
            self._json({"ok": True})
        elif path == "/api/devices/configure":
            self._json({"ok": True})
        elif path == "/api/devices/rebind":
            self._json({"ok": True})
        elif path == "/api/consoles/run-action":
            self._json({"ok": True})
        elif path == "/api/reboot":
            self._json({"ok": True})
        elif path == "/api/update/status":
            self._json(UPDATE_STATUS)
        else:
            self.log_message("UNHANDLED POST %s", path)
            self._json({"ok": True, "preview": "not persisted"})

    # ---------- WebSocket ------------------------------------------------
    def _websocket(self) -> None:
        key = self.headers.get("Sec-WebSocket-Key")
        if not key:
            self._text("WebSocket upgrade required", status=400)
            return
        accept = base64.b64encode(hashlib.sha1((key + WS_GUID).encode("ascii")).digest()).decode("ascii")
        self.send_response(101, "Switching Protocols")
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        self.send_header("Sec-WebSocket-Accept", accept)
        self.end_headers()
        sock = self.connection
        try:
            while True:
                header = sock.recv(2)
                if len(header) < 2:
                    break
                first, second = header[0], header[1]
                opcode = first & 0x0F
                masked = bool(second & 0x80)
                length = second & 0x7F
                if length == 126:
                    length = struct.unpack("!H", self._recv_exact(2))[0]
                elif length == 127:
                    length = struct.unpack("!Q", self._recv_exact(8))[0]
                mask = self._recv_exact(4) if masked else b""
                payload = self._recv_exact(length) if length else b""
                if masked:
                    payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
                if opcode == 0x8:
                    self._ws_frame(0x8, b"")
                    break
                if opcode == 0x9:
                    self._ws_frame(0xA, payload)
                    continue
                if opcode == 0xA:
                    continue
                if opcode == 0x1:
                    try:
                        message = json.loads(payload.decode("utf-8"))
                    except Exception:
                        continue
                    if isinstance(message, dict) and message.get("op") == "ping":
                        self._ws_frame(0x1, json.dumps({"op": "pong"}).encode("utf-8"))
        except (ConnectionError, OSError):
            pass
        finally:
            try:
                sock.close()
            except OSError:
                pass

    def _recv_exact(self, count: int) -> bytes:
        chunks = []
        remaining = count
        while remaining > 0:
            chunk = self.connection.recv(remaining)
            if not chunk:
                raise ConnectionError("socket closed")
            chunks.append(chunk)
            remaining -= len(chunk)
        return b"".join(chunks)

    def _ws_frame(self, opcode: int, payload: bytes) -> None:
        header = bytes([0x80 | opcode])
        length = len(payload)
        if length < 126:
            header += bytes([length])
        elif length < 65536:
            header += bytes([126]) + struct.pack("!H", length)
        else:
            header += bytes([127]) + struct.pack("!Q", length)
        self.connection.sendall(header + payload)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8765)
    args = parser.parse_args()

    if not os.path.isfile(os.path.join(DATA_DIR, "index.html")):
        print("data/index.html not found next to this script", file=sys.stderr)
        return 1

    server = ThreadingHTTPServer((args.host, args.port), Handler)
    server.daemon_threads = True
    print("Mini-HA preview console: http://%s:%d/  (sign in: admin / admin)" % (args.host, args.port))
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
