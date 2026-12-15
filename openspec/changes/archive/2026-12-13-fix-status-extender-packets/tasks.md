# Tasks

## 1. Status aggregate compatibility

- [x] 1.1 Emit legacy `repeaterPacketsTx` / `repeaterPacketsRx` aliases beside `extenderPackets*` in the ESP-IDF host status builder
- [x] 1.2 Emit the same aliases in the Arduino `main.cpp` status builder
- [x] 1.3 Keep the aggregation source unchanged (sum of paired peers' packetsOut / packetsIn)

## 2. Console rendering

- [x] 2.1 Operator console: read `extenderPackets*` then fall back to `repeaterPackets*`
- [x] 2.2 Simple-user console: same fallback
- [x] 2.3 Verify the UI wording no longer contains “Repeater” in `data/` (both pages, CSS, JS)

## 3. Version and verification

- [x] 3.1 Bump `FIRMWARE_VERSION_HOST` build
- [x] 3.2 Compile the changed host builders and syntax-check both consoles
- [ ] 3.3 On hardware: open Status on Main with one paired extender → extender packet totals match the Interconnection In/Out
- [ ] 3.4 On hardware: load the console from an older open tab (pre-rename page) → totals render from the legacy fields

## Workflow follow-up

- Sync this delta into `openspec/specs/router-interconnect/spec.md` and archive once 3.3–3.4 pass on hardware.
