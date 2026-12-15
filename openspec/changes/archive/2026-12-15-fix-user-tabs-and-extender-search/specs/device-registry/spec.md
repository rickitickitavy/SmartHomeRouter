# Spec Delta

## MODIFIED Requirements

### Requirement: Found devices carry source router id
While search is active, each found (not yet registered) Zigbee entry SHALL include the source `router_id` (`0` for local Main radio, non-zero for an Extender) on both the Arduino and ESP-IDF hosts. A later identity or attribute/zone report from the same source SHALL NOT replace a non-zero source router id with `0`. Registering that found entry SHALL copy its `router_id` into the new registered record on both host paths.

#### Scenario: Found from extender
- **WHEN** search is active and an Extender reports a new IEEE to Main
- **THEN** the found entry’s `router_id` is that Extender’s id

#### Scenario: Later report keeps extender source
- **WHEN** search already listed an IEEE with Extender router id 7 and a later identity or attribute report from that Extender arrives before Save
- **THEN** the found entry still carries router id 7

#### Scenario: ESP-IDF host save copies found router id
- **WHEN** the operator saves a found device carrying Extender router id 7 on the ESP-IDF host without overriding the router
- **THEN** the new registered record stores router id 7 and still shows it after reboot
