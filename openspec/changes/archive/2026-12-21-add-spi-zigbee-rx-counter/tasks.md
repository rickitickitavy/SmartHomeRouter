# Tasks

## 1. Host SPI RX counter and status API

- [x] 1.1 Add a runtime-only counter and getter to `InterChipHost` (`include/InterChipHost.h`, `src/InterChipHost.cpp`) and increment it in `InterChipHost::handleInbound()` when `frame.cmd` is `SpiEvtDeviceJoin`, `SpiEvtDeviceLeave`, `SpiEvtAttrReport`, `SpiEvtCmdResult`, `SpiEvtJoinClosed`, `SpiEvtRebindResult`, or `SpiEvtConfigRequest`; count every received occurrence including byte-identical duplicates, and leave protocol/status/log/store commands unchanged; verify by code inspection and successful host builds.
- [x] 1.2 Emit integer `spiZigbeePacketsRx` in the gateway status JSON in `src/idf_host/HostProductApi.cpp` and legacy `src/main.cpp` using the `InterChipHost` counter, and emit current `spiSpeedHz` / `rfUpdateSpiSpeedHz` from the saved Hardware settings with default fallbacks; verify `/api/status` contains all three fields on both host builds, starts at 0 for the RX counter after boot, matches `/api/hardware` for speeds, and keeps the RX counter absent from settings export/backup; verify remote-injected `zigbee_packet` handling cannot increment the local SPI counter.

## 2. Status Hardware group

- [x] 2.1 Remove the previous CPU-group SPI Zigbee RX small row and `.status-row-small` styling/helper support so CPU shows only Host CPU0 and Host CPU1.
- [x] 2.2 Add a normal-font **Hardware** Status group after **WiFi** on both `data/index.html` and `data/user.html` with rows **SPI Zigbee RX** (`statusSpiZigbeeRx`), **SPI speed** (`statusSpiSpeed`), and **Update speed** (`statusSpiUpdateSpeed`); add identical `formatSpiSpeedHz()` kHz/MHz formatting, em-dash fallbacks, live bindings in both `applyGatewayStatus()` paths, and English/Russian dictionary entries (group title `Оборудование`, labels `SPI Zigbee RX`, `SPI speed`, `Update speed`); verify on both pages, default/Atlas themes, desktop/narrow widths, and EN/RU locales, including live updates without rebuilding the page.

## 3. Build, version, and bench verification

- [x] 3.1 Keep `FIRMWARE_VERSION_SLAVE` at `5.0.41`; bump `FIRMWARE_VERSION_HOST` build for each source change in `include/Defines.h` (propose `.22` → `.23`, first apply `.24`, Hardware-widget revision `.25`), build `pio run -e esp32-s3-host` and `pio run -e esp32-p4-host`, confirm no slave source, `platformio.ini`, `sdkconfig*`, or fragile-zone changes, and record both build results.
- [ ] 3.2 On an Extender reproducing repeated `zigbee_packet` TX bursts with LOG TRAFFIC enabled, compare `spiZigbeePacketsRx` against local TX exchange count: verify the counter increases for every received local-slave Zigbee SPI event including duplicate attribute reports, ignores Pong/Status/Log/store frames and remote interconnect `zigbee_packet` events, persists across normal status polls, and resets to 0 after host reboot; confirm the **Hardware** Status group shows the live RX count plus current SPI/update speeds on both console pages and use the comparison to determine whether duplicates originate before Extender host forwarding.
- [x] 3.3 Run `openspec validate add-spi-zigbee-rx-counter --strict` and reconcile any wording drift without changing approved behavior.

## Workflow follow-up

- Archive the change after review and bench verification are complete, then sync the delta specs into `openspec/specs/host-slave-spi` and `openspec/specs/web-console`.
