# Spec Delta

## MODIFIED Requirements

### Requirement: Main navigation uses sidebar sections
The console MUST present main sections as a single flat left sidebar strip (horizontal folder strip on a narrow viewport) with no group headings and no extra “More” entry. The entries MUST appear in this order: **My home** (internal section id `place`), **Status**, **Devices**, **Automation**, **Cameras**, **Scenes**, **Consoles**, **Security**, **Network**, **Interconnection**, **Cloud**, **System**, and the account tab. There MUST NOT be an **Overview** section. The account tab MUST be labeled with the signed-in user's name. Selecting a main section MUST show that section’s panel and hide the others without a full page reload, and after sign-in the operator console MUST open on **Status**. Role visibility is unchanged except that Cloud is `isAdmin` too: Network, Automation, Cameras, and Cloud are `isAdmin`, Security needs `editUsers`, Scenes needs `editScenes`, and Consoles needs `editConsoles`. Devices MUST show the registered-device table and add-device flow. Status MUST show the live summary without settings forms.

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
- **THEN** the entries read My home, Status, Devices, Automation, Cameras, Scenes, Consoles, Security, Network, Interconnection, Cloud, System, account name, in that order, with no group headings

#### Scenario: No Overview section
- **WHEN** the operator signs in or browses the sidebar
- **THEN** there is no Overview entry or Overview panel, and Status is the entry point

#### Scenario: Operator opens on Status
- **WHEN** an operator signs in successfully
- **THEN** the Status panel is visible and its sidebar entry is active

#### Scenario: Open Cloud
- **WHEN** an `isAdmin` selects Cloud
- **THEN** the Cloud panel is shown and other main panels are hidden

#### Scenario: Non-admin does not see Cloud
- **WHEN** a signed-in operator without `isAdmin` views the sidebar
- **THEN** the Cloud entry is hidden and the Cloud panel is not shown

### Requirement: Maintenance exports settings without Wi-Fi
System → Maintenance SHALL show **Export settings** above **Restore settings**. Both SHALL use compact inline buttons, not full-width bars. Export SHALL download a JSON file that includes MQTT settings, Zigbee settings, hardware SPI speed and blue/green LED brightness, **history retention/slab fields**, and on P4 the **SD history backup interval** when that setting exists, the signed-in user’s theme, the persisted device list (same device fields as Devices Export, no live telemetry), the users table, control consoles, automations (persisted fields only, no last-activation or TIMER runtime telemetry), cameras (same ONVIF fields as Cameras Export, including each camera’s username and password), scenes (same fields as Scenes store export: id, name, sceneModel, pins, bakePath/hasBake — bake JPEG bytes are not embedded), **interconnect** settings (router name, network role, pairing port, checkAlive interval, zigbee search interval owned by this host, and paired-router identity fields needed to restore peering), and **cloud** connection settings (cloud endpoint, router name, router id, enrollment secret, enable flag, and any pinned TLS fingerprint; VPS SSH credentials are never stored and therefore never exported). Each exported user SHALL include user name, added-at, roles including `editConsoles`, `consoles`, `isBlocked`, theme, and password **hash and salt**. The file SHALL NOT contain a plaintext user password. The file SHALL NOT contain a Wi-Fi group (no BSSID, password, MODE, AP IP, hostname, or OTG). Only `isAdmin` SHALL see or use Export settings and Restore settings.

#### Scenario: Export omits Wi-Fi
- **WHEN** the operator clicks Export settings and the host has Wi-Fi, MQTT, Zigbee, hardware, a saved theme, and at least one registered device
- **THEN** the downloaded JSON has mqtt, zigbee, hardware, ui theme, and devices, and has no wifi object or Wi-Fi password

#### Scenario: Export includes LED brightness
- **WHEN** the operator exports settings after saving blue and green brightness
- **THEN** `hardware` in the JSON includes `blueLedBrightness` and `greenLedBrightness`

#### Scenario: Export includes SD backup interval on P4
- **WHEN** a P4 admin has saved SD history backup interval 90 and exports settings
- **THEN** `hardware` in the JSON includes that interval

#### Scenario: Buttons stay compact
- **WHEN** the operator opens System → Maintenance
- **THEN** Export settings and Restore settings are stacked and no wider than a normal inline button

#### Scenario: Export includes users without plaintext passwords
- **WHEN** an `isAdmin` operator clicks Export settings and the host has at least one stored user
- **THEN** the downloaded JSON includes those users with hashes (and salts) and does not include any plaintext user password

#### Scenario: Export includes consoles
- **WHEN** the host has a saved control console and an `isAdmin` operator exports settings
- **THEN** the JSON includes that console’s name, active flag, and layout

#### Scenario: Export includes automations
- **WHEN** the host has a saved automation and an `isAdmin` operator exports settings
- **THEN** the JSON includes that automation’s persisted fields and omits last-activation and TIMER runtime telemetry

#### Scenario: Export includes cameras with credentials
- **WHEN** the host has a saved ONVIF camera with username and password and an `isAdmin` operator exports settings
- **THEN** the JSON `cameras` array includes that camera with the same username and password

#### Scenario: Export includes scenes
- **WHEN** the host has a saved scene and an `isAdmin` operator exports settings
- **THEN** the JSON `scenes` array includes that scene’s id, name, sceneModel, and pins

#### Scenario: Export includes interconnect
- **WHEN** an `isAdmin` operator exports settings on a host with interconnect role and paired peer data saved
- **THEN** the JSON includes an interconnect slice with those persisted fields

#### Scenario: Export includes cloud connection
- **WHEN** an `isAdmin` operator exports settings on a router with a configured cloud connection
- **THEN** the JSON includes a `cloud` slice with endpoint, router name/id, enrollment secret, enable flag, and any TLS pin, and no SSH credential fields

### Requirement: Settings restore clamps bounded numerics to firmware min/max
On settings restore, bounded numeric Hardware fields in the file SHALL clamp to this firmware’s declared min/max (`>` max → max; `<` min → min). Restore SHALL NOT fail solely for out-of-range. Invalid history Entry size SHALL map to the nearest allowed choice (tie → default). Not a PSRAM-safe slab cap.

#### Scenario: History size above max clamps on restore
- **WHEN** a restore file’s hardware has `historyMaxSizeKiB` greater than this firmware’s `HISTORY_MAX_SIZE_KIB_MAX` and the operator confirms restore
- **THEN** the host stores `HISTORY_MAX_SIZE_KIB_MAX` and does not fail the hardware apply for that reason alone

#### Scenario: History days below min clamps on restore
- **WHEN** a restore file’s hardware has `historyMaxStoreDays` less than 1 and the operator confirms restore
- **THEN** the host stores 1 (the firmware minimum)

#### Scenario: Invalid entry size snaps to allowed choice
- **WHEN** a restore file’s hardware has `historyEntrySize` 300 and the operator confirms
- **THEN** the host stores the nearest allowed entry size among 128/256/384/512/768/1024/1536/2048 (or factory default on a tie)

### Requirement: Maintenance restores settings after confirm
Restore settings SHALL ask the operator to confirm before applying a file. After confirm, the host SHALL replace MQTT, Zigbee, hardware SPI speed, blue/green LED brightness, **history retention/slab fields**, and on P4 the **SD history backup interval** when present in the file, and the registered device list from the file. When `ui.theme` is present, the host SHALL apply it to the **signed-in user** only. When a users list is present, the host SHALL replace the users table from that list (hashes and salts, never plaintext passwords). When a consoles list is present, the host SHALL replace control consoles from that list. When an automations list is present, the host SHALL replace automations from that list. When a cameras list is present, the host SHALL replace the camera registry from that list (including ONVIF username and password). When a scenes list is present, the host SHALL replace the scene registry from that list (model and pins; bake JPEGs kept only when id and bakePath still match). When an **interconnect** slice is present, the host SHALL replace interconnect settings and the paired-router table from that slice. When a **cloud** slice is present, the host SHALL replace the cloud connection settings from that slice and reconnect the cloud tunnel with the restored configuration. The host SHALL leave Wi-Fi unchanged even if the file contains a wifi object. A file that is not valid JSON, or that lacks a usable settings body, SHALL be rejected and SHALL NOT write settings. Only `isAdmin` SHALL restore settings. Devices Export/Restore on the Devices page SHALL remain. A restore file whose `hardware` object lacks brightness fields SHALL keep the host’s current brightness values. A restore file whose `hardware` object lacks the SD backup interval SHALL keep the host’s current interval (or factory default if never set). Bounded numeric Hardware fields present in the file SHALL be clamped to this firmware’s min/max (or discrete allowed set) rather than rejecting restore for being out of range.

#### Scenario: Confirm then apply
- **WHEN** the operator chooses Restore settings, selects a valid export file, and confirms
- **THEN** MQTT, Zigbee, hardware, theme for the signed-in user, devices, and users (when present in the file) match the file and Wi-Fi settings are unchanged

#### Scenario: Restore applies LED brightness
- **WHEN** the file’s hardware has `blueLedBrightness` 25 and `greenLedBrightness` 80 and the operator confirms
- **THEN** those brightness values are stored and applied on the host (and pushed to the slave when linked)

#### Scenario: Restore applies SD backup interval
- **WHEN** a P4 restore file’s hardware has SD history backup interval 45 and the operator confirms
- **THEN** that interval is stored and used for the next SD backup countdown

#### Scenario: Cancel confirm
- **WHEN** the restore confirm dialog is visible and the operator cancels
- **THEN** no settings or devices are written

#### Scenario: Wi-Fi in file is ignored
- **WHEN** the file includes a wifi password different from the running host and the operator confirms restore
- **THEN** the host Wi-Fi password is unchanged

#### Scenario: Users in file replace the table
- **WHEN** an `isAdmin` operator confirms restore of a valid file whose users list differs from the host
- **THEN** the host users table matches the file (hashes, not plaintext passwords)

#### Scenario: Consoles in file replace layouts
- **WHEN** an `isAdmin` operator confirms restore of a valid file that includes consoles
- **THEN** control consoles on the host match that file

#### Scenario: Automations in file replace definitions
- **WHEN** an `isAdmin` operator confirms restore of a valid file that includes automations
- **THEN** host automations match that file’s persisted definitions

#### Scenario: Cameras in file replace registry with credentials
- **WHEN** an `isAdmin` operator confirms restore of a valid file that includes cameras with usernames and passwords
- **THEN** the host camera registry matches that file, including each camera’s username and password

#### Scenario: Out-of-range history size clamps on restore
- **WHEN** the file’s hardware has `historyMaxSizeKiB` above this firmware’s maximum and the operator confirms
- **THEN** restore succeeds with that field stored at the firmware maximum

#### Scenario: Out-of-range brightness does not reject restore
- **WHEN** the file’s hardware has `blueLedBrightness` 0 or 101 and the operator confirms
- **THEN** restore succeeds and that brightness is stored as the factory default (100)

#### Scenario: Restore applies interconnect
- **WHEN** the file includes an interconnect slice with role Extender and a paired Main identity and the operator confirms
- **THEN** the host stores that interconnect configuration from the file

#### Scenario: Restore applies cloud connection
- **WHEN** the file includes a cloud slice with a cloud endpoint, router identity, enrollment secret, enable flag, and TLS pin and the operator confirms
- **THEN** the host stores that cloud connection configuration and starts connecting the cloud tunnel with it

## ADDED Requirements

### Requirement: Cloud section is admin-only and searchable
The console SHALL provide a **Cloud** main section for `isAdmin` users, placed between
**Interconnection** and **System**. A **Cloud** entry SHALL be searchable in the global
command palette and SHALL navigate to the Cloud section. Non-admin users SHALL NOT see the
Cloud entry, and cloud APIs SHALL reject non-admin sessions.

#### Scenario: Admin opens Cloud from the sidebar
- **WHEN** an `isAdmin` clicks Cloud in the sidebar
- **THEN** the Cloud panel becomes visible without a full page reload

#### Scenario: Global search finds Cloud
- **WHEN** an `isAdmin` types `cloud` in the global search
- **THEN** the palette lists the Cloud section and activating it opens the Cloud panel

#### Scenario: Non-admin receives no Cloud UI
- **WHEN** a non-admin opens the console
- **THEN** the Cloud sidebar entry is hidden and cloud API calls return a forbidden response

### Requirement: Cloud onboarding UI collects VPS inputs and confirms host key
The Cloud section SHALL contain VPS onboarding fields (address, SSH port and user, auth
method, password or PEM private-key input, optional public host/domain, optional first cloud
admin for a clean VPS), show the VPS host-key SHA-256 fingerprint for explicit confirmation
before authentication, and MUST NOT offer an arbitrary remote-command field. SSH password
and key inputs MUST open empty and use normal enabled input styling.

#### Scenario: Onboarding form starts without secrets
- **WHEN** an admin opens the Cloud section before starting onboarding
- **THEN** the SSH password/key inputs are empty and no credential value is prefilled or displayed

#### Scenario: Fingerprint confirmation precedes provisioning
- **WHEN** the admin starts onboarding and the host-key check returns a fingerprint
- **THEN** the UI shows the fingerprint and only continues provisioning after explicit confirmation

#### Scenario: No arbitrary remote command control
- **WHEN** an admin views the Cloud section
- **THEN** no field or button allows entering or running arbitrary shell commands on the VPS

### Requirement: Cloud provisioning UI shows progress, cancel, and clearing
During provisioning the Cloud section SHALL show the current stage and a Cancel control.
SSH password/key inputs MUST be cleared on success, failure, or cancel and never echoed into
status or log text. After success the section SHALL show cloud endpoint, router identity,
connection state, and last error.

#### Scenario: Progress and cancel are visible
- **WHEN** onboarding is running
- **THEN** the section shows the current stage and a Cancel control, and after cancel the SSH fields are empty

#### Scenario: Successful onboarding shows status and clears fields
- **WHEN** onboarding succeeds
- **THEN** the SSH fields are empty and the section shows the cloud endpoint, router identity, and current connection state

### Requirement: Cloud unlink UI requires confirmation
After a cloud connection is configured, the Cloud section SHALL offer **Unlink cloud**.
Choosing it SHALL show a confirmation dialog and remove the connection only after
confirmation, with the destructive action placed last and separated from Cancel.

#### Scenario: Unlink asks for confirmation
- **WHEN** the admin chooses Unlink cloud
- **THEN** a confirmation dialog appears and the connection is removed only after confirmation, with the destructive action separated from Cancel

### Requirement: Maintenance copy mentions cloud settings in export and restore
System → Maintenance SHALL state in the settings export hint and the restore confirmation
copy that cloud connection settings (cloud endpoint, router identity, enrollment secret,
enable flag, and TLS pin) are included, and that VPS SSH credentials are never stored or
exported.

#### Scenario: Export hint mentions cloud
- **WHEN** an `isAdmin` opens System → Maintenance
- **THEN** the settings export hint mentions that cloud connection settings are included and SSH credentials are never included

#### Scenario: Restore confirmation mentions cloud
- **WHEN** an `isAdmin` confirms Restore settings
- **THEN** the confirmation dialog mentions that cloud connection settings are replaced and the tunnel reconnects
