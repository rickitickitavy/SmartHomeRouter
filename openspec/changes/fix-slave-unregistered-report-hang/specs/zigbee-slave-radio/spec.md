# Spec Delta: zigbee-slave-radio

## MODIFIED Requirements

### Requirement: Zigbee health proves lock and buffer pool
While the slave reports Zigbee as started, Ping-time Zigbee health MUST succeed only when the Zigbee lock can be acquired within a finite timeout **and**, under that same lock hold, `zb_buf_get_out` returns a usable buffer that the slave then frees before releasing the lock. A failed lock or a zero buffer id MUST fail health. A failed health check MUST restart the slave from the checker that observed the failure, without waiting for the main loop to consume a reboot flag. That restart MUST NOT run while a firmware image apply is in progress.

#### Scenario: Buffer pool empty fails health
- **WHEN** Ping runs health, the lock is acquired, and `zb_buf_get_out` returns 0, and no firmware image apply is in progress
- **THEN** health fails and the slave restarts itself without waiting for the main loop

#### Scenario: Lock not acquired fails health
- **WHEN** Ping runs health and the Zigbee lock is not acquired before the timeout, and no firmware image apply is in progress
- **THEN** health fails and the slave restarts itself without waiting for the main loop

#### Scenario: Lock free but stack usable
- **WHEN** Ping runs health, the lock is acquired, and a buffer is obtained and freed
- **THEN** health succeeds and the slave does not restart

#### Scenario: Firmware apply suppresses health restart
- **WHEN** Ping health fails while a firmware image apply is in progress
- **THEN** the slave does not restart for that health failure

### Requirement: Deferred radio apply failure trips Zigbee lost immediately
**The slave knows when RF / radio-apply is down.** When the slave has deferred radio work pending (permit-join, attribute read/write, cluster command, rebind, or equivalent device-control radio work) and that work cannot be applied (Zigbee coordinator not started when required, Zigbee lock not acquired in time for a required stack call, Search/permit-join cannot arm pairing blue blink / open join, or equivalent hard apply failure), the slave MUST mark Zigbee lost using the existing lost-Zigbee path (clear Zigbee-started for Ping) and MUST **reboot itself immediately**, including when the main loop does not return to its reboot check. That reboot MUST NOT run while a firmware image apply is in progress. Finding no Zigbee devices or receiving no end-device replies MUST NOT by itself be treated as Zigbee failure. The slave MUST NOT add a periodic Zigbee self-test / fake probe (including a once-per-minute test without real permit-join). The slave MUST NOT trip this solely during an intentional firmware-transfer quiet pause of deferred radio.

#### Scenario: No standing self-test probe
- **WHEN** the slave is running normally with no deferred apply failure
- **THEN** it does not run a periodic fake Zigbee self-test that is separate from real deferred radio work / server-born collect apply

#### Scenario: Lock miss on pending radio work
- **WHEN** deferred radio work is pending and apply cannot acquire the Zigbee lock before the timeout, and no firmware image apply is in progress
- **THEN** the slave marks Zigbee lost and reboots immediately, without waiting for the main loop

#### Scenario: Coordinator down with pending permit-join
- **WHEN** deferred permit-join is pending and the coordinator is not started, and no firmware image apply is in progress
- **THEN** the slave marks Zigbee lost and reboots immediately, without waiting for the main loop

#### Scenario: No devices found is not failure
- **WHEN** status collect / network work runs but no known Zigbee devices answer or none are found
- **THEN** the slave does not mark Zigbee lost for that empty result alone

#### Scenario: Quiet end devices do not trip lost
- **WHEN** status reads were applied on the air path but sleepy or offline devices do not reply
- **THEN** the slave does not mark Zigbee lost for missing end-device replies alone

#### Scenario: Firmware apply suppresses apply-failure reboot
- **WHEN** deferred radio apply fails while a firmware image apply is in progress
- **THEN** the slave does not reboot for that apply failure

## ADDED Requirements

### Requirement: Unregistered traffic outside Search does not interview
When the registry is ready and Search is closed, inbound Zigbee traffic from an IEEE that is not registered MUST NOT start a descriptor probe, identity read, status read, or any other outbound ZDO or ZCL interview. This covers every device kind and every inbound shape. Reports from registered devices MUST continue. The unregistered receive pulse MUST still run.

#### Scenario: Deleted device reports with Search closed
- **WHEN** the registry is ready, Search is closed, and a device that was removed from the registry sends any report or command
- **THEN** the slave sends no interview traffic to that IEEE, and reports from registered devices continue to be delivered

#### Scenario: Every inbound kind
- **WHEN** Search is closed and an unregistered IEEE sends an on/off, covering, IAS, measurement, write-attribute, or other cluster report
- **THEN** none of those reports start outbound interview

#### Scenario: Search still interviews a new joiner
- **WHEN** Search is open and an unregistered device joins
- **THEN** the slave still runs the existing join interview for that device

#### Scenario: Search blink after stray report
- **WHEN** an unregistered device has reported while Search was closed, and the operator then starts Search
- **THEN** the slave arms the existing blue pairing blink

### Requirement: Repeating MAC no-buffer restarts the slave
When Zigbee has been started and the Zigbee MAC logs `No buffer, handle it in the next iteration` repeatedly, the slave MUST restart itself without waiting for the main loop. One isolated line MUST NOT restart the slave. The restart MUST NOT run while a firmware image apply is in progress. A quiet period with no device reports, and without that repeating line, MUST NOT restart the slave. The slave MUST NOT use the task watchdog panic setting as this recovery.

#### Scenario: Repeating MAC line
- **WHEN** Zigbee has started, no firmware image apply is in progress, and that MAC line is logged repeatedly
- **THEN** the slave restarts itself without waiting for the main loop

#### Scenario: Single line does not restart
- **WHEN** that MAC line is logged once and does not continue
- **THEN** the slave does not restart for that single line

#### Scenario: Quiet mesh does not restart
- **WHEN** Zigbee has been started and no device reports arrive for a long time, health still passes, and that MAC line is not repeating
- **THEN** the slave does not restart

#### Scenario: Firmware apply suppresses MAC restart
- **WHEN** that MAC line is repeating while a firmware image apply is in progress
- **THEN** the slave does not restart for those lines
