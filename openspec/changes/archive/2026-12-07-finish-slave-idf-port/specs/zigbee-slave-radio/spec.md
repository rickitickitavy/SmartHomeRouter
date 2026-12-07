# Spec Delta

## ADDED Requirements

### Requirement: IDF slave health reboot is OTA-safe
On the ESP-IDF slave, Ping health failure and Zigbee-lost marking MUST NOT reboot the chip while a firmware image is being applied. Outside firmware apply, the slave MUST still recover from Zigbee-lost (reboot) without relying on the task watchdog alone.

#### Scenario: No reboot during firmware apply
- **WHEN** a firmware image is being applied on the slave and Ping health would otherwise fail
- **THEN** the slave does not reboot for that health failure

#### Scenario: Lost Zigbee still recovers when not applying
- **WHEN** the slave is not applying a firmware image and Zigbee is marked lost
- **THEN** the slave reboots to recover

### Requirement: Closed Search does not interview an unregistered device
When the registry is ready and Search is closed, a report from an unregistered IEEE MUST NOT start or re-queue a descriptor probe or a Basic identity read. This MUST hold for every cluster and every inbound report path. While Search is open, an unregistered device MUST still be interviewed. A registered device MUST still be served. Deleting a device MUST only remove it from the registered set and MUST NOT send a Zigbee Leave.

#### Scenario: Deleted device reports while Search is closed
- **WHEN** the registry is ready, Search is closed, and a previously deleted device sends any cluster report
- **THEN** the slave does not start or re-queue a descriptor probe or a Basic identity read for that IEEE

#### Scenario: On/Off and non-On/Off reports are the same
- **WHEN** the registry is ready, Search is closed, and an unregistered device reports On/Off and another unregistered device reports a different cluster
- **THEN** neither report starts or re-queues a descriptor probe or a Basic identity read

#### Scenario: Search open still interviews
- **WHEN** Search is open and an unregistered device joins or reports
- **THEN** the slave still interviews that device so the found list can learn its identity

#### Scenario: Registered report is still served
- **WHEN** the registry is ready, Search is closed, and a registered device reports
- **THEN** the slave still accepts that report and does not treat the device as unregistered

#### Scenario: Delete does not send Leave
- **WHEN** the operator deletes a registered Zigbee device
- **THEN** the slave drops that IEEE from the registered set and does not send a Zigbee Leave

### Requirement: MAC no-buffer storm reboots the slave
A burst of the ESP-IDF log line `No buffer, handle it in the next iteration` from tag `ZB_ESP_MAC` MUST reboot the slave. The burst is eight such lines with each gap under 2 seconds. A single line MUST NOT reboot. The burst MUST NOT reboot while a firmware image is being applied. The detector MUST observe the IDF log stream. Application-logger lines alone MUST NOT be the only watch.

#### Scenario: Storm reboots
- **WHEN** the slave is not applying a firmware image and eight `ZB_ESP_MAC` "No buffer, handle it in the next iteration" lines arrive with each gap under 2 seconds
- **THEN** the slave reboots

#### Scenario: One line does not reboot
- **WHEN** that MAC line is logged once and no further line arrives within 2 seconds
- **THEN** the slave does not reboot for that line

#### Scenario: Storm during firmware apply does not reboot
- **WHEN** a firmware image is being applied and the same eight-line burst is logged
- **THEN** the slave does not reboot for that burst

### Requirement: Lost Zigbee reboots without the main loop
On the ported slave, marking Zigbee lost MUST reboot the chip from the detector even when the main loop is not running. The task watchdog MUST NOT be relied on to reset the chip. The reboot MUST NOT run while a firmware image is being applied.

#### Scenario: Health fails while the main loop is stuck
- **WHEN** Ping health fails and the main loop is not consuming the lost-Zigbee flag
- **THEN** the slave still reboots

#### Scenario: Firmware apply blocks the reboot
- **WHEN** a firmware image is being applied and Zigbee is marked lost
- **THEN** the slave does not reboot for that lost mark

## MODIFIED Requirements

### Requirement: Zigbee health proves lock and buffer pool
While the slave reports Zigbee as started, Ping-time Zigbee health MUST succeed only when the Zigbee lock can be acquired within a finite timeout **and**, under that same lock hold, `zb_buf_get_out` returns a usable buffer that the slave then frees before releasing the lock. A failed lock or a zero buffer id MUST fail health.

#### Scenario: Buffer pool empty fails health
- **WHEN** Ping runs health, the lock is acquired, and `zb_buf_get_out` returns 0
- **THEN** health fails and the slave treats Zigbee as lost for that Ping and reboots through the lost-Zigbee path without waiting for the main loop

#### Scenario: Lock free but stack usable
- **WHEN** Ping runs health, the lock is acquired, and a buffer is obtained and freed
- **THEN** health succeeds

### Requirement: Consecutive radio send failures trip Zigbee lost
After Zigbee has been started for at least a short grace period (design: 60 s), the slave MUST count consecutive radio send failures caused by Zigbee lock miss or no outbound Zigbee buffer. When that streak reaches the design threshold (design: 5), the slave MUST mark Zigbee unhealthy using the same lost-Zigbee reboot path as a failed Ping health check. A successful radio send MUST reset the streak to zero. The slave MUST NOT mark Zigbee lost solely because no inbound device reports arrived for a long quiet period.

#### Scenario: Streak of no-buffer sends
- **WHEN** grace has elapsed and five consecutive ZCL (or equivalent) sends fail with no Zigbee buffer
- **THEN** the slave reboots through the lost-Zigbee path without waiting for the main loop

#### Scenario: Success clears streak
- **WHEN** two sends failed for lock/buffer and the next send succeeds
- **THEN** the consecutive failure count returns to zero

#### Scenario: Quiet mesh does not force lost
- **WHEN** Zigbee has been started for hours with no inbound reports and no failed send streak
- **THEN** the slave does not mark Zigbee lost for quietness alone
