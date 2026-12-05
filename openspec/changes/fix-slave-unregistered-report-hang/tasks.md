# Tasks

## 1. Stop interview of an unregistered device while Search is closed

- [ ] 1.1 Add one guard used by `offerPairingIfNeeded`, `storeBoundDevice` (probe start), `startDescriptorProbe`, `queueBasicIdentityReads`, and the `dispatch` Basic re-queue: when the registry is ready, the pairing window is closed, and the IEEE is not registered, do not send ZDO or ZCL interview. Verify each of those five sites calls the guard, and that attribute, on/off, IAS, covering, and measurement reports all reach a guarded site rather than a private send.
- [ ] 1.2 On registry delete, drop pending status reads for that IEEE and clear its type-probe deadline so a probe already armed does not continue. Verify `SPI_DEVICE_SYNC_DELETE` reaches that cleanup and does not send a Zigbee Leave.
- [ ] 1.3 Keep the unregistered receive pulse, SPI forwarding of the report, and Search-open join interview. Verify `pulseInboundDevice` still runs for an unregistered IEEE, and `storeBoundDevice` still starts a probe when the pairing window is open.

## 2. Restart from the detector, not from loop

- [ ] 2.1 In `markZigbeeLost`, call `ESP.restart()` after the existing lost log when no firmware image apply is in progress. Do not restart while the Zigbee lock is held (Ping already releases it before this call). Verify every current `markZigbeeLost` caller still compiles and that `loop`'s `consumeZigbeeLostReboot` remains for a flag set when restart did not run.
- [ ] 2.2 While `FIRMWARE_OTA.isApplyingImage()` is true, `markZigbeeLost` must not restart and must not leave a reboot flag for after apply. Verify by reading that branch, and verify `FirmwareOta.cpp` and SPI OTA framing are not edited.
- [ ] 2.3 Confirm failed Ping health (lock timeout or `zb_buf_get_out` == 0) and failed deferred permit-join / radio apply still call `markZigbeeLost`. Verify those two callers were not given a second, loop-only reboot path.

## 3. Repeating MAC no-buffer line

- [ ] 3.1 Install a log hook that still prints every line via the previous printer, counts `ZB_ESP_MAC` lines containing `No buffer, handle it in the next iteration`, clears the count when the gap is 2 s or more, and calls `markZigbeeLost` on the 8th line of a burst. Verify one line does not call it, re-entry is ignored, and the hook is not installed or does not restart during firmware apply.
- [ ] 3.2 Do not add `esp_zb_io_buffer_size_set`, `esp_zb_scheduler_queue_size_set`, a Zigbee Leave, or any `sdkconfig` / `platformio.ini` edit. Verify with a diff review of those names and paths.

## 4. Version bumps for the source edits

- [ ] 4.1 After the slave coordinator edits, increase `FIRMWARE_VERSION_SLAVE` build by 1 from `4.2.20`. If `InterChipSlave.cpp` or `main.cpp` was edited, also increase `FIRMWARE_VERSION_HOST` build by 1 from `4.6.54` (both the S3 and P4 strings). Verify `include/Defines.h` shows those new values.

## 5. Build check

- [ ] 5.1 Build `esp32-c6-slave` with no upload target and confirm the build finishes. If shared slave files were edited, also build `esp32-p4-host` with no upload and confirm that build finishes.

## Workflow follow-up

- Archive the change after implementation and review.
