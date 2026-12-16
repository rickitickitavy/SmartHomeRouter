# Tasks

## 1. Bottom search shell and layout

- [x] 1.1 Add the simple-user bottom search field and results popup markup inside `#userShell` in `data/user.html` (full-width field, no visible label, `type="search"`, localized `Search` placeholder and non-visual accessible name). Verify by inspecting the page: the field renders at the bottom edge using the placeholder only.
- [x] 1.2 Style the bottom field and popup in `data/css/all.css`: full viewport width, compact minimal height, enabled-input colors, fixed bottom placement, shell bottom padding so console content is not covered, popup anchored above the field with `max-height: 50vh` and internal scrolling. Verify in a browser at narrow and wide viewports that the field does not overlap console content and the popup never exceeds half the viewport height.
- [x] 1.3 Add view-mode search target attributes on simple-user console content (`data-console-widget-index` on widget cards/composite roots, `data-console-binding-index` on binding rows, `data-console-row-index`/`data-console-cell-index` on composite cells). Verify DOM queries resolve the expected element in vertical, grid, and composite widgets.

## 2. Search scope, matching, and navigation

- [x] 2.1 Implement the simple-user search index from `assignedConsoles` (`/api/consoles/mine`), device names from `registeredDeviceRows`, and camera/scene name lookups filtered to IDs referenced by assigned console cells. Include console names, widget titles, device/automation/camera/scene labels, spacer text, composite text, and binding titles; exclude unassigned consoles, unreferenced devices/scenes/cameras, users, settings, and gateway functions. Verify sample queries return only assigned-console labels.
- [x] 2.2 Implement case-insensitive token matching across all labels of an item. Verify `Camera Gard` matches a Garden camera item in an assigned console, and that multiple tokens must all match the same item.
- [x] 2.3 Implement the results popup rendering and interactions: matched label plus console/kind context, first-result highlight, `ArrowUp`/`ArrowDown`, `Enter`, selection, `Escape`, outside click, and localized `Nothing matches.` empty state. Verify keyboard, pointer, touch, and empty-query behavior in a browser.
- [x] 2.4 Implement result activation: close popup, switch to the result's console tab (leaving the account tab), scroll the widget/cell/binding target into view, and apply `.console-search-target` briefly; console-name results switch tabs and reset panel scroll. Verify navigation and highlight from another console tab, including when the account tab is active.

## 3. Account-tab option, cookie, and localization

- [x] 3.1 Add the `Show search` checkbox to the simple-user account tab in `fillUserAccountPanel` using the checkbox-square-only interaction pattern (caption not a label toggle). Verify checking/unchecking toggles the bottom field and closes an open popup.
- [x] 3.2 Implement per-user cookie storage for the show/search preference (URL-encoded signed-in user name, path `/`, SameSite=Lax, long lifetime), defaulting to shown when missing/invalid; apply the stored value on sign-in and reload, and hide the bar/popup on the login form. Verify default shown, hide/reload persistence, show persistence, and per-user isolation between two signed-in users.
- [x] 3.3 Add `DICT_RU` entries (`Search`/`Поиск`, `Show search`/`Показать поиск`, result-kind labels, no-match message as needed) and re-render search results on the language change event so placeholder, option caption, kinds, and empty state update without reload. Verify switching EN/RU updates all new search text.

## 4. Verification

- [x] 4.1 Confirm `include/Defines.h` has host versions `S3-5.1.06`/`P4-5.1.06` (propose bumped to `5.1.05`; apply bumps host build again per project rules) and slave version unchanged. Verify with grep.
- [x] 4.2 Run `node --check` on the inline script(s) extracted from `data/user.html` (or equivalent JS syntax check) and `git diff --check`; verify no syntax or whitespace errors.
- [x] 4.3 Run host builds `pio run -e esp32-s3-host -e esp32-p4-host`; verify both builds succeed with the updated embedded web assets.

## Workflow follow-up

- Sync specs, archive this change, and commit/push on a feature branch after implementation is verified and the human asks for it.
