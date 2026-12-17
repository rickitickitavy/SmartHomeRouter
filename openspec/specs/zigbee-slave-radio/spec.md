# zigbee-slave-radio Specification

## Purpose

Keeps the Zigbee coordinator on the slave independent of host Wi-Fi mode, after the host has pushed settings for that boot.

## Requirements

### Requirement: Zigbee independent of Wi-Fi mode
After the host has accepted a settings-applied result for the current slave boot, the slave SHALL keep the Zigbee coordinator running while powered and not in a fatal radio error, including while the host is in SoftAP, STA, or recovery AP. Until that settings apply, the slave SHALL run SPI and the RAM log only. The host SHALL NOT start a Zigbee radio on its own chip.

#### Scenario: Host in SoftAP
- **WHEN** the host is serving SoftAP (including recovery AP) and slave settings have been applied
- **THEN** the slave Zigbee coordinator remains up and continues to receive and send

#### Scenario: Host STA connected
- **WHEN** the host is joined to a router and slave settings have been applied
- **THEN** the slave Zigbee coordinator remains up and continues to receive and send

#### Scenario: Before settings
- **WHEN** the slave has booted but has not yet applied host `SET_SETTINGS`
- **THEN** it does not start the coordinator and only runs SPI plus the RAM log

### Requirement: Host Wi-Fi stays usable
With the two-chip split, the host SHALL run Wi-Fi (SoftAP or STA) without enabling IEEE 802.15.4 coexist on the host radio. Operator-visible services on the host (ping, HTTP web console, MQTT client) SHALL remain usable while the slave Zigbee radio is active.

#### Scenario: Web while mesh is up
- **WHEN** the slave coordinator is started and the host has a usable Wi-Fi interface
- **THEN** the host web console and ICMP to the host address remain reachable without requiring Zigbee to be stopped

### Requirement: One in-flight command per destination
The slave SHALL transmit at most one Zigbee on/off or write-attribute command at a time to a given IEEE and destination endpoint. While that command is in flight, a newer on/off or write-attribute for the same IEEE and endpoint SHALL replace the pending next command and SHALL NOT be put on the air until the in-flight command finishes or a send timeout expires. After finish or timeout, the slave SHALL send only that latest pending command, or none if none remains. Distinct endpoints of the same IEEE MAY have independent in-flight commands. Permit-join and other non-device-control radio work SHALL NOT be serialized behind this rule.

#### Scenario: Rapid ON then OFF
- **WHEN** the operator sends ON then OFF to the same IEEE and endpoint faster than the first command completes on air
- **THEN** the device receives at most the in-flight command plus a later OFF, and does not keep switching after OFF has been applied and in-flight work has finished

#### Scenario: Echo fades to last command
- **WHEN** ON and OFF are repeated several times to one endpoint and then commands stop
- **THEN** the device settles on the last commanded state and does not continue random ON/OFF from leftover earlier commands

#### Scenario: Two endpoints stay independent
- **WHEN** endpoint 1 is commanded OFF and endpoint 3 of the same IEEE is commanded ON before endpoint 1 completes
- **THEN** both destinations still receive their own commands

### Requirement: Classify device type from in-clusters
When the slave identifies a joining or newly bound device that is **not** already registered, it SHALL assign device type from the Zigbee **Application Device ID** in the ZDO Simple Descriptor response (Simple Descriptor Request `0x0004` / response `0x8004`) for a usable endpoint. Classification SHALL map that Device ID using the Home Automation / ZHA (and overlapping ZLO) Device ID table to the gateway’s stored type ids. In-clusters and out-clusters SHALL NOT be used to assign or merge device type. Manufacturer name, model, and friendly name SHALL NOT decide the type. If the Application Device ID is missing or not mapped, the type SHALL be `unknown`. The slave SHALL classify before or with the join report that the host uses for pairing search. For an IEEE already present in the registered device map, the slave SHALL keep the stored type (apply saved class) and SHALL NOT replace it from a new Simple Descriptor.

#### Scenario: Smart plug Device ID
- **WHEN** a new (unregistered) joining device’s Simple Descriptor reports Application Device ID `0x0051` (Smart Plug)
- **THEN** the slave classifies that IEEE as `onOff`

#### Scenario: On/Off light Device ID
- **WHEN** a new joining device’s Simple Descriptor reports Application Device ID `0x0100` (On/Off Light)
- **THEN** the slave classifies that IEEE as `onOff`

#### Scenario: Temperature sensor Device ID
- **WHEN** a new joining device’s Simple Descriptor reports Application Device ID `0x0302` (Temperature Sensor)
- **THEN** the slave classifies that IEEE with the temperature-measurement device type used by the gateway catalog

#### Scenario: IAS Zone Device ID
- **WHEN** a new joining device’s Simple Descriptor reports Application Device ID `0x0402` (IAS Zone)
- **THEN** the slave classifies that IEEE as `iasZone`

#### Scenario: Window covering Device ID
- **WHEN** a new joining device’s Simple Descriptor reports Application Device ID `0x0202` (Window Covering Device)
- **THEN** the slave classifies that IEEE as `windowCovering`

#### Scenario: Clusters alone do not set type
- **WHEN** a new joining device advertises in-cluster `0x0006` but Application Device ID is unmapped or absent
- **THEN** the slave classifies that IEEE as `unknown` (clusters MUST NOT fill type)

#### Scenario: Registered type is frozen
- **WHEN** an IEEE is already registered as `onOff` and a later Simple Descriptor would map to another type
- **THEN** the slave keeps type `onOff`

### Requirement: Application Device ID map covers HA and ZLO ids
The slave SHALL map at least these Application Device IDs to gateway types for new devices: On/Off family (`0x0000`, `0x0002`, `0x0009`, `0x0051`, `0x0100`, `0x0103`, `0x010A`, and other On/Off-equivalent HA/ZLO ids used by the product) → `onOff`; dimmable / level / color light and switch ids that the product treats as level or color classes → the corresponding catalog types; shade / window covering ids (`0x0200`–`0x0203`) → `windowCovering`; thermostat `0x0301` → thermostat catalog type; temperature sensor `0x0302` → temperature-measurement catalog type; IAS Zone `0x0402` → `iasZone`. Unlisted Device IDs SHALL map to `unknown` until explicitly added.

#### Scenario: Unlisted Device ID
- **WHEN** Application Device ID is `0x0008` (Range Extender) and no product mapping exists
- **THEN** type is `unknown`

### Requirement: Coordinator start reads current device status
After the slave Zigbee coordinator has started with host settings, and the registered Zigbee devices for that boot are on the slave, the slave SHALL request current status from every registered device it knows. For `onOff`, it SHALL read On/Off (`0x0006` / `0x0000`) on each usable channel endpoint for that device, including every endpoint from 1 through `channels` when `channels` is 2–16. Each answer SHALL be reported with the endpoint that sent it and SHALL NOT be applied to a different channel. Requesting several endpoints of the same device in that boot pass SHALL still obtain an answer for each endpoint that responds. For `iasZone`, it SHALL read the type’s current zone status. For `windowCovering`, it SHALL read the type’s current covering status. When a registered device advertises Power Configuration (`0x0001`), the slave SHALL also read Battery Percentage Remaining. Sleepy devices that do not answer SHALL leave cached status empty; the coordinator start SHALL still complete. Reads SHALL use the same inbound report path as unsolicited reports. The boot pass SHALL NOT stop after the first registered record if later records for that boot are still being applied.

#### Scenario: Switch after start
- **WHEN** the coordinator starts and a registered `onOff` device with `channels` `1` answers ON
- **THEN** the host receives an `ON` report for that IEEE so the Devices table can show a light circle

#### Scenario: Multi-channel after start
- **WHEN** the coordinator starts and a registered `onOff` device has `channels` `3`
- **THEN** the slave reads On/Off on endpoints 1, 2, and 3

#### Scenario: Four-channel relay channels 1 and 3
- **WHEN** the coordinator starts, a registered `onOff` device has `channels` `4`, endpoints 1 and 3 answer ON, and endpoints 2 and 4 answer OFF
- **THEN** the host receives ON for endpoints 1 and 3 and OFF for endpoints 2 and 4

#### Scenario: Unanswered channel stays unset
- **WHEN** endpoint 1 of a `channels` `4` `onOff` device has answered ON and endpoint 3 has not answered yet
- **THEN** the host has no ON status for endpoint 3

#### Scenario: Battery-capable device
- **WHEN** the coordinator starts and a registered device advertises in-cluster `0x0001` and answers 67 percent
- **THEN** the host receives a battery report that decodes to 67 percent

#### Scenario: Sleepy no answer
- **WHEN** the coordinator starts and a registered device does not answer the read
- **THEN** the coordinator remains running and that device’s status and battery stay unknown until a later report

### Requirement: Radio sends cluster-specific ZCL commands
When the slave executes a host cluster-command request, it SHALL send a cluster-specific ZCL command (not a write-attribute and not On/Off cluster-specific unless that cluster and command were given) to the given IEEE and endpoint. One in-flight device-control command per IEEE and endpoint SHALL include this send the same way as on/off and write-attribute. A missing short address SHALL fail that send without stopping the coordinator.

#### Scenario: Window covering move
- **WHEN** the slave is asked to send cluster `0x0102` command `0x00` to a known short address and endpoint
- **THEN** that device receives the Up/Open covering command on the air

#### Scenario: No short address
- **WHEN** the slave is asked to send a cluster command to a registered IEEE that has no short address
- **THEN** the coordinator stays up and that command is not delivered

### Requirement: ZCL send uses a timed Zigbee lock
When the slave sends a cluster-specific ZCL command for a host device-control request, it MUST acquire the Zigbee stack lock with a finite timeout. If the lock is not obtained in time, that send MUST fail without stopping the coordinator and MUST leave SPI drain and the slave main loop able to continue. The slave MUST NOT wait forever on that lock for this path.

#### Scenario: Lock busy fails one send
- **WHEN** a host cluster-command request runs while the Zigbee lock is held longer than the send timeout
- **THEN** that send fails, the coordinator keeps running, and later SPI or radio work can still proceed

#### Scenario: Lock free sends command
- **WHEN** a host cluster-command request runs and the Zigbee lock is available within the timeout
- **THEN** the slave sends the cluster-specific ZCL command as before
### Requirement: ZigBee settings apply without host restart

When the host persists new Zigbee CHANNEL or PERMIT_JOIN_ON_BOOT_SEC values from the console, the host MUST push those settings to the radio slave and the slave MUST apply them without restarting the host/router. If the Zigbee coordinator is already running on the slave, the slave MUST still apply the new channel (and related settings) rather than ignoring a second settings push.

#### Scenario: Channel change while radio running

- **WHEN** the Zigbee coordinator is already running and the operator saves a new valid CHANNEL
- **THEN** the host does not restart and the slave radio uses the new channel

#### Scenario: Permit-join on boot stored

- **WHEN** the operator saves a new PERMIT_JOIN_ON_BOOT_SEC value
- **THEN** the value is persisted and delivered to the slave without a host restart

### Requirement: Basic cluster reports stay off the channel-status path
When the slave receives a ZCL Basic (`0x0000`) attribute report or read response for a usable endpoint, it MUST log and pulse inbound traffic as today. ManufacturerName (`0x0004`) and ModelIdentifier (`0x0005`) MUST still update bound-device identity. The slave MUST NOT forward Basic attributes (including ApplicationVersion `0x0001`, ZCLVersion, stack/HW version, or other Basic attrs) onto the host channel-status / light-state path as `ON`/`OFF` or as shaped `cl=/attr=/val=` status text.

#### Scenario: ApplicationVersion does not become status traffic
- **WHEN** a registered On/Off device reports Basic ApplicationVersion `attr=0x0001` with value `0x53`
- **THEN** the slave does not send that value to the host as a channel status message (no `cl=0x0000,attr=0x0001,…` status body and no `ON`/`OFF` substitution from that attr)

#### Scenario: ManufacturerName still updates identity
- **WHEN** a device answers Basic ManufacturerName during identity read
- **THEN** the slave still stores that manufacturer string on the bound device as before

### Requirement: Opposite On/Off reports reach the host
When the slave receives an On/Off (`0x0006` / `0x0000`) attribute report for a usable device endpoint, it SHALL forward that report to the host as `ON` or `OFF` matching the value when it differs from the last value forwarded for that IEEE and endpoint. Within the status-hold window, the slave MAY suppress only a report whose value equals that last forwarded value. The slave MUST NOT suppress a report solely because it differs from the last forwarded value.

#### Scenario: Rapid physical ON then OFF
- **WHEN** a registered `onOff` device reports On/Off `1` then, within a few seconds, reports On/Off `0` on the same endpoint
- **THEN** the host receives both an `ON` report and an `OFF` report for that IEEE and endpoint

#### Scenario: Repeated toggles keep publishing both sides
- **WHEN** that same endpoint reports `1`, `0`, `1`, `0` in succession within the status-hold window
- **THEN** the host receives `ON`, `OFF`, `ON`, `OFF` in that order

#### Scenario: Duplicate same status may be suppressed
- **WHEN** that same endpoint reports On/Off `1` and then reports On/Off `1` again within the status-hold window with no intervening opposite value
- **THEN** the slave MAY omit forwarding the second `ON` to the host

### Requirement: Deferred outgoing device-command table holds 128 slots
The slave MUST retain a deferred outgoing Zigbee device-control table of at least **128** distinct IEEE and destination-endpoint slots. Newer commands for an existing IEEE+endpoint MUST replace that slot. A new destination MUST NOT be allocated when the table is already full. One-in-flight-per-destination radio rules are unchanged.

#### Scenario: One hundred twenty-eight distinct destinations deferred
- **WHEN** the host delivers deferred device-control commands for 128 different IEEE+endpoint pairs before the radio has drained them
- **THEN** the slave retains all 128 deferred destinations without rejecting the 128th for capacity

#### Scenario: One hundred twenty-ninth distinct destination rejected
- **WHEN** the deferred table already holds 128 distinct IEEE+endpoint destinations and a device-control command arrives for a new IEEE+endpoint
- **THEN** the slave does not allocate a 129th slot and does not put that new destination’s command into the deferred table

#### Scenario: Same destination still replaces
- **WHEN** the deferred table is full at 128 destinations and a newer on/off arrives for an IEEE+endpoint that already has a deferred slot
- **THEN** that slot’s deferred payload is replaced with the newer command

### Requirement: Coordinator TX power is explicitly 20 dBm
After the slave Zigbee coordinator has started successfully for the current boot, the slave MUST set IEEE 802.15.4 transmit power to **+20 dBm** via the Zigbee stack TX-power API (`esp_zb_set_tx_power` or equivalent). The slave MUST NOT leave TX power solely to an implicit stack default. The slave SHOULD log the configured TX power (and read-back when the stack provides it) at info level. This requirement does not require a settings UI or a persisted power preference.

#### Scenario: Power set after successful start
- **WHEN** `Zigbee.begin` for the coordinator succeeds on the slave
- **THEN** the slave sets TX power to +20 dBm before coordinator start is reported as complete to the rest of the firmware

#### Scenario: Start failure leaves radio unused
- **WHEN** `Zigbee.begin` for the coordinator fails
- **THEN** the slave does not claim a successful TX-power configuration for that boot and does not start the coordinator

#### Scenario: Operator can see power in the log
- **WHEN** the coordinator has started and TX power has been set
- **THEN** the slave log includes an info line that states the TX power in dBm (including the value returned by a get API when available)

### Requirement: Seed short↔IEEE from synced last-known short
When the slave applies a registered Zigbee device sync entry that includes a usable last-known NWK short (non-zero and not `0xFFFF`), the slave SHALL associate that short with that IEEE in its runtime short↔IEEE map before or as it queues boot status reads. This SHALL apply to every registered Zigbee device kind using the same registry sync path. The slave SHALL NOT require the Zigbee stack neighbor table to already contain that mapping.

#### Scenario: After reboot with stored short
- **WHEN** the host syncs a registered sensor IEEE with last-known short `0xDBBC` after coordinator start
- **THEN** the slave can resolve short `0xDBBC` to that IEEE without a new join

#### Scenario: Unknown short skipped
- **WHEN** a sync entry has last-known short `0`
- **THEN** the slave does not invent a short mapping for that IEEE from the sync alone

### Requirement: Resolve report IEEE from last-known short map
When a Zigbee attribute or zone report arrives with a short source and the stack has no usable IEEE for that short, the slave SHALL resolve IEEE from its runtime short↔IEEE map (including last-known seeds) before forwarding. On success it SHALL send that IEEE with the short; on failure it MAY send an all-zero IEEE. This applies to every device kind on the shared report path.

#### Scenario: Sleepy report after coordinator reboot
- **WHEN** a registered device reports humidity on short `0xDBBC` after a coordinator reboot and the stack IEEE table misses that short, but the slave has last-known short `0xDBBC` for that IEEE
- **THEN** the host receives the report with that IEEE (not all zeros) and can map it to the registered device

#### Scenario: Truly unknown short stays unmapped
- **WHEN** a report arrives on a short that is not in the slave short↔IEEE map and the stack has no IEEE
- **THEN** the forwarded report has an all-zero IEEE

### Requirement: Slave immediate rebind uses known short and endpoints
When the slave receives a rebind request for a registered IEEE and has a usable NWK short for that IEEE, it SHALL attempt coordinator-initiated ZDO bind for that device’s usable endpoints. This SHALL cover every Zigbee device kind on the shared join/bind path. On success the slave SHALL refresh its bound-device identity for that IEEE the same way a successful join bind does.

#### Scenario: Immediate bind with stored short
- **WHEN** a registered IEEE has usable short `0xA369` and a usable endpoint and rebind is requested
- **THEN** the slave attempts ZDO bind for that IEEE without requiring a new Search delete cycle

#### Scenario: Success updates bound identity
- **WHEN** immediate ZDO bind succeeds for a registered IEEE
- **THEN** the slave can address that IEEE through its bound/registered control path without deleting the registry entry

### Requirement: Slave pairing fallback clears bind cache for the IEEE
When immediate rebind cannot start or fails, the slave SHALL remove that IEEE from the Arduino switch bind-device cache (so a later device announce is not skipped as already bound), SHALL open permit-join for a finite pairing window, and SHALL keep the IEEE in the registered-device map. A later successful announce/bind for that IEEE SHALL restore bound identity while leaving the registered record intact.

#### Scenario: Fallback opens join window
- **WHEN** immediate rebind fails for a registered IEEE
- **THEN** the slave opens permit-join and that IEEE remains registered

#### Scenario: Re-announce can bind again
- **WHEN** pairing fallback has cleared the switch bind cache for that IEEE and the device announces during the open window
- **THEN** the coordinator bind path can run again for that IEEE without the operator deleting the registered device

### Requirement: Non-callback Zigbee APIs require the Zigbee lock
On the slave, any Zigbee SDK / ZBOSS API call made from a context that is **not** a Zigbee stack callback (including Arduino `loop`, deferred SPI→radio handlers, and Ping health) MUST be preceded by a successful `esp_zb_lock_acquire` with a finite timeout and MUST release the lock afterward. Zigbee stack callbacks that Espressif already runs on the Zigbee task MUST NOT re-acquire that lock. If acquire fails, the slave MUST NOT call the Zigbee API for that operation and MUST fail that operation soft (coordinator remains running unless a separate health rule trips).

#### Scenario: Neighbor walk under lock
- **WHEN** `dispatch` refreshes registered shorts or pairing neighbor shorts from the NWK neighbor table
- **THEN** those neighbor/address API calls run only while the Zigbee lock is held

#### Scenario: Failed lock skips ZDO
- **WHEN** a Simple Descriptor or Active Endpoints request cannot acquire the Zigbee lock before the timeout
- **THEN** the slave does not invoke the ZDO request API unlocked and does not treat that probe as sent

#### Scenario: ZCL send still timed
- **WHEN** the slave sends a ZCL packet from a non-callback path
- **THEN** it uses a finite lock timeout and releases the lock after the send attempt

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

### Requirement: Deferred radio apply failure trips Zigbee lost immediately
**The slave knows when RF / radio-apply is down.** When the slave has deferred radio work pending (permit-join, attribute read/write, cluster command, rebind, or equivalent device-control radio work) and that work cannot be applied (Zigbee coordinator not started when required, Zigbee lock not acquired in time for a required stack call, Search/permit-join cannot arm pairing blue blink / open join, or equivalent hard apply failure), the slave MUST mark Zigbee lost using the existing lost-Zigbee path (clear Zigbee-started for Ping) and MUST **reboot itself immediately**. Finding no Zigbee devices or receiving no end-device replies MUST NOT by itself be treated as Zigbee failure. The slave MUST NOT add a periodic Zigbee self-test / fake probe (including a once-per-minute test without real permit-join). The slave MUST NOT trip this solely during an intentional firmware-transfer quiet pause of deferred radio.

#### Scenario: No standing self-test probe
- **WHEN** the slave is running normally with no deferred apply failure
- **THEN** it does not run a periodic fake Zigbee self-test that is separate from real deferred radio work / server-born collect apply

#### Scenario: Lock miss on pending radio work
- **WHEN** deferred radio work is pending and apply cannot acquire the Zigbee lock before the timeout
- **THEN** the slave marks Zigbee lost and reboots immediately

#### Scenario: Coordinator down with pending permit-join
- **WHEN** deferred permit-join is pending and the coordinator is not started
- **THEN** the slave marks Zigbee lost and reboots immediately

#### Scenario: No devices found is not failure
- **WHEN** status collect / network work runs but no known Zigbee devices answer or none are found
- **THEN** the slave does not mark Zigbee lost for that empty result alone

#### Scenario: Quiet end devices do not trip lost
- **WHEN** status reads were applied on the air path but sleepy or offline devices do not reply
- **THEN** the slave does not mark Zigbee lost for missing end-device replies alone

### Requirement: Boot join window is host-triggered, not slave-automatic
After a slave boot or self-reboot, the slave SHALL NOT open the Zigbee join window by itself. After host settings are applied and the slave Zigbee coordinator starts, the host master SHALL send one permit-join using current local `permitJoinOnBootSec`, once per slave boot cycle, in Main and Extender roles. `0` keeps the window closed; settings re-push/ping without a new boot SHALL NOT reopen it, and an open manual Search SHALL NOT be overridden.

#### Scenario: Host opens boot join after Zigbee starts
- **WHEN** the slave boots, applies host settings with a nonzero `permitJoinOnBootSec`, and starts the Zigbee coordinator
- **THEN** the slave does not open the join window during coordinator start; after Zigbee reports started the host sends the permit-join command and the slave opens the configured window with pairing LED/join-close behavior

#### Scenario: Extender self-reboot opens host-triggered join window
- **WHEN** an Extender slave self-reboots and later reports Zigbee started
- **THEN** the Extender host sends permit-join using its effective local (including Main-pushed) `permitJoinOnBootSec` value and the join window opens

#### Scenario: Zero disables boot join
- **WHEN** `permitJoinOnBootSec` is `0` and the slave Zigbee starts
- **THEN** no permit-join command is sent and the join window stays closed

#### Scenario: Settings re-push does not reopen join
- **WHEN** settings are re-pushed or periodic ping/status reports arrive without a new slave boot
- **THEN** the host does not send another boot permit-join command

#### Scenario: Manual Search is not overridden
- **WHEN** a manual Search/join window is already open when the slave starts
- **THEN** the host skips the boot join trigger and preserves the manual window state

### Requirement: Permit-join success only after deferred apply
When the slave receives a host permit-join command (Search open or close), it MUST NOT signal command success to the host at the moment the command is only queued as deferred work. It MUST signal success only after deferred apply has completed the open or close network path. For a non-zero open window, that apply MUST include arming the existing pairing / blue blink hold used for Search. If apply cannot complete, the slave MUST signal command **failure** to the host and MUST follow the deferred-apply Zigbee-lost rule above.

#### Scenario: Search open arms blink then succeeds
- **WHEN** the host sends permit-join with a non-zero window and deferred apply runs successfully
- **THEN** the slave arms pairing/blue blink, opens the join window, and only then reports permit-join success

#### Scenario: Apply failure reports error
- **WHEN** deferred permit-join apply cannot run
- **THEN** the slave reports permit-join failure to the host and marks Zigbee lost per the rule above

### Requirement: Permit-join open/close uses Zigbee lock
When the slave applies deferred permit-join open or close from a non-callback context, it MUST acquire the Zigbee lock with a finite timeout before calling the stack open/close network API. If acquire fails, it MUST NOT call that API unlocked and MUST treat the apply as failed.

#### Scenario: Lock miss fails apply
- **WHEN** deferred permit-join cannot acquire the Zigbee lock before the timeout
- **THEN** the slave does not call open/close network unlocked and treats apply as failed
