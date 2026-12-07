# Proposal

## Why

The C6 slave already builds as ESP-IDF (`src/idf_slave/` + shared modules), but the Arduino→IDF port is not finished as a product cutover: dead Arduino-era slave code still lives in unlinked `src/main.cpp`, reboot/health semantics diverge from the Arduino slave in ways that may break joined SPI OTA, and the migration’s field gate (IDF host updating IDF `slave.bin` over SPI) is failing in the lab (BEGIN ACK never observed after stale seq ignores). Operators cannot treat the IDF slave as the sole, complete replacement until those gaps are closed and verified.

## What Changes

- Make `src/idf_slave/` the **only** maintained slave runtime: retire or hard-guard the unlinked `BOARD_ROLE_SLAVE` paths in `src/main.cpp` so they cannot drift as a second source of truth.
- Restore **Arduino-parity reboot timing** for Ping health / send-failure lost marks (flag + `loop` consume), unless an explicit product choice keeps IDF-only immediate `esp_restart` — and in either case keep OTA-safe skips while an image is applying. MAC no-buffer storm detection may remain IDF-only.
- Fix joined **slave SPI OTA** so BEGIN ACKs under IDF `Update`/`esp_ota_*` with Arduino-parity timing (no bulk erase in `begin`; sequential erase on write; ACK in the SPI turn that accepted BEGIN). Fragile zones `slave-spi-ota` / `firmware-update-process` — allow present from migrate; lab still required to prove field success.
- Keep vendored `components/arduino_zigbee` as the Zigbee API shim (migration design); do **not** expand scope to a pure `esp_zb_*` rewrite of `ZigbeeCoordinator` in this change.
- Add an in-repo **parity verification checklist** (build + behavioral gates) and bump firmware builds for touched images.

## Capabilities

### New Capabilities

- None.

### Modified Capabilities

- `board-role`: Clarify that the shipped C6 slave is the ESP-IDF image only; Arduino-era `main.cpp` slave entry is not a supported build path.
- `joined-firmware-ota`: IDF host MUST successfully SPI-program the IDF slave image (BEGIN erase ACK, chunk stream, END/apply) as the cutover gate.
- `zigbee-slave-radio`: Document lost-Zigbee / health reboot timing for the IDF slave relative to Arduino parity and OTA apply.

## Impact

- `src/idf_slave/SlaveRuntime.cpp`, `src/idf_slave/app_main.cpp`, possibly retiring slave blocks in `src/main.cpp`.
- Shared `ZigbeeCoordinator` only if parity fixes require it (prefer not).
- SPI OTA / `FirmwareOta` / `InterChipSlave` **only after** fragile-zone approval naming `slave-spi-ota` (and parent `firmware-update-process` if the joined pipeline is touched).
- Host + slave firmware build bumps when sources change.
- No web UI / settings export change.
