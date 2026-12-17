# Spec Delta

## Purpose

Runs on the user's VPS as a self-hosted portal that manages cloud accounts and router
access, proxies a selected online router's console through its outbound tunnel, and
preserves last-online and last-sensor state for offline viewing.

## ADDED Requirements

### Requirement: Cloud service is deployed as a hardened autostart service
The cloud app SHALL run on supported Debian-like and Red Hat-like Linux VPSs as a dedicated
unprivileged systemd service that starts at boot and restarts on failure, with application
files, configuration, and persistent state in separate locations. It SHALL listen on
HTTPS/WSS port 443 (and port 80 only for HTTPS redirect and ACME validation) and MUST NOT
expose the router console directly or ask the router to open inbound ports.

#### Scenario: Service starts after VPS reboot
- **WHEN** the VPS reboots after a successful cloud install
- **THEN** the cloud service starts automatically and resumes serving portal and tunnel traffic

#### Scenario: Service runs unprivileged
- **WHEN** the cloud service is running
- **THEN** its application process runs as the dedicated service user rather than root

#### Scenario: Service recovers from crash
- **WHEN** the cloud service process exits unexpectedly
- **THEN** systemd restarts it and persisted accounts, routers, and cached state remain available

#### Scenario: Expected public ports only
- **WHEN** onboarding configures the VPS firewall for the cloud
- **THEN** ports 80 and 443 are reachable for redirect/ACME and HTTPS/WSS, and no router console or tunnel listener is opened on the VPS

### Requirement: Cloud TLS is valid and renewable
HTTPS and WSS SHALL use a certificate trusted for the configured public domain or VPS IP.
The cloud SHALL obtain and automatically renew ACME certificates, including short-lived IP
certificates when no domain is supplied, or use an operator-supplied certificate and key. It
MUST NOT serve portal or proxied traffic over plaintext HTTP; HTTP requests SHALL redirect
to HTTPS except ACME validation.

#### Scenario: Domain certificate is obtained and renewed
- **WHEN** onboarding configures a public domain pointing at the VPS
- **THEN** the cloud obtains a trusted certificate for that domain and renews it automatically before expiry

#### Scenario: IP certificate is obtained without a domain
- **WHEN** onboarding supplies only a public VPS IP with ACME validation reachable
- **THEN** the cloud obtains a trusted short-lived certificate for that IP and renews it automatically before expiry

#### Scenario: HTTP redirects to HTTPS
- **WHEN** a browser requests the portal or proxy over plaintext HTTP on port 80
- **THEN** it is redirected to HTTPS except for ACME validation paths

#### Scenario: Invalid certificate blocks onboarding
- **WHEN** no valid certificate can be obtained or supplied
- **THEN** onboarding reports the TLS failure rather than starting the service insecurely

### Requirement: Cloud accounts authenticate users securely
The cloud SHALL maintain its own accounts with unique user names, slow salted password
hashes (never plaintext), and roles `admin` and `user`. Login SHALL issue secure
`Secure`/`HttpOnly`/`SameSite` session credentials, reject wrong or blocked credentials,
rate-limit repeated failures, and invalidate sessions on logout, password change, blocking,
or deletion.

#### Scenario: Successful login sets secure session
- **WHEN** a valid user signs in on HTTPS
- **THEN** the response sets a session cookie with `Secure`, `HttpOnly`, and `SameSite` protections and grants the user's role

#### Scenario: Wrong credentials fail
- **WHEN** a client submits an unknown user or wrong password
- **THEN** no session is created and a generic failure is shown

#### Scenario: Repeated failures are rate-limited
- **WHEN** a client repeatedly fails login attempts for the same account or source
- **THEN** further attempts are throttled without revealing whether the user name exists

#### Scenario: Session ends on logout or revocation
- **WHEN** a user logs out, is blocked, or changes password
- **THEN** previously issued sessions for that user are rejected

#### Scenario: Passwords are never stored in plaintext
- **WHEN** the cloud persists user accounts
- **THEN** only salted slow password hashes are stored, never the submitted password

### Requirement: Cloud portal enforces authentication, CSRF, and roles
All cloud portal APIs SHALL deny unauthenticated requests and enforce cloud roles.
State-changing cloud requests SHALL require a valid anti-CSRF token or equivalent same-site
protection. Only cloud `admin` users may manage users, grant or revoke router access, or
revoke routers; `user` accounts may only view their own account and their granted routers.

#### Scenario: Unauthenticated API call rejected
- **WHEN** a client calls a cloud portal API without a valid cloud session
- **THEN** the cloud rejects the request and returns no router or user data

#### Scenario: Missing CSRF token rejected
- **WHEN** an authenticated client sends a state-changing cloud request without a valid anti-CSRF token
- **THEN** the cloud rejects the request without changing state

#### Scenario: Non-admin cannot manage users or routers
- **WHEN** a cloud `user` calls an endpoint that manages users, router grants, or router revocation
- **THEN** the cloud rejects the request with a forbidden response

### Requirement: Cloud admins control per-router access
Cloud admins SHALL be able to create, block, and delete cloud users and grant or revoke
each user's access to each router. The portal router list SHALL contain only routers the
signed-in user is permitted to access (all routers for cloud admins). The cloud MUST reject
any change that would leave zero unblocked cloud admins.

#### Scenario: Admin sees all routers
- **WHEN** a cloud admin opens the router list
- **THEN** every enrolled router is listed

#### Scenario: User sees only granted routers
- **WHEN** a cloud user has access to one of three routers
- **THEN** the router list shows only that router and selecting another router is denied

#### Scenario: Revoked grant hides router
- **WHEN** an admin revokes a user's access to a router
- **THEN** the router disappears from that user's list and new proxy requests for it are denied

#### Scenario: Last admin is protected
- **WHEN** an admin attempts to block, delete, or demote the only unblocked cloud admin
- **THEN** the cloud rejects the change and keeps that admin

### Requirement: Cloud enrolls and revokes routers through a local management CLI
The installed cloud app SHALL provide a non-interactive local management interface for
onboarding to report version/status, initialize the first cloud admin, enroll or update a
router, and revoke a router. Enrollment SHALL assign a unique router id and store only a
hash of the router's enrollment secret. Revoking or removing a router SHALL disconnect any
active tunnel and cause future connections with the old secret to be rejected.

#### Scenario: Enroll a router
- **WHEN** onboarding invokes the management CLI with a router name and enrollment secret over SSH
- **THEN** the cloud registers the router under a unique id, stores only the secret hash, and accepts its tunnel authentication

#### Scenario: Initialize first admin
- **WHEN** onboarding initializes a clean cloud instance with an admin user name and password
- **THEN** the first cloud admin account is created and can sign in to the portal

#### Scenario: Revoke a router
- **WHEN** an admin revokes a router at the cloud
- **THEN** the active tunnel disconnects and subsequent authentication attempts with the old router secret are rejected

#### Scenario: Enrollment does not disturb existing state
- **WHEN** onboarding enrolls another router into an initialized cloud instance
- **THEN** existing cloud accounts, router access grants, other routers, and cached state remain unchanged

### Requirement: Portal provides login, router list, and stale offline view
The cloud portal SHALL be served under a reserved path (such as `/cloud`) that is never
proxied to a router. It SHALL provide login/logout, the permitted router list with name,
online/offline state, last-online time, and firmware version when known, admin account and
grant management, and an offline view showing the cached last sensor state and last-online
time explicitly marked stale and read-only. A router with no snapshot SHALL state that no
state has been received yet.

#### Scenario: Portal lists online and offline routers
- **WHEN** a signed-in user opens the portal router list
- **THEN** each permitted router shows whether it is online or offline and its last-online date/time when known

#### Scenario: Offline view is explicitly stale
- **WHEN** the user selects an offline router that has a cached snapshot
- **THEN** the portal shows the last sensor state with its last-online time and a stale/read-only indicator, not a live console

#### Scenario: No snapshot yet
- **WHEN** the user selects an offline router that has never sent a state snapshot
- **THEN** the portal says no state has been received rather than showing invented values

#### Scenario: Reserved portal path is never proxied
- **WHEN** any cloud user requests a path under the reserved cloud portal prefix
- **THEN** the cloud serves its own portal or auth response and never forwards that path to a router

### Requirement: Selecting an online router proxies the identical console at site root
After authenticating and selecting an allowed online router, the cloud SHALL proxy that
router's console at the site root so its operator/simple-user pages, APIs, absolute asset
paths, cookies, and `/ws/*` WebSockets behave as on the router. The proxy SHALL preserve
methods, paths, queries, bodies, status codes, and streaming without buffering whole bodies,
and MUST NOT bypass router login or RBAC.

#### Scenario: Operator console opens at cloud root
- **WHEN** a cloud user with router access selects an online router
- **THEN** the browser is bound to that router and opening the site root serves the same router console HTML and assets as local access

#### Scenario: Simple-user page works through cloud
- **WHEN** a user opens the router's simple-user page path after selecting an online router
- **THEN** the cloud proxies that page and its APIs unchanged to the router

#### Scenario: Live WebSocket updates work through cloud
- **WHEN** the proxied console opens a `/ws/*` live socket
- **THEN** the cloud upgrades and relays it through the tunnel so live messages arrive as on the local console

#### Scenario: Router login is still required
- **WHEN** a cloud user selects an online router without a valid router console session
- **THEN** the router's own login flow and role checks apply unchanged

#### Scenario: Large upload or download streams
- **WHEN** the proxied console uploads or downloads a large payload
- **THEN** the cloud streams it over the tunnel without buffering the whole body in memory

#### Scenario: Switching routers does not mix responses
- **WHEN** a user switches from one router to another
- **THEN** subsequent requests and WebSockets go only to the newly selected router and no response or socket crosses routers

### Requirement: Proxy and WebSocket access enforce cloud session and router rights
Every proxied HTTP request and WebSocket upgrade SHALL be authorized against the cloud
session, selected-router binding, and router access grant before any tunnel traffic is
forwarded. Unauthenticated or unauthorized requests SHALL receive a denial without revealing
router data. Logout, session expiry, or revoked access SHALL reject new requests and close
the affected proxied streams.

#### Scenario: Unauthenticated proxy request denied
- **WHEN** a client requests a proxied console path without a valid cloud session
- **THEN** the cloud denies the request or redirects to the cloud login without contacting a router

#### Scenario: Unauthorized router access denied
- **WHEN** a signed-in user without access to the selected router requests a proxied path or WebSocket
- **THEN** the cloud denies the request without forwarding it to that router

#### Scenario: Logout closes proxied WebSockets
- **WHEN** a cloud user signs out while holding proxied WebSocket connections
- **THEN** those connections are closed and new requests require login

### Requirement: Router offline handling and mid-session loss are explicit
When the selected router is offline or its tunnel drops, the cloud SHALL NOT present cached
data as live: browser navigation SHALL show the offline state with last-online time and
cached state, API requests SHALL return a clear unavailable status, and open proxied
WebSockets SHALL close. When the router reconnects, new requests SHALL proxy again without a
cloud restart, while cached state stays marked stale until a fresh snapshot arrives.

#### Scenario: Offline router selected
- **WHEN** a user selects an offline router and requests the console root
- **THEN** the cloud serves the offline view instead of a broken proxy page

#### Scenario: Tunnel drops mid-session
- **WHEN** the router's tunnel disconnects while a browser is using the proxied console
- **THEN** open WebSockets close and subsequent API requests return an unavailable response and navigation shows the offline view

#### Scenario: Reconnect restores proxy
- **WHEN** the router reconnects and authenticates
- **THEN** new console requests are proxied again without restarting the cloud service

### Requirement: Cloud remembers last online time and latest sensor state across restarts
The cloud SHALL persist each router's last-online UTC timestamp and latest bounded state
snapshot received over the tunnel, updating last-online on connect, heartbeat, and disconnect
and replacing the snapshot only on valid router snapshots. Cached data SHALL survive cloud
service and VPS restarts, with routers shown offline until their tunnels reconnect. Persisted
state writes SHALL be atomic and bounded.

#### Scenario: Disconnect records last online time
- **WHEN** a connected router's tunnel drops
- **THEN** the cloud marks it offline and records the last time it was known online

#### Scenario: Service restart preserves cached state
- **WHEN** the cloud service or VPS restarts
- **THEN** enrolled routers, access grants, last-online timestamps, and cached snapshots are still present and routers are offline until reconnecting

#### Scenario: New snapshot replaces cached state
- **WHEN** a router reconnects and sends a valid new snapshot
- **THEN** the stored snapshot is replaced atomically and no longer marked stale while the router is online

#### Scenario: Corrupt persisted cache does not break startup
- **WHEN** a persisted state or cache file is truncated or corrupt
- **THEN** the cloud starts safely, discards or recovers the invalid record, and does not expose corrupt values as sensor state

### Requirement: Cloud proxy leaves no persistent sensitive traces
The cloud MUST NOT persist router console session cookies, router user passwords, SSH
credentials, camera credentials, or camera media. Proxied credentials SHALL be forwarded
transiently only. Logs SHALL redact passwords, session cookies, authorization headers,
enrollment secrets, and request bodies.

#### Scenario: Proxied session cookie is not stored
- **WHEN** a browser signs in to a proxied router and the cloud forwards the router session cookie
- **THEN** the cookie is not written to cloud state or logs

#### Scenario: Logs redact secrets
- **WHEN** the cloud logs login, enrollment, proxy, or error events
- **THEN** passwords, session cookies, authorization headers, enrollment secrets, and request bodies do not appear in the logs

#### Scenario: Camera media is not fetched by cloud
- **WHEN** the cloud proxies a console page containing camera cells
- **THEN** the cloud does not fetch camera LAN URLs or relay camera snapshot/live bytes
