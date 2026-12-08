# Design

## Context

See proposal.md — Why. Custom commands started as name + optional param with opaque Zigbee `cmd=` text. This change makes Zigbee / MQTT-zbp custom commands real **ZCL cluster commands** (`cluster` + `command` + optional value), while plain MQTT stays name + optional param. Devices JSON already embeds `customCommands` via toJson/parse; settings export includes devices from `listStoreJson`.

## Goals / Non-Goals

**Goals:**
- Name max 20 chars as the stable synonym for pickers and automation bindings.
- Zigbee / MQTT-zbp: configure cluster + ZCL command id + stored `ep` + optional const/param value; execute via SPI ZCL-command / MQTT `cl=,cmd=,val=,ep=` body.
- Keep plain MQTT execute and JSON minimal (name + optional param).
- Round-trip richer JSON through device save/list, export/import, and global settings restore.

**Non-Goals:**
- Write-attribute custom commands (`attr` / ZCL data type) — removed; operators use other paths for attribute writes if needed.
- Slave storage or SPI schema changes for custom-command defs.
- Changing how automations store the binding (still by command name).

## Decisions

### 1. ZCL cluster command for Zigbee paths
**Choice:** Store `cluster` (u16), `commandId` (u8), `endpoint` (u8 `ep` 0…240), optional `constValue`, and optional runtime param. **Only `hasParam` decides whether a ZCL `val` is sent:** false → omit `val` entirely (do not put `constValue` on the wire); true → `val` from the execute parameter. Execute via existing `parseZclCommandBody` + SPI `SpiCmdZclCommand`. `val=` packs little-endian payload bytes.

**Alternatives:** Write-attr (rejected — no attribute in ZCL commands); opaque name `cmd=` (rejected — does not drive ZCL).

### 2. Struct / JSON shape

| Field | JSON | Notes |
|-------|------|--------|
| name | `name` | max 20 |
| hasParam / paramType | same | Zigbee-path: int\|bool only |
| cluster | `cluster` | required for Zigbee-path |
| commandId | `command` (alias `cmd`) | required for Zigbee-path; 0 allowed |
| endpoint | `ep` (alias `endpoint`) | required for Zigbee-path; 0…240; default 1 if omitted on load |
| constValue | `constValue` | stored when `hasParam` false; NOT sent as ZCL `val` (`hasParam` alone gates `val`) |

### 3. Endpoint ownership
Custom-command defs store `ep`. Automation / Devices … invocation channel may overwrite `ep` **only** when the device is multichannel (`channelCount` ≥ 2). Single-channel (and parse-mode) devices always use the stored command `ep`. Non-custom-command actions still use action channel as today.

### 4. Legacy incomplete Zigbee rows
Load name-only Zigbee commands without failing. Missing `ep` defaults to 1. Reject save/execute until cluster+command filled.

### 5. UI column order
Zigbee path: Name, Cluster, Command, ep, Has param, Param type, Const value, delete. Plain MQTT: Name, Has param, Param type, delete. Const value is enabled only when `hasParam` is false (`hasParam` selects const vs runtime param).

## Risks / Trade-offs

- [Risk] Old write-attr-shaped custom-command JSON (`attribute`/`dataType`) ignored on load → Mitigation: operators re-save with `command`.
- [Risk] `hasParam` false never emits `val`, so any needed payload byte requires `hasParam` true → Mitigation: operators enable Has param and supply the value at execute time.
- [Risk] `val=` packing LE may not match every ZCL command’s payload layout → Mitigation: same approach as automation CUSTOM `val=`; complex payloads stay out of scope.

## Migration Plan

1. Ship host with cluster+command parse/toJson (missing keys → incomplete).
2. Operators re-save Zigbee / MQTT-zbp custom commands.
3. Automations bound by name keep working once defs are complete.

## Open Questions

None.
