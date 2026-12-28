# Spec Delta

## MODIFIED Requirements

### Requirement: Multi-router search uses search_start and forwarded packets
When Main starts device search, it SHALL open search on the local radio and send `search_start` to all paired Extenders. Found devices SHALL appear from local joins and from forwarded `zigbee_packet` joins; Main SHALL stamp the source router id. Main SHALL send `search_stop` to Extenders when search ends early or is stopped, using the existing exchange formats.

#### Scenario: Remote found via forwarded join
- **WHEN** an Extender’s radio joins an unregistered IEEE during Main-driven search and forwards zigbee_packet
- **THEN** Main’s found table includes that IEEE and identifies the source Extender

#### Scenario: Search start fans out over interconnect
- **WHEN** the operator starts device search on Main while paired Extenders exist
- **THEN** Main sends `search_start` (with the search window seconds) to every paired Extender in addition to opening the local radio search window, independent of whether the local slave link is currently ready

#### Scenario: Search stop fans out over interconnect
- **WHEN** device search ends or is stopped on Main
- **THEN** Main sends `search_stop` to every paired Extender as well as closing the local join window

## ADDED Requirements

### Requirement: Search commands are sent once per action with bounded failure retry
Main SHALL attempt one existing `search_start` or `search_stop` exchange per paired Extender per operator action regardless of cached online state. On transport failure only, it MAY retry that exchange at most two times, 1 s apart; it SHALL NOT use periodic timers or short retry bursts and SHALL NOT require or accept Extender search state. Wire types, payloads, AEAD, and OK SHALL remain unchanged.

#### Scenario: Stale offline flag still attempts search start
- **WHEN** the operator starts search on Main and a paired Extender is reachable but its cached online flag is false
- **THEN** Main still enqueues the existing `search_start` exchange for that Extender instead of dropping it as peer-offline

#### Scenario: Stale offline flag still attempts search stop
- **WHEN** search is stopped on Main and a paired Extender’s cached online flag is false
- **THEN** Main still enqueues the existing `search_stop` exchange for that Extender

#### Scenario: Failed delivery retries are bounded
- **WHEN** a Main search exchange fails at transport
- **THEN** Main retries the same existing exchange at most two times with a 1 s spaced delay and then stops retrying

#### Scenario: No periodic resend while active
- **WHEN** a master search session stays active
- **THEN** Main does not send additional `search_start` packets to Extenders on periodic ticks before the session ends

#### Scenario: Interconnect wire format unchanged
- **WHEN** Main sends search start or stop and an Extender receives it
- **THEN** the exchange uses the existing message types, payload bytes, AEAD session, and OK reply without any new field or state report

### Requirement: Extender obeys search commands with local reset sequence
On receiving `search_start`, an Extender SHALL execute a local close-join command, wait 0.5 s without blocking, then open its local join window for the requested seconds, regardless of its previously believed join state. On `search_stop` it SHALL cancel any pending open and close its local join window. If its local slave is not ready, the Extender SHALL keep one desired command pending and issue it once ready instead of dropping it or reporting state to Main.

#### Scenario: Search start obeys close-pause-open
- **WHEN** an Extender receives `search_start` with seconds 180 while its local join window may already be open
- **THEN** it sends a close command to its local slave, waits 0.5 s, and then sends an open command for 180 s

#### Scenario: Search stop cancels pending open
- **WHEN** an Extender receives `search_stop` while a search start reset sequence is still in its 0.5 s pause or while its local window is open
- **THEN** it cancels the pending open and closes its local join window

#### Scenario: Extender command retained until local slave ready
- **WHEN** `search_start` or `search_stop` arrives while the Extender’s local slave link or Zigbee start is not ready
- **THEN** the Extender keeps one desired local command and sends the close/open sequence once the existing slave-ready state allows it, without spamming repeated SPI frames
