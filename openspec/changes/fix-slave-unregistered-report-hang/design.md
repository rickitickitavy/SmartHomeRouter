# Design

## Context

See proposal.md for the operator report. This design is for the current `esp32-c6-slave` role in this tree (`ZigbeeCoordinator`, `InterChipSlave`, slave `loop`). It is not the open IDF MQTT port.

What the code does today:

- Device delete (`SPI_DEVICE_SYNC_DELETE`) only removes the IEEE from the registered map. It does not send a Zigbee Leave and does not remove the device from the network neighbor or address tables. The device can keep transmitting.
- Inbound attribute reports, on/off light-state, and IAS zone traffic all call `adoptReportIdentity`, which calls `offerPairingIfNeeded`. When the IEEE has no saved registry class and its type is unknown or never emitted, that starts `startDescriptorProbe` (Active Endpoints / Simple Descriptor). A finished probe calls `emitDeviceJoin`, which queues Basic manufacturer and model reads. `offerPairingIfNeeded` treats `ZigbeeDeviceTypeUnknown` as a reason to probe again after `typeProbeDeadlineMs` is cleared, so a later report can start another probe. `refreshBoundDevices` → `storeBoundDevice` can also start a probe for a bound IEEE that is no longer registered. `dispatch` can re-queue Basic reads for the same slot.
- That outbound work is application behavior on every inbound kind that reaches those handlers. It is **not** established that this work is what makes the MAC print `ZB_ESP_MAC: No buffer, handle it in the next iteration`.
- Ping health (`checkResponsive`) runs only on host Ping. It fails only if the Zigbee lock is not acquired within 50 ms or `zb_buf_get_out` returns 0. It does not look at the MAC buffer named in that log line.
- `markZigbeeLost` only sets `zigbeeLostRebootPending`. `loop` later calls `ESP.restart()`. `StatusRgb::setCritical(true)` restarts immediately, and the lost-Zigbee path does not call it. If `loop` is inside a stack call that does not return, the flag is never consumed.
- The outbound send-failure streak counts only this firmware’s ZCL sends that fail the lock or `zb_buf_get_out`, after a 60 s grace, and only when a send is attempted. Inbound reports do not increment it.
- The host resets the slave when Ping clears the Zigbee-started bit, or when SPI keepalive dies (3 timeouts, or 35 s with no keepalive). A Ping that still reports Zigbee started does not reset the slave.
- The generated slave config `sdkconfig.esp32-c6-slave` has `CONFIG_ESP_TASK_WDT_PANIC` unset and `CONFIG_ESP_TASK_WDT_TIMEOUT_S=30`, with idle on CPU0 checked. A task-watchdog timeout in that image does not reboot the chip. This change does not edit sdkconfig.
- Espressif issue [espressif/esp-zigbee-sdk#480](https://github.com/espressif/esp-zigbee-sdk/issues/480) (TZ-1290) is the same log line. Reporters said that after the first line the stack only printed it, while free heap was still about 300 KB. Espressif suggested `esp_zb_io_buffer_size_set(254)` and `esp_zb_scheduler_queue_size_set(254)` before `esp_zb_init`. One reporter said the line then stopped. Issue [#648](https://github.com/espressif/esp-zigbee-sdk/issues/648) (TZ-1771) says raising those sizes only delayed the error and the device still did not reset. This firmware never calls those setters. Whether `zb_buf_get_out` still succeeds while that MAC line is repeating is **not** shown in this repo.
- Boot blink is slave LED5. Search blink is slave LED6 (blue), advanced from `dispatch` on `loop`. If `loop` stops servicing LEDs, the last level stays latched and Search cannot blink. The report says the boot indication blinks and then a blue LED stays on. Which pin that solid lamp is, is not proven here. Do not change LED meanings.

## Goals / Non-Goals

**Goals:**

- Stop outbound interview toward an unregistered IEEE while Search is closed, on every inbound path above, for every device kind.
- Restart the slave from the code that detects a failed health check, a failed deferred radio apply, or a repeating MAC “No buffer” line, without waiting for `loop`.
- Leave Search-open join interview, the unregistered receive pulse, and registered-device delivery in place.

**Non-Goals:**

- Zigbee Leave (or any other network remove) on registry delete.
- Changing `esp_zb_io_buffer_size_set` / scheduler queue size. Issue 648 says that only delays this log and still does not reset.
- Editing `sdkconfig*`, `platformio.ini`, or fragile zones `slave-spi-ota`, `firmware-update-process`, and `smtp-send`.
- A periodic fake Zigbee probe, or treating a quiet mesh as failure.
- Changing host SPI reset policy, LED color maps, or report forwarding of an unregistered packet onto SPI (forwarding is not interview).

## Decisions

1. **Guard every outbound interview, not only `offerPairingIfNeeded`.**  
   When `registryReady` is set, the pairing window is closed, and the IEEE is not registered, skip `startDescriptorProbe`, Basic identity reads, status-read requeue, and the probe start inside `storeBoundDevice`. On registry delete, drop pending status reads and clear `typeProbeDeadlineMs` for that IEEE so a probe already armed does not continue.  
   *Why:* Those are the call sites that send ZDO/ZCL for a device the operator already removed. A guard in only one helper leaves `refreshBoundDevices` and `dispatch` able to interview it.  
   *Alternative:* Leave on delete. Rejected. That changes what the physical device does, and the operator did not ask for it.

2. **Restart inside `markZigbeeLost` when no firmware image is being applied.**  
   After the existing log and the Zigbee-started clear, call `ESP.restart()` unless `FIRMWARE_OTA.isApplyingImage()` is true. Do not edit OTA framing; only read that flag. Release the Zigbee lock first if this task holds it. `loop` may keep `consumeZigbeeLostReboot()` so a flag set just before restart is harmless.  
   *Why:* Ping health and permit-join apply already call `markZigbeeLost` off paths that can run while `loop` is blocked. Today they only set a flag `loop` must see. `setCritical` already shows an immediate `ESP.restart()` pattern; lost-Zigbee does not use it.  
   *Alternative:* Enable task-watchdog panic in sdkconfig. Rejected. That file is out of scope, and panic-off is why the watchdog does not reboot this slave image. The application has to restart itself.

3. **Count the MAC line; do not treat one line as death.**  
   Install a log hook that still prints every line, and count `ZB_ESP_MAC` lines containing `No buffer, handle it in the next iteration`. Restart through the same `markZigbeeLost` path after **8** such lines whose successive gaps are each under **2 s**. A gap of 2 s or more clears the count. Do not restart on a single line. Do not restart while a firmware image apply is in progress.  
   *Why:* Health does not read the MAC buffer that prints this line. Issue 480 shows the line can repeat while heap is still large, so a passing `zb_buf_get_out` is possible and unverified here. The repeat rule matches “one isolated line must not restart” without using silence as a trigger.  
   *Alternative:* Only restart when health fails. Rejected. That misses a stuck MAC while Ping still gets a ZBOSS buffer and the lock.  
   *Alternative:* Enlarge the IO buffer pool. Rejected as the fix. Issue 648 says it delays the line and the device still does not reset.

4. **Do not claim the interview guard is the cause of the MAC line.**  
   The guard removes outbound work this firmware adds for a deleted device. The MAC restart is the recovery if the line still repeats, including the rare stall during normal running, which this design does not attribute to the deleted-device path. If a capture shows the MAC line with no application ZDO/ZCL after the guard, do not add Leave or buffer-size changes in this change; record that and leave the restart in place.

5. **Versions.**  
   Propose already set host **4.6.54** and slave **4.2.20**. Apply that edits slave-only `ZigbeeCoordinator.cpp` bumps `FIRMWARE_VERSION_SLAVE` once more. Apply that edits shared sources (`InterChipSlave.cpp` or `main.cpp`, both part of the host build) bumps `FIRMWARE_VERSION_HOST` once more as well.

## Risks / Trade-offs

- **[Risk] The MAC line is from stack work we did not stop, so registered traffic still dies until reboot** → Mitigation: the repeat hook still restarts the slave. Do not widen into Leave or buffer-size changes without a new decision.
- **[Risk] Health false restart** → Mitigation: unchanged probe (lock plus one `zb_buf_get_out`); no quiet-mesh rule; MAC count requires 8 close repeats; firmware apply suppresses restart.
- **[Risk] Restart from the SPI task during Ping** → Mitigation: `ESP.restart()` does not return; do not hold the Zigbee lock across it; skip when `isApplyingImage()` is true so OTA is not cut off.
- **[Risk] Log hook drops or re-enters logs** → Mitigation: forward to the previous vprintf; ignore re-entry; match the exact tag and substring only.
- **[Risk] Which solid LED the operator saw** → Mitigation: do not retune LED5/LED6. Keeping `loop` and the radio alive is what lets Search blink LED6.

## Migration Plan

- Ship in the joined package after the apply version bumps.
- No settings or registry migration. Deleted devices stay deleted; they are simply not interviewed while Search is closed.
- Rollback is a later firmware build. Do not git-revert this change.
- After flash: with one deleted device still transmitting, boot should keep delivering registered reports and Search should blink LED6. If the MAC line repeats, the slave should reboot on its own within a few seconds of the eighth close repeat, and the boot log should show the Zigbee-lost reason.

## Open Questions

None. The repeat threshold (8 lines, gap under 2 s) is a recorded assumption. Change it only if a capture shows healthy traffic producing that burst or a real stall printing slower than that gap.
