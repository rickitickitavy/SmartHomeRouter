# console-connection-overlay Specification

## Purpose

Shows signed-in operators and simple users when the browser has lost the Mini-HA router HTTP or live WebSocket link, and when it is reconnecting, so stale live UI is not mistaken for a healthy connection.

## Requirements

### Requirement: Disconnected modal when link is down
While the user is signed in, when main HTTP reachability to the router fails or a required live WebSocket closes and is not open, the page MUST show a blocking modal titled **Disconnected** with a disconnected picture or icon. On the operator console page this keeps its existing immediate behavior. On the simple-user control page the modal SHALL appear ONLY after the page has been active (browser tab visible) and continuously disconnected for more than **5 seconds**.

#### Scenario: WebSocket closes while signed in
- **WHEN** a signed-in operator or simple user has a required live WebSocket that closes; the operator page shows the modal as before, while the simple-user page shows it after staying down while active for more than 5 seconds
- **THEN** the page shows the Disconnected modal with the disconnected picture or icon

#### Scenario: HTTP reachability fails while signed in
- **WHEN** a signed-in session’s main HTTP check to the router fails; the operator page shows the modal as before, while the simple-user page shows it after failing for more than 5 seconds while active
- **THEN** the page shows the Disconnected modal with the disconnected picture or icon

### Requirement: Reconnecting state on the same modal
While the signed-in page is actively trying to restore the lost HTTP or WebSocket link, the same modal MUST remain visible, MUST use a **RECONNECTING** picture or icon, and MUST show text that the UI is reconnecting to the router.

#### Scenario: Auto-reconnect after socket close
- **WHEN** a required live WebSocket has closed and the page schedules or runs reconnect
- **THEN** the modal shows the RECONNECTING picture or icon and reconnecting-to-router text

### Requirement: Modal clears when connectivity returns
When the signed-in page again has working main HTTP reachability and every required live WebSocket is open (or no live socket is required in that moment), the Disconnected / Reconnecting modal MUST hide without a full page reload.

#### Scenario: Socket reopens
- **WHEN** a previously closed required live WebSocket opens again and HTTP reachability is OK
- **THEN** the connection modal is hidden and live UI updates resume

### Requirement: Sign-out and firmware reboot wait are not this modal
Intentional sign-out MUST NOT show the Disconnected / Reconnecting modal. The existing firmware-reboot wait UI MUST remain the feedback during a joined firmware reboot wait, and the Maintenance reboot wait SHALL likewise be exempt; those waits MUST NOT be replaced by this connection modal.

#### Scenario: User signs out
- **WHEN** a signed-in user signs out successfully
- **THEN** the connection modal is not shown as the login form appears

#### Scenario: Firmware reboot wait active
- **WHEN** the operator console is in firmware reboot wait after an update apply
- **THEN** the firmware reboot wait UI is shown and the connection modal is not used for that wait

#### Scenario: Maintenance reboot wait active
- **WHEN** the operator confirms a Maintenance reboot and the reboot-wait dialog is active
- **THEN** the connection modal is not shown for the router outage during that wait

### Requirement: Simple-user five-second active-page outage grace
On the simple-user page only, the blocking Disconnected modal SHALL require more than 5 seconds of continuous disconnection while the browser page is active (visible). A hidden simple-user page MUST NOT show the modal or count hidden time toward the threshold; after the page becomes visible again, a fresh 5-second active grace SHALL apply before the modal may appear. The operator console SHALL keep its existing disconnect modal timing.

#### Scenario: Brief outage does not show modal
- **WHEN** a signed-in simple-user page loses HTTP or a required WebSocket and reconnects within 5 seconds while active
- **THEN** the blocking Disconnected modal is never shown

#### Scenario: Hidden tab does not count toward outage
- **WHEN** the simple-user page is hidden in another browser tab while the link is down and becomes active again
- **THEN** the 5-second active-page wait starts from when the page becomes active and the modal is not shown immediately

#### Scenario: Hidden page hides modal and inline icon
- **WHEN** the simple-user page becomes hidden while the outage indicator or modal is visible
- **THEN** both the modal and inline icon are hidden until the page is active again

#### Scenario: Operator keeps existing behavior
- **WHEN** the operator page loses HTTP or a required WebSocket
- **THEN** its existing disconnect modal behavior is unchanged by this change

### Requirement: Simple-user short disconnect shows an inline reconnect icon
During an active-page outage shorter than 5 seconds on the simple-user page (before the blocking modal threshold), the page SHALL show the same animated reconnecting icon used by the modal as a small overlay over the full-screen button, without blocking or dimming the rest of the page. The icon SHALL hide as soon as connectivity returns or when the modal appears.

#### Scenario: Short outage shows button overlay
- **WHEN** a signed-in simple-user page loses HTTP or a WebSocket and remains disconnected for less than 5 seconds while active
- **THEN** an animated reconnect icon overlays the full-screen button and no blocking modal is shown

#### Scenario: Reconnect hides short icon
- **WHEN** connectivity is restored before the 5-second threshold
- **THEN** the button overlay icon is hidden

#### Scenario: Five-second threshold escalates to modal
- **WHEN** the active-page outage continues past 5 seconds
- **THEN** the blocking Disconnected modal appears and the short-disconnect overlay is not shown beneath it

### Requirement: Simple-user control intents coalesce and replay after reconnect
While the simple-user page is in a short disconnected/reconnecting state, user control actions (device/covering/group commands and assigned automation/console actions) SHALL be retained in memory as desired-state intents per target and replayed sequentially after connectivity returns. Repeated actions on the same target SHALL collapse to the latest desired action; optimistic UI where supported MUST reflect the selected state while pending.

#### Scenario: Device control retained then sent
- **WHEN** a simple user presses a device control during a short disconnect and connectivity returns before the modal appears
- **THEN** the desired command is applied optimistically and sent to the router after reconnection

#### Scenario: Repeated taps collapse to final state
- **WHEN** a simple user taps the same On/Off control ON, OFF, then ON during one short disconnect
- **THEN** only the final ON intent is sent once after reconnection

#### Scenario: Distinct targets preserve order
- **WHEN** a simple user changes two different controls during the same short disconnect
- **THEN** their pending intents are sent sequentially in the order they were first recorded without waiting for one another's UI poll

#### Scenario: Unrelated requests are not queued
- **WHEN** GET polls, login/logout, theme saves, or file/streaming requests occur during the disconnect
- **THEN** they are not added to the pending control intents

### Requirement: Simple-user pending control intents are memory-only and bounded
The simple-user pending control intent map SHALL be bounded, SHALL NOT be persisted across page reload, and SHALL be cleared on sign-out or when the login form is shown. An HTTP failure response for a replayed intent SHALL remove that intent and refresh control state instead of retrying it; overflow SHALL be handled without unbounded growth.

#### Scenario: Reload or sign-out discards pending intents
- **WHEN** the simple-user page reloads or the user signs out with pending control intents
- **THEN** those intents are discarded without being sent

#### Scenario: Failed replay drops the intent
- **WHEN** a replayed control intent receives an HTTP error response
- **THEN** the intent is removed and the simple-user control state refreshes from the router

#### Scenario: Capacity cap
- **WHEN** the pending target map reaches its bounded capacity and another target is changed
- **THEN** memory stays bounded and the oldest or new intent is rejected/evicted consistently without breaking existing queued controls
