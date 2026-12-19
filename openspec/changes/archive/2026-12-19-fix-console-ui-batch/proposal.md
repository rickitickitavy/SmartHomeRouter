# Proposal

## Why

Six small console/UI defects make routine operation feel broken: a stray vertical scrollbar appears on the simple-user tab strip, live card updates jump the tab strip back to its start, the history dialog lacks a 15-day range and its edge values are wrong because samples outside the visible range are missing, global search opens edit dialogs instead of taking the operator to the found entity, and clicking a user row outside the name does nothing. Fixing them together keeps the operator console (`data/index.html`) and simple-user console (`data/user.html`) consistent.

## What Changes

1. **No vertical scrollbar on the simple-user tab strip.** Remove the vertical scrollbar chrome from the console tab row in `data/user.html` while keeping tabs single-line and horizontally scrollable; the operator Place tab strip keeps its existing no-scrollbar behavior.
2. **Keep tab strip scroll position on updates.** When a console card refreshes (live values, status, console switch/reload), the simple-user tab strip and the operator My home/Place tab strip preserve their horizontal scroll position instead of resetting to the start. This applies to both full tab re-renders and the simple-user tab-button-only refresh path.
3. **15-day history preset without widening the preset row.** Add a `15d` (`360` hour) interval button in the history chart dialog on both pages. The nine preset buttons and the eight gaps between them must occupy the same total width as the previous eight buttons and seven gaps, so the dialog width/layout does not grow.
4. **History chart boundary context values.** History fetching and chart rendering must include at least one stored sample before the visible chart range and at least one after it so incoming/outgoing lines are drawn correctly. When smoothing is enabled, fetch as many samples before and after the range as the smooth window field value `U` (exactly `U` on each side, matching the existing `N = 2U + 1` Gaussian window; edge truncation applies only when the store has fewer samples). The host history query API gains bounded before/after context sample counts, included within the existing 256-point response limit. Smoothing uses the padded series so the first and last visible values are computed with a full window; chart drawing clips to the visible range.
5. **Global search navigates and highlights instead of opening edit dialogs.** Activating a found object in the operator global command palette (device, camera, automation, scene, console, user, or console content) must not open that object's edit dialog. It must open the parent section/card that contains the entity, scroll the entity's row in its table (or widget/element in its parent console card) into view, and highlight it with the same three-blink highlight used by simple-user search. Console widgets found in a My home console keep opening that console tab and highlighting the target; other console content opens the Consoles section and highlights the parent console row. Action entries (Add …) and sections/functions keep their existing behavior.
6. **Users table row click opens the edit dialog.** In Security → Users, clicking anywhere on a user row (not only the user name) opens that user's edit dialog once; the user name control remains usable without double-opening.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `web-console`: add/update console requirements for (1) simple-user tab strip having no vertical scrollbar, (2) preserving tab strip horizontal scroll on card/live updates on both pages, (3) history dialog `15d` preset preserving total preset-row width, (4) history chart edge context/smoothing behavior on both pages, (5) global palette object activation navigating to the parent card/table row and three-blink highlighting without opening edit dialogs, and (6) users table row click opening the edit dialog.
- `historical-data`: extend the history query API requirement with optional bounded before/after context sample counts around the requested range, counted within the existing 256-point cap and ordered with the range samples.

## Impact

- Console assets (shared by P4 and S3 hosts, no slave change): `data/index.html`, `data/user.html`, `data/css/all.css`.
  - Tabs: simple-user tab strip CSS (`overflow-y: hidden` / no vertical scrollbar), scroll preservation in `renderConsoleTabs()` / `refreshConsoleTabButtonsOnly()` and operator `renderPlaceConsoleTabs()`.
  - History: `15d` preset button in both markup copies and preset-row layout CSS; padded payload handling, edge clipping, and re-fetch when smoothing window context grows in both chart implementations.
  - Search: palette `activatePaletteItem()` navigation for object matches, row identifiers/scroll/highlight helper in operator tables, shared three-blink highlight styling.
  - Users: `renderUserTable()` row click handler.
- Host firmware (`src/HistoryStore.cpp`, `include/HistoryStore.h`, `src/idf_host/HostProductApi.cpp`, and legacy parity in `src/WebConsole.cpp` if kept in sync): `/api/history` accepts optional `before` and `after` context counts (clamped to the chart's supported maximum, default 0 for old clients), returns up to that many immediate neighboring raw samples outside `[from, to]` plus in-range samples, total at most `maxPoints` (<= 256), ordered by time. Native history tests cover context selection and the cap.
- Firmware version: bump host build in `include/Defines.h` during propose (`S3-5.1.19` → `S3-5.1.20`, `P4-5.1.19` → `P4-5.1.20`) and again during apply (`S3-5.1.21` / `P4-5.1.21`); `FIRMWARE_VERSION_SLAVE` unchanged.
- No persistent settings/export schema changes, no firmware update/OTA/SPI/SMTP paths touched.
