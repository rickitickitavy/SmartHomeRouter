# Spec Delta

## ADDED Requirements

### Requirement: Status card uses live /ws/status patches
The operator Status card and the simple-user account/Status card SHALL receive live status through a `/ws/status` WebSocket instead of periodic `GET /api/status` polling. On connect or reconnect the host SHALL send a full snapshot with the same top-level fields as gateway status; after that it SHALL send only top-level fields whose values changed. Status SHALL merge each snapshot or patch into its last payload and update values in place without rebuilding the card.

#### Scenario: Opening Status opens the live socket
- **WHEN** an operator opens the Status section or a simple user opens the account/Status tab
- **THEN** the page opens `/ws/status` and does not poll `GET /api/status` on a timer while the live socket is healthy

#### Scenario: Full snapshot on connect and reconnect
- **WHEN** a Status card connects or reconnects to `/ws/status`
- **THEN** the first message is a full status snapshot containing the current gateway status fields and Status renders those values

#### Scenario: Subsequent messages contain only changed fields
- **WHEN** a status value changes after the snapshot and another status value does not change
- **THEN** the next `/ws/status` patch contains the changed top-level field and omits the unchanged field

#### Scenario: Patch updates values in place
- **WHEN** the Status card receives a patch for heapFreeKb and psramFreeKb
- **THEN** only those displayed values update and the existing Status group structure and value nodes remain

#### Scenario: Updates arrive within the existing refresh cadence
- **WHEN** Status is open and a status value changes
- **THEN** the change is delivered by `/ws/status` within 2 seconds; when nothing changed, no patch is required and WebSocket liveness continues

#### Scenario: Leaving Status closes the live socket
- **WHEN** the operator leaves the Status section or a simple user leaves the account/Status tab
- **THEN** the Status `/ws/status` socket is closed and no status feed request is made until that Status surface is opened again

#### Scenario: Disconnect keeps last good values and shows an error
- **WHEN** `/ws/status` disconnects or fails to deliver a snapshot
- **THEN** Status keeps the last good values, shows a status-unavailable indication, and reconnects; it does not render an all-em-dash empty status without an error indication

#### Scenario: Operator and simple-user Status behave the same
- **WHEN** an operator keeps Status open and a simple user keeps the account/Status tab open
- **THEN** both pages use the same `/ws/status` snapshot/patch merge behavior and update without a full page reload

### Requirement: Status generation and WebSocket sends are asynchronous and bounded
The host SHALL collect gateway status off the httpd worker task and queue `/ws/status` deliveries asynchronously with owned payloads, bounded per-client buffering, and fail-close for stalled or failed clients. A status build, slow Status client, or status send SHALL NOT block the httpd worker, other HTTP requests, or other WebSocket endpoints in exclusive mode.

#### Scenario: Status collection runs outside httpd
- **WHEN** the host updates the Status snapshot while the Status card is open
- **THEN** the status collection and diff work runs in a host-side task rather than inside an HTTP request handler

#### Scenario: Other requests stay responsive during status work
- **WHEN** a status snapshot or patch is being produced or sent
- **THEN** unrelated HTTP requests and existing WebSocket ping/pong handlers continue to be served without waiting for the status build

#### Scenario: Slow or dead Status client is closed
- **WHEN** a Status WebSocket client stops consuming frames long enough to hit the bounded send/queue limit
- **THEN** the host closes that client and removes it from the Status client list without blocking other Status clients or other WebSockets

#### Scenario: Bursts are coalesced
- **WHEN** several status fields change between delivery ticks
- **THEN** the host coalesces them into one changed-only patch per client or next tick instead of queueing one unbounded frame per change

#### Scenario: Status updates do not corrupt concurrent WebSocket traffic
- **WHEN** Status patches are sent while device, console, or interconnect WebSocket traffic is active
- **THEN** frames arrive unmangled and connected clients remain connected

### Requirement: Status live updates do not modify historical storage
Producing and streaming Status updates SHALL treat historical storage as read-only. The change SHALL NOT modify the history slab, history PSRAM allocation or settings (`historyMaxSizeKiB`, `historyEntrySize`, retention), history snapshot files, or history persistence behavior.

#### Scenario: Status streaming leaves historical storage unchanged
- **WHEN** a Status card connects, receives snapshots and patches, and disconnects
- **THEN** the configured history slab size, history settings, history persistence, and stored history samples remain unchanged

### Requirement: Gateway status HTTP endpoints stay compatible
`GET /api/status` and `GET /api/gateway/status` SHALL remain available and return the same top-level JSON field set for existing external consumers. They SHALL serve the latest cached host status snapshot rather than rebuilding the full gateway status document inside the httpd request handler.

#### Scenario: Compatibility status request still works
- **WHEN** a client requests `GET /api/status` or `GET /api/gateway/status`
- **THEN** the response contains the same status field names and values as before this change

#### Scenario: Compatibility status request does not run the heavy builder on httpd
- **WHEN** a client requests `GET /api/status` while another request or WebSocket is active
- **THEN** the HTTP handler serves the cached snapshot instead of running the full status collection on the httpd worker task

## MODIFIED Requirements

### Requirement: Simple user account tab shows Status
A simple user’s control-console page SHALL show the live Status summary on the account tab named by the signed-in user name. Status SHALL appear after Theme and Sign out on that tab. Status widgets on that page SHALL use a single column. Status SHALL obtain values from the gateway status feed using the same `/ws/status` live-update algorithm as the operator Status section and SHALL NOT contain settings forms that write configuration.

#### Scenario: Simple user opens account tab
- **WHEN** a simple user opens the tab named by their user name
- **THEN** the tab shows Theme, Sign out, and the Status groups in one column below them

#### Scenario: Status updates without card rebuild blink
- **WHEN** the account/Status tab stays open across successive `/ws/status` snapshots and patches
- **THEN** Status group structure remains and values update in place without recreating the Status card each update

### Requirement: Simple-user Status refresh matches operator Status
While a simple user’s account/Status tab is visible, Status SHALL use the same live `/ws/status` snapshot and changed-only patch algorithm as the operator Status section, applying updates into the existing Status value nodes in place. The Status live socket SHALL run only while that Status surface is visible and SHALL close when the user leaves it (for example switches to a console tab), matching operator start/stop when leaving the Status section.

#### Scenario: Same cadence while Status visible
- **WHEN** a simple user keeps the account/Status tab open and an operator keeps the Status section open
- **THEN** both pages receive `/ws/status` snapshot and patch updates on the same cadence and update displayed Status values without a full page reload

#### Scenario: Polling stops off Status
- **WHEN** a simple user leaves the account/Status tab for a console tab
- **THEN** the Status `/ws/status` socket closes and no status feed request is made until that Status tab is opened again

### Requirement: Status shows live values when the gateway status API succeeds
When a `/ws/status` snapshot or patch is received, or `GET /api/status` (or `/api/gateway/status`) returns a successful JSON status payload, Status on both the operator page and the simple-user page MUST render the payload’s numeric and string fields instead of em dashes. For a patch, received fields merge into the last full payload; omitted fields keep their previous values. Em dash placeholders remain only for fields the payload omits or marks unavailable (as today for absent PSRAM, etc.).

#### Scenario: Successful status poll fills Free memory
- **WHEN** Status is open and a successful `/ws/status` snapshot, `/ws/status` patch, or status HTTP payload includes free heap/PSRAM figures
- **THEN** Free memory rows show those figures rather than **—**; for a patch, values not present in the patch keep their previous values

#### Scenario: Status API OOM is distinguishable from empty telemetry
- **WHEN** the status endpoint fails with Out of memory / HTTP 507 or the live status stream fails to deliver status data
- **THEN** the console MUST NOT look like a successful empty status solely by filling every row with **—** without any error indication (operator-visible error, banner, or retained last-good values are acceptable)

### Requirement: Console recovers live links when the page becomes active
While the operator is signed in, when the console page becomes visible or shown again after being hidden or suspended, the console MUST ensure every live WebSocket that is supposed to be running is open or connecting, and MUST reopen any that are closed or otherwise not usable. After recovery, the signed-in UI MUST resume receiving router live events without requiring a full page reload. This includes the Status `/ws/status` socket when Status is the active surface.

#### Scenario: Devices live socket after tab returns

- **WHEN** the operator is signed in with devices live updates wanted, the tab was hidden long enough that the devices WebSocket closed, and the tab becomes visible again
- **THEN** the console reopens the devices live WebSocket and the Devices UI receives subsequent live updates from the router

#### Scenario: Consoles live socket after tab returns

- **WHEN** the operator is signed in with consoles live updates wanted, the consoles WebSocket is not open, and the page becomes active again
- **THEN** the console reopens the consoles live WebSocket and consoles/users/place live reloads resume

#### Scenario: Status live socket after tab returns

- **WHEN** the operator is signed in with the Status section active, the Status `/ws/status` socket closed while the tab was hidden, and the page becomes visible again
- **THEN** the console reopens `/ws/status`, receives a full snapshot, and Status resumes live updates without a full page reload

#### Scenario: Already healthy sockets stay up

- **WHEN** the page becomes active and every wanted live WebSocket is already open or connecting
- **THEN** the console does not tear those sockets down solely because the page became active

### Requirement: Console restarts wanted timers when the page becomes active

While the operator is signed in, when the console page becomes visible or shown again after being hidden or suspended, the console MUST ensure wanted interval timers (session watch and active section polls such as log, automation list, and pairing/found polls when those flows are active) are running again if they had stopped, and MUST trigger an immediate refresh for those active live views so the UI catches up after missed ticks. Status live updates are restored through the `/ws/status` live-socket recovery rule rather than an interval poll.

#### Scenario: Status poll resumes after background

- **WHEN** the operator is signed in with Status active, the tab was backgrounded, and the page becomes visible again
- **THEN** the Status `/ws/status` live socket is running, receives a full snapshot, and the Status panel refreshes from the router without a full page reload

#### Scenario: Session watch remains after activation

- **WHEN** the operator is signed in, session watch was wanted, and the page becomes active again
- **THEN** the session-alive watch timer is running

#### Scenario: Login page does not start live recovery

- **WHEN** the login form is shown (no signed-in session) and the page becomes visible again
- **THEN** the console does not open live WebSockets or start signed-in poll timers
