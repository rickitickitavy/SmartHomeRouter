# Spec Delta

## ADDED Requirements

### Requirement: Per-Extender LOG TRAFFIC setting is Main-owned and persists

Main SHALL persist a separate boolean LOG TRAFFIC setting for each paired Extender entity, default false, and SHALL be its only writer. The setting SHALL round-trip through peer persistence, status/live JSON, interconnect and global settings export/restore, and full backup restore; same-router-id re-pair/replace SHALL preserve it, missing legacy fields SHALL load false, and peer removal SHALL clear it.

#### Scenario: New peer defaults false

- **WHEN** Main pairs a new Extender and reads that peer's settings
- **THEN** the peer's LOG TRAFFIC value is false

#### Scenario: Each Extender has its own value

- **WHEN** Main enables LOG TRAFFIC on Extender A while Extender B remains unchanged
- **THEN** status and export JSON show A's logTraffic true and B's false

#### Scenario: Value survives reboot and export/restore

- **WHEN** Main saves LOG TRAFFIC true for an Extender, reboots, and later restores settings from an export carrying that peer
- **THEN** the peer still reports LOG TRAFFIC true after reboot and after restore

#### Scenario: Legacy interconnect files default false

- **WHEN** Main imports an interconnect slice whose peer lacks a `logTraffic` field
- **THEN** that peer loads with LOG TRAFFIC false

#### Scenario: Re-pair keeps the entity setting

- **WHEN** Main re-pairs the same Extender or replaces it with new hardware while keeping the same router id
- **THEN** the peer's stored LOG TRAFFIC value is preserved

#### Scenario: Deleting the peer clears the setting

- **WHEN** Main deletes a paired Extender with LOG TRAFFIC true and later pairs that hardware again
- **THEN** the new peer record starts with LOG TRAFFIC false

### Requirement: Main pushes LOG TRAFFIC to the owning Extender

Main SHALL push a peer's LOG TRAFFIC value to that Extender only, using the existing `variable` exchange (`logTraffic=0|1`), on setting change, Extender boot hello, Main boot/reconnect settings push, and re-pair. The Extender SHALL apply and persist its effective value, default false when never received, persisting only when it changes. Main SHALL ignore inbound `logTraffic` variables.

#### Scenario: Change pushes only to target Extender

- **WHEN** Main saves LOG TRAFFIC true for Extender A while Extender B is paired
- **THEN** Extender A receives `logTraffic=1` and Extender B receives no logTraffic change

#### Scenario: Extender applies and persists the value

- **WHEN** an Extender receives `logTraffic=1` from its paired Main
- **THEN** it persists the effective value and logs interconnect traffic to and from Main, including after its own reboot

#### Scenario: Boot and reconnect push refresh the value

- **WHEN** an Extender sends `just_booted` or Main reconnects and re-pushes shared settings
- **THEN** Main includes that Extender's current `logTraffic` value in the variable push

#### Scenario: Offline Extender catches up after reconnect

- **WHEN** Main changes an offline Extender's LOG TRAFFIC value and that Extender later reconnects
- **THEN** the Extender receives and applies the current Main-owned value

#### Scenario: Identical value is a no-op

- **WHEN** an Extender already has effective LOG TRAFFIC true and Main pushes `logTraffic=1` again
- **THEN** it does not rewrite settings or reset its slave radio

#### Scenario: Main ignores inbound logTraffic variable

- **WHEN** a Main-role host receives a `logTraffic` variable exchange
- **THEN** no paired peer's Main-owned LOG TRAFFIC value changes

### Requirement: Interconnect API manages per-peer LOG TRAFFIC

The interconnect HTTP API SHALL provide an admin-only Main action to set one paired Extender's LOG TRAFFIC value by MAC and boolean, persist it, push it to that Extender, and broadcast updated live peer status. Non-admin requests, non-Main roles, missing/invalid values, and unknown MACs SHALL be rejected without changing state.

#### Scenario: Admin toggles a peer setting

- **WHEN** an admin on Main posts the LOG TRAFFIC action with a paired Extender's MAC and true
- **THEN** the response succeeds, the value is persisted, live status reports it, and the push is queued for that Extender

#### Scenario: Non-admin denied

- **WHEN** a signed-in non-admin user posts the LOG TRAFFIC action
- **THEN** the request is rejected and no peer value changes

#### Scenario: Invalid target or value rejected

- **WHEN** the MAC is not paired, the body lacks a boolean value, or the host role is Extender
- **THEN** the request is rejected and no state changes

### Requirement: Enabled LOG TRAFFIC logs every interconnect packet

When LOG TRAFFIC is true for a pair, Main (for traffic attributable to that Extender) and that Extender SHALL each emit one INFO log line per complete connection cycle (connect through exchange to disconnect), in both directions, not per internal frame. Lines SHALL include direction, peer, protocol/type, length, payload (readable text when convertible, else hex; bounded if malformed), and accepted/rejected reason. Key material MUST be redacted. When false, no lines are emitted.

#### Scenario: Readable payload is unfolded

- **WHEN** LOG TRAFFIC is true and a packet carries a payload convertible to readable text such as a `variable` value, firmware version, or identity fields
- **THEN** the log line shows the payload as quoted readable text only (no hex dump); hex is shown only when the payload is not convertible to readable text

#### Scenario: One line per connection cycle

- **WHEN** a connection cycle connects, completes its handshake and exchange, and disconnects
- **THEN** each side emits exactly one traffic line for that cycle, not separate handshake, request, reply, or OK lines

#### Scenario: Accepted exchange logged at both ends

- **WHEN** LOG TRAFFIC is true and Main sends a `zigbee_packet` exchange to Extender A
- **THEN** Main logs one TX line and Extender A logs one RX line with the cycle type, length, payload, and accepted outcome

#### Scenario: Extender-to-Main packet logged at both ends

- **WHEN** LOG TRAFFIC is true and Extender A forwards a local Zigbee event to Main
- **THEN** Extender A logs one TX line and Main logs one RX line for that exchange cycle

#### Scenario: Disabled pair emits no traffic log lines

- **WHEN** LOG TRAFFIC is false for a pair and they exchange packets
- **THEN** neither peer emits the new traffic log lines

#### Scenario: Main isolates enabled peers

- **WHEN** Extender A has LOG TRAFFIC true and Extender B has it false and both exchange packets with Main
- **THEN** Main logs traffic-line entries only for Extender A

#### Scenario: Secrets are redacted

- **WHEN** enabled traffic logging captures pairing, re-pair, or exchange key material
- **THEN** shared secret bytes never appear in the log line and are shown as redacted

### Requirement: Packet counters count connection cycles once

Each interconnect exchange connection cycle (connect through exchange to disconnect) SHALL count as one packet in both directions: the initiator increments packets Out once on success and the listener increments packets In once on accepted exchange, including forwarded Zigbee packets, without counting internal frames or double-counting a cycle.

#### Scenario: Main inbound Zigbee cycle counts once

- **WHEN** Main accepts a forwarded `zigbee_packet` exchange cycle from a paired Extender
- **THEN** that peer's packets In increases by exactly one for the cycle

#### Scenario: Both directions and Extender totals

- **WHEN** Main and its paired Extender complete an exchange cycle successfully
- **THEN** Main's packets Out and the Extender's Main packets In increase once, and in the reverse direction the Extender's Main packets Out and Main's peer packets In increase once

### Requirement: Rejected interconnect packets are logged when enabled

When LOG TRAFFIC is true for the pair, both peers SHALL log every rejected or failed interconnect connection cycle attributable to that peer as one rejected line per side, covering bad handshake, invalid version, oversize, bad AEAD, malformed/unknown payload, offline/queue-full drops, and connect/handshake/OK/timeout failures. Lines SHALL include direction, peer, bounded bytes, and reason; unattributable packets on Main are not logged under any peer.

#### Scenario: Bad AEAD on Main logged for enabled Extender

- **WHEN** LOG TRAFFIC is true for Extender A and an AEAD-invalid frame arrives from A
- **THEN** Main emits an RX rejected traffic line attributed to A with reason `bad_aead`

#### Scenario: Invalid version and oversize logged

- **WHEN** LOG TRAFFIC is true and a peer receives a frame with an unsupported version or oversized payload length
- **THEN** the receiver logs a rejected line with that reason and the bounded header/prefix bytes

#### Scenario: Outbound failure logged

- **WHEN** LOG TRAFFIC is true and an outbound exchange is rejected because the peer is offline, the queue is full, or connect/handshake/OK times out
- **THEN** the sender logs a rejected line with the failure reason

#### Scenario: Malformed application payload logged

- **WHEN** LOG TRAFFIC is true and an authenticated exchange has an unknown type or malformed payload
- **THEN** the receiver logs a rejected line with the malformed/unknown reason

#### Scenario: Unknown sender on Main is not attributed

- **WHEN** an unpaired source sends a rejected frame to Main and no enabled paired Extender matches its source address
- **THEN** Main emits no per-Extender LOG TRAFFIC line for that frame
