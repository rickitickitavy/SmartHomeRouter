# Spec Delta

## REMOVED Requirements

### Requirement: Search waits for applied permit-join result
**Reason**: The shared `SpiEvtCmdResult` event is also used by ZCL command acknowledgements and cannot reliably identify a permit-join result without changing the interchip protocol. The host must not depend on live slave state feedback to report search; it issues ordered close/open commands and the slave obeys them.
**Migration**: Use the existing `SpiCmdPermitJoin` close (`0` seconds) and open commands with the existing `SpiEvtJoinClosed` event for local window tracking. No SPI command, event, acknowledgement, or slave firmware change is required.

## ADDED Requirements

### Requirement: Local search open uses close-pause-open sequence
When Main opens a local search window or an Extender host obeys `search_start`, the host SHALL use the existing SPI permit-join command in this order: send close (`0` seconds), wait 0.5 s without blocking HTTP, host-service, or SPI tasks, then send open with the search window seconds. The host SHALL do this regardless of previously believed local join state. Search on extenders SHALL close the local window without reopening it; stop SHALL cancel any pending open and close.

#### Scenario: New search closes then opens after pause
- **WHEN** Main starts Search or an Extender receives `search_start`
- **THEN** the local host sends `SpiCmdPermitJoin` with 0 seconds, waits 0.5 s non-blockingly, and sends `SpiCmdPermitJoin` with the window seconds

#### Scenario: Extenders-only search closes local window only
- **WHEN** Main starts Search on extenders
- **THEN** the local host sends a close permit-join command and does not send a local open command

#### Scenario: Stop cancels staged open
- **WHEN** search is stopped during the 0.5 s pause before the open command
- **THEN** the host cancels the pending open without sending it and closes the local window if it was open

### Requirement: Local search commands wait for existing slave-ready state
The host SHALL NOT enqueue a search permit-join close or open command until its existing SPI bring-up state is normal and its existing tracked slave Zigbee-started state is true. While that state is not ready, the host SHALL retain at most one desired local search command and issue the close-pause-open sequence once ready without sending repeated frames. The SPI protocol and slave firmware SHALL remain unchanged.

#### Scenario: Search requested before local slave is ready
- **WHEN** search start or an Extender `search_start` arrives before the local slave is ready for permit-join
- **THEN** the host holds the single desired sequence and sends close, pausing 0.5 s, then open after the existing readiness state becomes true

#### Scenario: No repeated frames while waiting
- **WHEN** the local slave remains not ready while a search command is pending
- **THEN** the host does not send repeated permit-join frames and sends each step at most once when accepted

### Requirement: Host search command state is serialized across tasks
The host SHALL keep local search command state and found-list acceptance under one serialization boundary shared by HTTP, interconnect, SPI-event, and host-service contexts. Overlapping start, stop, or newer start requests SHALL resolve to the newest desired state without interleaving or duplicating close/open permit-join frames. SPI-event callbacks SHALL NOT enqueue search sequences directly; only the single host search sequencer task SHALL enqueue the ordered sequence.

#### Scenario: Overlapping start and stop resolve to newest state
- **WHEN** a search start request overlaps with a stop or newer start request and a local join-closed event
- **THEN** the host applies only the newest desired sequence, sends permit-join frames in order without duplicates, and reports the matching final search status

#### Scenario: SPI event does not race the sequence owner
- **WHEN** a SPI event arrives while the host is waiting in the 0.5 s reset pause
- **THEN** the event updates local window state without enqueueing another search sequence or corrupting the pending command

#### Scenario: Found-list reads do not race join updates
- **WHEN** the found-devices API reads the list while a local or Extender join/join-closed event is processed
- **THEN** the response is a consistent list and acceptance state without use-after-free or lost updates

### Requirement: Search status does not wait for shared command-result acknowledgement
The host SHALL track its local search window from its accepted close/open command sequence and the existing `SpiEvtJoinClosed` event, and SHALL NOT wait for or depend on a shared `SpiEvtCmdResult` acknowledgement. A forwarded Extender join-closed event SHALL NOT change the host’s local window state.

#### Scenario: Enqueue does not require CmdResult
- **WHEN** the host enqueues the local close or open permit-join command
- **THEN** the host updates its local search sequence state from command acceptance without waiting for `SpiEvtCmdResult`

#### Scenario: Local join-closed ends local window state
- **WHEN** the local slave reports `SpiEvtJoinClosed`
- **THEN** the host marks its local join window inactive

#### Scenario: Forwarded Extender join-closed does not clear main local state
- **WHEN** Main receives a forwarded `SpiEvtJoinClosed` from a paired Extender while Main’s local join window is active
- **THEN** Main keeps its local join window state unchanged
