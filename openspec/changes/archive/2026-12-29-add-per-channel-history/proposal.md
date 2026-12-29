# Proposal

## Why

Multichannel devices currently have one device-level save-history switch, and reportable-attribute history is stored per cluster/attribute without its endpoint. Operators cannot choose which channels/endpoints keep history or separate reportable history for each channel. Existing collected samples and the on-disk history snapshot format must be preserved.

## What Changes

- Multichannel devices (`channels` 2–16, and the multichannel-with-parsing mode) SHALL get one **save history** checkbox per channel in:
  - the device history row at the bottom of the edit-device dialog;
  - each reportable-data row.
- A single threshold/min-change field remains per device history row and per reportable-data row and applies to all selected channels of that row; it is not duplicated per channel.
- Single-channel devices keep the existing single checkbox and threshold UI and storage behavior.
- Per-channel enable choices SHALL persist on the device record and on each reportable-data row, and round-trip through single-device save/read, device list JSON, `devices.json`, device export/import, and global settings export/restore.
- Reportable history SHALL be stored per endpoint/channel; device state history continues to be stored per channel.
- Turning a channel's save-history choice off SHALL stop new samples for that channel but SHALL NOT delete already collected samples or remove them from persisted snapshots; normal retention/slab eviction still applies.
- The history snapshot format version and layout SHALL remain unchanged. Existing snapshots and older device records without per-channel choices SHALL restore with all collected data intact. Legacy reportable history with no endpoint SHALL remain preserved and be associated with channel 1.
- History query and console history-open behavior SHALL use the bound channel for reportable history as well as device history, and check per-channel enable state, on both the operator and simple-user pages.

## Capabilities

### New Capabilities
- None

### Modified Capabilities
- `historical-data`: per-channel enable gating, endpoint-keyed reportable series, legacy data preservation, and retention of samples when a channel is disabled.
- `device-registry`: persist per-channel save-history choices for device history and reportable rows with backward-compatible JSON fields.
- `web-console`: per-channel checkboxes in multichannel device/reportable editors, history query/click behavior per channel, and synchronized operator/simple-user history availability checks.

## Impact

- Host history store (`src/HistoryStore.cpp`, `include/HistoryStore.h`), history ingestion in `src/ZigbeeSpiProxy.cpp`.
- Device record model/serialization (`include/DeviceTopicMap.h`, `src/DeviceTopicMap.cpp`, `include/ReportableData.h`), host device CRUD/export/restore paths (`src/idf_host/HostProductCrud.cpp`, `src/WebConsole.cpp`, `src/idf_host/HostFullRestore.cpp`).
- History API handler in `src/WebConsole.cpp`.
- Operator and simple-user web consoles (`data/index.html`, `data/user.html`, shared CSS in `data/css/all.css`).
- History snapshot files remain format-compatible; no store-format migration is required.
