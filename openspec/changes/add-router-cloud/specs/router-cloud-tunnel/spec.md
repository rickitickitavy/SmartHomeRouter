# Spec Delta

## Purpose

Maintains the router's outbound authenticated WebSocket-over-TLS connection to the cloud,
bridges cloud-authorized proxy streams only to the local console, and supplies bounded state
snapshots and persisted connection settings for remote access and offline views.

## ADDED Requirements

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
query strings, or logs. The router SHALL NOT send state snapshots or open proxy streams
until the cloud confirms authentication, and SHALL close the connection if authentication is
rejected or revoked.

#### Scenario: Valid enrollment authenticates
- **WHEN** the router connects with its stored router id and enrollment secret
- **THEN** the cloud confirms authentication and the tunnel becomes ready

#### Scenario: Revoked or wrong enrollment is closed
- **WHEN** the cloud rejects the enrollment as unknown or revoked
- **THEN** the router closes the connection without sending snapshots or accepting streams and reports an authentication error

#### Scenario: Secret is not exposed in logs or URLs
- **WHEN** the tunnel connects, reconnects, fails, or logs status
- **THEN** the enrollment secret is absent from request URLs and log output

### Requirement: Tunnel bridges only to the local console
After authentication the cloud may open multiplexed streams. For each allowed stream the
router SHALL connect only to the local console TCP endpoint `127.0.0.1:80` and relay bytes
unchanged in both directions, preserving HTTP requests, responses, cookies, and WebSocket
upgrade framing. The router MUST reject streams naming any other host, port, or protocol,
and SHALL close all relayed sockets when the tunnel ends.

#### Scenario: HTTP request reaches local console
- **WHEN** the cloud opens an HTTP stream over the tunnel
- **THEN** the router relays it to `127.0.0.1:80` and streams the console response back unchanged

#### Scenario: Local live WebSocket works through tunnel
- **WHEN** a browser WebSocket connects to a console live endpoint through the cloud
- **THEN** the router relays the upgraded connection to the local console and live messages flow bidirectionally

#### Scenario: Non-loopback target is rejected
- **WHEN** a tunnel control frame requests a stream to any host or port other than `127.0.0.1:80`
- **THEN** the router rejects that stream without opening a socket

#### Scenario: Tunnel loss closes relayed sockets
- **WHEN** the WSS connection drops while proxied HTTP or WebSocket streams are active
- **THEN** the router closes the corresponding local loopback sockets and releases their buffers

### Requirement: Tunnel resources are bounded and preserve local responsiveness
Concurrent proxied streams, per-stream buffers, frames, and queues SHALL have fixed bounds.
Exceeding a bound SHALL reject or close only the affected stream without resetting the host
or starving local LAN clients, and large uploads/downloads SHALL stream without buffering
whole bodies. Slow or heavy tunnel traffic MUST NOT block the host service loop or local
HTTP, Zigbee, or MQTT work.

#### Scenario: Stream limit is enforced
- **WHEN** the cloud attempts to open more concurrent streams than the configured limit
- **THEN** excess streams are rejected or queued within bounds while existing streams and the host keep running

#### Scenario: Large body streams
- **WHEN** a cloud client uploads or downloads a large console payload such as a joined firmware ZIP or full backup
- **THEN** the bytes are relayed in bounded chunks without holding the whole body in RAM

#### Scenario: Oversized frame is rejected
- **WHEN** the tunnel peer sends a frame or control payload larger than the allowed bound
- **THEN** the router handles it safely without allocating an unbounded buffer or crashing

#### Scenario: Local console stays responsive under tunnel load
- **WHEN** a cloud client is transferring a large payload over the tunnel
- **THEN** local LAN HTTP requests and host services continue to respond

### Requirement: Tunnel reconnects automatically with backoff and heartbeat
The router SHALL connect when cloud is configured and enabled, Wi-Fi STA has connectivity,
and TLS validation is possible. On drop it SHALL close active streams and reconnect with
bounded exponential backoff and jitter; it SHALL send heartbeats, detect a dead tunnel, mark
itself offline, and retry. It MUST NOT create duplicate concurrent tunnel connections or
block boot and host services.

#### Scenario: Router connects after boot
- **WHEN** the router boots with a stored enabled cloud connection and usable STA connectivity
- **THEN** it establishes one tunnel connection without blocking console or Zigbee startup

#### Scenario: Drop reconnects with backoff
- **WHEN** an established tunnel disconnects unexpectedly
- **THEN** the router marks the connection offline and retries with increasing bounded backoff and jitter

#### Scenario: Heartbeat detects dead tunnel
- **WHEN** heartbeats stop being answered while the TCP connection remains open
- **THEN** the router tears down the stale tunnel, marks itself offline, and reconnects

#### Scenario: No duplicate connections
- **WHEN** a reconnect attempt overlaps an existing connection attempt or active tunnel
- **THEN** at most one tunnel connection remains active

#### Scenario: No STA connectivity waits
- **WHEN** the router is in AP-only mode or STA has no connectivity
- **THEN** no tunnel connection is attempted until connectivity returns

### Requirement: Cloud connection status is visible and manageable in the router console
The admin-only Cloud section SHALL display enabled/disabled state, cloud endpoint, router
name/id, connection state (disabled, connecting, connected, offline, error), last connected
or attempt time, and last error, refreshed without a manual page reload. Admin SHALL be able
to enable/disable the tunnel and request reconnect; disabling stops the tunnel while keeping
stored configuration. These runtime fields are excluded from settings.

#### Scenario: Connected status is shown
- **WHEN** the admin opens the Cloud section while the tunnel is connected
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
The host SHALL persist the cloud endpoint, router name/id, enrollment secret, enable flag,
and optional TLS pin. Global settings export SHALL include the cloud slice, and restore plus
full backup restore SHALL apply or replace it when present and reconnect using the restored
identity; runtime connection status and cached state are excluded. SSH credentials MUST NOT
appear in settings, export, or backup.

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

### Requirement: Router sends bounded state snapshots for offline cloud view
While connected, the router SHALL send the cloud a bounded snapshot of its name/id, firmware
version, and latest device/sensor states (values/status per registered device as available),
on connect, on meaningful change (coalesced), and periodically. Snapshots MUST be
size-bounded, contain no credentials or secrets, and never block the host service loop. If
no device state exists, it SHALL send a valid empty snapshot.

#### Scenario: Connect sends initial snapshot
- **WHEN** the tunnel authenticates
- **THEN** the router sends the cloud an initial bounded snapshot of router metadata and current device/sensor states

#### Scenario: State change sends updated snapshot
- **WHEN** a registered device's reported state changes while connected
- **THEN** the router coalesces the change and sends an updated snapshot within the bounded interval

#### Scenario: Oversized device state is bounded
- **WHEN** the router has more devices or values than fit the snapshot bound
- **THEN** the snapshot is truncated deterministically to fit the bound and remains valid JSON for the cloud

#### Scenario: Empty device set still sends snapshot
- **WHEN** no device/sensor state is available
- **THEN** the router sends a valid empty snapshot with router metadata

#### Scenario: Snapshot contains no secrets
- **WHEN** a snapshot is built and sent
- **THEN** it contains no user password hashes, camera credentials, Wi-Fi credentials, SSH material, or enrollment secret

### Requirement: Local console behavior and authentication are unchanged through the tunnel
Requests arriving through the cloud tunnel SHALL be handled by the existing local console
server and its authentication, session, and role rules; the tunnel MUST NOT bypass login,
synthesize admin sessions, or change local API or WebSocket behavior. Local LAN clients SHALL
keep working independently while cloud clients are connected.

#### Scenario: Remote client must sign in to router console
- **WHEN** a cloud user connects to the proxied router console without a valid router session
- **THEN** the router login behavior applies unchanged and protected APIs remain unauthorized

#### Scenario: Local and cloud clients coexist
- **WHEN** a local LAN browser and a cloud-proxied browser use the console at the same time
- **THEN** both use the same console behavior and neither loses access because the other is connected
