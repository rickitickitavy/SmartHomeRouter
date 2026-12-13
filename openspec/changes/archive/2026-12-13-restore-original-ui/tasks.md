# Tasks

## 1. Shell and navigation

- [x] 1.1 Remove the Atlas Overview section: delete `#section-overview`, its sidebar button, the palette item and `overview` label, the `showMainSection("overview")` branch and `startOverview`/`stopOverview`/`loadOverview`/`renderOverview` wiring; verify `grep -n "overview" data/index.html` finds no live reference and the page still loads without console errors.
- [x] 1.2 Replace the grouped rail with a flat one in the original order (Place, Status, Network, Devices, Automation, Cameras, Scenes, Consoles, Security, Interconnection, System, account name), remove the `.atlas-rail-group` headings and the `#atlasMoreBtn` entry, and keep the MDI icons; verify the DOM order and that no group heading or More entry renders.
- [x] 1.3 Make Status the entry point: set the Status panel/button active in markup, change `enterSignedInConsole` to `showMainSection("status")`, and retarget the breadcrumb default and health chip from Overview to Status; verify an admin sign-in lands on Status with the Status breadcrumb and the health chip opens Status.
- [x] 1.4 Keep role visibility working after the reorder: verify a non-admin operator still hides Network/Automation/Cameras/Interconnection, an `editUsers` user sees Security, `editScenes` sees Scenes, and `editConsoles` sees Consoles.

## 2. Identity and language

- [x] 2.1 Remove the product brand label from the signed-in shell's top-left corner (`sidebar-title` on the operator page and the simple-user toolbar brand); verify both signed-in pages show no “Mini-HA”/“Atlas console” label while the sign-in panel keeps its mark.
- [x] 2.2 Move the operator language switcher into the account tab and remove `#atlasLangToggle` from the top bar; add the new control to `updateToggles()`, the `init()` binding list, and the `miniha:language` wiring; verify the account tab switches RU/EN, the top bar has no language control, and the login and simple-user switchers still work.
- [x] 2.3 Persist the language in the `miniha.lang` cookie (path `/`, at least one year) on both pages, read it on load ahead of `navigator.language`, migrate an existing `localStorage["miniha.lang"]` value once, and keep the `?lang=ru|en` override; verify the cookie is written, a reload and a new tab open in the chosen language, the simple-user page reads the same cookie, and `?lang` still overrides.

## 3. Status content

- [x] 3.1 Remove the Atlas status enhancement (summary strip, `<details class="status-diagnostics">` wrapper and its interval) so the static original Status groups render; verify Status shows General, Free memory, CPU, Internal database, SD card, File system and the second column starting with Devices, with no summary strip and no collapsed block on wide and narrow viewports.

## 4. Devices register

- [x] 4.1 Make `applyFilter()` idempotent (only add/remove the empty row when the state changes), ignore the observer records produced by the filter, and debounce the search input; verify a zero-match query and the Low battery filter with no matches settle on the empty state with no freeze, and fast typing stays responsive.
- [x] 4.2 Rename the static Devices header from Path to Location and stop rewriting `local`/`#N`; verify a direct device shows `local` and a routed device shows `#N`, and no Path/Direct/Via wording remains.
- [x] 4.3 Make the battery cell show `N%` when present and an empty string otherwise; verify a device with battery 67 shows `67%`, a mains/absent device shows an empty cell, and `N/A`/`Mains`/`—` no longer appear in Battery.

## 5. Automation list

- [x] 5.1 Remove the Atlas automation `render()`/header replacement so the legacy `renderAutomationTable` runs; verify the header is exactly Name, Active, Use timer, Timer default, Counting, Time left, Last performed, the name cell contains only the name, and no `Automation` header or summary appears.
- [x] 5.2 Restore row-click editing and content-width Active column; verify clicking a row outside the toggle opens the editor, clicking the Active toggle only toggles it, and at 1440 px the Active column fits its header and toggle instead of taking leftover width.

## 6. Automation editor

- [x] 6.1 Remove the Atlas `#automationEditDialog` width cap, two-column body grid and 520 px/10 rem input caps; verify the editor uses the full dialog width, When sits above If in one vertical column, and trigger selects/inputs show their content without truncation.
- [x] 6.2 Narrow the Channel column in the attached-parameters tables (e-mail action and camera snapshot) so it no longer takes an equal share; verify both tables render a narrow Channel column and the other columns keep the space.
- [x] 6.3 Fix the dialog focus trap: remove the childList re-focus, restrict `lastFocus` restoration to a `.dialog-overlay` becoming hidden, focus with `preventScroll`, and clear `lastFocus`; verify Add action and other re-rendering buttons keep the editor scroll position and closing a dialog does not jump a table or panel scroll position.

## 7. Feedback and read-only styling

- [x] 7.1 Stop loaders from hiding success plates (hardware, date/time, interconnect), show interconnect success after its reload, and stop the 1 s automation poll from clearing `automationsSaveError`; verify each save plate stays visible at least 5 seconds and the automation error survives a poll.
- [x] 7.2 Add the Atlas-scoped read-only/disabled rule after the Atlas control rule; verify computed background and text color differ from an editable field in the device and interconnect dialogs and enabled fields keep normal colors.

## 8. Scene editor footer

- [x] 8.1 Reorder the scene footer so Save and Cancel are adjacent and Delete is separated at the far end, and remove the Atlas `nth-last-child(2)` push/red rule; verify the footer grouping in edit mode and that Delete still asks for confirmation.

## 9. Table parity

- [x] 9.1 Remove the Atlas table typography/padding overrides and the responsive rules that hide Devices columns (Type, Location, RSSI) between 601–900 px; verify every table keeps its original header text and widths and Devices still exposes all seven columns at 800 px.
- [x] 9.2 Compare the rendered header sets of Devices, Automation, Scenes, Consoles, Cameras, Users, and Interconnection with the pre-Atlas reference (`git show master:data/index.html`); verify no runtime replacement or extra/missing header remains, except the Devices Location rename.

## 10. Place and Consoles rendering

- [x] 10.1 Remove the Atlas domain controls IIFE from both `data/index.html` and `data/user.html` (the gauge override and the `buildBindingRow`/`placeBuildDeviceRow` wrappers) so the legacy gauge/icon/row builders run; verify gauges render as arc/linear gauges with values, clicking a gauge opens history, configured icons show, and no `.domain-*` row remains.
- [x] 10.2 Remove the console-specific Atlas CSS (widget/row/list/grid, gauge, `.domain-*`, `.is-whole-home`, `:has()` three-column, editor-preview rules) so the base rules win; verify device rows have no top/bottom separator rules, a lone non-full-width widget stays at most 10 cm, a full-width widget spans the content width, and the editor preview has no injected Edit/Show title labels or extra column.
- [x] 10.3 Verify Place and the simple-user page render the same widget size and padding for the same layout at 360/800/1440 px, and composite cells plus scene gauge pins still fit and show their gauge/icon.

## 11. Integration verification

- [x] 11.1 Run `pio run -e esp32-p4-host` and `pio run -e esp32-s3-host`; verify both succeed and the embedded UI still builds within the image.
- [x] 11.2 Run the browser matrix (admin, non-admin operator, simple user; 360/800/1440 px) against `ui-notes.txt` items 0–22; verify every named surface and every note-scoped behavior, with no console errors.
- [x] 11.3 Run `openspec validate restore-original-ui` and `git diff --check`; verify the diff touches only `data/index.html`, `data/user.html`, `data/css/all.css`, `include/Defines.h` (build number), and the change artifacts, and that `include/Defines.h` reads `S3-5.0.154` / `P4-5.0.154`.

## Workflow follow-up

- Archive the change after review and verification.
- Confirm the archived delta specs no longer contain delta headers after syncing.

## 12. Follow-up refinements

- [x] 12.1 Restore the `HA-router` label in the base operator sidebar only; verified the simple-user shell still shows no product label.
- [x] 12.2 Audit every dialog footer with Delete or Remove, move the destructive action last and away from Cancel, and keep confirmations; verified the operator footers and the two-button confirmations.
- [x] 12.3 Move the language switcher into the signed-in user-name tab on both pages; verified no top-bar or simple-user toolbar switcher remains and the cookie updates from the account tab.
- [x] 12.4 Keep the Sign out button at content width in both account tabs; verified its width is narrower than its field/panel.
- [x] 12.5 Restore the original Status group order and column placement with no vertical gaps; verified the rendered group order and zero gaps between visible groups.
- [x] 12.6 Narrow the navigation rail by 25% and add the `<`/`>` collapse toggle with icon-only collapsed mode and per-tab tooltips; verified 174 px expanded, 64 px collapsed, restored width, and tooltips.

## 13. Second follow-up refinements

- [x] 13.1 Match every section header to its tab label, including Place (was Rooms) and Security (was Users); verified all section `h2` values.
- [x] 13.2 Match the simple-user full screen button height to the console tab height; verified both are 44 px.
- [x] 13.3 Turn the top search into a global command palette over sections, functions, devices, cameras, automations, scenes, consoles and users, with token matching, highlighted first match, arrow keys and Enter; verified `Camera Gard` finds Garden and opens Cameras, and `backup` opens System → Maintenance.
- [x] 13.4 Move the Network tab after Security; verified the rail order.
- [x] 13.5 Rename the base label to Smart Home Router; verified it is base-only.
- [x] 13.6 Move the collapse/expand toggle to the bottom immediately before the account tab; verified its DOM position and behavior.
- [x] 13.7 Restore a small 0.75 rem vertical gap between Status groups; verified 12 px between visible groups.
- [x] 13.8 Keep the product label icon in collapsed mode; verified the `::before` tile stays visible while the text hides.

## 14. Third follow-up refinements

- [x] 14.1 Left-align the collapse toggle directly above the account tab; verified left position and adjacent DOM order.
- [x] 14.2 Enlarge collapsed tab icons by 30% (17 px → 22 px); verified computed sizes in both modes.
- [x] 14.3 Close the search palette after activating a result and prevent it reopening via the restored focus; verified a device pick closes the palette, stays closed, and lands on Devices.

## 15. Fourth follow-up refinement

- [x] 15.1 Pin the collapse toggle at the bottom-left directly above the user-name tab (bottom group with 4 px gap); verified a 12 px visual gap to the account tab and a 463 px distance from System in both expanded and collapsed modes.

## 16. Fifth follow-up refinements

- [x] 16.1 Remove the “All online” estate-health chip and its health poll from the top plate; verified the top action row is search, theme and avatar only.
- [x] 16.2 Widen the search field by 40% (260 px → 364 px, `max-width: 40vw`); verified the rendered width is 364 px at 1200 px.
