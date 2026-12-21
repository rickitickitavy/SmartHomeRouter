# Tasks

## 1. Host status service and compatibility cache

- [ ] 1.1 Add a host-side status service driven by `hostProductTick()` with a fixed serialized-key/value snapshot model, monotonic `seq`, changed-only top-level diff generation, and full snapshot assembly; verify by feeding a synthetic status value change and asserting the generated patch contains only changed top-level keys.
- [ ] 1.2 Move the gateway status field collection out of the httpd request path into the status service (all existing top-level fields and formatting preserved); verify the existing `/api/status` field set is unchanged and no field is dropped or renamed.
- [ ] 1.3 Cache slow-changing fields outside historical storage (LittleFS sizes, scene-size scan, SD cache, diagnostics/core-dump metadata, interconnect status/device counts) with event invalidation or bounded TTL, and read history counters only through existing read-only public accessors on a slower cadence; verify `git diff` touches no `HistoryStore` source/settings/slab/persistence files and history values remain unchanged.
- [ ] 1.4 Keep `/api/status` and `/api/gateway/status` serving the cached snapshot with unchanged JSON shape and 507 OOM behavior when allocation fails; verify a compatibility request does not execute the full status builder on the httpd worker (measure/build timestamp and response field equality).
- [ ] 1.5 Avoid status-service work when no Status client is subscribed and no compatibility request needs a refresh; verify CPU/idle behavior with no Status client connected and a fresh snapshot when a client connects.

## 2. `/ws/status` endpoint and async delivery

- [ ] 2.1 Register `GET /ws/status` with live WS tracking, bounded client list, handshake/post-handshake registration, ping/pong liveness, and cleanup on socket close; verify one Status client can connect, ping receives pong, and disconnect removes it from active WebSocket accounting.
- [ ] 2.2 Send a full `snapshot` envelope on connect/reconnect and changed-only `patch` envelopes on ticks; verify first frame contains all status keys, subsequent frames omit unchanged keys, and `seq` increments monotonically.
- [ ] 2.3 Implement asynchronous delivery through `httpd_ws_send_data_async()` with owned copied payload buffers freed in the completion callback, per-client in-flight/pending coalescing, bounded queues, and fail-close via session close on queue/send failure; verify no direct `httpd_ws_send_frame_async()` from host/timer/MQTT tasks for Status and no payload use-after-free under repeated updates.
- [ ] 2.4 Bound status-socket send behavior so a stalled/dead Status client cannot hold the httpd worker for the default 30 s; verify a non-reading client is closed within the configured bound while another Status client continues receiving valid patches.
- [ ] 2.5 Verify concurrent device/console/interconnect WebSocket traffic and HTTP requests remain responsive while Status patches are generated and sent, and frames remain valid/unmangled.

## 3. Operator and simple-user Status UI

- [ ] 3.1 In `data/index.html`, replace the 2 s `GET /api/status` polling with a `/ws/status` live controller (open on Status visible, close on leave, ping/pong liveness, reconnect on close/visibility recovery); verify Status updates from snapshot and patch without periodic `/api/status` requests.
- [ ] 3.2 Apply the identical `/ws/status` live controller to the simple-user account/Status tab in `data/user.html`, keeping start/stop lifecycle and formatting behavior identical to the operator page; verify both pages update the same fields from the same snapshot/patch flow.
- [ ] 3.3 Implement snapshot replacement and top-level patch merge into the cached status payload, then reuse `applyGatewayStatus()` so Status groups/rows update in place without rebuilding DOM; verify a patch changing one value leaves other values and row visibility unchanged.
- [ ] 3.4 Preserve last-good values and the existing status-unavailable error indication on stream disconnect/OOM; verify reconnect fetches a full snapshot and clears the error without showing all-em-dash status.
- [ ] 3.5 Ensure Status live socket recovery runs when the page becomes visible/active again on both pages and does not start live Status sockets on the login screen; verify background/visible transitions reopen and resync Status.

## 4. Integration verification

- [ ] 4.1 Verify `GET /api/status` and `/api/gateway/status` remain byte-field-compatible for existing consumers and `/api/web-connections` reports the new `/ws/status` socket as a WebSocket.
- [ ] 4.2 Verify the historical storage boundary explicitly: history slab size, history settings, history snapshot behavior, and history data are unchanged; no edits in `HistoryStore`, history persistence, or history PSRAM code.
- [ ] 4.3 Build both host environments (`pio run -e esp32-s3-host -e esp32-p4-host`) and verify no new warnings/errors; confirm host version is `S3-5.1.28` / `P4-5.1.28` and slave version remains `5.0.41`.
- [ ] 4.4 Measure Status delivery on the lab device: `/ws/status` snapshot plus changed-only patches update within 2 s, `/api/status` no longer blocks other HTTP/WS responses for ~300 ms, and Status card update causes no visible card rebuild/flicker.
- [ ] 4.5 Verify multiple simultaneous Status clients (operator + simple user) each receive valid snapshots/patches, and a slow/dead client does not disrupt the other or freeze other Web UI operations.

## Workflow follow-up

- Archive the change after implementation and lab verification are complete.
- Do not flash/update the gateway without explicit human approval.
