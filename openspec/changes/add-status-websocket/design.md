# Design

## Context

See `proposal.md` — Why for the observed freeze and the measured `~0.30 s` `/api/status`
build. Current constraints from this tree:

- Status is built by `hostProductBuildGatewayStatusJson()` in
  `src/idf_host/HostProductApi.cpp`. It allocates PSRAM `PsramJsonBuffer`s, scans
  LittleFS/config/scene sizes, calls `HistoryStore::stats()` (read-only), builds an
  interconnect JSON buffer, and appends diagnostics on every `GET /api/status`.
- esp_http_server has one worker task. `httpd_config_t.send_wait_timeout` is 30 s and
  applies to every accepted socket. Existing live sockets (`/ws/devices`, `/ws/consoles`,
  `/ws/interconnect`) call `httpd_ws_send_frame_async()` directly from timer/host/MQTT
  tasks without serialization; that pattern is not safe for the new Status socket.
- ESP-IDF 5.5.5 provides `httpd_ws_send_data_async(handle, fd, frame, callback, arg)`,
  which queues a callback onto the httpd worker using `httpd_queue_work()`. It copies only
  the `httpd_ws_frame_t` struct, not `frame->payload` bytes. The callback runs later on
  the httpd worker and performs the synchronous send.
- PSRAM is frozen as the historical-data resource: the 24 MiB history slab and all
  history settings, files, and code are out of scope. Status has ~3 KB JSON today and
  must keep its buffers bounded and small.
- Status fields are a fixed top-level JSON set today (devices, online, traffic counters,
  versions, Wi-Fi, heap/PSRAM, CPU, queues, history counters/timers, SD/FS sizes,
  interconnect object, diagnostics). The Status UI renders them through one shared
  in-place `applyGatewayStatus(payload)` formatter on both pages.

## Goals / Non-Goals

**Goals:**

- One `/ws/status` socket per visible Status card, receiving a full snapshot on
  connect/reconnect and changed-only top-level patches afterward.
- Status collection and diffing outside the httpd worker, with a cached full status
  snapshot for compatibility HTTP requests.
- Asynchronous, serialized, bounded WS delivery that cannot block httpd in exclusive
  mode for a full status build or for a stalled client.
- Fully preserve Status field names, formatting, groups, and visibility behavior on both
  operator and simple-user pages.
- Leave historical storage, its PSRAM slab, settings, persistence, and samples untouched.

**Non-Goals:**

- Fixing or changing the existing `/ws/devices`, `/ws/consoles`, or `/ws/interconnect`
  send paths (they stay behaviorally unchanged in this change).
- Per-leaf diffs inside nested objects (notably `interconnect`); changed top-level
  parameters are the delivery unit.
- New persisted settings or settings export/restore changes.
- HTTP long-polling or a new client-side polling fallback.

## Decisions

**1. Server push `/ws/status` with snapshot + changed-only top-level patches.**
Envelope contract:

- `{"op":"snapshot","seq":1,"data":{...full status fields...}}` on connect/reconnect (and
  when a client requests resync).
- `{"op":"patch","seq":2,"data":{...only changed top-level keys...}}` after a diff tick.
- `seq` increments per global status tick; a client that reconnects always replaces its
  local state from the snapshot. No patch is required when no field changed.
- `interconnect` is treated as one top-level key: if any nested interconnect value
  changes, the current `interconnect` value is sent as one changed parameter. This keeps
  the diff model simple and bounded; its object is small.
- Existing ping/pong (`{"op":"ping"}` → `{"op":"pong"}`) provides liveness for the new
  socket, reusing the UI liveness pattern.

*Alternatives considered:* client sends `{"op":"get","since":N}` every 2 s and receives
the patch; it also avoids blocking httpd if built off-worker, but it keeps per-card
request timers and request/response state, and doesn't fit the existing live-socket
model. Server push with snapshot-on-connect plus an optional resync op achieves the same
freshness with less traffic. Keeping only HTTP polling with a cached snapshot would not
provide changed-only updates or a live socket.

**2. Host-side status service with diffing, cached outside history storage.**
A status service runs from `hostProductTick()` (host service task, not httpd):

- Maintain a previous-value table for the fixed top-level keys and a cached full status
  JSON snapshot.
- Tick at a cadence no slower than the existing 2 s refresh (implementation may use a
  1 s tick and coalesce patches). Skip work when no Status clients are subscribed and no
  compatibility HTTP request needs a refresh.
- Only current values that changed since the previous tick are serialized into a patch;
  the full snapshot is assembled for connect/reconnect and `/api/status` compatibility.
- Slow-changing fields are cached in the service and refreshed with event invalidation or
  a TTL: FS config/scene sizes, SD cache, diagnostics/core-dump metadata, interconnect
  status/device counts. History counters are read through the existing read-only
  `HistoryStore` accessors on a slower cadence and cached in the status service; no
  `HistoryStore` source, slab, settings, or files are modified.
- `/api/status` and `/api/gateway/status` keep the exact existing top-level JSON shape but
  serve the cached snapshot instead of building on the HTTP request path. If a
  compatibility request arrives when the cached snapshot is older than the tick, it
  returns the latest snapshot and flags a refresh for the next host tick; UI no longer
  polls it on the 2 s timer.

*Alternatives considered:* Keep the full builder in the HTTP handler and only add a WS
push in front; rejected because any `/api/status` caller would still cause the 300 ms
httpd stall. Adding mutable counters to `HistoryStore::stats()` to speed it up was
rejected: historical storage and its code are to remain untouched. Caching all slow
fields in host memory is bounded and reversible without changing historical behavior.

**3. Async, serialized, bounded WS sender.**
- The status service never calls `httpd_ws_send_frame_async()` from the host task.
- For each ready patch/snapshot, copy the envelope into a small owned buffer and enqueue
  it onto the httpd worker with `httpd_ws_send_data_async()`.
- Because IDF copies only the frame descriptor, the payload buffer stays alive until the
  completion callback; the callback frees it and clears the client's in-flight marker.
- Per Status client state: one in-flight send and one coalesced pending patch/slot
  (newer changes overwrite/merge the pending slot until the in-flight send completes).
  Queue/allocation failure, completion error, or a stalled client triggers a bounded
  fail-close (`httpd_sess_trigger_close`) so that client reconnects and gets a fresh
  snapshot. Other clients are unaffected.
- Keep status frames small; cap status socket send blocking (short per-socket send timeout
  for the status connection where supported, plus the fail-close path) so a dead client
  cannot hold the single httpd worker for the default 30 s send timeout. Ping/pong
  handling and queued status sends both execute on the httpd worker, so status frames
  cannot interleave with each other or with pongs on the same socket.
- Client list and fd tracking follow the existing live WS tracking pattern, with a bound
  and removal on session close/prune.

*Alternatives considered:* Call `httpd_ws_send_frame_async()` from the host task (the
existing `/ws/*` pattern) — rejected: it is synchronous, worker-task-owned, and unsafe
concurrently. Use `httpd_ws_send_data()` blocking — rejected: it would block the host
task waiting for httpd. A dedicated sender task cannot bypass httpd session internals
safely; the async work queue is the supported path.

**4. UI: snapshot/patch merge on both pages.**
- Both `data/index.html` and `data/user.html` get a Status live socket controller with
  the same start/stop lifecycle as the old poll: open `/ws/status` when the Status
  section/account Status tab is visible; close it when leaving that surface.
- On `snapshot`: replace the cached payload with `data`, call `applyGatewayStatus`.
- On `patch`: merge `data` top-level keys into the cached payload, call
  `applyGatewayStatus` only for the changed/merged payload. The existing formatter updates
  only DOM value text in place, preserving group structure and hiding/showing rows as it
  already does.
- Reuse the existing live-socket liveness/reconnect and visibility recovery patterns; on
  reconnect the snapshot replaces state. Preserve last-good values and existing
  status-unavailable error presentation on disconnect/failure.
- `/api/status` is no longer polled by the Status card; compatibility HTTP endpoints stay
  for external clients and occasional existing callers (for example Maintenance
  diagnostics), now backed by the cached snapshot.

*Alternatives considered:* Patch DOM directly without reusing `applyGatewayStatus`; risk
of format/visibility drift and duplicated messages. Merging into the payload and reusing
the existing formatter keeps operator and simple-user formatting identical and minimizes
UI changes.

**5. Scope and historical-storage boundary.**
No edits to `src/HistoryStore.cpp`, `include/HistoryStore.h`, history slab allocation,
`HISTORY_MAX_SIZE_KIB_*`, history retention/storage settings, snapshot files, or history
persistence/restore code. Status reads existing public values only and caches the result
inside the status service. No new persistent configuration or export/restore field.

## Risks / Trade-offs

- **[Risk] A slow/dead Status WS client can still hold the httpd worker inside the socket
  send callback up to the socket send timeout.** → Mitigation: patches are tiny, per-client
  coalescing bounds queue depth, set a short send timeout for the Status socket where
  supported, fail-close on queue/send error, and enforce ping/pong liveness; never send
  from a non-worker task.
- **[Risk] `httpd_ws_send_data_async()` copies only the frame struct.** → Mitigation:
  allocate an explicit owned envelope buffer per queued send and free it in the
  completion callback; never point it at a stack or immediately freed `PsramJsonBuffer`.
- **[Risk] Cached `/api/status` snapshot could be up to one tick stale for compatibility
  clients.** → Mitigation: host tick ≤2 s while a client is active/requesting; design
  explicitly documents the cache; UI uses live updates and reconnect snapshot.
- **[Risk] Slow fields (history stats, filesystem sizes, diagnostics) still cost CPU when
  refreshed.** → Mitigation: refresh them on slower TTL/invalidation in the host status
  service; do not modify HistoryStore; history remains read-only and primary in PSRAM.
- **[Risk] Nested `interconnect` object is resent as a whole when any nested field
  changes.** → Accepted trade-off for changed-top-level-parameter semantics; the object is
  small and only resent when changed. Nested diffs can be added later if needed.
- **[Risk] Multiple Status clients and reconnects need consistent sequencing.** →
  Mitigation: global `seq` on snapshot/patch, full snapshot on every connect/reconnect,
  and fail-close on missed/queue failure so clients cannot silently diverge.
- **[Risk] UI status formatting/visibility regressions on one page.** → Mitigation:
  reuse `applyGatewayStatus`, keep operator/simple-user code paths behaviorally identical,
  and test both pages with snapshot + partial patch + timestamp/row-hide transitions.

## Migration Plan

1. Implement the host status service and cached snapshot while keeping `/api/status` and
   `/api/gateway/status` response shapes unchanged.
2. Add `/ws/status`, tracking, async queued sender, coalescing, liveness, and fail-close.
3. Switch the operator and simple-user Status cards to `/ws/status` snapshot/patch, keeping
   the HTTP endpoints available for compatibility.
4. Verify both host builds, both UI pages, reconnect/visibility behavior, changed-only
   patch contents, and that history storage/settings/PSRAM allocation are untouched.
5. Rollback if needed is code-only: revert UI to the old HTTP polling and remove the
   status endpoint/service; no persisted data or history migration is involved.

## Open Questions

None; the design follows the recommended server-push changed-only mode agreed for this
change.
