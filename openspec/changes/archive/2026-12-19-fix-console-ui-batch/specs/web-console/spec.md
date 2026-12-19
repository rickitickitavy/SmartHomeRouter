# Spec Delta

## ADDED Requirements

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

### Requirement: Users table row click opens edit dialog
In the operator Security section, clicking anywhere on a user row SHALL open that user's edit dialog, not only when clicking the user name. Each click SHALL open the dialog once (no double open when the user name control is clicked), and existing edit-permission and locked-admin rules SHALL apply unchanged.

#### Scenario: Clicking a non-name cell opens edit dialog
- **WHEN** an operator clicks the Added, Roles, Blocked, or Theme cell of a user row
- **THEN** the edit dialog opens for that user

#### Scenario: Clicking the user name opens one dialog
- **WHEN** an operator clicks a user's name in the users table
- **THEN** the edit dialog opens once for that user

## MODIFIED Requirements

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
