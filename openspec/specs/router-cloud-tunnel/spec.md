# router-cloud-tunnel Specification

## Purpose

Maintains the router's single outbound authenticated WebSocket-over-TLS connection to one
cloud, publishes bounded router and device state/events, executes authorized console
action/login RPCs, and supplies persisted connection settings for remote access.

## Requirements

### Requirement: Cloud tunnel uses outbound WSS with mandatory TLS verification
When cloud connection is configured and enabled, the router SHALL connect outbound to the
configured cloud HTTPS/WSS endpoint and SHALL NOT open any inbound port or listener for
cloud access. It SHALL verify the server certificate chain and hostname/IP before sending
enrollment or application data; plaintext `ws://` and unverified TLS SHALL be rejected. When
a self-signed certificate was explicitly pinned during onboarding, only that exact pin is
accepted.

#### Scenario: Valid certificate connects
- **WHEN** the cloud endpoint presents a certificate valid for its configured hostname or IP under the bundled CA store
- **THEN** the router establishes the WSS connection

#### Scenario: Untrusted certificate fails closed
- **WHEN** the cloud endpoint presents an untrusted, mismatched, or expired certificate
- **THEN** the router closes the connection without sending the enrollment secret or state

#### Scenario: Plaintext WebSocket is rejected
- **WHEN** the configured cloud URL uses `ws://` or lacks TLS verification
- **THEN** the router refuses to connect and reports a configuration error

#### Scenario: No inbound listener is opened
- **WHEN** the cloud tunnel is enabled
- **THEN** the router exposes no new inbound listening port for cloud traffic

#### Scenario: Missing trustworthy clock fails closed
- **WHEN** the router cannot validate certificate validity because its wall clock is not trustworthy
- **THEN** the tunnel does not connect until time is valid and retries without bypassing verification

### Requirement: Tunnel authenticates router before accepting traffic
The router SHALL store the cloud-assigned router id and enrollment secret and authenticate
with that enrollment as the first tunnel step after TLS. The secret MUST NOT appear in URLs,
query strings, or logs. The router SHALL NOT publish state or accept command RPCs until the
cloud confirms authentication, and SHALL close the connection if authentication is rejected
or revoked.

#### Scenario: Valid enrollment authenticates
- **WHEN** the router connects with its stored router id and enrollment secret
- **THEN** the cloud confirms authentication and the tunnel becomes ready

#### Scenario: Revoked or wrong enrollment is closed
- **WHEN** the cloud rejects the enrollment as unknown or revoked
- **THEN** the router closes the connection without sending state or accepting commands and reports an authentication error

#### Scenario: Secret is not exposed in logs or URLs
- **WHEN** the tunnel connects, reconnects, fails, or logs status
- **THEN** the enrollment secret is absent from request URLs and log output

### Requirement: Tunnel negotiates protocol and UI compatibility
On tunnel authentication the router SHALL send its host firmware version, console UI asset
version/hash, and protocol version. The cloud SHALL respond with the selected protocol and
UI compatibility status. If protocol or UI versions are incompatible, the router/cloud SHALL
refuse state/RPC traffic and expose an actionable incompatible-cloud state; the router local
console SHALL remain usable.

#### Scenario: Compatible handshake succeeds
- **WHEN** a router whose protocol and UI asset version are supported authenticates
- **THEN** the cloud acknowledges the protocol and UI compatibility and the tunnel becomes ready for state/RPC

#### Scenario: Protocol mismatch refused clearly
- **WHEN** the router and cloud do not share a supported protocol version
- **THEN** the connection is closed with an incompatible-protocol status and no state/RPC is exchanged as if compatible

#### Scenario: Missing UI asset pack reported
- **WHEN** the protocol is supported but the cloud has no UI asset pack for the router's UI asset version
- **THEN** the router/cloud reports an incompatible/update-required UI state and does not mix UI versions

#### Scenario: Local console unaffected by compatibility failure
- **WHEN** a cloud compatibility mismatch prevents the tunnel from becoming ready
- **THEN** the router's local LAN console continues working with its embedded UI

### Requirement: One router connects to only one cloud
The router SHALL store at most one cloud endpoint, router id, and enrollment secret and
SHALL maintain at most one active WSS cloud connection. Provisioning or onboarding a
different cloud SHALL replace the existing cloud connection configuration and stop the old
tunnel first; no second simultaneous cloud connection SHALL be created.

#### Scenario: Only one active tunnel
- **WHEN** the router has cloud connectivity configured
- **THEN** it maintains at most one outbound cloud WSS connection to the stored endpoint

#### Scenario: Re-onboarding replaces the cloud
- **WHEN** an admin onboards the router to a different cloud endpoint
- **THEN** the old tunnel is stopped and the stored endpoint, router id, and enrollment secret are replaced rather than added as a second cloud

#### Scenario: Replacing cloud config does not leave old tunnel running
- **WHEN** new cloud provisioning succeeds
- **THEN** no connection attempts continue to the previously configured cloud endpoint

### Requirement: Router publishes live state and events for cloud UI
While connected, the router SHALL publish a bounded initial state snapshot and coalesced
updates/events covering router identity/firmware, status, device registry, sensor/device
state, and reportable values needed by the cloud-hosted console. Snapshots MUST be
size-bounded, contain no passwords, hashes, camera credentials, Wi-Fi credentials, SSH
material, or enrollment secrets, and never block the host service loop.

#### Scenario: Connect sends initial state
- **WHEN** the tunnel authenticates
- **THEN** the router publishes an initial bounded state snapshot with router metadata, device registry, and current device/sensor states

#### Scenario: State change publishes update
- **WHEN** a registered device's reported state changes while connected
- **THEN** the router coalesces the change and publishes an update within the bounded interval

#### Scenario: Oversized state is bounded
- **WHEN** router state exceeds the snapshot bound
- **THEN** the snapshot is truncated deterministically to fit the bound and carries a truncation flag

#### Scenario: Empty device set still publishes state
- **WHEN** no device or sensor state is available
- **THEN** the router publishes a valid snapshot with router metadata and an empty device set

#### Scenario: State contains no secrets
- **WHEN** a snapshot or update is built and sent
- **THEN** it contains no user password hashes, camera credentials, Wi-Fi credentials, SSH material, or enrollment secret

### Requirement: Cloud can run console actions through bounded RPC
The cloud SHALL be able to send bounded request/response messages for console actions,
settings changes, device or automation commands, and router login/logout/remember-me proof
handling. The router SHALL execute only operations supported by the local console under
the router session and RBAC rights, return a bounded result with resulting state/events,
and reject malformed, oversized, unauthenticated, or unauthorized requests without applying
changes.

#### Scenario: Router login succeeds over tunnel
- **WHEN** the cloud sends router login credentials over an authenticated tunnel
- **THEN** the router validates them against its users table and returns the resulting session/rights or a login failure

#### Scenario: Authorized action applies
- **WHEN** the cloud sends a valid command for a router session that has the required role or right
- **THEN** the router applies the action through the same local console logic used locally and returns success plus resulting state/events

#### Scenario: Unauthorized or logged-out action rejected
- **WHEN** the cloud sends an action without a valid router session or with insufficient rights
- **THEN** the router rejects the request with an error and applies no change

#### Scenario: Malformed or oversized RPC rejected
- **WHEN** the cloud sends an unknown operation, malformed payload, or payload exceeding the message bound
- **THEN** the router rejects it safely without changing state or crashing

### Requirement: Router login RPC supports remembered base-user sessions
The router SHALL support router login RPC for password credentials and, for router simple
users (the router role used by cloud base users), SHALL offer the existing remember-me proof
on login and accept that proof to restore a router session. Router remember-me rules remain
unchanged: roles that ignore remember-me (including admin) SHALL NOT receive or accept a
remembered session; proofs SHALL be invalidated on router password change or block.

#### Scenario: Simple-user login returns remember-me proof
- **WHEN** the cloud sends a valid router simple-user login with remember-me requested over the authenticated tunnel
- **THEN** the router returns a router-issued remember-me proof and the resulting session/rights

#### Scenario: Remember-me proof restores router session
- **WHEN** the cloud sends a valid router simple-user remember-me proof over the authenticated tunnel
- **THEN** the router validates it and returns the restored session/rights without the password

#### Scenario: Admin remember-me is ignored
- **WHEN** the cloud requests remember-me for a router user with an admin-inclusive role that ignores remember-me
- **THEN** the router does not issue or accept a remembered session for that user

#### Scenario: Router password change or block invalidates proof
- **WHEN** the router user's password changes or the user is blocked, and the cloud later presents an old proof
- **THEN** the router rejects the proof and the cloud must prompt for login again

### Requirement: Tunnel resources are bounded and preserve local responsiveness
The cloud tunnel SHALL use one outbound socket and bounded message, frame, and queue sizes
with fixed concurrency limits and no HTTP, CSS/JS, or API reverse proxying, loopback proxy
streams, or per-stream windows. Slow or heavy tunnel traffic MUST NOT block the host service
loop or local HTTP, Zigbee, or MQTT work.

#### Scenario: Oversized frame or message is rejected
- **WHEN** the tunnel peer sends a frame or message larger than the configured bound
- **THEN** the router handles it safely without allocating an unbounded buffer or crashing

#### Scenario: Queue limit is enforced
- **WHEN** inbound or outbound tunnel messages exceed the bounded queue capacity
- **THEN** excess work is rejected or dropped according to the protocol without resetting the host or affecting local clients

#### Scenario: No HTTP proxy or loopback stream target is exposed
- **WHEN** a cloud request asks the router to act as an HTTP proxy or open a raw stream to a host/port
- **THEN** the router rejects the request and opens no socket to the requested target

#### Scenario: Local console stays responsive under tunnel load
- **WHEN** a cloud client is transferring a large state update or action payload over the tunnel
- **THEN** local LAN HTTP requests and host services continue to respond

### Requirement: Cloud tunnel stays within router memory budget
With one WSS connection using 4 KiB TLS records and default WebSocket buffers, the router
SHALL keep mbedTLS/TLS allocations in internal RAM and use no more than about 50 KiB
additional internal RAM at peak and no more than about 128 KiB PSRAM for bounded state/RPC
queues and snapshots. Dynamic TLS buffers are not required.

#### Scenario: S3 full-load connection stays within budget
- **WHEN** an S3 host operating at its normal full load connects the cloud tunnel and handles a state transfer
- **THEN** measured additional internal RAM stays within the documented peak budget and PSRAM use stays within the documented bound

#### Scenario: TLS memory stays internal
- **WHEN** the cloud WSS connection is established
- **THEN** mbedTLS and TLS buffers are allocated from internal RAM, not PSRAM

#### Scenario: One socket and no stream windows
- **WHEN** cloud browser sessions are active through the cloud
- **THEN** the router uses one outbound WSS socket and does not allocate per-HTTP-connection stream windows

### Requirement: Tunnel reconnects automatically with backoff and heartbeat
The router SHALL connect when cloud is configured and enabled, Wi-Fi STA has connectivity,
and TLS validation is possible. On drop it SHALL reconnect with bounded exponential backoff
and jitter; it SHALL send heartbeats, detect a dead tunnel, mark itself offline, and retry.
It MUST NOT create duplicate concurrent tunnel connections or block boot and host services.

#### Scenario: Router connects after boot
- **WHEN** the router boots with a stored enabled cloud connection and usable STA connectivity
- **THEN** it establishes one tunnel connection without blocking console or Zigbee startup

#### Scenario: Drop reconnects with backoff
- **WHEN** an established tunnel disconnects unexpectedly
- **THEN** the router marks the connection offline and retries with increasing bounded backoff and jitter

#### Scenario: Heartbeat detects dead tunnel
- **WHEN** heartbeats stop being answered while the TCP connection remains open
- **THEN** the router tears down the stale tunnel, marks itself offline, and reconnects

#### Scenario: No STA connectivity waits
- **WHEN** the router is in AP-only mode or STA has no connectivity
- **THEN** no tunnel connection is attempted until connectivity returns

### Requirement: Cloud connection status is visible and manageable in the router console
The admin-only **Cloud** tab in the Interconnection section SHALL display enabled/disabled
state, cloud endpoint, router name/id, connection state (disabled, connecting, connected,
offline, error), last connected or attempt time, and last error, refreshed without a manual
page reload. Admin SHALL be able
to enable/disable the tunnel and request reconnect; disabling stops the tunnel while keeping
stored configuration. These runtime fields are excluded from settings.

#### Scenario: Connected status is shown
- **WHEN** the admin opens Interconnection → Cloud tab while the tunnel is connected
- **THEN** it shows the cloud endpoint, router identity, and connected state

#### Scenario: Disconnect shows offline and error
- **WHEN** the tunnel drops and a reconnect is pending
- **THEN** the section shows an offline/connecting state and the last error

#### Scenario: Disable and re-enable
- **WHEN** the admin disables the cloud connection and later re-enables it
- **THEN** the tunnel stops on disable and reconnects automatically on enable using the stored enrollment

### Requirement: Unlinking cloud forgets enrollment and revokes when possible
Admin SHALL be able to unlink the cloud connection after an explicit confirmation. Unlinking
SHALL stop the tunnel, delete stored cloud endpoint, router id, enrollment secret, and
host-key pin from the host, and attempt to revoke the enrollment at the cloud if reachable;
local unlink MUST succeed even when the cloud is offline. After unlink the router MUST NOT
reconnect with the old enrollment, and the cloud MUST reject the revoked secret.

#### Scenario: Confirmed unlink while online
- **WHEN** the admin confirms unlinking while the cloud is connected
- **THEN** the router stops the tunnel, removes the stored enrollment, and requests revocation at the cloud

#### Scenario: Unlink succeeds while cloud is offline
- **WHEN** the admin confirms unlinking while the cloud is unreachable
- **THEN** the router still removes its local cloud settings and stops retrying

#### Scenario: Cancelled unlink keeps connection
- **WHEN** the admin dismisses the unlink confirmation without confirming
- **THEN** the stored cloud connection and tunnel remain unchanged

#### Scenario: Old secret is rejected after revocation
- **WHEN** a previously unlinked router tries to reconnect with its old enrollment secret
- **THEN** the cloud rejects the connection

### Requirement: Cloud connection settings persist and participate in export/restore
The host SHALL persist the single cloud endpoint, router name/id, enrollment secret, enable
flag, and optional TLS pin. Global settings export SHALL include the cloud slice, and restore
plus full backup restore SHALL apply or replace it when present and reconnect using the
restored identity; runtime connection status and cached state are excluded. SSH credentials
MUST NOT appear in settings, export, or backup.

#### Scenario: Export includes cloud connection settings
- **WHEN** an admin exports settings on a cloud-configured router
- **THEN** the JSON includes the `cloud` slice with endpoint, router name/id, enrollment secret, enable flag, and any TLS pin

#### Scenario: Restore applies cloud settings and reconnects
- **WHEN** an admin restores a settings or full backup file containing a cloud slice
- **THEN** the host stores that cloud connection configuration and starts connecting with it

#### Scenario: Runtime fields are not exported
- **WHEN** the cloud tunnel is offline or has a last error at export time
- **THEN** runtime online state, last attempt, last error, and cached sensor telemetry are absent from the exported cloud slice

#### Scenario: SSH credentials are absent from backups
- **WHEN** settings export or full backup is generated after any onboarding attempt
- **THEN** no SSH password or private key appears anywhere in the file

### Requirement: Local console behavior and router authentication remain authoritative
The local console SHALL keep its existing HTTP APIs, sessions, roles, and local LAN behavior
unchanged while cloud is configured. Online cloud actions SHALL be evaluated under the
router login session and RBAC rights returned through the tunnel; the tunnel MUST NOT bypass
login, synthesize admin rights, or grant cloud users operations their router session lacks.

#### Scenario: Local console behavior unchanged
- **WHEN** cloud is configured and connected
- **THEN** local LAN users see and use the existing router console with unchanged APIs, sessions, and roles

#### Scenario: Cloud user must sign in to router
- **WHEN** a cloud user attempts an online router action without a valid router session
- **THEN** the router rejects the action until the user signs in through the cloud UI

#### Scenario: Router RBAC is enforced for cloud actions
- **WHEN** a cloud user signed in to the router with a simple-user or limited role sends an admin-only action
- **THEN** the router rejects the action without applying it

#### Scenario: Local and cloud clients coexist
- **WHEN** a local LAN browser and a cloud-hosted browser use the router at the same time
- **THEN** both follow the router's normal login and role rules and neither loses access because the other is connected
