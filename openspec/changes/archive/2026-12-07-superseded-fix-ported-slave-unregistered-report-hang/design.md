# Design

## Context

See proposal.md for the operator report. Spec delta: `specs/zigbee-slave-radio/spec.md`.

The ESP-IDF C6 image is `src/CMakeLists.txt` when `CONFIG_IDF_TARGET_ESP32C6`: `src/idf_slave/app_main.cpp`, `src/idf_slave/SlaveRuntime.cpp`, `src/ZigbeeCoordinator.cpp`, `src/InterChipSlave.cpp`. `src/main.cpp` is not in that link. `app_main` mounts LittleFS, calls `setup()`, then `while (true) loop()`.

Delete is `onSlaveDeviceSync` with `SPI_DEVICE_SYNC_DELETE` → `ZigbeeCoordinator::removeRegisteredDevice` → `registeredMap->removeByIeee`. There is no Zigbee Leave.

Inbound reports on every cluster already call `adoptReportIdentity` (`handleAttributeReport`, `handleLightStateWithSource`, `handleIasZoneStatus`, `handleIasZoneEnroll`). That calls `offerPairingIfNeeded`, which calls `startDescriptorProbe` when the IEEE is not registered and the type is still unknown. `startDescriptorProbe` does not look at Search. `serviceTypeProbes` clears the 2 s deadline and `emitDeviceJoin` calls `queueBasicIdentityReads`. The next report can start another probe. `dispatch` re-queues Basic reads up to 5 times, 45 s give-up each. Search-open interview uses the same functions and must keep working.

`checkResponsive` acquires the Zigbee lock for 50 ms and requires `zb_buf_get_out` != 0. It does not read the MAC IO pool. `markZigbeeLost` only sets `zigbeeLostRebootPending`. The IDF image consumes that flag only in `SlaveRuntime::loop`. `include/idf_compat/Arduino.h` `ESP.restart()` is `esp_restart()`.

`LOGGER.setLineHook(interChipSlaveLogHook)` forwards `Logger` lines onto SPI. The line `E (…) ZB_ESP_MAC: No buffer, handle it in the next iteration` is an ESP-IDF log from esp-zigbee-lib (this tree pins `~1.6.0`). It does not pass through `Logger`. Espressif issue 480 (same library version, ESP32-C6) shows that once this line starts it is logged continuously, and suggests `esp_zb_io_buffer_size_set(254)` and `esp_zb_scheduler_queue_size_set(254)`. That suggestion is not the fix here: the report is one deleted device within 1–2 minutes of boot, and those calls are a buffer-size change this change rejects.

`sdkconfig.esp32-c6-slave` has `# CONFIG_ESP_TASK_WDT_PANIC is not set`, timeout 30 s, idle task on CPU0 watched. ESP-IDF’s watchdog page says that without panic the timeout prints a warning and the app keeps running. The operator log in this report has the MAC line and no `task_wdt` line, so it is not known whether the idle task was starved.

`src/InterChipSlave.cpp` and `include/InterChipSlave.h` are an influence surface of fragile zone `slave-spi-ota`. This design does not edit them. `src/FirmwareOta.cpp` is hard-frozen. Restart code may only call `FIRMWARE_OTA.isApplyingImage()`.

Slave LED map (unchanged): boot blink and ready are LED5 (green). Search blink is LED6 (blue). LED4 is the blue activity pulse. This change does not retune LEDs. Search blink returns when permit-join apply runs again on a live loop.

## Goals / Non-Goals

**Goals:**

- Stop new descriptor probes and Basic identity reads for an unregistered IEEE when the registry is ready and Search is closed, on every report path.
- Reboot the IDF slave from the detector (`esp_restart`) when Ping health fails, when the send-failure streak trips, or when the MAC line storms, including if `loop()` is not at `consumeZigbeeLostReboot()`.
- Leave SPI OTA, `sdkconfig*`, and Zigbee IO-buffer sizing alone.

**Non-Goals:**

- Zigbee Leave on delete.
- Editing `src/main.cpp` as the ported-slave fix.
- Editing `InterChipSlave` so `markZigbeeLost` itself restarts.
- Turning on `CONFIG_ESP_TASK_WDT_PANIC`.
- Dropping inbound reports for unregistered devices (forwarding to the host stays as it is).
- Garbage-collecting the bound-device table.
- Treating a quiet mesh as Zigbee lost.

## Decisions

### 1. One interview predicate, every probe entry

Add a coordinator predicate: interview is allowed when Search is open (`pairingUntilMs != 0`), or the registry is not ready yet, or the IEEE is registered. Call it at the start of `startDescriptorProbe` and `queueBasicIdentityReads`.

When it refuses:

- Do not call Active Endpoints, Simple Descriptor, or Basic read enqueue.
- Clear `basicIdentityQueued` and `typeProbeDeadlineMs` on that slot so `dispatch` does not spin.
- Do not try to cancel a ZDO request already given to the stack.

`storeBoundDevice`, `offerPairingIfNeeded`, `emitDeviceJoin`, `refreshIdentityAfterShortChange`, and the `dispatch` re-queue all go through those two functions, so On/Off and every other cluster are covered without a per-cluster branch.

When Search closes, `stopPairingWindow` drops queued Basic status reads and clears the probe deadline and `basicIdentityQueued` for IEEEs that are not registered, so a Search that just closed does not keep retrying.

Alternative considered: send Leave on delete. Rejected. The product today only removes the registry row. Leave would remove the device from the network, which was not requested.

Alternative considered: larger MAC/IO buffers (issue 480). Rejected. It does not stop the extra ZDO/Basic traffic, and it is a stack-sizing change outside this failure (one deleted reporter, shortly after boot).

### 2. Restart beside `markZigbeeLost`, not inside it

Add a function in `src/idf_slave/SlaveRuntime.cpp` that reboots with `esp_restart()` unless `FIRMWARE_OTA.isApplyingImage()`. Call it from:

- the Ping health checker, when `checkResponsive()` is false (this checker already runs on the SPI task, before `InterChipSlave` sets the flag);
- the existing `setZigbeeLostHandler` callback (send-failure streak);
- the MAC log hook below.

Still call `mark ZigbeeLost` when the checker or the handler runs and OTA is not the reason to skip, so a loop that is alive keeps today’s flag path. If OTA is applying, do not `esp_restart` and do not arm a deferred reboot of our own. The MAC hook during apply only resets its counter.

Permit-join apply failure still calls `markZigbeeLost` inside `InterChipSlave` and, when `loop()` is running, the next lines of that same loop already consume the flag. That path is left as it is so `InterChipSlave.cpp` stays untouched. If `loop()` is stuck, permit-join is not being applied anyway; the MAC hook and the Ping checker are the detectors that still run on other tasks.

Alternative considered: `esp_restart` inside `markZigbeeLost`. Rejected for this port because that function is in the `slave-spi-ota` influence file.

Alternative considered: enable task-watchdog panic in `sdkconfig`. Rejected. ESP-IDF documents that panic is what makes a timeout reset the chip, but this change is not allowed to edit `sdkconfig`, and the operator report does not show a watchdog line. An explicit restart covers the case where the Zigbee task is still iterating (“handle it in the next iteration”) and the idle task is still being fed.

### 3. Watch the IDF log, not `Logger`

In `app_main`, install `esp_log_set_vprintf` and chain to the previous printer so the console stays intact. Count a hit when the formatted text or the format string contains `No buffer, handle it in the next iteration`. Reset the count when the gap since the previous hit is 2 s or more. On the 8th hit in a burst, call the restart helper.

Apply must confirm, against the ESP-IDF this C6 build uses, whether the hook receives the full line or only the format string, and match the stable sentence either way. `Logger`’s line hook MUST NOT be the detector.

Alternative considered: eight hits in `interChipSlaveLogHook`. Rejected. That hook never sees `ESP_LOGE` from `ZB_ESP_MAC`.

## Risks / Trade-offs

- [Ping health already fails on one 50 ms lock miss] → Restart uses that same check. This change does not make health stricter; it makes a failure actually reset the chip when `loop()` is stuck.
- [`esp_log_set_vprintf` replaces the printer] → Always call the previous function. A missed chain silences the console.
- [A ZDO request already in the stack cannot be cancelled] → The guard stops new requests and local retries. One in-flight probe can still finish.
- [Unregistered reports are still forwarded to the host] → That path is not the descriptor/Basic storm. Leave it so Search-closed behavior of the found list does not change beyond “no new interview”.
- [Bound slots for deleted IEEEs can remain] → Out of scope. `allocateBoundDevice` already fails soft when the table is full.
- [Issue 480 does not prove our probes are what exhausts the MAC pool] → The code fact is that Search-closed unregistered reports keep starting probes. Stopping that is the primary fix. The storm reboot is the recovery if the stack is already logging the line. It is not a claim that the MAC pool and `zb_buf_get_out` are the same pool.
- [Restart during SPI OTA] → `isApplyingImage()` skips `esp_restart`. No edit to OTA framing, ACK, or drain.

## Migration Plan

- Slave firmware build already proposed as `5.0.14`. Apply that changes slave source bumps `FIRMWARE_VERSION_SLAVE` build by 1 again. Host propose build is `5.0.78` (S3 and P4 strings together).
- No settings file, export, or device-registry format change.
- Deploy is a normal slave firmware update. Do not flash from this planning step.
- If the guard is wrong, a later change edits `ZigbeeCoordinator` forward. Do not roll back with git restore/reset.

## Open Questions

- None that change the spec or the task split. The only apply-time check is which bytes `esp_log_set_vprintf` receives in this IDF, and that check is in tasks.md.
