# Spec Delta: web-console

## ADDED Requirements

### Requirement: System Date and Time tab
When System is selected for an admin, the console MUST present a nested **Date and Time** tab. That tab SHALL host **Time zone** (always editable on Main as today) and SHALL offer manual date/time controls that are enabled only when NTP is not accessible. Selecting Date and Time MUST show that panel and hide other System panels without a full page reload. Only `isAdmin` MUST use Date and Time.

#### Scenario: Tab visible for admin
- **WHEN** an admin opens System
- **THEN** nested tabs include Date and Time

#### Scenario: Time zone always editable on Main
- **WHEN** network role is Main, NTP is synced, and an admin opens Date and Time
- **THEN** Time zone remains editable and saving it updates the persisted UTC offset

#### Scenario: Manual clock disabled while NTP accessible
- **WHEN** NTP is accessible/synced and an admin opens Date and Time
- **THEN** manual date/time update controls are disabled or rejected by the API

#### Scenario: Manual clock allowed when NTP inaccessible
- **WHEN** NTP is not accessible and an admin sets a valid date/time on Date and Time and saves
- **THEN** the host applies that wall clock and history ingest may become `active` when the clock clears the restored floor

### Requirement: Status Internal database shows ingest mode
Status **Internal database** SHALL show the current history ingest mode from the status API (`suspended: no date`, `suspended: wrong date`, or `active`) on both the operator page and the simple-user page whenever that Status group is shown.

#### Scenario: Operator sees mode
- **WHEN** Status is open on the operator page and history ingest is suspended for no date
- **THEN** Internal database shows mode `suspended: no date`

#### Scenario: Simple-user sees mode
- **WHEN** Status is open on the simple-user page and history ingest is `active`
- **THEN** Internal database shows mode `active`

## MODIFIED Requirements

### Requirement: System has Update and Log tabs
When System is selected, the console MUST present nested folder-style tabs in this order: Log, Interconnection, devices.json, Update, Hardware, Date and Time, Internal DB. The default System panel MUST be Log. Selecting a tab MUST show that panel and hide the others without a full page reload.

#### Scenario: Nested System tabs
- **WHEN** the operator opens System and then selects Log
- **THEN** the Log panel is shown and the Update panel is hidden

#### Scenario: Default System tab is Log
- **WHEN** the operator opens System
- **THEN** the Log tab is selected first

#### Scenario: Interconnection follows Log
- **WHEN** the operator opens System and inspects nested tab order
- **THEN** Interconnection appears immediately after Log

#### Scenario: Internal DB follows Hardware
- **WHEN** an admin opens System and inspects nested tab order
- **THEN** Internal DB still follows Hardware in the tab strip, with Date and Time inserted between Hardware and Internal DB

#### Scenario: Date and Time between Hardware and Internal DB
- **WHEN** an admin opens System and inspects nested tab order
- **THEN** Date and Time appears immediately after Hardware and before Internal DB

### Requirement: Hardware sets UTC time zone offset
System → **Date and Time** SHALL show **Time zone** as a UTC-offset select in 30-minute steps (UTC−12:00…UTC+14:00). Persist minutes from UTC, round-trip on `/api/hardware` (or the Date and Time save path that persists the same key), export/restore with settings, and apply to NTP. Hardware SHALL NOT host the editable Time zone control after the move. Time zone SHALL remain editable on Main regardless of NTP accessibility. Only Main `isAdmin` may edit.

#### Scenario: Default offset
- **WHEN** an admin opens Date and Time and time zone was never saved
- **THEN** the control shows UTC+00:00 (0 minutes) or the documented factory default

#### Scenario: Save half-hour offset
- **WHEN** the admin selects UTC+05:30 and saves Date and Time (or hardware API with the same key)
- **THEN** GET `/api/hardware` returns timeZoneUtcOffsetMin 330 and the host applies that offset

#### Scenario: List uses 30-minute steps
- **WHEN** the admin opens the Time zone select
- **THEN** consecutive options differ by 30 minutes and no free-text entry is offered

#### Scenario: Hardware no longer hosts time zone
- **WHEN** an admin opens System → Hardware
- **THEN** the editable Time zone control is not shown there

### Requirement: Repeater time zone is Main-owned
When network role is Repeater, Date and Time MUST NOT offer an editable Time zone control. The Repeater SHALL apply the UTC offset pushed from Main over interconnect. Date and Time MAY show the effective offset as read-only. Manual date/time on Repeater follows the same NTP-accessibility rule as Main when that tab is shown.

#### Scenario: Repeater cannot edit time zone
- **WHEN** network role is Repeater and an admin opens Date and Time
- **THEN** Time zone is absent or read-only and POST cannot change a local independent offset

#### Scenario: Main push updates Repeater
- **WHEN** Main saves a new UTC offset and the Repeater is paired
- **THEN** the Repeater applies that offset without a local Date and Time save

### Requirement: System Internal DB tab after Hardware
When System is selected for an admin, the console MUST present nested folder-style tabs that include **Internal DB** immediately after **Date and Time** (Date and Time immediately after Hardware). Selecting Internal DB MUST show historical-data storage settings and hide the other System panels without a full page reload. Only `isAdmin` MUST use Internal DB.

#### Scenario: Tab order places Internal DB after Hardware
- **WHEN** an admin opens System and inspects nested tab order
- **THEN** Internal DB remains after Hardware, immediately after the new Date and Time tab

#### Scenario: Tab order places Internal DB after Date and Time
- **WHEN** an admin opens System and inspects nested tab order
- **THEN** Internal DB appears immediately after Date and Time

#### Scenario: Internal DB opens history storage settings
- **WHEN** an admin selects System → Internal DB
- **THEN** historical storage settings (retention, slab size, entry size, flash/SD persist controls as applicable) are shown in that panel
