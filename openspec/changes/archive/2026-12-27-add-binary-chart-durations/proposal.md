# Proposal

## Why

History charts already draw colored state timelines for binary series, but they do not show how much time the binary state was ON versus OFF over the selected range. Operators reviewing an On/Off actuator, a binary sensor, or a numeric binding converted to binary with **as logical** cannot tell how long a relay ran or how long a sensor stayed active. Totals must come from the full stored history for the selected range, not from the chart's downsampled point list, so long ranges remain accurate.

## What Changes

- **Exact binary duration summary in the history API.** `GET /api/history` SHALL return an additive `binarySummary` object (`onSeconds`, `offSeconds`) for binary history series over the requested `[from, to]` range, computed from all stored records rather than the capped chart points. It applies to:
  - native boolean series (On/Off actuator main state, binary sensors, boolean reportables/user-data fields),
  - two-state binary string series whose values map to ON/OFF (`on`/`off`, `true`/`false`, `1`/`0`, `open`/`closed`, `leak`/`dry`),
  - numeric series requested with an explicit binary threshold (`binaryThreshold`): value `>= threshold` is ON and `< threshold` is OFF, matching console **as logical** conversion.
- **Binary sensor history ingest.** Binary main-state values emitted as `LEAK`/`DRY`, `OPEN`/`CLOSED`, `TRUE`/`FALSE`, `ON`/`OFF`, or `1`/`0` SHALL be recorded as boolean samples so binary sensors have durations to report.
- **Chart durations on both consoles.** The operator and simple-user history dialogs SHALL show **ON** and **OFF** totals below the chart for binary series, formatted as `days:hh:MM:ss` (unpadded days, two-digit hours/minutes/seconds, for example `0:02:05:09`), for the currently visible range and presets/shifts.
- **As-logical bindings render as binary history.** Opening history from a binding with **as logical** enabled SHALL fetch with that binding's threshold, render the colored ON/OFF state timeline, and show ON/OFF totals; numeric bindings without **as logical** keep their existing line chart.
- **Honest boundaries.** Stored history is change-only: a binary chart SHALL use boundary context to extend a known state across the full visible range (even when no change occurred inside it), and SHALL NOT invent a state segment before the first stored sample. Missing pre-history time is excluded from both totals.

Explicitly not in this change:

- No new persisted settings, stores, or export/restore fields.
- No change to history slab layout, retention, storage format, snapshots, or `/api/history` point limit (256).
- No change to non-binary numeric line charts, smoothing, or binding edit behavior.
- No slave firmware source changes.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `historical-data`: Adds exact ON/OFF duration summary to the history query API (including binary threshold conversion), binary-token coordination for string/boolean series, and binary sensor main-state ingest vocabulary.
- `web-console`: History charts on both the operator and simple-user pages display binary ON/OFF durations in `days:hh:MM:ss` and treat **as logical** numeric bindings as binary timelines.

## Impact

- **Host history store**: `include/HistoryStore.h`, `src/HistoryStore.cpp` — summary scan over stored page records (no new persistent layout or allocation), binary vocabulary helpers, and main-state ingest mapping.
- **Host history API**: `src/idf_host/HostProductApi.cpp` (active ESP-IDF host handler); keep the legacy `src/WebConsole.cpp` `/api/history` handler consistent if it remains built.
- **Console UI**: `data/index.html`, `data/user.html`, `data/css/all.css` — binary/as-logical timeline mode, duration summary row, no fabricated leading state, context-based full-range state.
- **Tests**: native `HistoryStore` unit tests for duration totals, boundary/context cases, threshold conversion, and binary token classification; browser/API checks for both console pages.
- **Compatibility**: `/api/history` response change is additive (`binarySummary` optional); existing clients ignore it. Range request adds optional `binaryThreshold` parameter.
- **Firmware versions**: host build bumps to `S3-5.1.36` / `P4-5.1.36` during apply; slave `5.0.41` unchanged.
