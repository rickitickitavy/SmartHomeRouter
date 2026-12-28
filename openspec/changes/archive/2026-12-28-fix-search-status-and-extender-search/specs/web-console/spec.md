# Spec Delta

## MODIFIED Requirements

### Requirement: Search follows the slave join window
Opening the pairing dialog SHALL NOT start pairing. Search and Search on extenders SHALL start only their own master-owned search session when clicked. While that search session or the local join window is active, both Search controls SHALL stay disabled; when the session or local join window ends, Search SHALL become enabled again even if the dialog stays open. Closing the dialog SHALL still stop search. Search status SHALL come from live master search state, not cached `/api/status`.

#### Scenario: Open does not search
- **WHEN** the operator opens Add device
- **THEN** the pairing dialog is visible and the slave join window is not started

#### Scenario: Search until slave ends
- **WHEN** the operator clicks Search and the resulting search session or local join window later ends
- **THEN** Search is enabled again without requiring the dialog to close

#### Scenario: Extenders-only search busy state
- **WHEN** the operator starts Search on extenders and the master search session is active
- **THEN** Search on extenders shows the busy state and both Search controls stay disabled until the session ends or search is stopped

## ADDED Requirements

### Requirement: Add-device search dialog uses live search status
The Add-device dialog SHALL read live master-owned search state from `GET /api/devices/search/status` instead of polling `GET /api/status`. The status SHALL report whether the master search session or local join window is active, the active mode (`all` or `extenders`), and any start error; it SHALL NOT require or report Extender search state. The dialog SHALL fetch status immediately on open and after start or stop and poll it while the dialog is open.

#### Scenario: Stale status cache does not affect the dialog
- **WHEN** the Devices section is open with no `/ws/status` client and the operator starts or stops search
- **THEN** the Search controls update from the live search-status response rather than the cached gateway status snapshot

#### Scenario: Closed dialog ignores stale responses
- **WHEN** the search dialog is closed and a status poll or start response from an older request arrives later
- **THEN** the late response does not reopen polling, change controls, or make search appear active

#### Scenario: No Extender state required
- **WHEN** one or more paired Extenders do not receive or apply a search command
- **THEN** the master status endpoint still reports only the master-owned session and local join-window state, without per-Extender search state

### Requirement: Closing the search dialog sends stop last
Closing the search dialog by Close, Escape, or overlay dismissal SHALL stop the master search session and command Extenders to stop search. If a start request is still in flight when the dialog closes, the stop request SHALL be sent only after that start request completes so stop is the last server operation, and the late start completion SHALL NOT restore the search UI or polling.

#### Scenario: Close during start in flight
- **WHEN** the operator clicks Search and immediately closes the dialog before the start request completes
- **THEN** the stop request is sent after the start completes, the dialog stays closed, and the server search session ends inactive

#### Scenario: Close stops extenders
- **WHEN** the operator closes the Add-device dialog while Search on extenders is active
- **THEN** the host sends the existing `search_stop` exchange to every paired Extender (with only the bounded transport failure retry if an attempt fails) and closes the local join window
