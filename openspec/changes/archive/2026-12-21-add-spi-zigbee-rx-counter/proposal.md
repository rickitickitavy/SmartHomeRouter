# Proposal

## Why

When an Extender forwards repeated identical `zigbee_packet` exchanges to Main, the
existing traffic log proves how many exchanges left the Extender host, but not whether
the local slave sent duplicate SPI events to that host. The missing measurement makes it
impossible to tell whether the extra packets originate in the Zigbee/radio/slave path or
in host forwarding. Start with a diagnostic counter on the host (SPI master) before
changing any delivery or duplicate behavior, and show it with the current hardware SPI
speeds where operators can inspect them.

## What Changes

- **Host SPI-master Zigbee RX counter.** The host SHALL count every received local-slave
  SPI frame carrying a Zigbee event (`SpiEvtDeviceJoin`, `SpiEvtDeviceLeave`,
  `SpiEvtAttrReport`, `SpiEvtCmdResult`, `SpiEvtJoinClosed`, `SpiEvtRebindResult`,
  `SpiEvtConfigRequest`) as a runtime-only, boot-reset counter. Duplicate frames are
  counted individually; protocol/status/log/store frames and interconnect-injected
  remote `zigbee_packet` events are not counted.
- **Status API exposure.** Both host builds SHALL expose the runtime counter as
  `spiZigbeePacketsRx` (0 on boot, not persisted or exported) and the current configured
  SPI speeds as `spiSpeedHz` and `rfUpdateSpiSpeedHz` in `/api/status`.
- **Status Hardware widget.** Operator Status (`data/index.html`) and simple-user Status
  (`data/user.html`) SHALL add a **Hardware** group immediately after **WiFi** containing
  three normal-font rows: **SPI Zigbee RX** (the counter), **SPI speed** (current
  `spiSpeedHz` formatted as kHz/MHz), and **Update speed** (current
  `rfUpdateSpiSpeedHz` formatted as kHz/MHz). Missing values show an em dash. The CPU
  group keeps only Host CPU0 and Host CPU1 (no small-font SPI Zigbee RX row). Both pages
  and themes keep matching placement, labels, normal status-row typography, live
  updates, and Russian translations.
- **Firmware version.** The UI/status revision bumps the host build to `S3-5.1.25` /
  `P4-5.1.25` (propose bumped `.22` → `.23`, initial apply landed `.24`, this revision
  lands `.25`). Slave stays `5.0.41` because no slave source changes.

Explicitly not in this change:

- Duplicate filtering/deduplication, packet suppression, or any change to Extender
  forwarding, interconnect exchanges, wire format, queues, or Main ingest.
- Persisting, exporting, restoring, or resetting the RX counter from settings/UI, or
  changing Hardware settings semantics.
- Counting protocol/status/log/store SPI frames or remote interconnect-injected events.

## Capabilities

### New Capabilities

- None.

### Modified Capabilities

- `host-slave-spi`: Adds the host SPI-master runtime count of received local-slave
  Zigbee SPI event frames, the gateway status `spiZigbeePacketsRx` field, and gateway
  status exposure of current `spiSpeedHz` / `rfUpdateSpiSpeedHz`.
- `web-console`: Adds the **Hardware** Status group after **WiFi** on both operator and
  simple-user pages with normal-font **SPI Zigbee RX**, **SPI speed**, and **Update
  speed** rows.

## Impact

- **Shared host SPI**: `include/InterChipHost.h`, `src/InterChipHost.cpp` (counter,
  getter, increment in inbound frame handling).
- **Host status JSON**: `src/idf_host/HostProductApi.cpp` and legacy Arduino parity
  `src/main.cpp` (emit `spiZigbeePacketsRx`, `spiSpeedHz`, `rfUpdateSpiSpeedHz`).
- **Web UI**: `data/index.html`, `data/user.html` (Hardware group, speed formatting,
  bindings, translations).
- **Firmware version**: `include/Defines.h` host build bump only.
- **No slave, interconnect, settings-store, or persistence changes.**
