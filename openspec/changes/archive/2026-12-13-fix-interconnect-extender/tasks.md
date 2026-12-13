# Tasks

## 1. ESP-IDF host interconnect wiring

- [x] 1.1 Register the `variable` apply handler (`zigbeeChannel`, `checkAliveSec`, `permitJoinOnBootSec`, `timeZoneUtcOffsetMin`) in `hostInterconnectMainBegin()`
- [x] 1.2 Register the local Zigbee channel / permit-join / UTC-offset providers
- [x] 1.3 Register the apply-channel path (slave settings push + `resetSlaveSynchronous`) and pump it from the host service task
- [x] 1.4 Register the remote SPI command handler (`zigbee_packet`) and remote rebind handler (`rebind` / `rebind_result`)
- [x] 1.5 Verify the protocol surface is unchanged (no enum/payload/AEAD/header edits)

## 2. Search fan-out

- [x] 2.1 Add `RouterInterconnect::broadcastSearch(seconds, start)` using the existing `search_start` / `search_stop` exchanges
- [x] 2.2 Call it from the ESP-IDF `hostDeviceSearchStart` / `hostDeviceSearchStop` without a local-radio gate

## 3. Settings refresh robustness

- [x] 3.1 Keep `just_booted` retryable when the queue is full
- [x] 3.2 Replay `just_booted` after Main comes back online (offline → online, settle delay)

## 4. Terminology

- [x] 4.1 Rename operator wording “Repeater” → “Extender” in `data/index.html` and `data/user.html` (labels, hints, confirms, Russian translations)
- [x] 4.2 Rename firmware messages/comments and OpenSpec specs; accept legacy role text `Repeater` in every role parser
- [x] 4.3 Keep both consoles (operator and simple user) consistent

## 5. Version and verification

- [x] 5.1 Bump `FIRMWARE_VERSION_HOST` build in `include/Defines.h`
- [x] 5.2 Compile host sources for ESP32-S3 (and P4 where the toolchain allows)
- [ ] 5.3 On hardware: pair a fresh Extender → channel/checkAlive/search interval/UTC offset applied without reboot
- [ ] 5.4 On hardware: Main Devices → Search → remote join appears in the found table with the Extender router id
- [ ] 5.5 On hardware: reboot Main → Extender receives shared settings again; command a remote device and rebind it from Main

## Workflow follow-up

- Sync the delta into `openspec/specs/router-interconnect/spec.md` and archive the change once tasks 5.3–5.5 pass on hardware.
