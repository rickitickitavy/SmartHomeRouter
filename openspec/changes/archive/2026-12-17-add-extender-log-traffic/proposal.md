# Proposal

## Why

Operators troubleshooting a Main router and its paired Extenders have no packet-level
view of their interconnect traffic. Accepted exchanges are mostly silent and rejected
attempts (bad handshake, AEAD failure, wrong version, oversize payload, offline peer,
queue full, malformed payload) leave little or no trace. Debugging currently requires
serial access or noisy global logging for every peer. Operators need a per-Extender
opt-in traffic log controlled from Main that captures both directions, including
rejected packets, so each peer can be diagnosed independently without changing
existing interconnect behavior.

## What Changes

- **Per-Extender `LOG TRAFFIC` setting.** Each paired-Extender entity on Main stores
  its own boolean `LOG TRAFFIC` setting, default **false**. Main is the sole writer;
  the setting is persisted with the peer, exposed in interconnect status/live
  updates, included in interconnect export/import and global settings
  export/restore, and preserved across same-identity re-pair/re-pair-with-new.
- **Main-to-Extender management.** Saving the setting on Main pushes it to that
  Extender only through the existing `variable` exchange (`logTraffic=0|1`). The
  same per-Extender value is pushed again on Extender boot hello, Main
  boot/reconnect, and re-pair. The Extender applies and persists its effective value
  (default false) with the existing change-gated behavior, and Main ignores inbound
  `logTraffic` variable pushes so peers cannot overwrite Main-owned values.
- **Paired-Extender UI.** On Main, the paired routers table gets a **Log traffic**
  column and the paired-router dialog gets an editable, left-aligned, square-only
  **LOG TRAFFIC** checkbox with Save. Unsaved checkbox edits survive live table
  updates and prompt before closing; Save persists through the interconnect API.
  English/Russian UI strings and Maintenance export/restore hints are updated.
- **Bidirectional traffic logging when enabled.** When the flag is true for a
  Main–Extender pair, both Main (for that Extender's traffic) and that Extender (for
  its Main traffic) write an INFO-level log line for every interconnect packet sent
  or received, including handshake/pairing/identity traffic, every universal
  exchange type, and all rejected/failed attempts. Lines include direction, peer
  identity, protocol/exchange type, length, payload bytes (or bounded rejected
  header/prefix), and `ok` or `rejected` with a reason. Pairing/AEAD secret material
  is never logged. When the flag is false, no new traffic lines are emitted.
- **Firmware version.** Host build bumps to `S3-5.1.15` and `P4-5.1.15`. Slave
  version stays `5.0.41` because no slave source changes.

Explicitly not in this change:

- Changing the interconnect wire protocol, exchange types, AEAD framing, queue
  depth, pairing flow, or accept/reject behavior.
- Extender-side editing of `LOG TRAFFIC` (Main manages it) or adding traffic-log
  controls to the simple-user console.
- Persisted log storage beyond the existing host log ring / serial output.

## Capabilities

### New Capabilities

- None.

### Modified Capabilities

- `router-interconnect`: Adds the Main-owned per-Extender `LOG TRAFFIC` setting,
  its persistence/export/import/restore and Main→Extender variable synchronization,
  and the enabled-only bidirectional traffic logging of accepted and rejected
  interconnect packets on both peers.
- `web-console`: Adds the paired-Extenders table column, the editable `LOG TRAFFIC`
  control and save/dirty-guard behavior in the paired-router dialog, translation
  entries, and updated Maintenance export/restore copy.

## Impact

- **Shared firmware**: `include/InterconnectStore.h` / `src/InterconnectStore.cpp`
  (peer and Extender effective flag, status/export/import JSON, defaults,
  preservation across re-pair); `include/RouterInterconnect.h` /
  `src/RouterInterconnect.cpp` (targeted variable push, per-peer logging gate,
  traffic logging on all send/receive/reject paths, secret redaction).
- **Host firmware**: `src/idf_host/HostInterconnectMain.cpp` (apply `logTraffic`
  variable on Extender, ignore on Main, change-gated) and
  `src/idf_host/HostProductApi.cpp` (admin-only Main action to set peer
  `logTraffic`, targeted push, live broadcast). Legacy Arduino host parity files
  (`src/main.cpp`, `src/WebConsole.cpp`) receive the matching hooks where present;
  `src/idf_host/HostFullRestore.cpp` / export paths keep working through the shared
  store JSON.
- **Web UI**: `data/index.html` (paired routers table column, paired-router dialog
  checkbox + Save + unsaved-change guard, translations, Maintenance hint copy).
  Shared styles only if needed; `data/user.html` is unchanged because interconnection
  management is admin/operator-only.
- **API/JSON**: `GET /api/interconnect` peer objects and `/ws/interconnect`
  live payload include `logTraffic`; `POST /api/interconnect` accepts the new
  peer-setting action; interconnect export/import and global export/restore round-trip
  the property. Existing files without the field default to false.
- **Build/config**: no `platformio.ini` or `sdkconfig*` changes; no fragile-zone
  source is touched. Host version bump in `include/Defines.h` only; slave untouched.
