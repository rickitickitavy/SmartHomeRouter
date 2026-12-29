# device-registry Specification

## Purpose

Keeps the operator’s Zigbee device map on the Wi-Fi host, with a reserved main-settings tail, a device list after that reserve, pairing search results in RAM, and EEPROM writes limited to the bytes that changed.

## Requirements

### Requirement: Registered devices live only on the host
The host SHALL persist the registered-device list in its settings store. The Zigbee slave SHALL NOT persist that list. A join report from the slave SHALL NOT by itself create a registered record.

#### Scenario: Join without Save
- **WHEN** the slave reports a joining device and the operator has not saved that IEEE on the host
- **THEN** the device is eligible for the found list and MUST NOT appear as a registered device

#### Scenario: Slave reboot
- **WHEN** the slave reboots after the host has registered a device
- **THEN** the host still has that registered record after its own settings load

### Requirement: Main settings end with a reserved aligned tail
The host settings image SHALL place wifi, mqtt, zigbee, and other current main fields in a main block. After those fields the main block SHALL include a reserved region of 256 bytes. The start of that reserved region SHALL be aligned to 128 bytes from the start of the settings image. The registered device list SHALL begin immediately after the reserved region and SHALL provide 128 slots. Uninitialized reserved bytes SHALL be zero. The 128-slot list SHALL NOT be stored inside the 4 KiB EEPROM main image (it does not fit); it SHALL live on the host immediately after that image in persistent storage.

#### Scenario: Layout after migrate
- **WHEN** settings are saved at the new version
- **THEN** the device list does not overlap the reserved 256-byte tail and the reserved tail starts on a 128-byte boundary

#### Scenario: Reserved bytes unused
- **WHEN** the operator saves only a device record
- **THEN** the reserved tail is left as stored zeros or previous reserved data and is not used as device fields

#### Scenario: One hundred twenty-eight slots
- **WHEN** the host settings are at the new version
- **THEN** the operator can register up to 128 devices and a 129th save is rejected

### Requirement: Settings writes touch only dirty EEPROM bytes
A settings save SHALL program only the EEPROM bytes that differ from the last committed image (or a contiguous dirty span that contains those bytes). A save that changes one registered device SHALL NOT rewrite unchanged main-block bytes. A save that changes only wifi or mqtt SHALL NOT rewrite unchanged device-list bytes.

#### Scenario: Save one new device
- **WHEN** the operator saves a newly registered device and main settings are unchanged
- **THEN** EEPROM writes are limited to the device-list bytes for that save

#### Scenario: Save Wi-Fi only
- **WHEN** the operator saves Wi-Fi settings and the device list is unchanged
- **THEN** EEPROM writes do not include unchanged device-list bytes

### Requirement: Search opens pairing and lists found unregistered devices
Starting a device search SHALL open the master search session and local join window. While the session is active, each unregistered join SHALL appear in the host found-device list without reload, including forwarded Extender joins with their source router id. A join-closed event from one local or Extender source, including a reset-sequence close, SHALL NOT clear found acceptance or hide rows while the session stays active; session end or stop owns clearing.

#### Scenario: Search then join
- **WHEN** the operator starts Search and a new unregistered device joins
- **THEN** that device appears in the found list while Search is still open

#### Scenario: Already registered ignored
- **WHEN** a join report arrives for an IEEE that is already registered
- **THEN** that IEEE is not added to the found list

#### Scenario: Found type from join
- **WHEN** an unregistered device joins with classified type `onOff`
- **THEN** the found list entry for that IEEE includes type `onOff`

#### Scenario: Reset close keeps found acceptance
- **WHEN** starting Search first closes an already-open local join window and a device joins during the new session
- **THEN** the found list accepts and shows that join instead of treating the reset close as search end

#### Scenario: One source join-closed does not hide other sources
- **WHEN** a master search session is active, an Extender reports join-closed, and another local or Extender join arrives
- **THEN** the found list still accepts and displays the new found device

#### Scenario: Session end clears found availability
- **WHEN** the master search session reaches its window deadline or is stopped
- **THEN** the found list stops accepting joins and no longer shows its session rows

### Requirement: Registering a found device requires operator Save
Selecting a found device and confirming Add SHALL identify that IEEE for the parameter form. The host SHALL create or update a registered record only when the operator saves the parameter form with a friendly name. Empty MQTT topics MAY be stored empty. Save SHALL fail when the device list has no free slot.

#### Scenario: Save after Add
- **WHEN** the operator Adds a found device, fills a friendly name, and saves
- **THEN** that IEEE is a registered device on the host

#### Scenario: Map full
- **WHEN** every device slot is used and the operator tries to save a new IEEE
- **THEN** the host rejects the save and the list is unchanged

### Requirement: Registered devices store FULL CONTROL
Each registered device record SHALL store a FULL CONTROL flag. The default SHALL be off, which SHALL keep existing command behavior (channels mapping, then on/off/toggle). A save that omits the flag SHALL leave a new record off and SHALL NOT turn an existing record on. The host SHALL persist the flag with the device list. The slave SHALL NOT be required to persist or interpret this flag.

#### Scenario: New device default
- **WHEN** the operator saves a device without a FULL CONTROL value
- **THEN** that record has FULL CONTROL off and MQTT commands still use on/off/toggle

#### Scenario: Flag survives host reload
- **WHEN** a device is saved with FULL CONTROL on and the host reloads settings
- **THEN** that device still has FULL CONTROL on

### Requirement: Registered devices store transport

Each registered device record SHALL store a transport of `zigbee` or `mqtt`. Transport is a persisted device setting: it SHALL appear in `devices.json`, list JSON after reboot, and device APIs. Transport SHALL be set when the record is created and SHALL NOT change on later saves. A save that omits transport on a new Zigbee (found-list) record SHALL store `zigbee`. A save that creates an MQTT device SHALL store `mqtt`. Records loaded without a transport field SHALL be treated as `zigbee`. Records loaded with the legacy id `wifi` SHALL NOT be remapped to `mqtt` (they SHALL fall back like an unrecognized transport).

#### Scenario: Found Zigbee save

- **WHEN** the operator saves a device from the pairing found list
- **THEN** that record has transport `zigbee`

#### Scenario: WiFi create save

- **WHEN** the operator saves a new device from the MQTT DEVICE path
- **THEN** that record has transport `mqtt`

#### Scenario: Legacy record

- **WHEN** the host loads a stored device that has no transport field
- **THEN** list JSON reports transport `zigbee`

#### Scenario: Transport cannot change

- **WHEN** a registered device already has transport `zigbee` and a save request includes transport `mqtt`
- **THEN** the record still has transport `zigbee`

#### Scenario: Legacy wifi id not remapped

- **WHEN** the host loads a stored device with transport string `wifi`
- **THEN** list JSON does not report transport `mqtt` for that record

### Requirement: Registered devices store cluster device type

Each registered device record SHALL store a device type of `unknown`, `onOff`, `iasZone`, `windowCovering`, `userData`, or another catalog type id the gateway persists for Zigbee Application Device ID classification. Type is a persisted device setting: it SHALL appear in `devices.json`, in `SpiCmdSetDevice` / dump payloads for `zigbee` devices, and in list JSON after reboot. For `zigbee` devices, readonly UI SHALL prevent the operator from editing type; it SHALL NOT skip persistence. A new save from a found device SHALL copy the type from that found record. A save that omits type on a new record SHALL store `unknown`. For `zigbee` devices, after the record exists in the registry (any stored type including `unknown`), later joins, Simple Descriptor results, Basic identity reads, and operator saves SHALL leave that type unchanged—even if a later classification differs or the request body includes a different type. The host SHALL NOT update a registered Zigbee type from a later join classification. The slave SHALL persist the same type on its device dump so a host pull cannot replace a known type with `unknown`. For `mqtt` devices, the operator SHALL be allowed to set and later change type among `unknown`, `onOff`, `iasZone`, `windowCovering`, and `userData`; join classification SHALL NOT overwrite an `mqtt` type; the host SHALL NOT require the slave to store `mqtt` types. Type `userData` SHALL map to cluster id `0xFC00`.

#### Scenario: Save from found list

- **WHEN** the operator saves a found device whose join type is `iasZone`
- **THEN** the registered record has type `iasZone`

#### Scenario: Operator cannot overwrite a known type

- **WHEN** a registered `zigbee` device already has type `onOff` and the operator saves parameters with a different type in the request
- **THEN** the record still has type `onOff`

#### Scenario: Registered type stays after later join

- **WHEN** a registered `zigbee` IEEE has type `onOff` and a later join would classify Application Device ID as temperature sensor
- **THEN** the registered record remains `onOff`

#### Scenario: Registered unknown is not filled later

- **WHEN** a registered `zigbee` IEEE is `unknown` and a later join classifies it as `windowCovering`
- **THEN** the registered record remains `unknown`

#### Scenario: Operator sets WiFi type

- **WHEN** a registered `mqtt` device has type `unknown` and the operator saves type `onOff`
- **THEN** the record has type `onOff`

#### Scenario: Operator sets MQTT userData type

- **WHEN** a registered `mqtt` device has type `unknown` and the operator saves type `userData`
- **THEN** the record has type `userData`

### Requirement: Found devices take type from Application Device ID join
While search is active, a found (not yet registered) Zigbee entry’s type SHALL come from the slave join classification based on Application Device ID. Manufacturer and model on the found row SHALL NOT change that type.

#### Scenario: Found row matches Device ID class
- **WHEN** the slave reports a found join with Application Device ID mapped to `onOff`
- **THEN** the found list shows type `onOff` for that IEEE

### Requirement: Device list JSON includes type
Host device list APIs and the persisted device store SHALL include the stored type for each registered device so the console and future actions can read it.

#### Scenario: List after save
- **WHEN** the operator requests the registered device list and a device was saved as `onOff`
- **THEN** that device’s JSON includes type `onOff`

### Requirement: Device list JSON includes runtime status and battery
Host registered-device list APIs SHALL include last known per-endpoint status and battery percent when the host has received those values. Status entries SHALL include the source endpoint (`ep`) and the last type-specific payload for that endpoint. Battery SHALL be an integer percent derived from Power Configuration Battery Percentage Remaining when a valid report exists. These fields are runtime telemetry: they SHALL NOT be written into the persisted device list, `devices.json`, or EEPROM device slots. A list replace, export, or restore SHALL NOT require or store these fields. After reboot, values MAY appear from a history-seeded live cache when a last history sample exists for that series; otherwise they SHALL appear only after a new report or a start-time read.

#### Scenario: List after on/off report
- **WHEN** the operator requests the registered device list and endpoint 2 of that IEEE last reported `ON`
- **THEN** that device’s JSON includes a status entry for `ep` `2` with payload `ON`

#### Scenario: List after battery report
- **WHEN** the host has a valid battery percentage remaining that decodes to 67 percent
- **THEN** that device’s list JSON includes battery `67`

#### Scenario: Persist does not keep telemetry
- **WHEN** the host saves or exports the device list after it has cached battery and status
- **THEN** the persisted document has no battery or live status fields

#### Scenario: History seed fills list after reboot
- **WHEN** the host reboots, restores history with a last sample for a reportable attribute, and seeds the live cache
- **THEN** registered-device list JSON includes that reportable live value before a new radio/MQTT report for it

### Requirement: Non-MQTT devices store publishToMqtt
Each registered device whose transport is not `mqtt` SHALL store a boolean `publishToMqtt`. The field SHALL appear in `devices.json`, device list JSON after reboot, and device create/update APIs. MQTT-transport devices SHALL NOT store or require this field. When a stored non-MQTT record omits `publishToMqtt`, the host SHALL treat it as `true`. When the host creates a new non-MQTT device record, `publishToMqtt` SHALL default to `false` unless the save body explicitly sets it.

#### Scenario: Legacy zigbee without field
- **WHEN** the host loads a `zigbee` device from `devices.json` with no `publishToMqtt` key
- **THEN** list JSON reports `publishToMqtt` as true

#### Scenario: New zigbee defaults off
- **WHEN** the operator saves a new `zigbee` device and the body omits `publishToMqtt`
- **THEN** the stored record has `publishToMqtt` false

#### Scenario: Explicit save
- **WHEN** the operator saves a non-MQTT device with `publishToMqtt` true
- **THEN** after reload the record still has `publishToMqtt` true

#### Scenario: MQTT transport excluded
- **WHEN** the operator saves or loads an `mqtt` transport device
- **THEN** the record does not require `publishToMqtt` and MQTT-native behavior is unchanged

### Requirement: User-data devices store ordered field schema

Each `userData` device SHALL persist ordered `userDataFields` with `nullable`, unique non-empty `name`, and `type` (`int`/`float`/`bool`/`string`). List order is attr `0x0001` value-slot order. Omitted fields on create store `[]`. Schema MUST round-trip in `devices.json`, list JSON, and device export/import. A device MUST accept at most **24** fields; attempts to store more MUST be rejected or truncated consistently so the persisted count never exceeds 24.

#### Scenario: Save schema then reload

- **WHEN** the operator saves a `userData` device with two fields (nullable off, name `temp`, type `float`) then (nullable on, name `label`, type `string`)
- **THEN** after reboot list JSON for that IEEE includes those two fields in that order with the same nullable, name, and type

#### Scenario: Empty schema allowed

- **WHEN** the operator saves a new `userData` device with no fields
- **THEN** the record has type `userData` and an empty `userDataFields` list

#### Scenario: Twenty-four fields persist

- **WHEN** the operator saves a `userData` device with 24 uniquely named fields
- **THEN** after reload list JSON includes all 24 fields in the saved order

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

### Requirement: Legacy Zigbee custom commands load without crash
When the host loads a Zigbee or MQTT-Zigbee-protocol device whose stored custom commands have names but lack cluster/command fields (pre-change exports), load MUST succeed and keep those rows visible. Save and execute MUST reject incomplete Zigbee-path commands until the operator supplies the required fields.

#### Scenario: Old name-only Zigbee command loads
- **WHEN** the host loads a Zigbee device whose `customCommands` entry has only `name` and `hasParam`
- **THEN** list JSON still shows that command name and the host does not fail the device load

### Requirement: Registered devices store manufacturer enum
Each registered device record MUST store a manufacturer enum (`unknown`, `tuya`, `aqara`, `philipsHue`, `ikea`, `sonoff`, `ledvance`, `innr`, `gledopto`, `sengled`, `thirdReality`, `heiman`, `legrand`, `schneider`, `namron`, `develco`, `zbeacon`) as a persisted settings field through `devices.json`, list JSON after reboot, single-device save/read, and export/import. The slave MUST NOT be required to store the enum.

#### Scenario: Tuya join maps and persists
- **WHEN** the operator saves a found Zigbee device whose join manufacturer is a Tuya string
- **THEN** the registered record stores manufacturer `tuya` and that value is present after reboot and in export JSON

#### Scenario: New save omits manufacturer
- **WHEN** a new record is saved without a manufacturer field
- **THEN** the stored manufacturer is `unknown`

#### Scenario: Legacy record without field
- **WHEN** the host loads a device record with no manufacturer key
- **THEN** the in-memory manufacturer is `unknown`

#### Scenario: Parameter save does not clobber known manufacturer
- **WHEN** a Zigbee device already stores manufacturer `aqara` and the operator saves parameters with a different manufacturer in the body
- **THEN** the stored manufacturer remains `aqara`

#### Scenario: MQTT default
- **WHEN** an MQTT device is created without a manufacturer
- **THEN** the stored manufacturer is `unknown`

### Requirement: Device list JSON includes manufacturer
Host registered-device list APIs and the persisted device store MUST include the stored manufacturer enum JSON id for each registered device so the console can decide Configure eligibility and display the brand.

#### Scenario: List shows manufacturer
- **WHEN** the console loads the devices list for a registered Tuya device
- **THEN** that device’s JSON includes `"manufacturer":"tuya"` (or the project’s chosen JSON id for that enum)

### Requirement: MQTT devices store zigbeeProtocol
Each registered `mqtt` device record SHALL store a boolean `zigbeeProtocol`. The field SHALL appear in `devices.json`, device list JSON after reboot, single-device save/read, and export/import. Default SHALL be false when omitted on create or load. Later saves of an existing `mqtt` record SHALL accept changes to `zigbeeProtocol` (it is not create-only). Non-`mqtt` records SHALL NOT store or require this field. The slave SHALL NOT be required to persist or interpret this flag.

#### Scenario: New MQTT omits flag
- **WHEN** the operator creates an `mqtt` device without `zigbeeProtocol`
- **THEN** the stored record has `zigbeeProtocol` false

#### Scenario: Persist on
- **WHEN** the operator saves an `mqtt` device with `zigbeeProtocol` true
- **THEN** after reload and export the record still has `zigbeeProtocol` true

#### Scenario: Later edit changes flag
- **WHEN** a stored `mqtt` device has `zigbeeProtocol` false and a later save sets `zigbeeProtocol` true
- **THEN** the stored record has `zigbeeProtocol` true after reload

#### Scenario: Zigbee transport excluded
- **WHEN** the operator saves or loads a `zigbee` transport device
- **THEN** the record does not require `zigbeeProtocol`

### Requirement: Registered devices store history epsilon
Each registered device SHALL persist a main-state history epsilon. Epsilon `< 0` means off (default/omitted `-1`); `>= 0` means on. When on, covering stores position and on/off stores per-channel state. Multichannel devices SHALL additionally persist an optional per-channel save-history selection (`historyChannels`, a 16-bit mask where bit N-1 selects channel N) so each channel can be enabled independently while sharing the single `historyEpsilon` threshold. For records without `historyChannels`, legacy behavior SHALL apply: epsilon `>= 0` enables every channel and epsilon `< 0` enables none. When an explicit selection has at least one channel selected, epsilon SHALL store the shared threshold/min-change (`0` where no numeric threshold applies); when no channel is selected, epsilon SHALL be stored as `-1` (off). Single-channel devices SHALL keep the existing single enable/threshold behavior and MAY omit `historyChannels`. The fields SHALL round-trip host device store APIs; the slave SHALL NOT persist them.

#### Scenario: Default off
- **WHEN** the operator saves a new device without a history epsilon
- **THEN** the stored epsilon is `-1` and main-state history is off

#### Scenario: Enable survives reload
- **WHEN** the operator saves device history epsilon `0` and reloads the device store
- **THEN** that device still has epsilon `0` and main-state history is on

#### Scenario: Multichannel selection survives reload
- **WHEN** the operator saves a three-channel device with channels 1 and 3 selected and threshold `0.5`
- **THEN** after reload the record still has channel mask bits for channels 1 and 3 and shared epsilon `0.5`, and channel 2 is not selected

#### Scenario: No channels selected stores off
- **WHEN** the operator unchecks every channel of a multichannel device and saves
- **THEN** the stored per-channel selection is empty and epsilon is `-1`

#### Scenario: Legacy record expands to all channels
- **WHEN** a stored multichannel device has no `historyChannels` field and legacy epsilon `0`
- **THEN** the loaded effective selection enables every channel of that device

### Requirement: Devices store reportableData
Each registered device record (Zigbee or MQTT) SHALL store an optional `reportableData` array of at most 16 rows. Each row SHALL have `cluster` (uint16), `attribute` (uint16), `type` (`int` | `float` | `bool` | `string`), and `epsilon` of the same numeric kind as the value type except for `string`. For `int`/`float`/`bool`, epsilon `< 0` means history off and epsilon `>= 0` means history on with that deadband (`bool` uses the sign only: any change is stored when on). For `string`, epsilon is a flag only: `0` means history on, epsilon `< 0` means history off (no deadband). Default epsilon for new or omitted rows SHALL be `-1` (history off). Each row MAY additionally store a per-channel save-history selection (`historyChannels`, same 16-bit channel mask encoding as the device record) so multichannel reportable history can be enabled per channel while sharing that row’s single epsilon. A row without `historyChannels` SHALL keep legacy behavior: epsilon enabled means every device channel is selected; epsilon disabled means none. An explicit selection with at least one channel SHALL keep epsilon enabled with the shared threshold/flag; an empty explicit selection SHALL store epsilon `-1`. Single-channel devices MAY omit the mask. Storage SHALL allocate memory only for the used row count. The field SHALL round-trip through `devices.json`, list JSON, single-device save/read, and export/import. Omitted on load SHALL mean an empty list. The slave SHALL NOT be required to persist this array (host-only, like `userDataFields`).

#### Scenario: Empty by default
- **WHEN** the operator creates a device without `reportableData`
- **THEN** the stored record has an empty reportable list unless create auto-fill seeds rows

#### Scenario: Persist two rows
- **WHEN** the operator saves a device with two reportable rows
- **THEN** after reload the record still has those two rows and host memory holds only two row slots

#### Scenario: Create auto-fill
- **WHEN** a new device is created with manufacturer Zbeacon (or a discovered measurement class) and the body omits `reportableData`
- **THEN** the host seeds temperature, humidity, and/or battery rows from manufacturer catalog merged with discovered class/cluster hints

#### Scenario: Reportable epsilon default off
- **WHEN** a reportable row is saved without epsilon
- **THEN** that row’s stored epsilon is `-1` and its history is off

#### Scenario: String history flag
- **WHEN** a string reportable row is saved with epsilon `0`
- **THEN** after reload that row still has epsilon `0` and string history is on

#### Scenario: Multichannel reportable row persists selected channels
- **WHEN** a multichannel device reportable row is saved with channels 1 and 2 selected and threshold `1`
- **THEN** after reload that row still selects channels 1 and 2 and still has threshold `1`

#### Scenario: Legacy reportable row expands to all channels
- **WHEN** a stored reportable row on a multichannel device has no channel mask and epsilon `0`
- **THEN** the loaded effective selection enables that row for every channel of the device

### Requirement: Manufacturer includes Zbeacon
The device manufacturer catalog SHALL include `zbeacon` (label Zbeacon). Join identity strings containing `zbeacon` (case-insensitive) SHALL map to that manufacturer.

#### Scenario: Join maps Zbeacon
- **WHEN** a found device reports manufacturer name `Zbeacon`
- **THEN** the stored manufacturer id is `zbeacon`

### Requirement: Registered Zigbee devices store last-known NWK short
Each registered Zigbee device record SHALL store a last-known NWK short address (16-bit). Missing or unknown SHALL be stored as `0`. The field SHALL appear in `devices.json` and list JSON after reboot (for example as `nwk`). MQTT-transport records MAY omit a usable short. The slave SHALL NOT be the durable store for this field.

#### Scenario: Short survives host reload
- **WHEN** a Zigbee device was last seen on short `0xA369` and the host reloads the device store
- **THEN** that IEEE’s registered record still has last-known short `0xA369`

#### Scenario: Unknown default
- **WHEN** the operator saves a new Zigbee device that has never reported a short
- **THEN** that record’s last-known short is `0`

### Requirement: Host updates last-known short from radio identity
When the host receives a slave join, identity, or attribute/zone report for a registered Zigbee IEEE with a usable short (non-zero and not `0xFFFF`), the host SHALL set that IEEE’s stored last-known short to that value. If another registered Zigbee IEEE still stores the same short, the host SHALL clear that other record’s last-known short to `0`. The host SHALL persist the change with the device store.

#### Scenario: Report refreshes short
- **WHEN** a registered IEEE reports with short `0xDBBC`
- **THEN** that IEEE’s stored last-known short becomes `0xDBBC`

#### Scenario: Short moves to another IEEE
- **WHEN** IEEE A stored short `0xDBBC` and IEEE B later reports with short `0xDBBC`
- **THEN** IEEE B stores `0xDBBC` and IEEE A’s last-known short becomes `0`


### Requirement: Registered devices store router id
Each registered Zigbee device record SHALL persist a 4-byte `router_id` (`0` = local radio; non-zero = paired interconnect router). The field SHALL round-trip through `devices.json`, list JSON after reboot, single-device save/read, and export/import. Omitted on load SHALL mean `0`. The slave SHALL NOT persist or interpret `router_id`.

#### Scenario: Local default
- **WHEN** the operator saves a new Zigbee device found on the local radio without a router id
- **THEN** the stored `router_id` is 0

#### Scenario: Remote save keeps router id
- **WHEN** the operator saves a found device that arrived from a paired Extender with router id 7
- **THEN** the registered record stores `router_id` 7 and still shows 7 after reboot

#### Scenario: List JSON includes router id
- **WHEN** the host lists registered devices
- **THEN** each Zigbee row includes its stored `router_id`

#### Scenario: MQTT defaults to zero
- **WHEN** the operator saves an MQTT-transport device without a router id
- **THEN** the stored `router_id` is 0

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

### Requirement: Per-channel history selections survive device lifecycle
For multichannel devices, the device-level and reportable-row per-channel history selections SHALL be preserved through single-device save/read, device list JSON after reboot, `devices.json`, Devices Export/Import, Full backup settings slice, and global settings Export/Restore. Loading a device record or reportable row without the selection SHALL NOT erase or override collected history samples, and saving a changed selection SHALL NOT erase collected samples. Out-of-range channel bits beyond the device’s supported channel count (or beyond 16) SHALL be ignored when evaluating history, without losing stored samples.

#### Scenario: Device export includes selection
- **WHEN** the operator exports a multichannel device whose channels 1 and 3 have history selected
- **THEN** the exported device JSON includes that per-channel selection

#### Scenario: Settings restore keeps selection
- **WHEN** the operator restores global settings containing a multichannel device and reportable rows with per-channel selections
- **THEN** after restore and reload those selections are still present and applied

#### Scenario: Out-of-range channel bit ignored
- **WHEN** a saved mask has a bit for channel 9 on a two-channel device
- **THEN** channel 9 is ignored for history recording while channels 1 and 2 follow their saved bits
