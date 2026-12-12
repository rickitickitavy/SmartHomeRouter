# Product audit — Mini-HA router console

Date: 2026-12-12. Method: repository inspection + static extraction + runtime
baseline against the development mock. No production hardware was touched.

## System shape

| Layer | Reality |
|---|---|
| Host firmware | ESP32-P4 (default) or ESP32-S3, ESP-IDF + Arduino, C++ |
| Slave firmware | ESP32-C6 Zigbee coordinator over SPI |
| UI delivery | `data/index.html` + `data/css/all.css` gzipped into the host image by `scripts/embed_web_assets_idf.py` |
| Backend | `src/WebConsole.cpp` (238 KB) registers `/api/*` + WebSockets |
| Persistence | LittleFS / PSRAM stores; SD card for history |
| Auth | Cookie session, SHA-256 password hashes in `UserStore`, permission flags |
| Transport | HTTP/1.1 on port 80; WS for device/console/interconnect events |
| Frontend stack | No framework, no bundler, no package manifest; one 27k-line HTML file, inline JS, shared CSS |
| Automation | `AutomationStore` / `AutomationEngine` triggers, conditions, actions |
| External | MQTT broker (local or remote), ONVIF cameras, SMTP, NTP, MDI icon CDN |

## Feature inventory

1. Gateway status: versions, memory, CPU, packets, MQTT, WS, history, SD.
2. Wi-Fi: AP/STA, BSSID, PSK, device name, AP IP, OTG flag.
3. MQTT: local broker or remote client, base topic, born topic, reconnect.
4. Zigbee: channel, permit-join, PAN, coordinator health.
5. Device registry: Zigbee/MQTT/user-data devices, endpoints, clusters,
   attributes, custom commands, topics, availability, channel mapping.
6. Device control: on/off, brightness, position, setpoints, raw attributes,
   custom commands, group/bulk commands.
7. Consoles: widgets, bindings, gauges, icon styles, spacers, per-user assignment.
8. Automations: trigger/condition/action, groups, active toggle, run history.
9. Scenes: 3D floor plans, zones, pins, binds, bake.
10. Cameras: ONVIF discovery, RTSP streams, snapshots, per-user visibility.
11. Users: roles/flags, blocked accounts, last-admin protection.
12. Interconnection: main/repeater pairing, peer health, settings import/export.
13. History: measurement series, smoothing, SD persistence.
14. Firmware update: joined ZIP, host + slave progress, reboot.
15. Backup/restore: full ZIP, per-store export/import, encrypted secrets.
16. Logs: host ring + slave lines, download.
17. Theme: dark/light per user.

## Business rules extracted from code (verified)

- `isAdmin` bypasses every permission check; non-admin flags are
  `editDevices`, `addDevices`, `removeDevices`, `editUsers`, `editConsoles`,
  `editScenes`, `monitor`, `controlDevices`; `isBlocked` refuses login.
- The last administrator cannot be deleted (`UserWriteLastAdmin`).
- Consoles are assigned per user; `GET /api/consoles` requires `editConsoles`,
  while `GET /api/consoles/mine` only requires a session.
- Automations are admin-only for writes; reading the list is user-level.
- Scenes read is user-level; geometry/bind writes require `editScenes`.
- Cameras are user-visible but filtered per camera `users` list.
- Wi-Fi credentials are never included in global settings export (ADR 0006).
- Firmware upload requires admin; joined package updates slave before host
  (ADR 0008).
- The simple-user page redirects admins to `/` (verified in `user.html`).

## Constraints the design must respect

- **No internet.** The device serves a LAN console; a CDN font is a functional
  dependency that fails in the product's normal environment.
- **Small binary budget.** The UI is inside the firmware image; adding a
  framework or large font files has a real cost.
- **Slow radio.** Commands are asynchronous; UI must not imply instant truth.
- **Small screens.** The UI is used one-handed on phones in dim rooms.
- **Two surfaces.** `index.html` and `user.html` share CSS and device semantics.
- **Permissions.** Navigation and data loading must match the flag model.
- **Destructive operations.** OTA, restore, reboot, user/device removal.

## Existing UX problems (summary, evidence in `ux-audit.md`)

1. Mobile device table is unreadable; the shell does not become a phone layout.
2. The offline LAN case breaks icon-only controls.
3. Navigation is 12 flat items with mixed purposes (control, configuration,
   maintenance, account) and no grouping or current-context signal.
4. Status presents eight equal cards, mostly low-level counters, without a
   "what is wrong / what to do" hierarchy.
5. Empty, loading and error states are largely browser defaults; a bootstrap
   failure shows a bare sign-in screen.
6. Permission-denied paths produce 403 console errors and empty screens instead
   of a role-appropriate surface.
7. Dialogs do not move focus; many icon controls lack accessible names; there is
   no `<main>` landmark.
8. Settings and entity management dominate the same navigation used for daily
   control; Maintenance is a wall of cards and prose.
9. Tables lack search/filter/sort/grouping and show raw enum values.
10. Visual language is a generic dark SaaS dashboard: equal cards, one accent
    blue, system font, 8 px radius everywhere.

## Assumptions (labelled)

- **Inferred:** the device is usually on a home LAN with no internet; the README
  and the CDN dependency support this.
- **Inferred:** most sessions are short control actions on a phone; supported by
  the product's purpose but not instrumented.
- **Unverified:** exact real-device command latency and failure rate. The mock
  simulates latency/faults; real timing requires hardware.

## What not to change

- USB CLI, MQTT topics, firmware packages, partition layout, auth hashing,
  WS protocol, API paths, permission model, Wi-Fi export exclusion.
- The operator/simple-user parity required by the project rules.
