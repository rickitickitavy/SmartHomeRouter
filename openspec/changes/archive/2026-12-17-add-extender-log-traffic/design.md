# Design

## Context

See `proposal.md - Why`. The Star interconnect already has one persisted peer record
per paired Extender on Main (`InterconnectPeer`) and one persisted local settings
record on an Extender (`InterconnectSettings` with a paired Main identity). Shared
Main-owned settings are pushed to Extenders through the universal exchange type
`variable` as `name=value` strings and applied by host callbacks in
`src/idf_host/HostInterconnectMain.cpp` (built host) and `src/main.cpp` (legacy
Arduino host parity). Host status/export/import/global settings all serialize
through `InterconnectStore` JSON. The host log ring and serial output both receive
`LOGGER.info` lines, and the operator console exposes the ring in System → Log.

The built host for this workspace is ESP-IDF (`src/idf_host/HostProductApi.cpp`,
`HostProductCrud.cpp`, `HostFullRestore.cpp`, `HostInterconnectMain.cpp`). Legacy
sources (`src/WebConsole.cpp`, `src/main.cpp`) exist and are kept in parity where
they contain the same interconnect paths. The slave image is not involved.

## Goals / Non-Goals

**Goals:**

- One persisted boolean LOG TRAFFIC value per paired Extender entity on Main,
  default false, main-managed and synchronized to that Extender only.
- Full life-cycle survival: single-peer save/read, status/live JSON, interconnect
  export/import, global settings export/restore, full backup restore, reboot, and
  re-pair/re-pair-with-new.
- Observable per-peer traffic logging on both ends for all accepted and rejected
  interconnect packets while the flag is on, with no effect when off.
- Safe secret handling and bounded log lines.

**Non-Goals:**

- No wire-format, version, exchange-type, AEAD, pairing, queue, or accept/reject
  behavior change.
- No new persisted log file or log transport.
- No Extender-side editing UI and no simple-user console control.
- No change to existing packet In/Out counters or to `logs` for unrelated traffic.

## Decisions

### 1. Where the flag lives

- `InterconnectPeer` gets `bool logTraffic` (Main's per-entity setting). It is
  initialized false by `addPeer`, preserved by `replacePeerEndpoint` and by the
  existing-peer re-pair update path, cleared by `freePeerSlot`/`removePeerByMac`,
  and copied by `importJson(..., keepExistingMacAuthoritative=true)`.
- `InterconnectSettings` gets `bool logTraffic` for the Extender's persisted
  effective value. It defaults false, is cleared in `clearPeers`, and in
  `setMainPeer` is reset to false when pairing to a different/unpaired Main while
  preserving the value on same-Main re-pair (Main re-pushes the authoritative value
  anyway).
- The status/export JSON peer objects include `"logTraffic":true|false`. The
  settings slice also carries a top-level `logTraffic` field for the local effective
  value (Extender); Main uses the peer fields. `importJson` reads the peer field
  with default false, and on role Extender reads the top-level field with default
  false. No schema version bump is needed: missing fields load false and old hosts
  ignore the extra field.
- Rationale: keeping both sides persisted means an enabled Extender keeps logging
  across its own reboot and while Main is temporarily unreachable; Main remains
  the only writer of the value. Alternative: Extender-only runtime flag pushed on
  each session would lose logging across reboot/offline and break the "own value"
  persistence expectation.

### 2. Synchronization uses the existing `variable` exchange

- Add `logTraffic=1|0` to `pushVariablesToPeer` (so it travels with every Main
  settings push: setting change, `just_booted`, Main boot/reconnect, and after
  successful pairing/re-pair). Add a public targeted push helper (or expose the
  existing private `pushVariablesToPeer` through a `routerId`/MAC wrapper) so the
  new API action pushes to only the changed Extender.
- The Extender's variable apply handler parses `logTraffic` (`0`/`1`, accepting
  `true`/`false`), applies it only when role is Extender and `hasMain`, compares
  with the current value (change-gated: equal value returns without
  persist/apply/radio reset), updates `settingsMutable().logTraffic`, and calls
  `requestPersist()`. On Main role the handler ignores `logTraffic`; the peer
  entity is the authority.
- Pairing/re-pair success also triggers the normal variable push so new hardware
  receives the preserved Main value promptly. Offline Extenders already queue
  `variable` exchanges and replay hello/reconnect, giving last-write-wins catch-up.
- Rationale: reuses the established Main-owned shared-settings mechanism, needs no
  new exchange type, and old firmware simply ignores the unknown variable name.
  Alternative: a new exchange type would break the "only pairing and universal
  exchange" protocol rule and older-host compatibility.

### 3. HTTP action and persistence

- Add a Main-only admin action on `POST /api/interconnect`, e.g.
  `{"action":"setPeerLogTraffic","mac":"aa:bb:...","enabled":true}` implemented in
  both `src/idf_host/HostProductApi.cpp` and legacy `src/WebConsole.cpp`.
  Validate admin, role Main, MAC parse/lookup, and boolean; update
  `peer->logTraffic`, call `requestPersist()`, queue the targeted variable push,
  broadcast live interconnect status, and return JSON success. Invalid/non-admin/
  non-Main/unknown MAC return 4xx without mutation.
- `GET /api/interconnect` and `/ws/interconnect` automatically include the field via
  `InterconnectStore::statusJson`. Export/import/global restore/full restore use
  `exportJson`/`importJson` so no separate slice plumbing is required beyond
  parsing the new fields and updating Maintenance hint copy.

### 4. UI interaction

- `data/index.html` paired routers table adds a **Log traffic** column showing
  `On`/`Off` from `peer.logTraffic`; live `/ws/interconnect` updates rerender the
  table. The paired-router dialog adds a `.field-check` row with
  `<input id="interconnectPeerLogTraffic" type="checkbox">` and a separate `<span>`
  caption **LOG TRAFFIC** (no wrapping `<label>`), left aligned per existing
  `.field-check` styling, plus a **Save** button.
- The dialog keeps the stored value and a dirty flag. `fillInterconnectPeerDialog`
  never overwrites the checkbox while dirty; `refreshOpenInterconnectPeerDialog`
  updates read-only fields and the stored baseline while preserving the draft.
  Save posts the action, updates cache/table baseline on success, and closes the
  dialog; a failed save keeps the draft with an inline error. Close/overlay-click/
  Escape goes through the existing unsaved-changes confirm dialog when dirty. The
  Extender role hides the paired table/dialog already; no Extender control is added.
- Add translation map entries for the new English strings (column, label,
  On/Off, hint text, Save/error copy) in `data/index.html`, and update Maintenance
  Settings and Interconnection hint copy to mention per-Extender LOG TRAFFIC.
- Rationale: matches existing table/dialog conventions and AGENTS web-ui rules
  (square-only checkbox, no gray enabled controls, unsaved-change guard, content
  width buttons).

### 5. Traffic logging instrumentation

- Add a small logging gate + formatter inside `RouterInterconnect`:
  - `trafficLogEnabledForPeer(peerMac)` on Main → `findByMac` peer used and
    `peer->logTraffic`; on Extender → `settings.logTraffic` when `hasMain`.
  - `trafficLog(...)` emits one `LOGGER.info` line with a stable prefix per
    complete connection cycle (connect through exchange to disconnect), in both
    directions, e.g.
    `Interconnect traffic dir=TX|RX peer=<name|mac> proto=exchange|pair|ask
    type=<name|id> len=<n> payload=<"text"|hex|-> [remote=<ip>]
    result=ok|rejected reason=<reason>`. Internal handshake/request/reply/OK
    frames are not separate lines: the cycle outcome and exchange payload/type
    are folded into the one line. Build the line in a bounded stack buffer;
    payloads convertible to readable text (all printable or printable runs such
    as identity name/version) are logged only as quoted readable text with no
    hex dump; only payloads with no readable content are hex-encoded up to the
    256-byte maximum; rejected malformed/oversize frames log the cleartext header
    plus a bounded received prefix rather than unbounded data.
  - Never log `peer->secret`, `mainSecret`, generated pairing `secret` bytes, or
    key material; pairing identity/secret messages log `secret=<redacted>` and
    the non-secret identity fields only.
- Cover all paths that can send/receive/reject interconnect traffic:
  - Outbound: `enqueueExchange`/`enqueueJob` rejections (bad size/args, offline
    peer, queue full, mutex timeout), queue pump drops (offline, missing
    peer/secret/MAC), and `runUniversalExchangeAsClient` (one TX line with
    result/reason: connect, handshake, seal, write, no/invalid OK, timeout).
  - Inbound listener: `handleAcceptedClient` (remote IP + header before decrypt;
    handshake fail/timeout, version invalid, payload length oversize, incomplete
    read, bad AEAD, cleartext ask/pairing messages, unknown first byte) and
    `handleExchangePayload` returning the dispatch outcome for one final RX line
    per accepted/rejected cycle. Ensure one line per connection cycle, not per
    internal frame.
  - Pairing/identity/version-probe paths (`runPairingAsInitiator`,
    `handlePairingAsListener`, `discoverIdentityAsInitiator`,
    `writeLocalIdentityReply`, `readPeerIdentityReply`, `runVersionProbeJob`):
    log one line per connection cycle/failure when an existing enabled peer can be
    attributed (stored peer MAC, expected MAC, replace router id, or stored IP).
    First-time pairing has no peer entity/flag yet, so it emits no traffic lines.
  - Counters: a connection cycle counts once in both directions; do not increment
    peer packets In again inside forwarded `zigbee_packet` dispatch (the inbound
    listener already counted the accepted AEAD cycle), and keep initiator
    packets Out increments once per successful cycle.
  - Main attribution: outbound jobs and accepted AEAD frames use the matched peer
    MAC; rejected inbound/cleartext attempts use the source IP matching a paired
    peer's stored IP. If no paired enabled peer matches, Main logs no per-Extender
    traffic line. Extender inbound uses its local flag and attributes traffic to
    its paired Main (and includes remote IP on rejected unknown connections).
- Rationale: INFO level is required so lines appear with the default
  `LOG_LEVEL_INFO` in System → Log and serial. Logging once per completed or
  rejected connection cycle matches the operator's packet definition and avoids
  multi-line noise per session. Alternative: DEBUG level would be invisible by
  default and fail the "must log" requirement.

## Risks / Trade-offs

- [Log ring pressure / CPU when enabled] → Default false per Extender; one bounded
  INFO line per connection cycle, max 256-byte payload (readable text when
  convertible, otherwise hex), no unbounded buffers; operators enable only the
  peer under diagnosis and can disable after.
- [Secret leakage through pairing logs] → Redact shared-secret fields explicitly
  and add verification that secret bytes never appear in captured log output.
- [Live WS clobbering an unsaved checkbox] → Dirty flag in dialog; live refresh
  skips checkbox overwrite and merges only stored baseline; add browser verification.
- [Main cannot attribute rejects to a peer] → Attribute by source IP for rejected
  inbound and by MAC/router id for jobs; unknown/unattributed packets produce no
  per-peer line as specified. A peer whose IP changed may miss reject attribution
  until re-pair/refresh, while its accepted exchanges still attribute by MAC after
  AEAD open.
- [Extender value drift while offline] → Main persists authoritative value and
  queues `variable` (allowed to offline peers) plus hello/reconnect/pairing pushes;
  Extender persists its local effective value for its own reboot.
- [Pairing logging moving secret-free] → Only log non-secret identity fields and a
  redaction marker; keep AEAD sealing/opening and pairing bytes unchanged.

## Migration Plan

- No data migration: existing `interconnect.json` files and exports without
  `logTraffic` load it as false. Old firmware ignores the extra JSON field and the
  unknown `logTraffic` variable, so mixed-version pairing/exchange keeps working;
  the new logging takes effect after both sides run the new host build.
- Build both host envs (`esp32-s3-host`, `esp32-p4-host`) and verify slave sources
  are untouched. Host build is bumped to `S3-5.1.15` / `P4-5.1.15`; slave stays
  `5.0.41`.
- Rollback: flashing the previous host firmware returns to no traffic logging;
  persisted `logTraffic` fields are ignored by the old firmware and default to
  false if re-imported later.
