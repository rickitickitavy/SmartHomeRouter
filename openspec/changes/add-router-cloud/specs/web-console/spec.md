# Spec Delta

## MODIFIED Requirements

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

### Requirement: Interconnection section has Local and Cloud tabs
The Interconnection main section SHALL present **Local** and **Cloud** tabs. **Local** SHALL
be selected by default and SHALL contain the existing Interconnection content unchanged
(role/name/port, pairing, paired-router table/status). **Cloud** SHALL contain all cloud UI
(deployment, join, connection status, unlink, onboarding). Selecting a tab SHALL show its
panel and hide the other without a full page reload.

#### Scenario: Default Local tab shows existing content
- **WHEN** an `isAdmin` opens Interconnection
- **THEN** the Local tab is active and shows the existing Interconnection settings and paired-router/Extender main content unchanged

#### Scenario: Cloud tab contains cloud UI
- **WHEN** an `isAdmin` selects the Cloud tab
- **THEN** the Cloud panel shows all cloud deploy/join/status/unlink UI while the Local panel is hidden

#### Scenario: Switching tabs does not reload
- **WHEN** an `isAdmin` switches between Local and Cloud and back
- **THEN** tab switching happens without a full page reload and the Local Interconnection content remains available

### Requirement: Interconnection Cloud tab is admin-only and searchable
Only `isAdmin` users SHALL see, select, or use the Interconnection **Cloud** tab; cloud APIs
SHALL still reject non-admin sessions. The global command-palette entry **Cloud** SHALL
navigate `isAdmin` users to Interconnection → Cloud tab. No separate Cloud sidebar entry
SHALL exist.

#### Scenario: Admin opens Cloud tab from Interconnection
- **WHEN** an `isAdmin` clicks the Cloud tab in Interconnection
- **THEN** the Cloud panel becomes visible without a full page reload

#### Scenario: Global search opens Cloud tab
- **WHEN** an `isAdmin` types `cloud` in the global search
- **THEN** the palette lists Cloud and activating it opens Interconnection with the Cloud tab active

#### Scenario: Non-admin receives no Cloud tab UI
- **WHEN** a non-admin opens the console
- **THEN** the Cloud tab is hidden and cloud API calls return a forbidden response

#### Scenario: No Cloud sidebar entry
- **WHEN** an `isAdmin` views the sidebar
- **THEN** the sidebar entries remain the original order without a separate Cloud entry

### Requirement: Cloud tab deployment UI collects VPS inputs and confirms host key
The Interconnection **Cloud** tab SHALL offer cloud-owner deployment fields (VPS address,
SSH port and user, auth method, password or PEM private-key input, optional public
host/domain, and first global admin credentials for a clean VPS), show the VPS host-key
SHA-256 fingerprint for explicit confirmation before authentication, and MUST NOT offer an
arbitrary remote-command field. SSH password and key inputs MUST open empty and use normal
enabled input styling.

#### Scenario: Deployment form starts without secrets
- **WHEN** an admin opens Interconnection → Cloud tab before starting deployment
- **THEN** the SSH password/key inputs are empty and no credential value is prefilled or displayed

#### Scenario: Fingerprint confirmation precedes provisioning
- **WHEN** the admin starts deployment and the host-key check returns a fingerprint
- **THEN** the UI shows the fingerprint and only continues provisioning after explicit confirmation

#### Scenario: No arbitrary remote command control
- **WHEN** an admin views the Cloud tab
- **THEN** no field or button allows entering or running arbitrary shell commands on the VPS

### Requirement: Cloud tab deployment UI shows progress, cancel, and clearing
During deployment the Cloud tab SHALL show the current stage and a Cancel control. SSH
password/key inputs MUST be cleared on success, failure, or cancel and never echoed into
status or log text. After success the Cloud tab SHALL report the deployed cloud endpoint and
that the router is not yet attached to an account, with Join cloud available for attachment.

#### Scenario: Progress and cancel are visible
- **WHEN** deployment is running
- **THEN** the Cloud tab shows the current stage and a Cancel control, and after cancel the SSH fields are empty

#### Scenario: Successful deployment shows ready cloud and clears fields
- **WHEN** deployment succeeds
- **THEN** the SSH fields are empty and the Cloud tab reports the cloud endpoint as ready with Join cloud available rather than showing an implicit router connection

### Requirement: Cloud tab offers join-existing-cloud flow without VPS access
The Cloud tab SHALL offer a **Join cloud** flow where a router admin enters only the cloud
URL and an account join code generated in the cloud portal; it MUST NOT ask for VPS SSH
credentials or expose cloud account/user/VPS management. It SHALL verify the cloud
certificate, confirm replacing an existing cloud connection before joining another cloud,
and clear the join code on success, failure, or cancellation.

#### Scenario: Join form asks only for cloud URL and code
- **WHEN** an admin opens Join cloud in the Cloud tab
- **THEN** the UI asks for the cloud URL and join code with no SSH username/password/key fields

#### Scenario: Join code clears after success or failure
- **WHEN** join succeeds, fails, or is cancelled
- **THEN** the join code input is empty and the code is not shown in status text or logs

#### Scenario: Replacing existing cloud asks for confirmation
- **WHEN** the router already has a cloud connection and the admin starts Join cloud
- **THEN** the UI warns that the existing cloud connection will be replaced and proceeds only after confirmation

#### Scenario: Join success shows connection status
- **WHEN** Join cloud succeeds
- **THEN** the Cloud tab shows the new cloud endpoint, router identity, and connection state without exposing cloud management controls

### Requirement: Cloud tab provisioning UI shows progress, cancel, and clearing
During join provisioning the Cloud tab SHALL show the current stage, clear errors, and a
Cancel control. After success it SHALL show the new cloud endpoint, router identity, and
tunnel connection state.

#### Scenario: Join progress and cancel are visible
- **WHEN** Join cloud is running
- **THEN** the Cloud tab shows the current stage and a Cancel control, and after cancel the join code field is empty

### Requirement: Cloud tab unlink UI requires confirmation
After a cloud connection is configured, the Cloud tab SHALL offer **Unlink cloud**.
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
