# Spec Delta

## ADDED Requirements

### Requirement: Maintenance shows last-restart diagnostics

System → Maintenance SHALL show a read-only **Last restart** block: a short reset-cause
label, the previous boot's uptime, and the recorded CPU1 stall count with the longest gap.
When episodes exist, the block SHALL list the most recent ones with their gap and the last
phase breadcrumb recorded before the stall began. The block MUST NOT offer any control that
changes diagnostics behavior.

#### Scenario: Operator sees a watchdog restart
- **WHEN** an `isAdmin` operator opens System → Maintenance after a watchdog reset
- **THEN** the Last restart block names the watchdog reset, shows the previous uptime, and lists the recorded stall episodes with their breadcrumbs

#### Scenario: Nothing recorded
- **WHEN** the previous boot ended without a recorded stall or crash dump
- **THEN** the block still shows the reset cause and uptime and does not show an empty or broken episode list

#### Scenario: Diagnostics are not configurable
- **WHEN** the operator views the Last restart block
- **THEN** no control on the page changes, disables, or resets the diagnostics recorder

### Requirement: Diagnostics visibility follows admin gating

The Last restart block and the crash-dump control SHALL be visible only to a user with
`isAdmin`, and SHALL be correct immediately after login without requiring a reload.

#### Scenario: Non-admin sees no diagnostics
- **WHEN** a signed-in user without `isAdmin` opens System → Maintenance
- **THEN** the Last restart block and the crash-dump control are not shown

### Requirement: Maintenance downloads the crash dump when one exists

When a crash dump exists, System → Maintenance SHALL show a compact **Download crash dump**
control next to the Last restart block, with its size, that downloads the raw dump as a
file. The control MUST be hidden or disabled when no dump exists, MUST use a content-width
button (not a full-width bar), and MUST NOT delete the dump from the device. Failure to
fetch the dump SHALL surface an inline error and MUST NOT disturb the rest of Maintenance.

#### Scenario: Dump download succeeds
- **WHEN** a dump exists and the operator clicks Download crash dump
- **THEN** the browser downloads the raw dump file and the dump is still retrievable afterwards

#### Scenario: No dump hides the control
- **WHEN** no crash dump exists
- **THEN** the download control is not shown (or is disabled) and no error is displayed

#### Scenario: Download failure is inline
- **WHEN** the dump request fails
- **THEN** an inline error is displayed and the Maintenance page remains usable
