# Contract assumptions

The firmware is authoritative. The mock implements the operations the console
calls and reproduces the response fields those call sites read. This file records
what is verified, what is inferred, and what the mock deliberately approximates.

## Verified from source or client call sites

| Area | Source of truth | Notes |
|---|---|---|
| Auth endpoints and session requirement | `WebConsole.cpp` handlers 1521–1588 | `me`, `login`, `logout`, `touch` |
| Permission gates per handler | `requireUser` / `requireAdmin` / `requireEdit*` | mirrored in `contract.py` |
| User public JSON fields | `UserStore::appendUserPublicJson`, client reads | flags + console ids |
| Device list fields | client reads (`ieee`, `type`, `name`, `reportableData`, `channels`, `topics`, `battery`, `rssi`, `online`) | mock adds `reportableValues` because the Place screen reads it |
| History payload | `drawHistoryChart` (`points[{t,v}]`, `valueType`) | |
| Console binding fields | console renderer + editor | `ieee`, `param`, `viewStyle`, `gauge`, `icon`, titles |
| Scene pin/zone fields | scene renderer | `pins`, `zones`, `floors`, `sceneModel` |
| Theme values | `light` / `dark` | per user |
| Global export exclusion | ADR 0006 | Wi-Fi is never exported |
| Last-admin protection | `UserStore` | mock enforces it |

## Inferred (minimum behaviour needed by the client)

| Area | Assumption | Risk |
|---|---|---|
| `/api/status` | Field set taken from the client's reads and the preview server. Some counters use plausible synthetic values. | Low: layout does not depend on exact numbers. |
| `/api/devices/configure` | `{attrs:[{ep,cluster,attribute,value,type,label}]}` | Medium: real attrs may include range/enum metadata. |
| `/api/cameras` | Camera object with `id`, `name`, `host`, `url`, `status`, `users` | Medium: real ONVIF discovery payload may differ. |
| `/api/settings/export` | Aggregate JSON with devices/consoles/automations/scenes/cameras/users/settings | Medium: exact schema not tested with firmware restore. |
| `/api/full-backup` | ZIP with `settings.json`, `log.txt`, `manifest.txt` | Low for UI; real format is firmware-owned. |
| `/api/interconnect` | `role`, `peers`, `main`, `queueUsed`, `queueDepth` | Medium. |
| Scene `zones` | Array of `{name, points}` | Medium: editor may expect another shape. |
| `/api/update` | Accepts upload, sets `phase`, writes nothing | Intentional; never claims a real flash. |

## Deliberate simplifications

- Mutations are in-memory only; restart resets to seed. No LittleFS persistence.
- Camera media is a generated PNG, not an RTSP frame.
- WebSocket pushes are emitted on mock mutations; no background telemetry.
- Firmware upload is acknowledged and staged in the status object only.
- History is generated analytically per request rather than stored; it stays
  consistent because it derives from the same device state and seed.
- No MQTT broker, NTP, SMTP or ONVIF network traffic.

## Rules

- Do not change the real API to match the mock.
- Do not make the client fall back to hardcoded data.
- Do not route unknown operations to real endpoints.
- When a real device is available, verify the inferred rows above and update
  this file with evidence.
