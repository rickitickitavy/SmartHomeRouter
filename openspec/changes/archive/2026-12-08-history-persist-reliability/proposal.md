# Proposal

## Why

When the internal history store holds a large number of samples, operators often see the whole dataset gone after reboot, with almost no log trail of what was loaded, skipped, or failed. Concurrent appends during flash/SD snapshot writes can also leave durable files inconsistent. We need visible restore diagnostics, a concrete audit of loss paths, and a quiesced persist so snapshots are coherent.

## What Changes

- Emit structured host logs for history restore/load: overall counts plus per-series (device) pages, values, earliest and latest sample times; log detailed failure reasons on every reject/skip path (CRC, size, alloc, capacity shrink, series dropped, etc.).
- Audit and fix host history loss paths that discard or fail to restore large snapshots (silent `applySnapshot` continues, alloc failures, delete-after-restore interactions, persist failures, concurrent mutation during write). Document confirmed causes in design; implement durable fixes for those that are product bugs.
- Quiesce history ingest while writing a snapshot to flash or SD (and while building/streaming the snapshot) so the durable image cannot race with live appends. Prefer a pause/lock over a full async ingest queue for this change; samples during the short persist window are skipped under the existing ingest gate (no separate unbounded queue service).
- Host firmware version build bump to **5.0.113** at propose (S3-/P4- prefixes). Slave unchanged.

## Capabilities

### New Capabilities

_(none)_

### Modified Capabilities

- `historical-data`: restore/load observability; persist must quiesce ingest; harden loss paths for large stores.

## Impact

- Code: `HistoryStore` (`applySnapshot` / `restoreSnapshot` / `persistSnapshot` / streaming and buffered writers / `note*` gate), host boot restore and periodic SD/flash backup loops, possibly reboot flush paths.
- Observability: host logger (System → Log); no required Status/UI change in this change unless a loss-path fix surfaces a status field (not planned).
- Non-goals: slave/Zigbee; rewriting page format; guaranteed zero sample loss across multi-minute SD writes via a large PSRAM queue; changing delete-after-restore product rules except where they cause silent total loss bugs.
