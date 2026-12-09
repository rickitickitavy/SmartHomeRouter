# Tasks

## 1. Streaming restore core

- [x] 1.1 Add a HistoryStore streaming restore that opens the active snapshot file (SD when `persistOnSd()`, else LittleFS), reads/validates `SnapshotFileHeader`, verifies payload CRC with a bounded chunked buffer (two-pass seek preferred), then streams series headers/entries and packed pages into the existing slab using the same shrink/skip placement rules as `applySnapshot` — verify by code review that no `malloc`/`heap_caps_malloc` of the full file length exists on this path, and by a unit or host fixture that a multi-page snapshot restores with only small working buffers
- [x] 1.2 Wire `restoreSnapshot` to prefer streaming restore; keep buffered `readSnapshotFile` + `applySnapshot` only as fallback / heap-import; on buffered full-file alloc failure keep logging `len` (and SPIRAM/heap free when practical) — verify boot path calls streaming first and that `importSnapshotFromHeap` still uses buffered apply
- [x] 1.3 Preserve SD remount → restore → snapshot size cache → unmount and LittleFS open/close; preserve keep-file vs delete-after-restore and “failed restore does not successful-delete durable keep-file” — verify by code path audit against existing restore logging branches

## 2. Streaming persist reliability

- [x] 2.1 Ensure large `persistSnapshot` succeeds via `writeSnapshotStreaming` (or equivalent bounded path) without requiring buffered `buildSnapshot` for success when a second full contiguous snapshot allocation cannot be obtained — verify by code review that the large-store success path does not depend on full-buffer `buildSnapshot`, and that streaming failure logs a distinct reason (not only buffered OOM)
- [x] 2.2 Keep buffered `buildSnapshot` + `writeSnapshotFile` only as optional small/legacy fallback; on buffered alloc failure keep logging needed length and SPIRAM/heap free (today’s `buffer alloc failed for N B` shape) — verify fallback is not taken for the lab-size store when streaming works

## 3. Full backup history member streaming

- [x] 3.1 Replace Full backup’s history success path (`exportSnapshotToHeap` / `buildSnapshot` full buffer) with chunked encode from the live slab into the ZIP member (or temp durable file then stream like bake members), using only bounded working buffers — verify by code review that packing `history/snapshot.bin` does not allocate a contiguous buffer of the full snapshot length, and by a host fixture or golden compare that streamed bytes match small buffered `buildSnapshot` layout/CRC
- [ ] 3.2 On Include historical data with a large live store (lab class: ~8.6 MiB need / ~6.6 MiB free SPIRAM), Full backup completes with a history member instead of terminating on `buildSnapshot: buffer alloc failed` — verify on-device or with a stress fixture that free SPIRAM after slab begin is below snapshot total and backup still packs history

## 4. Logging and host build

- [x] 4.1 Ensure streaming reject reasons (magic/version, truncated layout, CRC, short read) and restore summary/per-series logs still fire; confirm host `FIRMWARE_VERSION_HOST` is at least `5.0.134` after implement bump if apply edits host sources again — verify `openspec validate --strict` for this change still passes and a host build unit that includes `HistoryStore.cpp` / Full backup compiles
- [x] 4.2 Stop slave console spam from unconditional `Status read dropped ep=…` warnings; keep give-up release behavior; log that line only when the device has debug enabled (same gate as status-read timeout) — verify by code review and slave build; `FIRMWARE_VERSION_SLAVE` bumped for this edit
- [x] 4.3 Quiesce history ingest during Full backup history encode (`beginExportSnapshotFile` / `writeSnapshotStreaming`), same as `persistSnapshot`; resume after encode so ZIP file streaming need not stay quiesced — verify by code review that `persistQuiesced` is set around the encode and cleared before return; host build bump

## 5. Integration check

- [x] 5.1 Host build for P4 (and S3 if LittleFS / Full backup path touched) succeeds with streaming restore, streaming persist, and streaming Full backup history linked — verify `pio run` for the touched host env(s) succeeds
- [ ] 5.2 Manual / lab: boot with a large SD keep-file that previously logged `SD alloc failed len=…` and confirm restore succeeds (summary log, history queries non-empty) without that alloc warning — verify on-device log and a history chart or API sample after boot
- [ ] 5.3 Manual / lab: Full backup with Include historical data on the store that logged `buildSnapshot: buffer alloc failed for 8799814 B` completes and the ZIP contains `history/snapshot.bin` — verify download + Full restore history import or unzip inspect

## Workflow follow-up

- After apply and lab check: `/opsx-sync` then `/opsx-archive` for `history-restore-stream`
- Commit including `plan.txt` when changed; never commit `dependencies.lock`
