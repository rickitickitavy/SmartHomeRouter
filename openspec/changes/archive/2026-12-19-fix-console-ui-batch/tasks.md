# Tasks

## 1. History API boundary context

- [x] 1.1 Extend `HistoryStore::queryRecords` and typed `query*` wrappers with optional `before`/`after` context sample counts (default 0, clamp 0–64): counting pass for in-range/before/after records, output ordered as latest `actualBefore` immediate records before `from`, uniformly sampled in-range records within remaining budget, earliest `actualAfter` immediate records after `to`, total never exceeding `maxPoints`; verify with unit tests in `test/test_history_overflow/test_main.cpp`.
- [x] 1.2 Parse optional `before`/`after` query params in `GET /api/history` in `src/idf_host/HostProductApi.cpp` (and mirror in legacy `src/WebConsole.cpp`), pass them to the store, keep response shape and `maxPoints` 256 cap, and add native tests for immediate neighbors, exact `U` context, total cap, and absent/omitted context; verify `pio test -e native-history` passes.
- [x] 1.3 Add cases covering boundary timestamps (`from`/`to` inclusive in range, not duplicated as context) and tiny `maxPoints` keeping in-range budget; verify the native history test suite passes with no duplicate or out-of-order timestamps.

## 2. History chart dialog UI (both pages)

- [x] 2.1 Add the `15d` (`360` hours) preset button in `data/index.html` and `data/user.html` history dialogs and implement the measured fixed-total-width nine-column preset row in `data/css/all.css`/shared JS; verify in browser on both pages that the nine buttons plus eight gaps occupy the previous eight-button row total width, the dialog width does not grow, and clicking `15d` requests/activates the 360-hour range.
- [x] 2.2 Update history fetch in both pages to send `before`/`after` equal to 1 when smoothing is off or `U` (smooth samples field) when smoothing is on, track fetched context, and re-fetch (debounced for typed samples input) when smoothing is enabled or `U` grows beyond fetched context; verify smooth off requests `before=1&after=1`, smooth on `U=4` requests `before=4&after=4`, and increasing `U` triggers a new fetch.
- [x] 2.3 Update `drawHistoryChart` in both pages to smooth over the padded series, compute the numeric axis from visible values/interpolated boundaries, clip drawing to the plot rectangle so incoming/outgoing lines use boundary context, use the preceding sample's state for discrete leading segments, and keep tooltip series limited to visible points while missing boundary history is not fabricated; verify with browser checks for smooth off/on edge values, discrete leading band, and no-history-in-range message.
- [x] 2.4 Keep the duplicated history code behaviorally identical in `data/index.html` and `data/user.html`; verify both pages with the same sample series produce the same edge values and preset layout.

## 3. Console tab strips

- [x] 3.1 Add `overflow-y: hidden` (and ensure toolbar-scoped variants do not re-enable vertical scrolling) to the simple-user `.user-console-tabs` CSS in `data/css/all.css`; verify in browser that the simple-user tab strip shows no vertical scrollbar at desktop/narrow/fullscreen widths while horizontal scrolling still works and labels stay single-line.
- [x] 3.2 Capture and restore `tabsHost.scrollLeft` around `renderConsoleTabs()` and `refreshConsoleTabButtonsOnly()` in `data/user.html` and `renderPlaceConsoleTabs()` in `data/index.html` (synchronous + next animation frame, clamped, re-sync Place scroll arrows), and scroll the selected tab into view only when navigation/search switches console tabs; verify tab strip scroll stays unchanged on live card/device/automation updates and on tab selection, and Place arrows reflect restored scroll.
- [x] 3.3 Verify simple-user and operator Place tab strips during continuous live updates do not jump to the start in the browser, including with enough consoles to require horizontal overflow.

## 4. Global palette navigation and highlight

- [x] 4.1 Add stable row attributes in operator table renderers (`data-camera-id`, `data-automation-name`, `data-scene-id`, `data-console-id`, `data-user-name`; devices keep `data-ieee`) and a shared row reveal helper that waits for the section loader, clears a hiding Devices register filter/search if needed, scrolls the row into view, and applies a table-row three-blink highlight (`0.6s steps(1,end) 3`, removed after ~1900ms) in `data/index.html`/`data/css/all.css`; verify a device row hidden by the register filter becomes visible and blinks.
- [x] 4.2 Change `activatePaletteItem()` for device, camera, automation, scene, console, user, and console-content results to open the parent section/card, reveal and highlight the matching row/element, and never open edit dialogs; keep My home console content navigation/highlight and keep Add action/section/function behavior unchanged; verify in browser each object type opens its parent section, highlights three times, and opens no edit dialog.
- [x] 4.3 Verify console content in a non-place console opens Consoles and highlights its parent console row, and simple-user search still switches console tab, scrolls, and blinks three times unchanged.

## 5. Users table row click

- [x] 5.1 Attach the row click handler in `renderUserTable()` to open `openUserDialog(user)` and stop propagation on the user-name button so a click opens exactly one dialog; verify in browser clicking the Added, Roles, Blocked, Theme cells and the user name each open the right user's edit dialog once, with existing locked-admin behavior unchanged.

## 6. Integration and version checks

- [x] 6.1 Confirm `include/Defines.h` has host builds `S3-5.1.21` / `P4-5.1.21` and `FIRMWARE_VERSION_SLAVE` unchanged, then build both host environments (`pio run -e esp32-s3-host -e esp32-p4-host`); verify both builds succeed and no slave source or frozen OTA/SPI/SMTP paths changed.
- [x] 6.2 Run `openspec validate fix-console-ui-batch` and the native history tests; verify the change validates cleanly (or only pre-existing long-requirement warnings) and all tests pass.

## Workflow follow-up

- Archive the change after implementation and verification are complete.
