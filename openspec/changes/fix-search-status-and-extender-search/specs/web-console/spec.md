# Spec Delta

## MODIFIED Requirements

### Requirement: Search follows the slave join window
Opening the pairing dialog SHALL NOT start pairing on the slave. Search SHALL start the slave join window only when the operator clicks Search. While that window is open, Search SHALL stay disabled. When the slave join window ends, Search SHALL become enabled again even if the dialog stays open. Closing the dialog SHALL still stop pairing. While any master search session or local join window remains active, both Search controls and STOP SHALL follow the master-owned live search state rather than only the local slave window.

#### Scenario: Open does not search
- **WHEN** the operator opens Add device
- **THEN** the pairing dialog is visible and the slave join window is not started

#### Scenario: Search until slave ends
- **WHEN** the operator clicks Search and the slave join window later closes
- **THEN** Search is enabled again without requiring the dialog to close

#### Scenario: Master session keeps search active after local window closes
- **WHEN** Search was started in `all` mode, the local slave window ends, and the master search window is still active for Extenders
- **THEN** Search and Search on extenders stay disabled and STOP stays available until the master session ends or STOP is pressed

## ADDED Requirements

### Requirement: Add-device search status endpoint
Expose authenticated `GET /api/devices/search/status` returning live master-owned JSON: `active`, `mode` (`all`, `extenders`, or empty), `state` (`idle`, `active`, `stopping`, or `failed`), `error`, and `local.state` (`idle`, `pending`, `active`, `stopping`, or `failed`). It SHALL read the master search state, not the cached `/api/status` snapshot, MUST NOT require a `/ws/status` subscriber, and MUST NOT report Extender state. Callers without `addDevices` or `isAdmin` SHALL receive 403.

#### Scenario: Status is live with no Status socket open
- **WHEN** the operator is on Devices with no `/ws/status` client open and requests `/api/devices/search/status`
- **THEN** the response reports the current master-owned local search state rather than a stale `/api/status` snapshot

#### Scenario: Local search is reported from master state
- **WHEN** the operator clicks Search while the Status section is closed and the host accepts the local search request for a nonzero window
- **THEN** the status response reports `active:true`, mode `all`, local source pending during the close-pause-open reset, then active after the open command is accepted until join-closed, timer expiry, reset, or stop

#### Scenario: Extender search is reported from master command state
- **WHEN** the operator starts Search on extenders and the master accepts the command for a nonzero window
- **THEN** the status response reports mode `extenders` and `active:true` for the master-owned window without waiting for or requesting Extender search state

#### Scenario: Stop clears master search state
- **WHEN** STOP or dialog dismissal sends stop and the host accepts the stop command
- **THEN** the status response stops reporting active, and the dialog returns to idle controls from live status

#### Scenario: Unauthorised status request is refused
- **WHEN** a signed-in user without `addDevices` and without `isAdmin` requests `/api/devices/search/status`
- **THEN** the host responds 403 and does not start or stop search

#### Scenario: Start failure is reported
- **WHEN** a start request cannot be accepted (for example no paired Extenders for extenders-only search)
- **THEN** the request fails with an error and status does not report an active search session

### Requirement: Add-device dialog uses live master search state and STOP
The Add-device dialog SHALL drive its search buttons, busy mode, STOP control, and status text from the live master search-status endpoint, not from `/api/status` polling. Search and Search on extenders SHALL be disabled while the master reports `active`. STOP SHALL be shown and enabled while search is active, SHALL send `POST /api/devices/search/stop`, and SHALL reflect the server's live status rather than a local timer; Close, Escape, and overlay dismissal SHALL also stop search.

#### Scenario: Search busy without Status open
- **WHEN** Search is active and the Devices section (not Status) is open
- **THEN** the clicked Search button stays in its Searching state until the live master search status reports inactive

#### Scenario: Search on extenders busy from master state
- **WHEN** the operator starts Search on extenders and the master accepts the command
- **THEN** the Search on extenders button shows Searching and STOP is visible even though `/api/status` has no live socket

#### Scenario: STOP stops active search
- **WHEN** search is active and the operator presses STOP
- **THEN** the dialog posts stop and returns to idle controls after the live master search status reports the stop command accepted

#### Scenario: Close or dismissal still stops search
- **WHEN** search is active and the operator closes the dialog, presses Escape, or clicks outside the dialog
- **THEN** the host is asked to stop search and the dialog does not remain open

#### Scenario: Out-of-order status poll does not clear busy state
- **WHEN** a status poll response from before the start request arrives after the start request completes
- **THEN** the dialog ignores that stale response and keeps the busy state reported by the newer live status

#### Scenario: Start failure shows error and re-enables Search
- **WHEN** a start request fails with an error and live status reports no active search
- **THEN** the dialog shows the error, hides STOP, and re-enables Search and Search on extenders

### Requirement: Main resets local join window before opening search
When a search starts on Main, the host SHALL first send the close-join command to its local slave, wait a short pause (about 250 ms), and then send the open-join command for the new window in `all` mode. In `extenders` mode Main SHALL leave its local join window closed after the close step. A STOP or newer search start during the pause SHALL cancel the pending open. The local source SHALL report pending during the reset cycle and active only after the open command is accepted.

#### Scenario: Existing local window is closed before new open
- **WHEN** a local join window is already open and the operator starts a new Search in `all` mode
- **THEN** Main sends close-join, waits the short pause, and only then sends the new open-join command

#### Scenario: Extenders-only start closes old local window
- **WHEN** a local join window is open and the operator starts Search on extenders
- **THEN** Main sends close-join and leaves the local window closed while commanding Extenders

#### Scenario: Stop during reset pause cancels open
- **WHEN** STOP is pressed while Main is waiting between close-join and open-join
- **THEN** Main does not send the open-join command and reports the local source closed

#### Scenario: Newer search during reset pause cancels old open
- **WHEN** a newer Search start arrives while Main is waiting between close-join and open-join for an earlier start
- **THEN** the earlier pending open is canceled and only the newer search's reset-and-open cycle runs
