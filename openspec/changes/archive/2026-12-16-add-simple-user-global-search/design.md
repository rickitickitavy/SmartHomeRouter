# Design

## Context

The simple-user control page is served from `data/user.html`, styled by shared `data/css/all.css`, and renders only the active consoles assigned to the signed-in user from `GET /api/consoles/mine` (`assignedConsoles`). The page already keeps device display names in `registeredDeviceRows` from `GET /api/devices` and renders console widgets through `renderConsoleGrid`, `buildWidgetCard`, `buildCompositeBody`, and `buildBindingRow`.

The operator console has a top command palette that searches console content through `/api/consoles/search`, but that endpoint requires `isAdmin`/`editConsoles` and returns all consoles, so the simple-user page must not call it. The simple-user page also has its own account tab (`fillUserAccountPanel`) and an existing i18n dictionary (`DICT_RU`) that translates static text and `placeholder`, `title`, and `aria-label` attributes. The `.console-search-target` highlight style already exists in `all.css` for search navigation.

## Goals / Non-Goals

**Goals:**
- Provide a bottom, full-width, minimal-height, unlabeled search field on the simple-user page with a localized placeholder.
- Search only labels derived from the signed-in user's assigned active console layouts, with token-based matching across an item's labels.
- Present a results popup capped at half the viewport height and navigate to the matching console tab/target with the existing highlight style.
- Persist a per-user show/hide preference in a browser cookie, with the account-tab checkbox reflecting and changing it.

**Non-Goals:**
- No changes to the operator console top palette or its `/api/consoles/search` flow.
- No new host HTTP API, no server-side preference store, and no settings export/restore changes.
- No search over live values, device status text, gateway functions, settings, users, or objects not referenced by assigned consoles.
- No slave firmware changes.

## Decisions

### Search data source and scope
The search index is built client-side from:
- `assignedConsoles` (already returned by `/api/consoles/mine`, which only includes active consoles assigned to the signed-in user): console names, widget titles, widget/binding labels, spacer text (binding `spacer`/`text` or `title`), composite text cells, device/automation bindings, and camera/scene cell references.
- `registeredDeviceRows` from `/api/devices` for device display names resolved from binding IEEE addresses.
- Camera and scene name lookups from the existing signed-in read endpoints `/api/cameras` and `/api/scenes`, loaded lazily for the search popup and filtered to IDs referenced by assigned console cells. No other objects from those lists become results.

Items mirror the operator palette model and target descriptors:
- console name -> console tab, no scroll target;
- widget title -> `{ widgetIndex }`;
- grid binding -> `{ widgetIndex, bindingIndex }`;
- composite cell -> `{ widgetIndex, rowIndex, cellIndex }`;
- spacer text/composite text -> their widget/cell target.

An item's searchable haystack combines its label, console name, kind, and aliases (device/scene/camera names and IDs, binding/automation names). Queries are lowercased and split on whitespace; every token must match a substring of the haystack. When the query is empty the results popup stays closed. The index is rebuilt from the current loaded data when the query changes or when console/device data refreshes, avoiding stale results after live console reloads.

Alternative considered: add a simple-user branch to `/api/consoles/search`. Rejected because the user scope is already satisfied by `/api/consoles/mine`; adding server filtering would add API surface and firmware code for no benefit.

### Navigation and highlight hooks
In view mode, the simple-user widget DOM must expose stable data attributes matching the operator Place conventions:
- widget card / composite root: `data-console-widget-index`;
- binding row: `data-console-binding-index`;
- composite cell: `data-console-row-index` and `data-console-cell-index`.

Selecting a result closes the popup, calls `selectConsoleTab(consoleIndex)` (which also leaves the account tab), waits for the console panel to render, resolves the target element by those attributes, calls `scrollIntoView({ block: "center", inline: "nearest" })`, and applies `.console-search-target` for ~3.5 s. Console-name results select the tab and reset the panel scroll to the top. Non-widget targets that cannot be rendered still switch to the correct console tab.

### Layout and popup behavior
A `#userSearchBar` wrapper is added inside `#userShell` after `#consolePanels`, so it disappears with the shell on logout and participates in session visibility. CSS fixes it to the bottom edge (`position: fixed; left: 0; right: 0; bottom: 0; width: 100%`), with no horizontal padding so the input is full viewport width. The input has no visible label, uses `type="search"`, `placeholder="Search"`, and an accessible `aria-label="Search"`, and uses compact height/padding (about 2 rem) with standard enabled-input colors.

When visible, the shell gets bottom padding equal to the search bar height so console panels are not covered. The results popup is anchored directly above the field (`position: fixed; left: 0; right: 0; bottom: <field height>; max-height: 50vh; overflow-y: auto`). The popup contains a scrollable list of result buttons; it shows a localized `Nothing matches.` message when there are no results. The first result is highlighted; `ArrowUp`/`ArrowDown` move the highlight, `Enter` activates it, and `Escape`, outside pointer-down, result selection, or hiding search closes it. Query input re-renders results. The existing mutation observer handles placeholder translation; dynamic result strings re-render on `miniha:language` so kind/context labels use the current language.

### Per-user show/hide cookie
The account tab (`fillUserAccountPanel`) gains a `.field-check` row with a checkbox and caption `Show search` before the Theme field (checkbox square toggles only; caption is not a label binding). The value is stored per signed-in user in a cookie named from the URL-encoded user name, e.g. `miniha.search.show.<encodeURIComponent(userName)>`, with value `1`/`0`, `path=/`, `SameSite=Lax`, and a one-year lifetime. A missing or unreadable cookie means shown (`1`). State is read in `enterUserConsole`/account-tab render and applied immediately; changing the checkbox writes the cookie and toggles the field/popup. `showLoginForm` hides the bar/popup. No server API or user-record write is involved, so settings export/restore is unchanged.

### Localization
Add `DICT_RU` entries for `Search` -> `Поиск`, `Show search` -> `Показать поиск`, and the result-kind labels used by the simple-user results, and reuse the existing `Nothing matches.` -> `Ничего не найдено.` entry. The language switcher event updates results and the placeholder without reload.

## Risks / Trade-offs

- **Layout impact on consoles**: fixed bottom bar can cover panels if shell padding is not adjusted -> toggle a shell class with bottom padding equal to the bar height, and keep the popup separate above the field.
- **Large layouts**: building items from full console layouts on input could be noticeable with many widgets -> index only labels (not DOM) and rebuild on data changes; cap rendering cost by simple token filtering and scrollable popup.
- **Live console refresh**: assigned console layouts can reload via WebSocket -> rebuild from `assignedConsoles` on each input or reload; preserve the query text and close popup if the field is hidden.
- **DOM target drift**: simple-user rendering currently lacks operator `data-console-*` attributes on view widgets -> add the same attributes in view mode and verify grid, vertical, and composite targets.
- **Per-user cookie encoding**: user names may contain characters needing encoding -> URL-encode the name in the cookie key/value and default invalid/missing values to shown.

## Migration Plan

No data migration. Deploying the host firmware replaces the embedded simple-user page and shared stylesheet; existing browsers have no cookie and start with search shown. Hiding search writes only the new client cookie and does not touch gateway settings.
