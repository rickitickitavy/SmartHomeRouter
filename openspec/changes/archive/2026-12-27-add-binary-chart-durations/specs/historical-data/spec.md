# Spec Delta

## ADDED Requirements

### Requirement: History query returns binary ON/OFF duration summary
The authenticated history query SHALL return an optional `binarySummary` with non-negative integer `onSeconds` and `offSeconds` for a binary series over `[from, to]`, integrated from all stored records rather than only capped points. A boolean series, or a string series whose covering states all map to ON/OFF, is binary. When no valid state covers the range, omit or null `binarySummary`.

#### Scenario: Exact totals beyond the point cap
- **WHEN** a binary series has more than 256 state changes inside the requested range and the client requests `maxPoints=256`
- **THEN** `binarySummary.onSeconds` and `binarySummary.offSeconds` reflect every stored transition in the range, not only the returned points

#### Scenario: Two-state string series is binary
- **WHEN** a string series covering the range contains only binary states such as `LEAK`/`DRY` or `OPEN`/`CLOSED`
- **THEN** the response includes `binarySummary` with the corresponding ON and OFF totals

#### Scenario: Multi-state string has no ON/OFF summary
- **WHEN** a string series contains a state outside the binary vocabulary within the range, such as `IDLE`
- **THEN** the response omits or nulls `binarySummary`

#### Scenario: No stored state has no summary
- **WHEN** the series has no stored sample at or before the requested range end
- **THEN** the response omits or nulls `binarySummary`

### Requirement: Binary duration boundaries use stored state
For binary totals, the latest stored sample at or before `from` SHALL provide the state at range start, even when older than requested boundary context. Each state holds until the next change, and the last known state holds through `to`. Before the first known sample no state is assumed, so that time MUST NOT be added to either total. A sample exactly at `from` applies from `from`; a sample exactly at `to` applies only at `to`.

#### Scenario: Constant state fills the range
- **WHEN** a binary series changed to ON before the range and has no sample inside the range
- **THEN** `binarySummary` reports `offSeconds` as zero and `onSeconds` equal to the full range length

#### Scenario: Pre-history time is excluded
- **WHEN** the first stored binary sample occurs inside the range and no earlier sample exists
- **THEN** time before that first sample is not counted as ON or OFF

#### Scenario: State change at range boundary
- **WHEN** a binary sample at `from` is OFF and a later sample at `to` is ON
- **THEN** the interval before the `to` sample is counted as OFF and no time after `to` is counted

### Requirement: Numeric history can request binary threshold totals
When a numeric history query supplies a finite `binaryThreshold` parameter, the host SHALL compute `binarySummary` by treating each stored sample as ON when its value is greater than or equal to the threshold and OFF otherwise, matching console **as logical** conversion. Returned points and `valueType` remain unchanged. An absent or non-finite threshold MUST NOT produce a numeric `binarySummary`.

#### Scenario: Threshold conversion is exact
- **WHEN** a numeric series is queried with `binaryThreshold=10` over a range with many threshold crossings
- **THEN** `binarySummary` totals time at values `>= 10` as ON and values `< 10` as OFF using all stored records in the range

#### Scenario: Value equal to threshold is ON
- **WHEN** a numeric sample's value equals the requested `binaryThreshold`
- **THEN** that sample is treated as ON

#### Scenario: No threshold means no numeric summary
- **WHEN** a numeric series is queried without `binaryThreshold` or with a non-finite value
- **THEN** the response does not include a numeric `binarySummary`

### Requirement: Binary sensor main-state history records binary tokens
For main-state history of non-position, non-measurement device types, the host SHALL accept ON tokens `on`, `open`, `true`, `leak`, and `1`, and OFF tokens `off`, `closed`, `false`, `dry`, and `0` (trimmed, case-insensitive), recording them as boolean true/false samples. Values outside this vocabulary MUST NOT append main-state history. Binary reportable and user-data fields keep recording booleans as before.

#### Scenario: Leak sensor main state records both states
- **WHEN** an IAS Zone binary sensor with main-state history enabled reports `LEAK` and later `DRY`
- **THEN** its boolean main-state history stores an ON sample for `LEAK` and an OFF sample for `DRY`, and history queries can report their durations

#### Scenario: Contact sensor main state records open and closed
- **WHEN** a binary sensor with main-state history enabled reports `OPEN` and later `CLOSED`
- **THEN** those reports are stored as ON and OFF boolean history samples

#### Scenario: Unknown main state is ignored
- **WHEN** a non-binary main-state report such as `MOVING` arrives for a device whose main-state history series is boolean
- **THEN** the host does not append a history sample for that report
