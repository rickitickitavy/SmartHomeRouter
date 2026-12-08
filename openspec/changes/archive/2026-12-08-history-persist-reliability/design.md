# Design

## Context

`HistoryStore` keeps the live series/page slab in PSRAM and persists with `persistSnapshot()` → streaming write (preferred) or `buildSnapshot` + `writeSnapshotFile` (buffered fallback) to LittleFS and/or SD (3-step commit on SD). Boot uses `restoreSnapshot` → `readSnapshotFile` → `applySnapshot`. Periodic SD/flash backups run from `HistoryStore::loop()` on the same host as live `note*` ingest. Today:

- Restore/apply has sparse logging; many `return false` / `continue` paths are silent (magic/CRC/size, series skip for slab room, entry alloc fail).
- `applySnapshot` clears existing series first, then rebuilds; it returns `true` after the loop even when many series were skipped.
- Persist-OFF LittleFS still **delete-after-restore**; a “successful” empty/partial apply can remove the only durable file.
- No quiesce lock: `note*` can mutate pages while streaming/building a snapshot → torn durable image and hard-to-diagnose “everything gone” after reboot.
- Large stores stress SPIRAM for a second full buffer in the buffered path; streaming exists but still races with appends.

Host propose bump: **5.0.113**. Slave/Zigbee non-goals.

## Goals / Non-Goals

**Goals:**
- Operator-visible restore progress: totals + per-series pages/values/start/last in System log; detailed error logs on every reject/skip.
- Document and fix loss paths grounded in current code (not invented causes).
- Quiesce ingest for the whole persist attempt so flash/SD snapshots are consistent.

**Non-Goals:**
- Full async ingest queue + dedicated drain task (rejected for this change; see Decisions).
- Guaranteeing zero dropped samples during multi-minute SD mount/write.
- UI/Status redesign of Internal DB (optional later).
- Changing snapshot binary format.
- Slave changes.

## Decisions

1. **Quiesce via persist flag / lock, not a PSRAM ingest queue**  
   - Set a store-owned `persistQuiesced` (or equivalent) for the duration of `persistSnapshot` (including streaming + buffered fallback). Fold into `ingestAllowsAppend` so all `note*` paths skip. Clear in a scoped guard even on failure.  
   - **Why not the user’s queue idea (yet):** a queue needs capacity policy under burst, string copies, another task/core, and still must pause the drain during save—same critical section, more moving parts and RAM. Deadband already drops many live updates; skipping during a bounded persist is acceptable. Revisit a bounded queue only if operators prove critical samples are lost during long SD writes.  
   - Alternatives considered: mutex around every page mutate (heavier; same effect if held for whole persist); copy-on-write slab (out of scope).

2. **Restore logging shape**  
   - One summary line after apply (series restored/attempted, pages, values, min start / max last as human-readable local or epoch2010→UTC text matching existing log style).  
   - One line per restored series: IEEE hex, kind/channel/cluster/attr as already identifiable, pages, values, start, last. Cap verbosity only if a hard log-rate limit is proven; default is full detail for operator diagnosis of “huge” DBs.  
   - Every failure path: warning/error with reason tag + decisive numbers.

3. **Loss-path audit (code-backed; fixes in apply)**  
   Confirmed or strongly evidenced in current sources (not claimed as the sole field root cause without device logs):

   | Path | What code does | Planned fix |
   |------|----------------|-------------|
   | Concurrent append during persist | No lock between `note*` and stream/build | Quiesce ingest (Decision 1) |
   | Silent CRC/header/size reject | `applySnapshot` returns false with little/no log | Explicit error logs |
   | Series skipped (slab/entry/alloc) | `continue` without log; still may return true | Log skip; track incomplete; see delete rule |
   | Delete-after-restore after weak “success” | `restoreSnapshot` deletes LittleFS when persist off and `applySnapshot` returned true | Treat validation failure as failed restore; do not delete; define coherent-success for partial shrink |
   | Buffered `buildSnapshot` OOM on huge store | Alloc fail → persist fail; streaming tried first | Keep streaming-first; log both failures clearly; quiesce still required |
   | Capacity shrink / entry shrink | Drops oldest by design | Log shrink amounts; not a bug if intentional |
   | Persist OFF + reboot without flush | Empty after boot by design | Out of scope product change; logging only |
   | SD step failures | Existing step logs | Ensure restore/apply gaps match that detail level |

4. **Status ingest mode**  
   Do **not** add a fourth Status string for persist quiesce in this change. Skips during save are transient; clock modes stay as today.

5. **Dual host**  
   Shared `HistoryStore` behavior for S3 flash persist and P4 SD persist; both compile paths get the same quiesce + logging.

## Risks / Trade-offs

- **[Risk]** Long SD write holds quiesce → missed historized changes. → **Mitigation:** accept skip; prefer streaming; log persist duration; queue deferred if proven.  
- **[Risk]** Per-series log spam on huge series counts. → **Mitigation:** structured short lines; if ring overflow becomes an issue, add a summary-only fallback behind evidence.  
- **[Trade-off]** Rejecting the full queue keeps apply smaller and safer for fragile flash/SD paths.  
- **[Risk]** Changing when delete-after-restore runs could leave stale files. → **Mitigation:** delete only on coherent successful apply; keep persist-ON keep-file rules unchanged.

## Migration Plan

- Ship host **5.0.113**; no snapshot format migration.  
- Existing durable files load as today with better logs and safer delete rules.  
- Operators diagnose loss via System → Log after reboot/restore.

## Open Questions

- None blocking propose: queue vs pause decided (pause). If apply finds a new loss path beyond the table, extend design/tasks rather than silently narrowing scope.
