# Spec Delta

## ADDED Requirements

### Requirement: Hardware sets Status minimum broadcast interval
System → Hardware SHALL show **Status min interval broadcast (ms)** immediately after **WS live broadcast rate limit (ms)** as an integer 100–10000 milliseconds (default 1000), editable only by `isAdmin` and hidden on Extender. GET/POST `/api/hardware` SHALL round-trip `statusBroadcastMinIntervalMs`; POST rejects values outside 100–10000 with 400, omitted values keep stored/default, and export/restore plus full backup/restore include it with restore clamping to 100–10000.

#### Scenario: Field appears after WS broadcast rate limit
- **WHEN** an admin opens System → Hardware
- **THEN** **Status min interval broadcast (ms)** appears immediately after **WS live broadcast rate limit (ms)** and shows the stored value (default 1000 if never saved)

#### Scenario: Save round-trips Status interval
- **WHEN** the admin sets **Status min interval broadcast (ms)** to 5000 and saves Hardware
- **THEN** GET `/api/hardware` returns `statusBroadcastMinIntervalMs` as 5000

#### Scenario: Out-of-range Status interval rejected on save
- **WHEN** POST `/api/hardware` sends `statusBroadcastMinIntervalMs` 99 or 10001
- **THEN** the host responds 400 and does not change the stored value

#### Scenario: Export and restore include Status interval
- **WHEN** an admin exports settings, then restores a file whose `hardware` contains `statusBroadcastMinIntervalMs` 90000
- **THEN** the export includes the setting and restore stores the clamped value 10000

#### Scenario: Full backup restore includes Status interval
- **WHEN** a full backup archive is restored and its `hardware` contains `statusBroadcastMinIntervalMs`
- **THEN** the restored host applies that value with the same clamp behavior as settings restore

#### Scenario: Extender Hardware hides Status interval
- **WHEN** network role is Extender and an admin opens System → Hardware
- **THEN** **Status min interval broadcast (ms)** is hidden with the other non-allow-list Hardware fields

### Requirement: Status collection runs only with subscribed clients
The host SHALL NOT collect or build gateway status for the Status service while no `/ws/status` client is subscribed; idle work is limited to checking the client table. When a client connects, normal status collection and snapshot/broadcast delivery resume on the host task.

#### Scenario: No subscribers means no status collection
- **WHEN** no `/ws/status` client is subscribed
- **THEN** the host skips status collection and build work on its status service tick, and `/api/status` compatibility returns only the latest cached snapshot (or its existing unavailable response if none exists)

#### Scenario: Connecting resumes collection
- **WHEN** a `/ws/status` client connects
- **THEN** status collection resumes on the host task and the client receives its unsolicited full snapshot

## MODIFIED Requirements

### Requirement: Status card uses live /ws/status patches
The operator Status card and the simple-user account/Status card SHALL receive live status through the router-broadcast `/ws/status` WebSocket instead of periodic `GET /api/status` polling or client status requests. On connect or reconnect the host SHALL push an unsolicited full snapshot with the same top-level fields as gateway status; after that the host SHALL automatically broadcast only top-level fields whose values changed to all open `/ws/status` clients according to the configured minimum broadcast interval. Status SHALL merge each snapshot or patch into its last payload and update values in place without rebuilding the card.

#### Scenario: Opening Status opens the live socket
- **WHEN** an operator (including a base user) opens the Status section or a simple user opens the account/Status tab
- **THEN** the page opens `/ws/status`, sends no data request, and does not poll `GET /api/status` on a timer while the live socket is healthy

#### Scenario: Full snapshot on connect and reconnect
- **WHEN** a Status card connects or reconnects to `/ws/status`
- **THEN** the host pushes a full status snapshot as the first message without waiting for a client request, containing the current gateway status fields, and Status renders those values

#### Scenario: Subsequent messages contain only changed fields
- **WHEN** a status value changes after the snapshot and another status value does not change
- **THEN** the next `/ws/status` patch contains the changed top-level field and omits the unchanged field

#### Scenario: Host broadcasts changed fields to all open Status clients
- **WHEN** a status value changes while two browsers have `/ws/status` open
- **THEN** both clients receive the same changed-only broadcast patch

#### Scenario: Patch updates values in place
- **WHEN** the Status card receives a patch for heapFreeKb and psramFreeKb
- **THEN** only those displayed values update and the existing Status group structure and value nodes remain

#### Scenario: Updates arrive within the existing refresh cadence
- **WHEN** Status is open, **Status min interval broadcast (ms)** is N milliseconds, and status values change
- **THEN** changed-only patches are delivered no more often than every N milliseconds, coalescing changes inside the interval into the next broadcast; when nothing changed, no patch is required and WebSocket liveness continues

#### Scenario: Leaving Status closes the live socket
- **WHEN** the operator leaves the Status section or a simple user leaves the account/Status tab
- **THEN** the Status `/ws/status` socket is closed and no status feed request is made until that Status surface is opened again

#### Scenario: Disconnect keeps last good values and shows an error
- **WHEN** `/ws/status` disconnects or fails to deliver a snapshot
- **THEN** Status keeps the last good values, shows a status-unavailable indication, and reconnects; it does not render an all-em-dash empty status without an error indication

#### Scenario: Operator and simple-user Status behave the same
- **WHEN** an operator keeps Status open and a simple user keeps the account/Status tab open
- **THEN** both pages use the same `/ws/status` snapshot/patch broadcast behavior and update without a full page reload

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
- **WHEN** several status fields change between broadcast intervals
- **THEN** the host coalesces them into one changed-only broadcast patch instead of queueing one unbounded frame per change

#### Scenario: Status updates do not corrupt concurrent WebSocket traffic
- **WHEN** Status patches are broadcast while device, console, or interconnect WebSocket traffic is active
- **THEN** frames arrive unmangled and connected clients remain connected
