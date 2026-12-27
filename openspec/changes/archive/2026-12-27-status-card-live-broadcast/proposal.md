# Proposal

## Why

The Status card currently works as a request-triggered stream on `/ws/status`: a client connection/refresh asks the host to produce a snapshot and the host then sends changed-only patches on a fixed 1 s cadence. Operators expect Status to work in the same ordinary broadcast way as My home ("Place") live data: the UI does not ask for changes; the router pushes changed fields automatically over an open WebSocket. Status also needs a tunable broadcast pace so operators can trade update freshness for less Wi-Fi, CPU, and PSRAM churn without hard-coding 1 s in firmware.

## What Changes

- Make `/ws/status` a pure router-pushed broadcast stream on both the operator page (`data/index.html`, including base users) and the simple-user page (`data/user.html`):
  - on connect/reconnect the host sends an **unsolicited full snapshot** (same top-level gateway status fields as today); the UI never sends a request for data;
  - the host status service automatically broadcasts **changed-only top-level fields** as a `patch` envelope to all open `/ws/status` clients as values change, coalescing updates according to the configured minimum broadcast interval;
  - when no `/ws/status` client is subscribed, the host does not collect or build gateway status for the Status service (idle CPU stays near zero; compatibility HTTP serves only the cached snapshot);
  - the UI opens `/ws/status`, listens passively (only liveness ping/pong), merges snapshots/patches into its last payload, and updates values in place; no UI request op, no snapshot request, and no timer polling of `GET /api/status`.
- Add a persisted Hardware setting **Status min interval broadcast** (milliseconds), placed immediately after the existing WS live broadcast rate limit setting in System → Hardware:
  - integer milliseconds, range 100–10000, default 1000 (preserves today's approximately 1 s Status cadence);
  - round-trips through `GET`/`POST /api/hardware`, is stored in settings, and is included/clamped in global settings export/restore and full backup/restore;
  - hidden on Extender like the other non-allow-list Hardware fields.
- Keep the existing `/ws/status` route (do not merge Status into devices/consoles/interconnect sockets), keep the bounded asynchronous per-client send/backpressure/fail-close behavior off the httpd worker, preserve `GET /api/status` and `GET /api/gateway/status` compatibility from the cached snapshot, and keep historical storage untouched.
- Keep the same Status behavior on both pages for base/operator and simple users: in-place updates, last-good values and status-unavailable indication on disconnect, reconnection with a fresh snapshot, and visibility recovery.

Explicitly not in this change:

- No new WebSocket route and no multiplexing of Status onto `/ws/devices`, `/ws/consoles`, or `/ws/interconnect`.
- No new Status fields, renamed Status fields, or changed Status DOM groups/rows.
- No periodic HTTP polling fallback.
- No history slab, history settings, or history persistence changes.
- No slave firmware source changes.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `web-console`: Status card live updates on both console pages become router-broadcast changed-field pushes with an unsolicited connect snapshot; System → Hardware gains the persisted **Status min interval broadcast** setting with `/api/hardware`, export/restore, full backup/restore, and Extender visibility rules.

## Impact

- **Host firmware (S3 and P4)**: `include/Defines.h` (new reserved-offset/range/default constants for the setting; the host build will bump during apply when implementation source changes land — planning artifacts do not bump versions), `include/SettingsManager.h`, `src/SettingsManager.cpp`, `src/idf_host/HostHttpServer.cpp` (Status broadcast scheduling/throttling and async delivery), `include/HostHttpServer.h` as needed, `src/idf_host/HostProductApi.cpp` and `src/idf_host/HostFullRestore.cpp` (Hardware GET/POST, settings export/restore, full backup/restore clamping). Slave `5.0.41` unchanged.
- **Web UI**: `data/index.html` (Hardware setting load/save and Status passive broadcast socket), `data/user.html` (simple-user account/Status passive broadcast socket), English/Russian UI text where the console translation map is used. No CSS changes expected.
- **APIs**: `/ws/status` becomes pure broadcast with unsolicited snapshot on connect and automatic changed-field patches; `/api/hardware` round-trips `statusBroadcastMinIntervalMs`; settings export/restore and full backup/restore include/clamp it in the `hardware` slice; `/api/status` and `/api/gateway/status` remain compatible.
- **Behavior/resource bounds**: changed-only broadcast frames and default 1000 ms cadence preserve current freshness and traffic; the setting can slow broadcasts down. Status collection stays off the httpd worker and per-client frames stay asynchronous and bounded.
