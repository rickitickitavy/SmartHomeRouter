# device-custom-commands Specification

## Purpose

Defines per-device named custom commands with optional typed parameters and the MQTT versus Zigbee execute payload formats operators and automations rely on.

## Requirements

### Requirement: Device custom command limits and shape
Each registered device MAY store up to 8 custom commands. Each command MUST have a non-empty name of at most 20 characters (plus NUL terminator in storage). Command names on one device MUST be unique (case-sensitive). Each command MAY require exactly one parameter, or none. When a parameter is required, its type MUST be one of `int`, `bool`, `float`, or `string` for plain MQTT commands; for Zigbee and MQTT-with-Zigbee-protocol commands the parameter type MUST be `int` or `bool`. A `string` parameter value MUST be at most 15 characters (plus NUL).

#### Scenario: Max eight commands
- **WHEN** the operator tries to save a ninth custom command on a device
- **THEN** the host rejects that save and keeps the previous command list

#### Scenario: Name length enforced
- **WHEN** the operator saves a custom command whose name has more than 20 characters
- **THEN** the host rejects that save

#### Scenario: Duplicate names rejected
- **WHEN** the operator saves two custom commands with the same name on one device
- **THEN** the host rejects that save

### Requirement: Parameter type encoding on execute
When a custom command with a required parameter executes, the value MUST be encoded as: `int` decimal digits; `bool` the literal strings `ON` or `OFF` for plain MQTT payloads, or numeric `1` / `0` for Zigbee / MQTT-Zigbee-protocol ZCL command values; `float` with exactly two digits after the decimal point (plain MQTT only); `string` the raw characters up to 15 (plain MQTT only). Commands without a parameter MUST NOT append a value on plain MQTT. For Zigbee paths, **only `hasParam` decides `val`:** `hasParam` false MUST omit `val` entirely (stored `constValue` MUST NOT be placed on the wire); `hasParam` true MUST send the runtime parameter as `val`.

#### Scenario: Bool ON
- **WHEN** a custom command with bool parameter executes with value ON on a plain MQTT device
- **THEN** the outbound payload uses the substring `ON` as the value

#### Scenario: Float two digits
- **WHEN** a custom command with float parameter executes with value 12.3 on a plain MQTT device
- **THEN** the outbound value text is `12.30`

#### Scenario: No parameter omits value
- **WHEN** a custom command without a parameter executes on a plain MQTT device
- **THEN** the outbound payload has no parameter value segment

### Requirement: MQTT transport execute format
For a device with transport `mqtt` and `zigbeeProtocol` false, executing a custom command MUST publish to that device’s mapped command topic. The payload MUST be `${command}` when no parameter is required, or `${command}=${value}` when a parameter is required, using the encoded value rules for that type. For a device with transport `mqtt` and `zigbeeProtocol` true, executing a custom command MUST publish to the exact stored command topic a ZCL command body containing `cl`, `cmd`, and `ep` for the chosen channel, plus `val` when a constant or parameter value is present. The host MUST NOT publish opaque name-only `cmd=${name}` bodies for Zigbee-protocol MQTT custom commands.

#### Scenario: MQTT command only
- **WHEN** MQTT device `lamp` runs custom command `reboot` with no parameter and `zigbeeProtocol` is false
- **THEN** the host publishes payload `reboot` on that device’s command topic

#### Scenario: MQTT command with value
- **WHEN** MQTT device runs custom command `level` with int parameter `40` and `zigbeeProtocol` is false
- **THEN** the host publishes payload `level=40` on that device’s command topic

#### Scenario: MQTT Zigbee-protocol command without param omits val
- **WHEN** a single-channel MQTT device runs a custom command with `hasParam` false, cluster `0x0006`, command `0x01`, `ep` `1`, any stored const, and `zigbeeProtocol` true
- **THEN** the host publishes a body containing `cl=0x0006`, `cmd=0x01`, and `ep=1` on the exact stored command topic with no `val`

#### Scenario: MQTT Zigbee-protocol command with value on multichannel
- **WHEN** a multichannel MQTT device runs a custom command with cluster/command configured, int parameter `40`, `zigbeeProtocol` true, and invocation channel 2
- **THEN** the host publishes a body containing that cluster, command, `val=40`, and `ep=2` on the exact stored command topic

### Requirement: Zigbee transport execute format
For a device with transport `zigbee`, executing a custom command MUST issue a ZCL cluster command through the existing device-command / SPI ZCL-command path using the command’s configured cluster, command id, resolved endpoint, and — only when `hasParam` is true — a value payload (`val` / packed bytes) from the runtime parameter (bool as 0/1). When `hasParam` is false the body MUST omit `val` regardless of stored `constValue`. The resolved endpoint MUST be the command’s stored `ep` unless the device is multichannel (`channelCount` ≥ 2) and the invocation supplies a channel 1…240, in which case that channel overwrites `ep`. The host MUST NOT emit opaque name-only `cmd=${name}` bodies for Zigbee custom commands.

#### Scenario: Zigbee command without param uses stored ep and omits val
- **WHEN** a single-channel Zigbee device runs a custom command with `hasParam` false, cluster `0x0006`, command `0x01`, `ep` `2`, and any stored const
- **THEN** the host issues a ZCL cluster command for that cluster/command with `ep=2` and no `val`

#### Scenario: Multichannel overwrites ep
- **WHEN** a multichannel Zigbee device runs a custom command stored with `ep` `1` and the invocation channel is `3`
- **THEN** the host issues that ZCL cluster command with `ep=3`

#### Scenario: Zigbee command with param value
- **WHEN** a Zigbee device runs a custom command with int parameter `40` and configured cluster/command
- **THEN** the host issues a ZCL cluster command using value `40` for that cluster/command on the resolved endpoint

### Requirement: Zigbee-path custom command configuration
For a Zigbee device or an MQTT device with `zigbeeProtocol` true, each custom command MUST store cluster id, ZCL command id, endpoint `ep` (0…240), and either an optional constant numeric value (`hasParam` false) or a required parameter (`hasParam` true with type `int` or `bool`). Plain MQTT devices MUST NOT require cluster/command/ep/constant fields. Save MUST reject Zigbee-path commands missing cluster/command or using float/string parameter types. Missing `ep` on load MUST default to `1`.

#### Scenario: Zigbee save requires cluster fields
- **WHEN** the operator saves a Zigbee device custom command with only a name and no cluster/command
- **THEN** the host rejects that save

#### Scenario: Plain MQTT omits Zigbee fields
- **WHEN** the operator saves a plain MQTT custom command with name and optional parameter only
- **THEN** the host accepts the save without requiring cluster or command id

#### Scenario: Zigbee float param rejected
- **WHEN** the operator saves a Zigbee custom command with `hasParam` true and `paramType` float
- **THEN** the host rejects that save

### Requirement: Custom command name is the operator synonym
Wherever the operator chooses a device custom command (automation actions, console bindings, device editor lists), the UI and stored action references MUST use the command’s `name` string as the synonym. Changing cluster/command/value configuration MUST NOT change how pickers identify the command while the name stays the same.

#### Scenario: Automation keeps name after Zigbee field edit
- **WHEN** device A has custom command named `setLevel` and the operator later changes only its cluster/command, then opens an automation action for A
- **THEN** the command dropdown still lists `setLevel` and existing actions bound to `setLevel` still resolve to that command
