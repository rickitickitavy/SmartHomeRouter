# Spec Delta

## ADDED Requirements

### Requirement: Binary history chart shows ON and OFF durations
On both the operator and simple-user history dialogs, a binary history chart SHALL show **ON** and **OFF** totals below the chart for the visible range, formatted as `days:hh:MM:ss` (unpadded days, two-digit hours/minutes/seconds, for example `0:02:05:09`). Totals MUST come from the history API's binary summary for that exact visible range, update when presets or date ranges change, and show both labels even when one total is zero. Non-binary charts MUST NOT show the row.

#### Scenario: On/Off actuator history shows both totals
- **WHEN** a user opens history for an On/Off actuator binding on either page
- **THEN** below the colored state timeline the dialog shows ON and OFF durations in `days:hh:MM:ss` for the displayed range

#### Scenario: Simple-user page matches operator page
- **WHEN** the same binary binding is opened from a console on the operator page and on the simple-user page
- **THEN** both dialogs show the same ON and OFF duration values and format

#### Scenario: Range change recalculates totals
- **WHEN** the user selects another range preset, shifts the range, or applies custom start/end times on a binary chart
- **THEN** the ON and OFF totals are fetched and displayed for the new visible range

#### Scenario: Numeric chart has no ON/OFF row
- **WHEN** a user opens history for a numeric binding without as-logical conversion
- **THEN** the dialog keeps its numeric line chart and does not show ON/OFF duration totals

### Requirement: As-logical numeric history renders as binary timeline
When history opens from a numeric binding with **as logical** enabled, both pages SHALL request binary totals with its threshold, draw a colored ON/OFF timeline, show ON/OFF durations, and hide smooth controls. Samples `>= threshold` are ON; lower or non-numeric values are OFF. Bindings without **as logical** keep the numeric line chart and no ON/OFF row.

#### Scenario: As-logical binding opens binary timeline
- **WHEN** a user opens history from a binding with **as logical** enabled and threshold `10`
- **THEN** the dialog requests `binaryThreshold=10`, renders ON/OFF state bands using `value >= 10`, and shows ON/OFF durations

#### Scenario: Threshold matches console conversion
- **WHEN** a stored numeric value equals the binding's threshold
- **THEN** the chart timeline and duration summary treat that sample as ON

#### Scenario: Non-as-logical numeric binding unchanged
- **WHEN** a user opens history from the same numeric parameter with **as logical** off
- **THEN** the dialog shows the numeric line chart, does not request a binary threshold, and shows no ON/OFF duration row

### Requirement: Binary history chart boundaries do not invent state
On both pages, a binary state timeline SHALL use boundary context to draw a known state across the full visible range, including when no change sample falls inside the range. The chart MUST NOT paint a state segment before the first known sample; if no state is known at or before the visible range end, it SHALL show the no-history message and hide the ON/OFF duration row. The last known state holds through the visible range end, matching the duration totals.

#### Scenario: Constant state fills range from context
- **WHEN** a binary series has a stored sample before the visible range and no samples inside the range
- **THEN** the chart paints that known state across the full visible range and shows ON/OFF totals for the full range

#### Scenario: Pre-history is not painted or counted
- **WHEN** the first known binary sample lies inside the visible range and no earlier sample exists
- **THEN** the chart starts its state timeline at that sample, does not paint before it, and the duration totals exclude the earlier time

#### Scenario: No known state hides timeline and totals
- **WHEN** a binary history request has no stored sample at or before the visible range end
- **THEN** the chart shows the no-history message and the ON/OFF duration row is not shown
