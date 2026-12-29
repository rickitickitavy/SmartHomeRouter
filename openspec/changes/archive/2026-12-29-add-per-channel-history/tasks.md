# Tasks

## 1. Device record model and JSON

- [x] 1.1 Add `historyChannelMask` (uint16, default 0) to `DeviceTopicEntry` and `ReportableDataDef`; update clear/copy/default paths (`DeviceTopicMap.cpp`, `ReportableData.h`) and verify a record saved without the field loads with mask 0 (legacy behavior) via existing JSON load paths.
- [x] 1.2 Parse and serialize optional `historyChannels` for device records in `DeviceTopicMap.cpp` and for reportable rows in `ReportableData.h`; emit it only when non-zero and verify old/new `devices.json` round-trips keep the field and old records still load.
- [x] 1.3 Accept optional `historyChannels` in both device save handlers (`HostProductCrud.cpp` and `WebConsole.cpp`): preserve existing mask when omitted on edit, store explicit 0 when supplied, default 0 for create; verify single save/read and edit round-trip with unit or API checks.
- [x] 1.4 Verify device export/import, global settings export/restore, and Full backup settings restore preserve `historyChannels` on devices and reportable rows; check exported JSON and restored device list contain the saved masks.

## 2. History store, ingestion, and query

- [x] 2.1 Add shared effective-enable helpers for device history and reportable rows (legacy mask-0 expansion, explicit bitmask, supported channel ranges 1..N for 2–16, 1..8 for parsing mode, 1 for single-channel) and verify with native/unit checks covering legacy enabled, legacy disabled, explicit multi-channel, and out-of-range bits.
- [x] 2.2 Update `HistoryStore::keysEqual()` and series lookup so reportable series compare `channel` and reportable channel-1 lookup falls back to legacy channel-0 series; verify querying channel 1 returns preserved legacy samples and channel 2 stays separate.
- [x] 2.3 Pass the endpoint from `ZigbeeSpiProxy::noteReportableValue()` into `historyNoteReportableValue()` and key reportable series by endpoint/channel; check per-channel enable before appending; verify two endpoints of the same cluster/attribute store separate samples.
- [x] 2.4 Gate device-state append per channel in `historyNoteMainStateValue()` and pre-create series in `syncSeriesFromDevices()` only for currently enabled channels/rows; keep single shared threshold; verify a device with only channel 1 enabled records channel 1 and ignores channel 2 while applying the same epsilon to selected channels.
- [x] 2.5 Split series retention from enablement so disabling a channel/row or editing history settings never drops existing series/samples from RAM, persist snapshots, or queries; drop series only when the device is deleted or store/restore wipes it; verify snapshot round-trip preserves samples for a disabled channel.
- [x] 2.6 Keep `kSnapshotFormatVersion = 1` and snapshot header/page layouts unchanged; verify a version-1 snapshot fixture with device-state channels and legacy reportable channel-0 series restores with all samples intact and re-persists in version-1 format.
- [x] 2.7 Extend `handleHistoryGet()` to accept optional `channel` for `kind=reportable` (default 1), resolve legacy channel-0 fallback consistently in type/query/binarySummary paths, and update `seedLiveCacheVisitor()` to seed reportables at `key.channel` (0→1); verify API responses per channel and seeded live values.
- [x] 2.8 Add/extend native history tests in `test/test_history_overflow/test_main.cpp` for per-channel keys, legacy fallback, disabled-channel retention across snapshot round-trip, and unchanged version-1 snapshot bytes behavior; verify `pio test -e native-history` passes.

## 3. Web console UI

- [x] 3.1 Add multichannel helpers and effective-mask load/save logic in `data/index.html` (multichannel detection, channel list for 2–16/parsing/1, legacy expansion to all channels, mask read/write); verify a legacy enabled multichannel record loads all channel checkboxes checked and a disabled record loads none.
- [x] 3.2 Replace the single device history control in the multichannel device dialog bottom row with one square-only save-history checkbox per channel plus the existing single threshold/min-change field; keep single-channel markup and behavior unchanged; verify DOM/API save round-trip and checkbox square-only/left-aligned behavior.
- [x] 3.3 Update each reportable-data row editor to show per-channel save-history checkboxes plus one shared threshold (hidden for string rows) on multichannel devices while keeping the single Hist checkbox on single-channel devices; verify saving channels 1 and 3 persists mask and shared epsilon and unchecking all saves off.
- [x] 3.4 Enforce one shared threshold per device history row/reportable row: enable threshold when any channel is checked and the type uses a threshold, disable/clear when none are checked, and ensure enabled inputs are not grayed; verify UI state transitions and saved values.
- [x] 3.5 Include device history mask/epsilon and reportable masks in `readParameterDialogDraft()`/`parameterDialogDraftEquals()` and update the advanced-settings configured counter/observer so Cancel/unsaved-change detection reflects per-channel changes; verify changing a channel checkbox triggers the unsaved prompt.
- [x] 3.6 Update `bindingHistoryEnabled()` and `historyQueryForBinding()` on both `data/index.html` and `data/user.html` to resolve the binding channel (including reportable rows), check per-channel enable state, and send `channel` for reportable queries; add/update shared CSS in `data/css/all.css`; verify both pages open/suppress history identically per channel.

## 4. Integration and verification

- [x] 4.1 Bump `FIRMWARE_VERSION_HOST` build by 1 in `include/Defines.h` for the host/shared source changes (leave `FIRMWARE_VERSION_SLAVE` untouched) and verify the macros differ as required.
- [x] 4.2 Run the native history tests and build the host firmware targets; verify `pio test -e native-history` and the host builds succeed.
- [x] 4.3 Perform end-to-end checks: save a multichannel device with per-channel selections in device row and reportable row, verify persisted JSON/export/import/global restore, uncheck a channel and confirm old samples survive restart/snapshot queries, and confirm single-channel device UI/store behavior is unchanged.
