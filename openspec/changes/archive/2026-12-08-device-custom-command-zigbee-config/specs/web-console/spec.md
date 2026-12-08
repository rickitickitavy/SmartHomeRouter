# Spec Delta

## MODIFIED Requirements

### Requirement: Device editor manages custom commands in memory until Save
The Devices parameter dialog MUST let the operator add, edit, and remove custom commands for the device being edited. Add MUST stay in-memory only; Cancel MUST discard unsaved edits. The first store write MUST be device Save. The UI MUST enforce the custom-command limits, name max 20 characters, and types. For Zigbee devices and MQTT devices with Zigbee protocol, the editor MUST collect cluster, ZCL command id, and ep (0…240), then Has param and Param type, then Const value (Const enabled only when Has param is off — `hasParam` selects const vs runtime parameter). For plain MQTT devices the editor MUST collect name and optional typed parameter only. Unsaved names MUST NOT appear in other pickers until after a successful Save and list refresh.

#### Scenario: Cancel discards new command
- **WHEN** the operator Adds a custom command in the device dialog and Cancels without Save
- **THEN** that command is not present after reload

#### Scenario: Save persists commands
- **WHEN** the operator Adds a custom command, fills a valid name (and Zigbee fields when required), and Saves the device
- **THEN** list/export JSON includes that command and automation pickers can show it after refresh

#### Scenario: Add blocked at eight
- **WHEN** the device draft already has 8 custom commands
- **THEN** the dialog does not allow adding another until one is removed

### Requirement: Automation action UI shows custom commands and typed values
In the Automation action editor, when the target is a device that has saved custom commands, the command dropdown MUST include those commands by name (synonym). Selecting a custom command that requires a parameter MUST show the matching value control (`int` number, `bool` ON/OFF, `float` with two decimals, or `string` for plain MQTT; `int` or `bool` for Zigbee-path commands) and MUST require it filled before Save. Selecting a no-parameter custom command MUST hide/clear the custom-command value requirement (Zigbee constant value is not edited on the action).

#### Scenario: Parameter fields appear
- **WHEN** the operator selects custom command `level` that requires int
- **THEN** an int value field is shown and Save fails while it is empty

#### Scenario: No-parameter hides value
- **WHEN** the operator selects custom command `reboot` with no parameter
- **THEN** no custom-command parameter value field is required for that action

## ADDED Requirements

### Requirement: Device editor shows Zigbee custom-command fields by transport
When the device being edited is Zigbee or MQTT with Zigbee protocol enabled, each custom-command row MUST show cluster, command id, ep, Has param, Param type, then Const value (Const editable only when Has param is off). When the device is plain MQTT, Zigbee-only controls MUST be hidden.

#### Scenario: Zigbee device shows cluster fields
- **WHEN** the operator opens custom commands for a Zigbee device and Adds a row
- **THEN** the row includes cluster, command, ep, Has param, Param type, and Const value controls

#### Scenario: Plain MQTT hides cluster fields
- **WHEN** the operator opens custom commands for a plain MQTT device and Adds a row
- **THEN** the row shows name and optional parameter controls only
