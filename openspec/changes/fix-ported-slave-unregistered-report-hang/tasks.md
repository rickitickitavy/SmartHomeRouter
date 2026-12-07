# Tasks

## 1. Stop unregistered interview while Search is closed

- [x] 1.1 Add the interview predicate from design.md (allowed when Search is open, or the registry is not ready, or the IEEE is registered) and return before any new Active Endpoints, Simple Descriptor, or Basic identity enqueue in `startDescriptorProbe` and `queueBasicIdentityReads`. On a refusal, clear that slot’s `basicIdentityQueued` and `typeProbeDeadlineMs`. Verify by reading both functions that a refused IEEE does not call the ZDO or Basic enqueue helpers.
- [x] 1.2 In `stopPairingWindow`, for IEEEs that are not registered, clear the probe deadline and `basicIdentityQueued` and release queued Basic status reads for those IEEEs. Verify by reading `stopPairingWindow` that a registered IEEE’s queued reads are left in place and an unregistered IEEE’s Basic reads are dropped.
- [x] 1.3 Confirm `handleAttributeReport`, `handleLightStateWithSource`, `handleIasZoneStatus`, and `handleIasZoneEnroll` still reach the predicate only through `adoptReportIdentity` / `storeBoundDevice` / `emitDeviceJoin` / `dispatch`, with no On/Off-only branch. Confirm `removeRegisteredDevice` still only calls `removeByIeee` and does not send Zigbee Leave. Verify by reading those functions after the edit. Bump `FIRMWARE_VERSION_SLAVE` build by 1 once in this change (propose left `5.0.14`). Do not bump it again for task group 2. Do not bump `FIRMWARE_VERSION_HOST` unless a file the host image compiles is edited.

## 2. Reboot the IDF slave from the detector

- [x] 2.1 In `src/idf_slave/SlaveRuntime.cpp`, add a restart helper that calls `esp_restart()` unless `FIRMWARE_OTA.isApplyingImage()`. Call it from the Ping health checker when `checkResponsive()` is false, and from the Zigbee-lost handler used for the send-failure streak. Still call `markZigbeeLost` on those paths when not applying firmware. Verify by reading the checker and the handler that a failed health check restarts without waiting for `loop()` to reach `consumeZigbeeLostReboot()`, and that `isApplyingImage()` skips `esp_restart`.
- [x] 2.2 In `src/idf_slave/app_main.cpp`, install `esp_log_set_vprintf`, chain to the previous printer, and count `No buffer, handle it in the next iteration`. Reset the count when the gap is 2 s or more. On the 8th hit in a burst, call the restart helper. While a firmware image is applying, do not restart and do not arm a later reboot; reset the count. Verify by reading the hook that one hit does not restart, the eighth hit in a burst does, the previous printer is still called, and `interChipSlaveLogHook` is not the detector.
- [x] 2.3 Against the ESP-IDF version this C6 build uses, confirm whether `esp_log_set_vprintf` receives the full line or only the format string, and match the stable sentence either way. Verify by citing the IDF `esp_log` function this build calls (file and the argument that reaches the hook) in a short comment next to the matcher.
- [x] 2.4 Build the ported slave only: `pio run -e esp32-c6-slave` (no upload, no flash). Verify the build succeeds and the link uses `SlaveRuntime.cpp` (not a `src/main.cpp`-only edit). Verify `git diff` for this change does not touch `src/InterChipSlave.cpp`, `include/InterChipSlave.h`, `src/FirmwareOta.cpp`, `include/FirmwareOta.h`, `sdkconfig*`, or `platformio.ini`.

## Workflow follow-up

- Archive this change only after `/opsx-apply` and review. Do not archive from the propose step.
