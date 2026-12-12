"""Scenario registry for the Mini-HA router mock environment.

A scenario is the full reproducible viewing condition: dataset profile, acting
user, injected latency/faults, and optional live-series behaviour. Screens and
screenshots are always addressed by scenario id so comparisons stay honest.

Scenarios are chosen with ``?__scenario=<id>`` (sets a cookie, survives
navigation) or the dev panel. No scenario can change production behaviour: this
module lives under tools/local-preview and is never embedded in firmware.
"""

from __future__ import annotations

from dataclasses import dataclass, field


@dataclass(frozen=True)
class Fault:
    path: str
    method: str = "*"
    status: int = 0          # 0 = no HTTP error
    delay_ms: int = 0
    close: bool = False      # drop the connection instead of responding
    body: str = ""
    only_after_login: bool = True


@dataclass(frozen=True)
class Scenario:
    id: str
    title: str
    category: str
    description: str
    profile: str = "default"
    user: str = "dmitry"
    auto_login: bool = True
    permit_join: bool = False
    latency_ms: int = 0
    faults: tuple = field(default_factory=tuple)
    tags: tuple = field(default_factory=tuple)


def _f(path, status=0, delay_ms=0, close=False, method="*", body=""):
    return Fault(path=path, status=status, delay_ms=delay_ms, close=close, method=method, body=body)


# The categories mirror .design/mock/scenario-matrix.md. Ids are stable API.
SCENARIOS = [
    Scenario(
        "default", "Populated household", "default",
        "The full synthetic townhouse: 32 devices, 4 consoles, 12 automations, 3 floor plans, 4 cameras.",
        tags=("smoke", "screenshot"),
    ),
    Scenario(
        "empty", "Nothing registered", "empty",
        "A working gateway with no devices, consoles, automations, scenes or cameras.",
        profile="empty", tags=("smoke", "screenshot"),
    ),
    Scenario(
        "first-run", "First run", "empty",
        "No content and only the owner account: the first-run path after flashing.",
        profile="first-run", tags=("smoke",),
    ),
    Scenario(
        "sparse", "One room", "sparse",
        "Three devices, one console, one automation: a small flat.",
        profile="sparse", tags=("smoke", "screenshot"),
    ),
    Scenario(
        "dense", "Large install", "dense",
        "96 devices, a 40-cell console, doubled automations and a full activity journal.",
        profile="dense", tags=("screenshot",),
    ),
    Scenario(
        "content-stress", "Content stress", "content",
        "Long names, Cyrillic, emoji, missing optional fields, huge numbers and a 0% battery.",
        profile="content-stress", tags=("screenshot",),
    ),
    Scenario(
        "loading", "Slow gateway", "loading",
        "Every API call is delayed by 2.5 s so skeletons and pending states are visible.",
        latency_ms=2500, tags=("screenshot",),
    ),
    Scenario(
        "loading-devices", "Devices still loading", "loading",
        "Only the device list is slow; the shell and settings are already usable.",
        faults=(_f("/api/devices", delay_ms=9000),), tags=("screenshot",),
    ),
    Scenario(
        "error-server", "Server error", "errors",
        "Every data API returns 500; the shell must explain the failure, not hide it.",
        faults=(_f("/api/", status=500, body="Internal error: history slab unavailable"),),
    ),
    Scenario(
        "error-partial", "Partial failure", "errors",
        "Device list fails while everything else loads: partial data must be visible.",
        faults=(_f("/api/devices", status=500, body="Device map busy"),),
    ),
    Scenario(
        "error-unauthorized", "Session expired", "errors",
        "Data APIs return 401: the console must return to sign-in.",
        faults=(_f("/api/status", status=401), _f("/api/devices", status=401)),
    ),
    Scenario(
        "error-forbidden", "Forbidden action", "errors",
        "Reads succeed; a device command returns 403.",
        faults=(_f("/api/devices/command", status=403, body="Not allowed for this user", method="POST"),),
    ),
    Scenario(
        "error-not-found", "Missing entity", "errors",
        "A console detail request returns 404: stale lists must recover.",
        faults=(_f("/api/consoles/item", status=404, body="No such console"),),
    ),
    Scenario(
        "error-rate-limit", "Rate limited", "errors",
        "Command path returns 429 with a human retry hint.",
        faults=(_f("/api/devices/command", status=429, body="Slow down: 12 commands per minute"),),
    ),
    Scenario(
        "error-network", "Connection dropped", "errors",
        "One API call is dropped at the socket level.",
        faults=(_f("/api/log", close=True),),
    ),
    Scenario(
        "error-timeout", "Request timeout", "errors",
        "Status never answers; existing polling must not spin.",
        faults=(_f("/api/status", delay_ms=45000),),
    ),
    Scenario(
        "role-owner", "Owner (admin)", "permissions",
        "dmitry: every permission, dark theme, all consoles.",
        user="dmitry", tags=("screenshot",),
    ),
    Scenario(
        "role-manager", "Household manager", "permissions",
        "anna: controls devices, edits consoles/scenes, cannot manage devices or users.",
        user="anna", tags=("screenshot",),
    ),
    Scenario(
        "role-member", "Family member", "permissions",
        "mira: monitor and control only; one console.",
        user="mira", tags=("screenshot",),
    ),
    Scenario(
        "role-viewer", "Read-only guest", "permissions",
        "guest: monitor only, no controls, one console.",
        user="guest", tags=("screenshot",),
    ),
    Scenario(
        "role-simple", "Simple-user console", "permissions",
        "elena: controls devices but has no operator flags; uses the assigned Home console on /user.",
        user="elena", tags=("screenshot",),
    ),
    Scenario(
        "role-technician", "Service technician", "permissions",
        "service: device management, no users or consoles.",
        user="service",
    ),
    Scenario(
        "role-blocked", "Blocked account", "permissions",
        "archive: a blocked account must be refused at sign-in.",
        user="archive", auto_login=False,
    ),
    Scenario(
        "login", "Sign-in screen", "permissions",
        "No session: the sign-in screen with its own error state.",
        auto_login=False,
    ),
    Scenario(
        "domain-offline", "Devices offline", "domain",
        "Several devices unreachable: stale values and error affordances.",
        profile="default",
    ),
    Scenario(
        "domain-low-battery", "Low batteries", "domain",
        "Several battery devices below 20%.",
        profile="default",
    ),
    Scenario(
        "domain-pairing", "Pairing open", "domain",
        "Permit-join is open and two devices were just discovered.",
        permit_join=True,
    ),
    Scenario(
        "domain-updating", "Firmware update", "domain",
        "Joined update halfway through: host applied, slave applying.",
        profile="default",
    ),
    Scenario(
        "domain-cover-mid", "Partially open covers", "domain",
        "Covers are visible at intermediate 43% and 67% positions, not only open/closed.",
        profile="cover-mid", tags=("screenshot",),
    ),
    Scenario(
        "domain-command-pending", "Slow device command", "domain",
        "Commands take 1.5 s so the pending state and recovery path are visible.",
        faults=(_f("/api/devices/command", delay_ms=1500, method="POST"),), tags=("screenshot",),
    ),
    Scenario(
        "domain-command-failed", "Device command failed", "domain",
        "A device command returns 503: the interface must not claim success.",
        faults=(_f("/api/devices/command", status=503, method="POST", body="Device did not acknowledge"),), tags=("screenshot",),
    ),
    Scenario(
        "domain-no-consoles", "No consoles assigned", "domain",
        "Devices exist but the signed-in member has no consoles.",
        user="service",
    ),
    Scenario(
        "message-error", "Sign-in failure", "interaction",
        "Wrong credentials: inline form error, no navigation.",
        auto_login=False,
    ),
]

SCENARIO_MAP = {s.id: s for s in SCENARIOS}
CATEGORIES = ["default", "empty", "sparse", "dense", "content", "loading", "errors", "permissions", "domain", "interaction"]


def resolve(name):
    return SCENARIO_MAP.get(name or "default") or SCENARIO_MAP["default"]


def catalogue() -> list:
    return [
        {
            "id": s.id,
            "title": s.title,
            "category": s.category,
            "description": s.description,
            "profile": s.profile,
            "user": s.user,
            "tags": list(s.tags),
            "faults": [f.__dict__ for f in s.faults],
        }
        for s in SCENARIOS
    ]


def apply_mutations(ds, scenario: Scenario) -> None:
    """Scenario-only data adjustments on top of the dataset profile."""
    if scenario.id == "domain-offline":
        for dev in ds.devices[3:11]:
            dev["online"] = False
            dev["lastSeen"] = ds.now - 5 * 3600
            dev["lastSeenText"] = "2026-12-12 14:42"
        ds.revision += 1
    if scenario.id == "domain-low-battery":
        for dev in ds.devices[:6]:
            if dev.get("battery") is not None:
                dev["battery"] = [7, 12, 16, 19, 4, 9][ds.devices.index(dev) % 6]
        ds.revision += 1
    if scenario.id == "domain-updating":
        ds.update.update(
            {
                "phase": "slave-applying",
                "needsReboot": True,
                "hostPercent": 100,
                "slavePercent": 64,
                "message": "Slave image written 64% — do not power off",
            }
        )
    if scenario.id == "domain-no-consoles":
        for user in ds.users:
            user["consoles"] = []
        ds.consoles = []
        ds.revision += 1
    if scenario.permit_join:
        ds.settings["zigbee"]["permitJoin"] = True
