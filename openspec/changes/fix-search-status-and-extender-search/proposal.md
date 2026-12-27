# Proposal

## Why

The Add-device search controls report search state from `GET /api/status`, whose snapshot is refreshed only while a `/ws/status` client is open; the Devices section keeps that socket closed, so Search and Search on extenders commonly show stale state. Extender search start and stop are also fire-and-forget over the interconnect: commands are sent once and the Extender handlers ignore local command failures, so search may not start on an Extender and STOP/close may leave its window open. In addition, one source's join-close clears found acceptance for other active searches.

## What Changes

- Add a dedicated live search-status API for the Add-device dialog that reports the **master-owned** search session, mode, and local radio source independently of `/api/status` and `/ws/status`.
- Add an explicit **STOP** search control to the Add-device dialog; keep Close/Escape/overlay dismissal stopping search; drive Search, Search on extenders, and STOP busy/disabled state from the master-owned live status.
- Keep local search state master-owned: Main commands the local slave through the existing permit-join/close path and tracks local pending/active/closed/failed from its own command acceptance, window timer, join-closed, slave-ready/reset, and stop handling. No SPI protocol, slave firmware, or slave-source changes are introduced.
- Make Extender search reliable over the interconnect without requiring or adding Extender search-state reports back to Main: Main sends monotonic command ids with `search_start`/`search_stop` and repeats the current command while the master session is active or stopping; Extenders obey the newest command, ignore older ids, deduplicate repeated ids without reopening an open window, retry their local permit-join/close until accepted, and never report search state to Main.
- Reset the join window before every new search open on both Main and Extenders: the local host first sends a close-join command to its slave, waits a short pause (about 250 ms), and then sends the open-join command with the new window. Main performs this cycle for its own radio and leaves its local window closed in `extenders` mode; an Extender performs the same close-pause-open cycle itself when it receives Main's open-window command. A STOP or newer search command during the pause cancels the pending open.
- Track found-device acceptance by master session targets so one source's join-closed event does not hide found entries or block joins while the master search session is active; preserve router-id attribution and registered-device behavior.
- Keep the Status live-broadcast and `/api/status` cached-snapshot contracts unchanged; `/api/status.pairingActive` reflects the authoritative master-owned search state whenever a status snapshot is built.

## Capabilities

### Modified Capabilities
- `web-console`: Add-device search dialog uses dedicated master-owned live search status and exposes STOP; Search/Search on extenders/STOP follow the master's command state.
- `device-registry`: Found-device list acceptance and rows follow master session activity instead of a single global join-closed flag.
- `router-interconnect`: Extender search commands become ordered, idempotent, repeated one-way commands that Extenders must obey and retry locally; Main does not require Extender state reports.

## Impact

- Host sources: `src/idf_host/HostDeviceSearch.cpp`, `include/HostDeviceSearch.h`, `src/idf_host/HostProductCrud.cpp`, `src/idf_host/HostProductApi.cpp`, `src/RouterInterconnect.cpp`, `include/RouterInterconnect.h`, `src/FoundDeviceList.cpp`, `include/FoundDeviceList.h`, and `include/Defines.h` (host build bump only).
- Operator UI: `data/index.html` (search dialog controls, polling and polling cleanup); simple-user `data/user.html` has no Add-device search dialog, so no matching UI path exists there.
- APIs: new `GET /api/devices/search/status`; existing `GET /api/status`, `/api/gateway/status`, `/api/devices/found`, `POST /api/devices/search`, and `POST /api/devices/search/stop` remain compatible. Existing interconnect `search_start`/`search_stop` payloads gain an optional command id with legacy payload handling; no new exchange type is required.
- No SPI protocol, SPI event, slave firmware, `zigbee-slave-radio` spec changes, or Extender state reports; the reset cycle is host-side command sequencing using existing close/open permit-join commands. No new persisted settings or export/restore changes. No simple-user UI changes. Apply bumps only the host build version by 1; the slave version stays unchanged.
