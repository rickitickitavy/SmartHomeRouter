# Tasks

## 1. History store binary summary and sensor ingest

- [x] 1.1 Add a canonical binary-token classifier (ON: `on`, `open`, `true`, `leak`, `1`; OFF: `off`, `closed`, `false`, `dry`, `0`; trimmed, case-insensitive; reject others) and a `HistoryStore` binary-summary query in `include/HistoryStore.h` / `src/HistoryStore.cpp` that integrates boolean, binary-string, and optional numeric-threshold (`>=` ON, `<` OFF) series over all stored records with `from`/`to` boundary rules and no pre-first-sample state. Verify with native unit tests.
- [x] 1.2 Add native Unity tests in `test/test_history_overflow/test_main.cpp` for boolean totals beyond 256 transitions, binary string tokens (`LEAK`/`DRY`, `OPEN`/`CLOSED`), unknown-token omission, numeric threshold including equality, absent/non-finite threshold omission, constant state from a pre-range sample, pre-history exclusion, boundary samples at `from`/`to`, and empty history. Verify `pio test -e native-history` passes.
- [x] 1.3 Extend non-position/non-measurement main-state history ingest in `src/HistoryStore.cpp` to record the shared binary vocabulary (so `LEAK`/`DRY` and `OPEN`/`CLOSED` enter the existing boolean main-state series) and ignore unknown tokens. Verify classifier tests plus a host-build compilation check cover the changed path.

## 2. History API binary summary

- [x] 2.1 Extend `GET /api/history` in `src/idf_host/HostProductApi.cpp` (and mirror the legacy `src/WebConsole.cpp` handler if retained) to parse optional finite `binaryThreshold`, compute the summary for boolean/string series and thresholded numeric series, and append `binarySummary: {onSeconds, offSeconds}` when valid without changing `valueType`, points, context, or `maxPoints`. Verify both host environments build and a seeded history query returns the expected summary while point behavior stays unchanged.

## 3. Binary history chart UI (operator and simple-user)

- [x] 3.1 Pass binding **as logical** context from `historyQueryForBinding` in both `data/index.html` and `data/user.html` using each page's existing numeric-parameter helper, send `binaryThreshold` only for as-logical numeric bindings, render those charts as ON/OFF state timelines (`value >= threshold` ON, else OFF), and hide smooth controls for binary views. Verify as-logical history requests carry the threshold and show bands/durations, while non-as-logical numeric charts keep their line chart and smoothing.
- [x] 3.2 Add the `historyChartDurations` row below the canvas in both history dialogs with shared styles in `data/css/all.css`; implement `days:hh:MM:ss` formatting (unpadded days, two-digit hours/minutes/seconds), ON/OFF swatches, `binarySummary` rendering that updates on presets/range shift/custom dates, clears on error/close/token races, hides for non-binary charts, and still shows both labels when one total is zero. Verify both pages show matching values.
- [x] 3.3 Rework discrete segment construction in both `drawHistoryChart` implementations to seed state from the latest sample at or before range start, never paint before the first known sample, draw a full-range band when only boundary context exists, hold the final state through range end, and show the no-history message only when no state exists at or before range end; verify pointer tooltip labels and painted boundaries match the duration totals for constant, pre-history, and as-logical cases.
- [x] 3.4 Keep the duplicated chart logic behaviorally identical in `data/index.html` and `data/user.html`; verify the same binary, binary-sensor, and as-logical series and ranges produce identical bands, labels, and `days:hh:MM:ss` durations on both pages, with existing multistate and numeric charts unchanged.

## 4. Integration and version checks

- [x] 4.1 Bump `FIRMWARE_VERSION_HOST` build by 1 for apply (to `S3-5.1.36` / `P4-5.1.36`), leave `FIRMWARE_VERSION_SLAVE` at `5.0.41`, and verify both host environments build with no slave source or frozen-zone changes.
- [x] 4.2 Run `pio test -e native-history`, `openspec validate add-binary-chart-durations`, and API/UI smoke checks for bool, binary sensor `LEAK`/`DRY`, as-logical numeric, threshold equality, more than 256 transitions, no-history, and both console pages; verify all pass (pre-existing long-requirement warnings are acceptable).

## Workflow follow-up

- Archive the change after implementation and verification are complete.
