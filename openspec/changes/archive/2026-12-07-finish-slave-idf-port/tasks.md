# Tasks

## 1. Single slave runtime source of truth

- [x] 1.1 Add a legacy banner at the top of `src/main.cpp` stating it is not linked by ESP-IDF host/slave images and that slave behavior must be edited only under `src/idf_slave/`.
- [x] 1.2 Under every `BOARD_ROLE_SLAVE` compile path in `src/main.cpp`, add `#error` (or equivalent) so that path cannot build as a second slave. Verify C6 still builds from `idf_slave` only.
- [x] 1.3 Bump `FIRMWARE_VERSION_HOST` and `FIRMWARE_VERSION_SLAVE` builds by 1 for this change (propose left host `5.0.80` / slave `5.0.16` if bumped during propose; apply bumps once when sources change).

## 2. Reboot / health policy (Arduino parity — goal objective)

- [x] 2.1 Restore Arduino-parity Ping health + Zigbee-lost (mark flag only; `loop` reboots). Keep IDF MAC storm → `slaveRestartUnlessFirmwareApplying` (skips while `isApplyingImage()`). Verified by reading `SlaveRuntime.cpp` handlers vs `main.cpp` slave.
- [x] 2.2 Confirm Ping health and Zigbee-lost paths match Arduino; no On/Off-only branches. Slave build `5.0.17`. `pio run -e esp32-c6-slave` SUCCESS.

## 3. Joined slave SPI OTA (fragile allow present; lab gate remains)

- [x] 3.1 Re-test joined slave update **after** flashing slave **`5.0.22`** (+ host **`5.0.85`** if joining both). Paste host log through success/fail and slave UART (`begin accepted` / `begin start` / `begin ready` / chunk progress / commit). Joined package ready: `firmware-joined-p4-c6-5.0.85-5.0.22.zip`. Gateway on LAN `192.168.4.248` reports `masterVersion=P4-5.0.75`, `slaveVersion=5.0.14`, `spiHealthy=true` (web `/update` needs admin session). USB ACM194=Humidity climate; ACM192 silent — not gateway UARTs. **Checked 2026-12-07: human confirmed P4 host + C6 slave lab OK; S3 host still needs full lab test.**
- [x] 3.2 Investigated Update shim vs Arduino:
  - Arduino `Update.begin` does **not** call `esp_ota_begin` (partition select only).
  - Arduino `write` sector-buffers to `SPI_FLASH_SEC_SIZE` before erase/program; host chunk reply timeout is **250 ms**.
  - Prior IDF shim: `esp_ota_begin(size)` bulk-erase before BEGIN ACK, and/or per-chunk `esp_ota_write` erase under that 250 ms window.
- [x] 3.3 Implemented under fragile allow (`slave-spi-ota` / `firmware-update-process`):
  - `include/idf_compat/Update.h`: begin = partition select; 4 KiB sector buffer; flush **armed** on write and drained by `Update.service()` from `FirmwareOta::pump()` (main loop) so `esp_ota_write`/erase stay off the SPI slave task when possible; first flush uses `OTA_WITH_SEQUENTIAL_WRITES`.
  - `InterChipSlave` BEGIN path calls `pumpSlaveBegin()` in the same SPI turn.
  - Static verifier `scripts/verify-slave-idf-port.py` PASS.
  - Versions in tree: host `5.0.85` / slave `5.0.22`. Removed bad `platform_packages` 15.2 pin (stay on platform 55 / toolchain 14.2). C6 `pio run -e esp32-c6-slave` SUCCESS with `5.0.22` in `firmware.bin`.

## 4. Parity verification checklist

- [x] 4.1 Checklist (session evidence):
  - [x] IDF C6 build SUCCESS through slave `5.0.21` / sector-buffer shim (`pio run -e esp32-c6-slave`)
  - [x] C6 rebuild after deferred-flush edit (`5.0.22`) — `pio run -e esp32-c6-slave` SUCCESS; `firmware.bin` contains `5.0.22` (toolchain 14.2; no 15.2 pin)
  - [x] Handler parity vs Arduino slave (settings/permit/rebind/sync/commands/setup) — diff audit
  - [x] Health/lost reboot policy matches Arduino (flag + loop)
  - [x] Legacy `main.cpp` slave compile path retired (`#error`)
  - [x] Update shim Arduino-parity (defer begin + sequential writes + deferred flush) — code + IDF docs
  - [x] In-repo static verifier `scripts/verify-slave-idf-port.py` PASS
  - [x] SPI OTA chunk size is 255B (`SPI_FILE_CHUNK_MAX`); Update sector buffer avoids erase on most 250ms chunk ACKs
  - [x] Lab UART watcher ready: `scripts/lab-slave-ota-watch.py` (no flash)
  - [x] SPI READY/settings / Zigbee start / Search blink / device sync — human confirmed P4 + C6 lab OK (2026-12-07); S3 host full lab test still pending
  - [x] Slave SPI OTA BEGIN ACK + chunks — human confirmed P4 + C6 lab OK (2026-12-07; task 3.1); S3 host full lab test still pending
- [x] 4.2 Mark remaining lab items only with human log paste. (P4 + C6 OK; S3 full test still needed.)
