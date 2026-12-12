"""API contract inventory for the Mini-HA router console.

Derived from `src/WebConsole.cpp` handler registration + `data/index.html`
fetch sites. This is mock-side documentation, not a replacement contract: the
firmware remains authoritative. `covered` marks operations the mock answers.
"""

from __future__ import annotations

# method, path, access, permission, screens, notes
OPS = [
    ("GET",    "/api/auth/me",             "user",   "",             "shell",     "session bootstrap"),
    ("POST",   "/api/auth/login",          "none",   "",             "login",     "username+password"),
    ("POST",   "/api/auth/logout",         "user",   "",             "shell",     ""),
    ("POST",   "/api/auth/touch",          "user",   "",             "shell",     "activity keepalive"),

    ("GET",    "/api/status",              "user",   "",             "status",    "live summary"),
    ("GET",    "/api/version",             "user",   "",             "status",    "host/slave versions"),
    ("GET",    "/api/theme",               "user",   "",             "shell",     "per-user theme"),
    ("POST",   "/api/theme",               "user",   "",             "shell",     "persist theme"),

    ("GET",    "/api/devices",             "user",   "",             "devices/place", "registry + state"),
    ("POST",   "/api/devices",             "user",   "addDevices",   "devices",   "manual add"),
    ("DELETE", "/api/devices",             "user",   "removeDevices", "devices",  "remove device"),
    ("GET",    "/api/devices/store",       "admin",  "",             "maintenance", "device export"),
    ("GET",    "/api/devices/found",       "user",   "",             "devices",   "pairing discoveries"),
    ("POST",   "/api/devices/command",     "user",   "controlDevices", "consoles/place", "send command"),
    ("GET",    "/api/devices/configure",   "user",   "editDevices",  "devices",   "attribute editor"),
    ("POST",   "/api/devices/configure",   "user",   "editDevices",  "devices",   "write attribute"),
    ("POST",   "/api/devices/rebind",      "user",   "editDevices",  "devices",   "rebind"),
    ("POST",   "/api/devices/search",      "user",   "addDevices",   "devices",   "permit join"),
    ("POST",   "/api/devices/search/stop", "user",   "addDevices",   "devices",   "close join"),
    ("GET",    "/api/device-types",        "user",   "",             "devices",   "type catalog"),

    ("GET",    "/api/consoles",            "user",   "editConsoles", "consoles",  "all consoles"),
    ("GET",    "/api/consoles/mine",       "user",   "",             "user page", "assigned consoles"),
    ("GET",    "/api/consoles/item",       "user",   "",             "consoles/place", "one console"),
    ("GET",    "/api/consoles/store",      "user",   "editConsoles", "maintenance", "console export"),
    ("POST",   "/api/consoles",            "user",   "editConsoles", "consoles",  "create"),
    ("POST",   "/api/consoles/update",     "user",   "editConsoles", "consoles",  "update"),
    ("DELETE", "/api/consoles",            "user",   "editConsoles", "consoles",  "delete"),
    ("POST",   "/api/consoles/restore",    "user",   "editConsoles", "maintenance", "restore"),
    ("POST",   "/api/consoles/run-action", "user",   "controlDevices", "consoles", "widget click"),

    ("GET",    "/api/automations",         "user",   "",             "automation", "list"),
    ("GET",    "/api/automations/item",    "admin",  "",             "automation", "one rule"),
    ("GET",    "/api/automations/active",  "user",   "",             "consoles/place", "active rules"),
    ("GET",    "/api/automations/store",   "admin",  "",             "maintenance", "export"),
    ("POST",   "/api/automations",         "admin",  "",             "automation", "create"),
    ("POST",   "/api/automations/update",  "admin",  "",             "automation", "update"),
    ("POST",   "/api/automations/active",  "admin",  "",             "automation", "enable/disable"),
    ("DELETE", "/api/automations",         "admin",  "",             "automation", "delete"),
    ("POST",   "/api/automations/restore", "admin",  "",             "maintenance", "restore"),

    ("GET",    "/api/scenes",              "user",   "",             "scenes/place", "list"),
    ("GET",    "/api/scenes/item",         "user",   "",             "scenes",    "one scene"),
    ("GET",    "/api/scenes/view",         "user",   "",             "scenes",    "render payload"),
    ("GET",    "/api/scenes/store",        "user",   "editScenes",   "maintenance", "export"),
    ("POST",   "/api/scenes",              "user",   "editScenes",   "scenes",    "create"),
    ("POST",   "/api/scenes/update",       "user",   "editScenes",   "scenes",    "update"),
    ("DELETE", "/api/scenes",              "user",   "editScenes",   "scenes",    "delete"),
    ("GET",    "/api/scenes/bake",         "user",   "",             "scenes",    "bake status"),
    ("POST",   "/api/scenes/restore",      "user",   "editScenes",   "maintenance", "restore"),

    ("GET",    "/api/cameras",             "user",   "",             "cameras",   "list"),
    ("GET",    "/api/cameras/item",        "user",   "",             "cameras",   "one camera"),
    ("GET",    "/api/cameras/store",       "admin",  "",             "maintenance", "export"),
    ("GET",    "/api/cameras/media",       "user",   "",             "cameras",   "snapshot"),
    ("POST",   "/api/cameras",             "admin",  "",             "cameras",   "create"),
    ("POST",   "/api/cameras/update",      "admin",  "",             "cameras",   "update"),
    ("DELETE", "/api/cameras",             "admin",  "",             "cameras",   "delete"),
    ("POST",   "/api/cameras/restore",     "admin",  "",             "maintenance", "restore"),
    ("GET",    "/api/cameras/discover",    "admin",  "",             "cameras",   "ONVIF results"),
    ("POST",   "/api/cameras/discover/start", "admin", "",           "cameras",   "start scan"),
    ("POST",   "/api/cameras/discover/stop",  "admin", "",           "cameras",   "stop scan"),
    ("POST",   "/api/cameras/discover/clear", "admin", "",           "cameras",   "clear results"),
    ("POST",   "/api/cameras/test",        "admin",  "",             "cameras",   "connection test"),
    ("GET",    "/api/cameras/test/status", "admin",  "",             "cameras",   "test progress"),
    ("POST",   "/api/cameras/test-snapshots", "admin", "",           "cameras",   "batch test"),

    ("GET",    "/api/users",               "user",   "editUsers",    "security",  "list"),
    ("POST",   "/api/users",               "user",   "editUsers",    "security",  "create"),
    ("POST",   "/api/users/update",        "user",   "editUsers",    "security",  "update"),
    ("DELETE", "/api/users",               "user",   "editUsers",    "security",  "delete"),

    ("GET",    "/api/wifi",                "admin",  "",             "network",   "settings"),
    ("POST",   "/api/wifi",                "admin",  "",             "network",   "save"),
    ("GET",    "/api/mqtt",                "admin",  "",             "network",   "settings"),
    ("POST",   "/api/mqtt",                "admin",  "",             "network",   "save"),
    ("GET",    "/api/zigbee",              "admin",  "",             "network",   "settings"),
    ("POST",   "/api/zigbee",              "admin",  "",             "network",   "save"),
    ("GET",    "/api/hardware",            "admin",  "",             "system",    "settings"),
    ("POST",   "/api/hardware",            "admin",  "",             "system",    "save"),
    ("GET",    "/api/datetime",            "user",   "",             "system",    "time"),
    ("POST",   "/api/datetime",            "admin",  "",             "system",    "set time"),
    ("GET",    "/api/email",               "admin",  "",             "network",   "smtp"),
    ("POST",   "/api/email",               "admin",  "",             "network",   "save"),
    ("GET",    "/api/interconnect",        "admin",  "",             "interconnect", "role/peers"),
    ("POST",   "/api/interconnect",        "admin",  "",             "interconnect", "configure"),
    ("GET",    "/api/interconnect/export", "admin",  "",             "interconnect", "export"),
    ("POST",   "/api/interconnect/import", "admin",  "",             "interconnect", "import"),
    ("GET",    "/api/slave-reset-pause",   "admin",  "",             "maintenance", "pause state"),
    ("POST",   "/api/slave-reset-pause",   "admin",  "",             "maintenance", "toggle"),
    ("GET",    "/api/history",             "user",   "",             "charts",    "series"),
    ("GET",    "/api/log",                 "user",   "",             "system",    "ring log"),
    ("GET",    "/api/log/download",        "user",   "",             "system",    "full log"),
    ("GET",    "/api/settings/export",     "admin",  "",             "maintenance", "global export"),
    ("POST",   "/api/settings/restore",    "admin",  "",             "maintenance", "global restore"),
    ("POST",   "/api/full-backup",         "admin",  "",             "maintenance", "backup archive"),
    ("POST",   "/api/full-restore",        "admin",  "",             "maintenance", "restore archive"),
    ("GET",    "/api/update/status",       "admin",  "",             "system",    "OTA progress"),
    ("POST",   "/api/update",              "admin",  "",             "system",    "firmware upload"),
    ("POST",   "/api/reboot",              "admin",  "",             "maintenance", "reboot"),
    ("GET",    "/ws/devices",              "user",   "",             "shell",     "live device events"),
    ("GET",    "/ws/consoles",             "user",   "",             "consoles",  "console reload events"),
    ("GET",    "/ws/interconnect",         "admin",  "",             "interconnect", "peer events"),
]


def rows():
    return [
        {"method": m, "path": p, "access": a, "permission": perm, "screens": s, "notes": n}
        for m, p, a, perm, s, n in OPS
    ]
