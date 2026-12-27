# Design

## Context

See `proposal.md` — Why. The current constraints verified in this tree are:

- `GET /api/status` serves only a cached snapshot (`HostHttpServer.cpp:1634-1649`) and `hostHttpStatusServiceTick()` returns early when no `/ws/status` client exists (`HostHttpServer.cpp:1032-1038`). The console closes `/ws/status` whenever System/Status is not active (`data/index.html:97-104`, `:917`), while the Add-device dialog polls `/api/status` every second (`data/index.html:8324-8339`). The cache is not refreshed while Devices is open.
- `HostDeviceSearch.cpp` keeps only a local timer for Extender search (`:21-34`, `:105-110`) and only the proxy's local pairing flag for local state (`:159-161`). `RouterInterconnect::broadcastSearch()` discards `enqueueExchange()` results (`RouterInterconnect.cpp:1622-1642`); offline peers reject non-`check_alive`/`variable` exchanges (`:674-682`); Main-side failed TCP exchanges are dropped while Extender-side failures are re-queued (`:2796-2844`). The exchange receiver writes `OK` before applying the payload (`:2187-2190`), and `search_start`/`search_stop` handlers ignore the return values of `permitJoin`/`closeJoin` (`:1869-1880`).
- `hostDeviceSearchOnSpiEvent()` clears found acceptance for every `SpiEvtJoinClosed` regardless of source (`HostDeviceSearch.cpp:44-53`), and `FoundDeviceList::listJson()` returns `[]` when `joinsAccepted` is false (`FoundDeviceList.cpp:63-65`, `:239-247`).
- Search is master-owned. Main commands the local slave through the existing SPI permit-join/close path, and an Extender host commands its own local slave the same way. Extension to Extenders is also command-driven: Main tells each Extender host what to do and does **not** track or require Extender search state. This change adds no SPI protocol/event, slave firmware, `ZigbeeSpiProxy`, or Extender-to-Main search-state message changes.
- A new search start previously called `permitJoin(seconds)` directly, so a window left open by boot, MQTT, rebind fallback, or an earlier operation could still be active when a new operation began. The reset cycle is host-side command sequencing using the existing close/open commands; the slave firmware stays unchanged.
- The active build scope is ESP-IDF host (`esp32-s3-host`, `esp32-p4-host`) and C6 slave (`esp32-c6-slave`). `src/main.cpp` and `src/WebConsole.cpp` are legacy Arduino-host paths not in `src/CMakeLists.txt`; the simple-user page (`data/user.html`) has no Add-device dialog.
- The status-card change intentionally keeps `/api/status` compatible and forbids status collection without `/ws/status` clients. Search status must therefore be independent, not a reason to change the Status service contract.

## Goals / Non-Goals

**Goals:**
- Report the master-owned local/search state live to the Add-device dialog without depending on `/api/status` or `/ws/status`.
- Make every new search open reset the local join window through a non-blocking close → short pause → open cycle on both Main and each Extender host; Extenders perform the cycle themselves when Main commands open search.
- Make Extender search open/close reliable by ordered, idempotent, repeated Main commands and Extender local obedience/retries, without requiring Extender state reports.
- Add an explicit STOP control while preserving Close/Escape/overlay stop behavior.
- Keep found-list acceptance by active master session targets so one source's close does not hide/clear other active searches.
- Preserve existing `/api/status` fields/caching, `/api/devices/found`, search/stop endpoint compatibility, device router-id behavior, and existing settings/export formats.

**Non-Goals:**
- Main must not query, report, or depend on Extender search state, per-Extender search status, or Extender acknowledgements; no `search_state` exchange type is added.
- No SPI protocol/event, slave firmware, `InterChipHost`/`InterChipSlave`, `ZigbeeSpiProxy`, `slave-spi-ota` fragile-zone, or slave version changes.
- No changes to Status card live broadcast, `/api/status` cache semantics, or `/ws/status` gating.
- No new persistent/user-editable settings; reset pause/retry values are internal constants.
- No simple-user page changes (there is no Add-device search dialog there).
- No legacy Arduino host rewrite (`src/main.cpp`, `src/WebConsole.cpp`).

## Decisions

### 1. Dedicated live master search-status API and polling

Main owns one search session and its target/command state in `HostDeviceSearch` (or a small host-side search controller used by it). Extender state is intentionally **not** represented; Main reports only its own command state and local source state.

`GET /api/devices/search/status` (new route, same auth as search POST: signed-in user with `isAdmin` or `addDevices`, otherwise 403) returns JSON with:

- `active` — true while the master session is active/stopping, or while a local join window or reset cycle is in progress; false otherwise.
- `mode` — `"all"`, `"extenders"`, or `""`.
- `state` — `"idle"`, `"active"`, `"stopping"`, or `"failed"`.
- `error` — empty or a bounded operator-visible failure message.
- `local.state` — `"idle"`, `"pending"`, `"active"`, `"stopping"`, or `"failed"`; reflects the master-owned local pairing window/reset cycle, including boot/MQTT/rebind windows when no Search session is open.

There is **no** `extenders[]` state array and no partial/offline Extender notice. The endpoint is served from live controller state and never reads `s_statusSnapshot`. The dialog polls it every 500 ms while open, fetches immediately on open and after every start/stop POST, and ignores responses whose request generation is older than the latest mutation/open. The found-devices poll remains separate. `/api/status.pairingActive` continues to exist and is computed from the same authoritative local/master session state when a status snapshot is built; status collection gating remains unchanged.

Alternative considered: making `/api/status` refresh on request. Rejected because it conflicts with the current "Status collection runs only with subscribed clients" contract and would put the heavy gateway status builder behind unrelated dialog polling. Alternative considered: per-Extender state reports; rejected because Main owns the command and Extenders must obey it without reporting back.

### 2. Master-owned local search state and close-pause-open reset

Main (and each Extender host for its own radio) remains the sole authority for its local radio command state; no SPI protocol or slave change is added. The host runs a non-blocking reset state machine driven by `hostDeviceSearchTick()` from the host service loop (no delays in HTTP handlers, SPI tasks, or loop):

- Every new local search start performs `close-join` first, even if local state appears closed or an old boot/MQTT/rebind window may be open. After the close command is accepted, the host waits a short internal pause (`kSearchResetPauseMs` = 250 ms) and then sends `permitJoin(seconds)` for the new window. If the close command cannot be enqueued yet, the request stays pending and retries while the local SPI link is not normal.
- In `all` mode, Main runs this cycle for its local slave and reports `local.state = pending` while in close/pause/open, then `active` once the open command is accepted. In `extenders` mode, Main still sends the local close-join first (to clear any stale local window) but does not send a local open-join; `local.state` remains idle/closed unless the close command itself fails.
- Local active clears on existing `SpiEvtJoinClosed`, `SpiEvtSlaveReady`/reset, master deadline expiry, or accepted local stop. A STOP or newer search start during the pause cancels the pending open; a newer search starts a fresh close-pause-open cycle. Boot, MQTT, and rebind-fallback permit-join windows use existing proxy/join-closed/reset signals for status.
- STOP/dismissal sends close-join to the local slave and cancels any staged open. If accepted it clears local active; if enqueue fails it marks local stop failed/keeps error visible rather than claiming idle.
- The Extender host runs the same local close → 250 ms pause → open cycle when it receives a new open-window command from Main (see Decision 3); Main does not send separate interconnect close/open pairs for that cycle.

### 3. Reliable one-way Extender search commands (no Extender state reports)

Interconnect remains one-way command/event exchange with no new message type. Extend existing message payloads and semantics:

- `search_start` payload for new Main: `[seconds, commandId LE32]` (5 bytes); `search_stop` payload: `[commandId LE32]` (4 bytes). `commandId` is monotonically increasing across Main search start/stop operations (monotonic counter plus boot-derived entropy; stop id is higher than the start id it cancels).
- Main repeats the current `search_start` with the same command id while the master session is active (about 1 s retry tick, using the remaining window seconds in byte 0 on retries so legacy Extenders align their window end), and repeats `search_stop` with its command id during a bounded stop burst (about 2 s). Main uses the existing interconnect peer endpoint list and does not ask for or store Extender search status; offline peers are skipped/re-tried when transport becomes available without being reported as search state. Main never waits for an Extender acknowledgement to update its own session/status.
- On a new command id, an Extender treats it as current desired state if the id is newer than the last handled command id; older/equal ids are ignored or deduplicated. A repeated `search_start` with the same id does not restart an in-progress reset cycle or reopen/extend an already open window. A newer start after a stop (or newer stop after a start) wins. `search_stop` always cancels any pending reset/open and requests local close.
- An Extender host maintains a desired local search state/command id/window. On a new `search_start` id, it performs the local reset itself: send existing `ZIGBEE_SPI_PROXY.closeJoin()`, wait the 250 ms pause via its non-blocking tick, then send existing `ZIGBEE_SPI_PROXY.permitJoin(seconds)`. If the local SPI link is not normal or a command enqueue fails, the Extender keeps the desired step pending and retries locally on its retry tick until accepted or superseded by a newer command. Accepted start arms a host-owned local deadline; local active clears on existing join-closed, deadline, slave-ready/reset, newer stop, or accepted close. This is obeying Main, not reporting state to Main.
- Legacy compatibility: old Extenders accept extended `search_start` length ≥ 1 using byte 0 seconds and ignore stop payload; new Extenders accept legacy 1-byte start / payload-less stop as best effort (no command id, no dedupe/order guarantee). New Main repeats start with remaining seconds so old Extender windows converge on Main's deadline. No new exchange type or typed reply body is introduced.
- Main session start: `all` mode targets local + all paired Extenders; `extenders` mode targets all paired Extenders. If there are no paired Extenders in `extenders` mode, POST returns the existing 400 error. In `all` mode a local close/open failure does not prevent commanding Extenders; if no local command is accepted and there are no paired Extenders, POST returns the existing error and no active session is created. Once accepted, the master session is active for the configured window (`permitJoinOnBootSec`, fallback default) until timer expiry or STOP; local `failed`/`pending` state can be reported/error shown while the Extender session remains active by master command.
- STOP: Main sets session stopping, cancels staged local open, sends local close-join, and sends repeated stop commands to all paired Extenders over a bounded burst, then ends the master session. Main does not wait for Extender state; its status returns to idle after the command burst is accepted/sent. A newer search command id cancels pending stop retries.

Alternatives considered: adding typed replies/`search_state` (rejected: Main should not track Extender state), or fire-and-forget single commands (rejected: lost commands cause the reported "Extender does not start/stop" failure), or blocking waits between close and open (rejected: delays HTTP/loop/SPI tasks; the host tick state machine keeps everything non-blocking).

### 4. Found-list master session target tracking

`HostDeviceSearch` tracks the active master session mode and target set (local = router id `0` for `all`; paired Extender router ids). New found entries/identity updates are accepted only while a master search session is active and the report source matches the target set. A forwarded `SpiEvtJoinClosed` from one source (including the close triggered by the close-pause-open reset or an old window) MUST NOT clear found rows, end the master session, or set global found acceptance false while the master session remains active and other targets remain. Local join-closed during extenders-only mode does not affect found acceptance. Delayed join reports from a source outside the current session/after session end are ignored for new entries. Router-id stamping and registered-device updates remain as today. Explicit stop/session-end closes found acceptance as existing behavior.

### 5. Dialog UI: STOP and master-state-driven controls

- Add a `STOP` button (`#searchStopBtn`, localized label) in the Add-device dialog. It is shown/enabled while live status reports `active` and not already stopping; clicking sends `POST /api/devices/search/stop` and keeps server-driven state until status reports inactive. Search and Search on extenders remain disabled while active/pending; the busy button/spinner follows `mode` (local-only windows with empty mode disable both controls and keep STOP available).
- No partial/offline Extender notice is added; Main does not know Extender state.
- Replace `/api/status` pairing polling with live search-status polling; keep request-generation guards so stale poll responses and stale start/stop POST completions cannot flip busy state. Close/Escape/overlay dismissal still post stop and clean up all timers. For failed/idle responses with `error`, show the inline error and re-enable Search.
- Only `data/index.html` has this dialog; no `data/user.html` change is needed. Reuse existing button/error/status styles and add both locale strings for STOP/error labels as needed.

### 6. Compatibility and scope

- Existing `POST /api/devices/search` and `POST /api/devices/search/stop` keep their routes, auth, and success text; the new status route is additive. Existing `GET /api/devices/found` JSON remains unchanged in shape; router-id fields remain.
- No SPI protocol, `SpiProtocol.h`, `InterChipHost`/`InterChipSlave`, `ZigbeeSpiProxy`, slave firmware, or Extender `search_state` exchange changes; the reset cycle only sequences existing close/open commands.
- No new persisted config or settings export/restore changes; reset pause/retry/timeout values are code constants.
- Apply updates host sources only, so `FIRMWARE_VERSION_HOST` build increases by 1; `FIRMWARE_VERSION_SLAVE` remains unchanged. Planning does not change versions.

## Risks / Trade-offs

- [No Extender feedback by design] → Main owns the command/session and repeats ordered idempotent commands; it reports master command state, not Extender reality. An offline Extender receives the repeated command once transport is available during the session; there is intentionally no per-Extender failure/state reporting.
- [Reset pause adds ~250 ms before the radio opens] → Use the non-blocking host tick, keep the pause an internal constant, report local pending during the cycle, and cancel it immediately on STOP/newer command; no HTTP/SPI/loop blocking.
- [Legacy Extender does not understand command ids] → Extended start payloads keep seconds in byte 0 and stop remains accepted; Main sends remaining seconds on repeated starts so legacy windows converge on Main's deadline; legacy commands remain best effort.
- [Retry load from repeated commands] → Use per-session command ids/order, bounded retry cadence, stop burst timeout, and skip enqueue failures without blocking the master UI; no additional queue depth changes.
- [No slave apply-result event] → Master owns local search state from command acceptance, deadline, join-closed, slave-ready/reset, and stop result; a rare deferred slave apply failure is reconciled through the existing Zigbee-lost/slave-reset path, not a new SPI channel.
- [Found list behavior drift] → Gate found creation by master session targets/mode, keep existing router-id/registered-device paths, and verify closing one Extender or reset-cycle join-close does not hide rows while the master session remains active.
- [Simple-user parity rule] → `data/user.html` has no Add-device search dialog or device search API consumer; document this in the change so UI scope is explicit.

## Migration Plan

1. Implement interconnect search command-id ordering/repetition, Extender host obedience with local close-pause-open reset/retry, Main master-owned session controller with local close-pause-open reset, target-based found-list tracking, and host search tick wiring; build both host environments without uploading.
2. Add the live search-status route and switch the operator dialog to it with STOP and stale-response guards; validate JS syntax/helpers.
3. When explicitly approved to flash, verify local Search, Search on extenders, START/STOP including reset cycle, automatic window close, found-list retention, and boot/MQTT local pairing state on a Main plus paired Extenders; then sync/archive the OpenSpec change.
4. Rollback is code-only: revert the new API/UI polling and interconnect payload/controller additions together (no persisted format migration).
