# Tasks

## 1. History ingest gate and mode

- [x] 1.1 After history restore from LittleFS/SD, compute newest sample floor across all series and store it on `HistoryStore`; verify empty restore leaves floor unset (unit test or log assertion).
- [x] 1.2 Implement ingest state (`suspended: no date` / `suspended: wrong date` / `active`) combining trustworthy clock + floor; gate all `note*` append paths; verify suspended modes never increase `valuesStored`.
- [x] 1.3 Expose `historyIngestMode` (exact key) on gateway `/api/status`; verify JSON matches store mode after boot and after forced clock changes in a host build or unit harness.

## 2. RTC and NTP trust (S3 + P4)

- [x] 2.1 Shared host time helper: detect trustworthy clock (SNTP sync completed and/or retained sane RTC after soft reboot); verify cold boot without sync stays untrusted.
- [x] 2.2 Wire S3 and P4 NTP start/sync notification so completed sync updates system time and re-evaluates history ingest; verify mode can become `active` after sync when not behind floor.
- [x] 2.3 Confirm both `esp32-s3-host` and `esp32-p4-host` link the helper (no SoC-only omission); verify compile of both envs.

## 3. Date and Time System tab and APIs

- [x] 3.1 Add System → **Date and Time** tab (order: … Hardware, Date and Time, Internal DB); move Time zone UI off Hardware; verify Main admin can edit TZ anytime and Hardware no longer shows it.
- [x] 3.2 Manual date/time UI + `POST` API enabled only when NTP not accessible (`SNTP` not completed); reject when NTP completed; verify 4xx when synced and success when not.
- [x] 3.3 Repeater: Time zone read-only / Main-owned as today on the new tab; verify Repeater cannot POST an independent offset.
- [x] 3.4 Keep `timeZoneUtcOffsetMin` in settings export/restore; verify export still includes the key after the UI move.

## 4. Status UI parity

- [x] 4.1 Operator Status Internal database: show ingest mode from `historyIngestMode`; verify all three strings render.
- [x] 4.2 Simple-user Status: same mode row/binding; verify `user.html` matches operator behavior for the mode field.

## 5. Integration check

- [x] 5.1 Boot with restored history newer than unset clock → mode `suspended: no date` or `wrong date` as applicable and no new samples until clock clears floor; verify via status + valuesStored.
- [x] 5.2 Host version **5.0.112** after apply host edits (propose started at 5.0.110); slave untouched; verify `Defines.h`.

## Workflow follow-up

- Archive the change after apply and review.
- Full S3 lab pass remains a separate human test track from P4+C6.
