# Tasks

## 1. Forensics core module

- [x] 1.1 Add `include/HostCrashForensics.h` + `src/idf_host/HostCrashForensics.cpp`: versioned, checksummed `RTC_NOINIT_ATTR` record (header, last-known uptime, 64-entry breadcrumb ring, 8 stall episodes, onset phase window) with `hostForensicsEarlyInit`, `hostForensicsReportBoot`, `hostForensicsMark(code, arg)`, `hostForensicsNoteUptime`.
- [x] 1.2 Add the breadcrumb code enum plus a human-readable name table used only by the boot report (names never printed on the recording path).
- [x] 1.3 Register the new source in `src/CMakeLists.txt` `HOST_IDF_SRCS` for both host builds; keep the slave build untouched.
- [x] 1.4 Validate/clamp every retained read on boot (magic, version, checksum, index bounds) so corrupt RTC contents can never crash or mis-report.

## 2. CPU1 liveness recorder

- [x] 2.1 Add the CPU1-pinned heartbeat task (10 ms cadence, high priority, ~1 KiB stack) publishing a monotonic counter in internal RAM; log once and disable stall recording if creation fails.
- [x] 2.2 Add the CPU0-pinned monitor task (25 ms sampling, 120 ms threshold) that opens, updates, and closes stall episodes in retained memory, caps episodes at 8, and never logs while a stall is in progress.
- [x] 2.3 Persist last-known uptime from the monitor (≤5 s cadence) into the retained record so the next boot can report how long the previous boot lasted.
- [x] 2.4 Start both tasks from `app_main` after services begin; keep total added task memory under ~4 KiB.

## 3. Boot report wiring

- [x] 3.1 Call `hostForensicsEarlyInit()` as the first statement of `app_main` (before slave reset and filesystem bring-up) and `hostForensicsReportBoot()` once logging/product init is ready.
- [x] 3.2 Boot report: reset cause (name + raw per-core ROM reasons), previous uptime, stall count/worst gap, the most recent episodes with onset breadcrumbs, and the retained-record validity state; no stale values after power-on.
- [x] 3.3 Print the interrupt inventory once per boot (`esp_intr_dump` to stdout) behind a process-wide already-printed guard; confirm it does not repeat on re-initialisation.
- [x] 3.4 Verify log volume on a normal boot stays within the proposal's budget (a few lines + one inventory block) and that the `/api/log` ring is not measurably displaced.

## 4. Breadcrumb call sites

- [x] 4.1 Mark history snapshot persist and restore start/end in `HistoryStore` (no refactor, one call at each entry/exit).
- [x] 4.2 Mark SD mount, unmount, remount, and transaction start/end in `SdCardStorage` / `SdMmcArduino`.
- [x] 4.3 Mark full-backup start/end in `FullBackup`, camera fetch start/end in `CameraStore`, broker pump start/end in `include/idf_compat/PicoMQTT.h`, and Zigbee status collect in `HostMqttProduct`.
- [x] 4.4 Confirm the frozen zones are untouched: no breadcrumb call inside `src/idf_host/HostServices.cpp` (SMTP worker), `src/idf_host/HostFirmwareUpload.cpp`, `FirmwareOta` slave paths, or any SPI begin/chunk/end code.

## 5. Crash dump retention and retrieval

- [x] 5.1 Read dump availability and size from the coredump partition metadata (`esp_core_dump_image_get`) on demand; never erase or consume the partition during boot, and keep boot logging free of warnings when absent.
- [x] 5.2 Add `GET /api/diagnostics/coredump`: operator-only, `application/octet-stream` attachment named with the firmware version, streamed from the partition in bounded chunks; `404` when no dump, `403` without an operator session.
- [x] 5.3 Extend the existing status payload with a `diagnostics` object (reset cause, raw reasons, last uptime, stall count, worst gap, recent episodes, coredump presence/size); keep every existing field and shape unchanged.
- [ ] 5.4 Verify the dump survives repeated reboots and that a downloaded dump decodes against the matching `firmware.elf` with the IDF coredump tool.

## 6. Operator surface (Maintenance)

- [x] 6.1 Add the read-only **Last restart** block to System → Maintenance in `data/index.html` (reset label, previous uptime, stall episodes with gap + onset phase), `isAdmin` only, hidden for other roles.
- [x] 6.2 Add a compact **Download crash dump** control with size, shown only when a dump exists, content-width (not full-width), with inline error handling on failure and no deletion of the dump.
- [x] 6.3 Keep `data/user.html` untouched (no Maintenance diagnostics for simple users) and reuse existing CSS classes; add a class only if genuinely needed in `data/css/all.css`.
- [x] 6.4 Confirm both operator Status and simple-user Status keep rendering unchanged, and that no new settings control appears in Maintenance.

## 7. Verification

- [x] 7.1 Build both host environments (`pio run -e esp32-s3-host -e esp32-p4-host`) and the slave environment unchanged; fix warnings introduced by the new module.
- [ ] 7.2 Software-restart path: trigger a host restart and confirm the next boot reports the software reset cause and uptime.
- [ ] 7.3 Deliberate-stall path (test build only): add a temporary worst-case busy loop longer than 120 ms but shorter than 300 ms, confirm the episode is recorded and reported on the following boot, then remove the temporary loop.
- [ ] 7.4 Watchdog path: raise the load (20 MQTT clients at 2–3 s interval) until a watchdog reset occurs, then confirm the next boot names the reset cause, the stall episode, and the onset breadcrumb.
- [ ] 7.5 Overhead check: 24 h run with unchanged log rate, no stall lines in the log, no heap growth from the forensics layer, and retained area size unchanged.
- [x] 7.6 Settings export/restore round-trip: confirm the exported JSON is byte-identical in shape to before (no diagnostics setting added) and restore still succeeds.
- [x] 7.7 Update `docs/FRAGILE_ZONES.md` only if the diagnostics surface must be named as a new influence path; otherwise leave it unchanged. Do not lift or widen any freeze.
