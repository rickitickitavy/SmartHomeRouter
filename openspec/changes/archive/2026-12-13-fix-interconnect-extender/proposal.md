# Proposal

## Why

The ESP-IDF host port (commit `6feb040`, on the `develop` line) replaced the
Arduino host but never registered the interconnect product handlers/callbacks.
Pairing and the wire protocol still work, yet the IDF host:

1. never applies settings that Main pushes (`variable`: `zigbeeChannel`,
   `checkAliveSec`, `permitJoinOnBootSec`, `timeZoneUtcOffsetMin`) — so an
   extender paired with Main keeps its old configuration,
2. never fans out `search_start` / `search_stop` when Main starts a device
   search (the ESP-IDF `hostDeviceSearchStart/Stop` path has no interconnect
   call), and
3. never routes commands or rebinds to an owning extender (`router_id != 0`).

Also two robustness gaps sit on the same product flow: an failed
`just_booted` hello was dropped forever, and there was no replay after Main
restarted. Finally the operator term “Repeater” must become “Extender”. The
network still contains older repeaters, so no API, wire protocol, AEAD framing,
message type, timing or pairing algorithm may change.

## What Changes

- Register, on `hostInterconnectMainBegin()`, the interconnect product wiring
  that the Arduino host builds in `main.cpp`:
  - `variable` apply handler (`zigbeeChannel`, `checkAliveSec`,
    `permitJoinOnBootSec`, `timeZoneUtcOffsetMin`) with the Arduino semantics;
  - local Zigbee channel / permit-join / UTC-offset providers;
  - apply-channel handler (slave settings push + radio reset, Arduino
    `hostZigbeeApplyPending`); exercised from the host service task;
  - remote SPI command handler (`zigbee_packet`) and remote rebind handler
    (`rebind` / `rebind_result`) for devices with `router_id != 0`.
- Fan out the existing `search_start` (window seconds payload) / `search_stop`
  exchanges to every paired extender from the ESP-IDF device-search start/stop
  path. The local-radio readiness check no longer suppresses the fan-out.
- Replay the `just_booted` hello (after a short delay) when an extender sees
  Main offline and then back online, so a restarted Main re-pushes Main-owned
  settings. `just_booted` is retried when the queue is briefly full.
- Rename the operator term “Repeater” → “Extender” in console, status labels,
  firmware messages, logs and OpenSpec specs (Russian: “Расширитель”). Role text
  parsing still accepts `Repeater` (persisted data, imports, older operators) and
  reports `Extender`.
- Bump `FIRMWARE_VERSION_HOST` build (S3/P4 share the build number).
- No API/JSON key, message enum, AEAD framing, port or pairing-step change.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `router-interconnect`: the host SHALL actually apply Main-pushed shared
  settings, fan out search start/stop from the ESP-IDF host, route router-scoped
  commands/rebinds through interconnect exchanges, replay the settings hello after
  a Main reconnect, and use the operator term Extender while still accepting the
  legacy role text `Repeater`.

## Impact

- `src/idf_host/HostInterconnectMain.cpp`, `include/HostInterconnectMain.h`
- `src/idf_host/HostDeviceSearch.cpp`, `src/idf_host/HostServices.cpp`
- `src/RouterInterconnect.cpp`, `include/RouterInterconnect.h`
- `src/InterconnectStore.cpp`, `src/WebConsole.cpp`, `src/main.cpp`
- `src/idf_host/HostProductApi.cpp` and other host/slave files for the term
  rename (comments/log texts only)
- `data/index.html`, `data/user.html`, `openspec/specs/*`
- `include/Defines.h` (host version build bump, internal timing constant)
- No interconnect API, protocol, or algorithm change; Arduino host behavior is
  preserved and the ESP-IDF host now matches it.
