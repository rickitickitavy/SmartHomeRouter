# Proposal

## Why

The Status card still polls `GET /api/status` every 2 s, and each request makes the single
esp_http_server worker spend ~300 ms building the full status JSON
(`HostProductApi.cpp` status builder), while allocating and freeing PSRAM buffers on every
request. Because httpd has one worker task, that build blocks other HTTP requests and
WebSocket ping/pong handling, which freezes the Web UI for ~300 ms every 2 s (and longer
when socket sends stall). At the same time, the device already uses live WebSockets for
devices, consoles, and interconnect; Status should use the same model, but asynchronously
and with changed-only updates so it cannot hook httpd in exclusive mode.

## What Changes

- Add a `GET /ws/status` WebSocket endpoint alongside the existing live sockets.
- On connect/reconnect, send the Status card one **full snapshot** envelope:
  `{"op":"snapshot","seq":N,"data":{...}}` with the same top-level fields as the current
  gateway status payload.
- After the snapshot, push **changed top-level fields only**:
  `{"op":"patch","seq":N+1,"data":{"heapFreeKb":198,"onlineSec":175900,...}}`.
  Unchanged fields are omitted.
- Move gateway-status collection/diff generation off the httpd worker into a host-side
  status service ticked from the host service loop, with a bounded update cadence
  (no slower than the existing 2 s refresh). Slow-changing fields are cached/invalidated
  outside historical storage; no changes to historical storage, its PSRAM slab, its
  settings, or its persistence are made.
- Queue status sends asynchronously onto the httpd worker with owned payload buffers,
  per-client coalescing/backpressure, short bounded socket sends, and fail-close on a
  stalled/dead client. Do not call the blocking WS send primitive directly from host,
  timer, or MQTT tasks.
- Switch the operator Status card (`data/index.html`) and the simple-user account/Status
  card (`data/user.html`) from 2 s `GET /api/status` polling to the `/ws/status` snapshot +
  patch stream. Keep the existing value formatting and visibility logic by merging patches
  into the last payload and applying it in place.
- Keep `GET /api/status` and `GET /api/gateway/status` available with the same JSON field
  set for compatibility; serve them from the host-side cached status snapshot instead of
  rebuilding the full document on the httpd task.

Explicitly **not** in this change:

- No change to historical storage: no edits to `HistoryStore`, history slab size/PSRAM
  allocation, history settings (`historyMaxSizeKiB`, `historyEntrySize`, retention),
  history persistence/snapshot files, or history data. The Status service treats history
  state as read-only through existing public accessors and never writes history settings
  or storage.
- No new persisted setting and no settings export/restore changes.
- No change to the semantics or field names of existing Status values, and no change to the
  frozen `slave-spi-ota`, `firmware-update-process`, or `smtp-send` zones.
- No slave firmware changes.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `web-console`: Status card gains live `/ws/status` snapshot + changed-only patch
  updates with asynchronous, non-blocking delivery; operator and simple-user Status both
  consume it instead of 2 s HTTP polling; existing Status field rendering and visibility
  are preserved, and `/api/status` remains compatible.

## Impact

- **Firmware (host both S3 and P4)**: `src/idf_host/HostHttpServer.cpp` (new
  `/ws/status` registration/tracking, async status WS sender, bounded client/channel
  handling); `src/idf_host/HostProductApi.cpp` (host-side status service, snapshot/diff
  model, cached `/api/status`); headers/definitions as needed; `src/idf_host/app_main.cpp`
  or existing `hostProductTick()` wiring. No slave source, no frozen-zone source.
- **Web UI**: `data/index.html` and `data/user.html` Status start/stop/reconnect/merge
  logic; both pages stay behaviorally identical. No new CSS unless a live-status error
  state needs an existing class.
- **Memory**: bounded small snapshot/patch buffers and per-client send buffers freed on
  completion; Status JSON continues to follow existing PSRAM JSON-size rules. The 24 MiB
  history slab and all historical PSRAM usage remain untouched and primary.
- **APIs**: new `GET /ws/status` WebSocket; existing `/api/status` and
  `/api/gateway/status` JSON shape unchanged, served from a cached host snapshot.
- **Firmware versions**: host build bumped to `S3-5.1.28` / `P4-5.1.28` at propose time.
  Slave `5.0.41` unchanged.
