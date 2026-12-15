# Spec Delta

## ADDED Requirements

### Requirement: Shared-settings re-apply is change-gated and does not reset unchanged slave

When a host receives interconnect `variable` exchanges for Main-owned shared settings, it SHALL compare the received value with the current effective value and persist/apply only values that actually changed. This applies to both Main and Extender roles and preserves existing interconnect exchanges, payloads, ports, AEAD framing, and pairing.

#### Scenario: Identical channel push is a no-op

- **WHEN** an Extender already uses channel 11 and Main re-pushes `zigbeeChannel=11`
- **THEN** the Extender keeps channel 11, does not rewrite main settings for that value, and does not reset its local C6 slave

#### Scenario: Changed channel still applies once

- **WHEN** the Extender is on channel 11 and Main pushes `zigbeeChannel=15`
- **THEN** the Extender persists channel 15 and resets/reconfigures its local slave once for that change

#### Scenario: Identical other shared variables are a no-op

- **WHEN** an Extender receives `permitJoinOnBootSec`, `checkAliveSec`, or `timeZoneUtcOffsetMin` with values equal to its current settings
- **THEN** it does not persist redundant settings writes and its slave is not reset

#### Scenario: Main role is protected too

- **WHEN** a host operating in Main role receives a duplicate shared-variable exchange with no value change
- **THEN** it applies the same change-detection rule and does not trigger a slave reset

### Requirement: Extender reconnect hello does not accumulate duplicates

An Extender SHALL queue at most one reconnect `just_booted` replay hello per offline-to-online recovery instead of re-enqueueing a forced hello on every retry tick while Main is marked offline, while preserving the existing Main settings re-push behavior and wire format.

#### Scenario: Offline period queues one hello

- **WHEN** an Extender marks Main offline and remains offline for several seconds longer than the reconnect settle delay
- **THEN** at most one reconnect `just_booted` exchange is waiting in its outbound queue

#### Scenario: Main reconnect still gets settings push

- **WHEN** Main becomes reachable again after that offline period and drains the queued hello
- **THEN** Main still re-pushes the shared `variable` settings and the Extender applies only those values that changed
