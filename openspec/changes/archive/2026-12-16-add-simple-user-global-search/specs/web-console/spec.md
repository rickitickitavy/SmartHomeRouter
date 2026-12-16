# Spec Delta

## ADDED Requirements

### Requirement: Simple-user bottom global search field
The simple-user control page MUST place a global search field at the bottom edge of the viewport across the full width. The field MUST have no visible label and MUST show only a localized `Search` placeholder (`Search` / `Поиск`) plus non-visual accessibility text. It MUST use the smallest practical height and MUST NOT cover console content.

#### Scenario: Bottom full-width field
- **WHEN** a simple user signs in and the control page is visible
- **THEN** the search field spans the full page width at the bottom edge and shows only the localized `Search` placeholder with no visible label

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
While the simple-user search has a query, a results popup MUST open above the bottom field. The popup MUST be limited to half the viewport height (`50vh`) with internal scrolling, and each result MUST show its matched label with console/kind context. With no matches it MUST show a localized no-match message.

#### Scenario: Popup height is capped
- **WHEN** a query matches many console items
- **THEN** the results popup occupies at most half the viewport height and scrolls internally

#### Scenario: No matches
- **WHEN** a query matches no item in the user's assigned consoles
- **THEN** the popup shows a localized no-match message

### Requirement: Simple-user search result navigation and keyboard
Selecting a result MUST close the popup, switch to its console tab, and scroll the matching widget, cell, or binding into view with a brief highlight; console-name results MUST switch tabs and reset panel scroll. The first result MUST be highlighted; `ArrowUp`/`ArrowDown`, `Enter`, `Escape`, and outside click MUST work.

#### Scenario: Selecting a widget result opens the console and highlights it
- **WHEN** a simple user selects a widget, cell, or binding result from another console
- **THEN** the control page switches to that console tab, scrolls the target into view, and briefly highlights it

#### Scenario: Selecting a console result opens the console
- **WHEN** a simple user selects a result for console `Hall`
- **THEN** the control page switches to the `Hall` tab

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
