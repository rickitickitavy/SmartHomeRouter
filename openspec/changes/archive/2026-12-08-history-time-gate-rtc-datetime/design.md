# Design

## Context

See proposal.md — Why. Observed host code: `HistoryStore::note*` already calls `clockIsSane` (`unix >= 1700000000`) then stamps `unixToEpoch2010(time(nullptr))`. That fixed floor does not compare against restored history’s newest sample, so a “sane” but still-wrong clock can append behind or across the index. Status **Internal database** has no ingest-mode row. Time zone lives under System → Hardware; NTP is started from `HostWifiS3` / `HostWifiP4` via `esp_sntp_*`. ESP-IDF default timekeeping uses RTC + high-resolution timer and can retain time across soft reset (not power-on). Both S3 and P4 hosts must get the same product semantics.

## Goals / Non-Goals

**Goals:**
- Single host-side gate for all history append paths (float/int/bool/string and any seed-that-appends paths — seed-from-history already must not append).
- Boot: after restore from LittleFS and/or SD, compute max last sample epoch across series; refuse appends while `now < floor`.
- Expose ingest mode on `/api/status` for Status UI (operator + simple-user).
- Prefer retained RTC after soft reboot; on NTP sync, ensure system time updates (SNTP already uses `settimeofday` in IDF — verify callback / sync status for “NTP accessible”).
- System → Date and Time tab: move time zone UI; manual set only when NTP not accessible; time zone always editable on Main.

**Non-Goals:**
- Slave / Zigbee changes.
- Rewriting history page format or chart APIs.
- Guaranteeing accurate time across cold power-loss without NTP/manual set.
- Changing Repeater Main-owned time zone push model beyond moving the UI surface.

## Decisions

1. **Trust + floor as one ingest state machine**  
   States: `suspended: no date` → `suspended: wrong date` → `active`.  
   - No trustworthy source → no date.  
   - Trustworthy but `now < restoredMax` → wrong date.  
   - Else → active.  
   Alternatives considered: keep only `clockIsSane` — rejected (user requires restored-history floor).

2. **Trustworthy sources**  
   - NTP sync reported by SNTP (`esp_sntp_get_sync_status` / sync notification).  
   - Retained RTC/system time after soft reboot if it passes a sanity floor **and** is not behind restored max (same gate).  
   - Manual set via Date and Time API when NTP inaccessible.  
   Alternatives: NVS epoch stash — optional later; RTC retain is enough for update/reboot per Espressif docs.

3. **Restored floor**  
   After `restoreSnapshot` (flash and/or SD path already chosen), scan all series headers/`lastDate` (and page records as needed) for the maximum epoch2010; convert once to Unix for comparisons. Persist the floor in `HistoryStore` until next restore/wipe. Empty store → floor unset.

4. **NTP accessible**  
   “Accessible” for enabling manual set = SNTP has successfully synced at least once this boot **or** sync status is in-progress with connectivity — product rule: **manual set enabled only when NTP is not accessible**. Design choice: enable manual set when sync status is not `SNTP_SYNC_STATUS_COMPLETED` (and optionally when STA has no IP). Document in tasks; do not allow manual set to fight an active completed NTP sync.

5. **UI / API**  
   - New System tab `date-time` between Hardware and Internal DB.  
   - Move `#timeZoneUtcOffsetMin` markup/JS into that panel; keep `timeZoneUtcOffsetMin` on `/api/hardware` (or shared save) for export/restore compatibility.  
   - Manual clock: `POST /api/datetime` (or hardware sibling) with local/UTC fields; reject with 4xx when NTP completed.  
   - Status key e.g. `historyIngestMode` string enum. Sync operator `index.html` and simple-user `user.html` Status rows.

6. **Dual host**  
   Implement shared helper used by S3 and P4 Wi-Fi NTP start and by HistoryStore gate; no S3-only or P4-only product split.

## Risks / Trade-offs

- **[Risk]** Long NTP outage + empty RTC after power loss → history stays suspended (no new samples). → **Mitigation**: Date and Time manual set when NTP inaccessible; Status mode makes this visible.  
- **[Risk]** Manual set with wrong future/past still behind restored floor → still `wrong date`. → **Mitigation**: by design; operator must set clock ≥ floor.  
- **[Risk]** Defining “NTP accessible” too loosely blocks manual recovery. → **Mitigation**: tie to sync-completed; document STA-down as inaccessible.  
- **[Trade-off]** Soft-reboot RTC may drift; NTP corrects when available.

## Migration Plan

- Ship host **5.0.110**; no history file format change.  
- Existing snapshots load as today; floor computed at restore.  
- Operators see new Status mode and Date and Time tab after flash.  
- No rollback of data required; disabling gate would only restore prior weaker `clockIsSane` behavior (not planned).

## Open Questions

- Exact JSON field names for manual datetime payload (local wall vs Unix) — settle at apply against existing Status `routerDateTime` formatting (`dd-MM-yyyy HH:mm:ss`).  
- Whether Repeater shows Date and Time tab at all or only read-only offset — default: show tab with read-only TZ + same NTP/manual rules if admin can open System on Repeater.
