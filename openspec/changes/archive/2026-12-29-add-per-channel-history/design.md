# Design

## Context

See `proposal.md` — Why.

Current implementation facts that shape this design:

- `DeviceTopicEntry` has one `historyEpsilon` for device state history. `HistorySeriesKey.channel` already exists and device-state history is already stored per channel, but enablement and threshold are device-wide.
- `ReportableDataDef` has `cluster`, `attribute`, `type`, and one `epsilon`; reportable history series use `kind = HistorySeriesReportable` and `cluster`/`attribute`, while `HistorySeriesKey.channel` is left 0 and `keysEqual()` ignores channel for reportables. `ZigbeeSpiProxy::noteReportableValue()` receives the Zigbee endpoint but does not pass it into history ingestion.
- The history snapshot header/series header already persist a `channel` byte per series (`kSnapshotFormatVersion = 1`); pages and series metadata carry no endpoint-specific layout beyond that field.
- `syncSeriesFromDevices()` currently drops a series whenever its enable/configuration check (`seriesConfigured()`) fails, so unchecking history deletes existing in-RAM series and they disappear from the next persist snapshot.
- Device JSON (`devices.json`, list/export/import, single-device API) round-trips `historyEpsilon` and each reportable row's `epsilon` via `DeviceTopicMap.cpp`, `HostProductCrud.cpp`, `WebConsole.cpp`, `ReportableData.h`, and the shared export/restore paths.
- Device edit UI lives in `data/index.html` (operator); `data/user.html` only opens history from console bindings. Both pages have duplicated `bindingHistoryEnabled()` / `historyQueryForBinding()` helpers.
- Multichannel devices are `channels` 2–16; `channels == 0` is multichannel-with-parsing. Existing console channel pickers offer channels 1–8 for parsing mode and 1–N for explicit N. Single-channel is `channels == 1`.

## Goals / Non-Goals

**Goals:**
- One save-history checkbox per channel for multichannel devices on the device history row and on each reportable-data row, with one shared threshold/min-change field per row.
- Reportable history separated per endpoint/channel and queryable per channel.
- Backward-compatible device JSON and unchanged version-1 history snapshot format.
- No loss of collected samples when per-channel choices change or history is disabled.

**Non-Goals:**
- No change to user-data field history rows (`userDataFields`) or their UI; user-data history stays endpoint-less (channel 0) as today.
- No per-channel threshold: each device history row / reportable row keeps one threshold shared by its selected channels.
- No change to retention/slab settings, age sweep, binary summary logic, or chart drawing.
- No migration rewrite of snapshot files or `devices.json`.

## Decisions

### 1. Per-channel enable as a 16-bit channel mask
Add a `historyChannels` uint16 bitmask to the in-memory device record (`DeviceTopicEntry`) and to each `ReportableDataDef` row. Bit `N-1` means channel/endpoint `N` (channels 1–16). `historyEpsilon` (device) and `epsilon` (reportable row) remain the single shared threshold/flag.

- Mask `0` is the legacy/no-explicit-selection value: effective enablement follows the legacy epsilon rule (`>= 0` enabled for numeric/bool, `== 0` for string) and expands to **all supported channels** of the device. This makes existing multichannel records keep recording all channels and makes existing data visible without migration.
- Mask `!= 0`: a channel is enabled only when its bit is set, the epsilon/flag enables the row, and the channel is supported (`1..channels` for 2–16; `1..8` for `channels == 0`, matching the existing console channel picker; `1` for single-channel).
- When the operator unchecks all channels, the record saves mask `0` and epsilon `-1` (off). Mask `0` plus epsilon `-1` is unambiguously off even through the legacy path.
- JSON emits `historyChannels` only when the mask is non-zero; older JSON without the key parses as legacy mask `0`. Single-channel records continue to omit the mask. This keeps the store shape backward-compatible and lets old firmware still see epsilon-based on/off.

Considered storing a per-channel epsilon array. Rejected because the operator explicitly wants one shared threshold; an array would add JSON/store complexity and separate thresholds per channel.

### 2. Reportable series keyed by endpoint using existing `channel` field
- Pass the Zigbee endpoint from `ZigbeeSpiProxy::noteReportableValue()` into `historyNoteReportableValue()`; normalize 0 to 1. Set `key.channel = endpoint` for reportable rows other than user data.
- Update `HistoryStore::keysEqual()` to compare `channel` for reportable series as well as device-state series. Snapshot header already carries `channel`, so the on-disk layout and `kSnapshotFormatVersion` stay unchanged.
- Legacy reportable series restored with `channel == 0` stay in RAM under that key. Lookup for reportable channel 1 falls back to the legacy `channel 0` series when no explicit channel-1 series exists, so existing samples remain queryable as channel 1 and new endpoint-1 samples reuse that legacy series instead of creating a conflicting duplicate. New series for endpoints > 1 use their channel number. No snapshot rewrite or header change is needed; persisted series remain valid version-1 records.
- `syncSeriesFromDevices()` ensures series for selected channels/rows only: device state channels selected by the mask/legacy rule, reportable rows for each selected supported channel. `handleHistoryGet()` accepts optional `channel` for `kind=reportable` (default 1) and builds the same key; `seriesValueType`, all `query*` methods, and `queryBinarySummary` use the same fallback lookup.
- Live-cache seeding (`seedLiveCacheVisitor`) seeds reportable values for `key.channel == 0 ? 1 : key.channel` instead of always endpoint 1, preserving multi-endpoint restored values.

### 3. Preserve samples independently of enablement
Split current `seriesConfigured()` into two concepts:

1. **Retain:** a stored series stays while its device still exists in the device map. Changing `/devices` history flags, masks, epsilon, or reportable rows MUST NOT drop the series or its samples. The only deletion paths remain explicit device deletion, full restore/wipe, or normal age/slab eviction. User-data series remain retained under the same rule.
2. **Append/enable:** `historyNoteMainStateValue()` checks `deviceHistoryChannelEnabled(entry, channel)`; `historyNoteReportableValue()` checks the row's per-channel enable for the received endpoint; string/bool/numeric behavior otherwise unchanged. `syncSeriesFromDevices()` pre-creates series only for currently enabled channels/rows and never removes disabled ones.

This satisfies the retention requirement without changing slab/retention semantics. Because `syncSeriesFromDevices()` still runs at boot after restore, restored series for a now-disabled channel survive.

### 4. Device JSON and CRUD lifecycle
- `DeviceTopicEntry`: add `uint16_t historyChannelMask` (default 0). Copy in `cloneEntry`, preserve in `upsertFromEntry`, clear to 0 in `allocateEntry`/`replaceFromJson` defaults; serialize/parse `historyChannels` in `appendDeviceListEntryJson` / `replaceFromJson`.
- `ReportableDataDef`: add `uint16_t historyChannelMask` after the existing fields; update `reportableDataCopy` (struct copy handles it), `reportableDataToJson` (emit `historyChannels` only when non-zero), `reportableDataAssignFromJson` (parse optional `historyChannels`, default 0), and default constructors/seeders to 0.
- Both device-save code paths (`src/idf_host/HostProductCrud.cpp` and `src/WebConsole.cpp`) accept optional `historyChannels` on the device body; when omitted on edit preserve existing mask, when present (including 0 sentinel from UI) store it. Mask bits are masked to 16 bits; evaluation ignores bits outside the device's supported channels.
- Full backup/restore and global settings export/restore already carry the device JSON slice; verify and test that the new fields round-trip. Slave sync payloads remain unchanged (history settings are host-only, like existing `historyEpsilon`).
- `historyEpsilon` semantics remain unchanged for single-channel and for legacy records; for explicit multichannel selections, epsilon stores the single shared threshold when any channel is selected and `-1`/off when none are selected.

### 5. Web console UI (operator and simple-user sync)
- Add helpers in `data/index.html`:
  - `deviceIsMultichannel(device)` (`channels == 0 || channels >= 2`) and `deviceHistoryChannelList(device)` (`1..channels` for 2–16, `1..8` for parsing, `[1]` for single).
  - Effective-mask loader: if stored mask is 0 and legacy epsilon enables history, tick all supported channels; if disabled, none. Keep an explicit local per-row mask in dialog state and save it as `historyChannels`.
  - `deviceHistoryChannelEnabled(device, channel)` / `reportableHistoryChannelEnabled(row, channel, device)` mirroring backend rules.
- Device dialog bottom history row: for multichannel show one square-only save-history checkbox per channel plus the existing single threshold/min-change field. For single-channel keep the existing single checkbox/threshold markup and behavior. Threshold input is enabled when any channel is checked and the type uses a threshold (existing `deviceHistoryUsesMinChange` rule); unchecked-all clears/disables threshold and saves mask 0 + epsilon -1.
- Reportable row editor: same per-channel checkbox list plus the existing single `epsilon` input (hidden for string rows; string uses checkbox flags only). Single-channel rows keep the existing single Hist checkbox/threshold.
- Channel selector changes re-render the per-channel checkbox lists for the new supported channel set without writing anything until Save. Include `historyEpsilon`/`historyChannels` (new fields) in `readParameterDialogDraft()` / `parameterDialogDraftEquals()` so unsaved-change detection and Cancel respect the new controls, and update the advanced-settings "Configured" indicator/observer for per-channel rows.
- Both `data/index.html` and `data/user.html`: `bindingHistoryEnabled()` resolves the binding channel (`binding.channel || 1`, same for reportables) and checks the per-channel effective enable for the device history row or matching reportable row. `historyQueryForBinding()` includes `channel` for reportable queries as well as main queries. If a binding's channel is not selected, no history click is attached on either page. Shared CSS in `data/css/all.css` styles the per-channel checkbox list consistently, with checkboxes left-aligned and square-only click targets.

### 6. Verification strategy
- Extend native history tests (`test_history_overflow`) for channel-mask helpers if extracted host-independently, snapshot format version-1 round-trip unchanged, legacy channel-0 → channel-1 query fallback, and disabled-channel retention through snapshot round-trip.
- Manual/API checks: save multichannel device/reportable row, verify `devices.json`, list JSON, single-device read, export/import/global restore; uncheck a channel, verify old samples remain in snapshot and queries; restore a pre-change snapshot fixture/export with channel-0 reportable series; verify both operator and simple-user history click gating.

## Risks / Trade-offs

- **Legacy channel-0 reportable samples were merged across endpoints** → They cannot be split retroactively; preserving them as channel 1 keeps all collected data as required. New reports from endpoints > 1 are separated going forward.
- **Retaining series for removed/unchecked configurations can occupy slab metadata** → Retention/age sweep still purges old pages; series count cap (`kSeriesCapacityMax = 256`) is protected by only pre-creating enabled series and lazy creation on ingest. Explicit device deletion/wipe still frees series.
- **`keysEqual()` change affects user-data history lookups** → User-data ingestion stays channel 0; reportable channel-1 fallback preserves existing user-data and legacy queries. Keep fallback in the single lookup path used by all query/type functions.
- **Mask on/off ambiguity when all channels are off with non-negative epsilon** → Normalize saves so no-channel selection always stores epsilon `-1`; evaluator requires both enabled epsilon and selected bit/mask.
- **Two save paths can diverge** → Update both `HostProductCrud.cpp` and legacy `WebConsole.cpp` plus tests for omitted-vs-explicit mask on edit.
- **Pre-existing single-channel behavior must not regress** → Keep single-channel UI markup/path; only add per-channel rendering when channel count is multichannel.

## Migration Plan

No data or file-format migration. Deploying new firmware:
1. Boot restores existing version-1 snapshots unchanged; existing device-state per-channel series and legacy reportable channel-0 series load.
2. Existing device JSON without `historyChannels` evaluates via legacy epsilon expansion (enabled records affect all channels; disabled stay off).
3. Saving a device/row from the new UI writes explicit mask only when nonzero and keeps epsilon semantics; old snapshots remain valid because the format version/layout did not change.
4. Rollback to older firmware still parses `devices.json`/snapshot v1; unknown `historyChannels` fields are ignored, though older firmware will again apply the single device-wide epsilon behavior.
