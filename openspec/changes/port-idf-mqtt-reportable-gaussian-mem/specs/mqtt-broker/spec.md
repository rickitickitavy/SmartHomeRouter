# Spec Delta: mqtt-broker

## ADDED Requirements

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
