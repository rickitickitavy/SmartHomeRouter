# Tasks

## 1. Data model and JSON

- [x] 1.1 Raise `kDeviceCustomCommandNameMaxChars` to 20 and extend `DeviceCustomCommandDef` with `cluster`, `attribute`, `dataType`, `constValue`; verify header compiles in a host build unit that includes `DeviceCustomCommand.h`
- [x] 1.2 Update parse / toJson / validation / copy helpers for new fields (missing Zigbee keys load as zero; Zigbee-path validation rules for int|bool only); verify round-trip of a sample JSON object with Zigbee fields and a plain MQTT object without them
- [x] 1.3 Replace `deviceCustomCommandBuildZigbeeBody` / transport execute builders so Zigbee and MQTT-zbp emit write-attr (SPI fields or `cl=,attr=,val=,type=,ep=` text) instead of `cmd=`; verify plain MQTT builder still emits `name` / `name=value`

## 2. Persist, CRUD, execute

- [x] 2.1 Ensure device save/load (`DeviceTopicMap`, `WebConsole` / `HostProductCrud` customCommands assign) rejects incomplete Zigbee-path commands and accepts plain MQTT; verify HTTP/API save responses match
- [x] 2.2 Wire Zigbee custom-command execute to SPI write-attr (and MQTT-zbp publish full-control body) from automation and console execute paths; verify a constant and a param command use the mapped endpoint
- [x] 2.3 Confirm devices export/import and `/api/settings/export` + restore carry full `customCommands` including Zigbee fields (code path audit + sample JSON replace); verify omitted `customCommands` still becomes `[]`

## 3. Web console

- [x] 3.1 Update Devices custom-command editor in `data/index.html`: name max 20; show cluster/attribute/dataType/constValue when Zigbee or MQTT+zigbeeProtocol; hide for plain MQTT; limit Zigbee param types to int/bool; verify Cancel still discards in-memory rows and Save is first persist
- [x] 3.2 Keep automation / binding pickers using command `name` as synonym; verify parameter UI still appears only when `hasParam` and constant Zigbee commands hide the action value field

## 4. Integration check

- [x] 4.1 Host build succeeds with `FIRMWARE_VERSION_HOST` at `5.0.118` (apply bumped from propose `5.0.117`); verify no slave version bump unless slave sources were touched
- [ ] 4.2 Manual checklist: save Zigbee custom command → reboot → list JSON; export/import devices; global settings restore; run automation action for named command; plain MQTT custom command unchanged

