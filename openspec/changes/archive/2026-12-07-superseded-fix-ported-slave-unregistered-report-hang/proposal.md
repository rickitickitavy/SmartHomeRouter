# Proposal

## Why

On the ESP-IDF slave, a device that was paired and then deleted stays on the Zigbee network and can still report. After reset the slave finishes its boot blink and then, within about 1–2 minutes, stops receiving from the devices that are still registered. The blue pairing LED does not blink when Search is started, and the slave does not reboot itself. The same stall is rare during a long run. The console can then fill with `E (…) ZB_ESP_MAC: No buffer, handle it in the next iteration`. This change is the same investigation applied to the ported slave image (`src/idf_slave/`), which is what the C6 target links. `src/main.cpp` is not in that image.

## What Changes

- While the device registry is ready and Search is closed, the coordinator MUST NOT start or re-queue descriptor probes or Basic identity reads for an IEEE that is not registered. This covers every inbound report path (attribute reports, On/Off, IAS, and any other cluster that adopts a source address). Search-open interview of a new device stays as it is. Deleting a device still only drops it from the registered map; this change does not send Zigbee Leave.
- When the ported slave decides Zigbee is lost, it MUST call `esp_restart()` from that detector, including when `loop()` is not reaching `consumeZigbeeLostReboot()`. Detectors are: the existing Ping health check (lock or `zb_buf_get_out` failure), the existing send-failure streak, and a short storm of the Espressif MAC line above. A single MAC line MUST NOT reboot. A quiet mesh MUST NOT reboot. Restart MUST NOT run while a firmware image is being applied.
- The MAC line is an ESP-IDF log (`ZB_ESP_MAC`), not a `Logger` line. The storm detector MUST watch `esp_log`, not `LOGGER.setLineHook`.
- Do not enlarge `esp_zb_io_buffer` / scheduler queue, and do not edit `sdkconfig*` or `platformio.ini`. Espressif’s note on that log (esp-zigbee-sdk issue 480, esp-zigbee-lib 1.6.0, the version this tree pins) treats it as an IO-buffer shortage under heavy traffic and suggests larger pools. That does not match this failure (one deleted device, about 1–2 minutes after boot) and those files are out of scope.
- Generated `sdkconfig.esp32-c6-slave` has `CONFIG_ESP_TASK_WDT_PANIC` unset (timeout 30 s, idle task watched). ESP-IDF documents that a task-watchdog timeout then prints a warning and continues; it does not reset the chip. This change does not turn panic on. Recovery is an explicit `esp_restart()` from the detector. Whether this hang starves the idle task is not known: the report has the MAC line and does not include a `task_wdt` line.

Propose build numbers already written: host `5.0.78` (S3 and P4), slave `5.0.14`. Apply that edits slave source MUST bump `FIRMWARE_VERSION_SLAVE` again.

## Capabilities

### New Capabilities

- None.

### Modified Capabilities

- `zigbee-slave-radio`: With Search closed and the registry ready, do not interview an unregistered IEEE. Lost-Zigbee recovery on the ported slave restarts the chip from the detector, including a MAC no-buffer storm, and does not depend on `loop()` or the task watchdog.

## Impact

- Slave image only: `src/ZigbeeCoordinator.cpp` (interview guard on every report path) and `src/idf_slave/SlaveRuntime.cpp` / `src/idf_slave/app_main.cpp` (restart from the health checker, the Zigbee-lost handler, and an `esp_log` hook).
- `src/main.cpp` is not linked into the IDF C6 slave. Do not treat an edit there as the fix for this image.
- Do not edit `src/InterChipSlave.cpp` or `include/InterChipSlave.h`. They are an influence surface of fragile zone `slave-spi-ota` (SPI OTA begin/chunk/end, ACK, drain). `mark ZigbeeLost` stays a flag for the loop path. The new restart runs beside that flag from the IDF slave runtime.
- Do not edit `src/FirmwareOta.cpp` (hard-frozen). Read `FIRMWARE_OTA.isApplyingImage()` only to skip restart during apply.
- Host Ping handling is unchanged. No web UI change. No settings export change.
