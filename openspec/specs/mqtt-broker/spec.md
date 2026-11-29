# mqtt-broker Specification

## Purpose

Gives the Mini-HA router host an optional lightweight MQTT 3.1.1 broker so it can replace an external broker (including Home Assistant) on the LAN when SERVER TYPE is local.

## Requirements

### Requirement: Local broker starts only for SERVER TYPE local
The host MUST construct and start the onboard MQTT broker only when stored SERVER TYPE is `local` and Wi-Fi has a usable IPv4 address (AP or STA). The host MUST NOT keep a broker instance when SERVER TYPE is `disable` or `remote` (not merely leave it not listening). Changing away from `local` after an MQTT save MUST destroy the broker (and leave no listen socket) without requiring a router restart. Changing to `local` after an MQTT save MUST create the broker and start listening when Wi-Fi has an address, without requiring a router restart.

#### Scenario: Local after Wi-Fi has an address
- **WHEN** SERVER TYPE is `local` and the host has an AP or STA IPv4 address
- **THEN** the onboard MQTT broker is listening on the stored PORT

#### Scenario: Disabled
- **WHEN** SERVER TYPE is `disable`
- **THEN** the onboard MQTT broker is not listening and no broker instance is kept

#### Scenario: Remote client-only
- **WHEN** SERVER TYPE is `remote`
- **THEN** the onboard MQTT broker is not listening and no broker instance is kept

#### Scenario: Leave local without restart
- **WHEN** an admin saves MQTT settings changing SERVER TYPE from `local` to `disable` or `remote`
- **THEN** the onboard MQTT broker is destroyed (not listening) without a router restart

### Requirement: Remote clients can connect
While the onboard broker is listening, it MUST accept MQTT connections from clients on the LAN using the host’s AP or STA address and the stored PORT. The listen socket MUST NOT be restricted to loopback.

#### Scenario: LAN client
- **WHEN** the local broker is listening and a remote MQTT client connects to the host IPv4 address on the stored PORT
- **THEN** the broker accepts the TCP connection (CONNECT still subject to credential rules)

### Requirement: CONNECT authorization follows stored user and password
When both stored MQTT USERNAME and PASSWORD are non-empty, the onboard broker MUST require a matching username and password on CONNECT and MUST reject anonymous or wrong credentials. When USERNAME or PASSWORD is empty, the broker MUST accept CONNECT without MQTT authentication.

#### Scenario: Both credentials set
- **WHEN** USERNAME and PASSWORD are both non-empty and a client CONNECTs with a different password
- **THEN** the broker rejects that CONNECT

#### Scenario: Either credential empty
- **WHEN** USERNAME is empty or PASSWORD is empty and a client CONNECTs with no MQTT user or password
- **THEN** the broker accepts that CONNECT

### Requirement: Host client uses the local broker
When SERVER TYPE is `local` and the broker is listening, the host MUST use that local broker for device topic publish and subscribe and MUST NOT use the SERVER field. Device topic publish and subscribe behavior MUST stay the same as remote-client mode.

#### Scenario: Host joins its own broker
- **WHEN** SERVER TYPE is `local` and the broker is listening
- **THEN** the host MQTT client is connected to the local broker and can publish device state

### Requirement: Inbound MQTT application messages capped at 384 bytes
While the onboard broker is listening, each inbound MQTT application message (PUBLISH payload plus the MQTT packet framing the product uses for that publish) SHALL be limited to a maximum of **384 bytes**. The broker SHALL reject or drop oversized inbound publishes rather than allocate larger per-connection message buffers. Per-client static receive/publish reserves used by the onboard broker SHALL be sized for this 384-byte ceiling (not a larger default such as 1024).

#### Scenario: Accept within cap
- **WHEN** a remote MQTT client publishes an application message whose packet size is ≤ 384 bytes to the local broker
- **THEN** the broker accepts and processes that publish under existing auth/topic rules

#### Scenario: Reject oversize inbound
- **WHEN** a remote MQTT client attempts to publish an application message larger than 384 bytes to the local broker
- **THEN** the broker does not keep a larger-than-384 receive buffer for that message and rejects or drops the oversize publish

#### Scenario: Connection reserve matches cap
- **WHEN** the local broker is compiled/configured for product use
- **THEN** its per-inbound-connection message buffer ceiling is 384 bytes
