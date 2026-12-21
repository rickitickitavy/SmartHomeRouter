# Design

## Context

See `proposal.md` — Why. Every decoded local slave frame reaches
`InterChipHost::handleInbound()` from the single SPI master task
(`InterChipHost::transferOnce()` → `spiDecodeFrame()` → `handleInbound()`). Frames
injected from an Extender over interconnect are delivered straight to the product SPI
event handler (`onHostSpiEvent`) and never pass through `InterChipHost::handleInbound()`.

Existing counters do not isolate this path:

- `ZIGBEE_SPI_PROXY.packetsRx` (Status Network **Zigbee packets received**) increments
  only for attribute reports, joins, and leaves inside `onSpiEvent()`; on Main it is
  also incremented for remote `zigbee_packet` events injected from Extenders.
- Interconnect `packetsIn` / `extenderPacketsRx` count whole interconnect exchange
  cycles, not local SPI Zigbee events.

Status markup lives in `data/index.html` (static HTML) and `data/user.html` (rows
built by `appendStatusGroup()`/`appendStatusRow()`). Both pages already use shared
status row typography; the Hardware group reuses normal-status-row classes.

## Goals / Non-Goals

**Goals:**
- Count every local slave→host SPI frame carrying a Zigbee event, including duplicate
  frames, in one runtime counter.
- Expose the counter and current configured SPI/update speeds through `/api/status` on
  both host builds.
- Show the counter and speeds in a normal-font **Hardware** Status group after **WiFi**
  on both console pages.
- Zero persistence/schema changes, slave changes, wire-protocol or forwarding changes.

**Non-Goals:**
- Deduplicating, filtering, retrying, or suppressing any SPI or interconnect packet.
- Counting protocol/status/log/store SPI frames or remote interconnect events.
- Changing Hardware settings fields/endpoints or adding per-command counter breakdowns.

## Decisions

### 1. Increment in `InterChipHost::handleInbound()` for the seven Zigbee event commands
- **Choice:** Add a `uint32_t` counter and getter to `InterChipHost`; at the start of
  `handleInbound()` increment it when `frame.cmd` is one of `SpiEvtDeviceJoin`,
  `SpiEvtDeviceLeave`, `SpiEvtAttrReport`, `SpiEvtCmdResult`, `SpiEvtJoinClosed`,
  `SpiEvtRebindResult`, or `SpiEvtConfigRequest`. Count every occurrence, including
  byte-identical repeats, before other frame handling.
- **Why:** `handleInbound()` is the single choke point for all decoded local slave
  frames; counting before event dispatch includes every event even when a later handler
  ignores or coalesces it. The seven commands are exactly the Zigbee event set an
  Extender forwards as `zigbee_packet`, so the counter is directly comparable with
  Extender LOG TRAFFIC TX counts.
- **Alternatives considered:** Counting in `ZigbeeSpiProxy::onSpiEvent()` was rejected
  because it mixes local SPI with remote interconnect-injected events on Main and does
  not see all event commands. Counting only `SpiEvtAttrReport` was rejected because the
  row is specified as general SPI Zigbee RX; join/leave/cmd-result bursts also matter
  for diagnosis. Counting every `SpiEvt*` frame was rejected because Pong/Status/Log/
  Ready/map frames are protocol traffic, not Zigbee events.

### 2. Gateway status exposes RX counter and current SPI speeds
- **Choice:** Keep the RX counter in `InterChipHost` (zero-initialized, resets on host
  boot) and emit it as `spiZigbeePacketsRx` from both status JSON builders
  (`src/idf_host/HostProductApi.cpp` and `src/main.cpp`). In the same builders emit
  integer `spiSpeedHz` and `rfUpdateSpiSpeedHz` from the current Hardware settings
  (`SettingsManager::spiSpeedHz()` / `rfUpdateSpiSpeedHz()`, with `DEFAULT_SPI_SPEED_HZ`
  / `DEFAULT_RF_UPDATE_SPI_SPEED_HZ` fallback). Do not add the counter to
  settings/export/restore/backup.
- **Why:** The counter is live diagnostic telemetry; the two speed fields are read-only
  views of persisted Hardware settings. Reusing the existing `/api/hardware` field
  names keeps the status payload consistent and updates on the next status poll after a
  Hardware Save.
- **Alternative considered:** Having Status fetch `/api/hardware` separately or persist
  the counter across reboot. Rejected — status already polls `/api/status`, and keeping
  the counter runtime-only avoids settings/export churn.

### 3. Normal-font Hardware group after WiFi on both pages
- **Choice:** In `data/index.html`, add a static Status group titled **Hardware** after
  the **WiFi** group; in `data/user.html`, append the same group after **WiFi** in
  `buildUserStatusStack()`. Rows use normal `.status-row` styling:
  **SPI Zigbee RX** (`statusSpiZigbeeRx`, decimal integer), **SPI speed**
  (`statusSpiSpeed`, `spiSpeedHz`), and **Update speed** (`statusSpiUpdateSpeed`,
  `rfUpdateSpiSpeedHz`). Remove the previous CPU-group small row and the
  `.status-row-small` CSS/helper support. Add an identical `formatSpiSpeedHz()` helper
  to both pages: exact integer MHz when divisible by 1,000,000, else integer kHz when
  >= 1000, else Hz; null/non-positive shows `—`. Bind all three values in both
  `applyGatewayStatus()` paths with `—` fallback, and add Russian dictionary entries for
  `SPI speed` and `Update speed` (group title `Оборудование` and `SPI Zigbee RX`
  already exist).
- **Why:** The operator requested the diagnostic moved into a Hardware widget after
  WiFi, at normal font, alongside current SPI and update speeds. Using the same normal
  row markup avoids special typography and keeps both pages and both themes consistent.
- **Alternative considered:** Leaving a duplicate SPI Zigbee RX row in CPU. Rejected —
  the request says move it and keep CPU with only Host CPU0/CPU1.

## Risks / Trade-offs

- **Counter is local-SPI only** → On Main it intentionally omits Extender events; use
  per-Extender LOG TRAFFIC / interconnect counters for remote traffic. On an Extender,
  compare this counter directly against forwarded TX cycles to localize duplicates.
- **Boot reset loses prior evidence** → Acceptable for live reproduction; reboot marks
  a new measurement baseline.
- **Older host payloads lack new fields** → Hardware rows show em dashes until both the
  host status JSON and console assets are updated together in the firmware build.
- **Speed formatting assumptions** → Hardware options are kHz/MHz whole numbers; the
  helper handles any Hz value without rounding away non-integral MHz values.
- **32-bit wrap** → Negligible at SPI event rates; normal wrap behavior is accepted.

## Migration Plan

- Build and flash host firmware only (S3/P4 host build `5.1.25`; slave stays `5.0.41`).
  No slave update, settings migration, or storage/export change. Rollback is reflashing
  the previous host firmware.
