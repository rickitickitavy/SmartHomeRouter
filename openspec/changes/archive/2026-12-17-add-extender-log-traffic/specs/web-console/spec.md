# Spec Delta

## ADDED Requirements

### Requirement: Paired Extenders table shows LOG TRAFFIC

When role is Main, the admin Interconnection paired routers table SHALL include a **Log traffic** column in addition to its existing columns, showing **On** when that peer's stored `logTraffic` is true and **Off** when false or absent. The cell SHALL come from the interconnect status/live payload, SHALL update without a manual reload when the peer value changes, and SHALL show the stored value again after reopening or reloading the console.

#### Scenario: Default row shows Off

- **WHEN** an admin opens Interconnection on Main with a newly paired Extender whose LOG TRAFFIC is false
- **THEN** that row's Log traffic cell shows Off

#### Scenario: Save updates the table live

- **WHEN** the admin turns LOG TRAFFIC on for a paired Extender and saves it
- **THEN** the paired routers table shows On for that Extender without requiring a page reload

#### Scenario: Reload keeps the stored value

- **WHEN** the admin reloads the console after saving LOG TRAFFIC on for an Extender
- **THEN** the paired routers table still shows On for that Extender

### Requirement: Paired router dialog edits LOG TRAFFIC

On Main, the paired-router dialog SHALL show a left-aligned checkbox labeled **LOG TRAFFIC**, unchecked when false, toggled only by clicking its square; the caption MUST NOT be wrapped in a toggling `<label>`. A **Save** action SHALL persist the value for that peer through the interconnect API and close the dialog after a successful save. Live updates MUST NOT overwrite an unsaved edit, and a failed save SHALL show an error and keep the edit.

#### Scenario: Checkbox toggles only on the square

- **WHEN** the admin clicks the LOG TRAFFIC caption text in the paired-router dialog
- **THEN** the checkbox value does not change; clicking the square toggles it

#### Scenario: Save persists the peer setting

- **WHEN** the admin checks LOG TRAFFIC in the paired-router dialog and clicks Save
- **THEN** the host stores true for that peer, the table reflects the saved state, and the paired-router dialog closes

#### Scenario: Live update preserves unsaved checkbox edit

- **WHEN** the admin checks LOG TRAFFIC without saving and a `/ws/interconnect` update arrives for that peer
- **THEN** the checkbox remains checked from the admin's edit rather than reverting to the stored value

#### Scenario: Save failure keeps the edit

- **WHEN** the LOG TRAFFIC save request fails or is rejected
- **THEN** the dialog shows an error and the checkbox keeps the admin's edited value

### Requirement: Dialog close guards unsaved LOG TRAFFIC

Closing the paired-router dialog by Close, overlay click, or Escape with an unsaved LOG TRAFFIC change SHALL ask for discard confirmation before closing; closing with no checkbox change SHALL close directly. The Extender-role console SHALL NOT offer an editable LOG TRAFFIC control.

#### Scenario: Unsaved change prompts before close

- **WHEN** the admin changed the LOG TRAFFIC checkbox without saving and closes the dialog by Close, overlay click, or Escape
- **THEN** the unsaved-changes confirmation appears before the dialog closes

#### Scenario: Unchanged close is direct

- **WHEN** the admin did not change the LOG TRAFFIC checkbox and closes the dialog
- **THEN** the dialog closes without an unsaved-changes prompt

#### Scenario: Extender role has no edit control

- **WHEN** the console is in Extender role
- **THEN** the paired-router LOG TRAFFIC edit dialog is not shown

### Requirement: UI copy and translations cover LOG TRAFFIC

The Maintenance Settings card hint and Interconnection import/export hint SHALL state that per-Extender LOG TRAFFIC settings are included in interconnect and global settings export/restore. New interface strings, including **LOG TRAFFIC**, **Log traffic**, On/Off labels, and dialog Save/error text, SHALL have Russian translations in the operator console translation map.

#### Scenario: Maintenance hint names the setting

- **WHEN** an admin opens Maintenance on Main
- **THEN** the Settings hint and Interconnection card hint mention per-Extender LOG TRAFFIC inclusion in export/restore

#### Scenario: Russian labels are translated

- **WHEN** the operator switches the console language to Russian
- **THEN** the new Log traffic column and LOG TRAFFIC dialog labels appear translated rather than untranslated English
