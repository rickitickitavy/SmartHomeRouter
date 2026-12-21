# cloud-relay Specification

## Purpose

Runs on the user's VPS as a multi-tenant self-hosted cloud that serves the same router
console UI, manages accounts/users/rights and router limits, relays live router state and
actions over WSS, and preserves offline state for authorized users.

## Requirements

### Requirement: Cloud service is deployed as a hardened autostart service
The cloud app SHALL run on supported Debian-like and Red Hat-like Linux VPSs with a
hardened TLS terminator and a dedicated unprivileged systemd service that starts at boot
and restarts on failure, with application files, configuration, and persistent state in
separate locations. It SHALL listen on HTTPS/WSS port 443 (and port 80 only for HTTPS
redirect and ACME validation); the Python app SHALL listen on loopback behind the TLS
terminator. It MUST NOT ask the router to open inbound ports.

#### Scenario: Service starts after VPS reboot
- **WHEN** the VPS reboots after a successful cloud install
- **THEN** the TLS terminator and cloud service start automatically and resume serving cloud UI and tunnel traffic

#### Scenario: Service runs unprivileged
- **WHEN** the cloud service is running
- **THEN** its application process runs as the dedicated service user rather than root

#### Scenario: Service recovers from crash
- **WHEN** the cloud service process exits unexpectedly
- **THEN** systemd restarts it and persisted accounts, users, routers, and cached state remain available

#### Scenario: Expected public ports only
- **WHEN** onboarding configures the VPS firewall for the cloud
- **THEN** ports 80 and 443 are reachable for redirect/ACME and HTTPS/WSS, and no router console or tunnel listener is exposed on the VPS

### Requirement: Cloud TLS is valid, renewable, and record-capped
HTTPS and WSS SHALL terminate at a cloud TLS terminator presenting a certificate trusted for
the configured public domain or VPS IP, negotiating TLS 1.2 compatible with the router,
and capping outbound TLS records at 4 KiB. Certificates SHALL be ACME-issued and
auto-renewed (including short-lived IP certificates when no domain is supplied) or
operator-supplied. HTTP SHALL redirect to HTTPS except ACME validation; plaintext traffic is
forbidden.

#### Scenario: Domain certificate is obtained and renewed
- **WHEN** onboarding configures a public domain pointing at the VPS
- **THEN** the cloud obtains a trusted certificate for that domain and renews it automatically before expiry

#### Scenario: IP certificate is obtained without a domain
- **WHEN** onboarding supplies only a public VPS IP with ACME validation reachable
- **THEN** the cloud obtains a trusted short-lived certificate for that IP and renews it automatically before expiry

#### Scenario: Outbound TLS records stay at or below 4 KiB
- **WHEN** a client downloads console assets or live data through the cloud TLS terminator
- **THEN** outbound TLS application records are no larger than 4 KiB

#### Scenario: HTTP redirects to HTTPS
- **WHEN** a browser requests the cloud UI or APIs over plaintext HTTP on port 80
- **THEN** it is redirected to HTTPS except for ACME validation paths

#### Scenario: Invalid certificate blocks onboarding
- **WHEN** no valid certificate can be obtained or supplied
- **THEN** onboarding reports the TLS failure rather than starting the service insecurely

### Requirement: Cloud has accounts that own users and routers
The cloud SHALL organize users and routers into accounts (tenants). Each account SHALL own
its users and its routers, and users and routers MUST NOT be shared across accounts. Global
admin users SHALL belong to no account. Account-scoped users and routers SHALL be visible
and manageable only within their own account except for global admins who manage all
accounts.

#### Scenario: Account owns its users and routers
- **WHEN** an account has users and routers
- **THEN** those users and routers belong to that account and not to any other account

#### Scenario: Global admin has no account
- **WHEN** a user has global admin rights
- **THEN** that user is not attached to any account and can manage accounts across the cloud

#### Scenario: Cross-account access denied
- **WHEN** an account-scoped user requests users or routers belonging to another account
- **THEN** the cloud denies the request without revealing the other account's data

### Requirement: Cloud users have required identity and rights fields
Each cloud user SHALL have a unique name, password hash, account association (none only
for global admins), locked flag, max routers value, created date, and rights of exactly one
of: global admin, account admin, or base user. Locked users SHALL NOT sign in. The max
routers value SHALL bound how many routers that user may add/register.

#### Scenario: User fields round-trip
- **WHEN** an admin creates a cloud user with name, account, locked flag, max routers, and rights
- **THEN** reloading the user returns the same fields and the created date, with no plaintext password

#### Scenario: Locked user cannot sign in
- **WHEN** a user with locked set submits correct credentials
- **THEN** the cloud rejects the login and creates no session

#### Scenario: Invalid rights or account rejected
- **WHEN** a user is saved with unknown rights or a global admin is tied to an account or an account-scoped user lacks an account
- **THEN** the cloud rejects the save

### Requirement: Cloud rights define management and router-add scope
Global admins SHALL manage all accounts, cloud users, router limits, and routers, and cloud
instance settings. Account admins SHALL manage only their own account's users, router
limits, and routers. Base users SHALL add routers within their max-routers limit and use
home consoles for their account, but MUST NOT manage users, other routers, accounts, or
cloud settings.

#### Scenario: Account admin manages only own account
- **WHEN** an account admin creates or blocks a user or adjusts router limits in their own account
- **THEN** the change succeeds; attempts to manage another account or cloud settings are denied

#### Scenario: Base user cannot manage account users
- **WHEN** a base user calls an endpoint that creates, edits, blocks, or deletes users or changes router limits
- **THEN** the cloud denies the request with a forbidden response

#### Scenario: Global admin manages across accounts
- **WHEN** a global admin creates an account, manages any account user, or revokes any router
- **THEN** the cloud allows the operation and records it under the global admin session

### Requirement: Cloud user sessions authenticate securely
The cloud SHALL store user passwords as slow salted hashes (never plaintext), issue
`Secure`/`HttpOnly`/`SameSite` session cookies on login, reject wrong or blocked credentials,
rate-limit repeated failures, and invalidate sessions on logout, password change, blocking,
or deletion.

#### Scenario: Successful login sets secure session
- **WHEN** a valid unlocked user signs in on HTTPS
- **THEN** the response sets a session cookie with `Secure`, `HttpOnly`, and `SameSite` protections and grants the user's rights and account scope

#### Scenario: Wrong credentials fail
- **WHEN** a client submits an unknown user or wrong password
- **THEN** no session is created and a generic failure is shown

#### Scenario: Repeated failures are rate-limited
- **WHEN** a client repeatedly fails login attempts for the same account or source
- **THEN** further attempts are throttled without revealing whether the user name exists

#### Scenario: Session ends on logout or revocation
- **WHEN** a user logs out, is blocked, or changes password
- **THEN** previously issued sessions for that user are rejected

### Requirement: Cloud portal enforces authentication, CSRF, and roles
All cloud portal and UI APIs SHALL deny unauthenticated requests and enforce cloud rights.
State-changing cloud requests SHALL require a valid anti-CSRF token or equivalent same-site
protection. Account-scoped requests SHALL be restricted to the caller's account; global
admins SHALL be required for instance-wide settings and cross-account management.

#### Scenario: Unauthenticated API call rejected
- **WHEN** a client calls a cloud API without a valid cloud session
- **THEN** the cloud rejects the request and returns no router or user data

#### Scenario: Missing CSRF token rejected
- **WHEN** an authenticated client sends a state-changing cloud request without a valid anti-CSRF token
- **THEN** the cloud rejects the request without changing state

#### Scenario: Insufficient rights rejected
- **WHEN** an account user calls an account-wide or instance management endpoint outside their rights
- **THEN** the cloud rejects the request with a forbidden response

### Requirement: Cloud portal manages accounts, users, and router join codes
The cloud portal SHALL let global admins create/block/delete accounts and account users;
account admins manage users and router limits in their own account; account users see their
account's routers and add a router by generating a short-lived single-use join code when
unlocked and below their `max routers` limit. Redeeming a join code registers the router
under that account and consumes one quota slot atomically.

#### Scenario: Join code created within limit
- **WHEN** an unlocked account user below their max-router limit chooses Add router in the portal
- **THEN** the cloud returns a short-lived single-use join code tied to that account and user

#### Scenario: Add router blocked at limit or locked
- **WHEN** the user is locked or has reached the max-router limit
- **THEN** the cloud refuses to create a join code and indicates why

#### Scenario: Join code redemption registers router
- **WHEN** a router redeems a valid unused join code over HTTPS
- **THEN** the cloud creates the router under that account, consumes the code, and returns the router id and enrollment secret

#### Scenario: Invalid join code rejected
- **WHEN** a router submits an expired, already used, unknown, or over-limit join code
- **THEN** the cloud rejects it without adding a router and without exposing account data

### Requirement: Cloud manages first global admin and router revocation by CLI
The installed cloud app SHALL provide a non-interactive local management interface for
deployment to report version/status, initialize the first global admin (fails if already
initialized), and revoke a router. Enrollment secrets SHALL be stored only as hashes.
Revoking a router SHALL disconnect any active tunnel and cause future connections with the
old secret to be rejected.

#### Scenario: Initialize first global admin
- **WHEN** deployment initializes a clean cloud instance with a global admin user name and password passed on stdin
- **THEN** the first accountless global admin user is created and can sign in to the cloud portal

#### Scenario: Initialize fails when already initialized
- **WHEN** the initialization command is run on a cloud that already has a global admin
- **THEN** it fails without replacing existing accounts/users/state

#### Scenario: Revoke a router
- **WHEN** a global admin revokes a router at the cloud
- **THEN** the active tunnel disconnects and subsequent authentication attempts with the old router secret are rejected

#### Scenario: Enrollment does not disturb existing state
- **WHEN** a router is enrolled into an initialized cloud account
- **THEN** existing accounts, users, other routers, join codes, and cached state remain unchanged

### Requirement: Portal provides login, account router list, and stale offline view
The cloud portal SHALL be served under a reserved path (such as `/cloud`) separate from the
console UI. It SHALL provide login/logout, the account's permitted router list with name,
online/offline state, last-online time, and firmware version when known, account/user
management per rights, and an offline view showing cached last state and last-online time
marked stale and read-only when the user has satisfied the router authentication barrier.

#### Scenario: Portal lists account routers
- **WHEN** a signed-in account user opens the cloud portal router list
- **THEN** each router in their account shows whether it is online or offline and its last-online date/time when known

#### Scenario: Offline view is explicitly stale
- **WHEN** an authorized user selects an offline router with cached state
- **THEN** the cloud shows the last device/sensor state with its last-online time and a stale/read-only indicator, not live controls

#### Scenario: No snapshot yet
- **WHEN** an authorized user selects an offline router that has never sent a state snapshot
- **THEN** the cloud says no state has been received rather than showing invented values

#### Scenario: Portal path stays separate from console UI
- **WHEN** any cloud user requests a path under the reserved cloud portal prefix
- **THEN** the cloud serves its own portal/auth response rather than console UI content

### Requirement: Cloud serves the identical console UI from its own assets
The cloud SHALL serve the operator and simple-user console UI pages, CSS, JS, and related
static assets from version-matched UI asset packs within the cloud app, selecting the pack
matching the selected router's firmware/UI asset version rather than proxying the router's
HTTP server. When no matching pack exists, the cloud SHALL show an update-required/
incompatible view; router static and API HTTP endpoints MUST NOT be exposed through cloud.

#### Scenario: Operator console opens from cloud assets
- **WHEN** an authorized cloud user selects an online router whose UI asset version is supported and opens the site root
- **THEN** the cloud serves the same operator console HTML/CSS/JS as that router firmware's bundle

#### Scenario: Simple-user page works through cloud
- **WHEN** an authorized user opens the router's simple-user page path after selecting an online router
- **THEN** the cloud serves the same simple-user page and uses cloud APIs for its data and actions

#### Scenario: UI assets are version-matched per router
- **WHEN** two supported routers with different firmware/UI asset versions are connected to the same cloud
- **THEN** each router's console is served its matching UI asset pack without affecting the other

#### Scenario: Unsupported UI version shows incompatible view
- **WHEN** a selected router's UI asset version has no matching pack in the installed cloud release
- **THEN** the cloud shows an update-required/incompatible page and does not serve another version's console UI

#### Scenario: No router HTTP proxy exists
- **WHEN** a browser requests console assets or API paths from the cloud
- **THEN** the cloud handles the request locally or via structured WSS messages and never forwards raw browser HTTP requests to the router

### Requirement: Home console access requires two authentication barriers
Opening a router's home console or its state SHALL require a valid cloud session (barrier 1)
and the router console login validated by the router over WSS (barrier 2); router roles and
RBAC remain authoritative. Offline cached state SHALL be shown only if barrier 2 was
satisfied by an active router session or a valid remembered base-user proof; otherwise only
router availability/last-online metadata is shown until the router is online.

#### Scenario: Cloud login alone does not expose console state
- **WHEN** a cloud user with account access selects an online router but has no router console session or remembered proof
- **THEN** the cloud shows router metadata/login prompt and no home-console device/sensor data

#### Scenario: Router login opens home console
- **WHEN** the user completes the router console login over WSS with sufficient router rights
- **THEN** the cloud serves that router's live console state and allows actions allowed by the router session

#### Scenario: Router RBAC still limits actions
- **WHEN** a user signs in to the router with a limited role and attempts an admin-only action
- **THEN** the router rejects it and the cloud does not expose or apply admin-only state

#### Scenario: Offline without barrier 2 shows metadata only
- **WHEN** a cloud user has not satisfied router login or remembered base-user proof and the router is offline
- **THEN** the cloud shows only router availability/last-online metadata, not cached device/sensor state

### Requirement: Base-user router login can be remembered
For cloud users with `base user` rights, the cloud SHALL offer remembering the router
base-user login per cloud user and router using the router-issued remember-me proof after a
successful router login. The proof SHALL be stored encrypted at rest, never the router
password, and SHALL satisfy barrier 2 automatically on later visits while valid.

#### Scenario: Remember base-user login after first sign-in
- **WHEN** a cloud base user successfully signs in to the router console over WSS and router remember-me is issued
- **THEN** the cloud stores the encrypted router remember-me proof for that cloud user and router

#### Scenario: Later visit skips second barrier
- **WHEN** that cloud user opens the router console again while the stored proof is valid
- **THEN** the cloud authenticates to the router using the remembered proof without asking for the router password again

#### Scenario: Router password is not stored
- **WHEN** the router login is remembered
- **THEN** the cloud stores only the router-issued remember-me proof encrypted at rest, never the router password

### Requirement: Remembered base-user proof lifecycle and revocation
Remembered base-user proofs SHALL be cleared on logout or explicit forget, cloud user or
account block/delete, access revocation, or router removal. If the router rejects a proof
(for example after router password change or block), the cloud SHALL discard it and require
router login again. Account admin and global admin router logins SHALL NOT be remembered.

#### Scenario: Logout or forget clears remembered proof
- **WHEN** a user logs out, chooses to forget the router login, is blocked/deleted, loses account access, or the router is removed
- **THEN** the stored remembered proof is deleted and barrier 2 is required again

#### Scenario: Router rejects remembered proof
- **WHEN** the router rejects a stored proof because the router user password changed or was blocked
- **THEN** the cloud deletes the proof and prompts the user to complete router login again

#### Scenario: Admin router login is not remembered
- **WHEN** a cloud account admin or global admin signs in to the router console
- **THEN** the cloud does not store a remembered router login for that admin

### Requirement: Cloud UI shows live WSS state or stale cached state
The cloud UI and its browser APIs/WebSockets SHALL present live router state when the
router tunnel is authenticated and barrier 2 is satisfied, updated from state snapshots and
events pushed by the router. When offline and barrier 2 is satisfied, it SHALL present
persisted last state and last-online time marked stale and read-only; cached state MUST NOT
be presented as live and offline actions SHALL be unavailable.

#### Scenario: Online UI receives live updates
- **WHEN** the selected online router's device/sensor state changes and barrier 2 is satisfied
- **THEN** the cloud updates browser UI/WebSocket clients from the router's WSS state updates

#### Scenario: Offline UI shows stale state for authorized user
- **WHEN** the selected router is offline, barrier 2 is satisfied, and cached state exists
- **THEN** the cloud UI shows that last state and last-online time marked stale and read-only

#### Scenario: Offline actions are unavailable
- **WHEN** the selected router is offline and the user attempts a control or settings change
- **THEN** the cloud rejects the action as unavailable and does not queue it as a live command

#### Scenario: Reconnect returns to live state
- **WHEN** the router reconnects and authenticates its tunnel while barrier 2 is satisfied
- **THEN** live state updates resume and the stale indicator clears when fresh state arrives

### Requirement: Online actions execute on the router through WSS RPC
The cloud SHALL send user actions, settings changes, device or automation commands, and
router login/logout/remember-me proof as bounded request/response messages over the router
tunnel and relay results and resulting state events. Router login and roles remain
authoritative; the cloud MUST NOT store router passwords or bypass router RBAC. Non-remembered
router session credentials SHALL remain volatile cloud session state and be cleared on
logout, expiry, or router switch.

#### Scenario: Router login happens over WSS
- **WHEN** a cloud user submits router console credentials while the router is online
- **THEN** the cloud sends them over the authenticated tunnel, the router validates them, and the cloud holds the resulting session/rights for the user

#### Scenario: Authorized action reaches router
- **WHEN** a signed-in cloud user with the required router rights performs a supported console action
- **THEN** the cloud sends the RPC to the router, the router applies it, and the cloud UI receives the result and updated state

#### Scenario: Insufficient rights rejected by router
- **WHEN** a cloud user with limited router rights attempts an admin-only action
- **THEN** the router rejects it and the cloud does not update state as if it succeeded

#### Scenario: Router passwords are not persisted
- **WHEN** a user logs in to a router through the cloud or the session ends
- **THEN** router passwords are not written to cloud state or logs, and non-remembered router session credentials are cleared on logout/expiry/router switch

### Requirement: Cloud browser access enforces session, account, and router scope
Every cloud UI request, cloud API request, and browser WebSocket SHALL require a valid
cloud session, account access, and a router in the caller's permitted scope before exposing
router data or forwarding actions. Logout, session expiry, account block, or revoked access
SHALL reject new requests and close affected browser WebSockets; data or actions from one
account or router MUST NOT leak to another.

#### Scenario: Unauthenticated cloud request denied
- **WHEN** a client requests cloud UI data or an action without a valid cloud session
- **THEN** the cloud denies the request or redirects to cloud login without exposing router data

#### Scenario: Other account router denied
- **WHEN** a signed-in account user requests state or sends an action for a router outside their account
- **THEN** the cloud denies the request without forwarding it to that router

#### Scenario: Logout closes browser WebSockets
- **WHEN** a cloud user signs out while holding browser WebSocket connections
- **THEN** those connections are closed and new requests require login

#### Scenario: Switching routers does not mix data
- **WHEN** a user switches from one router to another
- **THEN** subsequent state, events, and actions belong only to the newly selected router and no data or browser socket crosses routers

### Requirement: Router offline handling and mid-session loss are explicit
When the selected router is offline or its tunnel drops, the cloud SHALL NOT present cached
data as live: the cloud UI SHALL switch to stale cached state with last-online time for
users who satisfied barrier 2, action requests SHALL return an unavailable status, and
router-bound browser updates SHALL reflect the offline state. When the router reconnects,
live state SHALL resume without a cloud restart.

#### Scenario: Tunnel drops mid-session
- **WHEN** the router's tunnel disconnects while a browser is using the cloud UI
- **THEN** the cloud marks the router offline, notifies browser clients, rejects new actions as unavailable, and shows last state as stale for authorized users

#### Scenario: Reconnect restores live view
- **WHEN** the router reconnects and authenticates
- **THEN** live updates and actions resume without restarting the cloud service

### Requirement: Cloud remembers last online time and latest state across restarts
The cloud SHALL persist each router's last-online UTC timestamp and latest bounded state
snapshot received over the tunnel, updating last-online on connect, heartbeat, and disconnect
and replacing the snapshot only on valid router state updates. Cached data SHALL survive
cloud service and VPS restarts, with routers shown offline until their tunnels reconnect.
Persisted state writes SHALL be atomic and bounded.

#### Scenario: Disconnect records last online time
- **WHEN** a connected router's tunnel drops
- **THEN** the cloud marks it offline and records the last time it was known online

#### Scenario: Service restart preserves cached state
- **WHEN** the cloud service or VPS restarts
- **THEN** accounts, users, routers, last-online timestamps, and cached state are still present and routers are offline until reconnecting

#### Scenario: New state replaces cached state
- **WHEN** a router reconnects and sends a valid new state snapshot
- **THEN** the stored state is replaced atomically and no longer marked stale while online

#### Scenario: Corrupt persisted cache does not break startup
- **WHEN** a persisted state or cache file is truncated or corrupt
- **THEN** the cloud starts safely, discards or recovers the invalid record, and does not expose corrupt values as router state

### Requirement: Cloud leaves no persistent sensitive traces
The cloud MUST NOT persist router passwords, account-scoped router session credentials,
SSH credentials, camera credentials, router user password hashes, or camera media. The only
router login credential that MAY be persisted is an encrypted base-user remember-me proof
per the remembered-login rules. Cached router state SHALL exclude credentials and secrets.
Logs SHALL redact passwords, session cookies, authorization headers, join codes, enrollment
secrets, and request bodies.

#### Scenario: Sensitive credentials are not stored
- **WHEN** a user signs in to a router through the cloud and performs actions
- **THEN** router passwords and non-remembered router session credentials are not written to cloud state, cache, or logs

#### Scenario: Remembered base-user proof is encrypted
- **WHEN** the cloud persists a remembered base-user router proof
- **THEN** the proof is encrypted at rest and readable/usable only by the cloud service for that cloud user and router

#### Scenario: Logs redact secrets
- **WHEN** the cloud logs login, enrollment, join, tunnel, or action events
- **THEN** passwords, session cookies, authorization headers, join codes, enrollment secrets, and request bodies do not appear in the logs

#### Scenario: Camera media is not fetched by cloud
- **WHEN** the cloud serves a console UI page containing camera cells
- **THEN** the cloud does not fetch camera LAN URLs or relay camera snapshot/live bytes
