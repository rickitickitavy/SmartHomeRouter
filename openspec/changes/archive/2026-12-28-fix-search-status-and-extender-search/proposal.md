# Proposal

## Why

The Add-device dialog reads search state from `GET /api/status`, whose cached snapshot is only refreshed while a `/ws/status` client exists; the Devices section closes that socket, so Search and Search on extenders commonly show stale or missing state. Closing the dialog fires one `search_stop` exchange that Main may drop because the peer's cached `online` flag is false, and the Extender ignores local close enqueue failures; `search_start` has the same drop/ignore paths, so search often never starts or never stops on an Extender. Opening a search also reuses whatever join window the local slave may still hold instead of closing it first. Remote forwarded join-closed events additionally corrupt Main's local search state and found-list availability.

The working Arduino branch differs from the ESP-IDF port in ways that explain the port's variable failures: Arduino `/api/status` is built fresh on request while the port serves a cached snapshot; Arduino's `permitJoin`/`closeJoin` synchronously waited for the local applied result while the port removed that wait without replacing its serialization; Arduino's coordinator opened the join window at startup while the port moved boot join to an asynchronous host-triggered path; the ported `HostDeviceSearch` clears found acceptance on every join-closed event while the Arduino handler does not; and the port runs routing/HTTP/search updates from separate host tasks without synchronizing shared search state. The ported Search-on-extenders path and host interconnect search fan-out were also added after migration, layered on those changed semantics.

## What Changes

- Add a dedicated live master search-status endpoint for the Add-device dialog (`GET /api/devices/search/status`, same permission as search start) and drive Search / Search on extenders / Close state from it instead of `/api/status`. The endpoint reports only the master-owned search session (`active`, `mode`, `error`) plus the master's local join-window state; it does not query or report Extender search state and does not change `/api/status` caching or `/ws/status` behavior. Keep `/api/status.pairingActive` derived from the same state for compatibility.
- Replace every local search-window open started by Main or by an Extender obeying Main with the existing close-then-open sequence on the local SPI link: unconditionally send close join (`SpiCmdPermitJoin` seconds `0`), wait **0.5 s** without blocking the host/SPI/HTTP loops, then send open join (`SpiCmdPermitJoin` seconds). `Search on extenders` closes the local window and does not reopen it. Stop cancels any pending open and closes the local window. No new SPI command, event, acknowledgement, or state report is added; the slave firmware and interchip protocol stay unchanged.
- Make Extenders obey existing `search_start`/`search_stop` interconnect exchanges locally: `search_start` runs the same close → 0.5 s pause → open sequence on the Extender's local slave (restarting cleanly if already active or pending), and `search_stop` cancels any pending open and closes the local window. The Extender host retains one desired local command until its own slave is ready, instead of ignoring failed `permitJoin`/`closeJoin` enqueues; it never reports search state back to Main.
- Main sends one existing `search_start` or `search_stop` exchange per paired Extender per user action, without dropping them solely because the peer's cached `online` flag is false, and without periodic resends or short-pause packet bursts. Do not change interconnect message types, payload formats, ports, AEAD framing, or exchange replies; Main does not track or require Extender search state.
- Prevent remote forwarded `SpiEvtJoinClosed` (and local reset-cycle close) events from clearing Main's local join-window state or found-list acceptance while a master search session is active; the active master session owns found-list availability and expires on its window deadline or on stop.
- Update the operator Add-device dialog to poll the live search-status endpoint, ignore stale responses, and order the Close stop request after any in-flight start request so Close cannot be overwritten by a late start response. Do not add a new STOP button and do not change the simple-user page (it has no Add-device search dialog).
- Replace the ported host's lost serialization with one synchronized host search command state: HTTP, interconnect, SPI-event, and host-service contexts SHALL only publish/cancel the desired local sequence under a shared guard, and the single host tick SHALL enqueue local search commands; found-list/session state SHALL be accessed under the same owner discipline so port task scheduling (`httpd` core 0, priority-5 `hostServiceTask`, priority-1 `hostSpiTask`) cannot interleave clear/reads/commands and produce timing-dependent behavior.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `web-console`: Add-device search controls and status follow the live master-owned search status instead of cached `/api/status`; Close remains the stop control, orders stop after a pending start, and reflects the reset-sequence state.
- `device-registry`: Found-device list availability follows the active master search session rather than any single local or forwarded join-closed event.
- `router-interconnect`: Existing `search_start`/`search_stop` exchanges are sent once per paired Extender per action regardless of stale peer-online flags, and Extenders obey them with the local close-pause-open sequence without changing the interconnect protocol or reporting state.
- `host-slave-spi`: Local search permit-join opens use the close → 0.5 s pause → open command sequence on the existing SPI command, only after the host's existing slave-ready/Zigbee-started state, and host search status no longer depends on waiting for the shared `SpiEvtCmdResult` acknowledgement.

## Impact

- Host firmware (S3 and P4): `include/HostDeviceSearch.h`, `src/idf_host/HostDeviceSearch.cpp`, `src/idf_host/HostProductCrud.cpp`, `src/idf_host/HostProductApi.cpp`, `src/idf_host/app_main.cpp`, `src/RouterInterconnect.cpp`, `include/RouterInterconnect.h`, `include/ZigbeeSpiProxy.h`/`src/ZigbeeSpiProxy.cpp` as needed for local join-window state and its synchronization, `include/FoundDeviceList.h`/`src/FoundDeviceList.cpp` only if locking belongs there, and `include/InterChipHost.h` only for a read-only existing Zigbee-started readiness accessor. `data/index.html` (operator search dialog polling/state/close ordering).
- APIs: new `GET /api/devices/search/status`; existing `/api/status`, `/api/gateway/status`, `/api/devices/found`, `/api/devices/search`, and `/api/devices/search/stop` keep their routes, auth, and success text. No interconnect wire or SPI protocol/payload changes.
- No slave firmware source changes (`FIRMWARE_VERSION_SLAVE` unchanged), no new persisted settings or export/restore fields, no `/ws/status` or status cache changes, no simple-user UI changes. Apply bumps only `FIRMWARE_VERSION_HOST` by one build.
