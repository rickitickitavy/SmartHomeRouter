# Proposal

## Why

Boot restore of history from SD (and LittleFS) still allocates one contiguous PSRAM buffer equal to the entire `snapshot.bin` size, then copies it into the already-allocated history slab. Lab log shows `History readSnapshotFile: SD alloc failed len=11908678` (~11.4 MiB) after the slab is up, so restore discards and history starts empty even though a valid keep-file sits on SD.

The same second-copy class fails Maintenance Full backup: after SD remount/unmount for the backup session, `exportSnapshotToHeap` → `buildSnapshot` logs `buffer alloc failed for 8799814 B (8594 KiB)` while free SPIRAM is only ~6.6 MiB (`spiram=6619980`), so Include historical data cannot pack `history/snapshot.bin`. Persist already prefers `writeSnapshotStreaming()` but still falls back to the same buffered `buildSnapshot` path; large stores must succeed without needing that second contiguous allocation.

## What Changes

- Restore history snapshots by **streaming from the file into the existing PSRAM slab** (header + CRC + series/pages), without allocating a second full-size buffer for large files.
- Keep existing buffered `applySnapshot(bytes, len)` for heap import / small-path / unit-test compatibility; boot restore MUST prefer streaming.
- Apply the same streaming restore for **SD and LittleFS** active snapshot paths (same OOM class when the file is large).
- Make **Full backup** include historical data by streaming snapshot bytes into the ZIP member from the live slab (or a durable file) with only bounded working buffers — MUST NOT require a second contiguous allocation the size of the entire snapshot (PSRAM or DRAM).
- Make large **persist** (periodic / pre-reboot flush) succeed via streaming without depending on buffered `buildSnapshot` as the success path when a second full copy cannot be allocated.
- Preserve existing product rules: CRC validation before trusting the store; keep-file / delete-after-restore semantics unchanged; shrink rules unchanged; restore/persist/backup failure reason logs remain.
- Host firmware build bump to `5.0.134` (propose); slave unchanged.

## Lab evidence (failed Full backup)

```text
2026-12-09 20:15:32 [host] INFO: SD remount for session
2026-12-09 20:15:32 [host] INFO: SD mounted capacityMb=14910 freeMb=14902
2026-12-09 20:15:32 [host] INFO: SD unmounted (mount RAM released)
2026-12-09 20:15:34 [host] INFO: History buildSnapshot: series=55 packedPages=2120 total=8799814 B (8594 KiB) spiramFree=6618376
2026-12-09 20:15:34 [host] WARNING: History buildSnapshot: buffer alloc failed for 8799814 B (spiram=6619980 heap=6835831)
```

## Capabilities

### New Capabilities
<!-- none -->

### Modified Capabilities
- `historical-data`: Require streaming (or equivalently bounded-buffer) restore from the durable snapshot file, and streaming / bounded-buffer packing of history into Full backup (and reliable streaming persist), so neither boot nor Full backup / large persist needs a second contiguous allocation the size of the snapshot.

## Impact

- Code: `HistoryStore` restore path (`readSnapshotFile` / `restoreSnapshot` / new streaming apply), persist streaming reliability, Full backup history member (`exportSnapshotToHeap` / `FullBackup` session), P4 SD remount session around restore/backup, LittleFS open path.
- Boot: successful restore of large SD keep-files after slab `begin`.
- Maintenance Full backup: large Include historical data succeeds without `buildSnapshot` full-buffer OOM.
- Persist: large SD/LittleFS snapshot writes succeed via streaming without buffered full-file success dependency.
- APIs / Status / settings export-import: unchanged contracts; heap import may keep buffered apply; Full restore history import stays as today unless it already shares helpers.
- No slave / SPI / fragile-zone involvement.
