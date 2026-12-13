# Route and screen inventory

Static extraction, 2026-12-12. Sources: `data/index.html`, `data/user.html`,
`src/WebConsole.cpp`, `src/main.cpp`. Counts are from scripted extraction.

## Pages

| Route | File | Auth | Purpose |
|---|---|---|---|
| `/` | `data/index.html` (1,284,215 bytes, 27,122 lines) | session; login overlay otherwise | operator console |
| `/user` | `data/user.html` (252,066 bytes) | session; non-admin consoles | simple-user control page |
| `/api/*` | `src/WebConsole.cpp` | cookie session | 97 declared operations |
| `/ws/devices`, `/ws/consoles`, `/ws/interconnect` | firmware | session | live updates |

The firmware gzips `index.html` and `css/all.css` into the host image. There is
no bundler, router library, component framework or package manifest for the UI.

## Operator sections (12 sidebar items)

| # | `data-section` | Label | Tabs / sub-panels | Primary content | Permission |
|---|---|---|---|---|---|
| 1 | `place` | Place | console tabs (data-driven) | room consoles, gauges, binds | user |
| 2 | `status` | Status | — | 8 status cards, history summary | user |
| 3 | `network` | Network | WiFi, MQTT, ZigBee | connection settings | admin (server) |
| 4 | `devices` | Devices | — | 34-row device table, add/search | user |
| 5 | `automation` | Automation | — | rule list + editor | user read / admin write |
| 6 | `cameras` | Cameras | — | ONVIF list, test, discover | user view / admin manage |
| 7 | `scenes` | Scenes | editor + zones + bind overlays | 3D floor plans | user read / editScenes |
| 8 | `consoles` | Consoles | editor + device/spacer dialogs | console layout management | editConsoles |
| 9 | `security` | Security | — | users and permission flags | editUsers |
| 10 | `interconnect` | Interconnection | — | peer routers, queue | admin |
| 11 | `system` | System | Log, Update, Hardware, Date and Time, Internal DB, Maintenance | diagnostics, OTA, backup | mixed |
| 12 | `account` | Account (shows user name) | — | theme, sign out | user |

## Dialogs / overlays (35 distinct)

Device: `searchDialog`, `deviceConfigureDialog`, `parameterDialog`,
`deleteConfirmDialog`, `appConfirmDialog`, `unsavedChangesDialog`,
`signOutConfirmDialog`, `connectionOverlay`, `loginOverlay`,
`historyChartOverlay`.

Automation: `automationEditDialog`, `automationDeleteConfirmDialog`.

Cameras: `cameraDialog`, `cameraDiscoverDialog`, `cameraDeleteConfirmDialog`.

Scenes: `sceneEditDialog`, `sceneGeometryDialog`, `sceneZonesDialog`,
`sceneBindOverlays`, `sceneZonesOverlays`, `restoreSkippedDialog`.

Consoles: `consoleEditDialog`, `consoleDeviceDialog`, `consoleSpacerDialog`,
`consoleDeleteConfirmDialog`.

Users: `userDialog`, `userDeleteConfirmDialog`.

Interconnect: `interconnectPeerDialog`, `interconnectPairDialog`,
`interconnectPairWaitDialog`, `interconnectScanConfirmDialog`.

System: `fullBackupDialog`, `fullRestoreDialog`, `fullRestoreBadPassphraseDialog`,
`rebootConfirmFirstDialog`, `rebootConfirmSecondDialog`,
`settingsRestoreConfirmDialog`.

Only one element in the whole operator page declares `aria-modal`
(`connectionOverlay`). Dialog panels that do declare `role="dialog"` do not move
focus into the dialog (verified on `searchDialog`).

## Forms and controls

| Control | Count |
|---|---|
| `<input>` | 155 |
| `<select>` | 35 |
| `<textarea>` | 2 |
| `<button>` | 208 |
| `<table>` | 13 |
| inline `onclick=` handlers | 209 |
| `aria-label` | 84 |
| `role=` | 63 |
| `<main>` landmarks | 0 |
| `<nav>` landmarks | 4 |
| `<h1>` | 2 (sidebar brand + one section) |
| `:focus-visible` rules | 3 |

## API surface

97 operations across REST + 3 WebSocket channels. Full table with auth,
permission, request/response notes and screens: `.design/mock/api-inventory.md`.

## Reachable states

Every operator section was opened in the mock at 1440×900 and 390×844. Every
section was also opened for all 29 scenarios (default, empty, first-run, sparse,
dense, content-stress, loading ×2, errors ×8, roles ×6, domain ×5,
interaction). No route was unreachable.

## Responsive

Declared breakpoints in `data/css/all.css`: `max-width: 600px` (twice),
`min-width: 13cm`, `max-width: 20.49cm`, `max-width: 900px`. Mixing `cm` and
`px` makes behaviour depend on the browser's CSS-physical conversion. The shell
uses `padding: 0 0.5cm 0 2cm` at two places (lines 113 and 779), producing a
~76 px left inset unrelated to the grid.

## Offline dependencies

One external request: `https://cdn.jsdelivr.net/npm/@mdi/font@7.4.47/css/...`.
Verified: online, icon `::before` content resolves with the MDI font; offline,
the stylesheet fails, `::before` becomes `none`, and icon-only controls lose
their glyph. On a LAN-only appliance this is a real failure, not a theoretical
one.
