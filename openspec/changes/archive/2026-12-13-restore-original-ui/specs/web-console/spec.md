# Spec Delta: web-console

## MODIFIED Requirements

### Requirement: Main navigation uses sidebar sections
The console MUST present main sections as a single flat left sidebar strip (horizontal folder strip on a narrow viewport) with no group headings and no extra “More” entry. The entries MUST appear in this order: **Place**, **Status**, **Devices**, **Automation**, **Cameras**, **Scenes**, **Consoles**, **Security**, **Network**, **Interconnection**, **System**, and the account tab. There MUST NOT be an **Overview** section. The account tab MUST be labeled with the signed-in user's name. Selecting a main section MUST show that section’s panel and hide the others without a full page reload, and after sign-in the operator console MUST open on **Status**. Role visibility is unchanged: Network, Automation, and Cameras are `isAdmin`, Security needs `editUsers`, Scenes needs `editScenes`, and Consoles needs `editConsoles`. Devices MUST show the registered-device table and add-device flow. Status MUST show the live summary without settings forms.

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
- **THEN** the entries read Place, Status, Devices, Automation, Cameras, Scenes, Consoles, Security, Network, Interconnection, System, account name, in that order, with no group headings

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

## REMOVED Requirements

### Requirement: Console presents Mini-HA router product identity
Replaced by **Console product identity is limited to the document title**.

### Requirement: Appearance follows Consoles in the sidebar
Superseded by the original flat navigation order in **Main navigation uses sidebar sections**.

## ADDED Requirements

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
The top search SHALL be a global command palette, and its field SHALL be 40% wider than the pre-follow-up 260 px (364 px, capped at 40vw). The top bar SHALL NOT show an estate-health chip. As the operator types, it SHALL show matching **sections**, **functions** (Update, Log, Hardware, Date and Time, Internal database, Maintenance/backup, WiFi, MQTT, E-mail, ZigBee, and Add device/camera/automation/scene/console/user), and **objects**: devices, cameras, automations, scenes, consoles, and users. Matching MUST be token-based so a query such as `Camera Gard` finds the `Garden` camera. The first match SHALL be highlighted; Enter SHALL activate it and `ArrowUp`/`ArrowDown` SHALL move the highlight. Section matches navigate to that section; function matches navigate to the target section and sub-tab (for example Maintenance opens System → Maintenance); object matches navigate to the object's section and open its editor or row. The palette MUST NOT navigate to an unrelated section when a query matches an object.

#### Scenario: Find a camera by type and name
- **WHEN** the operator types `Camera Gard` and presses Enter
- **THEN** the palette lists the `Garden` camera and opens the Cameras section for it

#### Scenario: Find a function
- **WHEN** the operator types `backup` and presses Enter
- **THEN** the palette lists Maintenance and opens System → Maintenance

#### Scenario: Arrow-key selection
- **WHEN** the palette shows several matches
- **THEN** ArrowDown/ArrowUp move the visible highlight and Enter activates the highlighted item

#### Scenario: Choosing a result closes the palette
- **WHEN** the operator activates any object, function, section or action from the palette
- **THEN** the palette closes and does not reopen while the operator lands on the target
