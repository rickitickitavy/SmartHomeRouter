# Design

## Context

See proposal.md — Why. Two lab failures, same structural class (second contiguous copy ≈ snapshot size while the live slab already holds the data):

1. **Boot restore:** after `HistoryStore::begin` allocates the PSRAM slab, `restoreSnapshot` → `readSnapshotFile` does `heap_caps_malloc(len)` for the entire SD `snapshot.bin` (`len≈11908678`), fails, and boot logs “no usable snapshot” while the keep-file remains.
2. **Full backup:** Maintenance Full backup with Include historical data calls `exportSnapshotToHeap` → `buildSnapshot`, which logs `buffer alloc failed for 8799814 B` while free SPIRAM is ~6.6 MiB (`spiram≈6619980`). Persist already prefers `writeSnapshotStreaming()` for durable flush, but Full backup still builds a full in-heap/PSRAM snapshot buffer, and persist still falls back to the same buffered `buildSnapshot` when streaming fails.

Snapshot layout (unchanged): `SnapshotFileHeader` + `seriesCount × (SnapshotSeriesHeader + entrySize)` + `packedPageCount × HISTORY_PAGE_BYTES`, with `payloadCrc` over the payload after the header.

## Goals / Non-Goals

**Goals:**
- Boot restore of large SD/LittleFS snapshots without a second full-file contiguous buffer.
- Full backup history member (`history/snapshot.bin`) without a second contiguous allocation the size of the entire snapshot (PSRAM or DRAM).
- Large persist (periodic / pre-reboot) succeeds via streaming; buffered `buildSnapshot` MUST NOT be required for success when a second full copy cannot be allocated.
- Preserve CRC/header validation, shrink/skip, keep-file vs delete-after-restore, and restore/persist/backup failure reason logging.
- Prefer streaming on boot restore and Full backup history packing; keep buffered `applySnapshot` / `buildSnapshot` for in-memory import / tests / small optional fallback.

**Non-Goals:**
- Changing snapshot format or CRC algorithm.
- Changing Maximum history size / entry-size product limits.
- Reworking Full restore upload absorb beyond what already shares helpers (restore-from-ZIP may keep today’s import path unless a shared stream helper falls out naturally).
- Slave / SPI / fragile zones.

## Decisions

1. **Streaming restore into the existing slab (mirror persist)**  
   Add a file-backed restore path that opens the active snapshot, reads the header, then streams series blocks and packed pages into the slab the same way `applySnapshot` does today, using only small/chunked working buffers (and existing per-series entry allocs / page slots).  
   **Why:** Matches the proven persist approach; file size may approach the slab size, so a second full copy is structurally wrong after `begin`.  
   **Alternatives:** (a) free slab, load file, rebuild slab — worse peak and more complex; (b) raise SPIRAM / lower max history — product dodge, not a fix; (c) mmap — not available on this FS stack.

2. **CRC before committing a coherent store**  
   Prefer a two-pass stream when the FS supports seek: pass 1 chunked CRC of payload; pass 2 apply. If seek is unreliable on a given backend, single-pass apply while updating CRC and wipe the store on mismatch before returning success (boot restore runs before operators query history).  
   **Why:** Current buffered path rejects CRC before mutating; two-pass preserves that; wipe-on-fail is acceptable if two-pass is impossible.  
   **Alternative:** Drop CRC on stream — rejected (corrupt keep-file must not look restored).

3. **Boot path preference**  
   `restoreSnapshot` tries streaming restore first; only if streaming is unavailable/fails for non-OOM reasons may it fall back to buffered `readSnapshotFile` + `applySnapshot` for small files. Full-file OOM on fallback keeps today’s detailed length log.  
   **Why:** Large files never take the doomed alloc path; small files / unit tests stay simple.

4. **Full backup history: stream encode, no second full snapshot buffer**  
   Replace Full backup’s `exportSnapshotToHeap` / `buildSnapshot` success path with a chunked producer that emits the same snapshot layout into the existing ZIP encoder work buffer (or writes a temp durable file then streams that file like bake members). Peak extra RAM stays bounded (maps/headers/chunks), not `totalLen` of the snapshot.  
   **Why:** Lab Full backup OOM is exactly `buildSnapshot` allocating `8799814` bytes after the slab is already resident; the ZIP path already streams the archive with a 4–8 KiB work buffer — history member source must match.  
   **Alternatives:** (a) persist to SD first then stream the file — OK if streaming persist is reliable and remount cost is acceptable; (b) keep `buildSnapshot` and hope for more free SPIRAM — rejected by lab numbers (`need ≈8.6 MiB`, `free ≈6.6 MiB`).

5. **Persist streaming is the large-store success path**  
   Keep `writeSnapshotStreaming()` as the primary persist path. Treat buffered `buildSnapshot` + `writeSnapshotFile` as optional small/legacy fallback only; large stores MUST succeed when streaming can write (temp → commit). If streaming fails for a fixable reason (short write, map alloc of bounded maps, backend mount), fix/log that reason — do not rely on a second full buffer to “save” large persist.  
   **Why:** Same OOM class as Full backup when streaming fails and fallback runs `buildSnapshot`.  
   **Alternative:** Remove buffered fallback entirely — allowed later; not required if large path never needs it.

6. **SD and LittleFS both (restore + persist)**  
   Same streaming apply/persist for whichever store `persistOnSd()` selects.  
   **Why:** LittleFS can hit the same class of failure when flash persist holds a large snapshot.

7. **Session mount lifecycle**  
   Keep remount → restore/backup work → size-cache update → unmount for SD; do not leave SD mounted after.  
   **Why:** Existing “unmount frees mount RAM” product rule (visible in the Full backup lab fragment).

## Risks / Trade-offs

- **[Risk] Seek missing or slow on SD_MMC** → Mitigation: implement chunked CRC without requiring random seeks beyond rewind-to-payload; fall back to single-pass+wipe if needed.  
- **[Risk] Streaming apply diverges from buffered apply** → Mitigation: share series/page placement helpers with `applySnapshot`; keep unit tests on buffered path; add a host-side fixture or unit test for streaming with a multi-page fixture file.  
- **[Risk] Full backup stream encode diverges from `buildSnapshot` bytes** → Mitigation: share the same series/page packing order and CRC rules as `writeSnapshotStreaming` / `buildSnapshot`; golden compare small fixture via buffered vs streamed bytes.  
- **[Risk] Longer boot restore / backup wall time** → Acceptable vs empty history / failed backup; optional progress log at series/page milestones.  
- **[Trade-off] Two-pass restore reads the file twice** → Prefer correctness over one pass; SD bandwidth is fine for ~10–20 MiB twice at boot.  
- **[Trade-off] Full backup may remount SD if using on-disk temp snapshot** → Prefer in-slab chunked encode into ZIP to avoid an extra persist; if temp-file route is chosen, reuse existing remount/unmount session rules.

## Migration Plan

- Forward-only firmware: no snapshot format migration.  
- After flash of host `5.0.134+`, next boot with an existing large SD keep-file should restore instead of logging `SD alloc failed`.  
- Full backup with Include historical data on a large live store should pack `history/snapshot.bin` instead of logging `buildSnapshot: buffer alloc failed`.  
- Large periodic/pre-reboot persist should complete via streaming without buffered OOM as the terminal failure.  
- If streaming restore fails validation, durable keep-file remains (existing failed-restore rule).

## Open Questions

None for planning; implementation chooses (a) two-pass vs single-pass+wipe restore based on File seek behavior measured on P4 SD_MMC / LittleFS during apply, and (b) in-slab chunked ZIP encode vs temp-file-then-stream for Full backup based on which reuses more of `writeSnapshotStreaming` with less peak RAM.
