# Proposal

## Why

On the current ESP32-C6 slave (this tree’s `BOARD_ROLE_SLAVE` coordinator, not a ported slave), a device that was paired and then deleted stays on the Zigbee network and can still transmit. If that unregistered device sends any report, the slave hangs within 1–2 minutes after boot: the boot blink stops, a blue LED stays solid, Search does not start the blue blink, and reports from devices that are still registered stop. The same stall is rare during normal running. The console can then fill with `ZB_ESP_MAC: No buffer, handle it in the next iteration`, and the slave does not reboot itself.

## What Changes

- Inbound Zigbee traffic from an IEEE that is not in the registered map, while Search is closed, must not start interview or other outbound ZDO/ZCL work. This applies to every device kind and every report or command shape (attribute, on/off, IAS, covering, measurement, and any other cluster path).
- That traffic must not stop delivery of reports from registered devices, and Search must still be able to arm the existing blue pairing blink.
- If the radio is already stuck (Ping health fails, or the MAC “No buffer” line is repeating while the process stays up), the slave must restart itself even when Arduino `loop` never reaches the existing reboot flag. A quiet mesh with no reports must not cause that restart.
- Do not send a Zigbee Leave when a device is deleted. Do not change task-watchdog or other sdkconfig options. Do not reboot during an in-progress firmware apply.

## Capabilities

### New Capabilities

- *(none)*

### Modified Capabilities

- `zigbee-slave-radio`: Unregistered inbound traffic outside Search must not interview or stall the coordinator, and a stuck radio must restart the slave without depending on `loop` or on task-watchdog panic.

## Impact

- Slave `ZigbeeCoordinator` inbound report / identity / descriptor-probe path, and the Zigbee-lost restart in `InterChipSlave` / slave `loop`.
- Host firmware build **4.6.54** (propose bump). Slave firmware **4.2.20** (this change’s implementation is on the slave).
- No host radio, no SPI frame-format change, no `slave-spi-ota` / `firmware-update-process` / `smtp-send` edits, no sdkconfig or `platformio.ini` edits.
- Existing `zigbee-slave-radio` rules stay: no periodic fake self-test, and no “no reports for N minutes” lost-Zigbee trigger.
