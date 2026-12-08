# Proposal

## Why

Per-device custom commands today are name + optional typed parameter, and Zigbee / MQTT-with-Zigbee-protocol execute still emits opaque name-based `cmd=` text that does not map to ZCL. Operators need named synonyms (≤20 characters) that pick a real ZCL cluster **command** (cluster + command id + optional value) for Zigbee paths, while plain MQTT stays name + optional parameter. Export/import and backups must round-trip the richer shape.

## What Changes

- Raise custom-command **name** max length from 11 to **20** characters (still unique per device; used as the synonym in automations, consoles, and any command picker).
- **Plain MQTT** (`transport=mqtt`, `zigbeeProtocol=false`): keep today’s shape — name + optional typed parameter → publish `name` / `name=value`.
- **Zigbee** and **MQTT with Zigbee protocol**: each custom command MUST configure **cluster**, ZCL **command id**, and **value** that is either a stored **constant** (optional) or a runtime **parameter** (int/bool). No attribute id and no ZCL attribute data type.
- **BREAKING** for Zigbee / MQTT-zbp execute: stop emitting opaque name `cmd=` bodies; execute as ZCL cluster command (SPI for Zigbee; `cl=,cmd=,val=,ep=` publish for MQTT-zbp).
- Device editor UI shows Zigbee fields only when the edited device is Zigbee or MQTT with Zigbee protocol; Has param / Param type columns follow Zigbee fields.
- Audit and harden **devices export/import** and **global settings export/restore** so `customCommands` (including new fields) round-trip; omit/empty stays empty list.

## Capabilities

### New Capabilities

_(none)_

### Modified Capabilities

- `device-custom-commands`: name length 20; Zigbee / MQTT-zbp ZCL command shape and execute format; plain MQTT unchanged except name length.
- `device-registry`: persist/list/export/import of richer `customCommands` JSON; reboot and backup round-trip.
- `web-console`: device editor fields for Zigbee config; name max 20; automation/console pickers still use name as synonym.
- `automations`: execute path uses ZCL cluster-command semantics when running a device custom command (picker still by name).
- `mqtt-device-topics`: Zigbee-protocol MQTT custom-command publish body becomes `cl=,cmd=` form.

## Impact

- Host: `DeviceCustomCommand.h` struct/JSON/encode helpers; `DeviceTopicMap` list/save/load/export JSON and `val=` parse for ZCL command bodies; device CRUD; execute paths; operator `data/index.html` custom-command editor.
- Slave: no custom-command storage; Zigbee execute uses existing SPI ZCL-command path — no slave schema change expected.
- Firmware: host build bumped during apply; slave unchanged unless slave sources change.
- Persisted devices JSON grows optional `cluster` / `command` / `constValue` keys; older name-only Zigbee commands become incomplete until the operator fills cluster/command (load must not crash; save/execute validation rejects incomplete Zigbee rows).
