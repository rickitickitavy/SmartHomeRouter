# Spec Delta: mqtt-client

## ADDED Requirements

### Requirement: Host MQTT client packet buffer matches 384-byte product cap
The host MQTT client (remote or local broker mode) SHALL size its PubSubClient/packet buffer for a maximum MQTT application packet of **384 bytes**, matching the onboard broker inbound cap. It SHALL NOT keep a larger static packet buffer (for example 1024) as the product default.

#### Scenario: Client buffer capped
- **WHEN** the host MQTT client is constructed for product use
- **THEN** its packet buffer size is 384 bytes
