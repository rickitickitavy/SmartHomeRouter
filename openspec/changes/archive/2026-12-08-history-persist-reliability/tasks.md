# Tasks

## 1. Restore and persist diagnostics

- [x] 1.1 Add structured restore summary logging (series/pages/values, overall start/last) after `applySnapshot` / restore completes empty or with data; verify in host log on a non-empty snapshot boot.
- [x] 1.2 Add per-series restore detail logs (identity, pages, values, start/last); verify multiple series appear distinctly.
- [x] 1.3 Instrument every restore/persist reject and series-skip path with a distinct reason and decisive fields (CRC, sizes, alloc, capacity); verify CRC-fail and a forced skip each produce a reason line.

## 2. Persist quiesce

- [x] 2.1 Add store-owned persist-quiesce flag (or equivalent) set for the full `persistSnapshot` attempt (streaming and buffered), cleared on all exit paths; fold into `ingestAllowsAppend` / `note*` so appends skip while set.
- [x] 2.2 Verify a live value change during an in-progress SD or flash persist does not increase `valuesStored`, and that appends resume after persist finishes (success and failure cases).

## 3. Loss-path hardening

- [x] 3.1 Make `applySnapshot` / `restoreSnapshot` success criteria coherent: validation failures before replace do not report success; incomplete apply that never yields a coherent store does not trigger LittleFS delete-after-restore; verify failed CRC keeps keep-after-restore files and does not delete under delete-after-restore as “success”.
- [x] 3.2 Walk remaining design loss-path table (buffered OOM after streaming fail, shrink drops, persist-OFF empty reboot) and either fix product bugs or leave intentional behavior with clear logs; record outcomes in task notes / code comments only where behavior stays intentional.
- [x] 3.3 Compile `esp32-s3-host` and `esp32-p4-host`; confirm host version **5.0.114** and slave untouched.

## Workflow follow-up

- Archive after apply and review.
- Optional lab: large-history reboot with System log capture on P4+C6 (and S3 when available).
