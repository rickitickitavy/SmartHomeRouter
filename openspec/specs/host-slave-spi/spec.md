# host-slave-spi Specification

## Purpose

Defines the SPI link so the host can command Zigbee send/receive on the slave and learn about radio events without sharing an RF path.

## Requirements

### Requirement: Host is SPI master
The host SHALL be the SPI master. The slave SHALL be the SPI slave. The link SHALL use a dedicated chip-select and a slave-to-host ready signal so the host can poll or clock out queued slave messages.

#### Scenario: Idle link
- **WHEN** both chips have completed boot and the SPI wires are connected
- **THEN** the host can enqueue a framed request and later receive a framed response or a queued event without the caller blocking on the wire

### Requirement: All master–slave interactions are asynchronous
The host SHALL NOT block Wi-Fi, MQTT, the web console, CLI, or the host service loop waiting for an SPI transfer or a slave result. Callers SHALL enqueue a command (with a sequence id) and learn the outcome later via a completion or event. The slave SHALL NOT block the Zigbee stack on SPI: inbound frames SHALL be queued from the SPI path and executed later; outbound frames SHALL be queued and signalled on IRQ. A missing or late slave reply SHALL surface as an asynchronous timeout or error, not a synchronous wait.

#### Scenario: Host command from MQTT
- **WHEN** an MQTT or CLI handler needs a Zigbee action
- **THEN** it only queues the SPI command and returns, and a later host callback or event applies `CMD_RESULT`, `ERR`, or timeout

#### Scenario: Slave handles command without stalling radio
- **WHEN** the host clocks a command into the slave
- **THEN** the SPI path only queues the frame, Zigbee work runs afterward, and any reply is queued for the host to pull when IRQ is asserted

### Requirement: Framed Zigbee commands and events
The SPI protocol SHALL carry host-to-slave commands that send Zigbee data or coordinator control (including permit-join and on/off-style device commands the host already exposes). The protocol SHALL carry slave-to-host messages for received Zigbee payloads, join/leave, and command results. Frames SHALL include a length and an integrity check so a truncated or corrupted transfer is discarded.

#### Scenario: Host sends a command
- **WHEN** the host needs to transmit or control Zigbee
- **THEN** it enqueues one framed command for the SPI master task and later receives a framed result or error matched by sequence id

#### Scenario: Slave reports inbound data
- **WHEN** the slave receives Zigbee data or a coordinator event
- **THEN** it queues a framed message and asserts the ready signal until the host has clocked the frame out

### Requirement: Slave has no product logic
The slave SHALL NOT apply settings, MQTT, or web business rules. It SHALL only execute radio send/receive and the SPI protocol. The host SHALL own mapping to MQTT topics, settings, and the operator UI.

#### Scenario: Incoming device report
- **WHEN** a Zigbee device reports state to the slave
- **THEN** the slave forwards the report over SPI and the host performs MQTT publish and any other product handling

### Requirement: Settings live only on the host
The host SHALL be the only store for product settings. The slave SHALL NOT write product settings to EEPROM, NVS, or LittleFS. After the slave signals ready, the host SHALL enqueue a settings frame (channel, permit-join default, and any other radio fields the coordinator needs) before it treats the link as in normal work.

#### Scenario: Host boot settings push
- **WHEN** the host has seen `SLAVE_READY` after reset
- **THEN** it enqueues `SET_SETTINGS` and enters normal Zigbee command work only after an asynchronous settings-accepted result

#### Scenario: Slave power-loss
- **WHEN** the slave reboots and loses RAM settings
- **THEN** it waits for a new host `SET_SETTINGS` and does not recover a local settings file

### Requirement: Host resets the slave first then brings it up
The host SHALL drive a reset line to the slave EN pin (active-low pulse) using the host GPIO assigned as `PIN_SLAVE_RST` on the ESP32-S3 pin map (design: GPIO **9**). The **first** step of host init SHALL be that pulse in **sync** mode: assert reset, wait the pulse width, and release reset before Wi-Fi, the web console, MQTT, LittleFS, or the host SPI task start. The host SHALL NOT finish that first pulse from the SPI pump task. On **every** host boot the host SHALL perform that first-step pulse. The host SHALL NOT skip it because the slave already asserts the ready line, because IRQ is already high, or because the slave still answers from a previous run. After release, the host SHALL wait for `SLAVE_READY` without blocking Wi-Fi, MQTT, web, or the host service loop. If `SLAVE_READY` does not arrive within the ready timeout, the host SHALL pulse reset again and wait again. Those later retries SHALL NOT use blocking delays.

#### Scenario: Slave ready then configure
- **WHEN** the host starts and has completed the first-step slave reset
- **THEN** it continues other host work and, when `SLAVE_READY` arrives, pushes settings and then accepts normal Zigbee operations

#### Scenario: Ready timeout
- **WHEN** the ready timeout elapses with no `SLAVE_READY`
- **THEN** the host pulses slave reset again and resumes waiting without blocking the host service loop

#### Scenario: Host boot always resets a live slave
- **WHEN** the host boots (including a warm restart) and the slave is still running from before
- **THEN** the host still performs the first-step reset pulse and does not skip it because the slave already looks ready

#### Scenario: Reset is the first host-init step
- **WHEN** the chip starts in the host role
- **THEN** the slave reset pulse is completed before Wi-Fi, the web console, MQTT, or the host SPI task start

### Requirement: Inter-chip SPI pins on the host
The ESP32-S3 host SHALL use the following GPIOs for the inter-chip link unless a later ADR supersedes the map: SPI SCK **12**, MOSI **11**, MISO **13**, CS **10**, IRQ **14**, slave EN/reset **9**. The host SHALL NOT use GPIOs reserved for octal flash/PSRAM (typically 26–37) for these signals.

#### Scenario: Host SPI master wiring
- **WHEN** the host boots as SPI master
- **THEN** it drives CS/SCK/MOSI and samples MISO/IRQ on the GPIOs listed above

### Requirement: Slave pushes logs immediately; host stores both
The slave SHALL enqueue a log event to the host as soon as a line is written. That event SHALL use the **same** IRQ + SPI path as Zigbee data (`ATTR_REPORT`, join/leave, `CMD_RESULT`): same frame format, same slave outbound queue, same GPIO10 ready line, same host SPI task. No extra UART, wire, or pull API. The host SHALL append both host-origin and slave-origin lines into one in-memory log of 65536 characters with wrap (oldest overwritten). Every stored line SHALL include a date-time and a source label that marks slave lines as slave (host lines labeled host). Date-time SHALL use NTP wall clock when the host has it; otherwise the host local timer (boot-based clock). The host SHALL send time to the slave (with settings and later syncs) so the slave can stamp lines before sending; if the slave has no sync yet it SHALL stamp with its local timer and the host SHALL still store the line with a host clock time if needed to keep a date-time on the record.

#### Scenario: Immediate slave line
- **WHEN** the slave logger writes a line
- **THEN** it pushes a `LOG_RECORD` onto the same outbound SPI queue as Zigbee events, asserts IRQ if needed, and the host SPI task later stores the line in the shared 64 KiB log with a slave label and a date-time

#### Scenario: Host line
- **WHEN** the host logger writes a line
- **THEN** the same 64 KiB log gets a host-labeled record with a date-time

#### Scenario: Rotation
- **WHEN** the host log exceeds 65536 characters
- **THEN** new characters overwrite the oldest in that host buffer

#### Scenario: NTP clock
- **WHEN** NTP has set the host clock
- **THEN** new records use that wall-clock date and time

#### Scenario: Local timer clock
- **WHEN** NTP is not available
- **THEN** new records use the local timer clock and still include a date and time field

### Requirement: Device commands carry destination endpoint and message
A host-to-slave device command SHALL include the destination IEEE, the destination Zigbee endpoint, and the command message text. The slave SHALL address that endpoint. When the message is an on/off/toggle command the slave SHALL send the matching ZCL on/off. The slave SHALL NOT substitute a different cached bind endpoint when a usable endpoint was provided.

#### Scenario: Command endpoint 4
- **WHEN** the host enqueues a command for an IEEE with endpoint 4 and message `off`
- **THEN** the slave transmits off to endpoint 4 of that IEEE

#### Scenario: Two gangs independently
- **WHEN** the host enqueues `off` for endpoint 1 and `on` for endpoint 3 of the same IEEE
- **THEN** the slave addresses endpoint 1 for the first command and endpoint 3 for the second

### Requirement: Attribute reports carry the device message text
A slave-to-host attribute or zone report SHALL include IEEE, source endpoint, short address, RSSI of that packet, and the message text to publish. The host SHALL use that text as the MQTT payload body (after any channels mapping).

#### Scenario: IAS report
- **WHEN** the slave reports `LEAK` from an endpoint
- **THEN** the host receives that message text with that endpoint

#### Scenario: RSSI on report
- **WHEN** the slave reports from an IEEE with RSSI −55 dBm
- **THEN** the host receives −55 dBm with that IEEE

### Requirement: Host can command a ZCL write attribute
The SPI protocol SHALL carry a host-to-slave write-attribute command that includes destination IEEE, destination endpoint, cluster id, attribute id, ZCL data type, and value. The slave SHALL transmit a ZCL write-attribute to that destination. The slave SHALL NOT substitute a different cached bind endpoint when a usable endpoint was provided. The slave SHALL NOT decide write versus on/off from MQTT or device settings; it SHALL execute the framed write as given.

#### Scenario: Write on/off attribute
- **WHEN** the host enqueues a write-attribute for an IEEE with endpoint 2, cluster `0x0006`, attribute `0x0000`, type unsigned 8-bit, value `1`
- **THEN** the slave transmits that write to endpoint 2 of that IEEE

#### Scenario: Usable endpoint is honored
- **WHEN** the host enqueues a write-attribute with endpoint 4 and the slave has a different cached bind endpoint for that IEEE
- **THEN** the slave addresses endpoint 4

### Requirement: Slave signals join window closed
When the slave permit-join / pairing window ends (timer or explicit close), the slave SHALL notify the host over SPI. The host SHALL treat pairing as inactive after that event so the console can enable Search again.

#### Scenario: Window expires
- **WHEN** the slave join window duration elapses while Search is running
- **THEN** the host learns pairing is inactive without the operator closing the dialog

### Requirement: Inbound Zigbee packets carry last RSSI
A slave-to-host inbound Zigbee packet used for device reports SHALL include RSSI of that packet. The host SHALL store that RSSI as the last received signal for that IEEE until a later packet replaces it.

#### Scenario: Report includes RSSI
- **WHEN** the slave forwards an attribute report from an IEEE with RSSI −70 dBm
- **THEN** the host stores −70 dBm as last signal for that IEEE

### Requirement: Latest device control command wins per destination
When the host has not yet delivered a device-control command (`on/off`-style or write-attribute) to the slave for a given IEEE and destination endpoint, a newer device-control command for that same IEEE and endpoint SHALL replace the pending one. The host SHALL NOT keep a FIFO of opposite ON and OFF (or mixed on/off and write-attribute) for that destination. Commands for other IEEE values, other endpoints, or non-device-control SPI commands SHALL remain queued independently. The slave SHALL likewise keep only the latest deferred device-control command per IEEE and endpoint until the radio path accepts it.

#### Scenario: Host queue of ON then OFF
- **WHEN** the host enqueues ON and then OFF for the same IEEE and endpoint before the slave has taken the first command
- **THEN** the slave is given OFF for that destination and is not given a leftover ON after OFF

#### Scenario: Mixed write and on/off
- **WHEN** the host enqueues a write-attribute and then an on/off command for the same IEEE and endpoint before the first is delivered
- **THEN** only the later on/off command is delivered for that destination

#### Scenario: Other destinations stay queued
- **WHEN** the host enqueues OFF for IEEE A endpoint 1 and ON for IEEE B endpoint 1
- **THEN** both commands remain and each destination still receives its own command

### Requirement: Join event carries classified device type
`SpiEvtDeviceJoin` SHALL include the slave’s classified device type for that IEEE after the existing IEEE, NWK, endpoint, manufacturer, and model fields. The type SHALL be one of `unknown`, `onOff`, `iasZone`, or `windowCovering`. A host that receives a join without a type field SHALL treat the type as `unknown`.

#### Scenario: Join with type
- **WHEN** the slave reports a join for an IEEE classified as `onOff`
- **THEN** the host found-device record for that IEEE has type `onOff`

#### Scenario: Short join frame
- **WHEN** a join frame arrives without a type field
- **THEN** the host stores type `unknown` for that found IEEE

### Requirement: Device sync carries persisted device type
`SpiCmdSetDevice` and the slave device dump SHALL include the stored device type as the byte immediately after the full-control/debug flags byte (the same offset as today’s type byte). When a last-known NWK short is present, it SHALL follow the type byte as specified by the last-known short sync requirement; the type byte SHALL NOT move. A shorter legacy entry that ends at the type byte SHALL leave type as parsed and short as `0`. A shorter legacy entry without a type field SHALL leave type as `unknown` unless the host already has a known type for that IEEE, in which case the host SHALL keep the known type.

#### Scenario: Dump round-trips type
- **WHEN** a registered device has type `windowCovering` and the slave dumps the registry
- **THEN** the host list after pull still has type `windowCovering`

#### Scenario: Type offset unchanged with short trailer
- **WHEN** a sync entry includes both type `onOff` and last-known short `0x1234`
- **THEN** the type byte is still at the pre-short offset and decodes as `onOff`

### Requirement: Device sync carries last-known NWK short
`SpiCmdSetDevice` and the slave device dump SHALL include the registered device’s last-known NWK short as two little-endian bytes immediately after the persisted device-type byte. A shorter legacy entry that ends at the type byte SHALL be treated as last-known short `0`. Short `0` or `0xFFFF` SHALL mean unknown on the wire.

#### Scenario: Sync round-trips short
- **WHEN** a registered Zigbee device has last-known short `0xA369` and the host syncs that entry to the slave
- **THEN** the slave receives short `0xA369` for that IEEE in the sync entry

#### Scenario: Legacy sync without short
- **WHEN** a sync entry arrives that ends at the type byte with no short field
- **THEN** the receiver treats last-known short as `0` for that entry

### Requirement: Host can send firmware to the slave over SPI

The SPI protocol SHALL carry a host-to-slave firmware-update sequence: begin, data chunks that fit in a single framed payload, and end. Each command SHALL use the existing framed length and integrity check. The host SHALL enqueue those commands asynchronously and SHALL NOT block Wi-Fi, HTTP, MQTT, or `loop` waiting for the whole image to transfer. A missing or late slave reply SHALL abort the firmware-update sequence. The slave SHALL write received firmware to its inactive application slot. On a successful end, the slave SHALL commit that slot and restart into the new application. On failure, the slave SHALL leave its running application unchanged and SHALL NOT restart.

#### Scenario: Chunked transfer

- **WHEN** the host sends a firmware image larger than one SPI payload
- **THEN** the slave receives it as multiple chunks and, after a successful end, restarts into that image

#### Scenario: Failed chunk aborts

- **WHEN** a firmware chunk is corrupted or the slave times out during an in-progress firmware update
- **THEN** the slave does not commit a new application and the host treats the firmware update as failed

### Requirement: Slave keeps SPI exclusive during OTA image transfer

While the slave is applying a host firmware-OTA image (from SPI begin through apply/commit until restart), the slave SHALL treat the SPI link as exclusive for that transfer. On OTA begin the slave SHALL clear its outbound SPI event queue and any deferred Zigbee radio command queue. For the rest of the applying window the slave SHALL NOT enqueue log records, attribute reports, join/leave, device/user map dumps, or other non-result slave-to-host events onto SPI, SHALL NOT stash or apply new deferred Zigbee radio commands from host frames, and SHALL NOT run Zigbee dispatch work from the main loop. The slave MAY still send OTA command-result frames required by the begin/chunk/end protocol. The SPI begin/chunk/end framing and integrity check SHALL remain unchanged.

#### Scenario: Begin clears pending traffic

- **WHEN** the host sends a firmware-OTA begin frame
- **THEN** the slave drops queued outbound SPI events and clears deferred Zigbee radio commands before accepting the image transfer

#### Scenario: No log or Zigbee events during transfer

- **WHEN** the slave is applying a firmware-OTA image and a log line or Zigbee attribute report would otherwise be sent to the host
- **THEN** that event is dropped and does not appear on SPI until after the transfer window ends

#### Scenario: OTA results still flow

- **WHEN** the host sends firmware-OTA chunk or end frames during the exclusive transfer
- **THEN** the slave still replies with command-result frames for those OTA commands

### Requirement: Attribute reports update last status and battery
A slave-to-host attribute or zone report SHALL continue to include IEEE, source endpoint, short address, RSSI, and message text. The host SHALL cache the message against that IEEE and `ep` as last status, except when the message is a battery report (`BATTERY <percent>` from cluster `0x0001` attribute Battery Percentage Remaining) or a Basic-cluster (`0x0000`) report (including ApplicationVersion `attr=0x0001` and other Basic identity/metadata attributes delivered as `cl=/attr=/val=`). A battery report SHALL update last battery percent for that IEEE and SHALL NOT replace per-endpoint on/off or zone status. A Basic report SHALL NOT replace per-endpoint channel status. When the host receives a converted `cl=/attr=/val=` report whose text is not a discrete channel token (`ON`, `OFF`, `LEAK`, `DRY`, `UP`, `DOWN`, `STOPPED`) and that endpoint already holds a discrete token, the host SHALL keep the existing discrete status (and MAY still cache reportable values). The slave SHALL NOT persist last status or battery.

#### Scenario: On/off report caches endpoint
- **WHEN** the slave reports `ON` from endpoint 3
- **THEN** the host last status for that IEEE endpoint 3 is `ON`

#### Scenario: Battery does not overwrite channel state
- **WHEN** endpoint 1 last status is `OFF` and a later battery report arrives for that IEEE
- **THEN** last battery is the decoded percent and endpoint 1 status remains `OFF`

#### Scenario: Basic ApplicationVersion does not overwrite channel state
- **WHEN** endpoint 1 last status is `ON` and a later Basic cluster ApplicationVersion (`attr=0x0001`) report arrives for that IEEE
- **THEN** endpoint 1 status remains `ON` (ApplicationVersion is identity metadata, not channel state)

#### Scenario: Converted cl= measurement does not wipe On/Off
- **WHEN** endpoint 1 last status is `ON` and a later non-OnOff `cl=/attr=/val=` report converts to a numeric string for that endpoint
- **THEN** endpoint 1 status remains `ON`

### Requirement: Host can request a ZCL attribute read
The SPI protocol SHALL carry a host-to-slave read-attribute command that includes destination IEEE, destination endpoint, cluster id, and attribute id. The slave SHALL transmit a ZCL read-attribute to that destination. When the device answers, the slave SHALL deliver the value on the existing attribute-report path (IEEE, `ep`, RSSI, message). The slave SHALL NOT substitute a different cached bind endpoint when a usable endpoint was provided.

#### Scenario: Read on/off
- **WHEN** the host enqueues a read-attribute for an IEEE with endpoint 2, cluster `0x0006`, attribute `0x0000`
- **THEN** the slave transmits that read to endpoint 2

#### Scenario: Read response uses report path
- **WHEN** that device answers ON
- **THEN** the host receives an attribute report for that IEEE and endpoint with message `ON`

### Requirement: Host can send a ZCL cluster command
The SPI protocol SHALL carry a host-to-slave cluster-specific ZCL command that includes destination IEEE, destination endpoint, cluster id, ZCL command id, and optional command payload bytes. The slave SHALL transmit that cluster command to that destination. The slave SHALL NOT substitute a different cached bind endpoint when a usable endpoint was provided. The slave SHALL NOT treat this frame as write-attribute or on/off.

#### Scenario: Covering stop
- **WHEN** the host enqueues a cluster command for an IEEE with endpoint 1, cluster `0x0102`, command `0x02`, and no payload
- **THEN** the slave transmits ZCL command `0x02` on cluster `0x0102` to endpoint 1

#### Scenario: Usable endpoint is honored
- **WHEN** the host enqueues a cluster command with endpoint 3 and the slave has a different cached bind endpoint for that IEEE
- **THEN** the slave addresses endpoint 3

### Requirement: Host pushes LED brightness to the slave

The host SHALL deliver configured blue and green LED brightness (1–100) to the slave after the slave is ready and whenever those values change on the host. The slave SHALL apply received brightness to its blue and green LEDs and SHALL NOT persist them. Delivering brightness alone SHALL NOT restart Zigbee or re-run the radio settings bring-up path.

#### Scenario: Brightness after ready

- **WHEN** the slave has accepted radio settings and is in normal work
- **THEN** the host also delivers current blue and green brightness so slave PWM LEDs match the host Hardware settings

#### Scenario: Brightness change without radio restart

- **WHEN** the operator saves new LED brightness while the slave Zigbee radio is already running
- **THEN** the slave updates LED PWM brightness and does not restart Zigbee solely because of that brightness push

#### Scenario: Slave reboot waits for host

- **WHEN** the slave reboots and loses RAM brightness
- **THEN** it uses default 100 until the host delivers brightness again

### Requirement: Host honors a temporary slave-reset pause

The host SHALL support a runtime slave-reset pause of at most 120 seconds (or until cancelled) so the slave can be programmed over USB. While active, the host MUST NOT assert slave EN/RST for any host-initiated reset, including sync helpers, and MUST leave EN released (not held in reset). Pause state and remaining time MUST be queryable by the admin Update APIs. After the pause ends, normal reset rules resume.

#### Scenario: Link-loss reset suppressed

- **WHEN** the slave-reset pause is active and the host would otherwise reset the slave for SPI link loss or keepalive silence
- **THEN** the host does not assert EN/RST for that recovery and continues without that reset pulse

#### Scenario: Synchronous OTA verify reset suppressed

- **WHEN** the slave-reset pause is active and firmware OTA would call a synchronous slave reset for version verification
- **THEN** the host does not pulse EN/RST for that verify attempt

#### Scenario: Pause ends

- **WHEN** the pause expires or is cancelled
- **THEN** a later link-loss or bringup failure MAY reset the slave again under existing rules

#### Scenario: Boot sync reset out of scope

- **WHEN** the host performs its first sync slave reset during boot before the console is available
- **THEN** that boot reset is not gated by the Update-tab pause (pause applies only after the console can start it)

### Requirement: Status polling continues while verifying slave firmware after OTA

While the host is verifying the slave’s firmware version after a joined OTA slave transfer (not while streaming exclusive SPI OTA image frames)—including the wait after a host-initiated verify reset—the host SHALL continue to request slave status so the cached slave firmware version string can update after the slave restarts and completes bringup. Exclusive OTA-frame gating for non-OTA commands during the streaming transfer phase SHALL remain.

#### Scenario: Version refreshes during post-transfer verify

- **WHEN** the host has finished streaming the slave OTA image and is waiting to confirm the new slave version
- **THEN** the host issues status requests and updates its cached slave firmware version from status replies

#### Scenario: Version refreshes after verify reset

- **WHEN** the host has reset the slave after a failed post-transfer version wait and is waiting for ready and a fresh version read
- **THEN** the host issues status requests after bringup and updates its cached slave firmware version before deciding whether to resend

#### Scenario: Streaming phase still exclusive

- **WHEN** the host is actively streaming SPI OTA image frames to the slave
- **THEN** non-OTA SPI commands remain gated as today and MUST NOT interleave with the OTA stream

### Requirement: Post-OTA slave bringup can complete during version verify

After the slave restarts from a committed OTA image or from a host verify reset, while the host is still in post-transfer or post-reset version verification, the host SHALL allow the normal SPI bringup path (ready → settings → normal) so the slave can answer status with the running version.

#### Scenario: Slave reboots after commit during verify

- **WHEN** the slave restarts after committing the OTA image and asserts ready while the host is verifying the slave version
- **THEN** the host completes settings bringup and becomes able to read the new slave version without requiring a full gateway reboot

#### Scenario: Slave ready after verify reset

- **WHEN** the host resets the slave after a failed version wait and the slave asserts ready
- **THEN** the host completes settings bringup and can read version before any SPI resend decision

### Requirement: Firmware-OTA retry must not send or fail on an empty last frame

While the host is streaming a slave firmware-OTA sequence (begin / chunk / end), a missing or late slave reply MAY trigger a resend of the **same** last OTA frame that was previously packed. If that last-frame buffer is empty (length zero), the host SHALL NOT enqueue a zero-length firmware-OTA command and SHALL NOT treat that empty buffer alone as grounds to abort the entire firmware-update sequence when begin has not yet been successfully staged. After begin has been staged, an empty buffer on retry SHALL either wait for the next pack from the image stream or fail with a distinct, accurate error after the allowed frame-loss budget—never invent a synthetic SPI payload.

#### Scenario: Timeout with empty buffer before begin staged

- **WHEN** the host is in the slave firmware-OTA streaming phase, begin has not been successfully staged into the last-frame buffer, and a timeout or NACK retry path runs
- **THEN** the host does not enqueue a firmware-OTA frame with length zero and does not abort solely with “Firmware OTA frame missing”

#### Scenario: Resend uses the packed last frame

- **WHEN** a slave firmware-OTA frame was packed into the last-frame buffer and a missing or late reply triggers a resend within the allowed fail budget
- **THEN** the host re-enqueues that same packed payload and sequence as today

#### Scenario: Concurrent pump and SPI event agree on buffer lifetime

- **WHEN** the host service loop pumps firmware-OTA progress while the host SPI task delivers OTA command results or timeouts for the same transfer
- **THEN** clearing the last-frame buffer and deciding to resend remain consistent so a result that clears the buffer cannot be followed by a resend of a zero-length frame for that same step

### Requirement: Only one in-flight slave OTA frame at a time

While streaming slave firmware OTA, the host SHALL have at most one firmware-OTA command awaiting a slave reply. The host MUST NOT enqueue a new OTA sequence id while a previous OTA command is still pending a result. Success and failure results (and local timeouts) SHALL be applied only when their sequence id matches the in-flight OTA frame; mismatched late results SHALL be ignored without advancing the image byte offset.

#### Scenario: No second OTA seq while reply pending

- **WHEN** a slave firmware-OTA frame has been sent and the host is still waiting for its command result
- **THEN** the host does not enqueue another firmware-OTA frame with a different sequence id

#### Scenario: Late ACK for previous seq is ignored

- **WHEN** the host is waiting for sequence N and a command-result for sequence N−1 (or any other seq) arrives
- **THEN** the host ignores that result and does not advance the slave image offset

#### Scenario: Matching ACK advances offset

- **WHEN** the host is waiting for sequence N and a successful command-result for sequence N arrives
- **THEN** the host advances the image offset by that frame’s data length and may enqueue the next OTA frame

### Requirement: END NACK must not be treated as complete-image success

If the slave negatively acknowledges a firmware-OTA END frame, the host SHALL NOT treat the transfer as complete and SHALL NOT enter post-transfer version verify solely because the fail budget was exhausted on those NACKs. A verify-after-END-timeout escape MAY apply only when the losses were reply timeouts on an END frame after prior bytes were accounted for—not when the slave explicitly rejected END.

#### Scenario: Repeated END NACK fails the update

- **WHEN** the slave returns failure for the END frame until the host’s frame-loss budget is exhausted
- **THEN** the joined slave update fails with an error and the host does not claim “END ACK lost after complete image”

#### Scenario: END timeout after full image may verify

- **WHEN** the in-flight frame is END, prior image bytes are complete, and the host exhausts the fail budget on reply timeouts (not NACKs)
- **THEN** the host MAY proceed to slave version verification as today

### Requirement: P4 host slave-SPI pin map is board-specific
The ESP32-P4 host image SHALL use a documented GPIO map for the inter-chip slave SPI link (`PIN_SPI_*`, `PIN_SPI_IRQ`, `PIN_SLAVE_RST`) and obligatory host status LEDs (`PIN_LED1`–`PIN_LED6`) plus `PIN_BOOT_BUTTON`. The product P4 schematic SHALL NOT require LAN, LCD, or touch. The ESP32-S3 host pin map already specified for the slave link SHALL remain valid for `esp32-s3-host`.

Locked P4 host map (headered Wi‑Fi6 kit edge pins only): SPI SCK **30**, MOSI **29**, MISO **31**, CS **28**, IRQ **22**, slave EN/reset **23**, LED1–LED4 **2–5**, LED5–LED6 **46–47**, boot button **21**. GPIO **14–19** are reserved for on-module ESP-Hosted Wi‑Fi SDIO. Future SD (if any) MUST use a separate SPI controller from the slave link (not **28–31**). Avoid I2C silk **7–8**, straps **34–38**, and USB Serial/JTAG **24–25** for these product nets.

#### Scenario: S3 map unchanged
- **WHEN** the S3 host image drives the slave SPI link
- **THEN** it continues to use the existing S3 GPIO map for CS/SCK/MOSI/MISO/IRQ/RST

#### Scenario: P4 map is explicit
- **WHEN** a developer opens the P4 host pin map
- **THEN** each slave-link, LED, and boot-button pin is defined under the `BOARD_HOST_P4` section with the locked numbers above

### Requirement: Future SD SPI must not share the slave SPI controller
Future host SD-card support (out of scope for driver work in this change) MUST use a **separate** SPI controller (or bus) from the inter-chip slave SPI link. The slave C6 MUST keep its own SPI slave interface to the host. This change SHALL only document that constraint so later SD work does not multiplex onto the slave bus.

#### Scenario: Architecture note for later SD work
- **WHEN** a later change adds SD on the P4 (or S3) host
- **THEN** that change MUST assign SD to a different SPI than the slave link and MUST NOT require slave protocol changes solely to free the slave SPI pins

### Requirement: Host can request Zigbee device rebind over SPI
The SPI protocol SHALL carry a host-to-slave rebind command that identifies the target IEEE. The slave SHALL attempt immediate ZDO bind for that IEEE when a usable short is known, otherwise SHALL enter pairing-window rebind fallback. The command SHALL NOT remove the IEEE from the registered-device map.

#### Scenario: Rebind frame carries IEEE
- **WHEN** the host enqueues a rebind for a registered Zigbee IEEE
- **THEN** the slave receives that IEEE on the rebind command path

#### Scenario: Registry map untouched by SPI rebind
- **WHEN** the slave handles a rebind command for a registered IEEE
- **THEN** that IEEE remains present in the slave registered-device map

### Requirement: Slave reports rebind outcome to the host
The SPI protocol SHALL carry a slave-to-host rebind result that identifies the IEEE and whether the outcome was immediate success, pairing fallback, or failure. The host SHALL use that result to answer the operator rebind API.

#### Scenario: Immediate success result
- **WHEN** the slave completes immediate ZDO bind for the requested IEEE
- **THEN** the host receives a rebind result of immediate success for that IEEE

#### Scenario: Pairing fallback result
- **WHEN** the slave opens permit-join because immediate rebind could not succeed
- **THEN** the host receives a rebind result of pairing fallback for that IEEE

### Requirement: Slave requests full config ten seconds after boot
After the slave SPI path is ready to talk to the host, the slave SHALL wait **10 seconds** from that boot-ready moment, then enqueue one slave-to-host **full configuration request** event on the same SPI event path as other slave→host frames. That request SHALL ask the host for the same configuration outcome the host applies on a normal boot configure (radio settings plus the full device and user store push). The slave SHALL NOT recover product settings or the device registry from its own NVS/LittleFS for this path. The 10-second wait SHALL apply on every slave boot, including abnormal reboot while the host remains up and joint boot with the host.

#### Scenario: Slave-only abnormal reboot while host is up
- **WHEN** the slave reboots while the host is already in normal SPI operation
- **THEN** about 10 seconds after the slave is SPI-ready it sends the full configuration request, and the host runs the normal configure protocol so the slave receives settings and the device/user stores again

#### Scenario: Joint boot — host still starting
- **WHEN** both chips boot and the host needs time before it can configure the slave
- **THEN** the slave still waits the 10-second pause before sending the full configuration request so the host has time to be ready to run configure

#### Scenario: Request is one-shot per boot
- **WHEN** the 10-second timer fires after a slave boot
- **THEN** the slave enqueues the full configuration request once for that boot (it SHALL NOT spam the request on every pump tick)

### Requirement: Host runs normal configure on slave full-config request
When the host receives the slave full configuration request (on S3 or P4), it SHALL run the same configure protocol used after a normal boot settings acceptance: enqueue `SET_SETTINGS` (or the existing settings push path), and after settings are accepted (`SettingsOk` / equivalent), republish host device and user stores to the slave via the existing `publishHostStores` path. The host SHALL NOT invent a separate registry-only channel for this request. The host SHALL accept this request while already in normal bring-up state, not only during initial `WaitReady`.

#### Scenario: Host already Normal when request arrives
- **WHEN** the host is in normal SPI operation and receives the slave full configuration request
- **THEN** it pushes settings and, after settings acceptance, publishes host stores to the slave as on normal boot configure

#### Scenario: Same path on S3 and P4
- **WHEN** either the ESP32-S3 host or the ESP32-P4 host receives the slave full configuration request
- **THEN** both run the same configure and store-publish behavior described above

#### Scenario: OTA slave update in progress
- **WHEN** a joined slave firmware update / OTA transfer is actively updating the slave
- **THEN** the host MAY defer or ignore the full configuration request until that update path is not actively transferring, so configure does not fight OTA (same caution as today’s READY re-push during slave update)

### Requirement: Ping Zigbee flag follows strengthened health
When the slave answers a host Ping after Zigbee has been started, the Pong `SPI_STATUS_FLAG_ZIGBEE_STARTED` bit MUST be set only when the slave’s Zigbee health check succeeds (Zigbee lock acquired and outbound buffer probe under that lock, per `zigbee-slave-radio`). When health fails, the slave MUST clear that started indication for the Pong and MUST follow the existing Zigbee-lost reboot path. The host MUST keep treating a transition from Zigbee-up to Zigbee-down on Ping as slave Zigbee lost and MUST reset the slave as it does today.

#### Scenario: Soft hang fails Ping Zigbee bit
- **WHEN** the Zigbee lock still acquires but the buffer-pool health probe fails
- **THEN** the Pong does not claim Zigbee started and the slave schedules Zigbee-lost recovery

#### Scenario: Host still resets on lost flag
- **WHEN** the host previously saw Zigbee started and a later Pong clears the Zigbee started flag
- **THEN** the host resets the slave using the existing lost-Zigbee reset path

### Requirement: Host still resets when Ping clears Zigbee started
When the host previously saw slave Zigbee as started and a later Pong clears `SPI_STATUS_FLAG_ZIGBEE_STARTED` (including after the slave marked Zigbee lost because deferred radio apply failed), the host MUST reset the slave using the existing lost-Zigbee reset path. This change MUST NOT add a second SPI keepalive or Ping health service on the host.

#### Scenario: Slave apply-lost clears bit
- **WHEN** the slave has marked Zigbee lost after deferred radio apply failure and Ping reports Zigbee not started
- **THEN** the host resets the slave via the existing Zigbee-lost reset path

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

### Requirement: Local search open uses close-pause-open sequence
When Main opens a local search window or an Extender host obeys `search_start`, the host SHALL use the existing SPI permit-join command in this order: send close (`0` seconds), wait 0.5 s without blocking HTTP, host-service, or SPI tasks, then send open with the search window seconds. The host SHALL do this regardless of previously believed local join state. Search on extenders SHALL close the local window without reopening it; stop SHALL cancel any pending open and close.

#### Scenario: New search closes then opens after pause
- **WHEN** Main starts Search or an Extender receives `search_start`
- **THEN** the local host sends `SpiCmdPermitJoin` with 0 seconds, waits 0.5 s non-blockingly, and sends `SpiCmdPermitJoin` with the window seconds

#### Scenario: Extenders-only search closes local window only
- **WHEN** Main starts Search on extenders
- **THEN** the local host sends a close permit-join command and does not send a local open command

#### Scenario: Stop cancels staged open
- **WHEN** search is stopped during the 0.5 s pause before the open command
- **THEN** the host cancels the pending open without sending it and closes the local window if it was open

### Requirement: Local search commands wait for existing slave-ready state
The host SHALL NOT enqueue a search permit-join close or open command until its existing SPI bring-up state is normal and its existing tracked slave Zigbee-started state is true. While that state is not ready, the host SHALL retain at most one desired local search command and issue the close-pause-open sequence once ready without sending repeated frames. The SPI protocol and slave firmware SHALL remain unchanged.

#### Scenario: Search requested before local slave is ready
- **WHEN** search start or an Extender `search_start` arrives before the local slave is ready for permit-join
- **THEN** the host holds the single desired sequence and sends close, pausing 0.5 s, then open after the existing readiness state becomes true

#### Scenario: No repeated frames while waiting
- **WHEN** the local slave remains not ready while a search command is pending
- **THEN** the host does not send repeated permit-join frames and sends each step at most once when accepted

### Requirement: Host search command state is serialized across tasks
The host SHALL keep local search command state and found-list acceptance under one serialization boundary shared by HTTP, interconnect, SPI-event, and host-service contexts. Overlapping start, stop, or newer start requests SHALL resolve to the newest desired state without interleaving or duplicating close/open permit-join frames. SPI-event callbacks SHALL NOT enqueue search sequences directly; only the single host search sequencer task SHALL enqueue the ordered sequence.

#### Scenario: Overlapping start and stop resolve to newest state
- **WHEN** a search start request overlaps with a stop or newer start request and a local join-closed event
- **THEN** the host applies only the newest desired sequence, sends permit-join frames in order without duplicates, and reports the matching final search status

#### Scenario: SPI event does not race the sequence owner
- **WHEN** a SPI event arrives while the host is waiting in the 0.5 s reset pause
- **THEN** the event updates local window state without enqueueing another search sequence or corrupting the pending command

#### Scenario: Found-list reads do not race join updates
- **WHEN** the found-devices API reads the list while a local or Extender join/join-closed event is processed
- **THEN** the response is a consistent list and acceptance state without use-after-free or lost updates

### Requirement: Search status does not wait for shared command-result acknowledgement
The host SHALL track its local search window from its accepted close/open command sequence and the existing `SpiEvtJoinClosed` event, and SHALL NOT wait for or depend on a shared `SpiEvtCmdResult` acknowledgement. A forwarded Extender join-closed event SHALL NOT change the host’s local window state.

#### Scenario: Enqueue does not require CmdResult
- **WHEN** the host enqueues the local close or open permit-join command
- **THEN** the host updates its local search sequence state from command acceptance without waiting for `SpiEvtCmdResult`

#### Scenario: Local join-closed ends local window state
- **WHEN** the local slave reports `SpiEvtJoinClosed`
- **THEN** the host marks its local join window inactive

#### Scenario: Forwarded Extender join-closed does not clear main local state
- **WHEN** Main receives a forwarded `SpiEvtJoinClosed` from a paired Extender while Main’s local join window is active
- **THEN** Main keeps its local join window state unchanged
