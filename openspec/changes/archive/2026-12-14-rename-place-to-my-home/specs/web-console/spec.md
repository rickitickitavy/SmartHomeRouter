# Spec Delta

## MODIFIED Requirements

### Requirement: Main navigation uses sidebar sections
The console MUST present main sections as a single flat left sidebar strip (horizontal folder strip on a narrow viewport) with no group headings and no extra “More” entry. The entries MUST appear in this order: **My home** (internal section id `place`), **Status**, **Devices**, **Automation**, **Cameras**, **Scenes**, **Consoles**, **Security**, **Network**, **Interconnection**, **System**, and the account tab. There MUST NOT be an **Overview** section. The account tab MUST be labeled with the signed-in user's name. Selecting a main section MUST show that section’s panel and hide the others without a full page reload, and after sign-in the operator console MUST open on **Status**. Role visibility is unchanged: Network, Automation, and Cameras are `isAdmin`, Security needs `editUsers`, Scenes needs `editScenes`, and Consoles needs `editConsoles`. Devices MUST show the registered-device table and add-device flow. Status MUST show the live summary without settings forms.

#### Scenario: Switch main section
- **WHEN** the operator selects Network after Status was visible
- **THEN** the Network panel is shown and the Status panel is hidden

#### Scenario: Placeholder tabs have no forms
- **WHEN** the operator opens Status
- **THEN** the panel has no configuration controls and does not change device settings

#### Scenario: Open Automation
- **WHEN** an `isAdmin` selects Automation
- **THEN** the Automation panel is shown and other main panels are hidden

#### Scenario: Open Cameras
- **WHEN** an `isAdmin` selects Cameras
- **THEN** the Cameras panel is shown and other main panels are hidden

#### Scenario: Original tab order
- **WHEN** an `isAdmin` views the gateway sidebar
- **THEN** the entries read My home, Status, Devices, Automation, Cameras, Scenes, Consoles, Security, Network, Interconnection, System, account name, in that order, with no group headings

#### Scenario: No Overview section
- **WHEN** the operator signs in or browses the sidebar
- **THEN** there is no Overview entry or Overview panel, and Status is the entry point

#### Scenario: Operator opens on Status
- **WHEN** an operator signs in successfully
- **THEN** the Status panel is visible and its sidebar entry is active
