# Design

## Context

See `proposal.md` — Why. Current tree facts that shape the approach:

- The operator page (`data/index.html`) and simple-user page (`data/user.html`) both
  open `/ws/status` only while the Status surface is visible; both already merge
  `snapshot`/`patch` envelopes in place via `applyGatewayStatus()` and keep last-good
  values on disconnect.
- `src/idf_host/HostHttpServer.cpp` owns `/ws/status`, a bounded client table
  (`kStatusWsClientMax`), per-client pending/in-flight send state, and asynchronous
  delivery through `httpd_ws_send_data_async()` with owned payload buffers freed in
  the completion callback. Existing `/ws/devices` and `/ws/consoles` broadcasts use a
  different `broadcastToTrackedWs()` path; Status must keep its serialized/bounded
  async sender so a slow Status client cannot stall the httpd worker.
- `hostHttpStatusServiceTick()` runs from `hostProductTick()` on the host task. Today
  client registration sets `needsSnapshot` and `s_statusRefreshRequested`, and a fixed
  `kStatusServiceIntervalMs = 1000` gates builds while clients exist. `/api/status`
  and `/api/gateway/status` keep serving the cached snapshot and flag a refresh when
  stale.
- Hardware settings already use `GlobalSettings.reserved[256]` with small fixed
  offsets and little-endian fields; `wsBroadcastRateLimitMs` lives at offset 28
  (`11–3000 ms`, default 500 ms) and is exposed by GET/POST `/api/hardware`, settings
  export/restore (`applyHardwareJson` in `HostProductApi.cpp` and
  `HostFullRestore.cpp`), and the System → Hardware UI. The next free reserved byte is
  offset 30.
- My home live data is driven by router broadcasts on an already-open socket
  (`/ws/devices` sends changed device upserts; `/ws/consoles` sends reloads); the UI
  does not ask for each changed value. Both operator and simple-user pages must get
  the same Status behavior.

## Goals / Non-Goals

**Goals:**

- Make `/ws/status` a router-pushed broadcast stream: unsolicited full snapshot on
  connect/reconnect, then changed-only top-level `patch` broadcasts to all open
  `/ws/status` clients; no client data-request protocol and no polling.
- Make broadcast cadence configurable from System → Hardware via a persisted
  **Status min interval broadcast (ms)** setting (default 1000 ms, range 100–10000 ms).
- Keep operator/base-user and simple-user Status behavior identical and in place,
  preserving values/last-good/error/liveness/visibility recovery.
- Keep status collection off the httpd worker, async bounded per-client delivery,
  compatibility HTTP status endpoints, and historical storage untouched.

**Non-Goals:**

- No new WebSocket route, no multiplexing Status into `/ws/devices`,
  `/ws/consoles`, or `/ws/interconnect`, and no shared-socket refactor.
- No Status field/DOM group/visible content changes.
- No periodic HTTP polling fallback or client-requested refresh op.
- No historical storage, slave firmware, or cloud changes.

## Decisions

### 1. Dedicated `/ws/status` pure-broadcast channel with connect snapshot

Keep the `/ws/status` route and make the protocol one-way from router to UI:

- On connect/reconnect, the host pushes an **unsolicited** full `snapshot` envelope to
  that client (same top-level fields as gateway status today) without requiring any
  client request message. If a fresh snapshot is not cached yet, the host builds one
  on its service tick; otherwise the latest cached full snapshot can be sent without
  waiting for the UI.
- While at least one `/ws/status` client is connected, `hostHttpStatusServiceTick()`
  autonomously rebuilds status on its configured cadence, computes changed top-level
  fields against the previous snapshot (same diff rules, including whole-object
  `interconnect` as today), and broadcasts one `patch` envelope containing only
  changed fields to **all** open `/ws/status` clients. No patch is sent when nothing
  changed.
- UI opens the socket only while Status is visible, sends only liveness `ping`, never
  requests data, and closes the socket when leaving Status. Reconnect resumes with a
  fresh unsolicited snapshot.
- Keep the existing bounded per-client async send queue (`httpd_ws_send_data_async`,
  owned buffers, pending coalescing, fail-close on stalled/dead clients) rather than
  switching to the simpler device broadcast helper; broadcast semantics must not
  weaken isolation from a slow client or the httpd worker.

*Alternatives considered:* Reusing `/ws/consoles` (always open on both pages) or
`/ws/devices` (My home broadcast socket) would reduce connection count, but couples
independent protocols, sends Status traffic to pages where Status is hidden, and
complicates the connection overlay. A periodic full-status broadcast would waste
bandwidth; changed-only patches already fit the current UI merge path. Keeping the
request-triggered flow was rejected because the user wants My home-style router push.

### 2. Configurable minimum broadcast interval in Hardware settings

Add a persisted hardware setting **Status min interval broadcast (ms)**:

- JSON/API key `statusBroadcastMinIntervalMs`; integer milliseconds, range **100–10000**,
  factory default **1000** (preserves today's ~1 s behavior; avoids a behavior change on
  upgrade while letting operators slow broadcasts down).
- Stored in `GlobalSettings.reserved` at the next free offset 30 as a `uint16_t`,
  with `0`/`0xFFFF` treated as unset → default 1, mirroring
  `WS_BROADCAST_RATE_LIMIT_MS_RESERVED_OFFSET`. No settings-version bump is required
  because existing reserved bytes zero out to default; `applyDefaults()` writes the
  default.
- The configured value replaces the fixed `kStatusServiceIntervalMs` gate: while at
  least one `/ws/status` client is subscribed, after a build/broadcast the next status
  rebuild/diff/broadcast occurs no sooner than the configured interval. The interval is
  measured from completion of each status build/broadcast, not from its start, so
  build-time variation cannot emit patches closer than the configured minimum.
  Changes occurring between broadcasts are naturally coalesced into the next changed-only
  patch; repeated builds with no changed fields send nothing.
- When no `/ws/status` client is subscribed, the status service tick returns without
  collecting or building status at all (no boot build, no periodic build, no
  compatibility-triggered build). Compatibility HTTP endpoints keep serving the latest
  cached snapshot only; collection resumes as soon as a Status client connects.
- System → Hardware places the field immediately after **WS live broadcast rate
  limit (ms)**. GET `/api/hardware` returns it; POST `/api/hardware` validates 100–10000
  and rejects out-of-range with 400 (same pattern as the existing WS broadcast rate
  limit); settings export/restore and full backup/restore include it, with restore
  clamping out-of-range values to 100–10000 per the existing bounded-Hardware restore
  rule. Only `isAdmin` edits it; it is hidden on Extender with the other
  non-allow-list Hardware fields.

*Alternatives considered:* keeping a compile-time/constant interval (no operator
control, no export/restore round-trip); allowing `0` as "disabled" (conflicts with
Status needing live updates and complicates reconnect semantics); storing in a new
separate settings file (unnecessary; reserved hardware bytes already hold peer
timing settings).

### 3. Keep async bounded delivery and compatibility endpoints

- Status collection remains in the host task; per-client sends remain queued through
  the httpd worker with owned payloads and fail-close behavior. Broadcast writes one
  pending patch per client (merged if a send is already in flight), preserving the
  existing per-client buffer bounds.
- `/api/status` and `/api/gateway/status` keep the same JSON fields and cached-snapshot
  serving behavior; a stale compatibility request may still flag a refresh, but it
  never becomes a Status-card polling path. Historical storage stays read-only and
  unchanged.

## Risks / Trade-offs

**Pros of the broadcast + configurable interval model:**

- Matches the existing My home pattern: router pushes changed data over the open
  WebSocket; the UI stays passive and simpler (no request op, no polling).
- One changed-only patch serves all open Status clients (operator/base and simple
  user) without per-client request round-trips.
- Default 1000 ms preserves current responsiveness; a larger minimum interval gives
  operators a direct knob to reduce Wi-Fi, CPU, PSRAM, and HTTP-cache churn.
- Keeps clean `/ws/status` isolation and the already-hardened asynchronous send path.

**Cons / trade-offs:**

- Keeping the dedicated route means each Status surface still opens one WebSocket
  connection; merging sockets was rejected for coupling and hidden-page traffic.
- Status values such as uptime/heap change continuously, so a connected Status card
  still causes periodic host status builds (now bounded/throttled by the setting);
  setting the interval too high makes Status stale, while 1000 ms keeps current load.
- Connection still triggers one unsolicited snapshot push; there is no client request
  op and no way to demand an immediate extra refresh beyond reconnect.
- Per-client backpressure/coalescing remains necessary even for broadcast; a slow
  client must still be failed closed without affecting others.
- Adds one persisted Hardware field (EEPROM reserved bytes, API, export/restore, UI)
  and one Extender hidden-field rule; older restore files without the field keep the
  current/default value.

**Risks and mitigations:**

- **[Risk] Broadcast cadence suppresses updates if interval is very large.** →
  Document range/default in the Hardware hint; default 1000 ms preserves existing cadence.
- **[Risk] Slow client stalls broadcast generation.** → Keep existing per-client async
  send queue/fail-close; never block host/httpd on a client.
- **[Risk] New reserved offset collides or corrupts old settings.** → Use next free
  byte offset 30, initialize in `applyDefaults()`, treat 0/0xFFFF as default; verify
  existing settings upgrade reads old reserved bytes as zero.
- **[Risk] UI and spec drift between operator and simple-user pages.** → Apply the
  same passive socket handling/merge behavior to both `data/index.html` and
  `data/user.html`; verify snapshot, patch, reconnect, leave-status, and visibility
  recovery on both.

## Migration Plan

0. Planning artifacts do not bump firmware versions; when implementation source
   changes land during apply, bump `FIRMWARE_VERSION_HOST` build by 1 in
   `include/Defines.h` (slave stays unchanged).
1. Add the reserved-offset/range/default constants and SettingsManager getters/
   setters/clamp; include in `applyDefaults()`, `/api/hardware` GET/POST, settings
   export/restore, and full backup/restore.
2. Update the host Status service to use the configurable minimum interval and
   broadcast changed-only patches to all open `/ws/status` clients, keeping
   unsolicited connect snapshots and the bounded async sender.
3. Update `data/index.html` Hardware load/save + passive Status socket handling and
   the identical passive handling in `data/user.html`.
4. Verify both host builds, both UI pages, setting round-trip/clamp/export/restore,
   broadcast cadence, and no history/slave changes.
5. Rollback is code-only: revert Status service/UI and remove the setting; no data
   migration. Older firmware ignores the new reserved bytes and restores missing the
   field keep defaults/current values.

## Open Questions

None; the transport (`/ws/status` pure broadcast), initial data (unsolicited snapshot
on connect), and setting units/placement were confirmed by the human. Proposed range
100–10000 ms and default 1000 ms preserve the current cadence and may be adjusted
during review if a wider range is wanted.
