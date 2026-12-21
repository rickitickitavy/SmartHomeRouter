# Design

## Context

See `proposal.md` for motivation and the delta specs for requirements. Current tree facts that shape the approach:

- **Simple-user tab strip:** `data/user.html` renders `#consoleTabs` as `.tabs.user-console-tabs` inside `.user-console-tab-chrome`, with the account tab appended. `data/css/all.css` gives `.user-console-tabs` `overflow-x: auto; flex-wrap: nowrap` but no `overflow-y`/scrollbar suppression; `overflow-x: auto` makes the other axis `auto`, and the 44px tab buttons/margins overflow the strip by a few pixels, producing the vertical scrollbar in the screenshot. The operator Place strip already hides scrollbar chrome (`.place-console-tab-chrome > .tabs`: `overflow-y: hidden; scrollbar-width: none; ::-webkit-scrollbar display:none`).
- **Tab rebuilds:** `renderConsoleTabs()` and `refreshConsoleTabButtonsOnly()` in `data/user.html`, and `renderPlaceConsoleTabs()` in `data/index.html`, clear `tabsHost.innerHTML` and recreate buttons, resetting `scrollLeft` to 0. They are called by live refreshes (`refreshConsoleControls()`, `refreshPlaceConsolesIfActive()`) after card/device/automation updates, and by tab switches.
- **History dialog:** Both pages have duplicate history markup and JS. Presets are `1h, 2h, 4h, 6h, 12h, 24h, 2d, 7d` in `.history-chart-presets` (`display:flex; gap:.3rem; overflow-x:auto`; buttons `flex: 0 0 auto; padding: .3rem .55rem; font-size: .75rem`). The dialog is `#historyChartOverlay .dialog-panel { width: min(52rem, 100%) }`.
- **History query/rendering:** Frontend calls `/api/history?...&from=&to=&maxPoints=256` with exactly the visible range. `HistoryStore::queryRecords` counts and uniformly samples only records in `[from, to]`; `HostProductApi.cpp` (and legacy `WebConsole.cpp`) parse `from/to/maxPoints` only. `drawHistoryChart` smooths the in-range array with a Gaussian window of `±U` samples (`N = 2U + 1`), so first/last visible smoothed values are truncated, and the line starts/ends at the first/last in-range sample rather than crossing chart boundaries from neighboring samples. Discrete bands label the leading segment `[t0, first]` with the first in-range sample's state rather than the preceding sample's state.
- **Global palette:** `activatePaletteItem()` in `data/index.html` opens edit dialogs for devices (via `row.click()`), cameras, automations, scenes, consoles, and users; console content in a My home console already calls `placeNavigateToConsoleElement()` which highlights with `.console-search-target` (CSS `0.6s steps(1,end) 3`, removed after 1900ms). Table row builders do not all carry stable ids (`data-ieee` exists for devices; others match by nothing).
- **Users table:** `renderUserTable()` attaches the click handler only to the `.atlas-user-name` button inside the first cell; the `<tr>` has no handler.
- **History tests:** `test/test_history_overflow/test_main.cpp` runs under `pio test -e native-history` (`test_filter = test_history_overflow`).

## Goals / Non-Goals

**Goals:**

- Remove vertical scrollbar from the simple-user tabs row while keeping single-line horizontal scrolling.
- Preserve tab strip horizontal scroll through all rebuilds/updates on both pages.
- Add a `15d` history preset while keeping the preset row's total width identical to the previous eight-button row.
- Return and use bounded boundary context samples (1 each side normally, `U` each side when smoothing with samples `U`) so chart edges and smoothing are correct on both pages.
- Global palette object activation navigates to the parent section/card, scrolls to the table row/console element, and blinks the highlight three times without opening edit dialogs.
- Clicking any user table row opens that user's edit dialog once.

**Non-Goals:**

- No changes to history retention/storage/snapshot formats, deadband, or DSP algorithms other than edge context handling.
- No changes to slave firmware, SPI/interconnect, firmware upload/OTA, SMTP, or persisted settings/export schema.
- No generic table-row navigation or highlight behavior outside operator palette results (row clicks keep their existing purpose, including opening editors where already specified).
- No change to simple-user search behavior (it already navigates, scrolls, and blinks three times), and no change to palette Add action entries or section/function navigation.

## Decisions

### 1. Simple-user tab strip: hide vertical overflow only
- Add `overflow-y: hidden` to `.user-console-tabs` (and ensure its toolbar-scoped variants do not re-enable vertical scrolling). Keep `overflow-x: auto`, `flex-wrap: nowrap`, and single-line button labels so narrow viewports still scroll horizontally. The operator Place strip keeps its existing `overflow-y: hidden` and hidden scrollbar chrome.
- Alternative considered: hide all scrollbar chrome on the simple-user strip; rejected because the simple-user strip has no arrow controls and horizontal scrolling must remain discoverable/usable.

### 2. Preserve tab strip scrollLeft across rebuilds
- In both `renderConsoleTabs()` / `refreshConsoleTabButtonsOnly()` (simple user) and `renderPlaceConsoleTabs()` (operator Place), read `tabsHost.scrollLeft` before clearing, rebuild buttons as today, then restore the saved value after appending (synchronously and again on the next animation frame so layout/font settling does not reset it; clamp to the new `scrollWidth - clientWidth`). For Place, call `syncPlaceConsoleTabsScrollButtons()` after restoring (and in the existing rAF) so `<`/`>` reflect the restored position.
- Do not rebuild tab buttons unnecessarily for active-state-only changes; preserving scroll around rebuilds covers both refresh paths (`refreshConsoleControls` and `refreshPlaceConsolesIfActive`).
- When navigation intentionally selects a console tab (simple-user search result, operator palette/Place navigation), also scroll the selected tab button into view (`scrollIntoView({ inline: "nearest", block: "nearest" })`) so preserving the old scroll does not leave a newly selected tab off-screen. Ordinary card updates keep the current scroll even if the active tab is off-screen.
- Alternative considered: keep DOM nodes and only update classes/labels; preserves scroll naturally but requires refactoring three renderers and risks stale tab labels when console list changes. Scroll capture/restore is smaller and covers all callers.

### 3. History 15-day preset with unchanged total preset-row width
- Add a ninth preset button (`data-history-hours="360"`, label `15d`, `setHistoryChartPreset(360)`) to the dialog markup on both pages (after `7d`).
- Preserve the pre-change row width by measuring it once at runtime on first dialog display (works across fonts/locales/viewport): with the overlay visible, temporarily hide the `15d` button, measure the natural flex row width `W` of the original eight buttons plus seven gaps (clamped by `max-width: 100%`), then show `15d` and switch `.history-chart-presets` to a fixed-width 9-column grid (`grid-template-columns: repeat(9, minmax(0, 1fr))`, same total `width: W px`, existing gap or slightly reduced gap if needed, buttons centered with compact horizontal padding). Sum of nine button widths plus eight gaps therefore equals `W`, the previous eight-button plus seven-gap total; the dialog width and toolbar wrap behavior stay unchanged. Keep `max-width: 100%` and `overflow-x: auto` for extreme narrow viewports, and store a fallback class if measurement yields 0.
- Alternative considered: just add the button with existing padding/gap (widens row and may push smooth controls to a new line); or hardcode a narrower padding/gap (not exact across fonts). The measured fixed-total-width equal-column row preserves the width exactly in the browser that renders it.

### 4. History boundary context samples: API + chart
**Backend (`HistoryStore` + `/api/history`):**
- Extend history query with optional `before` and `after` counts (default 0, clamp each to 0–64). Both `HostProductApi.cpp` and legacy parity `WebConsole.cpp` parse them and pass them to the store; response JSON shape stays `{ valueType, points: [...] }` with timestamps so the frontend can split context by `< from`, `>= from && <= to`, `> to`.
- In `HistoryStore::queryRecords` (and the typed `query*` wrappers), perform a counting pass for (a) in-range matches, (b) total records strictly before `from`, (c) total records strictly after `to`. Compute `actualBefore = min(before, beforeMatches)`, `actualAfter = min(after, afterMatches)`, then trim context counts if needed so total `actualBefore + actualAfter + inRangeOut <= maxPoints` (always keep at least one slot for in-range output when in-range matches exist; with the 64 clamp each side and `maxPoints=256` this leaves at least 128 slots for the range).
- Fill output in ascending time order: the latest `actualBefore` raw records before `from` (the immediate neighbors), then the in-range records uniformly sampled into the remaining budget using the existing `nextTake` algorithm, then the earliest `actualAfter` raw records after `to` (the immediate neighbors). All returned points fit in the caller's existing `maxPoints` buffer; no extra heap allocation and no changes to page layout/format.
- Default `before=after=0` keeps old-client behavior byte-identical. Unknown/invalid values clamp to 0..64; `maxPoints` behavior stays capped at 256.
- Extend `test/test_history_overflow/test_main.cpp` with query-context tests (immediate neighbors before/after, ordering, no duplicates, context count `U`, cap with small `maxPoints`, absent side/old defaults).

**Frontend (both pages, duplicated chart code kept in sync):**
- Pad calculation: `pad = (smooth enabled && numeric payload) ? historySmoothWindowSize() : 1` (smooth window `U` already clamped 1..64). Each fetch sends `before=pad&after=pad` alongside existing params and `maxPoints=256`; store the fetched context count in `historyChartState`. When Smooth is toggled on or the samples field increases beyond the fetched context count, re-fetch (debounce typing in the samples input) before redrawing; when context is already sufficient, redraw from the cached payload.
- `drawHistoryChart` builds the full time-ordered series from all returned points (before + in-range + after). For numeric series, apply the existing Gaussian smoothing to the full series so each visible point uses up to `U` neighbors on each side; compute the Y axis from values in the visible range plus linearly interpolated values at `t0`/`t1` (using context neighbors) so off-range context does not distort scaling; draw the filled/stroked path through all smoothed points clipped to the plot rectangle so lines enter/exit at `t0`/`t1`; keep the tooltip `layout.series` limited to visible-range points. For discrete series, use the immediately preceding sample's state for the leading segment from `t0` to the first in-range sample (falling back to the first in-range label only when no prior sample exists), keep existing band rendering for in-range samples, and clip to the chart range. If there are no in-range samples, keep the existing "No history samples in this range" state rather than fabricating a chart from context only.
- Context points are also ignored for date-range/axis labels and tooltip outside plot; missing neighbors at the actual ends of stored history fall back to the existing edge-truncation behavior.
- Alternative considered: extend the requested `from`/`to` timestamps client-side; rejected because the store downsamples evenly over the requested range and cannot guarantee an exact `U` immediate samples on each side.

### 5. Global palette object activation navigates and highlights, never edits
- Add stable row attributes in operator table renderers: `data-camera-id` (cameras), `data-automation-name` (automations), `data-scene-id` (scenes), `data-console-id` (consoles), `data-user-name` (users); devices already use `data-ieee`.
- Add an operator helper `revealFoundTableRow(section, bodyId, selector)` used by `activatePaletteItem()`. After `showMainSection(section)`, wait for the section's async loader to render the row (small retry/poll or MutationObserver with timeout; if the row exists immediately, proceed), clear the Devices register local filter/search if it hides the target device row, then `scrollIntoView({ block: "center", inline: "nearest" })` on the row and apply the shared search highlight class. Remove the class after ~1900ms, matching simple-user search's `0.6s steps(1,end) 3` three-blink timing (add a table-row-compatible rule in shared CSS so the blink is visible on `tr` cells; reuse the same frame color/timing as `.console-search-target`).
- Object activation mapping: device/camera/automation/scene/console/user → open their existing section and reveal the matching table row; never call `open*Dialog`/`row.click()`. Console content in a My home console keeps `placeNavigateToConsoleElement()` (already opens the Place tab, scrolls, blinks three times; add selected-tab visibility if needed). Console content that is not in a My home console opens the Consoles section and reveals the parent console's row by `data-console-id` instead of opening the console editor. Palette Add action entries (`add-device`, `add-camera`, etc.) and section/function entries keep their current behavior.
- Simple-user search stays as-is (already switches console tab, scrolls target, blinks three times).

### 6. Users table row opens edit dialog once
- In `renderUserTable()`, attach the click handler to the `<tr>` (opening `openUserDialog(user)`), and keep the name button clickable by adding `event.stopPropagation()` in the name button handler before calling `openUserDialog` so both row and name clicks open exactly one dialog. Existing locked-admin/permission behavior inside `openUserDialog` is unchanged.

## Risks / Trade-offs

- [Tab scroll restore races layout] → restore synchronously and on next animation frame, clamp to current max scroll, re-sync Place arrow visibility after restore.
- [Hiding vertical scrollbar could hide horizontal access on narrow viewports] → only hide vertical overflow; keep `overflow-x: auto` and test narrow/fullscreen simple-user strip.
- [Runtime width measurement when dialog is hidden gives 0] → measure only after `overlay.hidden = false` on first open; guard against `W <= 0` with a compact fallback; clamp to available width.
- [History context consumes `maxPoints` budget] → clamp context to 0–64 each side and reserve in-range budget; max 128 context + 128 range under the 256 cap; old clients/limited stores behave as before.
- [Smooth window increase while chart open uses stale payload] → track fetched context count and re-fetch (debounced) when needed; avoid fetch loops by only fetching when required context grows.
- [Context points distort axis or tooltip] → compute axis from visible values/interpolated boundaries and limit tooltip series to visible range; clip drawing to plot rect.
- [Palette activation waits for async section reload] → retry/wait for row with bounded timeout; never fall back to opening edit dialogs; clear local Devices register filter only when it hides the target row.
- [Row highlight on `<tr>` not visible with inset shadow] → add table-cell-compatible blink styling with same three-blink timing/frame as simple-user search.
- [Double-open users dialog] → stop propagation on the name button and test clicking name vs other cells.

## Migration Plan

1. Apply host query/API changes (`HistoryStore`, host history handlers, native tests) and web asset changes (`data/index.html`, `data/user.html`, `data/css/all.css`); bump host firmware build in propose (`S3-5.1.20` / `P4-5.1.20`) and again in apply (`S3-5.1.21` / `P4-5.1.21`); slave unchanged.
2. Build both host environments and run native history tests; verify manually in browser on operator and simple-user pages: no vertical tab scrollbar, tab scroll preserved on live update, `15d` preset with unchanged preset row width, chart edge values with smooth off/on and re-fetch on larger window, palette results highlight rows without edit dialogs (all entity tables plus Place console content), and user row click opens one edit dialog.
3. Flash only with explicit approval. Rollback: restore previous firmware/assets; no persisted format or API-breaking change (new params optional, old clients unaffected).

## Open Questions

None blocking. The `15d` label is a fixed unit label on both pages; existing preset row width baseline is measured in the browser to stay exact across fonts.
