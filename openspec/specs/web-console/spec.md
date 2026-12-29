# web-console Specification

## Purpose

Gives the Mini-HA router a browser console on its own IP so an operator can open a tabbed UI covering Wi-Fi AP/STA, MQTT, Zigbee, device registry, automations, security/RBAC, control consoles, appearance, joined firmware update, and recent logs without the USB CLI.

## Requirements

### Requirement: Console is reachable over HTTP

The firmware MUST serve an HTTP web console on port 80 whenever Wi-Fi AP or STA has an address. Opening the device root URL MUST return the console page (login form when there is no session, signed-in chrome when there is a valid session). The USB CLI, MQTT, and Zigbee control paths MUST keep working while the console is served. Protected console APIs MUST require a valid session.

#### Scenario: Open console on AP

- **WHEN** the gateway is in AP mode and a client opens `http://192.168.0.1/`
- **THEN** the browser receives the web console HTML

#### Scenario: Open console on STA

- **WHEN** the gateway has a STA address and a client opens `http://<sta-ip>/`
- **THEN** the browser receives the same web console HTML

#### Scenario: Wi-Fi is down

- **WHEN** neither AP nor STA is up
- **THEN** the console is not reachable on the LAN and existing USB CLI behavior is unchanged

### Requirement: Console stays reachable after STA address refresh
When the host is in STA mode and the station obtains an IPv4 address after a disconnect, roam, or DHCP renew, the HTTP web console on port 80 MUST answer on that current STA address. ICMP reachability and MQTT client traffic MUST NOT be treated as proof that the console is already bound. The first HTTP bind after a successful boot join MUST remain the bind used until a later STA address event; that first bind MUST NOT be torn down immediately. USB CLI, MQTT, and Zigbee/SPI control MUST keep working while the console listen socket is rebound.

On **ESP32-P4** hosts (Wi‑Fi via ESP-Hosted C6), the same reachability rule MUST also hold after a Hosted transport or remote Wi‑Fi stack recovery that leaves STA usable again even when classic STA disconnect / lost-IP / GOT_IP edges (and a polled connected-state drop) did not fire. That Hosted recovery MUST arm the same console listen rebind path used after STA GOT_IP, and the rebind MUST run from the normal host service loop (not from a Wi‑Fi/Hosted event task). ESP32-S3 host behavior for this requirement MUST remain unchanged by this change.

#### Scenario: Console answers after STA reconnect
- **WHEN** STA drops and later has an IPv4 address again
- **THEN** opening `http://<sta-ip>/` returns the console (login or signed-in) without requiring a host reboot

#### Scenario: Console answers after STA GOT_IP without a polled disconnect
- **WHEN** STA reports a new or renewed IPv4 address while ICMP and MQTT still work
- **THEN** the console answers on that STA address after the listen socket is rebound

#### Scenario: First bind after boot is not torn down immediately
- **WHEN** the host has just bound the console after the boot STA join succeeded
- **THEN** that first bind is not immediately ended solely because of the boot GOT_IP

#### Scenario: P4 Hosted recovery without classic STA edges
- **WHEN** the ESP32-P4 host is in STA mode, Hosted/C6 Wi‑Fi or transport recovers while ICMP and MQTT still work, and no STA disconnect/GOT_IP (and no polled disconnect edge) armed rebind
- **THEN** the host still arms and runs the console listen rebind so `http://<sta-ip>/` answers again without a host reboot

#### Scenario: S3 unchanged
- **WHEN** an ESP32-S3 host recovers STA using the existing disconnect/GOT_IP/polled path
- **THEN** console rebind behavior remains the pre-change S3 path (no Hosted-specific arm required)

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

### Requirement: Automation section lists automations
The Automation section MUST show a narrow left group list and a table of automations. The group list MUST start with **All**, then distinct non-empty groups, and include **Not in group** when any ungrouped automation exists (or always as a selectable bucket). Selecting **All** MUST show every automation. Selecting a named group MUST show only automations with that `group`. Selecting **Not in group** MUST show only automations with empty `group`. The table MUST have exactly these columns in this order: **Name**, **Active**, **Use timer**, **Timer default**, **Counting**, **Time left**, **Last performed**. The header MUST NOT be replaced at runtime with a different column set, and the name column MUST contain only the automation name (no “Automation” header or summary line in the name cell). The active column MUST size to its header and toggle content rather than absorbing leftover table width. Clicking anywhere in a row MUST open that automation's edit dialog, except a click on the active toggle. Buttons Add, Export all, and Import all remain. Import all MUST merge (upsert by `name`, keep automations not present in the file); the confirm dialog before Import all MUST state that merge behavior. Only `isAdmin` MUST see Automation.

#### Scenario: Original automation columns
- **WHEN** an `isAdmin` opens Automation and at least one automation is stored
- **THEN** the table header is exactly Name, Active, Use timer, Timer default, Counting, Time left, Last performed

#### Scenario: Row click opens the editor
- **WHEN** the operator clicks an automation row outside its active toggle
- **THEN** the edit dialog opens for that automation

#### Scenario: Name column has no automation summary
- **WHEN** the Automation table renders a row for a stored automation
- **THEN** the name cell shows only that automation's name

#### Scenario: Active column fits its content
- **WHEN** the Automation table is shown on a wide viewport
- **THEN** the Active column is no wider than its header and toggle content and does not take the table's leftover width

#### Scenario: Filter by group
- **WHEN** an `isAdmin` selects group `Lights` and two automations have that group
- **THEN** the table shows only those two rows

#### Scenario: All shows everything
- **WHEN** an `isAdmin` selects **All**
- **THEN** the table includes automations from every group and ungrouped ones

#### Scenario: Open Automation list
- **WHEN** an `isAdmin` opens Automation and at least one automation is stored
- **THEN** each visible row shows name, active, and last performed when known

#### Scenario: Import all confirm mentions merge
- **WHEN** the operator chooses Import all and a confirm dialog is shown
- **THEN** the message indicates merge/upsert behavior and that existing automations not in the file are kept

### Requirement: Automation edit dialog import and export
Add or row edit MUST open an edit dialog with **General** (Active, then Name, then Group, Debug; no title), **Trigger** (countdown TIMER controls first, then **Time change**, then listening devices with typed parameter pickers), Condition (enable checkbox plus editor when enabled, with typed comparison pickers including Current time time-of-day / day-of-week), actions (device actions with typed pickers, automation targets, or **e-mail**), Export, and Import. Dialog Import MUST be enabled only when the form is empty (no listeners, no actions, condition disabled or empty, TIMER `use` false / defaults unset, Time change false). Dialog Export MUST download one JSON file named from the automation’s `name`.

#### Scenario: Group after name
- **WHEN** the operator opens the automation edit dialog
- **THEN** the Group field appears immediately below Name and accepts typed text or a choice from existing groups

#### Scenario: Empty-only dialog import
- **WHEN** the edit dialog already has a listener, action, TIMER `use` true, or Time change true
- **THEN** Import is disabled

#### Scenario: No Title field
- **WHEN** the operator opens the automation edit dialog
- **THEN** there is no Title input

#### Scenario: Email among action targets
- **WHEN** the operator opens the Actions editor target control
- **THEN** the options include device, automation, and e-mail

### Requirement: Automation Time change trigger control
The automation edit dialog Trigger section MUST offer a **Time change** control (checkbox or equivalent) that persists with the automation. When on, the UI MUST present it as a minute-boundary schedule trigger (fires each local minute at :00). Operators MUST be able to turn it on without adding a listening device.

#### Scenario: Enable Time change without listeners
- **WHEN** an admin opens a new automation and turns Time change on with no listen rows
- **THEN** the dialog keeps Time change on and does not require a listen row for that control

### Requirement: Condition editors for time of day and day of week
When building a condition comparison on Current time, the Condition editor MUST let the operator choose **Time of day** or **Day of week**. Time of day MUST use an HH:MM value control and GREATER / EQUAL / LESS. Day of week MUST use Monday=1 … Sunday=7 (labels MAY show weekday names) and GREATER / EQUAL / LESS. EQUAL MUST be available for both (unlike the prior GREATER/LESS-only Current time UI).

#### Scenario: Time of day equal
- **WHEN** the operator picks Current time → Time of day, EQUAL, and `06:30`
- **THEN** the saved condition stores that shape for round-trip

#### Scenario: Day of week Sunday
- **WHEN** the operator picks Current time → Day of week, EQUAL, and Sunday
- **THEN** the saved compare value is `7`

### Requirement: Automation Trigger rows use typed parameters

Each Trigger (listening) row under **Triggered by devices** MUST let the operator choose a registered device, a channel when that device has more than one channel (channel control MUST be hidden when only one channel is available), and either a **known parameter** for that device’s classified type or **CUSTOM**. When CUSTOM is selected, the row MUST show cluster and attrId fields for entry (hex). The row MUST also expose **Event type** with options **Change** and **Any value**, default **Change**, with a field label on the same line as each control (including a **Field** label for the parameter picker). Channel / Cluster / Attr controls MUST be hidden when not applicable. The Remove control on Trigger rows MUST use the same compact button sizing as Remove controls in Condition and Actions (`btn-inline` / shared editor button style).

#### Scenario: Hide single-channel picker

- **WHEN** the operator selects a device that has only one channel on a Trigger row
- **THEN** no channel control is shown for that row

#### Scenario: Add listen uses known param

- **WHEN** the operator adds a Trigger listen row for an On/Off device
- **THEN** the row offers known parameters for that type (including Status) and CUSTOM, and Event type defaults to Change

#### Scenario: Labels on same line

- **WHEN** the automation edit dialog shows a Triggered by devices row
- **THEN** Device, Channel (when shown), Field, Event type (and custom cluster/attr when shown) each have a label on the same line as their control

#### Scenario: Custom shows cluster and attrId

- **WHEN** the operator chooses CUSTOM on a Trigger row
- **THEN** cluster and attrId inputs are visible and required for a complete custom binding

#### Scenario: Trigger Remove matches other editors

- **WHEN** the operator views Trigger, Condition, and Actions Remove buttons
- **THEN** Trigger Remove uses the same compact inline button styling as the other Remove buttons

### Requirement: Automation Condition comparisons use typed parameters
Each condition comparison MUST use the same device / channel / known-parameter-or-CUSTOM picker as Trigger. For a known parameter, the compare value MUST be chosen or entered against the host’s interpreted status vocabulary for that parameter. For CUSTOM, GREATER/LESS MUST apply to numeric VAL; EQUAL MAY use interpreted status text (for example DRY) or a numeric value.

#### Scenario: Custom condition uses VAL
- **WHEN** the operator saves a CUSTOM condition comparison with GREATER and value `42`
- **THEN** evaluation compares the numeric attribute VAL to 42

#### Scenario: Custom EQUAL to status text
- **WHEN** the operator saves a CUSTOM condition comparison with EQUAL and value `DRY`
- **THEN** the dialog stores that binding and the host accepts it

#### Scenario: Known On/Off status compare
- **WHEN** the operator picks an On/Off device’s Status parameter and EQUAL to ON
- **THEN** the dialog stores a known Status binding that compares the interpreted ON/OFF status

### Requirement: Automation device actions use typed parameters
Each device-target action MUST use the same device / channel / known-parameter-or-CUSTOM picker pattern as Trigger. Known parameters MUST map to the existing device-command payloads for that type (for example On/Off ON/OFF, window covering open/close/stop/position). When CUSTOM is selected, the row MUST show cluster, command, and value fields (cluster and command as hex).

#### Scenario: Custom action fields
- **WHEN** the operator chooses CUSTOM on a device action
- **THEN** cluster, command, and value inputs are visible

#### Scenario: Known dimmer light level
- **WHEN** the operator picks Light level on a level-capable device action
- **THEN** the dialog collects the level value and stores a known Light-level action binding

### Requirement: Known parameter lists by device type
The console MUST offer known parameters based on the device’s classified type (and related clusters when present), including at least: Window covering — Status (STOPPED, UP, DOWN) and Position; On/Off — Status (ON, OFF); Level/dimmer — Status (ON, OFF) and Light level; measurement sensors — Sensor value (and Battery level when the device exposes battery); IAS zone — zone Status (LEAK/DRY style strings the host already publishes); User data — each logical name from that device’s persisted `userDataFields` in schema order. Devices with no matching catalog entry MUST still offer CUSTOM. For `userData`, CUSTOM remains available in addition to the named fields.

#### Scenario: Window covering known list
- **WHEN** the operator selects a window-covering device on Trigger or Condition
- **THEN** the parameter list includes Status and Position plus CUSTOM

#### Scenario: User data named fields
- **WHEN** the operator selects a `userData` device whose schema has fields `temp` and `label` on Trigger, Condition, Actions, or a console binding param picker
- **THEN** the parameter list includes `temp` and `label` (in that order) plus CUSTOM

### Requirement: Automation actions target devices or automations
The edit dialog Actions editor MUST let each action target a device (payload/channel as Manual command), an automation, or **e-mail**. Automation-target ops MUST include ENABLE and DISABLE; when the selected target automation uses a timer, ops MUST also include STOP TIMER, START TIMER, and RESTART TIMER. START TIMER MUST allow an optional countdown time when the target has no default time. An **e-mail** target MUST use the email action editor fields (receivers, theme, message, parameters).

#### Scenario: Automation action ops
- **WHEN** the operator adds an action targeting an automation that uses a timer
- **THEN** the op list includes ENABLE, DISABLE, STOP TIMER, START TIMER, and RESTART TIMER

#### Scenario: Device action unchanged shape
- **WHEN** the operator adds a device-target action
- **THEN** the row uses device, channel, and payload controls like Manual command

#### Scenario: Email target shape
- **WHEN** the operator adds an action targeting e-mail
- **THEN** the row shows receivers, theme, message, and the email parameter list

### Requirement: Devices card lists registered devices and can add one
The Devices section SHALL show a table of registered devices (at least IEEE, friendly name, last RSSI when known) and Add device, Export, and Restore. Opening Devices SHALL load the registered list from the host. After a successful parameter Save, the table SHALL include the new row without requiring a full page reload.

#### Scenario: Open Devices
- **WHEN** the operator opens the Devices section and the host has at least one registered device
- **THEN** that device appears in the table

#### Scenario: Empty map
- **WHEN** the operator opens Devices and no devices are registered
- **THEN** the table is empty and Add device is still available

### Requirement: Add device uses a search dialog then a parameter dialog

Add device SHALL open a search dialog that contains a table of found-but-unregistered devices, a Search control, and an MQTT DEVICE control. Opening the dialog SHALL NOT start pairing. Search SHALL start pairing on the slave only when clicked and SHALL update the found table as the host learns new joins. Add SHALL be enabled only when one found row is selected. Add SHALL close the search dialog and open a parameter dialog for that Zigbee device with transport `zigbee`. MQTT DEVICE SHALL open a parameter dialog for a new `mqtt` device without requiring a found row. The Zigbee parameter dialog SHALL show IEEE (not editable) and SHALL accept friendly name and MQTT topic fields. The MQTT create dialog SHALL accept editable IEEE, friendly name, MQTT topic fields, and cluster type. Save SHALL persist the device and close the parameter dialog. Dismissing the search dialog SHALL stop pairing search.

#### Scenario: Search fills the found table

- **WHEN** the search dialog is open, the operator clicks Search, and an unregistered device joins
- **THEN** that device appears in the found table without closing the dialog

#### Scenario: Add then Save

- **WHEN** the operator selects a found device, clicks Add, fills the parameter form, and clicks Save
- **THEN** the dialogs are closed and the Devices table shows the new registered device with transport `zigbee`

#### Scenario: Cancel search

- **WHEN** the operator closes the search dialog without Add
- **THEN** no new registered device is written and pairing search stops

#### Scenario: WIFI DEVICE then Save

- **WHEN** the operator clicks MQTT DEVICE, fills IEEE, name, and topics, and saves
- **THEN** the Devices table shows the new registered device with transport `mqtt`

### Requirement: ZigBee tab edits the Zigbee group

The ZigBee tab MUST show and allow saving CHANNEL and **Zigbee search window (sec)** (stored as `permitJoinOnBootSec`) from the Zigbee group record. CHANNEL MUST be 11–26. Zigbee search window MUST be 0–254 seconds. The page MUST load those values from `GET /api/zigbee` when the tab opens and on first page load, and MUST persist them with `POST /api/zigbee`. Saving MUST write EEPROM and apply the radio settings without restarting the router. Reset MUST reload stored values and MUST NOT write settings.

#### Scenario: Load Zigbee settings

- **WHEN** the operator opens the ZigBee section
- **THEN** CHANNEL and Zigbee search window (sec) show the values stored on the host

#### Scenario: Save Zigbee settings

- **WHEN** the operator sets a valid channel and Zigbee search window duration and saves
- **THEN** the Zigbee group is persisted and the radio settings are applied without a router restart

### Requirement: Settings are stored in groups

Persistent settings MUST live in `GlobalSettings` as separate group records. Each functional group MUST be one record. The Wi-Fi group record MUST contain BSSID, PASSWORD, DEVICE_NAME, AP IP, MODE, and OTG_ENABLED. Default MODE MUST be AP. Default BSSID MUST be `z2m-gateway` and MUST be the network name for both STA join and AP advertise. Default PASSWORD MUST be `00000000` for both AP and STA. Default AP IP MUST be `192.168.0.1` and MUST apply only when the radio is in AP mode. Default OTG_ENABLED MUST be false. DEVICE_NAME MUST be used only as the Wi-Fi hostname and MUST NOT be used as the AP or STA network name. Other existing setting fields MUST be placed in their own group records without changing their meaning in this change.

#### Scenario: Defaults on first boot

- **WHEN** settings are uninitialized and defaults are written
- **THEN** the Wi-Fi group has MODE AP, OTG_ENABLED false, PASSWORD `00000000`, AP IP `192.168.0.1`, BSSID `z2m-gateway`, and a default DEVICE_NAME used only as hostname

#### Scenario: Wi-Fi group is one record

- **WHEN** the firmware reads or writes Wi-Fi configuration
- **THEN** BSSID, PASSWORD, DEVICE_NAME, AP IP, MODE, and OTG_ENABLED are stored together in the Wi-Fi group record

### Requirement: WiFi tab edits the Wi-Fi group

The WiFi tab MUST show and allow saving BSSID, PASSWORD, DEVICE_NAME, AP IP, MODE (AP or STA), and OTG_ENABLED. AP IP MAY be hidden while MODE is STA. Saving MUST persist the Wi-Fi group and apply the boot rules on the next Wi-Fi start (restart is allowed). BSSID is one network-name string for STA and AP (not a MAC address). DEVICE_NAME MUST NOT be written to MQTT or Zigbee settings.

#### Scenario: Save STA settings

- **WHEN** the operator sets MODE to STA, enters router BSSID and PASSWORD, and saves
- **THEN** the Wi-Fi group is persisted with those values and MODE STA

#### Scenario: Save AP settings

- **WHEN** the operator sets MODE to AP, enters BSSID and PASSWORD, and saves
- **THEN** the Wi-Fi group is persisted with those values and MODE AP

### Requirement: Wi-Fi boot mode and AP naming

If BSSID is empty at boot, the device MUST start in AP mode using the default BSSID `z2m-gateway`. If MODE is STA and BSSID is set, the device MUST try to join that network for 5 seconds. If the join does not succeed in that window, the device MUST switch to AP mode using the same BSSID and MUST remain in AP until the next boot or a settings apply. The AP IPv4 address MUST be the stored AP IP (default `192.168.0.1`). PASSWORD MUST be the PSK for both STA join and AP (default `00000000`). DEVICE_NAME MUST be applied only as the Wi-Fi hostname. OTG_ENABLED MUST be persisted and shown; it MUST NOT change radio mode in this change.

#### Scenario: Unconfigured starts AP

- **WHEN** the device boots with default Wi-Fi settings (MODE AP, BSSID `z2m-gateway`)
- **THEN** it starts AP and does not attempt STA

#### Scenario: STA connects within 5 seconds

- **WHEN** the device boots with MODE STA and a configured BSSID and the router accepts the join within 5 seconds
- **THEN** the device stays in STA with a LAN address

#### Scenario: STA fails then AP uses the same BSSID

- **WHEN** the device boots with MODE STA and a configured BSSID and the join does not succeed within 5 seconds
- **THEN** the device switches to AP and the AP network name is that same BSSID

#### Scenario: Configured AP uses BSSID

- **WHEN** the device boots with MODE AP and BSSID `z2m-gateway`
- **THEN** it starts AP whose network name is `z2m-gateway`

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

### Requirement: Firmware update uploads one package for both chips
The Update tab MUST show the running firmware version and accept a **joined firmware package** upload over HTTP (ZIP containing `slave.bin` and `host.bin`). After a valid file is received, the host MUST program the slave from `slave.bin` over SPI first. Only after the slave reports a successful firmware commit MUST the host program itself from `host.bin` and restart. A failed HTTP receive, invalid package, failed slave transfer, or failed slave commit MUST leave the host’s running application unchanged, MUST NOT restart the host, and MUST show a failure on the page.

#### Scenario: Successful firmware upload
- **WHEN** the operator uploads a valid joined package from the Update tab and the slave commit succeeds
- **THEN** the host applies its image and restarts; both chips run the new firmware

#### Scenario: Failed firmware upload
- **WHEN** the upload is rejected or staging fails
- **THEN** the currently running firmware remains unchanged and the page reports the failure

#### Scenario: Slave OTA fails
- **WHEN** the joined package is accepted but the slave transfer or slave commit fails
- **THEN** the host does not apply its image, does not restart for update, and the page reports the failure

### Requirement: Firmware Update shows slave-then-host progress

After the browser finishes sending the firmware file, the Update card SHALL show that the gateway is updating the slave (phase label **RF firmware update**), then the host, until success or failure. The HTTP file-upload progress bar alone SHALL NOT be treated as a completed firmware update. The slave-progress phase label MUST be **RF firmware update** and MUST NOT be **Master to slave**.

#### Scenario: Status after file lands

- **WHEN** the firmware file has finished uploading over HTTP and the slave is still being programmed
- **THEN** the Update card shows that the RF firmware update is in progress and does not claim the device has already restarted

#### Scenario: Phase percents

- **WHEN** firmware update is in progress
- **THEN** the Update card shows upload-to-master percent, RF firmware update percent, and host-apply percent together with the current phase

### Requirement: Firmware Update warns before host reboot

When the host is about to restart after a successful firmware write, the Update card SHALL show a warning that the router will reboot, SHALL count down the 120-second wait, start probing the router 5 seconds after the wait begins, and poll in the background until a response carries a boot ID different from the baseline captured before the update or the 120-second wait expires. An HTTP answer with the old boot ID, a missing boot ID, or a network failure MUST NOT settle the wait as success.

#### Scenario: Router returns within wait

- **WHEN** the host restarts after firmware apply and a polling response carries a different `X-Router-Boot-Id` within the wait deadline
- **THEN** the Update card reports that the update finished successfully

#### Scenario: Router wait times out

- **WHEN** no response with a new boot ID arrives before the wait deadline expires
- **THEN** the Update card reports a wait timeout error

### Requirement: Console HTML and CSS ship inside the firmware image

The host MUST serve the web console HTML and CSS from assets that are part of the application firmware image for the running build. The console page and styles MUST NOT depend on a separately flashed LittleFS web image. Opening `/` or `/index.html` MUST return the console HTML for that firmware version. Requests under `/css/` MUST return the matching stylesheet from the same image.

#### Scenario: Root after firmware-only flash

- **WHEN** the operator has applied a firmware image that includes the console and has not flashed a separate web filesystem image
- **THEN** opening `http://<device-ip>/` returns the console HTML for that firmware version

#### Scenario: Stylesheet from the same image

- **WHEN** the signed-in console page requests its stylesheet under `/css/`
- **THEN** the browser receives the CSS that belongs to that same firmware build

### Requirement: Firmware upload alone updates the console UI

A successful firmware OTA (existing slave-then-host flow) MUST be sufficient to update both the application and the web console UI. The System → Update tab MUST NOT offer a separate LittleFS or web-filesystem upload as the way to refresh console HTML/CSS.

#### Scenario: Update tab has firmware only for UI

- **WHEN** the operator opens System → Update
- **THEN** the page shows the firmware upload path and does not show a filesystem upload control for refreshing the console UI

#### Scenario: New UI after firmware OTA

- **WHEN** the operator completes a successful firmware update that embeds newer console assets
- **THEN** the next full page load of the console shows that newer HTML/CSS without a separate filesystem flash

### Requirement: MQTT card shows stored settings

When the operator opens the MQTT section, each MQTT field SHALL display the value currently stored on the host, including SERVER BORN TOPIC and BORN INTERVAL. Empty stored fields MAY stay empty; the form SHALL NOT stay blank when the device has MQTT settings.

#### Scenario: Open MQTT with saved server

- **WHEN** the host has a stored MQTT server and the operator opens the MQTT card
- **THEN** the server field (and the other MQTT fields, including born topic and interval) show the stored values

### Requirement: MQTT SERVER TYPE replaces ENABLED
The MQTT section MUST show SERVER TYPE as a three-option control (`disable`, `remote`, `local`) and MUST NOT show an ENABLED checkbox. GET `/api/mqtt` MUST return `serverType` as one of those strings. POST `/api/mqtt` MUST persist `serverType` and MUST NOT require a boolean `enabled`. Factory default SERVER TYPE MUST be `disable`. Settings export and restore MUST include `mqtt.serverType`. Restore of a file that still has `mqtt.enabled` and no `serverType` MUST map `false` to `disable` and `true` to `remote`.

#### Scenario: Open MQTT card
- **WHEN** the operator opens the MQTT section
- **THEN** SERVER TYPE shows the stored value and ENABLED is not shown

#### Scenario: Save local
- **WHEN** the operator sets SERVER TYPE to `local` and saves
- **THEN** GET `/api/mqtt` returns `"serverType":"local"`

#### Scenario: Restore legacy enabled
- **WHEN** an admin restores a file whose MQTT object has `"enabled":true` and no `serverType`
- **THEN** stored SERVER TYPE is `remote`

### Requirement: Network E-mail tab
The Network section MUST include an **E-mail** subtab alongside WiFi, MQTT, and ZigBee. Selecting **E-mail** MUST show the E-Mail settings card and hide the other Network tab panels without a full page reload. Only `isAdmin` MUST see Network settings including E-mail (same gate as other Network tabs).

#### Scenario: Open E-mail tab
- **WHEN** the operator opens Network and selects E-mail
- **THEN** the E-Mail card is visible and WiFi/MQTT/ZigBee panels are hidden

### Requirement: E-Mail card edits the email account group
The E-Mail card MUST show and allow saving the outbound email account fields (SMTP host, port, encryption, auth flag, username, password with show/hide, From, display name, Reply-To, EHLO hostname, connection and send timeouts). Load MUST use `GET /api/email`; Save MUST use `POST /api/email`.

#### Scenario: Load email settings
- **WHEN** the operator opens the E-mail tab and the host has a stored SMTP host
- **THEN** the card fields show the stored email account values

#### Scenario: Save email settings
- **WHEN** the operator enters a valid host, port, From, and encryption and saves
- **THEN** the email group is persisted and a later GET returns those values

### Requirement: E-Mail card Reset and footer
Reset on the E-Mail card MUST reload stored values and MUST NOT write settings. Save and Reset MUST remain reachable (scroll or pinned footer like other Network cards).

#### Scenario: Reset reloads without write
- **WHEN** the operator edits a field then clicks Reset
- **THEN** the form shows the last stored values and no new settings write occurs from Reset alone

### Requirement: Email action editor in automations
When an action target is **e-mail**, the Actions row MUST show receivers (text; semicolon-separated), theme (subject), message (multiline body), a parameter list with Add/Remove for at most eight rows, and optional camera snapshot attachment (camera + channel). Each parameter row MUST let the operator pick device, attribute (same known-parameter-or-CUSTOM pattern as Trigger for reading status), and title. The row MUST NOT collect a static value field for the parameter. Switching target away from e-mail MUST hide email-specific fields.

#### Scenario: Email action fields visible
- **WHEN** the operator sets an action target to e-mail
- **THEN** receivers, theme, message, and the parameter list controls are visible

#### Scenario: Parameter uses device attribute title
- **WHEN** the operator adds an email parameter row
- **THEN** the row offers device, attribute, and title inputs and does not offer a static value input

#### Scenario: Eighth parameter is the last Add
- **WHEN** the email action already has eight parameters
- **THEN** Add is disabled or does not create a ninth row

#### Scenario: Optional camera attach
- **WHEN** the operator enables camera attach on an e-mail action and picks channel 2
- **THEN** save persists the camera id and channel with that action

### Requirement: SERVER field hidden when type is local
When SERVER TYPE is `local`, the MQTT SERVER field MUST be hidden and POST `/api/mqtt` MUST NOT require `server`. When SERVER TYPE is `disable` or `remote`, the SERVER field MUST be visible. Empty SERVER on save in those modes MAY keep the stored default host string.

#### Scenario: Local hides SERVER
- **WHEN** the operator selects SERVER TYPE `local`
- **THEN** the SERVER field is not shown

#### Scenario: Remote shows SERVER
- **WHEN** the operator selects SERVER TYPE `remote`
- **THEN** the SERVER field is shown

### Requirement: WiFi card scrolls and keeps Save and Reset reachable

The WiFi section SHALL scroll when its fields do not fit the main panel. Save and Reset SHALL remain usable (visible after scroll or pinned at the bottom of the card). Reset SHALL reload the form from the device without writing new settings.

#### Scenario: Tall WiFi card

- **WHEN** the WiFi fields do not fit the viewport
- **THEN** the operator can scroll the WiFi card and reach Save and Reset

#### Scenario: Reset reloads WiFi

- **WHEN** the operator changes a WiFi field and then clicks Reset
- **THEN** the fields return to the last stored values from the device

### Requirement: Log tab shows recent firmware logs

The Log tab MUST display recent firmware log lines that are also emitted on USB when console logging is enabled. The page MUST be able to refresh that list without leaving the Log tab. Older lines MAY drop when the in-memory buffer is full. The Refresh control MUST stay visible without a second page scroller hiding it, MUST be left-aligned, and MUST use a compact content width (not a full-width bar). The Log card MUST NOT repeat a second “Log” title under the Log tab. The on-screen list MAY show only a bounded tail (on the order of 64 KiB) for UI performance. A **Download full log** control MUST download the entire current ring used length (up to ring capacity, typically the PSRAM ring), not only that on-screen tail. The download MUST use a dedicated full-ring HTTP path that MUST NOT be handled by the bounded view-tail endpoint (including when that view path is a prefix of the download path).

#### Scenario: New log line appears

- **WHEN** the firmware emits a log line and the operator refreshes the Log tab (automatically or manually)
- **THEN** that line appears in the log view (unless it has already aged out of the buffer)

#### Scenario: USB logging still works

- **WHEN** a log line is emitted
- **THEN** it still appears on the USB serial console when USB debug logging is enabled

#### Scenario: Refresh stays visible

- **WHEN** the operator opens System → Log
- **THEN** Refresh is visible, left-aligned, and not stretched across the card

#### Scenario: No duplicate Log title
- **WHEN** the operator opens System → Log
- **THEN** the tab is labeled Log and the card does not show another Log heading

#### Scenario: Download exceeds view cap when ring is larger
- **WHEN** the host log ring holds more than 64 KiB and the operator activates Download full log
- **THEN** the downloaded file size matches the ring’s used length (greater than 64 KiB when the ring holds more)

#### Scenario: Download equals ring when small
- **WHEN** the ring holds less than 64 KiB and the operator activates Download full log
- **THEN** the downloaded file contains the full current ring text

#### Scenario: Download path is not the view-tail response
- **WHEN** the operator activates Download full log while the ring holds more than the on-screen view cap
- **THEN** the response is the full-ring download (attachment of used length), not the bounded view-tail body capped near 64 KiB

### Requirement: Escape dismisses overlay dialogs

The console SHALL treat Escape as dismiss for every overlay dialog (search, device parameters, restore-skipped list, and delete confirm). Escape SHALL run the same dismiss path as that dialog’s Cancel or Close control: it MUST NOT save, MUST NOT confirm delete, and dismissing the search dialog MUST stop pairing search. When more than one overlay is visible, Escape SHALL dismiss only the front-most overlay. Escape SHALL do nothing when no overlay is visible.

#### Scenario: Escape closes search

- **WHEN** the search dialog is visible and the operator presses Escape
- **THEN** the search dialog closes, pairing search stops, and no new registered device is written

#### Scenario: Escape cancels delete

- **WHEN** the delete-confirm dialog is visible and the operator presses Escape
- **THEN** the confirm dialog closes and the selected device remains registered

#### Scenario: Escape ignored with no overlay

- **WHEN** no overlay dialog is visible and the operator presses Escape
- **THEN** the page does not navigate away and no dialog opens or closes

### Requirement: Device parameter dialog includes FULL CONTROL
The Devices parameter dialog SHALL include a FULL CONTROL checkbox as the last setting field (after IEEE, name, channels, and the MQTT topic fields). The control SHALL load from the stored record and SHALL be unchecked when the flag is omitted or off. Save SHALL persist the checkbox with the device. Binary device settings SHALL use a checkbox, not a text field or select of on/off strings.

#### Scenario: New device shows off at the end
- **WHEN** the operator opens the parameter dialog for a newly added device
- **THEN** FULL CONTROL is unchecked and appears after AVAILABILITY

#### Scenario: Load stored on
- **WHEN** the operator opens parameters for a device stored with FULL CONTROL on
- **THEN** the FULL CONTROL checkbox is checked and still last in the form

#### Scenario: Save turns it on
- **WHEN** the operator checks FULL CONTROL and saves
- **THEN** the stored record has FULL CONTROL on

### Requirement: NAME edits rewrite default MQTT topics
While the device parameter dialog is open, each change to NAME SHALL rewrite the state, command, and availability fields to the default topics for that name and the stored MQTT base topic (`{base}/{slug}/state`, `{base}/{slug}/set`, `{base}/{slug}/availability`). This SHALL apply when adding and when editing an existing device.

#### Scenario: Rename rewrites topics
- **WHEN** the operator edits NAME from `switch_1` to `kitchen_lamp`
- **THEN** the three topic fields update to the default pattern that uses `kitchen_lamp`

### Requirement: Double-click opens device edit
A single click on a registered-device table row SHALL select that IEEE and open the parameter dialog for that IEEE, same as Edit. A double-click SHALL NOT be required.

#### Scenario: Double-click row
- **WHEN** the operator single-clicks a registered device row
- **THEN** that row is selected and the edit parameter dialog opens for that device

### Requirement: Devices Export downloads the slave store
Beneath the registered-device table the console SHALL provide Export. Export SHALL download the slave devices store JSON (the same document as System devices.json), for later Restore.

#### Scenario: Export file
- **WHEN** the operator clicks Export
- **THEN** the browser downloads the current slave `devices.json` content

### Requirement: Devices Restore matches System restore
Beneath the registered-device table the console SHALL provide Restore that uses the same file-pick and restore path as System devices.json Restore (one device record at a time to the slave).

#### Scenario: Restore from Devices
- **WHEN** the operator chooses Restore on Devices and selects a valid devices JSON array
- **THEN** missing devices are restored the same way as System devices.json Restore

### Requirement: Search follows the slave join window
Opening the pairing dialog SHALL NOT start pairing. Search and Search on extenders SHALL start only their own master-owned search session when clicked. While that search session or the local join window is active, both Search controls SHALL stay disabled; when the session or local join window ends, Search SHALL become enabled again even if the dialog stays open. Closing the dialog SHALL still stop search. Search status SHALL come from live master search state, not cached `/api/status`.

#### Scenario: Open does not search
- **WHEN** the operator opens Add device
- **THEN** the pairing dialog is visible and the slave join window is not started

#### Scenario: Search until slave ends
- **WHEN** the operator clicks Search and the resulting search session or local join window later ends
- **THEN** Search is enabled again without requiring the dialog to close

#### Scenario: Extenders-only search busy state
- **WHEN** the operator starts Search on extenders and the master search session is active
- **THEN** Search on extenders shows the busy state and both Search controls stay disabled until the session ends or search is stopped

### Requirement: Devices table shows last packet RSSI
The registered-device table SHALL include last received signal strength for each IEEE when the host has stored RSSI from the last inbound Zigbee packet for that device. A device with no received packet yet SHALL show an empty signal cell.

#### Scenario: RSSI after report
- **WHEN** the host has received a packet for a registered IEEE with RSSI −62 dBm
- **THEN** that row shows −62 dBm (or an equivalent dBm display of that value)

### Requirement: Status shows counts, traffic, and version
The Status section SHALL show host online time, master and slave firmware versions, Zigbee and MQTT registered and online device counts, Zigbee and MQTT packet sent/received counts, MQTT local status, MQTT active topic count, MQTT connection count, web and MQTT connection breakdowns with inbound/outbound totals, Wi-Fi mode, BSSID, and Wi-Fi signal strength. Status SHALL obtain these values from the gateway status API. Status SHALL NOT contain settings forms that write configuration.

#### Scenario: Open Status with devices
- **WHEN** the operator opens Status and three Zigbee devices plus one MQTT device are registered with one Zigbee device online
- **THEN** Status shows Zigbee device count 3, Zigbee online 1, MQTT device count 1, MQTT online as reported, master firmware version from the running image, slave firmware version from the last slave report, and Zigbee and MQTT packet counters in Network

### Requirement: Status groups use compact name-value rows
The Status panel SHALL show exactly the original Status content: the original groups and rows in their original order and columns, with no estate summary strip and no collapsible diagnostics wrapper that hides groups by default. Status SHALL render live attributes as groups on a two-column Status stack (one column when the viewport is narrow). Column 1 SHALL place **General**, then **Interconnection**, then **Free memory**, then **CPU** (host busy percents), then **Internal database**, then **SD card**, then **File system**. Column 2 SHALL place **Devices** at the top, then **MQTT**, then **Network**, then **Connections**, then **E-mail**, then **WiFi**. Groups MUST stack with a small 0.75 rem vertical gap between consecutive groups in a column, matching the original console spacing. Each group SHALL have a heading. Each attribute SHALL keep its name and value on a single row. Values in a group SHALL align to the right. Groups SHALL use a mindful width (content plus padding) and SHALL NOT stretch to the full main-panel width. Status SHALL NOT contain settings forms that write configuration.

#### Scenario: Grouped Status layout
- **WHEN** the operator opens Status on a wide viewport
- **THEN** column 1 shows General, Free memory, CPU among its groups, and column 2 starts with Devices, each group narrower than the main panel, with names on the left and values on the right of the same row

#### Scenario: No summary strip above Status
- **WHEN** the operator opens Status
- **THEN** the panel starts with the Status groups and shows no estate summary strip or collapsed diagnostics section above them

#### Scenario: Small gap between groups
- **WHEN** the operator opens Status
- **THEN** consecutive groups in each column keep the original order and column placement with a small 0.75 rem vertical gap

### Requirement: Status Devices group leads column 2
On Status (operator and simple-user), the **Devices** group SHALL appear at the top of column 2. On a single-column Status layout it SHALL follow the column-1 groups (after Free memory / CPU / storage groups) and precede MQTT and later groups.

#### Scenario: Devices at top of column 2
- **WHEN** Status is open for an admin or a simple user on a wide viewport
- **THEN** Devices is the first group in column 2

### Requirement: Status shows host CPU usage
Status SHALL show host CPU busy percent(s) from the gateway status API. On dual-core hosts Status SHALL show CPU0 and CPU1. Unavailable samples SHALL display as an em dash (or equivalent), not as 0%. Operator Status and simple-user Status MUST both show these values when the viewer can open Status. Status SHALL NOT offer settings forms that write CPU configuration. This change does **not** require a Slave CPU row.

#### Scenario: Host dual-core values
- **WHEN** Status is open and the host reports CPU0 12% and CPU1 40%
- **THEN** both operator and simple-user Status show those host percents

#### Scenario: Host sample unavailable
- **WHEN** Status is open and a host CPU sample is not ready
- **THEN** that host CPU row shows as unavailable (em dash), not 0%

### Requirement: Status online time includes days
Status SHALL show host online time as one value on one row. The value SHALL include days, hours, minutes, and seconds derived from host uptime seconds.

#### Scenario: Multi-day uptime
- **WHEN** the host has been up for 90061 seconds
- **THEN** Status online time shows 1 day, 1 hour, 1 minute, and 1 second (any compact `d h m s` wording)

### Requirement: Status Version group
The Version group SHALL show master firmware version and slave firmware version.

#### Scenario: Both versions
- **WHEN** Status is open and the host image is `0.2.21` and the slave last reported `0.2.21`
- **THEN** Version shows master `0.2.21` and slave `0.2.21`

### Requirement: Status Devices group
The Devices group SHALL show Zigbee registered count, Zigbee online count, MQTT registered count, and MQTT online count. The Devices group SHALL NOT show packets sent or packets received.

#### Scenario: Device counters
- **WHEN** three Zigbee devices are registered with one online and two MQTT devices are registered with one online
- **THEN** Devices shows Zigbee devices 3, Zigbee online 1, MQTT devices 2, and MQTT online 1

#### Scenario: No packet rows on Devices
- **WHEN** the operator opens Status
- **THEN** the Devices group has no Packets sent or Packets received rows

### Requirement: Status Network group
The Network group SHALL show Zigbee packets sent, MQTT packets sent, Zigbee packets received, MQTT packets received, **Extender packets sent**, and **Extender packets received**. Values SHALL come from the gateway status API and SHALL NOT mix Zigbee SPI traffic with MQTT application traffic in a single counter. Extender packet totals SHALL be interconnect peer aggregates as specified for Status Network extender packet totals.

#### Scenario: Separate packet counters
- **WHEN** the host has sent 4 Zigbee packets and 2 MQTT packets and received 9 Zigbee packets and 3 MQTT packets
- **THEN** Network shows Zigbee packets sent 4, MQTT packets sent 2, Zigbee packets received 9, and MQTT packets received 3

#### Scenario: Extender totals beside Zigbee MQTT
- **WHEN** Status Network is open on Main with aggregated extender sent 7 and received 4
- **THEN** Network shows those extender totals in addition to the Zigbee and MQTT rows

### Requirement: Status Network shows extender packet totals
Status **Network** SHALL add **Extender packets sent** and **Extender packets received**. On Main these are sums of peer packets Out / In; in role Extender they SHALL be that Extender’s own interconnect packets sent to and received from its Main peer instead of 0. Both Status pages MUST match and values MUST come from the gateway status API.

#### Scenario: Summed peer counters on Main
- **WHEN** Status is open on Main with two paired Extenders whose packets Out are 10 and 5 and packets In are 3 and 2
- **THEN** Network shows Extender packets sent 15 and Extender packets received 5

#### Scenario: No peers
- **WHEN** Status is open on Main with no paired Extenders
- **THEN** Network shows Extender packets sent 0 and Extender packets received 0

### Requirement: Status Connections group
The Connections group SHALL show Web active connections, MQTT inbound connections, MQTT outbound connections, total inbound connections, and total outbound connections. Web active SHALL be the count of all open httpd client sockets (HTTP keep-alive and WebSocket). MQTT inbound SHALL be the onboard broker's real TCP client count. MQTT outbound SHALL be 1 only when SERVER TYPE is remote and the host MQTT client has a live TCP session; when SERVER TYPE is local the host attaches in-process and MQTT outbound SHALL be 0. Total inbound and total outbound SHALL be the host lwIP counts of live TCP sessions (not a sum of the service rows): inbound when the local port matches a listen PCB, outbound otherwise. Totals MAY exceed the sum of the Web and MQTT rows when other TCP sessions are open (for example SMTP, or PCBs not yet reflected in httpd/broker tables). Values SHALL come from the gateway status API.

#### Scenario: Mixed web and MQTT connections
- **WHEN** SERVER TYPE is remote, two httpd client sockets are open, three MQTT clients are connected inbound to the onboard broker, the host MQTT client has a live outbound TCP session, and no other TCP sessions are open
- **THEN** Connections shows Web active 2, MQTT inbound 3, MQTT outbound 1, total inbound 5, and total outbound 1

#### Scenario: Local MQTT has no outbound TCP
- **WHEN** SERVER TYPE is local, the onboard broker is listening, the host client is attached in-process, no remote MQTT clients are connected, and two httpd client sockets are open
- **THEN** Connections shows MQTT outbound 0 and MQTT inbound 0, and Web active 2

#### Scenario: Totals include non-MQTT services
- **WHEN** SERVER TYPE is remote, one httpd client socket is open, MQTT inbound is 0, MQTT outbound is 1, and an additional outbound SMTP TCP session is open
- **THEN** Connections shows Web active 1, MQTT inbound 0, MQTT outbound 1, total inbound at least 1, and total outbound at least 2

#### Scenario: No MQTT traffic
- **WHEN** SERVER TYPE is disable and no httpd client sockets are open and no other TCP sessions are open
- **THEN** Connections shows Web active 0, MQTT inbound 0, MQTT outbound 0, total inbound 0, and total outbound 0

### Requirement: Status MQTT group
The MQTT group SHALL show current mode (`disable`, `remote`, or `local`), runtime status, active MQTT topic count, and MQTT connection count. Runtime status SHALL be `connected` or `not connected` when mode is remote, `listening` or `off` when mode is local, and `off` when mode is disable. Connection count SHALL include remote LAN clients connected to the onboard broker when it is listening, plus the host client when it is connected.

#### Scenario: Local broker with a remote client
- **WHEN** SERVER TYPE is local, the onboard broker is listening, the host client is connected, and one other MQTT client is connected
- **THEN** MQTT shows current mode local, status listening, a topic count, and connections 2

#### Scenario: Broker unused
- **WHEN** SERVER TYPE is disable
- **THEN** MQTT shows current mode disable, status off, and connections is 0

#### Scenario: Remote disconnected
- **WHEN** SERVER TYPE is remote and the host client is not connected
- **THEN** MQTT shows current mode remote and status not connected

### Requirement: Status WiFi group
The WiFi group SHALL show Wi-Fi mode, BSSID (the same network name field as the WiFi card), and Wi-Fi signal strength. When the host is STA-associated, signal strength SHALL be the current STA RSSI. When there is no STA link, signal strength SHALL show an empty or placeholder value, not a stale STA RSSI.

#### Scenario: STA signal
- **WHEN** the host is in STA mode and associated with RSSI −58 dBm and BSSID `home-net`
- **THEN** WiFi shows mode STA, BSSID `home-net`, and signal −58 dBm

#### Scenario: AP without STA
- **WHEN** the host is in AP mode and is not STA-associated
- **THEN** WiFi shows mode AP and a placeholder for signal strength

### Requirement: Pairing found table shows readable device type
The pairing search found table SHALL show a readable device type for each found row. Labels SHALL be: `unknown` → Unknown; `onOff` → On/Off; `iasZone` → IAS Zone; `windowCovering` → Window covering. Manufacturer and model MAY still appear. The type SHALL come from the found-device API, not from the operator.

#### Scenario: Switch appears in Search
- **WHEN** Search is open and an unregistered `onOff` device joins
- **THEN** that row shows On/Off

### Requirement: Device parameters show readonly type

For a `zigbee` device, the device parameter dialog SHALL show the cluster device type as a readonly field. Add from Search SHALL show the found type. Edit of a registered `zigbee` device SHALL show the stored type. Save of a `zigbee` device SHALL persist other editable fields and SHALL NOT take a new type from an editable control. For an `mqtt` device, the cluster device type SHALL be an editable control among Unknown, On/Off, IAS Zone, Window covering, and User data, and Save SHALL persist the chosen type.

#### Scenario: Add shows found type

- **WHEN** the operator Adds a found `iasZone` device
- **THEN** the parameter dialog shows IAS Zone and the operator cannot edit that field

#### Scenario: Edit keeps stored type

- **WHEN** the operator opens parameters for a registered `zigbee` `onOff` device and saves a new name
- **THEN** the type remains `onOff` and the dialog still shows On/Off

#### Scenario: WiFi type editable

- **WHEN** the operator opens parameters for a registered `mqtt` device
- **THEN** the cluster type control is editable and Save can change the stored type

#### Scenario: MQTT User data selectable

- **WHEN** the operator opens parameters for a registered `mqtt` device
- **THEN** the type control includes User data and Save can store type `userData`

### Requirement: Devices table column order
The registered-device table SHALL show columns in this order: online, **Name**, **Type**, **Location**, **Status**, **Battery**, **RSSI**. The **Location** cell SHALL show `local` for a directly reachable device and the original router reference (`#N`) for a device reached through a router; it MUST NOT show the old `Path` header, the word `Direct`, or a `Via N` rewrite. The table SHALL NOT show an IEEE column. IEEE SHALL remain visible on the device parameter dialog and SHALL remain the row identity for selection, edit, delete, and Manual command.

#### Scenario: Column order
- **WHEN** the operator opens Devices and at least one device is registered
- **THEN** the table headers are online, Name, Type, Location, Status, Battery, RSSI and there is no IEEE or Path header

#### Scenario: Local device location
- **WHEN** a registered device is reached directly
- **THEN** its Location cell shows `local`

#### Scenario: Routed device location
- **WHEN** a registered device is reached through router 3
- **THEN** its Location cell shows `#3`

### Requirement: Devices table shows battery percent or N/A
The battery cell SHALL show an integer percentage when the registered list JSON includes a battery percent for that IEEE. When that value is absent, the cell SHALL be empty. The cell MUST NOT show the literal `N/A`, `Mains`, a dash, or any other placeholder text. Battery is live telemetry: the console SHALL NOT present it as an editable device setting.

#### Scenario: Percent after report
- **WHEN** the list JSON for a device includes battery `67`
- **THEN** that row’s battery cell shows `67%`

#### Scenario: No battery yet
- **WHEN** the list JSON for a device omits battery
- **THEN** that row’s battery cell is empty

### Requirement: Devices table shows type-specific status
The status cell SHALL show the last known state for the device type. For `onOff`, each channel SHALL be a small circle: dark for OFF and light for ON. For other types, each channel SHALL show the last report text for that endpoint. When `channels` is `1`, the cell SHALL show one indicator. When `channels` is `0` or `2` through `16`, the cell SHALL show one indicator per channel, bound to inbound reports by the packet `ep`. A channel with no report yet SHALL show an empty or unknown indicator, not a guessed ON. After a boot status read, each `onOff` channel SHALL show the ON or OFF reported for that same endpoint.

#### Scenario: Single-channel on/off on
- **WHEN** a registered `onOff` device has `channels` `1` and last state ON
- **THEN** that row’s status cell shows one light circle

#### Scenario: Parse-mode two endpoints
- **WHEN** a registered `onOff` device has `channels` `0`, endpoint 1 last reported OFF, and endpoint 3 last reported ON
- **THEN** that row’s status cell shows a dark circle for endpoint 1 and a light circle for endpoint 3

#### Scenario: IAS zone text
- **WHEN** a registered `iasZone` device last reported `LEAK` on its status endpoint
- **THEN** that row’s status cell shows `LEAK`

#### Scenario: Four-channel relay after boot
- **WHEN** a registered `onOff` device has `channels` `4` and the boot read reported ON on endpoints 1 and 3 and OFF on endpoints 2 and 4
- **THEN** that row’s status cell shows light, dark, light, dark circles in channel order

### Requirement: Manual command terminal
Beneath the registered-device table the console SHALL provide Manual command. The button SHALL be enabled only when a registered row is selected. Activating it SHALL open a terminal dialog for that IEEE. The dialog SHALL include a read-only answers pane and, below it, a command input. Pressing Enter in the input SHALL send the typed body through the same host command path as that device’s MQTT `set` topic and SHALL NOT require a broker. When the selected device has more than one channel (`channels` `0` or `2`–`16`), the dialog SHALL include a channel dropdown; the chosen channel SHALL select the destination endpoint the same way MQTT suffix or `ch-<ep>##` mapping would. Escape SHALL dismiss the dialog without sending. New inbound messages for that IEEE SHALL append to the answers pane while the dialog is open.

#### Scenario: Send ON like MQTT set
- **WHEN** the operator selects a single-channel device, opens Manual command, types `ON`, and presses Enter
- **THEN** the host sends that body on the same path as a publish to that device’s stored command topic

#### Scenario: Channel dropdown
- **WHEN** the selected device has `channels` `4` and the operator chooses channel 3, types `OFF`, and presses Enter
- **THEN** the host sends `OFF` to endpoint 3 the same way MQTT `set/3` would

#### Scenario: Disabled without selection
- **WHEN** no registered row is selected
- **THEN** Manual command is disabled

### Requirement: Devices row type actions
When the pointer is over a registered-device row that has type actions, the console SHALL show a compact **…** control on the right of that row. Activating **…** SHALL open a menu of actions for that row’s stored type. When `channels` is `2` through `16`, or `channels` is `0` with more than one known endpoint, the top-level menu SHALL list actions only (ON/OFF/TOGGLE or OPEN/CLOSE/STOP). Each action SHALL show a submenu marker and open a submenu whose items are channel numbers only (`1`, `2`, `3`). The submenu SHALL stay inside the visible Devices card so it does not add a card scrollbar. When `channels` is `1`, or `channels` is `0` with no extra endpoints, the menu SHALL list actions once with no channel submenu. `onOff` actions SHALL be ON, OFF, and TOGGLE. `windowCovering` actions SHALL be OPEN, CLOSE, and STOP. `iasZone` and `unknown` SHALL have no type actions and SHALL NOT show **…**. Choosing an action SHALL send that body on the same path as Manual command / MQTT `set` for that IEEE and channel. Activating **…** or a menu item SHALL NOT open the device edit dialog. The table column order SHALL stay online, name, type, status, battery, RSSI; **…** is an overlay, not a new column.

#### Scenario: Hover shows ellipsis
- **WHEN** the pointer is over a registered `onOff` row
- **THEN** a **…** control appears on the right of that row

#### Scenario: Single-channel on/off
- **WHEN** the operator opens **…** on an `onOff` device with `channels` `1` and chooses ON
- **THEN** the host sends `ON` on the same path as Manual command for that IEEE without opening edit

#### Scenario: Multi-channel on/off
- **WHEN** the operator opens **…** on an `onOff` device with `channels` `3`
- **THEN** the top-level menu is ON, OFF, and TOGGLE, and each action’s submenu is `1`, `2`, and `3` only

#### Scenario: Covering stop on channel 2
- **WHEN** the operator chooses STOP for channel 2 on a `windowCovering` device with `channels` `2`
- **THEN** the host sends `STOP` to endpoint 2 the same way MQTT `{set}/2` would

#### Scenario: No actions for IAS
- **WHEN** the pointer is over a registered `iasZone` row
- **THEN** **…** is not shown

### Requirement: Maintenance exports settings without Wi-Fi
System → Maintenance SHALL show **Export settings** above **Restore settings**. Both SHALL use compact inline buttons, not full-width bars. Export SHALL download a JSON file that includes MQTT settings, Zigbee settings, hardware SPI speed and blue/green LED brightness, **history retention/slab fields**, and on P4 the **SD history backup interval** when that setting exists, the signed-in user’s theme, the persisted device list (same device fields as Devices Export, no live telemetry), the users table, control consoles, automations (persisted fields only, no last-activation or TIMER runtime telemetry), cameras (same ONVIF fields as Cameras Export, including each camera’s username and password), scenes (same fields as Scenes store export: id, name, sceneModel, pins, bakePath/hasBake — bake JPEG bytes are not embedded), **interconnect** settings (router name, network role, pairing port, checkAlive interval, zigbee search interval owned by this host, and paired-router identity fields needed to restore peering), and **cloud** connection settings (cloud endpoint, router id, console hostname, enrollment secret, enable flag, optional pinned outer TLS fingerprint, and the router's non-public TLS trust root/leaf certificates and private keys; VPS SSH credentials and join codes are never stored and therefore never exported). Each exported user SHALL include user name, added-at, roles including `editConsoles`, `consoles`, `isBlocked`, theme, and password **hash and salt**. The file SHALL NOT contain a plaintext user password. The file SHALL NOT contain a Wi-Fi group (no BSSID, password, MODE, AP IP, hostname, or OTG). Only `isAdmin` SHALL see or use Export settings and Restore settings.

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
- **THEN** the JSON includes a `cloud` slice with endpoint, router id, console hostname, enrollment secret, enable flag, optional outer TLS pin, and non-public trust root/leaf certificate/private-key fields, with no SSH credential or join-code fields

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
Restore settings SHALL ask the operator to confirm before applying a file. After confirm, the host SHALL replace MQTT, Zigbee, hardware SPI speed, blue/green LED brightness, **history retention/slab fields**, and on P4 the **SD history backup interval** when present in the file, and the registered device list from the file. When `ui.theme` is present, the host SHALL apply it to the **signed-in user** only. When a users list is present, the host SHALL replace the users table from that list (hashes and salts, never plaintext passwords). When a consoles list is present, the host SHALL replace control consoles from that list. When an automations list is present, the host SHALL replace automations from that list. When a cameras list is present, the host SHALL replace the camera registry from that list (including ONVIF username and password). When a scenes list is present, the host SHALL replace the scene registry from that list (model and pins; bake JPEGs kept only when id and bakePath still match). When an **interconnect** slice is present, the host SHALL replace interconnect settings and the paired-router table from that slice. When a **cloud** slice is present, the host SHALL replace the cloud connection and non-public TLS trust settings from that slice, restore the router HTTPS console identity, and reconnect the cloud tunnel with the restored configuration. The host SHALL leave Wi-Fi unchanged even if the file contains a wifi object. A file that is not valid JSON, or that lacks a usable settings body, SHALL be rejected and SHALL NOT write settings. Only `isAdmin` SHALL restore settings. Devices Export/Restore on the Devices page SHALL remain. A restore file whose `hardware` object lacks brightness fields SHALL keep the host’s current brightness values. A restore file whose `hardware` object lacks the SD backup interval SHALL keep the host’s current interval (or factory default if never set). Bounded numeric Hardware fields present in the file SHALL be clamped to this firmware’s min/max (or discrete allowed set) rather than rejecting restore for being out of range.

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
- **WHEN** the file includes a cloud slice with endpoint, router id, console hostname, enrollment secret, enable flag, outer TLS pin, and non-public trust root/leaf certificate/private-key fields and the operator confirms
- **THEN** the host stores that cloud connection/trust configuration, restores the router HTTPS console identity, and starts connecting the cloud tunnel with it

### Requirement: Maintenance theme picker
System → Maintenance SHALL show a Theme control with options **Light** and **Dark**. Light SHALL be the current gray/white chrome. Dark SHALL use a cool slate-night dashboard: near-black blue-gray page and sidebar, slightly lighter cards, cool off-white body text, muted blue-gray secondary text, and steel-blue primary buttons with dark labels. No magenta, pink, or red-violet accents. Changing the picker SHALL apply that theme to the whole console immediately without a reload. The last **saved** theme for the **signed-in user** SHALL load after login; the login form SHALL use Dark. Changing the picker without Save SHALL NOT persist; a later reload with the same session SHALL restore that user’s last saved theme.

#### Scenario: Dark applies immediately
- **WHEN** the operator opens Maintenance and selects Dark
- **THEN** the page, sidebar, cards, fields, dialogs, tables, log viewer, and buttons use the dark tokens without a reload

#### Scenario: Unsaved change is lost on reload
- **WHEN** the signed-in user’s saved theme is Light, the operator selects Dark, and then reloads without Save
- **THEN** the console opens in Light

### Requirement: Theme save icon
Immediately to the right of the Theme picker SHALL be a compact icon-only Save control (not a full-width bar). Activating it SHALL persist the picker value on the signed-in user without restart. After persist, a later login of that same user SHALL open in that theme.

#### Scenario: Save dark
- **WHEN** the signed-in operator selects Dark and clicks the Theme Save icon
- **THEN** a later login of that same user opens in Dark

#### Scenario: Icon sits beside picker
- **WHEN** the operator opens System → Maintenance
- **THEN** the Save icon is on the same row, immediately to the right of the Theme picker

### Requirement: Login form before the console
The first time a browser opens the console URL without a valid session, the operator MUST see a login form and MUST NOT see the sidebar console. The form MUST include user name, password, and a Remember me checkbox. The form MUST NOT be HTTP Basic. The login view MUST use the existing dark (slate-night) theme. Field layout beyond those three controls MAY be refined later. After a successful login, a simple user MUST see the separate control-console page (top tabs, no gateway sidebar). A user who has any operator role MUST see the gateway console. After logout or when the session ends, the login form MUST return.

#### Scenario: First visit
- **WHEN** a browser opens `http://<host-ip>/` with no session
- **THEN** the page shows the dark login form with user name, password, and Remember me, and does not show Status or other sidebar sections

#### Scenario: Successful login
- **WHEN** the operator submits a valid user name and password
- **THEN** the login form is hidden and the console sidebar is shown

#### Scenario: Simple user login opens control page
- **WHEN** a simple user submits a valid user name and password
- **THEN** the gateway sidebar is not shown and the control-console page is shown

### Requirement: Simple user account tab shows Status
A simple user’s control-console page SHALL show the live Status summary on the account tab named by the signed-in user name. Status SHALL appear after Theme and Sign out on that tab. Status widgets on that page SHALL use a single column. Status SHALL obtain values from the gateway status feed using the same `/ws/status` live-update algorithm as the operator Status section and SHALL NOT contain settings forms that write configuration.

#### Scenario: Simple user opens account tab
- **WHEN** a simple user opens the tab named by their user name
- **THEN** the tab shows Theme, Sign out, and the Status groups in one column below them

#### Scenario: Status updates without card rebuild blink
- **WHEN** the account/Status tab stays open across successive `/ws/status` snapshots and patches
- **THEN** Status group structure remains and values update in place without recreating the Status card each update

### Requirement: Simple-user Status refresh matches operator Status
While a simple user’s account/Status tab is visible, Status SHALL use the same live `/ws/status` snapshot and changed-only patch algorithm as the operator Status section, applying updates into the existing Status value nodes in place. The Status live socket SHALL run only while that Status surface is visible and SHALL close when the user leaves it (for example switches to a console tab), matching operator start/stop when leaving the Status section.

#### Scenario: Same cadence while Status visible
- **WHEN** a simple user keeps the account/Status tab open and an operator keeps the Status section open
- **THEN** both pages receive `/ws/status` snapshot and patch updates on the same cadence and update displayed Status values without a full page reload

#### Scenario: Polling stops off Status
- **WHEN** a simple user leaves the account/Status tab for a console tab
- **THEN** the Status `/ws/status` socket closes and no status feed request is made until that Status tab is opened again

### Requirement: Simple-user Status card is not rebuilt on console live refresh
While the simple-user account/Status tab is visible, console control refreshes driven by device/automation live updates SHALL NOT destroy and recreate the Status card DOM. Status values SHALL continue to update only through the in-place Status apply path (as on the operator Status section).

#### Scenario: Device live update does not flash Status
- **WHEN** the account/Status tab is open and a devices-live update would refresh console controls
- **THEN** Status row values do not reset to placeholders solely because of that console refresh

### Requirement: Sidebar and System tabs follow roles
The console MUST hide main sections and System folder tabs the signed-in user is not allowed to use. A simple user MUST NOT use the gateway sidebar. A user with operator roles and without `isAdmin` MUST see Status, Devices, System → Log, and System → Maintenance (Appearance only) plus any extra sections their roles allow. A user without `isAdmin` MUST NOT see WiFi, MQTT, ZigBee, Automation, System → Update, System → Hardware, or Maintenance Settings (export/restore) unless `isAdmin`. `editUsers` or `isAdmin` MUST show Security. `editConsoles` or `isAdmin` MUST show Consoles immediately after Security. When Consoles and Appearance are both visible, Appearance MUST follow Consoles. `isAdmin` MUST see every main section and every System tab.

#### Scenario: Simple user navigation
- **WHEN** a simple user is signed in
- **THEN** the gateway sidebar is not shown

#### Scenario: editUsers sees Security
- **WHEN** a user with `editUsers` and no `isAdmin` is signed in
- **THEN** the sidebar includes Security

#### Scenario: Console editor sees Consoles after Security
- **WHEN** a user with `editConsoles` and `editUsers` and no `isAdmin` is signed in
- **THEN** the sidebar shows Consoles immediately after Security

#### Scenario: Admin sees Consoles without editConsoles
- **WHEN** an `isAdmin` user with `editConsoles` unset is signed in
- **THEN** the sidebar shows Consoles immediately after Security

#### Scenario: Non-admin hides Automation
- **WHEN** a signed-in user has operator roles but not `isAdmin`
- **THEN** Automation is not shown in the sidebar

### Requirement: Device controls follow roles
On Devices, a user without `addDevices` and without `isAdmin` MUST NOT see or complete Add device. A user without `editDevices` and without `isAdmin` MUST NOT open the parameter edit dialog for a registered device. A user without `removeDevices` and without `isAdmin` MUST NOT delete a registered device. A user without `controlDevices` and without `isAdmin` MUST NOT see row type-action controls (the **…** menu) or Manual command, and MUST NOT send those device commands from the Devices page. `isAdmin` MUST retain full Devices controls. Delete MUST still ask the operator to confirm. Control-console widget commands are out of scope for this requirement.

#### Scenario: Simple user actions only
- **WHEN** a simple user opens Devices
- **THEN** Add device is not available, edit parameters is not available, delete is not available, and the **…** menu and Manual command are not shown

#### Scenario: No controlDevices hides actions
- **WHEN** a signed-in user has Devices access but neither `controlDevices` nor `isAdmin`
- **THEN** the **…** menu and Manual command are not shown

#### Scenario: controlDevices can command
- **WHEN** a user has `controlDevices` and not `isAdmin`
- **THEN** that user can use the **…** menu and Manual command when the device type supports them

#### Scenario: addDevices without edit
- **WHEN** a user has `addDevices` and not `editDevices` or `isAdmin`
- **THEN** that user can add a device and cannot open edit on an already registered row

### Requirement: Security tab manages users
Security MUST show a table of users (user name, added-at, roles, blocked, theme) and MUST allow add and edit dialogs for operators who have `editUsers` or `isAdmin`. Password fields MUST never display a stored hash. The user dialog MUST include a Console editor checkbox (`editConsoles`), an **Other device control** checkbox (`controlDevices`), and a group of checkboxes for existing control consoles (`consoles`). An `editUsers` operator who is not `isAdmin` MUST NOT create `isAdmin`, MUST NOT edit or delete a user who has `isAdmin`, and MUST NOT see an enabled admin-role control for those actions. `isAdmin` MUST be able to create and edit `isAdmin` users. Deleting a user MUST ask the operator to confirm. A save, block, role change, or delete that would leave zero unlocked `isAdmin` users MUST fail and MUST show an error; the users table MUST stay unchanged.

#### Scenario: Non-admin cannot create admin
- **WHEN** an `editUsers` operator opens Add user
- **THEN** the admin role cannot be assigned

#### Scenario: Admin row is locked for editUsers
- **WHEN** an `editUsers` operator views a user who has `isAdmin`
- **THEN** that operator cannot save changes to that row or delete it

#### Scenario: Last unlocked admin cannot be blocked
- **WHEN** the only unlocked `isAdmin` user is edited to blocked
- **THEN** the console does not persist the change and shows an error

#### Scenario: Assign consoles in user dialog
- **WHEN** consoles `Kitchen` and `Hall` exist and the operator edits user `bob`
- **THEN** the dialog shows checkboxes for `Kitchen` and `Hall` and saving checked `Kitchen` stores that assignment

#### Scenario: Other device control checkbox
- **WHEN** an `editUsers` or `isAdmin` operator opens Add or Edit user
- **THEN** the dialog shows an Other device control checkbox bound to `controlDevices`

### Requirement: Users table row click opens edit dialog
In the operator Security section, clicking anywhere on a user row SHALL open that user's edit dialog, not only when clicking the user name. Each click SHALL open the dialog once (no double open when the user name control is clicked), and existing edit-permission and locked-admin rules SHALL apply unchanged.

#### Scenario: Clicking a non-name cell opens edit dialog
- **WHEN** an operator clicks the Added, Roles, Blocked, or Theme cell of a user row
- **THEN** the edit dialog opens for that user

#### Scenario: Clicking the user name opens one dialog
- **WHEN** an operator clicks a user's name in the users table
- **THEN** the edit dialog opens once for that user

### Requirement: Appearance theme is the signed-in user
Theme picker and Save MUST live on the signed-in user’s account tab (not Appearance). After login the console MUST apply that user’s saved theme. Saving Theme there MUST persist that theme on the signed-in user only. The login form MUST stay dark regardless of any user theme. A later login of the same user MUST reopen in that user’s last saved theme.

#### Scenario: User theme after login
- **WHEN** user `alice` has theme `light` and signs in from the dark login form
- **THEN** the console chrome switches to Light

#### Scenario: Save theme is per user
- **WHEN** `alice` saves Dark and `bob` has Light saved
- **THEN** `alice` later logs in to Dark and `bob` later logs in to Light

### Requirement: Search dialog offers WIFI DEVICE

The Add-device search dialog SHALL include an **MQTT DEVICE** button. Activating it SHALL close or leave the search dialog and open the device parameter dialog for a new `mqtt` device with transport locked to MQTT. Pairing search SHALL NOT be required. IEEE SHALL be editable on that create form.

#### Scenario: Open WiFi create

- **WHEN** the operator opens Add device and clicks MQTT DEVICE
- **THEN** the parameter dialog opens with transport MQTT (not editable) and an editable IEEE field

### Requirement: Parameter dialog shows transport before NAME

The device parameter dialog SHALL show a transport field (Zigbee or MQTT) immediately before the NAME field. Transport SHALL be readonly after it is set for the dialog session. Zigbee add/edit SHALL show Zigbee. MQTT DEVICE create and `mqtt` edit SHALL show MQTT.

#### Scenario: Zigbee edit order

- **WHEN** the operator opens parameters for a registered `zigbee` device
- **THEN** the settings fields include transport Zigbee immediately before NAME

#### Scenario: WiFi create shows WiFi

- **WHEN** the operator opens parameters via MQTT DEVICE
- **THEN** transport shows MQTT and cannot be changed to Zigbee in that dialog

### Requirement: MQTT card edits server-born topic and interval
The MQTT section SHALL show and allow saving **SERVER_BORN_TOPIC**. The MQTT section MUST NOT host the born-interval control after the move to Hardware (interval is edited under System → Hardware). GET `/api/mqtt` and POST `/api/mqtt` MAY still include `bornIntervalMin` for compatibility, but the operator-facing interval editor SHALL be on Hardware. Settings export and restore SHALL include both `serverBornTopic` and `bornIntervalMin`.

#### Scenario: MQTT shows topic only for born
- **WHEN** an admin opens MQTT
- **THEN** SERVER_BORN_TOPIC is editable there and BORN_INTERVAL_MIN is not edited on the MQTT card

#### Scenario: Load born topic
- **WHEN** the host has `serverBornTopic` `homeassistant/status` and the operator opens MQTT
- **THEN** that field shows that topic

#### Scenario: Save born topic
- **WHEN** the operator sets SERVER_BORN_TOPIC to `z2m/birth` and saves MQTT
- **THEN** GET `/api/mqtt` returns that topic

### Requirement: Pointer-down outside an overlay dismisses it

The console SHALL dismiss an overlay dialog only when the pointer-down target is that overlay (the dimmed area outside the dialog panel). Pointer-up on the overlay MUST NOT dismiss when the pointer-down started on the dialog panel (including a text selection that ends outside the panel). Pointer-down on the panel MUST NOT dismiss. Dismiss SHALL use the same path as that overlay’s Cancel or Close (no save, no delete confirm; search dismiss still stops pairing). When more than one overlay is visible, only the front-most SHALL dismiss.

#### Scenario: Drag-select then pointer-up on overlay

- **WHEN** a dialog is open, the operator pointer-downs on text inside the panel, drags, and pointer-ups on the dimmed overlay
- **THEN** the dialog stays open and the selection is not treated as a dismiss

#### Scenario: Pointer-down on overlay dismisses

- **WHEN** a dialog is open and the operator pointer-downs on the dimmed overlay outside the panel
- **THEN** the dialog dismisses the same way as Cancel or Close for that overlay

### Requirement: Readonly fields look distinct from editable fields

Readonly and disabled form controls in console field rows SHALL use a slightly grayed background and muted text relative to editable controls of the same type so the operator can tell they cannot edit those values.

#### Scenario: IEEE readonly on Zigbee edit

- **WHEN** the operator opens the parameter dialog for a registered Zigbee device
- **THEN** the IEEE field is not editable and its background is visibly grayer than the NAME field

### Requirement: Session idle follows operator activity

While the operator is signed in, the console SHALL treat pointer, keyboard, and form input on the signed-in UI as operator activity and SHALL reset the session idle timer on that activity. Automatic requests (including session-alive polls and status or log polls) MUST NOT reset the idle timer. After the idle window with no operator activity, the console MUST return to the login form.

#### Scenario: Working in the console keeps the session

- **WHEN** an `isAdmin` operator stays on the console and uses it (clicks or types) throughout a period longer than 10 minutes since login
- **THEN** the session stays valid and the login form does not appear

#### Scenario: Idle without using the console logs out

- **WHEN** an `isAdmin` operator leaves the signed-in console unused for 10 minutes
- **THEN** the next check shows the login form and protected APIs reject the old session

### Requirement: Consoles section lists and edits layouts
Consoles MUST show a table with columns Console name, Active, and Users (user names assigned that console). Add and row edit MUST open a large dialog for name, active, widgets, export, import (empty only), and Save. Closing the overlay MUST follow the same dirty-check and mousedown-dismiss rules as other dialogs. Delete MUST ask for confirmation.

#### Scenario: Table columns
- **WHEN** console `Kitchen` is active and assigned to `alice` and `bob`
- **THEN** the row shows `Kitchen`, active, and both user names

#### Scenario: Large edit dialog
- **WHEN** the operator adds or edits a console
- **THEN** a large dialog opens for that console’s content

### Requirement: Hardware tab sets blue and green LED brightness
System → Hardware SHALL show SPI speed plus **BLUE LED brightness** and **GREEN LED brightness** as integer fields from 1 to 100 (percent), plus the history fields **Max History store days**, **History sweep interval (minutes)**, **Maximum history size** (kB), and **Entry size** (hard choice 128/256/384/512/768/1024/1536/2048). Each Entry size choice SHALL show how many pages that size can address and how many number (4-byte), logic (1-byte), and string (31-character) values one series can store. GET `/api/hardware` SHALL return `spiSpeedHz`, `blueLedBrightness`, `greenLedBrightness`, and the history fields. POST `/api/hardware` SHALL require the brightness and SPI fields as today, accept the history fields (omitted on older clients MUST keep prior stored values or factory defaults), reject values outside 1–100 for either brightness, **clamp** out-of-range history days, sweep interval, maximum history size, and backup intervals to this firmware’s min/max (and map invalid Entry size to the nearest allowed choice), persist them with hardware settings, apply brightness without requiring a reboot, and push brightness to the slave when the link is up. Factory default for both brightness fields SHALL be 100. Factory defaults for history SHALL be days 7, sweep 10 minutes, Entry size 1024, and Maximum history size **3072** KiB. Only `isAdmin` SHALL use Hardware. Base UI device commands always use the action/command FIFO (no Hardware toggle).

#### Scenario: Load shows brightness
- **WHEN** an admin opens System → Hardware
- **THEN** blue and green brightness show the stored values (default 100 if never saved)

#### Scenario: Save applies brightness
- **WHEN** the admin sets blue to 40 and green to 70 and clicks Save
- **THEN** GET `/api/hardware` returns those values and host blue/green LEDs use them while on

#### Scenario: Out of range rejected
- **WHEN** POST `/api/hardware` sends `blueLedBrightness` 0 or 101
- **THEN** the host responds 400 and does not change stored brightness

#### Scenario: History fields round-trip
- **WHEN** the admin sets Max History store days to 10, sweep interval to 15, Maximum history size to 512, Entry size to 512, and saves
- **THEN** GET `/api/hardware` returns those history values

#### Scenario: History size above max clamps on Hardware save
- **WHEN** POST `/api/hardware` sends `historyMaxSizeKiB` greater than this firmware’s maximum
- **THEN** the host stores the firmware maximum and responds success (does not 400 solely for that field)

### Requirement: Login Enter focuses empty password

On the login form, when the operator presses Enter and the password field is empty, the console MUST move focus to the password field and MUST NOT submit the login request. When the password is non-empty, Enter MAY submit as today.

#### Scenario: Empty password Enter

- **WHEN** the login form is shown, the password is empty, and the operator presses Enter
- **THEN** focus moves to the password field and no login request is sent

#### Scenario: Password filled Enter

- **WHEN** the login form has a non-empty password and the operator presses Enter
- **THEN** the form submits as today

### Requirement: Error and success plates hide after ten seconds

Whenever the web console shows an error plate (`save-error`) or success plate (`save-success`), including login errors, that plate MUST become hidden automatically after 10 seconds unless a newer message replaces it sooner. Hiding MUST NOT clear unrelated form fields. Plates on the Update card that report the reboot-wait request result are exempt and MUST follow the firmware Update result-plate requirement instead.

#### Scenario: Success auto-hides

- **WHEN** a settings Save shows a success plate
- **THEN** that plate is hidden about 10 seconds later without a page reload

#### Scenario: Error auto-hides

- **WHEN** a Save shows an error plate
- **THEN** that plate is hidden about 10 seconds later

#### Scenario: Newer message resets the timer

- **WHEN** an error plate is visible and a later Save shows a success plate before 10 seconds
- **THEN** the success plate is shown and the previous error is not left visible after the new plate’s own 10-second window

#### Scenario: Firmware Update dialog plates exempt

- **WHEN** the Update card shows its reboot-wait success or error plate
- **THEN** that plate is not auto-hidden after ten seconds

### Requirement: Firmware Update dialog result plates stay visible

Success and error plates for the firmware reboot-wait result on the Update card (`firmwareRebootSuccess` and `firmwareRebootError`) MUST remain visible until the operator clears the update progress UI or starts a new firmware update. Those plates MUST NOT be hidden by the global ten-second auto-hide used for other `save-error` / `save-success` plates.

#### Scenario: Reboot success plate stays

- **WHEN** the Update card shows the reboot-wait success plate after the router comes back
- **THEN** that plate stays visible past ten seconds until the operator clears the update progress UI

#### Scenario: Reboot error plate stays

- **WHEN** the Update card shows the reboot-wait error plate after the wait times out
- **THEN** that plate stays visible past ten seconds until the operator clears the update progress UI

#### Scenario: Other plates still auto-hide

- **WHEN** a settings Save shows a success or error plate outside the firmware Update progress UI
- **THEN** that plate still hides after about ten seconds as today

### Requirement: HTTP POST bodies are bounded and request-isolated
The host web console MUST collect each authenticated JSON POST body with a fixed maximum size. Bodies larger than that limit MUST be rejected with an HTTP error and MUST NOT be applied. Concurrent or overlapping body uploads MUST NOT corrupt another request’s body. Chunk append MUST NOT grow storage one character at a time.

#### Scenario: Oversized restore rejected
- **WHEN** an admin posts a body larger than the configured maximum to a JSON settings or restore endpoint
- **THEN** the host responds with an error and does not change persisted settings or the device list from that body

#### Scenario: Concurrent posts do not share one body buffer
- **WHEN** two HTTP POST handlers receive body chunks overlapping in time
- **THEN** each request uses only its own collected body when the handler runs

### Requirement: Large console JSON does not grow unbounded Strings
Device-list, settings-export, and gateway-status JSON responses served by the host MUST be produced without unbounded heap string concatenation that reallocates for every field. The operator-visible JSON field set for those APIs MUST remain compatible with the existing console.

#### Scenario: Devices list still loads
- **WHEN** a signed-in operator opens Devices after this change
- **THEN** `GET` of the registered-device list returns JSON the console can render as before

#### Scenario: Settings export still downloads
- **WHEN** an admin exports settings from the console
- **THEN** the download contains the same logical groups and device list the export used before

### Requirement: Console stays usable during STA scan and MQTT reconnect
While the host performs a blocking Wi‑Fi network scan, an MQTT TCP connect/reconnect, or the post-connect remote MQTT session subscription attach for the device map, the HTTP console on port 80 and host SPI keepalive work MUST remain able to progress within a few seconds (no multi-tens-of-seconds freeze of the main service loop caused by those operations running as one uninterrupted burst on that loop). Those operations MUST NOT reboot the host via stack overflow.

#### Scenario: Status answers during MQTT reconnect
- **WHEN** the remote MQTT broker is unreachable and the host is attempting reconnect
- **THEN** `GET /api/status` still returns within a few seconds

#### Scenario: Status answers during subscription attach

- **WHEN** remote MQTT has just connected and the host is still installing device topic subscriptions for a large device map
- **THEN** `GET /api/status` still returns within a few seconds and the host does not reboot from a stack-canary panic

#### Scenario: Console answers during STA rescan
- **WHEN** STA reconnect triggers a network scan
- **THEN** the web console on the current AP or STA address still answers HTTP within a few seconds

### Requirement: Update tab can pause host slave resets for 120 seconds

System → Update SHALL show an admin-only **Wait for update slave** control for a USB slave-programming window. It SHALL start a 120 second host slave-reset pause, show live remaining time on the control, cancel on a second press, and load real remaining time when the Update tab becomes active.

#### Scenario: Start pause

- **WHEN** an admin opens System → Update and activates Wait for update slave while no pause is active
- **THEN** the host starts a 120 second slave-reset pause (so the operator can flash the slave over USB without host EN pulses) and the button shows a countdown that decreases toward zero

#### Scenario: Show remaining on tab enter

- **WHEN** a pause is already active and the admin opens or re-selects the Update tab
- **THEN** the Wait for update slave control shows the remaining seconds until the pause ends (matching host state)

#### Scenario: Cancel pause

- **WHEN** a pause is active and the admin activates Wait for update slave again
- **THEN** the host ends the pause immediately and the control returns to the inactive label without a countdown

#### Scenario: Pause expires

- **WHEN** a pause reaches zero remaining time without cancel
- **THEN** the host ends the pause and the control returns to the inactive label

### Requirement: Status Memory shows free RAM and PSRAM
The Status Memory card MUST be titled to reflect free memory (for example **Free memory** or group title **Memory** with row labels **Free RAM** / **Free PSRAM**). Values MUST show free heap/PSRAM in kB and free percent of total (not used amounts). When PSRAM is absent, PSRAM MUST show as unavailable (em dash or equivalent), not zero used. The Free memory group MUST also show the action/command FIFO busy count (pending element count) from gateway status. Operator Status and simple-user Status MUST both show that busy count. On ESP32-S3, Free memory MUST stay populated whenever status JSON allocates successfully above the low-memory threshold (blank all-**—** Status from status JSON OOM alone is forbidden).

#### Scenario: Free heap displayed
- **WHEN** the operator opens Status and the host reports free heap
- **THEN** the Memory card shows free RAM in kB and free percent, not used heap

#### Scenario: Free PSRAM when present
- **WHEN** PSRAM is present
- **THEN** the Memory card shows free PSRAM in kB and free percent

#### Scenario: Queue busy count in Free memory
- **WHEN** Status is open and three elements are pending in the action/command FIFO
- **THEN** Free memory shows busy count 3 on the operator page and on the simple-user Status view

### Requirement: S3 console HTML assets must transfer completely over STA
On ESP32-S3, `GET /` / `index.html` (and other embedded gzip console assets) MUST complete under ordinary STA conditions so a browser can open the console. Small JSON APIs succeeding while the main HTML body stalls mid-transfer is forbidden as the sole failure mode for “console inaccessible”.

#### Scenario: Index gzip completes on S3 STA
- **WHEN** an S3 host is associated in STA with a reachable IPv4 address and a client requests `GET /`
- **THEN** the full gzip body is delivered (HTTP success) within a normal browser load window — not a permanent hang after partial bytes

### Requirement: Ordinary console Save must not fail solely for Out of memory on S3
On ESP32-S3, ordinary admin Saves within existing body size caps MUST succeed without HTTP 507 / an Out of memory plate when free internal heap is above the low-memory threshold. Extreme-config OOM MAY still fail but MUST log free heap, free SPIRAM, and largest SPIRAM free block when practical.

#### Scenario: Typical hardware or devices Save succeeds on S3
- **WHEN** an S3 admin with a normal registered-device list saves Hardware or a device parameter form and free internal heap is above the configured low-memory threshold
- **THEN** the Save completes without an Out of memory plate

#### Scenario: Save OOM logs allocator hints
- **WHEN** a console Save path cannot allocate its request or response JSON buffer
- **THEN** the host log includes that allocation failure with free internal heap and free SPIRAM (and largest SPIRAM free block when practical)

### Requirement: Status shows live values when the gateway status API succeeds
When a `/ws/status` snapshot or patch is received, or `GET /api/status` (or `/api/gateway/status`) returns a successful JSON status payload, Status on both the operator page and the simple-user page MUST render the payload’s numeric and string fields instead of em dashes. For a patch, received fields merge into the last full payload; omitted fields keep their previous values. Em dash placeholders remain only for fields the payload omits or marks unavailable (as today for absent PSRAM, etc.).

#### Scenario: Successful status poll fills Free memory
- **WHEN** Status is open and a successful `/ws/status` snapshot, `/ws/status` patch, or status HTTP payload includes free heap/PSRAM figures
- **THEN** Free memory rows show those figures rather than **—**; for a patch, values not present in the patch keep their previous values

#### Scenario: Status API OOM is distinguishable from empty telemetry
- **WHEN** the status endpoint fails with Out of memory / HTTP 507 or the live status stream fails to deliver status data
- **THEN** the console MUST NOT look like a successful empty status solely by filling every row with **—** without any error indication (operator-visible error, banner, or retained last-good values are acceptable)

### Requirement: Base UI device commands always use the action/command FIFO

POST `/api/devices/command` (Manual command, Devices row type actions, Place and simple-user widget controls, and any other base live control using that path) MUST always enqueue on the action/command FIFO for every device kind that path supports. Devices Configure (`/api/devices/configure`) MUST remain outside this queue.

#### Scenario: Manual command queues

- **WHEN** the operator sends `ON` via Manual command
- **THEN** the body is enqueued and applied only when the main-loop FIFO drain runs it

#### Scenario: Devices row action queues

- **WHEN** the operator chooses OFF from a Devices row type-action menu
- **THEN** the host enqueues OFF on the action/command FIFO

### Requirement: Console editor can bind automations
In the Consoles edit dialog, adding a binding MUST allow choosing a registered device or an automation. Automation bindings MUST appear as On/Off rows in the editor preview (display only; no active change until Save + user view). Saved layouts MUST round-trip automation bindings through export/import and settings restore.

#### Scenario: Add automation binding
- **WHEN** the editor adds automation `yard-light` to a widget and saves
- **THEN** the console JSON includes that automation binding and the user page shows its On/Off row

### Requirement: Place view-mode consoles match adaptive user layout
When the gateway console shows an assigned console in Place (or equivalent operator view mode), that view-mode surface MUST use the same full-viewport-friendly shell sizing and the same one- vs two-column widget width rules as the simple-user control page, including `fullWidth` spanning. The Consoles editor dialog MUST author widgets in a vertical stack only (not a multi-column authoring grid). Saved console `columns` MUST NOT drive editor placement.

#### Scenario: Place narrow width stacks widgets
- **WHEN** an operator opens Place view for a console whose content width is under 13 cm
- **THEN** visible widgets stack in one full-width column as on the simple-user page

#### Scenario: Editor keeps authoring columns
- **WHEN** an editor opens the Consoles edit dialog for a console saved with three columns
- **THEN** the edit surface shows a single vertical widget stack and does not use three-column placement or left/right targets

### Requirement: Hardware tab keeps Save and Reset visible
System → Hardware MUST scroll its settings fields when content exceeds the panel height and MUST keep the Save and Reset controls visible at the bottom of the Hardware panel (not scrolled out of view with the fields).

#### Scenario: Short viewport Hardware
- **WHEN** an admin opens System → Hardware on a viewport shorter than the Hardware fields
- **THEN** the fields scroll inside the panel and Save and Reset remain visible at the bottom

### Requirement: Automation editor uses spaced groups including General
The automation edit dialog body MUST present groups in this order with about one blank line of vertical space between them: **General**, **Trigger**, **Condition**, **Actions**. General MUST be a single container holding Active, Name, Group, then optional Min trigger interval if still shown, then Debug—without wrapping each of those controls in its own field card. The Trigger group MUST be a single container that starts with the countdown timer controls (enable labeled **Use countdown timer**), then **Triggered by devices** (heading, trigger-device rows, and **Add device to trigger**). The dialog MUST NOT show a Title field.

#### Scenario: General order without Title
- **WHEN** the operator opens the automation edit dialog
- **THEN** General shows Active, then Name, then Group, and no Title control appears

#### Scenario: Group spacing
- **WHEN** the operator views the edit dialog with Trigger and Condition sections present
- **THEN** General, Trigger, Condition, and Actions are separated by visible vertical spacing

#### Scenario: Timer at start of Trigger
- **WHEN** the operator views the Trigger group
- **THEN** Use countdown timer appears before Triggered by devices inside the same container

### Requirement: Automation condition group has an enable checkbox
The Condition group MUST include a checkbox that enables the main condition editor. When the checkbox is unchecked, the main condition editor MUST be hidden. That checkbox state MUST persist with the automation and round-trip through dialog Save, export/import, and settings restore.

#### Scenario: Hide condition when disabled
- **WHEN** the operator unchecks the Condition enable control
- **THEN** the condition tree editor is hidden

#### Scenario: Condition enable survives save
- **WHEN** the operator disables Condition, saves, and reopens the automation
- **THEN** Condition remains disabled and the editor stays hidden

### Requirement: Automation General includes Debug
General MUST end with a Debug checkbox. That flag MUST persist with the automation and round-trip through Save, export/import, and settings restore. Runtime debug behavior is defined by the automations capability.

#### Scenario: Debug at end of General
- **WHEN** the operator opens the automation edit dialog
- **THEN** Debug is the last control in the General group

### Requirement: Console editor sets widget viewport
In the Consoles edit dialog, each widget MUST expose a View style control with options Vertical, Grid, and Composite (default Vertical). Horizontal MUST NOT be offered. When Grid is selected, Columns and Rows MUST appear on one line with View style in the same container, defaulting to 2 and 2. When View style is Vertical or Composite, Columns and Rows MUST be hidden. When Composite is selected, the dialog MUST show composite row/cell authoring. Changing viewport or layout size MUST update the in-dialog preview without persisting until Save.

#### Scenario: Grid fields appear on same line
- **WHEN** the editor sets a widget View style to Grid
- **THEN** Columns and Rows are visible on the same horizontal line as View style

#### Scenario: Vertical hides grid fields
- **WHEN** the editor sets View style to Vertical
- **THEN** Columns and Rows fields are hidden and composite row editors are hidden

#### Scenario: Composite hides Columns and Rows
- **WHEN** the editor sets View style to Composite
- **THEN** Columns and Rows fields are hidden and composite row/cell authoring is shown

### Requirement: Console device dialog matches automation trigger fields
When adding or editing a device binding (not automation), the binding dialog MUST offer device, channel, and param selects with the same dependent refresh behavior as automation “Add device to trigger”, including custom cluster and attrId when param is `custom`. Existing title, unit, and decimals fields MUST remain where they apply. Automation target mode MUST keep the automation picker and MUST NOT show gauge or custom cluster fields.

#### Scenario: Param list follows device
- **WHEN** the editor picks a registered device in the binding dialog
- **THEN** the param list refreshes for that device the same way as automation listen

#### Scenario: Custom shows cluster and attr
- **WHEN** the editor sets param to `custom`
- **THEN** cluster and attrId fields become visible and are included in the saved binding body

### Requirement: Console device dialog gauge config
When the selected binding parameter is numeric (including Measurement-class `sensorValue`, battery, position, light level, or custom) and the device is not a binary sensor type, the binding dialog MUST show a View style control with Default and Gauge. When Gauge is selected, the dialog MUST show a Gauge group: type Arc (default) or Linear, Min value, Max value, and a list of color ranges. Each list row MUST let the editor change that range’s top limit and color in place (not only Add / Remove). The dialog MUST provide Top and color-picker fields below the list to append a range. Bottom of each range is derived (first from Min, later from previous top). View style Gauge MUST be hidden or ignored for On/Off status, covering move status, automation bindings, and binary sensor types.

#### Scenario: Temperature offers Gauge
- **WHEN** an editor opens a device binding for a temperature Measurement device and the param is Sensor value
- **THEN** the dialog shows View style with Default and Gauge

#### Scenario: On/Off hides Gauge
- **WHEN** an editor selects an On/Off device with param Status
- **THEN** View style Gauge is hidden

#### Scenario: Gauge group appears
- **WHEN** the editor chooses View style Gauge for a temperature binding
- **THEN** type, min, max, and the color-range list editor are visible

#### Scenario: Add color range
- **WHEN** the editor enters a Top and color and adds a range
- **THEN** that range appears in the list and is included when the binding is saved

#### Scenario: Edit existing range top and color
- **WHEN** the editor changes an existing range’s top value and color in the list and saves the binding
- **THEN** the persisted gauge ranges use the edited top and color

### Requirement: Console device dialog binary icon View style
When the selected target is a binary sensor type (Binary Input / Output / Value or BACnet binary), an On/Off device, an automation, or a `userData` device parameter whose schema field type is `bool`, the binding dialog MUST show View style with Default and Icon (not Gauge). When Icon is selected, the dialog MUST show an icon picker of Material Design Icons (Home Assistant / Pictogrammers) that includes **all previously offered icons** (at least door, window, motion, water, pump, water-pump, heat-pump, and engine) and the **operator-approved additional MDI names** (garden/outdoor, lighting, water, gates, appliances, and related ids such as `flower-tulip`, `sprinkler`, `ceiling-light`, `curtains`, `boom-gate`, `water-boiler`, etc.). Icons in the picker and on the console MUST remain **CSS-recolorable** (MDI webfont / `color`, including existing Icon on/off color controls). The picker MUST NOT rely on fixed-color raster images and MUST NOT require loading the full public MDI meta catalog. Measurement numeric bindings MUST keep Default/Gauge and MUST NOT use this Icon View style path. `userData` int/float/string params MUST NOT offer Icon.

#### Scenario: Binary offers Icon
- **WHEN** an editor opens a binding for a binaryInput device
- **THEN** View style shows Default and Icon and does not show Gauge

#### Scenario: On/Off offers Icon
- **WHEN** an editor opens a binding for an On/Off device
- **THEN** View style shows Default and Icon

#### Scenario: Automation offers Icon
- **WHEN** an editor sets the binding target to automation
- **THEN** View style shows Default and Icon and the icon picker is available when Icon is selected

#### Scenario: UserData bool offers Icon
- **WHEN** an editor opens a binding for a `userData` device and selects a schema field whose type is `bool`
- **THEN** View style shows Default and Icon and does not show Gauge

#### Scenario: Pick pump icon
- **WHEN** the editor selects View style Icon and chooses `mdi:pump`
- **THEN** the saved binding stores `viewStyle` `icon` and `icon` `mdi:pump`

#### Scenario: Approved lighting icon available
- **WHEN** the operator selects Icon for an On/Off or binary / bool binding
- **THEN** the icon picker includes `mdi:ceiling-light` (and the other approved additions present in the linked MDI font)

#### Scenario: Prior icons still available
- **WHEN** the operator opens the Icon picker
- **THEN** previously offered icons such as `mdi:door` and `mdi:water-pump` remain selectable

#### Scenario: Icon color still follows operator colors
- **WHEN** the operator picks an approved new icon and sets Icon on/off colors
- **THEN** the live and preview icon glyphs use those colors (not a baked multi-color bitmap)

### Requirement: Measurement binding param defaults to Sensor value
When adding or refreshing a console device binding for a Measurement-class device (temperature, pressure, humidity, illuminance, flow, metering, electrical measurement, and the same set the console already treats as measurement for display), the param picker MUST offer Sensor value as the primary reading and MUST NOT leave an unmatched Status option selected merely because the dialog defaulted to `status`. If the previous param is not in that device’s catalog, the dialog MUST select the first catalog parameter instead of injecting the unmatched value as selected.

#### Scenario: New temperature binding selects Sensor value
- **WHEN** an editor adds a device binding and chooses a temperature Measurement device
- **THEN** the param select shows Sensor value selected and View style Gauge is available

#### Scenario: Switching from On/Off to pressure drops orphan Status
- **WHEN** an editor changes the binding device from an On/Off device (param Status) to a pressure Measurement device
- **THEN** the param select does not keep Status selected and instead selects Sensor value (or another catalog param for that device)

### Requirement: User and Place pages render viewport and gauges
The simple-user control page and Place view-mode MUST lay out each widget’s bindings according to that widget’s viewport (`vertical`, `grid`, or `composite`) and MUST render gauge-styled numeric bindings as scaled arc or linear gauges and icon-styled binary, On/Off, automation, and `userData` bool bindings as Material Design Icons. Edit-mode preview in the Consoles dialog SHOULD reflect the same viewport, gauge, and icon choices using display-only controls (no device commands). Binding view styles MUST keep existing Default / Gauge / Icon behavior.

#### Scenario: User page grid gauges
- **WHEN** a simple user opens a console whose widget uses grid viewport and arc gauges
- **THEN** bindings appear in the grid and gauges fit their cells

#### Scenario: Place matches user viewport
- **WHEN** an operator opens the same console in Place view mode
- **THEN** viewport and gauge presentation match the simple-user page for that layout

#### Scenario: User page binary icon
- **WHEN** a simple user opens a console with a binaryInput binding using view style icon
- **THEN** the binding shows the chosen Material Design Icon instead of a default text/control-only plate

#### Scenario: User page On/Off icon
- **WHEN** a simple user opens a console with an On/Off binding using view style icon
- **THEN** the binding shows the icon control (not a switch)

#### Scenario: User page automation icon
- **WHEN** a simple user opens a console with an automation binding using view style icon
- **THEN** the binding shows the icon control for that automation

#### Scenario: User page userData bool icon
- **WHEN** a simple user opens a console with a `userData` bool field binding using view style icon
- **THEN** the binding shows the chosen Material Design Icon instead of ON/OFF text

#### Scenario: User page composite layout
- **WHEN** a simple user opens a console whose widget uses composite viewport with mixed cm and unit cells
- **THEN** cells size per the composite size rules and device cells show their bindings

### Requirement: Binding dialog icon scale
When View style is Icon, the Consoles binding dialog MUST show an Icon scale numeric field (default `1`). Saving MUST store `iconScale` on the binding. The field MUST be hidden when View style is not Icon. When the same dialog is opened as a **scene pin** editor, the Icon scale field MUST remain hidden (scene pin size is controlled by outline handles / `sizeW`/`sizeH` only).

#### Scenario: Scale field appears for icon
- **WHEN** an editor selects View style Icon for an On/Off, binary, or automation binding
- **THEN** the dialog shows Icon scale defaulting to `1`

#### Scenario: Save icon scale
- **WHEN** the editor sets Icon scale to `1.25` and saves
- **THEN** the binding stores `iconScale` `1.25`

#### Scenario: Scene pin dialog hides Scale
- **WHEN** the operator opens a scene pin binding dialog with View style Icon
- **THEN** Icon scale is not shown

### Requirement: Binding editor Flip control for icons
Wherever the Consoles (or scene-pin) binding editor offers icon view style, it MUST show a **Flip** select with options **Normal**, **Vertical**, **Horizontal**, and **Vert + horiz** (values `normal`, `vertical`, `horizontal`, `both`). Flip MUST be visible only when view style is `icon` (same visibility gate as Icon scale / icon picker). The control MUST default to Normal for new icon bindings. Operator Place and simple-user pages MUST stay synchronized for flipped icon display.

#### Scenario: Flip visible for icon style
- **WHEN** the editor sets view style to icon
- **THEN** the Flip select is shown with Normal selected by default for a new binding

#### Scenario: Flip hidden for non-icon style
- **WHEN** view style is default or gauge
- **THEN** Flip is not shown

#### Scenario: Simple-user matches Place for flip
- **WHEN** the same console icon binding with Flip Vertical is opened on Place and on the simple-user page
- **THEN** both surfaces show the same vertical mirror

### Requirement: Binding dialog show title and title position
The Consoles binding dialog MUST show a Show title checkbox for every device and automation binding (default checked). When Show title is checked, the dialog MUST show a Title position select with Left, Right, Top, and Bottom (default Left). Saving MUST store `showTitle` and `titlePosition`. When Show title is unchecked, Title position MAY stay hidden and the saved `titlePosition` MAY keep its last value or default `left`.

#### Scenario: Show title for automation
- **WHEN** an editor opens an automation binding
- **THEN** Show title is available and checked by default for a new binding

#### Scenario: Title position top
- **WHEN** the editor checks Show title, chooses Top, and saves
- **THEN** the binding stores `showTitle` true and `titlePosition` `top`

### Requirement: Scene gauge pin dialog offers title like cell binds
When the Consoles-style binding dialog is opened as a **scene pin** editor and View style is **Gauge**, the dialog MUST show **Show title** (square-only checkbox) and, when checked, **Title** text and **Title position** select with Left, Top, Right, and Bottom — the same controls and meanings as for bindings in console cells. Saving MUST store `showTitle`, title text, and `titlePosition` on the scene pin. When View style is Icon (or not Gauge), those title controls MUST stay hidden for the scene pin dialog and Save MUST NOT require them. Designer preview MUST reflect show/hide and position without sending device commands.

#### Scenario: Enable title on scene gauge
- **WHEN** the operator edits a scene gauge pin, checks Show title, sets Title to `Hall`, chooses Top, and saves
- **THEN** the pin stores `showTitle` true, title `Hall`, `titlePosition` `top`, and the scene bind preview shows that title on top

#### Scenario: Icon scene pin hides title controls
- **WHEN** the operator opens a scene pin dialog with View style Icon
- **THEN** Show title / Title position controls are not shown for that scene pin edit

### Requirement: Place and user honor icon scale and title layout
The simple-user control page and Place view-mode MUST apply each binding’s `iconScale` as a multiplier on top of viewport fit for icon controls, MUST hide the title when `showTitle` is false, and MUST place the title per `titlePosition` when shown. Edit-mode preview SHOULD reflect the same layout without sending device commands.

#### Scenario: User page hides title
- **WHEN** a simple user opens a console whose binding has `showTitle` false
- **THEN** the binding row shows no title text

#### Scenario: User page title on the right
- **WHEN** a simple user opens a console whose binding has `titlePosition` `right`
- **THEN** the title appears to the right of the control or icon

#### Scenario: Icon larger than cell fit alone
- **WHEN** a simple user opens a grid widget with an icon binding whose `iconScale` is greater than `1`
- **THEN** the icon is larger than the same binding would be at `iconScale` `1` in that cell

### Requirement: Binding dialog content align for all view styles
The Consoles binding dialog MUST show Vertical align for every device and automation binding on a Vertical or Grid widget (default Center) in every binding View style. For a **Vertical** widget, Horizontal align MUST appear when Show title is unchecked and MUST be hidden when Show title is checked so titled rows keep the classic name-left / control-right layout. For a **Grid** widget, Horizontal align MUST remain visible whether Show title is checked or not. Saving MUST store `alignH` and `alignV` for those bindings. When the dialog is opened for a **composite** device cell, Horizontal align and Vertical align MUST NOT appear (the composite cell’s Align H / Align V controls own layout). Saving a composite device cell MUST NOT require binding-level align fields from the dialog; cell `alignH` / `alignV` remain the layout source.

#### Scenario: Horizontal align hidden when title shown on Vertical
- **WHEN** an editor opens a Vertical-widget binding with Show title checked
- **THEN** Horizontal align is hidden and Vertical align remains available

#### Scenario: Horizontal align stays visible when title shown on Grid
- **WHEN** an editor opens a Grid-widget binding with Show title checked
- **THEN** Horizontal align and Vertical align are both visible

#### Scenario: Align visible when title hidden
- **WHEN** an editor unchecks Show title on a Default-view Vertical or Grid binding
- **THEN** Horizontal align and Vertical align are visible

#### Scenario: Save default-view align
- **WHEN** the editor sets Horizontal align to Left and Vertical align to Top on a Default-view Vertical or Grid binding with Show title unchecked and saves
- **THEN** the binding stores `alignH` `left` and `alignV` `top`

#### Scenario: Composite device dialog hides binding align
- **WHEN** the editor opens Add/Edit device for a composite cell that already shows Align H and Align V on the cell chrome
- **THEN** the device dialog does not show Horizontal align or Vertical align

### Requirement: Place and user honor content align
The simple-user control page and Place view-mode MUST apply each binding’s `alignV` for Default, Icon, and Gauge view styles. When `showTitle` is false, they MUST also apply `alignH`. When `showTitle` is true with title position left or right, the row MUST keep name and control on one line (control opposite the title). For icon view with horizontal align `center` (including composite cell center when that applies), the icon MUST be visually centered in the cell with no right-side bias. Edit-mode preview SHOULD reflect the same layout without sending device commands. When Show title is unchecked in edit mode, the plate MUST show a muted registered device name (not the binding Title and not the IEEE).

#### Scenario: User page default view right align without title
- **WHEN** a simple user opens a console whose Default-view binding has `showTitle` false and `alignH` `right`
- **THEN** the binding content is right-aligned in its cell or slot

#### Scenario: Titled row keeps control on the same line
- **WHEN** a simple user opens a console whose binding has `showTitle` true and `titlePosition` `left`
- **THEN** the title and switch or icon appear on one row

#### Scenario: Edit preview shows muted device name
- **WHEN** an editor views a binding with `showTitle` false in the Consoles edit dialog
- **THEN** the plate shows the registered device name in muted text

#### Scenario: Centered engine icon looks centered
- **WHEN** a simple user opens a composite cell with an `mdi:engine` icon, no title, and horizontal align center
- **THEN** the icon sits visually in the horizontal center of the cell

### Requirement: Widget header to content gap
Console widgets on Place and the simple-user page MUST leave a **5mm** gap between the widget header (title / group On/Off) and the binding content list.

#### Scenario: Five millimetre header gap
- **WHEN** a simple user opens a console widget that has a title and at least one binding
- **THEN** the space between the widget title row and the first binding content is 5mm

### Requirement: Place and user gauges show unitless value text
On the simple-user control page and Place view-mode, gauge-styled bindings MUST show the numeric value without a measure unit suffix. Arc gauges MUST use the proportional center value font sizing from the control-consoles arc font requirement (including shared min/max clamps), and Place MUST match the simple-user page for the same layout and viewport size.

#### Scenario: User page temperature gauge text
- **WHEN** a simple user opens a console with a temperature arc gauge
- **THEN** the center value shows digits only (no °C) at the proportional arc font size for that cell

#### Scenario: Place matches user digit scaling
- **WHEN** an operator opens the same console in Place at the same viewport size as the simple-user page
- **THEN** corresponding arc gauges show the same center digit font size

### Requirement: Place and user scene gauge digits track pin scale
On Place and the simple-user page, scene-pin arc gauge center digits MUST keep the approved digit-to-arc proportion from `Screenshot from 2026-11-15 21-31-18.png` across viewport/resolutions. Place MUST match simple-user for the same scene layout and viewport. Composite/grid cell gauges are out of scope for this requirement.

#### Scenario: Scene digit ratio across resolutions
- **WHEN** Place shows a scene with an arc gauge pin at a large desktop size and again at a much smaller window
- **THEN** the center digits keep approximately the same visual size relative to that pin’s arc at both sizes

#### Scenario: Place matches user for scene digits
- **WHEN** the same scene layout is opened in Place and on the simple-user page at the same viewport size
- **THEN** corresponding scene gauge pins show the same center digit proportion

### Requirement: Update card hosts firmware progress inline

System → Update SHALL show firmware upload and joined-update progress on the Update card itself. The card SHALL include the three phase labels and percent bars (upload to master, RF firmware update, write on master), live status text, the post-host-write reboot wait (countdown and background boot-ID probing), and a way to clear the progress UI when the update is closeable. The console MUST NOT require a separate modal dialog overlay for these controls.

#### Scenario: Progress on the card

- **WHEN** the operator starts a firmware update from System → Update
- **THEN** phase percents and status text appear on the Update card without opening a modal overlay

#### Scenario: Reboot wait on the card

- **WHEN** the host is about to restart after a successful firmware write
- **THEN** the Update card shows the reboot warning, countdown, and boot-ID wait result on the card

### Requirement: Update card disables start when update already active

When the operator opens System → Update, the console SHALL query the current firmware update status. If an update is already active (any non-idle in-progress phase), controls that start a new firmware update MUST be disabled until the active update finishes or fails. Opening the card while idle MUST leave those controls enabled.

#### Scenario: Active update on enter

- **WHEN** the operator opens System → Update while a firmware update is already active
- **THEN** the Update button (and equivalent start controls) are disabled

#### Scenario: Idle on enter

- **WHEN** the operator opens System → Update while no update is active
- **THEN** the Update button remains enabled for a new joined package

### Requirement: Maintenance reboot with two approvals

System → Maintenance SHALL show a **REBOOT** control for `isAdmin`. Activating it SHALL require two sequential confirmations before the host reboots. Canceling either confirmation MUST NOT reboot. After both approvals, the host SHALL reboot.

#### Scenario: Double confirm then reboot

- **WHEN** an admin clicks REBOOT and confirms twice
- **THEN** the router reboots

#### Scenario: First confirm canceled

- **WHEN** an admin clicks REBOOT and cancels the first confirmation
- **THEN** the router does not reboot and no second confirmation is shown

#### Scenario: Second confirm canceled

- **WHEN** an admin confirms the first reboot prompt and cancels the second
- **THEN** the router does not reboot

### Requirement: Login focuses username by default

When the login form is shown (initial load without a session, after logout, or after session end), the browser focus MUST move to the user name field when that field is empty, otherwise to the password field.

#### Scenario: Open login with empty username

- **WHEN** a browser opens the console URL with no session and the login form appears with an empty user name field
- **THEN** the user name field has keyboard focus

#### Scenario: Open login with remembered username

- **WHEN** the login form appears and the user name field is already filled
- **THEN** the password field has keyboard focus

### Requirement: MQTT save applies without router restart

`POST /api/mqtt` MUST persist MQTT settings and apply them on the running host without restarting the router. The success response MUST NOT claim that the device will restart. Wi-Fi save MAY still restart.

#### Scenario: Save MQTT remote settings

- **WHEN** an admin saves valid MQTT settings
- **THEN** the settings are stored, MQTT client/broker behavior follows the new settings without a router restart, and the response does not announce a restart

### Requirement: Device edit dialog groups MQTT fields
The device parameters (edit) dialog SHALL place MQTT topic fields inside a labeled **MQTT** container/group. For a device whose transport is not `mqtt`, the dialog SHALL show a **Publish to MQTT** checkbox before those topic fields. When that checkbox is unchecked, the MQTT topic fields SHALL be hidden. When checked, the topic fields SHALL be visible for editing. For `mqtt` transport devices, the checkbox SHALL NOT appear; topic fields remain available as today inside the MQTT group.

#### Scenario: Zigbee unchecked hides topics
- **WHEN** the operator edits a `zigbee` device and Publish to MQTT is unchecked
- **THEN** state, command, and availability topic fields are not shown

#### Scenario: Zigbee checked shows topics
- **WHEN** the operator edits a `zigbee` device and checks Publish to MQTT
- **THEN** the MQTT topic fields are shown inside the MQTT group below the checkbox

#### Scenario: MQTT device has no checkbox
- **WHEN** the operator edits an `mqtt` transport device
- **THEN** Publish to MQTT is not shown and topic fields remain editable in the MQTT group

#### Scenario: Save persists checkbox
- **WHEN** the operator unchecks Publish to MQTT on a zigbee device and Saves
- **THEN** after reload the checkbox is unchecked and topic fields stay hidden until checked again

### Requirement: Console editor vertical-only widget reorder
In the Consoles edit dialog, widgets MUST stack vertically. Move controls MUST offer only up and down. Empty spacer widget cards MUST NOT be shown or created when reordering. Drag-and-drop MUST reorder within the stack without inserting spacer placeholders.

#### Scenario: Move pad has up and down only
- **WHEN** the editor shows a widget move pad
- **THEN** left and right move buttons are absent and up and down remain

#### Scenario: Reorder without spacers
- **WHEN** the editor moves the second widget above the first
- **THEN** the draft contains exactly those two widgets in the new order with no spacer entries

### Requirement: Console editor Full width checkbox
Each real widget in the Consoles edit dialog MUST show a Full width checkbox bound to that widget’s `fullWidth` flag (unchecked by default). Changing it MUST update the draft and preview width behavior without persisting until Save.

#### Scenario: Checkbox defaults unchecked
- **WHEN** the editor adds a new widget
- **THEN** Full width is unchecked

#### Scenario: Check full width in draft
- **WHEN** the editor checks Full width on a widget and saves
- **THEN** the persisted widget has `fullWidth` true

### Requirement: Console editor composite cell authoring
When Viewport is Composite, the editor MUST provide Add row. Each row MUST show a height configurer on the left (value plus cm or units). Each cell MUST show a width configurer above it (value plus cm or units), stacked horizontally across the row. The editor MUST let the operator set cell content to text, device (binding dialog), camera (camera/mode/channel), or empty, and MUST offer an optional cell contour control. The editor MUST support drag-and-drop of cells within a row and across rows of the same widget; after a drop it MUST recalculate composite row heights with the existing size rules and MUST remove an emptied source row. Preview MUST reflect sizes and content without sending device commands.

#### Scenario: Add row
- **WHEN** the editor clicks Add row on a composite widget
- **THEN** a new row appears with at least one cell and left height configurer

#### Scenario: Configure cell width units
- **WHEN** the editor sets a cell width to 2 units
- **THEN** the draft stores width 2 with unit `u` and the preview updates

#### Scenario: Empty cell with contour
- **WHEN** the editor sets a cell to empty and enables contour
- **THEN** preview shows an outlined empty cell and save persists those settings

#### Scenario: Drag cell across rows
- **WHEN** the editor drags a cell from one composite row onto another row and drops it
- **THEN** the draft moves that cell, refreshes row heights, and removes the source row if it has no cells left

#### Scenario: Camera cell content
- **WHEN** the editor sets a cell to camera with a registered camera and channel 1
- **THEN** preview shows a camera cell and save persists camera id, mode, and channel

### Requirement: Console recovers live links when the page becomes active

While the operator is signed in, when the console page becomes visible or shown again after being hidden or suspended, the console MUST ensure every live WebSocket that is supposed to be running is open or connecting, and MUST reopen any that are closed or otherwise not usable. After recovery, the signed-in UI MUST resume receiving router live events without requiring a full page reload. This includes the Status `/ws/status` socket when Status is the active surface.

#### Scenario: Devices live socket after tab returns

- **WHEN** the operator is signed in with devices live updates wanted, the tab was hidden long enough that the devices WebSocket closed, and the tab becomes visible again
- **THEN** the console reopens the devices live WebSocket and the Devices UI receives subsequent live updates from the router

#### Scenario: Consoles live socket after tab returns

- **WHEN** the operator is signed in with consoles live updates wanted, the consoles WebSocket is not open, and the page becomes active again
- **THEN** the console reopens the consoles live WebSocket and consoles/users/place live reloads resume

#### Scenario: Status live socket after tab returns

- **WHEN** the operator is signed in with the Status section active, the Status `/ws/status` socket closed while the tab was hidden, and the page becomes visible again
- **THEN** the console reopens `/ws/status`, receives a full snapshot, and Status resumes live updates without a full page reload

#### Scenario: Already healthy sockets stay up

- **WHEN** the page becomes active and every wanted live WebSocket is already open or connecting
- **THEN** the console does not tear those sockets down solely because the page became active

### Requirement: Console restarts wanted timers when the page becomes active

While the operator is signed in, when the console page becomes visible or shown again after being hidden or suspended, the console MUST ensure wanted interval timers (session watch and active section polls such as log, automation list, and pairing/found polls when those flows are active) are running again if they had stopped, and MUST trigger an immediate refresh for those active live views so the UI catches up after missed ticks. Status live updates are restored through the `/ws/status` live-socket recovery rule rather than an interval poll.

#### Scenario: Status poll resumes after background

- **WHEN** the operator is signed in with Status active, the tab was backgrounded, and the page becomes visible again
- **THEN** the Status `/ws/status` live socket is running, receives a full snapshot, and the Status panel refreshes from the router without a full page reload

#### Scenario: Session watch remains after activation

- **WHEN** the operator is signed in, session watch was wanted, and the page becomes active again
- **THEN** the session-alive watch timer is running

#### Scenario: Login page does not start live recovery

- **WHEN** the login form is shown (no signed-in session) and the page becomes visible again
- **THEN** the console does not open live WebSockets or start signed-in poll timers

### Requirement: User-data parameter dialog edits field schema

For type `userData`, the parameter dialog MUST show a User data fields table (columns: nullable checkbox, name, type) with per-row Remove, Up, and Down. Add is draft-only until Save; Cancel discards. Types are `int`, `float`, `bool`, `string`. Hide the table for other types. The dialog MUST allow up to **24** fields (Add MUST NOT append a 25th row).

#### Scenario: Reorder then save

- **WHEN** the operator edits a `userData` device, moves the second field above the first, and Saves
- **THEN** after reload the schema list order matches the reordered table

#### Scenario: Cancel discards draft rows

- **WHEN** the operator Adds a field row in the dialog and Cancels without Save
- **THEN** after reopen the stored schema does not include that unsaved row

#### Scenario: Hidden for On/Off

- **WHEN** the operator opens parameters for an `onOff` device
- **THEN** the User data fields table is not shown

#### Scenario: Add stops at twenty-four

- **WHEN** the operator already has 24 field rows in the User data fields table and activates Add field
- **THEN** the table still has 24 rows (no 25th row is added)

### Requirement: Gauge range color picker presets
The Consoles binding dialog gauge color picker MUST offer preset swatches the operator can apply in one click, including white, gray, light gray, red, green, blue, yellow, orange, violet, and cyan (`#3b82f6`). Choosing a preset MUST set the active color for adding or editing a range. A free-form color control MAY remain available beside the presets.

#### Scenario: Preset fills range color
- **WHEN** the editor opens Gauge ranges and clicks the cyan preset
- **THEN** the active range color becomes `#3b82f6`

#### Scenario: Cyan among presets
- **WHEN** the editor views the gauge color picker presets
- **THEN** cyan is available along with the other listed presets

### Requirement: Console export filename uses transliterated name
When the Consoles editor exports a console as JSON, the browser download filename MUST be derived from that console’s name with non-Latin letters transliterated to Latin and unsafe path characters replaced by `_`, ending in `.json`.

#### Scenario: Latin name kept
- **WHEN** the editor exports a console named `Boiler`
- **THEN** the download filename is `Boiler.json` (or the same slug with only unsafe characters replaced)

#### Scenario: Cyrillic name transliterated
- **WHEN** the editor exports a console named `Котел`
- **THEN** the download filename uses a Latin transliteration such as `Kotel.json` instead of collapsing to underscores only

### Requirement: Binding dialog as-logical checkbox for numeric params
When the Consoles device binding dialog’s selected parameter is numeric (digital), the dialog MUST show a checkbox with the label **as logical** immediately to the right of the checkbox. When the checkbox is checked, the dialog MUST show a numeric field for the compare threshold used by as-logical conversion. When the checkbox is unchecked, the threshold field MUST be hidden. The checkbox and threshold MUST NOT appear for non-numeric params (On/Off status, covering move, automation, binary sensor params, native `userData` bool).

#### Scenario: Checkbox appears for numeric param
- **WHEN** an editor opens a binding for a temperature device with param Sensor value
- **THEN** the dialog shows the as logical checkbox with that label to the right of the box

#### Scenario: Threshold field when checked
- **WHEN** the editor checks as logical
- **THEN** a compare / threshold numeric field is visible

#### Scenario: Hidden for On/Off
- **WHEN** an editor selects an On/Off device with param Status
- **THEN** as logical and its threshold field are not shown

### Requirement: Binding dialog view style follows as-logical variant B
While as logical is checked for a numeric param, the dialog View style control MUST offer only Default and Icon (Gauge group hidden). While as logical is unchecked for a numeric param, View style MUST offer Default and Gauge as today (Icon not offered). Unchecking as logical while View style is Icon MUST reset View style to Default. Checking as logical while View style is Gauge MUST reset View style to Default (or Icon only after the operator chooses Icon).

#### Scenario: Gauge hidden when as logical on
- **WHEN** the editor checks as logical on a numeric binding that had View style Gauge
- **THEN** Gauge is no longer offered and the selected style is not Gauge

#### Scenario: Icon picker when as logical icon
- **WHEN** as logical is checked and the editor chooses View style Icon
- **THEN** the icon picker and icon scale controls used for bool icons are available

### Requirement: Place and user render numeric as-logical icons
On Place view-mode and the simple-user page, numeric bindings with `asLogical` true MUST apply the threshold conversion and MUST render Icon view with the same yellow/muted bool styling. Default view MUST show the logical ON/OFF text style used for `userData` bool default (not a switch). Edit-mode preview SHOULD reflect the same conversion without sending device commands.

#### Scenario: User page icon below threshold
- **WHEN** a simple user opens a console whose numeric as-logical icon binding has live value below `logicalThreshold`
- **THEN** the icon uses the inactive muted color

#### Scenario: Place matches user conversion
- **WHEN** the same binding is shown on Place and simple-user at the same live value
- **THEN** both treat TRUE/FALSE the same way for icon and default logical text

### Requirement: Device editor manages custom commands in memory until Save
The Devices parameter dialog MUST let the operator add, edit, and remove custom commands for the device being edited. Add MUST stay in-memory only; Cancel MUST discard unsaved edits. The first store write MUST be device Save. The UI MUST enforce the custom-command limits, name max 20 characters, and types. For Zigbee devices and MQTT devices with Zigbee protocol, the editor MUST collect cluster, ZCL command id, and ep (0…240), then Has param and Param type, then Const value (Const enabled only when Has param is off — `hasParam` selects const vs runtime parameter). For plain MQTT devices the editor MUST collect name and optional typed parameter only. Unsaved names MUST NOT appear in other pickers until after a successful Save and list refresh.

#### Scenario: Cancel discards new command
- **WHEN** the operator Adds a custom command in the device dialog and Cancels without Save
- **THEN** that command is not present after reload

#### Scenario: Save persists commands
- **WHEN** the operator Adds a custom command, fills a valid name (and Zigbee fields when required), and Saves the device
- **THEN** list/export JSON includes that command and automation pickers can show it after refresh

#### Scenario: Add blocked at eight
- **WHEN** the device draft already has 8 custom commands
- **THEN** the dialog does not allow adding another until one is removed

### Requirement: Automation action UI shows custom commands and typed values
In the Automation action editor, when the target is a device that has saved custom commands, the command dropdown MUST include those commands by name (synonym). Selecting a custom command that requires a parameter MUST show the matching value control (`int` number, `bool` ON/OFF, `float` with two decimals, or `string` for plain MQTT; `int` or `bool` for Zigbee-path commands) and MUST require it filled before Save. Selecting a no-parameter custom command MUST hide/clear the custom-command value requirement (Zigbee constant value is not edited on the action).

#### Scenario: Parameter fields appear
- **WHEN** the operator selects custom command `level` that requires int
- **THEN** an int value field is shown and Save fails while it is empty

#### Scenario: No-parameter hides value
- **WHEN** the operator selects custom command `reboot` with no parameter
- **THEN** no custom-command parameter value field is required for that action

### Requirement: Device editor shows Zigbee custom-command fields by transport
When the device being edited is Zigbee or MQTT with Zigbee protocol enabled, each custom-command row MUST show cluster, command id, ep, Has param, Param type, then Const value (Const editable only when Has param is off). When the device is plain MQTT, Zigbee-only controls MUST be hidden.

#### Scenario: Zigbee device shows cluster fields
- **WHEN** the operator opens custom commands for a Zigbee device and Adds a row
- **THEN** the row includes cluster, command, ep, Has param, Param type, and Const value controls

#### Scenario: Plain MQTT hides cluster fields
- **WHEN** the operator opens custom commands for a plain MQTT device and Adds a row
- **THEN** the row shows name and optional parameter controls only

### Requirement: Place binding editor offers optional click action
In Place console edit mode, the device binding dialog MUST offer an optional click action configured with the same action editor controls as Automation actions (action type, target, command/parameter fields). Clearing the option MUST remove the stored click action. Preview/edit mode MUST NOT run the click action.

#### Scenario: Configure click action
- **WHEN** the operator enables click action on a binding, configures a device On action, and Saves the console
- **THEN** the binding stores that click action and Place view mode treats the control as an action button

#### Scenario: Clear click action
- **WHEN** the operator clears the click action on a binding and Saves
- **THEN** Place view mode restores normal device control for that binding

### Requirement: Gauge color picker includes Cyan
The Consoles binding dialog gauge color picker MUST include a Cyan preset at RGB `(59, 130, 246)` (`#3b82f6`) in addition to the existing presets.

#### Scenario: Cyan preset available
- **WHEN** the editor opens the gauge color picker presets
- **THEN** Cyan at `#3b82f6` is available

### Requirement: Grid Columns and Rows share View style row
When View style is Grid, Columns and Rows (with labels) MUST appear on one horizontal line with the View style dropdown, in the same container. When View style is not Grid, Columns and Rows MUST stay hidden.

#### Scenario: Same line when Grid
- **WHEN** the editor sets View style to Grid
- **THEN** View style, Columns, and Rows are on one horizontal line in the same container

### Requirement: Composite Remove row uses recycle bin
Composite row remove MUST use the recycle-bin icon button (not the text “Remove row”), consistent with other delete controls.

#### Scenario: Recycle bin remove row
- **WHEN** the editor views a composite row’s tools
- **THEN** remove is a recycle-bin icon button

### Requirement: Add cell label
The widget editor control that adds a device/automation binding MUST be labeled **Add cell** (not Add binding).

#### Scenario: Add cell wording
- **WHEN** the editor views a vertical or grid widget’s add actions
- **THEN** the primary add control reads Add cell

### Requirement: App shell has no top or bottom viewport margin
The global app viewport chrome MUST NOT add top or bottom margin/padding outside the content; left/right padding MAY remain.

#### Scenario: Flush top and bottom
- **WHEN** the signed-in gateway console is shown
- **THEN** there is no extra top or bottom margin between the viewport edges and the app shell content

### Requirement: Account tab replaces Appearance and Sign out
The main sidebar MUST NOT include Appearance or a standalone Sign out control. It MUST include a tab labeled with the signed-in user name whose panel contains theme controls and Sign out. Simple users MUST get an equivalent trailing tab with the same theme and Sign out content. Theme persistence remains per signed-in user via the existing theme API. The login form MUST stay dark.

#### Scenario: Gateway account tab
- **WHEN** an operator with a gateway sidebar is signed in as alice
- **THEN** the sidebar shows a tab labeled alice with theme and Sign out, and Appearance is absent

#### Scenario: Simple user account tab
- **WHEN** a simple user is signed in
- **THEN** a trailing tab with their user name offers theme and Sign out

### Requirement: Enabled widget-editor numeric inputs match dropdown colors
Enabled (not disabled, not readonly) numeric and text inputs in the Consoles widget editor — including Columns, Rows, composite row height, composite cell width, and composite cell text — MUST use the same interactive colors as enabled dropdowns (`--text` on `--bg` or `--surface` with normal `--border`). They MUST NOT use gray / muted / `--chrome-idle` fills that make them look disabled or readonly.

#### Scenario: Columns input looks editable
- **WHEN** the editor sets View style to Grid and looks at the Columns number field beside the View style dropdown
- **THEN** the Columns field uses interactive colors comparable to the View style dropdown, not a grayed readonly look

#### Scenario: Row height input looks editable
- **WHEN** the editor edits a Composite widget and looks at a row height number field
- **THEN** that field uses interactive colors comparable to its unit dropdown, not a grayed readonly look

### Requirement: Add-device found table shows join manufacturer
The Add-device search dialog found table MUST include a **Manufacturer** column. The cell MUST show the manufacturer string received from the Zigbee device join (the same value returned by the found-devices API), not a mapped enum label. The **Model** column MUST show only the model string from that join.

#### Scenario: Found row shows join manufacturer
- **WHEN** Search finds a device whose join manufacturer string is `_TZ3000_wn65ixz9` and model is `TS0001`
- **THEN** the found table Manufacturer cell shows `_TZ3000_wn65ixz9` and the Model cell shows `TS0001`

### Requirement: Join identity comes from Basic cluster reads
After a Zigbee device joins, the coordinator MUST read Basic cluster attributes ManufacturerName (`0x0004`) and ModelIdentifier (`0x0005`) from a usable endpoint, store the char-string values on the bound device, and emit an updated join event so the found-devices API and manufacturer enum mapping receive those strings. Empty strings from an earlier join MUST NOT overwrite a later non-empty manufacturer or model on the found list. Opening Search MUST clear the Arduino ZigbeeSwitch bind cache so a rejoin can bind again, sync neighbor short addresses during the pairing window, and when a short address changes MUST cancel in-flight Basic reads and re-queue identity (or re-emit known manufacturer/model) without requiring a reboot. Incomplete identity reads MUST allow several retries after timeout or drop.

#### Scenario: Basic identity fills found manufacturer
- **WHEN** a device joins and replies to Basic ManufacturerName with `_TZ3000_wn65ixz9` and ModelIdentifier with `TS0001`
- **THEN** a subsequent found-devices list entry for that IEEE shows manufacturer `_TZ3000_wn65ixz9` and model `TS0001`

#### Scenario: Search again after rejoin without reboot
- **WHEN** a device was found once after boot and the operator opens Search again so the same IEEE rejoins with a new short address
- **THEN** the coordinator updates the short address, re-reads or re-emits Basic identity, and found-devices again shows manufacturer and model without a coordinator reboot

### Requirement: Device edit shows readonly manufacturer for Zigbee
The Zigbee device parameters/edit dialog MUST show a readonly **Manufacturer** field immediately after **Device class**. The field MUST display the human manufacturer label from the manufacturer enum (for example `Tuya`), including when Add opens from a found join string such as `_TZ3000_…` (mapped via the same join-string rules as registration). The field MUST be hidden for MQTT devices.

#### Scenario: Edit Zigbee device shows manufacturer label
- **WHEN** the operator opens Edit on a Zigbee device whose stored manufacturer is `tuya`
- **THEN** the Manufacturer field is visible after Device class, readonly, and shows `Tuya`

#### Scenario: Add from found maps join string to label
- **WHEN** the operator presses Add on a found device whose join manufacturer is `_TZ3000_bs93npae`
- **THEN** the Manufacturer field shows `Tuya`, not the raw join string

#### Scenario: MQTT device omits manufacturer field
- **WHEN** the operator opens the MQTT device parameters dialog
- **THEN** the Manufacturer field is hidden

### Requirement: Devices row menu offers Configure when applicable
When the Devices row **…** menu is shown for a registered Zigbee device that has at least one configurable attribute (per `device-configure`), the menu MUST include a **Configure** item in addition to any type actions. When the device has no configurable attributes, **Configure** MUST NOT appear. Choosing **Configure** MUST open the Configure dialog for that IEEE and MUST NOT send an On/Off or covering command.

#### Scenario: Tuya onOff shows Configure
- **WHEN** the operator opens **…** on a Zigbee `onOff` device with manufacturer `tuya` that has catalog settings
- **THEN** the menu includes Configure and type actions such as ON/OFF/TOGGLE

#### Scenario: No catalog means no Configure
- **WHEN** the operator opens **…** on a Zigbee device whose manufacturer and type have an empty config catalog
- **THEN** Configure is absent from the menu

#### Scenario: IAS zone without config
- **WHEN** a Zigbee `iasZone` device has no configurable catalog entries
- **THEN** **…** is still absent when there are no type actions and no Configure (same as today for type actions alone)

### Requirement: Configure dialog loads a typed attribute grid
The Configure dialog MUST show the device name, load configurable attributes into a grid of label + editor controls, and use control types matching each attribute (`bool` checkbox or equivalent, `enum` select, integer number input). The dialog MUST show a busy/loading state while live reads complete, and MUST show an error when the device cannot be read. Cancel/close MUST discard unsaved edits without writing attributes.

#### Scenario: Enum rendered as select
- **WHEN** Configure opens and a catalog entry is type `enum` with choices
- **THEN** that row uses a select listing those choice labels

#### Scenario: Cancel discards edits
- **WHEN** the operator changes a value then cancels the dialog
- **THEN** no Zigbee attribute write is performed

### Requirement: Configure Save writes only changed attributes
Configure Save MUST send only attributes the operator changed relative to the values loaded into the dialog. On success the dialog MUST close or show success and MUST NOT persist those values into the devices table store. On failure the dialog MUST remain open with an error and MUST NOT claim success.

#### Scenario: Partial edit save
- **WHEN** two attributes loaded and the operator changes one then saves
- **THEN** only the changed attribute is written to the device

### Requirement: Configure requires controlDevices
A user without `controlDevices` and without `isAdmin` MUST NOT see Configure on the **…** menu and MUST NOT call Configure load/save APIs successfully. `isAdmin` and users with `controlDevices` MUST be allowed when the device qualifies.

#### Scenario: Simple user blocked
- **WHEN** a simple user without `controlDevices` views Devices
- **THEN** Configure is not available and Configure API calls return 403

### Requirement: MQTT device dialog includes Zigbee protocol
The device parameter dialog SHALL show a **Zigbee protocol** checkbox immediately after **DEVICE SOURCE** when the dialog transport is `mqtt`, for every MQTT device class including User data. The checkbox SHALL be hidden for `zigbee` transport. It SHALL load from the stored `zigbeeProtocol` flag and SHALL be unchecked when the flag is omitted or false. Save SHALL persist the checkbox with the `mqtt` device. The control SHALL be a checkbox (square-only toggle), not a text field or on/off select. Unlike DEVICE SOURCE, Zigbee protocol SHALL remain editable on later edits of an existing `mqtt` device (operator may turn it on or off and Save).

#### Scenario: Visible on MQTT create
- **WHEN** the operator opens the MQTT DEVICE create dialog
- **THEN** Zigbee protocol appears immediately after DEVICE SOURCE and is unchecked

#### Scenario: Visible for User data
- **WHEN** the operator opens parameters for an `mqtt` device with class User data
- **THEN** Zigbee protocol appears immediately after DEVICE SOURCE

#### Scenario: Hidden on Zigbee
- **WHEN** the operator opens parameters for a `zigbee` device
- **THEN** the Zigbee protocol checkbox is not shown

#### Scenario: Save persists
- **WHEN** the operator checks Zigbee protocol on an `mqtt` device and Saves
- **THEN** the stored record has `zigbeeProtocol` true

#### Scenario: Editable on later edit
- **WHEN** the operator opens parameters for a stored `mqtt` device with `zigbeeProtocol` false, checks Zigbee protocol, and Saves
- **THEN** the stored record has `zigbeeProtocol` true

#### Scenario: Can turn off on later edit
- **WHEN** the operator opens parameters for a stored `mqtt` device with `zigbeeProtocol` true, unchecks Zigbee protocol, and Saves
- **THEN** the stored record has `zigbeeProtocol` false

### Requirement: Reportable data editor
The device parameter dialog SHALL let the operator edit `reportableData` rows (cluster, attribute, type) for Zigbee and MQTT devices, with add/remove controls and a maximum of 16 rows. Save SHALL persist the list. Create MAY show rows prefilled from auto-fill; Cancel of an unsaved create SHALL NOT leave a stored device.

#### Scenario: Edit and save
- **WHEN** the operator adds a temperature row and Saves
- **THEN** the stored device includes that reportable row after reload

### Requirement: Widget Reported data picker
When a console widget binds a device that has one or more reportable rows, the binding UI SHALL offer a **Reported data** control in addition to Channel. The binding SHALL record the chosen cluster/attribute. Display SHALL use the runtime last value for that endpoint plus cluster/attribute.

#### Scenario: Pick humidity
- **WHEN** a device has temperature and humidity reportable rows and the operator selects humidity on the widget with channel 1
- **THEN** the widget shows the last humidity value for endpoint 1 without changing Channel semantics

### Requirement: Consoles binding unit options follow selected parameter
In the Consoles device binding dialog, Unit and Decimals MUST refresh from the selected parameter’s measure kind, not only from the device’s classified type. Params with no engineering unit set MUST hide the unit field.

#### Scenario: Temperature device battery param
- **WHEN** the editor opens a binding for a temperature Measurement device and selects Battery level
- **THEN** the unit control does not offer Celsius, Fahrenheit, and Kelvin as the temperature set for that param

#### Scenario: Reportable humidity on temperature-class device
- **WHEN** the editor selects a humidity reportable parameter on a device whose classified type is temperature Measurement
- **THEN** the unit options are humidity percent, not temperature units

#### Scenario: Param change refreshes units
- **WHEN** the editor changes the binding param from Sensor value (temperature) to Battery level
- **THEN** the unit field options update immediately without requiring Save or reopening the dialog

#### Scenario: Sensor value keeps device class units
- **WHEN** the editor selects Sensor value on a temperature Measurement device
- **THEN** the unit list includes Celsius, Fahrenheit, and Kelvin

### Requirement: Consoles binding linear style has four states
When the Consoles device binding dialog Gauge type is Linear, the dialog MUST show one Style control with exactly four choices: Bar, Filled, Vertical, and Vertical filled (persisted as `bar`, `filled`, `vertical`, `verticalFilled`). When Gauge type is Arc, that Style control MUST be hidden and MUST NOT be required to Save. Saving a linear gauge MUST store the selected style on the binding gauge config.

#### Scenario: Style shown for linear only
- **WHEN** the editor sets Gauge type to Linear
- **THEN** the Style control lists Bar, Filled, Vertical, and Vertical filled

#### Scenario: Style hidden for arc
- **WHEN** the editor sets Gauge type to Arc
- **THEN** the Style control is hidden

#### Scenario: Save vertical filled
- **WHEN** the editor saves Gauge type Linear and Style Vertical filled
- **THEN** after reload the dialog shows Linear and Vertical filled

### Requirement: Cameras section lists registered cameras
The operator console MUST include a main sidebar section **Cameras** visible only to `isAdmin`. The section MUST show a table with columns Active, Name, Type, URL, and Status. The card footer MUST provide Add, Export, and Import. Status MUST follow the onvif-cameras status rules (Offline when inactive; Online or short error when active).

#### Scenario: Open Cameras
- **WHEN** an `isAdmin` selects Cameras
- **THEN** the cameras table is shown and other main panels are hidden

#### Scenario: Non-admin hidden
- **WHEN** a signed-in user without `isAdmin` views the sidebar
- **THEN** Cameras is not shown

### Requirement: Camera dialog fields
Add and row edit MUST open a camera dialog with Name, Active, Type (dropdown; ONVIF only), and ONVIF settings including two channels (snapshot URL and live URL each). The ONVIF device URL field MUST be readonly and auto-filled from Discover XAddr, Host/Port (`http://host:port/onvif/device_service`), or a successful Resolve — the operator MUST NOT have to type a device-service path. Save MUST be the first persist of a new camera. Closing MUST follow the same dirty-check and dismiss rules as other dialogs. Delete MUST ask for confirmation.

#### Scenario: Add then Save
- **WHEN** the operator clicks Add, fills Name and ONVIF URLs, and Saves
- **THEN** the table shows the new camera and a reload still shows it

#### Scenario: Device URL auto-fill from Host
- **WHEN** the operator enters Host and Port with an empty or non-ONVIF URL
- **THEN** the ONVIF device URL field is filled with `http://{host}:{port}/onvif/device_service`

#### Scenario: Device URL from Discover
- **WHEN** the operator Adds a discovered camera
- **THEN** the ONVIF device URL field is filled with that camera’s discovery XAddr

#### Scenario: Type dropdown
- **WHEN** the operator opens the dialog
- **THEN** Type is a select listing ONVIF and is not a free-text field

### Requirement: Composite cell camera content in editor
Composite cell Content MUST offer Camera in addition to Empty, Text, and Device. Choosing Camera MUST let the operator pick a registered camera, display mode (JPEG with refresh or live video), and channel (1 or 2). Preview MUST NOT fetch through an ESP media proxy.

#### Scenario: Choose camera cell
- **WHEN** the editor sets a composite cell Content to Camera and selects a camera, JPEG refresh, and channel 2
- **THEN** the draft stores that camera, mode, and channel and the preview reflects a camera cell

### Requirement: Camera cell on Place and simple-user
Place view-mode and the simple-user page MUST render camera cells the same way: JPEG refresh uses the channel snapshot URL with periodic reload; live uses the channel live HTTP URL in the browser. While a JPEG refresh is in progress, the cell MUST keep showing the last successfully loaded frame and MUST NOT blank or flash empty between frames. Sync rule: behavioral changes MUST land on both pages.

#### Scenario: JPEG refresh on both surfaces
- **WHEN** a console with a JPEG-refresh camera cell is opened on Place and on the simple-user page by an allowed user
- **THEN** both surfaces show the image from the camera snapshot URL with refresh behavior

#### Scenario: JPEG refresh keeps last frame
- **WHEN** a JPEG-refresh camera cell already shows a snapshot and the next periodic reload starts
- **THEN** the previous snapshot remains visible until the new snapshot finishes loading successfully

#### Scenario: Failed JPEG refresh keeps last frame
- **WHEN** a JPEG-refresh camera cell already shows a snapshot and the next reload fails
- **THEN** the previous snapshot remains visible

#### Scenario: Live console refresh does not remount all cameras
- **WHEN** Place or the simple-user page refreshes console controls because a device status arrived
- **THEN** existing camera cells keep their current frames instead of blanking and reloading together

#### Scenario: Live mode uses live URL
- **WHEN** the cell mode is live video and channel 1 has an HTTP live URL
- **THEN** the browser loads that live URL (not the snapshot URL) for display

#### Scenario: Live mode rejects non-HTTP URL
- **WHEN** the cell mode is live video and the channel live URL is RTSP or otherwise not http(s)
- **THEN** the console shows that Live needs an HTTP URL and MUST NOT load the snapshot URL instead

### Requirement: JPEG refresh memory stays bounded
Long-running JPEG-refresh camera cells MUST NOT retain unbounded prior snapshot resources in the browser. After each successful frame swap, and when a camera cell is torn down or becomes unavailable, prior frame resources MUST be released. A console with many JPEG-refresh cells MUST remain usable for hours without crashing the browser tab from camera-image retention. Place and the simple-user page MUST share this behavior. No-flicker last-good-frame rules remain in force.

#### Scenario: Multi-camera console stays open
- **WHEN** a console with many JPEG-refresh camera cells (for example twelve) stays open for at least thirty minutes with normal periodic refresh
- **THEN** the browser tab does not crash from unbounded growth of camera image resources

#### Scenario: Prior frame released after successful swap
- **WHEN** a JPEG-refresh cell successfully loads the next snapshot and shows it
- **THEN** the previous frame’s snapshot resource is released so it is eligible for reclamation

#### Scenario: Teardown releases resources
- **WHEN** a JPEG-refresh camera cell is removed, replaced, or marked unavailable
- **THEN** its refresh timer stops and its held snapshot resources are released

#### Scenario: No stacked in-flight refreshes per cell
- **WHEN** a JPEG-refresh cell’s previous snapshot load has not finished
- **THEN** the cell does not start another snapshot load for that same cell

#### Scenario: Both surfaces stay in sync
- **WHEN** the bounded-memory JPEG refresh behavior is applied
- **THEN** Place and the simple-user page both implement it

### Requirement: Email action camera attachment controls
When an action target is **e-mail**, the Actions row MUST offer a camera-snapshot attach list using the same Add/row/remove controls pattern as email device parameters: each row picks a camera and channel (1 or 2); the operator MAY add multiple rows (at most eight). Switching target away from e-mail MUST hide those controls.

#### Scenario: Multiple attachment rows
- **WHEN** the operator sets an action target to e-mail and adds two camera snapshot rows
- **THEN** both camera/channel rows are visible and editable

### Requirement: Place optimistic actuators match simple-user
Place view-mode MUST apply the same optimistic actuator feedback rules as the simple-user page for switcher and icon toggles and for group On/Off members (immediate commanded state, up to 5 seconds for confirming live status, revert that control or member on timeout). Behavioral changes for this feedback MUST land on both pages.

#### Scenario: Place and user same timeout
- **WHEN** the same On/Off binding is toggled on Place and no confirming status arrives within 5 seconds
- **THEN** Place reverts that control the same way the simple-user page would for that binding

#### Scenario: Place group members independent
- **WHEN** Place group On/Off commands several On/Off devices
- **THEN** each member confirms or reverts on its own 5 second window as on the simple-user page

### Requirement: Status Historical storage group
Status SHALL show an **Internal database** group with entries count, pages count, PSRAM usage in kibibytes (1024-byte KiB), and **rows stored** (total samples across all pages). When the SD history persist path is active, the group SHALL also show **time before save** (remaining time until the next scheduled SD history backup) and the **real on-SD size** in kibibytes when that cached size is available (file size on the card, not PSRAM slab). When SD persist is not active and S3 flash persist is not ON, **time before save** and on-SD size SHALL NOT be shown. Values SHALL come from the gateway status API (cached; no SD remount for Status). Status SHALL NOT offer history settings forms. Operator Status and simple-user Status MUST both show this group when the viewer can open Status.

#### Scenario: Counts visible
- **WHEN** Status is open and the host has 2 history entries, 5 pages, 20 KiB history slab usage, and 100 stored values
- **THEN** Internal database shows those four figures with the rows-stored label

#### Scenario: Countdown when SD persist active
- **WHEN** Status is open, SD history persist is active, and 12 minutes remain before the next SD backup
- **THEN** Internal database shows time before save reflecting that remaining time

#### Scenario: On-SD size when SD persist active
- **WHEN** Status is open, SD history persist is active, and the cached real snapshot size on SD is 150 KiB
- **THEN** Internal database shows that on-SD size in kB on operator and simple-user Status

#### Scenario: No countdown without SD persist
- **WHEN** Status is open and SD history persist is not active and S3 flash persist is not ON
- **THEN** Internal database does not show time before save or on-SD size

### Requirement: Status SD card group
On the P4 host, Status SHALL show an **SD card** group with **status**, **capacity Mb**, **free Mb**, and **user data** (kibibytes of operator-uploaded SD content such as custom scene backgrounds, from the gateway status API cache). Operator Status and simple-user Status MUST both show this group when the viewer can open Status on P4. Non-P4 builds SHALL omit the group. Status MUST NOT remount SD solely to refresh user data.

#### Scenario: Available card figures
- **WHEN** Status is open on P4 and a usable SD card was found (even if currently unmounted between saves) with known capacity and free space
- **THEN** SD card shows status, capacity Mb, free Mb, and user data in kB

#### Scenario: Absent card
- **WHEN** Status is open on P4 and no usable SD was found
- **THEN** SD card shows an absent/error status and does not claim capacity as if a card were present

#### Scenario: User data after custom background upload
- **WHEN** a Custom background image was stored on SD and Status is polled without remounting
- **THEN** user data reflects the cached size of that SD user content in kB

### Requirement: Hardware edits born interval
System → Hardware SHALL show and allow saving **BORN_INTERVAL_MIN** (minutes), using the same clamp rules as today (5–120, default 20). The control SHALL persist the existing `bornIntervalMin` setting (shared with MQTT born publish cadence when a topic is set). Only `isAdmin` SHALL edit it. GET/POST hardware (or the Hardware save path that already persists related gateway fields) SHALL round-trip this value; settings export/restore SHALL keep including it.

#### Scenario: Admin sets interval on Hardware
- **WHEN** an admin opens System → Hardware and saves born interval 30
- **THEN** `bornIntervalMin` is stored as 30 and Zigbee interval collect uses 30 minutes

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

### Requirement: Extender time zone is Main-owned
When network role is Extender, Date and Time MUST NOT offer an editable Time zone control. The Extender SHALL apply the UTC offset pushed from Main over interconnect. Date and Time MAY show the effective offset as read-only. Manual date/time on Extender follows the same NTP-accessibility rule as Main when that tab is shown.

#### Scenario: Extender cannot edit time zone
- **WHEN** network role is Extender and an admin opens Date and Time
- **THEN** Time zone is absent or read-only and POST cannot change a local independent offset

#### Scenario: Main push updates Extender
- **WHEN** Main saves a new UTC offset and the Extender is paired
- **THEN** the Extender applies that offset without a local Date and Time save

### Requirement: Hardware sets SD history backup interval on P4
On the P4 host console, System → Internal DB SHALL show **interval for backup historical data to SD** as an integer minutes field from **5** to **600** (factory default **60**). GET `/api/hardware` SHALL return `historySdBackupIntervalMin` (or an equivalent documented key). POST `/api/hardware` (or the Internal DB save path that persists the same keys) SHALL accept it, reject out-of-range values, and persist it with hardware/history settings. On non-P4 hosts the field SHALL be omitted from Internal DB UI and NEED NOT appear in the API. Omitted on older clients MUST keep the prior stored value or factory default. Only `isAdmin` SHALL use Internal DB for these settings. Hardware SHALL NOT host this field after the move.

#### Scenario: Default interval
- **WHEN** a P4 admin opens Internal DB and the SD backup interval was never saved
- **THEN** the field shows 60

#### Scenario: Save interval
- **WHEN** the admin sets the SD backup interval to 120 and saves
- **THEN** GET `/api/hardware` returns 120

#### Scenario: Reject out of range
- **WHEN** POST `/api/hardware` sends SD backup interval 4 or 601
- **THEN** the host responds 400 and does not change the stored interval

### Requirement: Hardware sets S3 persist historical on internal flash
On the ESP32-S3 host console, System → Internal DB SHALL show a checkbox **persist historical on internal flash** (square-only; default true when no SD card is present). Persist MAY be ON only when Maximum history size is ≤ 4096 KiB and no usable SD card is present. When an SD card is present at boot (or when SD becomes the active history path), the host SHALL set persist OFF, persist that, and the UI SHALL hide the checkbox. `/api/hardware` SHALL round-trip `historyPersistFlash`. Include in global settings export/restore. Omit on non-S3 hosts. Visible on Main and on Extender when applicable (not hidden solely because role is Extender). Only `isAdmin`.

#### Scenario: Default checkbox on S3
- **WHEN** an S3 admin opens Internal DB, no SD card is present, persist was never saved, and Maximum history size is ≤ 4096
- **THEN** persist historical on internal flash is checked and visible

#### Scenario: Size above gate disables ON
- **WHEN** Maximum history size is 8192 and the admin tries to check persist historical on internal flash
- **THEN** the UI/API does not leave persist ON

#### Scenario: Save with large size clears persist
- **WHEN** persist is ON and the admin saves Maximum history size greater than 4096
- **THEN** after save, persist is OFF

#### Scenario: SD present hides and disables persist
- **WHEN** an S3 host boots with a usable SD card present
- **THEN** persist historical on internal flash is OFF and the Internal DB checkbox is hidden

#### Scenario: Extender still shows persist when no SD
- **WHEN** network role is Extender on S3, no SD is present, and size allows persist
- **THEN** Internal DB shows persist historical on internal flash

### Requirement: Hardware sets S3 flash history save interval
On the ESP32-S3 host console, when persist historical on internal flash is ON, System → Internal DB SHALL show **interval save historical data** (30–600 minutes, default 120). `/api/hardware` SHALL round-trip `historyFlashBackupIntervalMin` and reject out-of-range values. Hide or disable when persist is OFF. Omit on non-S3 hosts. Include in global settings export/restore. Only `isAdmin`. Hardware SHALL NOT host this field after the move.

#### Scenario: Default interval when persist ON
- **WHEN** an S3 admin opens Internal DB with persist ON and the flash interval was never saved
- **THEN** the interval shows 120

#### Scenario: Persist OFF hides interval
- **WHEN** persist historical on internal flash is OFF
- **THEN** the interval save historical data field is not shown as an editable flash-persist control

#### Scenario: Out of range rejected
- **WHEN** the admin POSTs a flash backup interval of 10 minutes
- **THEN** the API rejects the value (below 30)

### Requirement: Status shows time before save for S3 flash persist
When S3 persist historical on internal flash is ON, Status SHALL show **time before save** from the status API countdown. When persist is OFF, Status SHALL NOT show a misleading flash-persist countdown.

#### Scenario: Persist ON shows countdown
- **WHEN** an admin opens Status and S3 flash persist is ON with a known remaining interval
- **THEN** Status displays time before save for the next flash history save

### Requirement: Status shows On-flash history size in Historical storage
When S3 persist historical on internal flash is ON, Status **Internal database** SHALL show **On-flash history size** in kibibytes from the status API cached real LittleFS snapshot size (same role as P4 **on-SD size**). When persist is OFF, that row SHALL NOT be shown. Operator Status and simple-user Status MUST both show this when the viewer can open Status and persist is ON.

#### Scenario: Persist ON shows On-flash size
- **WHEN** an operator opens Status, S3 flash persist is ON, and cached on-flash size is 200 KiB
- **THEN** Internal database shows On-flash history size as 200 kB (or equivalent formatting)

#### Scenario: Persist OFF hides On-flash size
- **WHEN** S3 flash persist is OFF
- **THEN** Internal database does not show On-flash history size

### Requirement: Status File system shows Historical data size on S3
On S3 hosts only, when persist historical on internal flash is ON, Status **File system** SHALL show **Historical data size** using the same cached on-flash history size as **On-flash history size** in Internal database. When persist is OFF, that File system row SHALL NOT be shown. Non-S3 hosts SHALL NOT show this File system row. Operator and simple-user Status MUST match.

#### Scenario: S3 persist ON duplicates size under File system
- **WHEN** an S3 operator opens Status with flash persist ON and cached size 200 KiB
- **THEN** File system shows Historical data size matching On-flash history size

#### Scenario: Non-S3 omits File system historical size
- **WHEN** a P4 operator opens Status
- **THEN** File system does not show Historical data size (P4 keeps on-SD size only under Internal database)

### Requirement: Hardware history retention and slab size
System → Internal DB SHALL show Max History store days (1–60, default 7), History sweep interval minutes (1–120, default 10), Maximum history size in KiB (default **3072**), and **Entry size** as a hard choice of 128, 256, 384, 512, 768, 1024, 1536, or 2048 (default 1024). `/api/hardware` SHALL round-trip these fields, clamp out-of-range days, sweep interval, and maximum size to the firmware min/max, map an invalid Entry size to the nearest allowed choice (tie → 1024), and apply slab size and entry size at next boot. Only `isAdmin` SHALL use Internal DB for these settings. Hardware SHALL NOT host these history retention/slab fields after the move.

#### Scenario: Defaults on first open
- **WHEN** an admin opens Internal DB and history settings were never saved
- **THEN** days show 7, sweep interval shows 10, Maximum history size shows 3072, and Entry size shows 1024

#### Scenario: Out-of-range days clamp
- **WHEN** POST `/api/hardware` sends Max History store days `0` or `61`
- **THEN** the host stores the firmware minimum or maximum and does not respond 400 for that field

#### Scenario: Invalid entry size snaps
- **WHEN** POST `/api/hardware` sends Entry size `300`
- **THEN** the host stores the nearest allowed size and does not respond 400 for that field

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

### Requirement: Scenes section for editScenes
The gateway operator console MUST show a main **Scenes** section when the signed-in user has `editScenes` or `isAdmin`. That section MUST list scenes and allow add/edit/delete with the scene designer. Users without those rights MUST NOT see the Scenes section. Simple-user pages MUST NOT expose scene management.

#### Scenario: editScenes sees Scenes
- **WHEN** a user with `editScenes` and not `isAdmin` signs in to the gateway console
- **THEN** the sidebar includes Scenes and can open the designer

#### Scenario: Simple user has no Scenes tab
- **WHEN** a simple user uses the control page
- **THEN** there is no Scenes management tab

### Requirement: Maintenance Scenes export and import only new
System → Maintenance SHALL include a **Scenes** card with **Export** (same JSON as Scenes store export) and **Import only new**. Import only new SHALL POST to `/api/scenes/restore?onlyNew=1`, add scenes whose `id` is not already stored, skip matching ids, and MUST NOT replace or delete existing scenes. Bake JPEG bytes are not in the JSON; imported scenes may need a re-bake when no bake file exists for that id.

#### Scenario: Import only new skips existing id
- **WHEN** the host already has scene id `kitchen` and the operator imports a file that also contains `kitchen` plus a new id `garage`
- **THEN** `garage` is added and `kitchen` is left unchanged

### Requirement: Composite cell can choose scene content
In the Consoles composite cell editor, content options MUST include Scene. Choosing Scene MUST offer a picker of persisted scenes. Saving MUST store content `scene` and the selected scene id. Preview MUST show the bake when available (display-only).

#### Scenario: Pick scene for cell
- **WHEN** the editor sets a cell content to Scene and chooses scene `Floor1`
- **THEN** the saved console JSON for that cell has content `scene` and scene id `Floor1`

### Requirement: Place and simple-user render scene cells alike
Place view-mode and the simple-user control page MUST both render composite scene cells with bake, aspect preservation, pin overlays, and the same live icon/gauge interaction. A scene-cell behavior MUST NOT ship on only one of those pages.

#### Scenario: User page matches Place for scene cell
- **WHEN** the same console with a scene cell is opened in Place and on the simple-user page
- **THEN** bake, pin positions, and click behavior match between those surfaces

### Requirement: Scene kind and camera selectors
On the Scenes editor, a fixed dropdown for scene kind (**Plan** | **Camera** | **Custom background**) MUST appear before the **Edit scene** control. The kind selector MUST be wide enough for the Custom background label. **Edit scene** MUST be visible only when kind is **Plan** and MUST be hidden for **Camera** and **Custom background**. **Upload image** MUST be visible only for **Custom background**. When kind is **Camera**, a fixed dropdown of registered cameras MUST appear after the kind control. Changing kind MUST switch the authoring model (Plan → bake/pins; Camera → camera + zones; Custom background → uploaded image + pins) without inventing Plan geometry tools on Camera or Custom scenes. Selecting **Custom background** when no usable SD card is present MUST show a warning that an SD card must be installed and MUST restore the previous kind value.

#### Scenario: Kind before Edit scene
- **WHEN** the operator views the scene editor chrome with kind Plan
- **THEN** the kind dropdown is shown before Edit scene

#### Scenario: Edit scene hidden for Camera
- **WHEN** kind is Camera
- **THEN** the Edit scene button is not shown

#### Scenario: Camera picker when Camera
- **WHEN** kind is Camera
- **THEN** a camera dropdown is shown after the kind control and lists registered cameras

#### Scenario: No camera picker for Plan
- **WHEN** kind is Plan
- **THEN** the camera dropdown is not shown

#### Scenario: Custom background option and wider kind select
- **WHEN** the operator opens the scene editor kind dropdown
- **THEN** Custom background is listed and the kind control is about twice the prior width

#### Scenario: Upload image only for Custom background
- **WHEN** kind is Custom background
- **THEN** Upload image is shown and Edit scene is hidden

#### Scenario: Upload image hidden for Plan
- **WHEN** kind is Plan
- **THEN** Upload image is not shown

#### Scenario: Custom background blocked without SD
- **WHEN** the operator selects Custom background and no usable SD card is present
- **THEN** a warning states that an SD card must be installed and the kind selector returns to the previous value

### Requirement: Full backup includes custom background images
Full backup MUST include each Custom background scene’s stored image bytes from SD in the ZIP (alongside Plan bake JPEGs from LittleFS). Ordinary Export settings MUST continue to omit image bytes and only carry scene metadata (including kind and bakePath/hasBake). Full restore MUST wipe prior custom background files on SD together with Plan bake wipe, then restore custom images from the archive when SD is usable.

#### Scenario: Full backup packs custom image
- **WHEN** the operator runs Full backup and a Custom background scene has an uploaded image on SD
- **THEN** that image is present as a member in the downloaded ZIP

#### Scenario: Full restore restores custom image
- **WHEN** Full restore applies an archive that contains a custom background image member and SD is usable
- **THEN** after apply/reboot that Custom background scene serves the restored image

#### Scenario: Settings export omits custom image bytes
- **WHEN** the operator uses ordinary Export settings
- **THEN** the JSON does not embed custom background image bytes

### Requirement: Camera scene live view on Place and simple-user
Place and the simple-user page MUST render Camera scenes with the refreshing camera JPEG and active zones (hit-tested polygons). Zone clicks MUST use console-equivalent current-state action handling. Both pages MUST stay behaviorally synchronized for Camera scene display and click.

#### Scenario: Place click
- **WHEN** an operator clicks a Camera-scene zone on Place
- **THEN** the action for the current bound state runs

#### Scenario: Simple-user click
- **WHEN** a simple user clicks the same zone on a Camera scene
- **THEN** the same current-state action path runs as on Place

### Requirement: Account tab full-screen toggle beside Theme
On the **operator** gateway console, the signed-in user’s user-named account tab Theme row MUST include a full-screen mode toggle on the same line as Theme (and Theme save where present). Activating it MUST enter or exit browser full-screen for the console page. Full-screen state MUST NOT be persisted on the user record or restored after reload or later login. Simple-user Full screen placement is defined by the simple-user tab-chrome requirements (not this Account theme-row control).

#### Scenario: Operator account tab row
- **WHEN** a signed-in operator opens their user-named account tab
- **THEN** a full-screen toggle appears on the same line as Theme

#### Scenario: Full-screen not persisted
- **WHEN** the user enters full-screen then reloads the page
- **THEN** the page is not full-screen and no user theme/API field was written for full-screen

### Requirement: Simple-user Full screen control lives in main tab chrome
After login, the **simple-user** control page SHALL show a **Full screen** control in the main tab strip chrome at the leading (left) end of the same row that holds the console/account tabs. The control SHALL remain visible while any console or Account tab is selected, including when the Account / user-name tab is not selected. The simple-user Account / user-name panel SHALL NOT be the only place that offers Full screen, and SHALL NOT keep a second Full screen button in the theme row. The **operator** gateway console NEED NOT change Full screen placement for this requirement.

#### Scenario: Simple user always sees Full screen
- **WHEN** a simple user is on the control-console page with console tabs visible
- **THEN** the Full screen control is visible at the leading end of the tab strip without opening the Account tab

#### Scenario: Single control on simple-user page
- **WHEN** a simple user opens the Account / user-name tab
- **THEN** theme and Sign out remain, and there is no second Full screen button in that theme row

#### Scenario: Operator Full screen unchanged by this requirement
- **WHEN** an operator uses the gateway console
- **THEN** Full screen placement remains as before this change (Account theme row), not relocated by this requirement

### Requirement: Simple-user Full screen control does not hide tab names
On the simple-user control page, the Full screen control SHALL occupy its own non-overlapping slot in the tab strip so console or account tab labels remain fully readable. It MUST NOT paint over, clip, or replace visible tab names.

#### Scenario: Tab labels remain readable
- **WHEN** the simple-user tab strip is shown with the Full screen control present
- **THEN** each visible tab’s name text is fully readable and not covered by the Full screen control

#### Scenario: Narrow strip scrolls tabs not under the button
- **WHEN** the viewport is narrow and simple-user tab labels require horizontal overflow
- **THEN** tab labels can still be read (via scroll or wrap of the tab area) without the Full screen control covering those names

### Requirement: Place console tab names stay on one line
On the operator Place console tab strip, each console tab label SHALL render on a single line without wrapping. Tab title text MUST NOT break onto a second line inside the tab control.

#### Scenario: Multi-word console name
- **WHEN** an operator opens Place with a console named with multiple words (for example two Cyrillic words)
- **THEN** that tab’s name appears on one line

### Requirement: Place console tab strip has no PC scrollbars
On PC/desktop viewports, the operator Place console tab strip SHALL NOT show a horizontal scrollbar or a vertical scrollbar. The strip SHALL remain a single compact row matching the earlier single-line Place tab look.

#### Scenario: Many Place consoles on desktop
- **WHEN** an operator views Place on a desktop-width viewport with enough consoles that labels would previously wrap or force strip scrollbars
- **THEN** the Place tab strip shows no horizontal and no vertical scrollbar chrome

### Requirement: Place tab strip scrolls with overflow arrows
On the operator Place console tab strip, when tab labels overflow the available width, the console SHALL show narrow `<` and `>` controls before the first tab and after the last tab to scroll the strip. Those controls SHALL be hidden when scrolling is not needed (no overflow). The simple-user console tab strip SHALL NOT gain these Place overflow arrows from this requirement.

#### Scenario: Overflow shows arrows
- **WHEN** an operator opens Place and console tab labels do not fit in the strip width
- **THEN** a `<` control before the tabs and a `>` control after the tabs are available to scroll

#### Scenario: No overflow hides arrows
- **WHEN** an operator opens Place and all tab labels fit without overflow
- **THEN** the `<` and `>` tab-scroll controls are not shown

### Requirement: Place tab strip has no Full screen control
The operator Place console tab strip SHALL NOT include a Full screen button. Simple-user Full screen placement and the operator Account theme-row Full screen control remain governed by their existing requirements.

#### Scenario: Admin Place has no Full screen in tabs
- **WHEN** an admin opens Place with console tabs visible
- **THEN** the Place tab strip has no Full screen button in that strip

### Requirement: Simple-user console tab strip has no vertical scrollbar
On the simple-user control page, the console tab strip SHALL NOT show a vertical scrollbar or vertical scrollbar chrome, including when console and account tabs are shown on one line. Tabs SHALL remain single-line and horizontally scrollable when they overflow the available width.

#### Scenario: Tabs line has no vertical scrollbar
- **WHEN** a simple user opens the control page with console tabs and the account tab visible
- **THEN** the tab strip shows no vertical scrollbar on its right edge and all tab labels stay on one line

#### Scenario: Narrow overflow scrolls horizontally only
- **WHEN** the viewport is narrow and the simple-user tab labels overflow the strip
- **THEN** the strip scrolls horizontally without showing a vertical scrollbar and without wrapping tab labels

### Requirement: Console tab strip preserves horizontal scroll on updates
On both the simple-user control page and the operator My home (Place) console view, rebuilding or refreshing the console card/tab strip MUST preserve the tab strip's horizontal scroll position. Live value updates, automation/status refreshes, tab button refreshes, and selecting a tab MUST NOT jump the tab strip back to its start.

#### Scenario: Simple-user card update keeps tab scroll
- **WHEN** the simple-user tab strip is scrolled horizontally and a live update or control refresh rebuilds the console cards and tab buttons
- **THEN** the tab strip keeps its previous horizontal scroll position

#### Scenario: Operator Place update keeps tab scroll
- **WHEN** the operator Place tab strip is scrolled horizontally and a device, automation, or status refresh re-renders the Place consoles
- **THEN** the tab strip keeps its previous horizontal scroll position and the overflow `<`/`>` controls reflect the restored position

#### Scenario: Tab selection keeps tab scroll
- **WHEN** a user selects another tab while the tab strip is scrolled horizontally
- **THEN** the tab strip remains at that scroll position instead of resetting to the first tab

### Requirement: History dialog offers 15-day preset without widening the preset row
Both the operator and simple-user history chart dialogs SHALL include a `15d` preset button for a 360-hour range alongside the existing 1h–7d presets. Adding this ninth preset MUST keep the total width of all preset buttons plus the gaps between them equal to the previous eight-button row (nine buttons plus eight gaps), so the dialog width and toolbar layout do not grow and the row does not wrap.

#### Scenario: 15-day preset sets range
- **WHEN** a user clicks the `15d` preset in either history dialog
- **THEN** the chart requests and shows a 15-day (360-hour) range and the `15d` button is active

#### Scenario: Preset row total width is unchanged
- **WHEN** the history dialog opens on either page
- **THEN** the nine preset buttons and eight gaps occupy the same total width as the previous eight buttons and seven gaps, and the dialog keeps its current width

### Requirement: History chart requests boundary context samples
On both the operator and simple-user history chart UIs, each history fetch SHALL request at least one stored sample before the visible range and at least one after it. When smoothing is enabled with samples value `U`, the fetch SHALL request `U` samples before and `U` after the range (matching the `N = 2U + 1` window); increasing the needed context SHALL re-fetch before redrawing.

#### Scenario: Smooth off uses one neighbor on each side
- **WHEN** a chart is opened with smoothing off and stored samples exist before and after the visible range
- **THEN** the fetch requests one context sample before the range and one after

#### Scenario: Smooth on uses U neighbors on each side
- **WHEN** smoothing is enabled with samples `U = 4` and stored samples exist on both sides
- **THEN** the fetch requests four context samples before the range and four after

#### Scenario: Larger smooth window refreshes context
- **WHEN** the user increases the smooth samples field beyond the context count already fetched
- **THEN** the dialog re-fetches history with the larger before/after context count before redrawing the smoothed chart

### Requirement: History chart draws with context samples clipped to range
Smoothing SHALL be computed over the padded series so the first and last visible values use a full window when neighbors exist. Chart drawing SHALL be clipped to the visible range, with incoming/outgoing lines or leading state segments using boundary context samples; missing boundary history MUST NOT be fabricated.

#### Scenario: Smooth off enters and exits via neighbor samples
- **WHEN** a chart is drawn with smoothing off and context samples exist on both sides of the visible range
- **THEN** the drawn line enters and exits the visible range through those neighbor samples and is clipped to the plot area

#### Scenario: Smooth on uses a full edge window
- **WHEN** smoothing is enabled with samples `U = 4`, context exists on both sides, and the chart is drawn
- **THEN** the first and last visible smoothed values use the full 9-sample Gaussian window

#### Scenario: Missing history at a boundary is not invented
- **WHEN** the store has no sample before the range start or no sample after the range end
- **THEN** the chart draws only the available samples and uses existing edge-truncation behavior without fabricating context values

### Requirement: History chart smooth defaults without EMA
On both the operator and simple-user history chart UIs, numeric smooth MUST use **Gaussian-weighted** window smoothing only (no flat average as the offered algorithm). EMA MUST NOT be offered or applied. When the history chart opens, Smooth MUST be unchecked by default and the samples field MUST default to **3**. The same defaults and EMA removal MUST ship on both pages.

Let `U` be the operator-entered samples value (`U ≥ 1`). The real window length MUST be `N = 2U + 1`. Weights MUST be a Gaussian with the center sample at the middle of the window (`x = 0`) and the first and last samples at `x = ±1/10` (σ = 1: `w = exp(-0.5 · x²)`). Each charted point MUST be the weight-normalized sum of available neighbors in that window (edge truncation renormalizes).

#### Scenario: Defaults on open
- **WHEN** a user opens history for a numeric binding on either page
- **THEN** Smooth is unchecked and the samples field shows 3

#### Scenario: No EMA control
- **WHEN** Smooth is enabled on the history chart
- **THEN** there is no Ema/EMA type option and smoothing uses the Gaussian window described above

#### Scenario: Window length from user samples
- **WHEN** Smooth is enabled and the samples field is 2
- **THEN** the smoother uses five underlying samples (`2·2+1`) with the center weight on the middle sample

### Requirement: History chart requests up to 256 points
On both the operator and simple-user history chart UIs, each history fetch MUST request `maxPoints=256` (or omit the param only when the server default is already 256). The chart MUST render whatever point count the API returns up to that bound.

#### Scenario: Chart fetch asks for 256
- **WHEN** either page loads history for a binding
- **THEN** the request asks for at most 256 points

### Requirement: Orphan extender device ROUTER is editable
When the operator edits a registered device whose `routerId` is non-zero and that id is **not** among currently paired interconnect Extenders (orphan / absent extender), the device parameter dialog ROUTER control MUST be an editable fixed `<select>` listing **local** (`routerId` 0) and every currently paired Extender (by name / id). When the stored id is not among those options, the select MUST default to **local**. When the device’s extender is still paired or `routerId` is already local, ROUTER MUST remain read-only as today. Saving with the editable select MUST POST the chosen `routerId` so the device can be reassigned without deleting it.

#### Scenario: Orphan shows select
- **WHEN** the operator opens Edit for a device with `routerId` 5 and no paired peer has router id 5
- **THEN** ROUTER is a dropdown that includes local and each paired Extender

#### Scenario: Still-paired stays read-only
- **WHEN** the operator opens Edit for a device whose `routerId` matches a paired Extender
- **THEN** ROUTER stays read-only text (not a free-text edit of arbitrary ids)

#### Scenario: Save reassigns without delete
- **WHEN** the operator chooses a paired Extender (or local) in the orphan ROUTER select and Saves
- **THEN** the device remains registered and its stored `routerId` becomes the chosen value

### Requirement: Security dialog offers editScenes
The user add/edit dialog MUST include an **Edit scenes** checkbox for `editScenes`, alongside Console editor. Persistence and list display MUST include that role.

#### Scenario: Checkbox saves editScenes
- **WHEN** an admin checks Edit scenes for user `sam` and saves
- **THEN** `sam` has `editScenes` and the users table roles text reflects it

### Requirement: Device dialog offers Rebind for Zigbee devices
When the operator opens the device parameter dialog to edit a registered Zigbee device, the dialog SHALL show a Rebind control. The control SHALL be hidden for MQTT-transport devices and for the add/create flow before the device is registered. Rebind SHALL NOT replace Save, Cancel, Export, or Delete.

#### Scenario: Edit Zigbee shows Rebind
- **WHEN** the operator opens Edit device for a registered Zigbee IEEE
- **THEN** the parameter dialog shows a Rebind control

#### Scenario: MQTT edit hides Rebind
- **WHEN** the operator opens Edit device for a registered MQTT device
- **THEN** the parameter dialog does not show Rebind

#### Scenario: Add Zigbee hides Rebind
- **WHEN** the operator opens the parameter dialog to add a found Zigbee device that is not yet saved
- **THEN** the parameter dialog does not show Rebind

### Requirement: Rebind control reports outcome
Activating Rebind SHALL call the host rebind API for that dialog’s IEEE and SHALL show success, pairing-fallback, or failure text in the dialog without closing the dialog or deleting the device. While the request is in flight, the Rebind control SHALL indicate busy and SHALL remain non-gray when enabled again after completion.

#### Scenario: Immediate success message
- **WHEN** rebind returns immediate success
- **THEN** the dialog shows a success message and the device remains open for editing

#### Scenario: Pairing fallback message
- **WHEN** rebind returns pairing fallback
- **THEN** the dialog shows that pairing is open for rebind and the registered device is kept

### Requirement: Large HTTP JSON bodies are parsed from PSRAM
On the ESP32-S3 and ESP32-P4 hosts, each HTTP JSON POST body whose route maximum is above 4096 bytes MUST be collected in PSRAM and parsed from that text. The host MUST NOT copy the whole body onto internal heap to parse it.

#### Scenario: Large save body is parsed from PSRAM
- **WHEN** an admin posts a JSON body larger than 4096 bytes and within the route maximum
- **THEN** the host parses that body from PSRAM and applies it with the same result as before

### Requirement: HTTP JSON body PSRAM failure
On the ESP32-S3 and ESP32-P4 hosts, if PSRAM cannot hold an HTTP JSON POST body, the host MUST respond with HTTP 507, MUST NOT apply the body, and MUST NOT store that body on internal heap.

#### Scenario: PSRAM exhaustion on a body
- **WHEN** an S3 or P4 host cannot allocate PSRAM for a JSON POST body
- **THEN** the host responds with HTTP 507 and does not apply that body

### Requirement: Large JSON HTTP responses are sent from PSRAM
On the ESP32-S3 and ESP32-P4 hosts, a JSON HTTP response whose document is larger than 4096 bytes MUST be generated in PSRAM and sent from that text. The host MUST NOT copy the full document onto internal heap before sending. The JSON fields MUST remain compatible with the existing console.

#### Scenario: Large list still renders
- **WHEN** a signed-in operator loads a JSON list or export larger than 4096 bytes
- **THEN** the response body is the same logical JSON as before and was not held as a full copy on internal heap

#### Scenario: Scene view is sent from PSRAM
- **WHEN** a signed-in user loads a scene view whose JSON is larger than 4096 bytes
- **THEN** the response fields stay id, name, bakePath, and pins, and that document is not held as a full copy on internal heap

### Requirement: Large JSON response PSRAM failure
On the ESP32-S3 and ESP32-P4 hosts, if PSRAM cannot hold a JSON response larger than 4096 bytes, the host MUST respond with HTTP 507 and MUST NOT build that document on internal heap.

#### Scenario: PSRAM exhaustion on a response
- **WHEN** an S3 or P4 host cannot allocate PSRAM for a JSON response larger than 4096 bytes
- **THEN** the host responds with HTTP 507 and does not allocate that document on internal heap

### Requirement: System Interconnection tab after Log
When System is selected, the console MUST show an **Interconnection** nested tab immediately after **Log**. Only `isAdmin` MUST use Interconnection. The tab MUST load and save interconnect settings (router name, network role, interconnect TCP port) and MUST show role-specific controls (Main paired table and Pair; Extender Pair to host and Main status). Changing network role MUST require two confirmation steps before the role is saved and paired peers are cleared.

#### Scenario: Tab order places Interconnection after Log
- **WHEN** an admin opens System
- **THEN** the nested tabs include Interconnection immediately after Log

#### Scenario: Admin opens Interconnection
- **WHEN** an admin selects System → Interconnection
- **THEN** router name, network role, and interconnect port controls are shown

#### Scenario: Role change needs two confirms
- **WHEN** an admin changes network role and dismisses the first confirm
- **THEN** the role and paired table remain unchanged until a second confirm completes

### Requirement: Interconnection Main paired table UI
When network role is Main, Interconnection MUST show the paired-routers table (Name, MAC, IP, Port, online circle, devices, In, Out) and a **Pair** button beneath it that opens the IP/port pairing dialog (Start/Cancel; port default 10241).

#### Scenario: Pair opens dialog
- **WHEN** an admin on Main clicks Pair
- **THEN** a dialog asks for IP (optional) and port with Start and Cancel

### Requirement: Interconnection Extender pair UI
When network role is Extender, Interconnection MUST show **Pair to host**, Main online status (green/gray circle), and after pairing the Main IP, name, and MAC. Pair to host MUST show a modal countdown (up to 120 s) with Cancel while waiting.

#### Scenario: Pair to host shows countdown
- **WHEN** an admin on Extender clicks Pair to host
- **THEN** a modal with countdown and Cancel is visible for the wait

### Requirement: Extender role hides blocked console sections
When network role is Extender, the console MUST hide sidebar sections Place, Devices, Automation, Cameras, Scenes, Consoles, and Security. System → Maintenance MUST hide all Maintenance cards except **Reboot**. System → Hardware MUST show only SPI SPEED, RF update SPI speed, BLUE LED brightness, GREEN LED brightness, and Low memory threshold (and their Save/Reset as applicable), plus a read-only Time zone display when time zone is shown. Other Hardware fields MUST be hidden on Extender. System → **Internal DB** MUST be **hidden** on Extender.

#### Scenario: Extender hides Devices
- **WHEN** network role is Extender and an admin is signed in
- **THEN** Devices is not shown in the sidebar

#### Scenario: Extender keeps Reboot
- **WHEN** network role is Extender and an admin opens System → Maintenance
- **THEN** Reboot remains available and export/restore settings are hidden

#### Scenario: Extender Hardware allow-list
- **WHEN** network role is Extender and an admin opens System → Hardware
- **THEN** SPI speed, RF update SPI speed, blue/green LED brightness, and low memory threshold are visible and other Hardware groups are hidden

#### Scenario: Extender keeps Internal DB
- **WHEN** network role is Extender and an admin opens System
- **THEN** the Internal DB tab is not shown

### Requirement: Found and device UI show non-local router
When a found or registered Zigbee device has non-zero `router_id`, the Devices / found UI on Main MUST show which paired router owns that device (name or id) so the operator can see remote origin. When that Extender is offline, the device row MUST show offline/gray interconnect state and MUST NOT offer a successful remote command path.

#### Scenario: Found row shows extender
- **WHEN** Main’s found list includes a device with non-zero `router_id`
- **THEN** that row identifies the source router

#### Scenario: Offline extender device looks offline
- **WHEN** a registered device’s Extender online indicator is gray
- **THEN** that device row shows offline/gray for interconnect and commands are blocked or clearly fail as router offline

### Requirement: Maintenance Interconnection export and import
System → Maintenance SHALL show an **Interconnection** card with **Export** and **Import** for `isAdmin` on Main. Export SHALL download interconnect JSON matching the global interconnect slice including paired Extenders. Import SHALL confirm then **fully override** the paired-router table from the file (existing peers are not MAC-authoritative keepers). Hide the card on Extender.

#### Scenario: Export interconnect file
- **WHEN** an admin exports Interconnection from Maintenance on a Main with one paired Extender
- **THEN** the downloaded JSON includes that peer’s persisted interconnect identity fields

#### Scenario: Import keeps matched existing peers
- **WHEN** an admin confirms Import listing a different set of paired MACs than currently stored
- **THEN** the paired table matches the file (within the seven-Extender cap) and prior peers absent from the file are removed

#### Scenario: Hidden on Extender
- **WHEN** network role is Extender and an admin opens Maintenance
- **THEN** the Interconnection export/import card is not shown

### Requirement: Extender shows read-only Main-owned Zigbee fields
When network role is Extender, Zigbee channel and Zigbee search window MUST remain visible and MUST be read-only (Main-owned via interconnect).

#### Scenario: Extender shows read-only channel and search window
- **WHEN** network role is Extender and an admin opens Zigbee settings
- **THEN** Zigbee channel and Zigbee search window are visible and not editable

### Requirement: Status General labels RF firmware
Status **General** SHALL label the slave firmware version row **RF firmware** (not **Slave**) on both the operator page and the simple-user page.

#### Scenario: Operator General uses RF firmware
- **WHEN** an admin opens Status on the operator console
- **THEN** General shows Online time, Router date / time, Master, and RF firmware

#### Scenario: Simple-user General matches
- **WHEN** a simple user opens Status
- **THEN** General uses the same **RF firmware** label as the operator page

### Requirement: Status General shows router date / time
Status **General** SHALL include a **Router date / time** row after **Online time** on both the operator page and the simple-user page. The value SHALL be the host wall clock in `dd-MM-yyyy HH:mm:ss` (day-month-year, 24-hour time with seconds) in the configured timezone. When the wall clock is not yet sane (before NTP), the value SHALL be `—`.

#### Scenario: Operator shows router clock
- **WHEN** an admin opens Status and the host has a sane wall clock
- **THEN** General **Router date / time** shows a value matching `dd-MM-yyyy HH:mm:ss`

#### Scenario: Unsynchronized clock
- **WHEN** Status is shown before the host wall clock is sane
- **THEN** **Router date / time** shows `—`

### Requirement: Status pages match for operator and simple user
When both the operator console and the simple-user page can show Status, the Status group titles, row labels, and row visibility rules for General, Interconnection, Free memory, CPU, Internal database (and related storage groups), Devices, MQTT, Network, Connections, and WiFi SHALL be identical. Layout MAY differ (two-column vs single-column) without changing those labels or which rows appear for the same payload.

#### Scenario: Matching history and firmware labels
- **WHEN** Status is open on both pages for the same host payload
- **THEN** both show Internal database (not Historical storage), rows stored (not Values stored), on-SD size (not on-SD history size), and RF firmware (not Slave)

### Requirement: Status Interconnection widget shows queue and Extender versions
Status **Interconnection** SHALL show interconnect queue used and depth as **Queue: used / depth** (or equivalent single row). On Main with paired Extenders, each Extender row SHALL include that peer’s reported host VERSION when known. The Interconnection settings tab SHALL NOT show the queue used/depth line as its primary placement for that value.

#### Scenario: Queue on Status not settings tab
- **WHEN** an admin opens Status and System → Interconnection on Main
- **THEN** Status Interconnection shows Queue used/depth and the Interconnection tab does not present that Queue line as the operator-facing queue status

#### Scenario: Extender version on Status
- **WHEN** Main has a paired Extender that reported host version `S3-4.4.20`
- **THEN** Status Interconnection shows that version with that Extender

### Requirement: Paired Extender dialog omits Devices and Online
The paired-Extender view dialog on Main SHALL NOT show **Devices** or **Online** fields. Name, MAC, IP, Port, Version, router id, and Zigbee channel (and action controls) MAY remain.

#### Scenario: Dialog without Devices Online
- **WHEN** an admin opens a paired Extender dialog on Main
- **THEN** Devices and Online rows are absent from that dialog

### Requirement: Search devices dialog width fits headers
The Search devices dialog SHALL be wide enough that the found-table column headers (including **Router**) and typical cell values (IEEE, Type, Manufacturer, Model) fit on one line without wrapping under normal desktop viewport widths used for the operator console.

#### Scenario: Router header one line
- **WHEN** Search devices is open with at least one found row on a normal desktop width
- **THEN** the Router column header and the IEEE and Type cells for that row remain on a single line each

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

### Requirement: Maintenance Full backup and Full restore controls
On **Main** network role, System → Maintenance SHALL show **Full backup** and **Full restore from backup** above Export settings / Restore settings. Only `isAdmin` SHALL use them. On **Extender**, those Full controls SHALL be hidden or disabled.

#### Scenario: Main shows Full controls at top
- **WHEN** an `isAdmin` on Main opens System → Maintenance
- **THEN** Full backup and Full restore from backup appear above Export settings

#### Scenario: Extender hides Full controls
- **WHEN** network role is Extender and an admin opens Maintenance
- **THEN** Full backup and Full restore from backup are not offered

### Requirement: Full backup ZIP with optional slices
Full backup SHALL download a single ZIP. The operator SHALL be able to toggle **Include Wi‑Fi**, **Include historical data**, and **Include important passwords**, each defaulting to **on**. The ZIP SHALL include the durable settings slices that Export settings already includes (devices, users, consoles, automations, cameras, scenes metadata, interconnect, MQTT/Zigbee/hardware/theme/e-mail non-secret fields, etc.). When scenes have bake images, those JPEG bytes SHALL be included in the ZIP whenever scenes are backed up (not optional). Ordinary Export settings behavior SHALL remain unchanged (still omit Wi‑Fi; still blank e-mail password; still omit bake bytes).

#### Scenario: Defaults on
- **WHEN** an admin opens Full backup options
- **THEN** Include Wi‑Fi, Include historical data, and Include important passwords are on

#### Scenario: Scene bake always packed
- **WHEN** a scene has a bake JPEG and Full backup runs
- **THEN** the ZIP contains that bake image for the scene

### Requirement: Important passwords encrypted in JSON
When **Include important passwords** is on, Full backup SHALL require an operator passphrase and SHALL store previously export-omitted secrets as **encrypted fields inside the JSON** (not as a password-encrypted ZIP). Those secrets SHALL include the e-mail SMTP password and, when Wi‑Fi is also included, the Wi‑Fi PSK. Secrets that Export settings already ships in plaintext (e.g. camera ONVIF passwords) SHALL NOT require this encryption wrapper. Console user passwords SHALL remain hashes only. When **Include important passwords** is off, the ZIP SHALL omit those important secret values (e-mail password blank/absent; Wi‑Fi PSK absent even if Wi‑Fi non-secret fields are included).

#### Scenario: Passphrase required for secrets
- **WHEN** Include important passwords is on and the admin starts Full backup without a passphrase
- **THEN** the backup does not download and the UI requires a passphrase

#### Scenario: Camera passwords stay plaintext in settings slice
- **WHEN** Full backup runs with cameras that have ONVIF passwords
- **THEN** those camera passwords remain in the settings slice as in Export settings (not re-wrapped by the important-password cipher)

### Requirement: Full restore wipe-then-apply
Full restore from backup SHALL, after the operator confirms and the archive is accepted for apply, **always remove** the Main host’s owned durable collections that the full-backup format replaces (at least devices, users, control consoles, automations, cameras, scenes and their bake images, and interconnect registry data as covered by settings restore) before applying the archive, so pre-existing rows/files cannot remain as orphans. After a successful apply the host SHALL restart.

#### Scenario: Wipe scenes removes bake files
- **WHEN** Full restore applies and the board had scene bake files on flash
- **THEN** those bake files are removed with the scene wipe before the backup’s scenes/images are applied

#### Scenario: Reboot after success
- **WHEN** Full restore finishes applying successfully
- **THEN** the host restarts

### Requirement: Full restore import choices for Wi‑Fi, e-mail, and history
Full restore SHALL let the operator choose whether to import **Wi‑Fi**, **e-mail**, and **historical data**. If Wi‑Fi is not imported or not present, the host SHALL keep its current Wi‑Fi settings (including PSK). If e-mail secrets are not imported or not decrypted, the host SHALL keep its current e-mail password (non-secret e-mail fields MAY still apply when present and e-mail import is on). If historical data is not imported or not present in the ZIP, the host SHALL **wipe** the history store to empty. If historical data is imported, the host SHALL replace history from the ZIP. Cross-board or older backups SHALL be allowed with the same bounded-numeric clamp rules as settings restore.

#### Scenario: Skip history wipes samples
- **WHEN** the operator restores a ZIP with history but turns off import historical data
- **THEN** after restore the history store is empty

#### Scenario: Skip Wi‑Fi keeps current
- **WHEN** the operator restores a ZIP that includes Wi‑Fi but turns off import Wi‑Fi
- **THEN** the board’s pre-restore Wi‑Fi settings remain

### Requirement: Wrong passphrase offers restore without important passwords
When Full restore needs a passphrase to decrypt important passwords and the passphrase is wrong, the host SHALL offer to continue the restore **without** applying important passwords (leave current e-mail/Wi‑Fi secrets) rather than only failing closed. The operator MAY cancel instead.

#### Scenario: Continue without secrets
- **WHEN** the passphrase is wrong and the operator chooses restore without important passwords
- **THEN** wipe-and-apply proceeds for non-secret slices and current e-mail/Wi‑Fi secrets are kept

### Requirement: Full restore STA failure uses SoftAP
After Full restore reboot, if Wi‑Fi MODE is STA and the join fails within the existing STA join window, the host SHALL switch to SoftAP recovery using the existing recovery-AP behavior while keeping the restored configuration.

#### Scenario: Bad STA after restore
- **WHEN** restored Wi‑Fi is STA to an unreachable network and the join window elapses
- **THEN** the host starts SoftAP recovery and does not roll back the restored config

### Requirement: History chart cursor hint readability and edge flip
On both the operator and simple-user history chart UIs, while the pointer is over the plot area, the cursor hint MUST show the sample time and the series value (or discrete state) with **readable separate lines** (at least time on one line and value/state on another; up to three lines if date and time are split). Hint text MUST NOT render as overlapping glyphs. The hint MUST stay fully inside the chart canvas wrap: if placing it on the preferred side of the cursor would clip against a wrap edge (especially the right edge), the UI MUST place the hint on the **opposite** side of the cursor, then clamp inside the wrap if still required. Operator and simple-user pages MUST stay synchronized for this behavior.

#### Scenario: Readable multiline cursor hint
- **WHEN** the operator moves the pointer over a numeric history series
- **THEN** the cursor hint shows time and value on separate lines without overlapping glyphs

#### Scenario: Flip hint away from right edge
- **WHEN** the pointer is near the right edge of the plot so a right-of-cursor hint would be clipped
- **THEN** the hint is shown to the left of the cursor and remains fully inside the chart wrap

#### Scenario: Simple-user matches operator
- **WHEN** the same historized binding is opened on the simple-user page
- **THEN** cursor hint line layout and edge-flip placement match the operator page

### Requirement: Full backup streams ZIP with bounded RAM buffer
When Maintenance Full backup downloads the ZIP, the host SHALL generate and send the archive using a fixed work buffer of **4 KiB to 8 KiB** and SHALL NOT keep the complete ZIP (all members plus central directory as one assembled blob) resident in RAM for the download. The downloaded ZIP MUST remain a valid store-method archive with the same members and operator options as today’s Full backup (settings, optional Wi‑Fi / secrets / history, scene bake JPEGs, manifest). Ordinary Export settings behavior SHALL remain unchanged. Full restore upload behavior is out of scope for this requirement.

#### Scenario: No whole-archive RAM buffer during download
- **WHEN** an admin runs Full backup with typical settings and optional history/bakes
- **THEN** the host does not allocate or retain a single buffer holding the finished ZIP for the HTTP response, and archive generation uses only a 4–8 KiB work/send buffer plus normal per-member source buffers

#### Scenario: Free RAM stays usable
- **WHEN** Full backup completes successfully
- **THEN** Status Free RAM is not left depressed by a retained whole-archive buffer (any temporary member-source buffers used during the stream are released after the response finishes or aborts)

#### Scenario: ZIP still restores
- **WHEN** the streamed Full backup ZIP is later used with Full restore
- **THEN** the host accepts the archive the same way as a previously built store-method Full backup ZIP

### Requirement: Camera Resolve/Test Free RAM stack cap
When Camera Resolve or Camera Test Snapshots runs on the dedicated `camOnvif` worker, the host SHALL size that worker’s FreeRTOS stack (Free RAM) to **16 KiB** when every relevant request URL is HTTP, and to **32 KiB** when any relevant URL is HTTPS. Relevant URLs are the request body’s `url`, `snapshotUrl`, `snapshotUrl1`, and `snapshotUrl2` fields. The host SHALL NOT use a 64 KiB stack for this worker.

#### Scenario: HTTP Resolve uses 16 KiB stack
- **WHEN** an admin runs Camera Resolve with only `http://` device URLs
- **THEN** the `camOnvif` worker is created with a 16 KiB stack

#### Scenario: HTTPS Test uses 32 KiB stack
- **WHEN** an admin runs Camera Test Snapshots with an `https://` snapshot URL
- **THEN** the `camOnvif` worker is created with a 32 KiB stack

### Requirement: Console product identity follows the signed-in surface
The gateway console MUST present the product as a Mini-HA router in the browser document title. The **base operator console** sidebar MUST show the short product label **Smart Home Router** in its top-left corner. The **simple-user page** MUST NOT show a product label in its toolbar or shell. The sign-in panel MAY keep a short product mark. Those labels MUST NOT use a Zigbee2MQTT-only or “z2m-gateway” product title. Technical defaults that are not brand chrome (Wi-Fi SoftAP/STA network name default `z2m-gateway`, MQTT base topic `z2m`, API path names) MAY stay unchanged.

#### Scenario: Document title is router-branded
- **WHEN** an operator opens the gateway console login or main shell
- **THEN** the browser document title names the product as Mini-HA router (not `z2m-gateway`)

#### Scenario: Base console shows the HA-router label
- **WHEN** an operator signs in to the base console
- **THEN** the sidebar top-left shows the label `Smart Home Router`

#### Scenario: Simple-user shell has no product label
- **WHEN** a simple user opens the control page
- **THEN** its toolbar and shell show no “Smart Home Router”, “Mini-HA router”, or “Atlas console” product label

### Requirement: Automation edit dialog uses a full-width stacked layout
The automation editor SHALL use the original full-screen dialog width and a single-column body. **Rule**, **When** (trigger), **If** (condition), and **Then** (actions) SHALL stack vertically; trigger and condition MUST NOT sit side by side in one row. Trigger fields SHALL use the original full field width so their content fits, without the Atlas text/select 520 px and number 10 rem caps inside this dialog. In the attached-parameters tables (e-mail action and camera snapshot), the **Channel** column SHALL be as narrow as its content allows and MUST NOT take an equal share of the table width. Adding or removing a row, moving an item, or clicking another re-rendering button MUST NOT scroll the editor body to the top.

#### Scenario: Trigger and condition stack
- **WHEN** the operator opens the automation edit dialog
- **THEN** the When block appears above the If block in one vertical column, each using the dialog width

#### Scenario: Trigger content fits
- **WHEN** the operator opens the When block in the automation editor
- **THEN** its lists, selects, and inputs use the full field width and their content is readable without truncation

#### Scenario: Channel column is narrow
- **WHEN** an attached-parameters table with a Channel column is shown in the editor
- **THEN** the Channel column is narrow and the remaining columns keep the space

#### Scenario: Add action keeps scroll position
- **WHEN** the operator scrolls down in the editor and clicks Add action
- **THEN** the editor stays at that scroll position instead of jumping to the top

### Requirement: Device register filters stay responsive
The Devices search field and the All / Online / Offline / Low battery filters SHALL apply without freezing the page. A query or filter that matches no device SHALL settle on an empty state and MUST NOT keep mutating the table. Typing in the search field SHALL update the visible rows without a full page reload and without blocking input.

#### Scenario: No matching device
- **WHEN** the operator types a query that matches no registered device
- **THEN** the table shows its empty state and the page stays responsive

#### Scenario: Low battery filter with no matches
- **WHEN** no registered device reports a battery at or below the low threshold and the operator selects Low battery
- **THEN** the table shows its empty state and the page stays responsive

#### Scenario: Typing stays responsive
- **WHEN** the operator types several characters quickly into the Devices search field
- **THEN** the table keeps up with the input and the browser does not freeze

### Requirement: Feedback plates stay readable
Success and failure plates (the inline `save-success` / `save-error` messages) SHALL remain visible long enough to read: at least 5 seconds after they are shown. A follow-up load, poll, or section refresh MUST NOT hide a plate before that time. Only a new action, an explicit dismissal, or the readable-time auto-hide MAY clear it. The auto-hide interval MUST NOT be shorter than 5 seconds.

#### Scenario: Hardware save stays visible
- **WHEN** the operator saves Hardware settings and the success plate is shown
- **THEN** the plate is still visible 5 seconds later even though the page reloaded the Hardware values

#### Scenario: Automation error survives the poll
- **WHEN** an automation action shows an error plate and the 1-second automation refresh runs
- **THEN** the error plate remains visible for at least 5 seconds

#### Scenario: Interconnect success is shown
- **WHEN** the operator saves Interconnection settings
- **THEN** the success plate appears after the settings reload and stays visible for at least 5 seconds

### Requirement: Read-only fields are visually distinct
Read-only and disabled inputs, selects, and textareas SHALL render with a muted background and muted text that is clearly different from enabled editable controls, including inside dialogs. Enabled fields MUST keep normal interactive colors. The distinction MUST apply on every console page that shares the stylesheet.

#### Scenario: Read-only device IEEE
- **WHEN** the operator opens the device parameter dialog and the IEEE field is read-only
- **THEN** that field's background and text differ from the editable Name field

#### Scenario: Enabled fields stay normal
- **WHEN** a field is enabled and editable
- **THEN** it does not use the muted read-only styling

### Requirement: Scene editor keeps Save and Cancel together
In the scene edit dialog footer, **Save** and **Cancel** SHALL be adjacent, with Cancel immediately after Save. **Delete** SHALL be visually separated from that pair and placed at the far end of the footer. Delete SHALL keep its confirmation dialog.

#### Scenario: Footer grouping
- **WHEN** the operator edits an existing scene
- **THEN** Save and Cancel are next to each other and Delete is separated from them at the end of the footer

#### Scenario: Delete still confirms
- **WHEN** the operator clicks Delete in the scene editor
- **THEN** the delete confirmation is shown before the scene is removed

### Requirement: Language preference lives in the account tab and a cookie
The signed-in operator console SHALL offer the RU/EN language switcher inside the account tab (the tab labeled with the signed-in user's name), and MUST NOT offer it in the top bar. The simple-user page SHALL offer the same switcher inside its signed-in user-name (account) tab and MUST NOT offer it in the console toolbar. The sign-in panel SHALL keep its language switcher. The selected language SHALL be stored in the browser cookie `miniha.lang` with path `/` and a lifetime of at least one year, and SHALL be read from that cookie on load on both console pages. `?lang=ru|en` SHALL still override the stored value for that load. A language change MUST apply without a reload and persist across reloads and new tabs.

#### Scenario: Switch from the account tab
- **WHEN** the operator opens the account tab and switches the language to RU
- **THEN** the console text changes immediately and the top bar has no language control

#### Scenario: Preference survives reload
- **WHEN** the operator selects RU and reloads the page or opens a new tab
- **THEN** the console loads in RU from the `miniha.lang` cookie

#### Scenario: Simple user shares the preference
- **WHEN** a simple user opens the control page after RU was selected on the operator console
- **THEN** the control page loads in RU and its account-tab switcher updates the same cookie

#### Scenario: Simple-user switcher is in the account tab
- **WHEN** a simple user opens the user-name tab
- **THEN** the language switcher is inside that tab and the console toolbar has no language control

### Requirement: Tables keep the original columns, names, and widths
Every console table SHALL keep exactly the columns, header text, and column sizing of the original pre-Atlas console, except the Devices Location/Battery changes above. Runtime code MUST NOT replace a table's header set with a different column list. A responsive or narrow-viewport layout MAY restack rows but MUST NOT hide a column that the original table showed.

#### Scenario: Devices keeps all original columns when narrow
- **WHEN** the operator opens Devices on a viewport narrower than 900 px
- **THEN** the table still exposes the original columns (restacked if needed) instead of hiding Type, Location, or RSSI

#### Scenario: Scene and console tables keep their headers
- **WHEN** the operator opens Scenes or Consoles
- **THEN** the headers are exactly Name/Bake and Console name/Active/Users

#### Scenario: No runtime header replacement
- **WHEN** the operator opens Automation after devices or automations refresh
- **THEN** the header stays the original seven-column set and is not swapped for a five-column Atlas header

### Requirement: Navigation rail can collapse to icons
The operator sidebar SHALL be 25% narrower than the pre-follow-up Atlas rail (174 px instead of 232 px). A compact toggle button at the **bottom-left of the rail, directly above and close to the account tab**, SHALL show `<` when the rail is expanded and `>` when it is collapsed. Collapsing SHALL hide every tab label and the product text, keep the tab icons enlarged by 30%, the product icon and the collapse toggle, and expanding SHALL restore the text and the original 174 px width. Every tab button SHALL carry a tooltip with its label, and the toggle SHALL carry a collapse/expand tooltip.

#### Scenario: Narrow the expanded rail
- **WHEN** an operator views the expanded sidebar
- **THEN** the rail is 174 px wide instead of 232 px and each tab shows its label and icon

#### Scenario: Collapse to icons
- **WHEN** the operator clicks the `<` toggle
- **THEN** the rail shrinks to icon-only width, the product icon remains, tab icons render 30% larger, the toggle shows `>`, and hovering a tab shows its label as a tooltip

#### Scenario: Toggle sits bottom-left above the account tab
- **WHEN** the operator views the rail
- **THEN** the toggle is left-aligned at the rail bottom with a small gap above the user-name tab, not adjacent to the System tab

#### Scenario: Expand again
- **WHEN** the operator clicks the `>` toggle
- **THEN** the labels and the 174 px width return and the toggle shows `<`

### Requirement: Destructive dialog actions stay away from Cancel
In every dialog footer that offers a destructive action (**Delete** or **Remove**), that action SHALL be the last control and SHALL be visually separated from the dismissal action so **Cancel** is never placed next to it. Destructive actions MUST keep their confirmation dialog. The scene editor, user, camera, automation, console, console-binding, console-spacer, device, and interconnect footers all follow this rule.

#### Scenario: Automation editor footer
- **WHEN** the operator opens the automation editor
- **THEN** Save and Cancel are adjacent and Delete is separated at the far end of the footer

#### Scenario: Binding and spacer editors
- **WHEN** the operator opens a console binding or empty-cell editor
- **THEN** Cancel follows Save and Remove is separated at the far end

#### Scenario: Confirmations put Cancel before Delete
- **WHEN** a delete confirmation dialog opens
- **THEN** Cancel is the first action and Delete is separated at the far end, and deletion still requires that confirmation

### Requirement: Account actions keep their content width
The **Sign out** control in the operator account tab and in the simple-user account tab SHALL use its content width and MUST NOT stretch to the full panel width.

#### Scenario: Sign out is not a full-width bar
- **WHEN** the operator or simple user opens the account tab
- **THEN** the Sign out button is narrower than its field and does not span the panel

### Requirement: Section headers match their tab names
Every main section's visible header SHALL match the sidebar tab label exactly. The **Place** tab MUST show the header **Place** (not Rooms), the **Security** tab MUST show **Security** (not Users), and the remaining sections keep their existing matching labels. The account panel header keeps the signed-in user name, matching the account tab.

#### Scenario: Place header
- **WHEN** the operator opens the Place tab
- **THEN** its section header reads `Place`

#### Scenario: Security header
- **WHEN** the operator opens the Security tab
- **THEN** its section header reads `Security`

### Requirement: Global search finds objects and functions
The top search SHALL be a global command palette, and its field SHALL be 40% wider than the pre-follow-up 260 px (364 px, capped at 40vw). The top bar SHALL NOT show an estate-health chip. As the operator types, it SHALL show matching **sections**, **functions** (Update, Log, Hardware, Date and Time, Internal database, Maintenance/backup, WiFi, MQTT, E-mail, ZigBee, and Add device/camera/automation/scene/console/user), and **objects**: devices, cameras, automations, scenes, consoles, and users. Matching MUST be token-based so a query such as `Camera Gard` finds the `Garden` camera. The first match SHALL be highlighted; Enter SHALL activate it and `ArrowUp`/`ArrowDown` SHALL move the highlight. Section matches navigate to that section; function matches navigate to the target section and sub-tab (for example Maintenance opens System → Maintenance); object matches navigate to the object's section and open its editor or row. The palette MUST NOT navigate to an unrelated section when a query matches an object. Activating a found object MUST NOT open an edit dialog: it SHALL open the parent section/card that contains the entity, scroll the entity's table row (or console widget/element) into view, and highlight it with the same three-blink highlight used by simple-user search. Console content found in a My home console SHALL open that console tab and highlight the target element; other console content SHALL open the Consoles section and highlight its parent console row.

#### Scenario: Find a camera by type and name
- **WHEN** the operator types `Camera Gard` and presses Enter
- **THEN** the palette lists the `Garden` camera, opens the Cameras section, scrolls its row into view, and highlights the row three times without opening the camera edit dialog

#### Scenario: Find a function
- **WHEN** the operator types `backup` and presses Enter
- **THEN** the palette lists Maintenance and opens System → Maintenance

#### Scenario: Arrow-key selection
- **WHEN** the palette shows several matches
- **THEN** ArrowDown/ArrowUp move the visible highlight and Enter activates the highlighted item

#### Scenario: Choosing a result closes the palette
- **WHEN** the operator activates any object, function, section or action from the palette
- **THEN** the palette closes and does not reopen while the operator lands on the target

#### Scenario: Found table entities are highlighted without opening editors
- **WHEN** the operator activates a found device, camera, automation, scene, console, or user from the palette
- **THEN** the parent section opens, its table scrolls to the found entity's row, the row blinks three times, and no edit dialog opens

#### Scenario: Found console content navigates to its parent
- **WHEN** the operator activates console content found in a My home console
- **THEN** the My home console tab opens, the widget or gauge scrolls into view, and it blinks three times; for console content in another console, the Consoles section opens and the parent console row is highlighted three times without opening the console editor

### Requirement: Delete and Remove actions use danger styling
Every visible-text **Delete** or **Remove** action button on operator and simple-user consoles — including editor footers, confirmation dialogs, and the shared confirm dialog when confirming Delete/Remove — MUST use the same red danger style as the automation editor Delete button (`btn-danger`: red text/border on surface, red filled hover, light and dark themes). Other confirmation actions keep primary styling. Icon-only recycle-bin buttons keep their existing chrome.

#### Scenario: All edit dialog footers use danger styling
- **WHEN** the operator opens the device, user, camera, automation, scene, console, console-binding, console-spacer, or paired-router dialog
- **THEN** its Delete or Remove button matches the automation editor Delete button's red danger styling

#### Scenario: Delete and Remove confirmations use danger styling
- **WHEN** a delete or remove confirmation dialog opens, including the shared confirm dialog for Delete or Remove
- **THEN** its confirm button uses the same red danger styling and Cancel remains first

#### Scenario: Non-destructive confirmations stay primary
- **WHEN** the shared confirm dialog shows Continue, Change role, or Import
- **THEN** its confirm button keeps primary styling and does not inherit a previous danger style

#### Scenario: Danger styling follows theme
- **WHEN** the console switches between light and dark themes
- **THEN** Delete and Remove buttons keep the matching red light or dark danger colors and hover fill

### Requirement: Status Web active connections opens a remote-IP dialog

On both operator and simple-user Status, clicking the **Web active connections** row SHALL open a dialog listing each active web connection's remote IP address, remote port, and connection kind/route (HTTP or WebSocket route such as devices, consoles, or interconnect). The dialog SHALL refresh while open, show an empty state when there are none, close on overlay pointer-down or Escape, and perform no settings writes.

#### Scenario: Operator opens web connections dialog

- **WHEN** an operator on Status clicks the **Web active connections** row while a browser at `192.168.4.20` has an open console WebSocket
- **THEN** a dialog opens listing that connection's remote IP `192.168.4.20` with its remote port and WebSocket route

#### Scenario: Simple-user page matches

- **WHEN** a simple user opens the account/Status tab and clicks **Web active connections**
- **THEN** the same remote-IP connection dialog opens with the same data as the operator page

#### Scenario: No active web connections

- **WHEN** the dialog is opened and the host reports zero active web connections
- **THEN** the dialog shows an empty-state message and no connection rows

#### Scenario: Dialog dismisses without writes

- **WHEN** the operator presses Escape or clicks the dimmed overlay outside the dialog
- **THEN** the dialog closes without changing settings and Status remains visible

#### Scenario: Multiple peers and routes are distinguishable

- **WHEN** web connections come from two different remote IP addresses and use both plain HTTP and a console WebSocket
- **THEN** the dialog lists both peers with their respective ports and connection kinds/routes

### Requirement: Web connection list endpoint is authenticated and additive

The host SHALL provide the active web connection details only to a signed-in console session and SHALL NOT change existing `/api/status` fields.

#### Scenario: Signed-out request rejected

- **WHEN** no valid console session requests the web connection details endpoint
- **THEN** the host rejects the request without returning remote connection details

#### Scenario: Existing status count remains

- **WHEN** a client reads `webActiveConnections` from `/api/status`
- **THEN** it still receives the same integer active-connection count as before this change

### Requirement: Simple-user console tabs use 20% smaller font

Simple-user console tab buttons (`.user-console-tabs .tab-btn`) SHALL use a font size 20% smaller than their current values: standard `0.75rem` (from `0.9375rem`) and Atlas `1.08rem` (from `1.35rem`). Operator-console tabs SHALL keep their existing font size, and simple-user tabs SHALL remain single-line and scrollable.

#### Scenario: Simple user standard theme tab size

- **WHEN** a simple user opens the control-console page in the standard theme
- **THEN** each simple-user tab label renders at `0.75rem` instead of `0.9375rem`

#### Scenario: Simple user Atlas theme tab size

- **WHEN** a simple user opens the control-console page in the Atlas UI theme
- **THEN** each simple-user tab label renders at `1.08rem` instead of `1.35rem`

#### Scenario: Operator tabs unchanged

- **WHEN** an operator opens the gateway console
- **THEN** operator tab labels keep their previous font size and layout

### Requirement: Simple-user bottom global search field
The simple-user control page MUST place a global search field at the bottom edge of the viewport across the full width, except in full screen mode where it MUST move between the console tab names and the console cards. The field MUST have no visible label and MUST show only a localized `Search` placeholder (`Search` / `Поиск`) plus non-visual accessibility text. It MUST use the smallest practical height and MUST NOT cover console content.

#### Scenario: Bottom full-width field
- **WHEN** a simple user signs in and the control page is visible
- **THEN** the search field spans the full page width at the bottom edge and shows only the localized `Search` placeholder with no visible label

#### Scenario: Full screen moves field between tabs and cards
- **WHEN** the simple user enters full screen mode
- **THEN** the search field is shown between the console tab strip and the console cards without covering content, and returns to the bottom edge after leaving full screen

#### Scenario: Minimal field height
- **WHEN** the bottom search field renders on the control page
- **THEN** its height is compact and uses minimal vertical space

#### Scenario: Placeholder follows language
- **WHEN** the simple user switches language between English and Russian
- **THEN** the field placeholder changes between `Search` and `Поиск` without a page reload

### Requirement: Simple-user search covers only assigned console content
Simple-user search MUST match only labels contained in active consoles assigned to the signed-in user. It MUST include console names, widget titles, device, automation, camera, and scene labels, spacer text, composite text, and binding titles, and MUST NOT match sections, functions, users, settings, or any device, scene, or camera not referenced by those assigned consoles. Matching MUST be case-insensitive and token-based across all labels of an item.

#### Scenario: Assigned console labels are found
- **WHEN** a simple user is assigned console `Kitchen` and types `Kitchen` or a device label shown in that console
- **THEN** the results include that console label or console-content item

#### Scenario: Unassigned console and gateway functions are excluded
- **WHEN** a simple user is assigned only `Kitchen` and searches for an unassigned console, a gateway function such as `Backup`, or a user name
- **THEN** no result is shown for that object

#### Scenario: Unreferenced devices, scenes, and cameras are excluded
- **WHEN** a device, scene, or camera exists in the gateway but is not referenced by any console assigned to the simple user
- **THEN** searching its name does not return it

#### Scenario: Token matching across labels
- **WHEN** a simple user types `Camera Gard` and an assigned console shows a Garden camera label
- **THEN** the results include that Garden camera console item

### Requirement: Simple-user search results popup
While the simple-user search has a query, a results popup MUST open above the bottom field; in full screen mode it MUST open below the field (between tabs and cards) instead. The popup MUST be limited to half the viewport height (`50vh`) with internal scrolling, and each result MUST show its matched label with console/kind context. With no matches it MUST show a localized no-match message.

#### Scenario: Popup height is capped
- **WHEN** a query matches many console items
- **THEN** the results popup occupies at most half the viewport height and scrolls internally

#### Scenario: Full screen popup opens below field
- **WHEN** the simple user is in full screen mode and types a search query
- **THEN** the results popup opens below the search field between tabs and cards

#### Scenario: No matches
- **WHEN** a query matches no item in the user's assigned consoles
- **THEN** the popup shows a localized no-match message

### Requirement: Simple-user search result navigation and keyboard
Selecting a result MUST close the popup, switch to its console tab, and scroll the matching widget, cell, binding, or gauge into view with three visible blinks of a single highlight frame (including gauge bindings; a gauge binding blinks on the gauge); console-name results MUST switch tabs and reset panel scroll. The first result MUST be highlighted; `ArrowUp`/`ArrowDown`, `Enter`, `Escape`, and outside click MUST work.

#### Scenario: Selecting a widget result opens the console and highlights it
- **WHEN** a simple user selects a widget, cell, or binding result from another console
- **THEN** the control page switches to that console tab, scrolls the target into view, and blinks its single highlight frame three times

#### Scenario: Selecting a console result opens the console
- **WHEN** a simple user selects a result for console `Hall`
- **THEN** the control page switches to the `Hall` tab

#### Scenario: Selecting a gauge result highlights the gauge
- **WHEN** a simple user selects a gauge binding result
- **THEN** the control page switches to that console tab, scrolls the gauge into view, and blinks the gauge's single highlight frame three times

#### Scenario: Keyboard and dismissal behavior
- **WHEN** results are shown and the user presses `ArrowDown` then `Enter`, or presses `Escape`, or clicks outside the popup
- **THEN** `ArrowDown` moves the highlight, `Enter` activates it, and `Escape` or an outside click closes the popup

### Requirement: Simple-user account tab Show search persists in a cookie
The simple-user account (user-name) tab MUST include a **Show search** (`Показать поиск`) checkbox option. Its value MUST be remembered per signed-in user in a browser cookie and MUST default to shown when no value exists. Unchecking MUST hide the bottom search field and close any open results popup; checking MUST show the field again. The stored choice MUST apply after reload and when that user signs in again, without writing server settings.

#### Scenario: Default visible
- **WHEN** a simple user with no stored choice opens the control page
- **THEN** the bottom search field is shown and the account-tab checkbox is checked

#### Scenario: Hiding search persists
- **WHEN** the simple user unchecks `Show search` in the account tab
- **THEN** the field and any open popup are hidden, and after reload the field stays hidden for that user

#### Scenario: Showing search persists
- **WHEN** the simple user checks `Show search` again
- **THEN** the bottom field returns and remains shown for that user after reload and the next sign-in

#### Scenario: Choice is per user
- **WHEN** user `alice` hides search and later user `bob` signs in on the same browser
- **THEN** `bob` sees the default shown state until `bob` changes the option

#### Scenario: Language switch translates option
- **WHEN** the simple user switches language while the account tab is open
- **THEN** the checkbox caption changes between `Show search` and `Показать поиск`

### Requirement: Maintenance reboot shows a reboot wait dialog
After the second Maintenance reboot confirmation is accepted and the reboot request is sent, the operator console SHALL show a blocking wait-for-reboot dialog with the same 120-second countdown, 5-second probe start, status, success/error result, and Close pattern as the firmware-update reboot wait. The dialog SHALL appear on both Main and Extender roles. Success SHALL require observing a new `X-Router-Boot-Id` from the router; responses with the old boot ID MUST NOT settle the dialog.

#### Scenario: Confirmed reboot opens wait dialog
- **WHEN** an admin confirms both Maintenance reboot prompts
- **THEN** the reboot wait dialog appears with the countdown and waiting status instead of only updating a hidden Update card

#### Scenario: Old boot answers keep dialog waiting
- **WHEN** the router still responds with the pre-reboot boot ID while saving its internal database before reset
- **THEN** the reboot wait dialog stays in the waiting state

#### Scenario: New boot settles dialog
- **WHEN** a polling response after the reboot carries a different `X-Router-Boot-Id`
- **THEN** the dialog shows the reboot success result with Close available

#### Scenario: Reboot wait timeout
- **WHEN** no response with a new boot ID arrives before the wait deadline expires
- **THEN** the dialog shows the wait timeout error with Close available

#### Scenario: Extender role keeps reboot wait
- **WHEN** an admin confirms Maintenance reboot on an Extender
- **THEN** the same reboot wait dialog is shown and confirmed by a new boot ID

### Requirement: Extender Status Network shows its sent and received packets
On an Extender, Status **Network** SHALL show that Extender’s own interconnect packets sent to and received from Main in the Extender packets sent / Extender packets received rows, on both operator and simple-user pages. Before any exchange they SHALL show 0 / 0. The Status Interconnection widget SHALL remain unchanged (queue, paired router labels, online dot, and version only).

#### Scenario: Extender shows own traffic
- **WHEN** an Extender has sent 12 exchanges to Main and received 20 exchanges from Main
- **THEN** Status Network shows Extender packets sent 12 and Extender packets received 20

#### Scenario: Extender before traffic
- **WHEN** an Extender is paired but has not exchanged packets with Main yet
- **THEN** Status Network shows Extender packets sent 0 and Extender packets received 0

#### Scenario: Interconnection widget restored
- **WHEN** Status is open on Main or Extender
- **THEN** the Interconnection widget shows only its original queue/router/online/version rows and no per-router sent/received counters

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

### Requirement: Interconnection section has Local and Cloud tabs
The Interconnection main section SHALL present **Local** and **Cloud** tabs. **Local** SHALL
be selected by default and SHALL contain the existing Interconnection content unchanged
(role/name/port, pairing, paired-router table/status). **Cloud** SHALL contain all cloud UI
(deployment, join, connection status, console URL/trust provisioning, unlink, onboarding).
Selecting a tab SHALL show its panel and hide the other without a full page reload.

#### Scenario: Default Local tab shows existing content
- **WHEN** an `isAdmin` opens Interconnection
- **THEN** the Local tab is active and shows the existing Interconnection settings and paired-router/Extender main content unchanged

#### Scenario: Cloud tab contains cloud UI
- **WHEN** an `isAdmin` selects the Cloud tab
- **THEN** the Cloud panel shows all cloud deploy/join/status/console-URL/trust/unlink UI while the Local panel is hidden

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
The Interconnection **Cloud** tab SHALL offer P4-only cloud-owner deployment fields (VPS
address, SSH port/user/auth, password or PEM key, portal hostname, router-console base
domain, and first global admin credentials for a clean VPS), explain that portal/console
DNS and CAA are managed externally, show the VPS host-key SHA-256 fingerprint for explicit
confirmation before authentication, and MUST NOT offer an arbitrary remote-command field.
SSH password/key inputs MUST open empty and use normal enabled input styling.

#### Scenario: Deployment form starts without secrets
- **WHEN** an admin opens Interconnection → Cloud tab before starting deployment
- **THEN** the SSH password/key inputs are empty and no credential value is prefilled or displayed

#### Scenario: Deployment form explains DNS/CAA prerequisite
- **WHEN** an admin views the deployment form
- **THEN** it explains that portal/console DNS records and console-domain CAA records must be configured outside the VPS and never asks for DNS provider credentials

#### Scenario: Fingerprint confirmation precedes provisioning
- **WHEN** the admin starts deployment and the host-key check returns a fingerprint
- **THEN** the UI shows the fingerprint and only continues provisioning after explicit confirmation

#### Scenario: No arbitrary remote command control
- **WHEN** an admin views the Cloud tab
- **THEN** no field or button allows entering or running arbitrary shell commands on the VPS and S3 shows cloud mode unsupported with no deployment form

### Requirement: Cloud tab deployment UI shows progress, cancel, and clearing
During deployment the Cloud tab SHALL show the current stage and a Cancel control. SSH
password/key inputs MUST be cleared on success, failure, or cancel and never echoed into
status or log text. After success the Cloud tab SHALL report the deployed portal/tunnel
endpoints and that the router is not yet attached to an account, with Join cloud available
for attachment.

#### Scenario: Progress and cancel are visible
- **WHEN** deployment is running
- **THEN** the Cloud tab shows the current stage and a Cancel control, and after cancel the SSH fields are empty

#### Scenario: Successful deployment shows ready cloud and clears fields
- **WHEN** deployment succeeds
- **THEN** the SSH fields are empty and the Cloud tab reports the cloud portal/tunnel endpoints as ready with Join cloud available rather than showing an implicit router connection

### Requirement: Cloud tab offers join-existing-cloud flow without VPS access
The Cloud tab SHALL offer a **Join cloud** flow where a router admin enters only the portal
URL and an account join code generated in the cloud portal; it MUST NOT ask for VPS SSH
credentials or expose cloud account/user/VPS management. It SHALL verify the portal TLS
certificate, confirm replacing an existing cloud connection before joining another cloud,
and clear the join code on success, failure, or cancellation.

#### Scenario: Join form asks only for portal URL and code
- **WHEN** an admin opens Join cloud in the Cloud tab
- **THEN** the UI asks for the portal URL and join code with no SSH username/password/key fields

#### Scenario: Join code clears after success or failure
- **WHEN** join succeeds, fails, or is cancelled
- **THEN** the join code input is empty and the code is not shown in status text or logs

#### Scenario: Replacing existing cloud asks for confirmation
- **WHEN** the router already has a cloud connection and the admin starts Join cloud
- **THEN** the UI warns that the existing cloud connection will be replaced and proceeds only after confirmation

#### Scenario: Join success shows console URL and trust
- **WHEN** Join cloud succeeds
- **THEN** the Cloud tab shows the new cloud endpoint, assigned router console URL, non-public trust fingerprint/download instructions, and connection state without exposing cloud management controls

### Requirement: Cloud tab provisioning UI shows progress, cancel, and clearing
During join provisioning the Cloud tab SHALL show the current stage, clear errors, and a
Cancel control. After success it SHALL show the new cloud endpoint, router identity, assigned
console hostname/URL, trust fingerprint/download instructions, and tunnel connection state.

#### Scenario: Join progress and cancel are visible
- **WHEN** Join cloud is running
- **THEN** the Cloud tab shows the current stage and a Cancel control, and after cancel the join code field is empty

### Requirement: Cloud tab unlink UI requires confirmation
After a cloud connection is configured, the Cloud tab SHALL offer **Unlink cloud**.
Choosing it SHALL show a confirmation dialog and remove the connection only after
confirmation, with the destructive action placed last and separated from Cancel. Unlinking
keeps the router's non-public trust root locally for future console trust.

#### Scenario: Unlink asks for confirmation
- **WHEN** the admin chooses Unlink cloud
- **THEN** a confirmation dialog appears and the connection is removed only after confirmation, with the destructive action separated from Cancel

### Requirement: Maintenance copy mentions cloud settings in export and restore
System → Maintenance SHALL state in the settings export hint and the restore confirmation
copy that cloud connection and non-public TLS trust settings (cloud endpoint, router id,
console hostname, enrollment secret, enable flag, optional outer TLS pin, and router trust
root/leaf certificate and private keys) are included, and that VPS SSH credentials and join
codes are never stored or exported.

#### Scenario: Export hint mentions cloud
- **WHEN** an `isAdmin` opens System → Maintenance
- **THEN** the settings export hint mentions that cloud connection and trust settings are included and SSH credentials/join codes are never included

#### Scenario: Restore confirmation mentions cloud
- **WHEN** an `isAdmin` confirms Restore settings
- **THEN** the confirmation dialog mentions that cloud connection/trust settings are replaced and the tunnel/console identity reconnect

### Requirement: Status Hardware group shows SPI Zigbee RX and SPI speeds

On both operator and simple-user Status, a **Hardware** group SHALL appear immediately after **WiFi** with three normal-font rows: **SPI Zigbee RX** (`spiZigbeePacketsRx` decimal), **SPI speed** (`spiSpeedHz` as kHz/MHz), and **Update speed** (`rfUpdateSpiSpeedHz` as kHz/MHz). Missing values SHALL show an em dash. Both pages SHALL match placement, labels, live updates, typography, and Russian translation; the CPU group SHALL NOT contain an SPI Zigbee RX row.

#### Scenario: Hardware group follows WiFi with three rows

- **WHEN** Status receives a payload with WiFi values, `spiZigbeePacketsRx` 42, `spiSpeedHz` 500000, and `rfUpdateSpiSpeedHz` 1000000
- **THEN** the **Hardware** group appears immediately after **WiFi** and shows **SPI Zigbee RX** 42, **SPI speed** 500 kHz, and **Update speed** 1 MHz

#### Scenario: Speed values use kHz and MHz formatting

- **WHEN** `spiSpeedHz` is 20000000 and `rfUpdateSpiSpeedHz` is 2000000
- **THEN** **SPI speed** shows 20 MHz and **Update speed** shows 2 MHz; 250000 shows 250 kHz

#### Scenario: Missing values show unavailable

- **WHEN** a status payload omits `spiZigbeePacketsRx`, `spiSpeedHz`, or `rfUpdateSpiSpeedHz`
- **THEN** the corresponding Hardware row displays an em dash

#### Scenario: CPU group has only CPU rows

- **WHEN** Status renders the CPU group
- **THEN** it shows Host CPU0 and Host CPU1 only, with no SPI Zigbee RX row

#### Scenario: Rows use normal status typography on both pages and themes

- **WHEN** Status is viewed on the operator page or the simple-user page in the default theme or the Atlas theme
- **THEN** Hardware row labels and values use the same font sizes as regular status rows

#### Scenario: Live status refresh updates Hardware rows

- **WHEN** a later status poll reports different `spiZigbeePacketsRx`, `spiSpeedHz`, or `rfUpdateSpiSpeedHz` values
- **THEN** the existing Hardware rows update in place without rebuilding the page

#### Scenario: Russian locale labels

- **WHEN** the console language is Russian
- **THEN** the group title is **Оборудование**, with rows **SPI Zigbee получено**, **Скорость SPI**, and **Скорость обновления**

### Requirement: Status card uses live /ws/status patches
The operator Status card and the simple-user account/Status card SHALL receive live status through the router-broadcast `/ws/status` WebSocket instead of periodic `GET /api/status` polling or client status requests. On connect or reconnect the host SHALL push an unsolicited full snapshot with the same top-level fields as gateway status; after that the host SHALL automatically broadcast only top-level fields whose values changed to all open `/ws/status` clients according to the configured minimum broadcast interval. Status SHALL merge each snapshot or patch into its last payload and update values in place without rebuilding the card.

#### Scenario: Opening Status opens the live socket
- **WHEN** an operator (including a base user) opens the Status section or a simple user opens the account/Status tab
- **THEN** the page opens `/ws/status`, sends no data request, and does not poll `GET /api/status` on a timer while the live socket is healthy

#### Scenario: Full snapshot on connect and reconnect
- **WHEN** a Status card connects or reconnects to `/ws/status`
- **THEN** the host pushes a full status snapshot as the first message without waiting for a client request, containing the current gateway status fields, and Status renders those values

#### Scenario: Subsequent messages contain only changed fields
- **WHEN** a status value changes after the snapshot and another status value does not change
- **THEN** the next `/ws/status` patch contains the changed top-level field and omits the unchanged field

#### Scenario: Host broadcasts changed fields to all open Status clients
- **WHEN** a status value changes while two browsers have `/ws/status` open
- **THEN** both clients receive the same changed-only broadcast patch

#### Scenario: Patch updates values in place
- **WHEN** the Status card receives a patch for heapFreeKb and psramFreeKb
- **THEN** only those displayed values update and the existing Status group structure and value nodes remain

#### Scenario: Updates arrive within the existing refresh cadence
- **WHEN** Status is open, **Status min interval broadcast (ms)** is N milliseconds, and status values change
- **THEN** changed-only patches are delivered no more often than every N milliseconds, coalescing changes inside the interval into the next broadcast; when nothing changed, no patch is required and WebSocket liveness continues

#### Scenario: Leaving Status closes the live socket
- **WHEN** the operator leaves the Status section or a simple user leaves the account/Status tab
- **THEN** the Status `/ws/status` socket is closed and no status feed request is made until that Status surface is opened again

#### Scenario: Disconnect keeps last good values and shows an error
- **WHEN** `/ws/status` disconnects or fails to deliver a snapshot
- **THEN** Status keeps the last good values, shows a status-unavailable indication, and reconnects; it does not render an all-em-dash empty status without an error indication

#### Scenario: Operator and simple-user Status behave the same
- **WHEN** an operator keeps Status open and a simple user keeps the account/Status tab open
- **THEN** both pages use the same `/ws/status` snapshot/patch broadcast behavior and update without a full page reload

### Requirement: Status generation and WebSocket sends are asynchronous and bounded
The host SHALL collect gateway status off the httpd worker task and queue `/ws/status` deliveries asynchronously with owned payloads, bounded per-client buffering, and fail-close for stalled or failed clients. A status build, slow Status client, or status send SHALL NOT block the httpd worker, other HTTP requests, or other WebSocket endpoints in exclusive mode.

#### Scenario: Status collection runs outside httpd
- **WHEN** the host updates the Status snapshot while the Status card is open
- **THEN** the status collection and diff work runs in a host-side task rather than inside an HTTP request handler

#### Scenario: Other requests stay responsive during status work
- **WHEN** a status snapshot or patch is being produced or sent
- **THEN** unrelated HTTP requests and existing WebSocket ping/pong handlers continue to be served without waiting for the status build

#### Scenario: Slow or dead Status client is closed
- **WHEN** a Status WebSocket client stops consuming frames long enough to hit the bounded send/queue limit
- **THEN** the host closes that client and removes it from the Status client list without blocking other Status clients or other WebSockets

#### Scenario: Bursts are coalesced
- **WHEN** several status fields change between broadcast intervals
- **THEN** the host coalesces them into one changed-only broadcast patch instead of queueing one unbounded frame per change

#### Scenario: Status updates do not corrupt concurrent WebSocket traffic
- **WHEN** Status patches are broadcast while device, console, or interconnect WebSocket traffic is active
- **THEN** frames arrive unmangled and connected clients remain connected

### Requirement: Status live updates do not modify historical storage
Producing and streaming Status updates SHALL treat historical storage as read-only. The change SHALL NOT modify the history slab, history PSRAM allocation or settings (`historyMaxSizeKiB`, `historyEntrySize`, retention), history snapshot files, or history persistence behavior.

#### Scenario: Status streaming leaves historical storage unchanged
- **WHEN** a Status card connects, receives snapshots and patches, and disconnects
- **THEN** the configured history slab size, history settings, history persistence, and stored history samples remain unchanged

### Requirement: Gateway status HTTP endpoints stay compatible
`GET /api/status` and `GET /api/gateway/status` SHALL remain available and return the same top-level JSON field set for existing external consumers. They SHALL serve the latest cached host status snapshot rather than rebuilding the full gateway status document inside the httpd request handler.

#### Scenario: Compatibility status request still works
- **WHEN** a client requests `GET /api/status` or `GET /api/gateway/status`
- **THEN** the response contains the same status field names and values as before this change

#### Scenario: Compatibility status request does not run the heavy builder on httpd
- **WHEN** a client requests `GET /api/status` while another request or WebSocket is active
- **THEN** the HTTP handler serves the cached snapshot instead of running the full status collection on the httpd worker task

### Requirement: Hardware sets Status minimum broadcast interval
System → Hardware SHALL show **Status min interval broadcast (ms)** immediately after **WS live broadcast rate limit (ms)** as an integer 100–10000 milliseconds (default 1000), editable only by `isAdmin` and hidden on Extender. GET/POST `/api/hardware` SHALL round-trip `statusBroadcastMinIntervalMs`; POST rejects values outside 100–10000 with 400, omitted values keep stored/default, and export/restore plus full backup/restore include it with restore clamping to 100–10000.

#### Scenario: Field appears after WS broadcast rate limit
- **WHEN** an admin opens System → Hardware
- **THEN** **Status min interval broadcast (ms)** appears immediately after **WS live broadcast rate limit (ms)** and shows the stored value (default 1000 if never saved)

#### Scenario: Save round-trips Status interval
- **WHEN** the admin sets **Status min interval broadcast (ms)** to 5000 and saves Hardware
- **THEN** GET `/api/hardware` returns `statusBroadcastMinIntervalMs` as 5000

#### Scenario: Out-of-range Status interval rejected on save
- **WHEN** POST `/api/hardware` sends `statusBroadcastMinIntervalMs` 99 or 10001
- **THEN** the host responds 400 and does not change the stored value

#### Scenario: Export and restore include Status interval
- **WHEN** an admin exports settings, then restores a file whose `hardware` contains `statusBroadcastMinIntervalMs` 90000
- **THEN** the export includes the setting and restore stores the clamped value 10000

#### Scenario: Full backup restore includes Status interval
- **WHEN** a full backup archive is restored and its `hardware` contains `statusBroadcastMinIntervalMs`
- **THEN** the restored host applies that value with the same clamp behavior as settings restore

#### Scenario: Extender Hardware hides Status interval
- **WHEN** network role is Extender and an admin opens System → Hardware
- **THEN** **Status min interval broadcast (ms)** is hidden with the other non-allow-list Hardware fields

### Requirement: Status collection runs only with subscribed clients
The host SHALL NOT collect or build gateway status for the Status service while no `/ws/status` client is subscribed; idle work is limited to checking the client table. When a client connects, normal status collection and snapshot/broadcast delivery resume on the host task.

#### Scenario: No subscribers means no status collection
- **WHEN** no `/ws/status` client is subscribed
- **THEN** the host skips status collection and build work on its status service tick, and `/api/status` compatibility returns only the latest cached snapshot (or its existing unavailable response if none exists)

#### Scenario: Connecting resumes collection
- **WHEN** a `/ws/status` client connects
- **THEN** status collection resumes on the host task and the client receives its unsolicited full snapshot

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

### Requirement: Cloud tab exposes router console URL and non-public trust provisioning
After a cloud connection exists, the Cloud tab SHALL display the assigned router console
URL, the router's non-public trust root and leaf certificates, its SHA-256 fingerprint, and
instructions/download for installing or verifying that trust on client browsers/devices.
The trust anchor MUST come from the router/local storage, NOT from the cloud portal, and the
UI SHALL state that client devices must trust the router root before using the cloud console
hostname.

#### Scenario: Trust provisioning details are visible
- **WHEN** an admin opens the Cloud tab for a configured router
- **THEN** the UI shows the console hostname/URL, non-public trust fingerprint, and download/install instructions for client trust

#### Scenario: Admin downloads trust anchor locally
- **WHEN** an admin downloads the router trust root/leaf certificate from the router UI
- **THEN** the bytes come from the router itself and the cloud portal is not used as the authoritative trust source

#### Scenario: No public signed certificate shown
- **WHEN** an admin views router TLS identity details
- **THEN** the UI identifies the router certificate as non-public/self-signed trust material, not a publicly signed CA certificate

### Requirement: Console UI remains router-served in cloud mode
Cloud console access SHALL load the router's own embedded operator and simple-user UI,
APIs, and WebSockets over the router HTTPS console hostname; the cloud MUST NOT serve
console UI assets or inject a cloud transport. Both pages SHALL work over HTTPS/WSS with
router-local login, and cloud-accessed camera cells SHALL use the unavailable-in-cloud state
per `onvif-cameras`; local LAN console mode remains unchanged.

#### Scenario: Operator page served by router
- **WHEN** a trusted browser opens the operator console through the router's cloud console hostname
- **THEN** the router serves its embedded operator UI and APIs over TLS with local login/RBAC and no cloud-served console assets

#### Scenario: Simple-user page served by router
- **WHEN** a simple user opens their assigned console through the router's cloud console hostname
- **THEN** the router serves its embedded simple-user UI and APIs over TLS and camera cells render unavailable in cloud context

#### Scenario: Local mode unchanged
- **WHEN** a LAN browser opens the router's local console
- **THEN** existing HTTP URLs, UI behavior, local login, and direct camera media remain unchanged

### Requirement: Add-device search dialog uses live search status
The Add-device dialog SHALL read live master-owned search state from `GET /api/devices/search/status` instead of polling `GET /api/status`. The status SHALL report whether the master search session or local join window is active, the active mode (`all` or `extenders`), and any start error; it SHALL NOT require or report Extender search state. The dialog SHALL fetch status immediately on open and after start or stop and poll it while the dialog is open.

#### Scenario: Stale status cache does not affect the dialog
- **WHEN** the Devices section is open with no `/ws/status` client and the operator starts or stops search
- **THEN** the Search controls update from the live search-status response rather than the cached gateway status snapshot

#### Scenario: Closed dialog ignores stale responses
- **WHEN** the search dialog is closed and a status poll or start response from an older request arrives later
- **THEN** the late response does not reopen polling, change controls, or make search appear active

#### Scenario: No Extender state required
- **WHEN** one or more paired Extenders do not receive or apply a search command
- **THEN** the master status endpoint still reports only the master-owned session and local join-window state, without per-Extender search state

### Requirement: Closing the search dialog sends stop last
Closing the search dialog by Close, Escape, or overlay dismissal SHALL stop the master search session and command Extenders to stop search. If a start request is still in flight when the dialog closes, the stop request SHALL be sent only after that start request completes so stop is the last server operation, and the late start completion SHALL NOT restore the search UI or polling.

#### Scenario: Close during start in flight
- **WHEN** the operator clicks Search and immediately closes the dialog before the start request completes
- **THEN** the stop request is sent after the start completes, the dialog stays closed, and the server search session ends inactive

#### Scenario: Close stops extenders
- **WHEN** the operator closes the Add-device dialog while Search on extenders is active
- **THEN** the host sends the existing `search_stop` exchange to every paired Extender (with only the bounded transport failure retry if an attempt fails) and closes the local join window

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
