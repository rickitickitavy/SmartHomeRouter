# Spec Delta

## MODIFIED Requirements

### Requirement: Registered devices store custom commands
Each registered device record MUST persist an ordered list of custom commands (empty by default). Custom commands are settings: they MUST appear in device list JSON, single-device save/read, devices export/import, global settings export/restore, and after host reboot. Each command object MUST round-trip `name`, `hasParam`, and `paramType` when present; for Zigbee and MQTT-with-Zigbee-protocol devices each command MUST also round-trip `cluster`, `command`, `ep`, and either `constValue` (when `hasParam` is false) or the parameter fields (when `hasParam` is true). Omitted `customCommands` on load MUST become an empty list. The slave MUST NOT be required to store or interpret custom commands.

#### Scenario: Survives reboot
- **WHEN** a device is saved with two custom commands (including Zigbee cluster/command fields when applicable) and the host reboots
- **THEN** list JSON still includes those two commands with the same names, parameter flags, types, and Zigbee fields

#### Scenario: Legacy device without field
- **WHEN** the host loads a stored device that has no `customCommands` field
- **THEN** that record has an empty custom command list

#### Scenario: Export round-trip
- **WHEN** the operator exports devices (or global settings including devices) and imports the same JSON
- **THEN** each device’s custom commands match what was exported, including Zigbee cluster/command/ep/constValue fields when present

## ADDED Requirements

### Requirement: Legacy Zigbee custom commands load without crash
When the host loads a Zigbee or MQTT-Zigbee-protocol device whose stored custom commands have names but lack cluster/command fields (pre-change exports), load MUST succeed and keep those rows visible. Save and execute MUST reject incomplete Zigbee-path commands until the operator supplies the required fields.

#### Scenario: Old name-only Zigbee command loads
- **WHEN** the host loads a Zigbee device whose `customCommands` entry has only `name` and `hasParam`
- **THEN** list JSON still shows that command name and the host does not fail the device load
