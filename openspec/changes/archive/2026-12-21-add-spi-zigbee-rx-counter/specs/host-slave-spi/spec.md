# Spec Delta

## ADDED Requirements

### Requirement: Host counts received local Zigbee SPI events

The host (SPI master) SHALL count, runtime-only from boot, every received local-slave SPI frame with a Zigbee event command: `SpiEvtDeviceJoin`, `SpiEvtDeviceLeave`, `SpiEvtAttrReport`, `SpiEvtCmdResult`, `SpiEvtJoinClosed`, `SpiEvtRebindResult`, `SpiEvtConfigRequest`. Repeated byte-identical frames SHALL each count. Non-Zigbee SPI frames and interconnect-injected remote `zigbee_packet` events SHALL NOT count. Both host builds SHALL expose the integer `spiZigbeePacketsRx` in gateway status.

#### Scenario: Attribute report burst counted individually

- **WHEN** the local slave sends four decoded `SpiEvtAttrReport` frames to the host within one burst, even if their payload bytes are identical
- **THEN** `spiZigbeePacketsRx` increases by four

#### Scenario: Other Zigbee SPI event types counted

- **WHEN** the local slave sends `SpiEvtDeviceJoin`, `SpiEvtDeviceLeave`, `SpiEvtCmdResult`, `SpiEvtJoinClosed`, `SpiEvtRebindResult`, or `SpiEvtConfigRequest`
- **THEN** each received frame increases `spiZigbeePacketsRx` by one

#### Scenario: Non-Zigbee SPI frames ignored

- **WHEN** the host receives local-slave protocol, status, log, ready, map/file, user-map, error, or timeout SPI frames such as `SpiEvtPong`, `SpiEvtStatus`, `SpiEvtSettingsOk`, `SpiEvtLogRecord`, `SpiEvtSlaveReady`, `SpiEvtDeviceMap`, `SpiEvtDevicesFile`, or `SpiEvtUserMap`
- **THEN** `spiZigbeePacketsRx` does not increase

#### Scenario: Remote interconnect event not counted

- **WHEN** Main ingests a `zigbee_packet` event received over interconnect from a paired Extender
- **THEN** Main’s local `spiZigbeePacketsRx` counter does not increase

#### Scenario: Status API exposes the counter

- **WHEN** a client reads `/api/status` on either the ESP-IDF or Arduino host build
- **THEN** the JSON payload contains the integer field `spiZigbeePacketsRx` with the current received count

#### Scenario: Counter is runtime-only

- **WHEN** the host boots or exports/restores settings
- **THEN** `spiZigbeePacketsRx` starts at zero on boot and is not included in persisted or exported settings

### Requirement: Gateway status exposes current SPI speeds

The host SHALL expose its current configured Hardware SPI speeds as integer `spiSpeedHz` and `rfUpdateSpiSpeedHz` fields in the gateway status API on both host builds. Values SHALL match the persisted Hardware settings, defaulting to 500000 and 1000000 when unset, and SHALL reflect saved Hardware changes on subsequent status reads without a reboot.

#### Scenario: Status exposes configured speeds

- **WHEN** a client reads `/api/status` on either host build after Hardware speed settings are configured
- **THEN** `spiSpeedHz` and `rfUpdateSpiSpeedHz` are integers matching the Hardware settings API values

#### Scenario: Saved Hardware changes appear in status

- **WHEN** the operator saves new SPI speed and RF update SPI speed values on Hardware
- **THEN** a subsequent `/api/status` response reports the new `spiSpeedHz` and `rfUpdateSpiSpeedHz` values

#### Scenario: Defaults when unset

- **WHEN** Hardware speed settings have never been saved
- **THEN** gateway status reports `spiSpeedHz` 500000 and `rfUpdateSpiSpeedHz` 1000000
