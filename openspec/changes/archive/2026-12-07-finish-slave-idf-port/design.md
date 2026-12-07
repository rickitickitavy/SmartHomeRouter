# Design

## Context

See proposal.md. Audit (2026-12-06): IDF `SlaveRuntime` handlers match Arduino `main.cpp` slave handlers for settings/permit/rebind/sync/commands; C6 does not link `main.cpp`. Reboot timing restored to Arduino flag + `loop` consume. Joined SPI OTA field failure remaining lab gate; Update shim aligned to Arduino begin timing (code + IDF docs).

Fragile zones: `slave-spi-ota` / `firmware-update-process` cover `FirmwareOta` and influence `InterChipSlave` / `include/idf_compat/Update.h`. Edits require allow entry (present from migrate 2026-11-26) and explicit human zone approval when expanding beyond that allow.

## Goals / Non-Goals

**Goals:**

- Single maintained slave runtime under `src/idf_slave/`.
- Joined IDF→IDF slave SPI OTA works (BEGIN ACK through apply).
- Health/lost reboot policy is OTA-safe and matches Arduino timing.
- In-repo checklist proves build + behavioral gates.

**Non-Goals:**

- Rewriting `ZigbeeCoordinator` off `components/arduino_zigbee`.
- Reintroducing Arduino as the C6 app framework.
- Host product ports unrelated to slave cutover.

## Decisions

### 1. Retire unlinked Arduino slave entry as a maintenance surface

Legacy banner + `#error` under `BOARD_ROLE_SLAVE` in `src/main.cpp`. C6 links only `idf_slave`.

### 2. Reboot timing — Arduino parity (goal: match Arduino slave)

Ping health and Zigbee-lost mark a flag only; `loop` consumes reboot. IDF-only MAC no-buffer storm still calls `esp_restart` via `slaveRestartUnlessFirmwareApplying` (skips while `FIRMWARE_OTA.isApplyingImage()`). While OTA applying, `loop` returns before `consumeZigbeeLostReboot`.

### 3. SPI OTA Update shim matches Arduino begin timing

Arduino-ESP32 `Update.begin` selects the next OTA partition and returns; it does **not** call `esp_ota_begin`. Erase happens during write (sector/block).

Prior IDF shim called `esp_ota_begin(partition, size)` inside `begin()`, which (per ESP-IDF `esp_ota_ops`) bulk-erases the aligned image size before return — can block SPI ACK for seconds on a multi-MB `ota_*` partition.

Current shim (`include/idf_compat/Update.h`):

- `begin()`: select partition, record size, return (no erase).
- `write()`: accumulate into a `SPI_FLASH_SEC_SIZE` (4 KiB) buffer (Arduino timing). When full / image complete, **arm** a flush slot instead of erasing on the SPI task.
- `service()` (from `FirmwareOta::pump` on the main loop): drain armed flush → `esp_ota_begin(..., OTA_WITH_SEQUENTIAL_WRITES)` once, then `esp_ota_write`. Fallback sync drain only if a second flush is needed before `service()` ran.
- `end()`: arm/drain remainder, `esp_ota_end`, `esp_ota_set_boot_partition`.

Slave `InterChipSlave` BEGIN handler calls `pumpSlaveBegin()` in the same SPI service turn after `queueSlaveBegin`, so the CmdResult is enqueued before `fillHardwareQueue`.

**Lab still required** to prove BEGIN ACK + chunk path on hardware. Do not claim root cause closed until task 3.1 logs succeed.

### 4. Keep `arduino_zigbee` shim

Migration design already accepted Arduino-shaped Zigbee APIs as an IDF component. Out of scope to replace.

## Risks / Trade-offs

- [Sequential vs bulk erase] → Matches Arduino SPI timing class; overall OTA wall time may be longer (IDF notes); ACK responsiveness preferred for SPI.
- [Deleting `main.cpp` slave] → Soft retire via `#error` first.
- [OTA lab unverified] → Treat shim as necessary parity, not proven field fix until logs.

## Migration Plan

- Field: flash slave `5.0.22` (+ host `5.0.85` as needed) after a successful rebuild; joined update; paste logs.
- No settings format change.

## Open Questions

1. Lab: does BEGIN ACK succeed after Update shim + Arduino-parity reboot on live hardware?
