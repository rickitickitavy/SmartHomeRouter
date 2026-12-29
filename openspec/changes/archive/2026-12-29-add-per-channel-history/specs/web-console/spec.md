# Spec Delta

## MODIFIED Requirements

### Requirement: Device dialog Hist flag and epsilon
The device parameter dialog SHALL show save-history controls and threshold only where history uses it. For single-channel devices the existing pattern SHALL remain: one square-only Hist checkbox plus one epsilon/min-change field when applicable; stored epsilon `< 0` loads as off with epsilon empty/disabled/grayed; turning off clears/disables epsilon; saving off persists `-1`; saving on persists the entered epsilon `>= 0`. String and bool rows are flag-only (`0` on / `-1` off) and MUST hide the threshold input; the device history row MUST hide min-change for binary device classes (including `onOff`, `binaryInput`, `iasZone`) and show it only for `windowCovering` and measurement classes. For multichannel devices (`channels` 2–16 or multichannel-with-parsing), the device history row and each reportable-data row SHALL show one square-only save-history checkbox per channel instead, plus a single shared threshold/min-change field per row that applies to all selected channels. The checkboxes SHALL be aligned left with square-only click targets, and enabled threshold inputs MUST NOT be grayed. When at least one channel is checked the shared threshold is enabled (where the type uses a threshold); when no channel is checked the row is off, threshold is disabled/empty, and saving stores `-1`. Single-channel devices MUST NOT show per-channel checkboxes.

#### Scenario: Load off state
- **WHEN** the operator opens a single-channel device whose history epsilon is `-1`
- **THEN** Hist is unchecked and the epsilon field is empty and grayed

#### Scenario: Save enable
- **WHEN** the operator checks Hist, enters epsilon `0.5`, and saves
- **THEN** the stored device epsilon is `0.5`

#### Scenario: Multichannel device row shows per-channel checkboxes
- **WHEN** the operator opens a three-channel device edit dialog
- **THEN** the bottom device history row shows save-history checkboxes for channels 1, 2, and 3 plus one shared threshold input

#### Scenario: Multichannel reportable row shows per-channel checkboxes
- **WHEN** the operator opens a three-channel device with a reportable-data row
- **THEN** that reportable row shows save-history checkboxes for channels 1, 2, and 3 plus one shared threshold input (or no threshold for a string row)

#### Scenario: Saving selected channels
- **WHEN** the operator checks channels 1 and 3 on a multichannel reportable row, enters threshold `0.5`, and saves
- **THEN** the row persists selection for channels 1 and 3 with shared epsilon `0.5`

#### Scenario: Unchecking all channels turns row off
- **WHEN** the operator unchecks every channel on a multichannel device history row and saves
- **THEN** no channel is selected and the row persists off with epsilon `-1`

#### Scenario: Single-channel device has no channel list
- **WHEN** the operator opens a single-channel device edit dialog
- **THEN** the device history row and reportable rows show the existing single Hist checkbox rather than a per-channel checkbox list

#### Scenario: Binary device class hides threshold
- **WHEN** the operator opens a `binaryInput` device such as `test_bin` in the edit dialog
- **THEN** save-history controls are shown for its channels but the min-change threshold input is hidden

#### Scenario: Flag-only reportable/user-data row hides threshold
- **WHEN** the operator views a reportable or user-data row whose type is `bool` or `string`
- **THEN** only the save-history checkbox is shown and the threshold input is hidden

### Requirement: History chart UI for binding
When a user opens history from a console binding, the console SHALL show a Home Assistant–like history view for that bound series: numeric series as a step-held line chart, binary/state series as a colored state timeline. The same UI SHALL be available on the operator page and the simple-user page for users who can view that console.

#### Scenario: Binary state band
- **WHEN** the user opens history for a historized on/off binding
- **THEN** the view shows a colored state timeline for that series rather than a continuous sensor line

## ADDED Requirements

### Requirement: Console history honors per-channel selections
On both console pages, binding history availability and requests SHALL use the binding’s channel and per-channel selection for device history and reportable rows. Reportable history queries SHALL include that channel. Legacy records without per-channel selections expand to all channels when enabled. Operator and simple-user pages MUST apply the same check and channel propagation.

#### Scenario: Reportable history opens bound channel
- **WHEN** a console binding on the operator or simple-user page binds a reportable row on channel 2 and channel 2 is selected for history
- **THEN** clicking the binding opens history for the channel-2 series

#### Scenario: Disabled channel has no history click
- **WHEN** a console binding binds channel 2 and channel 2 is not selected for history on that device or reportable row
- **THEN** the binding does not open a history chart on either page

#### Scenario: Operator and simple-user agree
- **WHEN** the same multichannel device and binding are viewed on the operator page and the simple-user page
- **THEN** both pages make the same channel-specific history-open decision and send the same channel query parameter
