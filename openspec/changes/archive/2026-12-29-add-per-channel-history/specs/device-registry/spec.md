# Spec Delta

## MODIFIED Requirements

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

## ADDED Requirements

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
