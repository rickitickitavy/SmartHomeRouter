# Design

## Context

See `proposal.md` — Why. Relevant facts from the current tree:

- `HistoryStore` keeps change-only samples in 4096-byte PSRAM pages. `GET /api/history` walks those pages in `queryRecords` and returns at most 256 points (plus bounded `before`/`after` context) with `valueType` `float`, `int`, `bool`, or `string`.
- Binary main-state series are stored as boolean for On/Off actuators, IAS Zone, and other non-position/non-measurement device types. Reportable and `userData` bool fields are also boolean series. Position/measurement main states are float series.
- `historyNoteMainStateValue` currently accepts only `ON`/`OFF`/`1`/`0`, so binary-sensor main states such as IAS Zone `LEAK`/`DRY` are not recorded into the existing bool series.
- Both history UIs (`data/index.html` and `data/user.html`) render `bool` and `string` series as colored state bands using the same duplicated chart functions. For a discrete chart the leading segment is currently synthesized from the first visible sample when no prior context exists, and a range with no in-range sample shows "No history samples in this range" even when a known state exists before the range.
- Console bindings persist numeric **as logical** conversion as `binding.asLogical` plus `binding.logicalThreshold`, with `value >= threshold` = ON and `< threshold` = OFF (`bindingLogicalStateText`). `historyQueryForBinding` currently queries the raw series and ignores that conversion.

## Goals / Non-Goals

**Goals:**

- Exact ON/OFF duration totals over the requested range from the full stored series, independent of the 256-point chart cap.
- One additive history API response field and one optional request parameter; no persistent format change.
- Same behavior and formatting on operator and simple-user pages for native binary series, binary sensor series, and as-logical numeric bindings.

**Non-Goals:**

- Changing history slab layout, retention, snapshot format/version, point downsampling, or the 256-point cap.
- Computing totals in browser JavaScript from returned/charted points (would lose transitions beyond the point cap).
- Changing numeric line charts, smoothing, binding storage/editing, or device-command behavior.
- Reworking arbitrary multi-state string charts into binary charts.

## Decisions

### 1. Compute duration summary in `HistoryStore` over all stored records

Add a `HistoryStore` query (for example `queryBinarySummary`) that performs one bounded pass over the series' page ring without allocating sample arrays. It returns a result such as `{bool valid; uint64_t onSeconds; uint64_t offSeconds;}`.

- For `HistoryValueBool`, every record's value is ON/OFF.
- For `HistoryValueString`, each record's trimmed, case-insensitive token is classified:
  - ON: `on`, `open`, `true`, `leak`, `1`
  - OFF: `off`, `closed`, `false`, `dry`, `0`
  - Any other token makes the series non-binary for this range (omit summary). This matches the existing chart vocabulary (`historyColorForState`/`historyDiscreteLabel`).
- For `HistoryValueFloat` or `HistoryValueInt`, summary is computed only when the request supplies a finite threshold: `value >= threshold` is ON, else OFF. This mirrors existing as-logical conversion. Non-finite values are OFF.
- Time before the first known sample is excluded; latest sample at or before `from` seeds the state at `from`; each state holds until the next sample; final state holds through `to`. A sample at `from` seeds from `from`; a sample at `to` changes state only at `to`. Empty/no state → summary omitted.
- Accumulate in 64-bit integers and serialize with a helper (`uint64_t` JSON numbers); 60-day retention fits comfortably and JS numbers are exact at this magnitude.

**Why not client-side from points?** Long ranges can exceed 256 transitions; chart points are downsampled, so totals would be wrong for exactly the long-range operator case. A single full-page scan is bounded by the configured history slab and uses no additional sample heap.

### 2. Additive API contract

Extend `GET /api/history`:

- Request: optional `binaryThreshold=<finite number>`; ignored for boolean/string series, required for numeric binary summary. Reject NaN/Inf by ignoring the parameter.
- Response: when valid, add `"binarySummary":{"onSeconds":<uint64>,"offSeconds":<uint64>}` next to `valueType`/`points`. Do not alter point selection or `valueType`.

Apply the same handler behavior in the active ESP-IDF host API (`src/idf_host/HostProductApi.cpp`) and keep the legacy `src/WebConsole.cpp` handler consistent if that path remains built. Shared classification/serialization helpers avoid duplicated rules.

### 3. Binary sensor main-state ingest vocabulary

Extend non-position/non-measurement main-state ingest to classify the same binary vocabulary (trimmed, case-insensitive): ON tokens store `true`, OFF tokens store `false`; unrecognized values are ignored. This makes IAS Zone `LEAK`/`DRY` and contact-style `OPEN`/`CLOSED` states available in the existing boolean main-state series. Existing bool reportable/user-data fields continue storing booleans as before.

### 4. Frontend query context and rendering

- `historyQueryForBinding` additionally carries the binding's as-logical state/threshold when the bound parameter is numeric and `binding.asLogical` is true (using the respective page's existing numeric-param helper). When building the history URL, send `binaryThreshold` only in that case.
- Treat a chart as binary when:
  - the API returns boolean `valueType`,
  - the API returns `binarySummary` for a two-state string series, or
  - the query is an as-logical numeric conversion.
- For as-logical numeric series, convert each returned numeric value (`>= threshold` ON, else OFF) before drawing the colored ON/OFF state timeline. Hide smooth controls as for other discrete charts; numeric bindings without as-logical keep the existing line chart and smooth controls.
- Build discrete chart segments from all returned samples plus boundary context instead of requiring in-range points:
  - latest point at or before range start supplies state from range start (even if no in-range points);
  - no state is painted before the first known sample;
  - last known state extends to range end;
  - only when no state exists at or before range end show "No history samples in this range".
  This aligns painting with summary boundaries and satisfies existing no-fabricated-boundary behavior.
- Add a duration row below the canvas in both pages (`historyChartDurations`), hidden until a valid `binarySummary` exists, with ON/OFF swatches (green `#4caf50`, blue `#44739e` matching state colors) and formatted values. `historyFormatDurationSeconds` floors non-negative seconds: days unpadded, hours/minutes/seconds two digits, e.g. `0:02:05:09`.
- Clear/repopulate the row on every fetch/range change, token race, and close/error, so stale totals never remain. Shared CSS lives in `data/css/all.css`.

### 5. No persistence or storage migration

History snapshot files keep their existing format. Summaries are derived on query from the in-PSRAM (or restored) samples. No settings, device, console, export, or restore schema changes.

## Risks / Trade-offs

- **[Full-series scan cost]** Every history request with a binary/threshold series scans all its records in addition to the point query. Mitigation: one pass over the bounded slab, no allocation, and no extra reads from flash/SD.
- **[Summary vs downsampled bands]** With more than 256 transitions, band drawing uses downsampled points while displayed durations are exact from all records, so band widths can differ slightly from totals. Mitigation: documented behavior; exact totals are the operator requirement.
- **[String vocabulary drift]** Server ingest/classification and UI colors share token lists in two codebases. Mitigation: centralize server terms in one helper, mirror the same list in the shared chart JS on both pages, and unit-test each token and unknown-token rejection.
- **[Legacy handler parity]** `WebConsole.cpp` is not in the current ESP-IDF CMake host source list but contains a second `/api/history` implementation. Mitigation: update it to the same contract if retained, or explicitly document it as unbuilt legacy if not; do not let it return conflicting shapes.
- **[Client threshold trust]** `binaryThreshold` is query input from a signed-in client. Mitigation: parse only finite numbers, apply no server-side setting or command side effect; history data is already accessible to that session.

## Migration Plan

- Ship both host builds as `S3-5.1.36` and `P4-5.1.36`; slave `5.0.41` unchanged. No storage migration.
- API change is additive: older UI ignores `binarySummary`; new UI hides the duration row on responses without it.
- Rollback is a normal firmware revert; no persistent state was added.

## Open Questions

None.
