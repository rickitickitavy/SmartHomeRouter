# Design

## Context

See `proposal.md` for motivation. Current tree facts that shape the design:

- **Rebind cancel:** `rebindParameterDialogDevice()` only displays the `pairingFallback` outcome; `closeParameterDialog()` / Cancel never stops the join window. `ZigbeeCoordinator::openRebindPairingFallback()` opens `permitJoin(...)` on the slave; on a remote device, Extender `handleRebindRequest()` runs `ZIGBEE_SPI_PROXY.rebindDevice()` and the Main `rebindRemote()` waits for `rebind_result`. Main `search_stop` (`broadcastSearch(0, false)`) is broadcast to every peer and closes the local join.
- **Status Network widget:** the Network group shows `extenderPacketsTx/Rx` using `extenderPacketsTx` / `extenderPacketsRx` from the status API. On Main these sum paired peers `packetsOut`/`packetsIn`; on an Extender the API hardcoded them to 0 because `InterconnectSettings` had only `mainOnline` / `mainLastAliveMs` and no Main packet counters. The separate Interconnection widget stays unchanged (queue, router rows with online dot/version).
- **History retention:** `HISTORY_MAX_STORE_DAYS_MAX` is 20 in `include/Defines.h` (and the native history test fixture header); the Internal DB input has `max="20"`; all API/export/restore clamps already use the macro. Storage is `uint8_t` days and `maxStoreDays * 86400UL` seconds, so 60 fits without layout change.
- **Maintenance reboot wait:** `confirmRouterReboot()` calls `openFirmwareUpdateProgress(false)` and `startFirmwareRebootWait()`, but those controls live inside the System → Update panel; the operator remains on Maintenance so no wait UI is visible. `startFirmwareRebootWait()` currently accepts any `/` + `/api/auth/me` response after a 15 s probe pause. `SettingsManager::handlePendingRestart(2500)` deliberately answers for ~2.5 s (history snapshot) before `ESP.restart()`, which is exactly the false-positive window.
- **HTTP surfaces:** ESP-IDF host has three local `ledWrappedUriHandler` wrappers (`HostHttpServer.cpp`, `HostProductApi.cpp`, `HostProductCrud.cpp`), all setting `Connection: close` before the handler. There is no boot identity today. The legacy Arduino `WebConsole` has a server middleware and `main.cpp` status builder.
- **Disconnect overlay:** Both pages use `CONNECTION_OVERLAY_GRACE_MS = 400` and `refreshConnectionOverlay()`; reconnecting mode renders immediately, hidden tabs hide the overlay, and returning to the tab calls `recoverConsoleLiveLinks()` then `refreshConnectionOverlay()` which can immediately show the modal. The simple-user page's full-screen button is `#accountFullscreenBtn` in its toolbar; simple-user controls go through `sendDeviceCommand`, `runConsoleClickAction`, `runAutomationControl`, and `setAutomationActive`, with optimistic state already used for On/Off actuators. There is no pending-action store.

## Goals / Non-Goals

**Goals:**

- Stop a rebind fallback search from the device dialog on the target router only.
- Show Extender packet totals in Status Network on an Extender via its Main-peer traffic, leaving the Interconnection widget unchanged.
- Allow history retention up to 60 days end to end.
- Show a Maintenance reboot wait dialog and make both Maintenance and firmware-update waits proof-based using a new boot ID.
- On the simple-user page only, add a 5-second active-page grace before the blocking disconnect modal, an inline reconnect icon over the full-screen button for shorter outages, and coalesced in-memory pending control intents.

**Non-Goals:**

- No join/bind/ZDO algorithm change, no interconnect wire-protocol field change (reuse existing `search_stop`), no reset of unrelated searches.
- No persistence/export of per-router packet counters or boot IDs.
- No history snapshot format change; no extra history data beyond existing slab/retention behavior.
- No separate modal for firmware Update progress (existing inline Update card requirement stays); no change to joined firmware apply order or slave SPI OTA.
- No change to operator console disconnect behavior; no persistent offline action queue, no generic HTTP mutation replay, no offline navigation.

## Decisions

### 1. Rebind fallback cancel is target-scoped and dialog-driven
- Add an authenticated host endpoint, e.g. `POST /api/devices/rebind/cancel` with `{ieee}`; permission matches `/api/devices/rebind` (`isAdmin` or `editDevices`). It resolves the device’s `router_id`.
- Host records the last pairing-fallback target (IEEE + router id + active flag) when `rebindDevice()` returns `SPI_REBIND_OUTCOME_PAIRING_FALLBACK` (local or remote). Cancel is idempotent: no matching active fallback -> success/no-op.
- `router_id == 0`: call `ZIGBEE_SPI_PROXY.closeJoin()` locally only.
- Non-zero: send `InterconnectMsgSearchStop` to that single peer (add a targeted `RouterInterconnect` helper reusing the existing per-peer `enqueueExchange` path). Extender already calls `ZIGBEE_SPI_PROXY.closeJoin()` on `search_stop`. Do not use `broadcastSearch()`.
- UI tracks whether the open device dialog initiated a rebind fallback. On Cancel / Escape / overlay dismiss (any discard path) it calls cancel if fallback was reported; if the rebind request is still in flight when the dialog closes, remember that the dialog closed and call cancel as soon as a `pairingFallback` response arrives. Immediate success/failure sends no cancel. Save path is unchanged unless it closes via the same cancel/dismiss path. Also covers both `data/index.html` and (if any simple-user path) not applicable — Rebind exists on operator Devices only.

### 2. Extender packet totals in Status Network only (Interconnection widget unchanged)
- Keep Main `InterconnectPeer::packetsIn` / `packetsOut` as the source on Main.
- Add runtime-only `mainPacketsIn` / `mainPacketsOut` to `InterconnectSettings` (initialized 0 at boot/pair; not serialized/exported). On Extender, increment `mainPacketsOut` when an outgoing universal exchange to Main succeeds and `mainPacketsIn` when an incoming AEAD exchange from Main is accepted.
- In both host status builders (`HostProductApi.cpp` and `main.cpp`), keep Main aggregate summing paired peers; for Extender role set `extenderPacketsTx` = `mainPacketsOut` and `extenderPacketsRx` = `mainPacketsIn` (plus legacy `repeaterPackets*` aliases) so Status Network shows the Extender's actual sent/received traffic.
- Revert the Interconnection widget UI (`data/index.html` and `data/user.html`) to its prior display (Queue, router labels, online dot, version only; no per-router counters in that widget). Do not serialize per-router counters in `InterconnectStore::statusJson()`.

### 3. History days limit 60
- Set `HISTORY_MAX_STORE_DAYS_MAX` to 60 in `include/Defines.h` and the native history test fixture header; change the Internal DB `historyMaxStoreDays` input `max` to 60.
- No storage/format change: existing `uint8_t` storage, clamp helpers, `/api/hardware` clamp, export/restore clamp, and `HistoryStore` age sweep already consume the macro/configured value. Add/extend native history tests for 60-day retention and 45-day-not-purged.
- Alternative considered: kept 20 and hid UI — rejected because user asked to allow storing up to 60 days.

### 4. Maintenance reboot wait dialog shares the update wait controller
- Add a `#rebootWaitDialog` overlay (`dialog-overlay` front, blocking semantics matching the wait) in `data/index.html` with the same countdown/hint/status/success/error/Close controls/behavior as the update reboot wait. Show it after Maintenance confirm and `POST /api/reboot` acceptance (or immediately when starting the wait); keep it visible until a new boot ID arrives or the deadline expires, then allow Close.
- Refactor/duplicate minimal shared JS helpers so both Update inline wait and Maintenance dialog use the same boot-ID rule and timer/settle functions. Keep the Update wait inline on the Update card per existing spec.
- Set the same reboot-wait active flag used to suppress the connection overlay/live socket pauses; both pages’ connection overlay logic must respect it. Extender Maintenance Reboot uses the same dialog.

### 5. Boot ID generation, header, and proof-based wait
- Add a small host boot-ID helper (e.g. `HostBootId` / host services) that at host startup—before HTTP starts—fills 16 random bytes with `esp_fill_random`, formats lowercase 32-char hex, and stores it in RAM only. No persistence. Both S3 and P4 host builds call the same init; no slave change.
- In the ESP-IDF host response wrappers (`ledWrappedUriHandler` in `HostHttpServer.cpp`, `HostProductApi.cpp`, `HostProductCrud.cpp`), set `X-Router-Boot-Id: <id>` on every response before invoking the inner handler. A shared helper avoids three copies of formatting. Ensure auth/error responses still pass through these wrappers. For the legacy Arduino `WebConsole` path (if built), add the same header via its response/middleware path.
- Console helper `fetchRouterBootId()` performs a `GET /api/version` with `cache: "no-store"` (credentials same-origin) and reads `response.headers.get("x-router-boot-id")`; missing/empty -> `null`.
- Maintenance reboot flow: after second confirmation, fetch baseline boot ID (if null abort with error, do not POST reboot), then POST `/api/reboot`, then open wait dialog and poll `/api/version` (or any lightweight endpoint) every ~1 s starting 5 seconds after the wait begins, with a 120-second wait deadline. A response settles success only when its `X-Router-Boot-Id` header is non-empty and differs from baseline, regardless of HTTP status (401/login response is fine). Same ID/missing/network error keeps waiting until deadline.
- Firmware update flow: capture baseline boot ID before starting the upload (if null abort update with error). While update status reaches host/rebooting, start the same wait against that baseline (5-second probe delay, 120-second deadline); only a new boot ID settles success. Update card remains inline.
- Boot ID is a readiness/identity hint, not an auth credential; it grants no access and is not added to settings/export.

### 6. Disconnect behavior: 5 s active grace, inline icon, simple fetch queue
- **Scope — simple-user page only:** Apply the 5-second modal grace, inline full-screen-button reconnect icon, and retained control intents only to `data/user.html`. Keep `data/index.html` operator disconnect behavior as-is (existing modal timing and behavior).
- **5 s active-page threshold (simple user):** Replace the simple-user 400 ms modal grace with 5,000 ms measured only while `document.visibilityState === "visible"`. When the page is active and HTTP or a required socket is down/reconnecting, start a 5 s timer (once per outage; do not reset on every poll); show the blocking Disconnected/Reconnecting modal only after the timer fires while still unhealthy. If the page becomes hidden, clear the timer and hide both modal and inline icon; when it becomes visible again, treat the outage as starting a fresh 5 s active-page grace. If connectivity returns before 5 s, hide both without ever showing the modal.
- **Inline icon < 5 s (simple user):** While the active-page outage is in the first 5 s, show the same animated reconnect SVG as a small non-blocking overlay positioned over the simple-user `#accountFullscreenBtn`. Add a small wrapper/class in markup/CSS; reuse the existing spin animation; use `pointer-events: none` so the full-screen button stays clickable; hide promptly on restore or modal escalation.
- **Coalesced pending control intents instead of a generic request queue (simple user):** Keep an ordered in-memory target map (`device:<ieee>#<channel>`, `automation:<name>`, `console-action:<target-key>`) of the latest desired control action. On a disconnect/short-outage, control handlers (`sendDeviceCommand`, `runConsoleClickAction`, `runAutomationControl`, `setAutomationActive`) record the desired action instead of firing an unacknowledged fetch; repeated taps on the same target replace the earlier pending value (e.g. ON→OFF→ON sends only final ON once). Apply optimistic UI where already supported (`setActuatorOptimistic` for On/Off) so the simple-user page responds immediately. Bound the map (e.g. 64 targets) and keep it memory-only; clear on sign-out, page unload, and when login form shows. When connectivity is restored, flush entries sequentially with normal fetches; a network failure pauses the remaining entries until the next restore; an HTTP response removes the entry (and failed controls refresh state/clear optimistic). Do not queue GET polls, login/logout, theme, or any file/streaming request because no generic fetch wrapper is involved.
  - Rationale: a generic fetch FIFO replays arbitrary POST/DELETE bodies and risks duplicate creates, stale edits, and auth/upload edge cases. The simple-user page offers explicit set-state controls, so a small coalescing desired-state map is more graceful: fewer requests, final intent wins, no new storage schema, and no per-screen serializers. This directly answers the overhead concern.

## Risks / Trade-offs

- [Rebind cancel stops the wrong search] → Host only stops when a matching active fallback is recorded; remote path sends `search_stop` only to the owning peer; local path closes only when fallback active. Idempotent cancel returns success.
- [Cancel while rebind still pending] → UI remembers dialog close and cancels after fallback response; if response is immediate success/failure no cancel is sent.
- [Status packet counters differ between roles] → Main keeps summing peer Out/In; Extender uses its own Main-peer sent/received runtime counters. Interconnection widget remains unchanged; verify Network rows against interconnect traffic.
- [Reboot wait still false-positive] → Success requires a different valid `X-Router-Boot-Id`; missing/old IDs never settle; baseline missing aborts action. Boot ID is generated before HTTP starts and not persisted.
- [Maintenance dialog vs update inline spec] → Keep Update progress inline; Maintenance uses its own dialog with shared wait logic; no change to frozen update/staging paths or slave OTA.
- [History 60 days uses more memory?] → Retention days only controls age sweep; slab size/entry size still bound memory; no new allocation; existing purge/reclaim rules apply.
- [5 s modal lets simple user act while offline] → Desired for brief blips; coalesced control intents apply the final desired state after restore. Long outages still block after 5 s.
- [Pending control intent stale or lost] → Coalesce per target, cap map size, clear on sign-out/unload, flush sequentially after connectivity returns; a failed HTTP response drops the entry and refreshes controls. Only simple-user set-state controls are tracked; no generic HTTP replay.
- [Operator behavior accidentally changed] → Only `data/user.html` gets the new disconnect timing, inline icon, and pending controls; leave `data/index.html` overlay code/behavior untouched.

## Migration Plan

1. Apply host firmware/HTTP changes (boot ID header, boot-ID wait UI, rebind cancel endpoint/targeted stop, status counters, history max 60) and console changes on both `data/index.html` and `data/user.html`/`data/css/all.css`.
2. Build both host envs and native history tests; bump host build to `S3-5.1.07` / `P4-5.1.07` in propose; slave unchanged. Flash only with explicit approval, then verify: cancel stops Extender search; Status rows show counters; 60-day setting round-trips; Maintenance reboot dialog waits through old-ID responses and settles only on new ID; short disconnect hides modal and replays queued action; long active outage >5 s shows modal and tab switch does not flash it.
3. Rollback: previous firmware build; no persisted-format migration. New status fields/header are additive for old consoles; boot ID and counters are runtime-only.

## Open Questions

None blocking. The queue is intentionally scoped to in-memory HTTP request replay for short disconnects; no persisted offline workflow is introduced.
