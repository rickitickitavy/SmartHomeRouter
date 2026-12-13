"""Development-only HTTP mock for the Mini-HA router console.

Opt-in by design: the server refuses to start unless MOCK_API_ENABLED=true (or
--force-dev). It serves the real `data/` assets, never proxies upstream, and
records every request so missing coverage is visible instead of silently
returning empty objects.

Run through the project command:

    tools/design-harness/dh dev:mock

or directly:

    MOCK_API_ENABLED=true python3 tools/local-preview/serve_mock.py
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import json
import mimetypes
import os
import re
import socket
import struct
import sys
import threading
import time
import traceback
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

from . import contract, panel, scenarios
from .api import Api, ApiError, Response
from .dataset import Dataset, NOW

WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
COOKIE_SESSION = "mock_session"
COOKIE_SCENARIO = "mock_scenario"
COOKIE_SEED = "mock_seed"
COOKIE_USER = "mock_user"
DEFAULT_PASSWORDS = {
    "dmitry": "demo1234",
    "anna": "demo1234",
    "mira": "demo1234",
    "guest": "demo1234",
    "service": "demo1234",
    "archive": "demo1234",
}
MOCK_MARKERS = ("MOCK_API_ENABLED", "mock_session", "__mock", "mock backend")
SAFE_STATIC_EXT = {".html", ".css", ".js", ".png", ".jpg", ".jpeg", ".svg", ".ico", ".woff2", ".map", ".json"}


class MockContext:
    def __init__(self, root, seed=42, scenario="default", data_dir=None):
        self.root = root
        self.data_dir = data_dir or os.path.join(root, "data")
        self.design_dir = os.path.join(root, ".design")
        self.lock = threading.RLock()
        self.seed = seed
        self.scenario = scenarios.resolve(scenario)
        self.sessions = {}
        self.diagnostics = []
        self.unhandled = {}
        self.requested = {}
        self.started_at = time.time()
        self.sockets = {"devices": [], "consoles": [], "interconnect": []}
        self.found_devices = []
        self.discovered_cameras = []
        self.camera_test = None
        self.slave_pause = {"active": False, "remainingSec": 0}
        self.fault_overlay = []
        self.latency_overlay = 0
        self.dataset = None
        self.rebuild()

    # --------------------------------------------------------------- dataset
    def rebuild(self, seed=None, scenario=None):
        with self.lock:
            if seed is not None:
                self.seed = int(seed)
            if scenario is not None:
                self.scenario = scenarios.resolve(scenario)
            self.dataset = Dataset(self.seed, self.scenario.profile)
            scenarios.apply_mutations(self.dataset, self.scenario)
            self.dataset.revision += 1
            self.found_devices = []
            self.discovered_cameras = []
            self.camera_test = None
            self.slave_pause = {"active": False}
            return self.dataset

    def bump(self, reason):
        with self.lock:
            self.dataset.revision += 1
            self.dataset.last_reason = reason

    def activity(self, level, source, message):
        with self.lock:
            seq = len(self.dataset.activity) + 1
            self.dataset.activity.append(
                {
                    "seq": seq,
                    "level": level,
                    "source": source,
                    "message": message,
                    "at": self.dataset.now,
                    "atText": datetime.fromtimestamp(
                        self.dataset.now, timezone.utc
                    ).strftime("%Y-%m-%d %H:%M:%S"),
                }
            )

    def touch(self, reason):
        self.bump(reason)

    # ------------------------------------------------------------- websocket
    def broadcast(self, message, channel="devices"):
        data = json.dumps(message, ensure_ascii=False)
        dead = []
        for conn in list(self.sockets.get(channel, [])):
            try:
                conn.send_text(data)
            except Exception:
                dead.append(conn)
        for conn in dead:
            try:
                self.sockets[channel].remove(conn)
            except ValueError:
                pass

    def broadcast_device(self, device):
        self.broadcast({"op": "upsert", "device": device}, "devices")

    # ----------------------------------------------------------- diagnostics
    def record(self, method, path, status, ms, handled, user=""):
        with self.lock:
            self.requested[method + " " + path] = self.requested.get(method + " " + path, 0) + 1
            if not handled:
                self.unhandled[method + " " + path] = self.unhandled.get(method + " " + path, 0) + 1
            self.diagnostics.append(
                {
                    "method": method,
                    "path": path,
                    "status": status,
                    "ms": round(ms, 1),
                    "handled": handled,
                    "user": user,
                    "at": time.strftime("%H:%M:%S"),
                }
            )
            if len(self.diagnostics) > 500:
                del self.diagnostics[:250]

    def coverage(self):
        with self.lock:
            expected = [("%s %s" % (m, p)) for m, p, _a, _perm, _s, _n in contract.OPS]
            implemented = set("%s %s" % (m, p) for (m, p) in API_SURFACE)
            expected_set = set(expected)
            return {
                "expectedCount": len(expected),
                "implementedCount": len(implemented & expected_set),
                "missing": sorted(expected_set - implemented),
                "extra": sorted(implemented - expected_set),
                "requested": dict(sorted(self.requested.items())),
                "unhandled": dict(sorted(self.unhandled.items())),
                "coveragePercent": round(
                    100.0 * len(implemented & expected_set) / max(1, len(expected_set)), 1
                ),
            }

    # -------------------------------------------------------------- faults
    def active_faults(self):
        return list(self.scenario.faults) + list(self.fault_overlay)

    def latency_ms(self):
        return max(self.scenario.latency_ms, self.latency_overlay)


class Client:
    """A single WebSocket client wrapper used by MockContext.broadcast."""

    def __init__(self, connection):
        self.connection = connection
        self.alive = True

    def send_text(self, text):
        if not self.alive:
            raise OSError("closed")
        payload = text.encode("utf-8")
        header = bytes([0x81])
        length = len(payload)
        if length < 126:
            header += bytes([length])
        elif length < 65536:
            header += bytes([126]) + struct.pack("!H", length)
        else:
            header += bytes([127]) + struct.pack("!Q", length)
        self.connection.sendall(header + payload)


def _session_token():
    return base64.urlsafe_b64encode(os.urandom(18)).decode("ascii").rstrip("=")


def _public_user(user):
    return dict(user)


# Router surface used by coverage. Keep in sync with Api._register + auth + ws.
API_SURFACE = [
    ("POST", "/api/auth/login"), ("POST", "/api/auth/logout"), ("GET", "/api/auth/me"),
    ("POST", "/api/auth/touch"), ("GET", "/api/status"), ("GET", "/api/version"),
    ("GET", "/api/theme"), ("POST", "/api/theme"), ("GET", "/api/device-types"),
    ("GET", "/api/devices"), ("POST", "/api/devices"), ("DELETE", "/api/devices"),
    ("GET", "/api/devices/store"), ("GET", "/api/devices/found"),
    ("POST", "/api/devices/command"), ("GET", "/api/devices/configure"),
    ("POST", "/api/devices/configure"), ("POST", "/api/devices/rebind"),
    ("POST", "/api/devices/search"), ("POST", "/api/devices/search/stop"),
    ("GET", "/api/consoles"), ("GET", "/api/consoles/mine"), ("GET", "/api/consoles/item"),
    ("GET", "/api/consoles/store"), ("POST", "/api/consoles"), ("POST", "/api/consoles/update"),
    ("DELETE", "/api/consoles"), ("POST", "/api/consoles/restore"), ("POST", "/api/consoles/run-action"),
    ("GET", "/api/automations"), ("GET", "/api/automations/item"), ("GET", "/api/automations/active"),
    ("GET", "/api/automations/store"), ("POST", "/api/automations"), ("POST", "/api/automations/update"),
    ("POST", "/api/automations/active"), ("DELETE", "/api/automations"), ("POST", "/api/automations/restore"),
    ("GET", "/api/scenes"), ("GET", "/api/scenes/item"), ("GET", "/api/scenes/view"),
    ("GET", "/api/scenes/store"), ("POST", "/api/scenes"), ("POST", "/api/scenes/update"),
    ("DELETE", "/api/scenes"), ("GET", "/api/scenes/bake"), ("POST", "/api/scenes/restore"),
    ("GET", "/api/cameras"), ("GET", "/api/cameras/item"), ("GET", "/api/cameras/store"),
    ("GET", "/api/cameras/media"), ("POST", "/api/cameras"), ("POST", "/api/cameras/update"),
    ("DELETE", "/api/cameras"), ("POST", "/api/cameras/restore"), ("GET", "/api/cameras/discover"),
    ("POST", "/api/cameras/discover/start"), ("POST", "/api/cameras/discover/stop"),
    ("POST", "/api/cameras/discover/clear"), ("POST", "/api/cameras/test"),
    ("GET", "/api/cameras/test/status"), ("POST", "/api/cameras/test-snapshots"),
    ("GET", "/api/users"), ("POST", "/api/users"), ("POST", "/api/users/update"), ("DELETE", "/api/users"),
    ("GET", "/api/wifi"), ("POST", "/api/wifi"), ("GET", "/api/mqtt"), ("POST", "/api/mqtt"),
    ("GET", "/api/zigbee"), ("POST", "/api/zigbee"), ("GET", "/api/hardware"), ("POST", "/api/hardware"),
    ("GET", "/api/email"), ("POST", "/api/email"), ("GET", "/api/datetime"), ("POST", "/api/datetime"),
    ("GET", "/api/interconnect"), ("POST", "/api/interconnect"), ("GET", "/api/interconnect/export"),
    ("POST", "/api/interconnect/import"), ("GET", "/api/slave-reset-pause"), ("POST", "/api/slave-reset-pause"),
    ("GET", "/api/history"), ("GET", "/api/log"), ("GET", "/api/log/download"),
    ("GET", "/api/settings/export"), ("POST", "/api/settings/restore"),
    ("POST", "/api/full-backup"), ("POST", "/api/full-restore"),
    ("GET", "/api/update/status"), ("POST", "/api/update"), ("POST", "/api/reboot"),
    ("GET", "/ws/devices"), ("GET", "/ws/consoles"), ("GET", "/ws/interconnect"),
]


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "MiniHAMock/1.0"
    ctx = None  # injected by make_server

    # ------------------------------------------------------------- log noise
    def log_message(self, fmt, *args):
        if self.ctx and os.environ.get("MOCK_VERBOSE") == "1":
            sys.stderr.write("[mock] %s %s\n" % (self.address_string(), fmt % args))

    # ---------------------------------------------------------------- helpers
    def _cookies(self):
        raw = self.headers.get("Cookie") or ""
        jar = {}
        for part in raw.split(";"):
            if "=" in part:
                key, value = part.split("=", 1)
                jar[key.strip()] = value.strip()
        return jar

    def _query(self):
        return parse_qs(urlparse(self.path).query)

    def _send(self, response, extra_headers=None, cookies=None):
        if isinstance(response, Response) is False:
            response = Response(response)
        self.send_response(response.status)
        self.send_header("Content-Type", response.content_type)
        self.send_header("Content-Length", str(len(response.body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Mock-Mode", "1")
        for key, value in response.headers.items():
            self.send_header(key, value)
        for key, value in (extra_headers or {}).items():
            self.send_header(key, value)
        for cookie in cookies or []:
            self.send_header("Set-Cookie", cookie)
        self.end_headers()
        if self.command != "HEAD":
            try:
                self.wfile.write(response.body)
            except (BrokenPipeError, ConnectionResetError):
                pass

    def _json_error(self, status, message, hint=""):
        return self._send(Response({"error": message, "hint": hint, "mock": True}, status=status))

    def _user(self):
        token = self._cookies().get(COOKIE_SESSION)
        if not token:
            return None
        name = self.ctx.sessions.get(token)
        if not name:
            return None
        return next((u for u in self.ctx.dataset.users if u["userName"] == name), None)

    def _current_scenario(self):
        jars = self._cookies()
        query = self._query()
        name = (query.get("__scenario") or [None])[0] or jars.get(COOKIE_SCENARIO)
        return scenarios.resolve(name), (query.get("__seed") or [jars.get(COOKIE_SEED)])[0]

    # --------------------------------------------------------------- routing
    def do_GET(self):
        self._dispatch("GET")

    def do_HEAD(self):
        self._dispatch("HEAD")

    def do_POST(self):
        self._dispatch("POST")

    def do_DELETE(self):
        self._dispatch("DELETE")

    def do_PUT(self):
        self._dispatch("PUT")

    def _dispatch(self, method):
        started = time.time()
        parsed = urlparse(self.path)
        path = parsed.path
        query = parse_qs(parsed.query)
        cookies = self._cookies()

        # Scenario switching is allowed on any navigation request.
        if "__scenario" in query:
            name = query["__scenario"][0]
            if scenarios.resolve(name).id != self.ctx.scenario.id:
                with self.ctx.lock:
                    self.ctx.rebuild(scenario=name)
                    self.ctx.sessions.clear()
            cookies[COOKIE_SCENARIO] = name
        if "__seed" in query:
            seed = query["__seed"][0]
            if str(seed) != str(self.ctx.seed):
                with self.ctx.lock:
                    self.ctx.rebuild(seed=seed)
                    self.ctx.sessions.clear()
            cookies[COOKIE_SEED] = str(seed)

        if path in ("/__design/scenarios.html", "/__design/scenarios"):
            return self._send(Response(panel.SCENARIO_PAGE, content_type="text/html; charset=utf-8"))
        if path.startswith("/__mock/"):
            return self._control(method, path, query, cookies)
        if path.startswith("/ws/"):
            return self._websocket(path, cookies)
        if path.startswith("/api/"):
            return self._api(method, path, query, cookies, started)
        return self._static(method, path, query, cookies)

    # ------------------------------------------------------------------- API
    def _api(self, method, path, query, cookies, started):
        if method == "HEAD":
            method = "GET"
        self.ctx.latency_ms()
        delay = 0
        fault = self._match_fault(method, path)
        if fault is not None:
            if fault.close:
                try:
                    self.connection.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                self.ctx.record(method, path, 0, (time.time() - started) * 1000, False, "")
                return
            delay += fault.delay_ms
        delay += self.ctx.latency_ms() if path not in ("/api/auth/me", "/api/auth/touch") else 0
        if delay:
            time.sleep(min(delay, 60) / 1000.0)

        if path == "/api/auth/login":
            return self._login(query, cookies, started, method, path)
        if path == "/api/auth/logout":
            token = cookies.get(COOKIE_SESSION)
            if token:
                self.ctx.sessions.pop(token, None)
            self.ctx.record(method, path, 200, (time.time() - started) * 1000, True, "")
            return self._send(Response("ok", content_type="text/plain"),
                              cookies=["%s=; Path=/; Max-Age=0" % COOKIE_SESSION])

        user = self._user()
        if fault is not None and fault.status:
            self.ctx.record(method, path, fault.status, (time.time() - started) * 1000, True, user["userName"] if user else "")
            return self._send(
                Response(
                    {"error": fault.body or "Injected failure", "status": fault.status, "mock": True},
                    status=fault.status,
                )
            )

        if path in ("/api/auth/me", "/api/status", "/api/version", "/api/devices", "/api/theme",
                    "/api/consoles/mine", "/api/consoles/item", "/api/automations", "/api/scenes",
                    "/api/cameras", "/api/history", "/api/log", "/api/devices/found",
                    "/api/device-types", "/api/users", "/api/datetime", "/api/settings/export"):
            if user is None:
                self.ctx.record(method, path, 401, (time.time() - started) * 1000, True, "")
                return self._json_error(401, "sign in required", "The mock session is missing or expired.")

        body = b""
        length = int(self.headers.get("Content-Length") or 0)
        if length:
            body = self.rfile.read(length)

        api = Api(self.ctx)
        try:
            response = api.dispatch(method, path, query, body, user)
        except ApiError as exc:
            self.ctx.record(method, path, exc.status, (time.time() - started) * 1000, True,
                            user["userName"] if user else "")
            return self._send(Response({"error": exc.message, "mock": True}, status=exc.status))
        except Exception:
            traceback.print_exc()
            self.ctx.record(method, path, 500, (time.time() - started) * 1000, False,
                            user["userName"] if user else "")
            return self._send(Response({"error": "mock handler crashed", "mock": True}, status=500))

        if response is None:
            self.ctx.record(method, path, 501, (time.time() - started) * 1000, False,
                            user["userName"] if user else "")
            return self._send(
                Response(
                    {
                        "error": "Unhandled mock operation",
                        "method": method,
                        "path": path,
                        "mock": "unhandled",
                        "hint": "Add a handler in tools/local-preview/mock/api.py; see /__mock/coverage.",
                    },
                    status=501,
                )
            )
        self.ctx.record(method, path, response.status, (time.time() - started) * 1000, True,
                        user["userName"] if user else "")
        return self._send(response)

    def _match_fault(self, method, path):
        for fault in self.ctx.active_faults():
            if not path.startswith(fault.path):
                continue
            if fault.method not in ("*", method):
                continue
            return fault
        return None

    def _login(self, query, cookies, started, method, path):
        length = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(length) if length else b""
        try:
            body = json.loads(raw.decode("utf-8")) if raw else {}
        except Exception:
            body = {}
        name = str(body.get("userName") or "").strip()
        password = str(body.get("password") or "")
        user = next((u for u in self.ctx.dataset.users if u["userName"] == name), None)
        if user is None or password != DEFAULT_PASSWORDS.get(name, "demo1234"):
            self.ctx.record(method, path, 401, (time.time() - started) * 1000, True, name)
            return self._send(Response("Invalid user name or password", status=401,
                                       content_type="text/plain; charset=utf-8"))
        if user.get("isBlocked"):
            self.ctx.record(method, path, 403, (time.time() - started) * 1000, True, name)
            return self._send(Response("Account is blocked", status=403,
                                       content_type="text/plain; charset=utf-8"))
        token = _session_token()
        self.ctx.sessions[token] = name
        self.ctx.record(method, path, 200, (time.time() - started) * 1000, True, name)
        remember = bool(body.get("rememberMe"))
        max_age = "; Max-Age=2592000" if remember else ""
        return self._send(
            Response({"ok": True, "userName": name}),
            cookies=["%s=%s; Path=/; HttpOnly; SameSite=Lax%s" % (COOKIE_SESSION, token, max_age)],
        )

    # --------------------------------------------------------------- control
    def _control(self, method, path, query, cookies):
        if path == "/__mock/panel.js":
            return self._send(Response(panel.PANEL_JS, content_type="application/javascript; charset=utf-8"))
        if path == "/__mock/health":
            return self._send({"ok": True, "mock": True, "seed": self.ctx.seed,
                               "scenario": self.ctx.scenario.id, "now": NOW})
        if path in ("/__mock/scenarios", "/__mock/state", "/__mock/coverage",
                    "/__mock/diagnostics", "/__mock/routes", "/__mock/credentials"):
            if path == "/__mock/scenarios":
                payload = {"categories": scenarios.CATEGORIES, "scenarios": scenarios.catalogue()}
            elif path == "/__mock/state":
                user = self._user()
                payload = {
                    "scenario": self.ctx.scenario.id,
                    "title": self.ctx.scenario.title,
                    "seed": self.ctx.seed,
                    "user": (user or {}).get("userName"),
                    "profile": self.ctx.dataset.profile,
                    "revision": self.ctx.dataset.revision,
                    "counts": self.ctx.dataset.snapshot(),
                    "permitJoin": self.ctx.dataset.settings["zigbee"].get("permitJoin", False),
                    "latencyMs": self.ctx.latency_ms(),
                    "faults": len(self.ctx.active_faults()),
                    "uptimeSec": int(time.time() - self.ctx.started_at),
                }
            elif path == "/__mock/coverage":
                payload = self.ctx.coverage()
            elif path == "/__mock/diagnostics":
                payload = {"recent": self.ctx.diagnostics[-120:], "unhandled": self.ctx.unhandled}
            elif path == "/__mock/routes":
                payload = route_inventory(self.ctx)
            else:
                payload = {
                    "users": [
                        {"userName": u["userName"], "password": DEFAULT_PASSWORDS.get(u["userName"], "demo1234"),
                         "isAdmin": u["isAdmin"], "isBlocked": u["isBlocked"]}
                        for u in self.ctx.dataset.users
                    ],
                    "note": "Development-only synthetic accounts.",
                }
            return self._send(payload)

        if method == "POST":
            length = int(self.headers.get("Content-Length") or 0)
            raw = self.rfile.read(length) if length else b""
            try:
                body = json.loads(raw.decode("utf-8")) if raw else {}
            except Exception:
                body = {}
            if path == "/__mock/scenario":
                name = str(body.get("scenario") or "default")
                scenario = scenarios.resolve(name)
                with self.ctx.lock:
                    self.ctx.sessions.clear()
                    self.ctx.rebuild(seed=body.get("seed", self.ctx.seed), scenario=name)
                user_name = str(body.get("user") or scenario.user)
                user = next((u for u in self.ctx.dataset.users if u["userName"] == user_name), None)
                cookies_out = [
                    "%s=%s; Path=/; SameSite=Lax" % (COOKIE_SCENARIO, scenario.id),
                    "%s=%s; Path=/; SameSite=Lax" % (COOKIE_SEED, self.ctx.seed),
                ]
                if user is not None and scenario.auto_login:
                    token = _session_token()
                    self.ctx.sessions[token] = user["userName"]
                    cookies_out.append("%s=%s; Path=/; HttpOnly; SameSite=Lax" % (COOKIE_SESSION, token))
                elif not scenario.auto_login:
                    cookies_out.append("%s=; Path=/; Max-Age=0" % COOKIE_SESSION)
                return self._send({"ok": True, "scenario": scenario.id, "seed": self.ctx.seed},
                                  cookies=cookies_out)
            if path == "/__mock/reset":
                self.ctx.rebuild(seed=body.get("seed", self.ctx.seed), scenario=self.ctx.scenario.id)
                return self._send({"ok": True, "revision": self.ctx.dataset.revision})
            if path == "/__mock/faults":
                self.ctx.latency_overlay = int(body.get("latencyMs") or 0)
                self.ctx.fault_overlay = []
                for row in body.get("faults") or []:
                    self.ctx.fault_overlay.append(
                        scenarios.Fault(
                            path=str(row.get("path") or "/api/"),
                            method=str(row.get("method") or "*"),
                            status=int(row.get("status") or 0),
                            delay_ms=int(row.get("delayMs") or 0),
                            close=bool(row.get("close")),
                            body=str(row.get("body") or ""),
                        )
                    )
                return self._send({"ok": True, "latencyMs": self.ctx.latency_overlay,
                                   "faults": len(self.ctx.fault_overlay)})
            if path == "/__mock/diagnostics/clear":
                self.ctx.diagnostics = []
                self.ctx.unhandled = {}
                return self._send({"ok": True})
            return self._json_error(404, "unknown control operation")
        return self._json_error(405, "method not allowed")

    # ---------------------------------------------------------------- static
    def _static(self, method, path, query, cookies):
        if method not in ("GET", "HEAD"):
            return self._json_error(405, "method not allowed")
        if path in ("/", "/index.html"):
            target = os.path.join(self.ctx.data_dir, "index.html")
        elif path in ("/user", "/user.html"):
            target = os.path.join(self.ctx.data_dir, "user.html")
        elif path.startswith("/__proto/"):
            rel = os.path.normpath(path[len("/__proto/"):])
            base = os.path.join(self.ctx.design_dir, "prototypes")
            target = os.path.join(base, rel)
            if not os.path.abspath(target).startswith(os.path.abspath(base)):
                return self._json_error(403, "path outside prototypes")
        elif path.startswith("/__design/"):
            rel = os.path.normpath(path[len("/__design/"):])
            base = self.ctx.design_dir
            target = os.path.join(base, rel)
            if not os.path.abspath(target).startswith(os.path.abspath(base)):
                return self._json_error(403, "path outside design")
        else:
            rel = os.path.normpath(path.lstrip("/"))
            target = os.path.join(self.ctx.data_dir, rel)
            if not os.path.abspath(target).startswith(os.path.abspath(self.ctx.data_dir)):
                return self._json_error(403, "path outside data")
        if os.path.isdir(target):
            target = os.path.join(target, "index.html")
        if not os.path.isfile(target):
            return self._send(Response("Not found", status=404, content_type="text/plain; charset=utf-8"))
        ext = os.path.splitext(target)[1].lower()
        if ext not in SAFE_STATIC_EXT:
            return self._json_error(403, "unsupported static type")
        with open(target, "rb") as handle:
            body = handle.read()
        content_type = mimetypes.guess_type(target)[0] or "application/octet-stream"
        if ext == ".html":
            content_type = "text/html; charset=utf-8"
            body = self._inject(body, query, cookies)
        elif ext in (".css", ".js"):
            content_type += "; charset=utf-8"

        extra = []
        scenario, seed = self._current_scenario()
        if "__scenario" in query and cookies.get(COOKIE_SCENARIO) != scenario.id:
            extra.append("%s=%s; Path=/; SameSite=Lax" % (COOKIE_SCENARIO, scenario.id))
        if seed and cookies.get(COOKIE_SEED) != str(seed):
            extra.append("%s=%s; Path=/; SameSite=Lax" % (COOKIE_SEED, str(seed)))
        if ext == ".html" and not scenario.auto_login and cookies.get(COOKIE_SESSION):
            extra.append("%s=; Path=/; Max-Age=0" % COOKIE_SESSION)
        # Auto-session makes screenshots and route exploration deterministic.
        if ext == ".html" and self._user() is None and scenario.auto_login and query.get("__auto", ["1"])[0] != "0":
            user = next((u for u in self.ctx.dataset.users if u["userName"] == scenario.user), None)
            if user is not None:
                token = _session_token()
                self.ctx.sessions[token] = user["userName"]
                extra.append("%s=%s; Path=/; HttpOnly; SameSite=Lax" % (COOKIE_SESSION, token))
        self._send(Response(body, content_type=content_type), cookies=extra)

    def _inject(self, body, query, cookies):
        panel = query.get("__panel", ["0"])[0] != "0"
        marker = b"</body>"
        script = b'<script>window.__MOCK__=true;window.__MOCK_SCENARIO__=' + json.dumps(
            self.ctx.scenario.id
        ).encode() + b';</script>'
        if panel:
            script += b'<script src="/__mock/panel.js" defer></script>'
        else:
            script += b'<script src="/__mock/panel.js" defer data-hidden="1"></script>'
        if marker in body:
            body = body.replace(marker, script + marker, 1)
        else:
            body += script
        return body

    # ------------------------------------------------------------- websocket
    def _websocket(self, path, cookies):
        channel = path.rsplit("/", 1)[-1]
        if channel not in ("devices", "consoles", "interconnect"):
            return self._json_error(404, "unknown socket")
        key = self.headers.get("Sec-WebSocket-Key")
        if not key:
            return self._json_error(400, "websocket upgrade required")
        accept = base64.b64encode(hashlib.sha1((key + WS_GUID).encode()).digest()).decode()
        self.send_response(101, "Switching Protocols")
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        self.send_header("Sec-WebSocket-Accept", accept)
        self.end_headers()
        client = Client(self.connection)
        self.ctx.sockets[channel].append(client)
        sock = self.connection
        try:
            while True:
                header = sock.recv(2)
                if len(header) < 2:
                    break
                opcode = header[0] & 0x0F
                masked = bool(header[1] & 0x80)
                length = header[1] & 0x7F
                if length == 126:
                    length = struct.unpack("!H", self._recv_exact(sock, 2))[0]
                elif length == 127:
                    length = struct.unpack("!Q", self._recv_exact(sock, 8))[0]
                mask = self._recv_exact(sock, 4) if masked else b""
                payload = self._recv_exact(sock, length) if length else b""
                if masked:
                    payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
                if opcode == 0x8:
                    break
                if opcode == 0x9:
                    self._ws_control(sock, 0xA, payload)
                    continue
                if opcode == 0x1:
                    try:
                        message = json.loads(payload.decode("utf-8"))
                    except Exception:
                        continue
                    if isinstance(message, dict) and message.get("op") == "ping":
                        client.send_text(json.dumps({"op": "pong"}))
        except (ConnectionError, OSError):
            pass
        finally:
            client.alive = False
            try:
                self.ctx.sockets[channel].remove(client)
            except ValueError:
                pass
            try:
                sock.close()
            except OSError:
                pass

    def _recv_exact(self, sock, count):
        chunks = []
        remaining = count
        while remaining > 0:
            chunk = sock.recv(remaining)
            if not chunk:
                raise ConnectionError("socket closed")
            chunks.append(chunk)
            remaining -= len(chunk)
        return b"".join(chunks)

    def _ws_control(self, sock, opcode, payload):
        sock.sendall(bytes([0x80 | opcode, len(payload)]) + payload)


def route_inventory(ctx):
    index = os.path.join(ctx.data_dir, "index.html")
    user_page = os.path.join(ctx.data_dir, "user.html")
    sections, dialogs = [], []
    if os.path.isfile(index):
        text = open(index, encoding="utf-8", errors="replace").read()
        sections = re.findall(r'<section[^>]*id="section-([^"]+)"', text)
        dialogs = re.findall(r'id="([A-Za-z0-9_-]*(?:Dialog|Overlay))"', text)
    return {
        "pages": ["/", "/user"],
        "sections": sections,
        "dialogs": sorted(set(dialogs)),
        "prototypes": sorted(
            name for name in os.listdir(os.path.join(ctx.design_dir, "prototypes"))
            if os.path.isdir(os.path.join(ctx.design_dir, "prototypes", name))
        ) if os.path.isdir(os.path.join(ctx.design_dir, "prototypes")) else [],
    }


def make_server(host, port, root, seed, scenario, data_dir=None):
    ctx = MockContext(root, seed=seed, scenario=scenario, data_dir=data_dir)
    handler = type("BoundHandler", (Handler,), {"ctx": ctx})
    server = ThreadingHTTPServer((host, port), handler)
    server.daemon_threads = True
    return server, ctx


def production_guard(force=False):
    """Refuse to run in a production-looking environment."""
    if force:
        return
    if os.environ.get("MOCK_API_ENABLED", "").lower() not in ("1", "true", "yes"):
        raise SystemExit(
            "Refusing to start: mock mode is development-only.\n"
            "Set MOCK_API_ENABLED=true (or pass --force-dev) to opt in explicitly."
        )
    for marker in ("NODE_ENV", "ENVIRONMENT", "APP_ENV"):
        if os.environ.get(marker, "").lower() == "production":
            raise SystemExit("Refusing to start: %s=production" % marker)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8787)
    parser.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))))
    parser.add_argument("--data-dir", default=None)
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--scenario", default="default")
    parser.add_argument("--force-dev", action="store_true")
    args = parser.parse_args(argv)

    production_guard(args.force_dev)
    server, ctx = make_server(args.host, args.port, args.root, args.seed, args.scenario, args.data_dir)
    url = "http://%s:%d/" % (args.host, args.port)
    print("Mini-HA router mock environment")
    print("  console     %s" % url)
    print("  simple user %suser" % url)
    print("  scenarios   %s__design/scenarios.html" % url)
    print("  panel       Ctrl+Shift+M or %s?__panel=1" % url)
    print("  scenario    %s (seed %d, user %s)" % (ctx.scenario.id, ctx.seed, ctx.scenario.user))
    print("  accounts    dmitry / demo1234 (admin), anna / demo1234, mira / demo1234, guest / demo1234")
    print("  stop        Ctrl+C")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
