# Spec Delta

## ADDED Requirements

### Requirement: Status Web active connections opens a remote-IP dialog

On both operator and simple-user Status, clicking the **Web active connections** row SHALL open a dialog listing each active web connection's remote IP address, remote port, and connection kind/route (HTTP or WebSocket route such as devices, consoles, or interconnect). The dialog SHALL refresh while open, show an empty state when there are none, close on overlay pointer-down or Escape, and perform no settings writes.

#### Scenario: Operator opens web connections dialog

- **WHEN** an operator on Status clicks the **Web active connections** row while a browser at `192.168.4.20` has an open console WebSocket
- **THEN** a dialog opens listing that connection's remote IP `192.168.4.20` with its remote port and WebSocket route

#### Scenario: Simple-user page matches

- **WHEN** a simple user opens the account/Status tab and clicks **Web active connections**
- **THEN** the same remote-IP connection dialog opens with the same data as the operator page

#### Scenario: No active web connections

- **WHEN** the dialog is opened and the host reports zero active web connections
- **THEN** the dialog shows an empty-state message and no connection rows

#### Scenario: Dialog dismisses without writes

- **WHEN** the operator presses Escape or clicks the dimmed overlay outside the dialog
- **THEN** the dialog closes without changing settings and Status remains visible

#### Scenario: Multiple peers and routes are distinguishable

- **WHEN** web connections come from two different remote IP addresses and use both plain HTTP and a console WebSocket
- **THEN** the dialog lists both peers with their respective ports and connection kinds/routes

### Requirement: Web connection list endpoint is authenticated and additive

The host SHALL provide the active web connection details only to a signed-in console session and SHALL NOT change existing `/api/status` fields.

#### Scenario: Signed-out request rejected

- **WHEN** no valid console session requests the web connection details endpoint
- **THEN** the host rejects the request without returning remote connection details

#### Scenario: Existing status count remains

- **WHEN** a client reads `webActiveConnections` from `/api/status`
- **THEN** it still receives the same integer active-connection count as before this change


### Requirement: Simple-user console tabs use 20% smaller font

Simple-user console tab buttons (`.user-console-tabs .tab-btn`) SHALL use a font size 20% smaller than their current values: standard `0.75rem` (from `0.9375rem`) and Atlas `1.08rem` (from `1.35rem`). Operator-console tabs SHALL keep their existing font size, and simple-user tabs SHALL remain single-line and scrollable.

#### Scenario: Simple user standard theme tab size

- **WHEN** a simple user opens the control-console page in the standard theme
- **THEN** each simple-user tab label renders at `0.75rem` instead of `0.9375rem`

#### Scenario: Simple user Atlas theme tab size

- **WHEN** a simple user opens the control-console page in the Atlas UI theme
- **THEN** each simple-user tab label renders at `1.08rem` instead of `1.35rem`

#### Scenario: Operator tabs unchanged

- **WHEN** an operator opens the gateway console
- **THEN** operator tab labels keep their previous font size and layout
