# Design

## Context

See `proposal.md` — Why. Design-relevant facts from this tree and confirmed product
constraints:

- The host is ESP-IDF 5.5.5 (`dependencies.lock`) on ESP32-S3 (16 MB flash, 4 MB app
  slots, 7.9 MB LittleFS, 8 MB PSRAM) and ESP32-P4 (32 MB flash, 6 MB app slots, ~19.4 MB
  LittleFS, SD only on P4). Current host images are ~2 MB. The in-progress tree demonstrates
  that the S3 host runs at roughly **60 KB free internal RAM at full load** (matching the
  S3 PSRAM defaults comment: `97→61 KiB free` after moving Wi-Fi/LWIP buffers to PSRAM).
- The console is served by the router's own HTTP server on port 80 with cookie
  sessions/RBAC in `UserStore`, gzipped embedded assets (`data/index.html` 1.43 MB raw /
  213 KB gzip; `three.min.js` 166 KB gzip), `/api/*` routes, and `/ws/devices`,
  `/ws/consoles`, `/ws/interconnect` WebSockets. The cloud must serve the **same UI assets**
  itself and feed them from live/cached state, not proxy the router's HTTP server.
- Confirmed architectural constraints:
  - Cloud app ("claude") serves the identical console UI; browser data comes from router
    state pushed over WSS or from the cloud's persisted last state.
  - The VPS/cloud owner may differ from router owners. The cloud is multi-tenant: **accounts**
    own their own users and routers; **global admin** users are accountless and manage the
    cloud; **account admin** manages their account's users/routers; **base user** has a preset
    max-routers limit and can attach/use routers. Non-owners never get VPS root/SSH; they join
    an existing cloud through a cloud account join code.
  - Every cloud user has name, locked flag, max routers, created date, and rights.
  - Home console access requires two barriers: cloud login and router console login. Base-user
    router login may be remembered with the router-issued remember-me proof (encrypted at
    rest, never the router password).
  - One router connects to **only one cloud** at a time (one endpoint, one tunnel).
  - Moving mbedTLS/TLS allocations to PSRAM is **unacceptable**.
  - WebSocket client buffers stay at their current defaults.
  - Cloud-side TLS parameters may be chosen to match small router buffers.
  - Dynamic mbedTLS buffers are optional/undecided.
  - Cloud releases must update independently of router firmware while remaining compatible
    with router firmware, protocol, and UI asset versions; a PC-run script must install and
    update the cloud on the VPS using the same release/provisioning model as a router.
- Router TLS/WebSocket memory facts (current tree):
  - `CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC=y` on both host builds, so mbedTLS allocations are
    forced into internal DRAM (`components/mbedtls/port/esp_mem.c`).
  - S3: `CONFIG_MBEDTLS_ASYMMETRIC_CONTENT_LEN=y`, IN=16384, OUT=4096 → ~16.3 KiB +
    ~4.3 KiB (including record overhead) ≈ **20.6 KiB internal TLS buffers**.
  - P4: `CONFIG_MBEDTLS_ASYMMETRIC_CONTENT_LEN` not set, MAX=16384 → ~16.3 KiB + ~16.3 KiB
    ≈ **32.6 KiB internal TLS buffers**.
  - `esp_websocket_client` v1.8.0 defaults: RX+TX buffers 2 × 1024 B = 2 KiB, task stack
    4 KiB, small client/config/event/transport structures (~1–2 KiB) → roughly **7–8 KiB
    internal** plus `esp_tls_t`/mbedTLS contexts.
  - `CONFIG_MBEDTLS_SSL_PROTO_TLS1_3` is not set; TLS 1.2 only. P4 has DTLS enabled (which
    blocks ESP-IDF dynamic-buffer Kconfig); S3 has DTLS off.
- Other persisted stores follow the LittleFS JSON pattern (`InterconnectStore`), and
  `GET /api/settings/export`, `POST /api/settings/restore`, and full backup already include
  the `interconnect` slice including peer secrets. The new `cloud` slice follows that
  precedent. EEPROM `GlobalSettings` must not grow.
- Camera media is browser-direct on the local console by spec (`onvif-cameras`); remote
  browser media cannot load LAN URLs, so v1 shows camera cells unavailable in the cloud UI.
- SSH options checked: `skuodi/libssh2_esp` v1.1.0 is a port of libssh2 1.11.1 using the
  mbedTLS backend, with password and public-key auth and host-key inspection. The mbedTLS
  backend supports RSA/ECDSA but not Ed25519; the example requires PEM private keys.
- WSS options checked: Espressif's `esp_websocket_client` supports `wss://`, certificate
  PEM or `esp_crt_bundle_attach`, headers, fragmentation, ping interval, and reconnect
  timeout; omitting a certificate defaults to no verification, so verification is always
  configured. Defaults come from the v1.8.0 source.
- Cloud TLS record control: OpenSSL exposes `SSL_CTX_set_max_send_fragment` and
  `SSL_CTX_set_tlsext_max_fragment_length` (MFL, RFC 6066), but Python's `ssl` module does
  not expose either. A standard TLS terminator can cap records independently: for example
  nginx's `ssl_buffer_size 4k` caps TLS record sending (default 16 KiB), and TLS 1.2 can be
  forced explicitly. The Python cloud app can therefore listen on loopback behind nginx.
- Let's Encrypt issues short-lived (160-hour) certificates for IP addresses via the
  `shortlived` profile as well as domain certificates, allowing an IP-only VPS to present a
  publicly trusted browser/router certificate.

External references:

- [ESP WebSocket Client documentation](https://docs.espressif.com/projects/esp-protocols/esp_websocket_client/docs/latest/)
- [esp_websocket_client v1.8.0 source](https://raw.githubusercontent.com/espressif/esp-protocols/websocket-v1.8.0/components/esp_websocket_client/esp_websocket_client.c)
- [skuodi/libssh2_esp component](https://components.espressif.com/components/skuodi/libssh2_esp)
- [Let's Encrypt: 6-day and IP address certificates generally available](https://letsencrypt.org/2026/01/15/6day-and-ip-general-availability)
- [OpenSSL SSL_CTX_set_max_send_fragment / split send fragment](https://docs.openssl.org/master/man3/SSL_CTX_set_split_send_fragment/)
- [nginx ssl_buffer_size](https://nginx.org/en/docs/http/ngx_http_ssl_module.html#ssl_buffer_size)
- [ESP-IDF Kconfig reference](https://docs.espressif.com/projects/esp-idf/en/v5.5.7/esp32/api-reference/kconfig-reference.html)

## Goals / Non-Goals

**Goals:**

- Cloud owners can deploy/reconfigure a cloud on a Linux VPS over SSH without leaving SSH
  credentials on the router; non-owners can join a router to that cloud using an account
  join code without any VPS access or cloud management rights.
- Multi-tenant cloud accounts with isolated users/routers, global-admins (accountless),
  account admins, base users, per-user max-routers limits, locked flags, and join-code
  enrollment.
- The cloud app serves the identical console UI and gets its data from the router over one
  outbound authenticated WSS connection; live when online, persisted stale read-only state
  when offline, always behind two authentication barriers.
- Strong defaults at every hop: host-key confirmation, mandatory TLS verification,
  enrollment-secret hashing at cloud, cloud sessions/CSRF/tenancy checks, router
  login/RBAC enforced on online actions, remembered base-user router proof only when
  explicitly supported/encrypted, bounded/redacted logs, no HTTP proxy, no camera/media
  relay, no generic remote shell.
- Cloud releases are versioned/signed and independently updatable from a PC or router;
  cloud UI asset packs match each supported router firmware/UI version and protocol/UI
  mismatches fail clearly without mixing versions.
- Bounded firmware cost: one WSS socket, 4 KiB TLS records, default WebSocket buffers,
  ~45–50 KiB peak internal RAM for TLS/WSS, ≤~128 KiB PSRAM for state/RPC queues and
  snapshots, no mbedTLS in PSRAM, graceful behavior on S3 and P4.

**Non-Goals:**

- Unattended/automatic cloud OTA updates or cloud-initiated router firmware updates.
- HTTP/API/static-asset reverse proxying, loopback proxy streams, raw TCP stream windows,
  or multiple simultaneous clouds per router.
- Cross-account visibility/management, global admins tied to an account, storing router
  passwords on the cloud, or letting router owners manage the VPS/cloud.
- Camera snapshot/live relay, SSO/federated router login, cloud-side management of router
  local users/passwords, offline control of a disconnected router, or independent cloud app
  updates outside firmware releases.
- Moving TLS buffers/keys to PSRAM, or requiring dynamic mbedTLS buffers in v1.
- A general SSH terminal, arbitrary remote command API, or changing VPS SSH/root policy.

## Decisions

### 1. Cloud app package, shared UI assets, and 4 KiB TLS terminator

The cloud service is Python 3 in `cloud/`, packaged together with a version-matched copy of
the console UI assets (`data/index.html`, `data/user.html`, CSS, JS, translations) as a
gzip/zip bundle embedded in firmware (`include/generated/EmbeddedCloudApp.h`, generated and
checked in like the web assets; `platformio.ini` is not changed). The router streams the
bundle over SSH and checks the embedded SHA-256 digest on the VPS before extraction or
service start. This fits internal flash on S3 and P4, requires no SD card, and keeps the
cloud UI/API contract aligned with the router firmware.

On the VPS the bundle lives in `/opt/miniha-cloud`, with a pinned hash-locked Python virtual
environment; configuration is `/etc/miniha-cloud`, state is `/var/lib/miniha-cloud`, and
application code is root-owned while services run under dedicated unprivileged users.
Python dependencies stay small: `aiohttp` for cloud UI/API/WebSocket serving, `cryptography`
plus `acme` for ACME/TLS, stdlib `sqlite3` for state, and stdlib `hashlib.scrypt` for
password hashing; requirements are pinned with hashes.

Because Python's `ssl` module cannot cap TLS record size, the cloud app listens on
**loopback HTTP** behind a TLS terminator (nginx or an equivalent package installed by
provisioning). The terminator:
- terminates HTTPS/WSS on port 443 and handles port 80 redirect/ACME validation;
- negotiates **TLS 1.2** (matching router firmware, which has TLS 1.3 disabled) and caps
  outbound TLS records at **4 KiB** (`ssl_buffer_size 4k` in nginx; verified on the wire);
- serves the cloud app as its only upstream, preserving WebSocket upgrades at the cloud UI
  WebSocket path;
- renews ACME certificates for the configured domain or short-lived VPS IP certificate.

The router-side mbedTLS buffers can then be set to 4 KiB in + 4 KiB out
(`CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=4096`, `OUT_CONTENT_LEN=4096`), reducing TLS buffers
from ~20.6 KiB to ~8.6 KiB on S3 and ~32.6 KiB to ~8.6 KiB on P4. That sdkconfig change is
made only with explicit human approval during implementation (AGENTS §10) and only after
verifying the real certificate chain handshake fits within the 4 KiB inbound limit. If a
chain does not fit, 8 KiB is the fallback for the inbound buffer. Dynamic mbedTLS buffers
remain optional and undecided; PSRAM for mbedTLS is rejected.

Alternatives considered: server-code-only record capping in Python (no public stdlib API;
OpenSSL exposes it but Python does not), PSRAM-allocated mbedTLS buffers (rejected for
security), Go/C++/Java cloud binaries (larger artifacts, harder VPS/arm deployment, or
heavier runtimes).

### 2. Cloud-hosted UI + single WSS state/event and RPC protocol

There is **no HTTP or static-asset/API reverse proxy**. The browser talks only to the cloud:

- Cloud serves the identical console UI assets from its bundle at the site root (and the
  `/cloud` portal) and exposes cloud-side APIs/browser WebSockets for data and actions.
- Router opens one outbound WSS connection (`wss://<cloud-host>/...`) and never opens an
  inbound port. After TLS verification and enrollment authentication, the router sends
  versioned binary/JSON messages:
  - **state**: bounded initial snapshot on connect, then coalesced deltas/events and
    periodic refresh, covering router identity/firmware, status, device registry,
    device/sensor state, and reportable values needed by the console UI;
  - **RPC request/response**: bounded requests from cloud (login/logout, remember-me proof
    issue/validation, supported console actions, settings changes, device/automation
    commands) with request ids; router executes the same local console logic and returns a
    bounded response plus resulting state/events;
  - **heartbeat/control**: ping/pong, shutdown/revoke, protocol/version errors.
- No raw TCP/HTTP streams, no loopback proxy, no per-request sockets. Message/frame sizes,
  concurrent request handling, queue depth, and snapshot size have fixed bounds. State
  messages exclude secrets (no user password hashes, camera credentials, Wi-Fi credentials,
  SSH material, or enrollment secret).
- **Live/offline UI**: cloud state DB stores the latest bounded snapshot and last-online
  UTC timestamp. Browser cloud APIs/WebSockets serve live data only after barrier 1 (cloud
  session) and barrier 2 (router console login or valid remembered base-user proof) are
  satisfied; when offline and barrier 2 is satisfied, cloud serves the persisted snapshot
  clearly marked stale and read-only, otherwise only router availability/last-online
  metadata. Offline actions return unavailable and are never queued as live commands.
- **Authentication and rights (two barriers + remembered base-user login)**:
  - Barrier 1: cloud account login with tenant/account scope and rights (global admin
    accountless; account admin only own account; base user limited by max routers).
  - Barrier 2: router console login validated by the router over WSS RPC. Router roles and
    RBAC remain authoritative on every action. Router-issued remember-me rules are honoured
    over RPC (admin remember-me remains ignored).
  - For cloud `base user` rights, after successful router simple-user login with remember-me
    the cloud may persist the router-issued remember-me proof per cloud user+router,
    encrypted at rest with a service key, never the router password. It satisfies barrier 2
    on later visits while valid. It is cleared on logout/forget, cloud user/account block or
    delete, access revocation, or router removal; if the router rejects it (router password
    change/block), cloud clears it and prompts login again. Account-admin/global-admin
    router logins are never remembered.
  - Other router session credentials live only in volatile cloud session memory and clear
    on logout/expiry/router switch. Cloud stores no router passwords or router user hashes.
  - Offline cached state requires barrier 2 to have been satisfied (active router session or
    valid remembered base-user proof); otherwise only router metadata/last-online is shown.
  - Local console (HTTP/WS, sessions, RBAC) is unchanged.
- **One cloud per router**: router persists one endpoint/id/secret; deploying/joining another
  cloud replaces it and stops the previous tunnel after confirmation. Cloud may keep a stale
  entry for an old cloud only if revocation was unreachable; cloud admin can remove it.
- **Cameras**: cloud UI does not fetch LAN camera URLs; shared UI assets receive a
  cloud-mode context (not a proxy cookie) and render camera cells unavailable. Router-side
  e-mail snapshot fetching is unchanged.
- **State/UI scope**: the cloud UI needs enough state and RPC coverage to behave like the
  local console for online operations when the router session has rights; offline coverage
  is read-only cached state, not editing. Shared UI assets carry a cloud transport adapter
  (mode/context) while the local router transport remains unchanged.

Alternatives considered: transparent HTTP/WS proxy to router port 80 (rejected by product
clarification; costs many streams/sockets and duplicates router UI over HTTP), RPC-per-UI
without cached state (cannot meet offline last-state requirement), per-endpoint cloud
reimplementation without router RPC (duplicates all router business logic and breaks
"same UI/actions when online").

### 3. Router memory budget

Measured from the current config and the 4 KiB TLS record decision:

- **Internal RAM (TLS/WSS)**: mbedTLS I/O buffers ~8.6 KiB (4 KiB + 4 KiB + record
  overhead), default WebSocket client ~7–8 KiB (2 KiB RX/TX buffers + 4 KiB task stack +
  structs/queue), plus mbedTLS/esp-tls contexts, certificate chain/CA parse, and handshake
  temporaries. Budget **~45–50 KiB peak internal RAM** per cloud connection. mbedTLS
  allocations remain internal (`CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC=y`); PSRAM TLS is
  explicitly rejected.
- **PSRAM**: bounded state/RPC message queues, snapshot building, and cached frames live in
  PSRAM, with a target cap of **≤~128 KiB worst case**. No stream windows, no loopback
  proxy buffers. Snapshot/queue bounds and lazy allocation keep typical use much lower.
- **Sockets**: one outbound WSS socket; no per-browser/per-request loopback sockets.
- **S3 feasibility**: with ~60 KB free internal RAM at full load, 45–50 KiB peak leaves
  only ~10–25 KiB headroom, so S3 support is gated on a bench measurement under full load;
  if it cannot stay safely above the low-memory failsafe threshold, the feature must be
  disabled on S3 with clear UI messaging (or dynamic buffers enabled if accepted later).
  P4 has more headroom.
- Dynamic buffers (`CONFIG_MBEDTLS_DYNAMIC_BUFFER`) would reduce idle TLS buffer use on S3
  (S3 has DTLS off; P4 has DTLS on so it is ineligible unless DTLS is disabled) but remain
  an undecided optional optimization.

### 4. Router-hosted SSH onboarding engine over libssh2

Add `skuodi/libssh2_esp` (pinned 1.1.0, BSD-3-Clause, mbedTLS backend) and
`espressif/esp_websocket_client` as managed components in `src/idf_component.yml` /
`dependencies.lock`. The SSH client runs in one bounded task (PSRAM-backed buffers/stack
where allowed) so the host loop and local console stay responsive.

- **Host key**: after `libssh2_session_handshake` and before userauth, obtain the server host
  key, compute and display SHA-256 fingerprint, and wait for explicit operator confirmation.
  Persist a non-secret pin per VPS endpoint in host storage; a mismatch refuses until an
  explicit reset. No TOFU auto-accept.
- **Auth**: `libssh2_userauth_password` for passwords; memory-based public-key auth for
  unencrypted PEM RSA/ECDSA keys (never written to flash). Unsupported OpenSSH/Ed25519/
  encrypted key input is rejected before connecting with an actionable message. Target
  IPv4/hostname-resolved-IPv4 covers the onboarding requirement.
- **Restricted exec**: an internal exec runner opens SSH exec channels only for fixed,
  versioned provisioning operations with structured arguments, streaming stdin for secrets
  and bundle bytes and reading bounded, redacted output. No endpoint, UI field, or tunnel
  frame can supply arbitrary commands or paths. Secrets are passed via stdin/config files
  with restrictive permissions, never argv/logs.
- **Detection**: read `/etc/os-release`, require PID 1 systemd, choose apt-get or dnf/yum,
  confirm root (`id -u` = 0) or passwordless sudo (`sudo -n true`), and probe the cloud app
  marker `/etc/miniha-cloud/instance.json` plus management CLI version/status.
- **Clean install (cloud owner with VPS root)**: install required packages (`python3`,
  venv/pip, `ca-certificates`, archive tools, nginx/equiv TLS terminator), create
  unprivileged service users/dirs, stream+verify+extract the embedded cloud bundle (Python
  app + shared UI assets), create the venv and hash-locked requirements, configure the TLS
  terminator (TLS 1.2, 4 KiB record cap, loopback Python upstream, ACL/port 80), harden the
  systemd unit(s), configure firewall (ufw/firewalld only if active) for 80/443, call the
  management CLI to initialize the **first global admin** (accountless; username/password
  from stdin), enable/start services, and obtain TLS via ACME with an automatic renewal
  timer. Deployment does not create an account or auto-enroll the deploying router; router
  attachment uses the account join-code flow. Re-running is idempotent; existing
  app/service is never overwritten on failure; VPS SSH config and root login policy are
  never edited.
- **Existing cloud app (cloud owner with VPS root)**: verify marker/CLI compatibility,
  shared UI asset version, and TLS terminator configuration (including 4 KiB record cap),
  apply public host/TLS config without overwriting existing accounts/users/routers/state,
  initialize the first global admin only if the instance has none, and ensure services are
  enabled. Incompatible/partial installs fail untouched; no router binding occurs here.
- **Join existing cloud (no VPS access)**: router admin enters cloud URL + short-lived
  single-use account join code generated by a cloud account user from the portal (only when
  unlocked and below preset `max routers`). The router verifies cloud TLS, calls the cloud
  HTTPS join endpoint to redeem the code, stores the returned router id/enrollment secret as
  its single cloud connection after confirming replacement of any existing cloud, and starts
  the WSS tunnel. The join endpoint atomically enforces account/user lock state and the
  per-user router quota, stores only secret hashes, and rejects expired/used/over-limit codes.
  The join code is never persisted/logged and is cleared from UI/API/memory on finish/fail/
  cancel. Non-owners gain no VPS access or cloud management rights.
- **Credentials lifecycle (deploy)**: SSH password/key live in a PSRAM request buffer and
  transient SSH task context only; explicit volatile zeroization on success/failure/cancel;
  HTTP JSON body buffers are cleared after parsing; logs/status never include values;
  deployment does not alter the router's existing cloud connection or start a tunnel.
  Deployment API is `isAdmin`-only, one operation at a time, cancellable, with stage/status
  polling.
- **Management CLI contract** (`miniha-cloudctl` in the installed venv; root-invoked by
  provisioning): `status --json`, `init-admin` (first global admin username + password from
  stdin; fails if already initialized), `revoke-router --id` (admin recovery/unlink).
  Accounts/users/join codes/router enrollment are managed through the cloud portal/API and
  the join endpoint, backed by the same SQLite store; CLI writes are atomic and signals or
  restarts services when configuration or active connections must change.

### 5. Cloud relay service, tenancy, rights, two-barrier auth, and offline cache

- **Public surface**: TLS terminator on 443/80 in front of loopback Python app. `/cloud`
  is the multi-tenant portal; `/` and console asset paths serve the shared console UI from
  cloud assets; cloud UI APIs/WebSockets run on cloud and use state cache/WSS RPC.
- **Accounts and users**: SQLite tables `accounts`, `users`, `routers`, `join_codes`,
  `sessions`, `remembered_router_logins`, router state cache, and metadata. Each account
  owns its users and routers; users/routers cannot be shared across accounts. Users have:
  unique name, salted `hashlib.scrypt` password hash, account id (NULL only for global
  admins), locked flag, `max_routers`, created date, and exactly one right: `global admin`
  (accountless; manages all accounts, cloud users, router limits, routers, instance
  settings), `account admin` (manages only own account's users, router limits, routers),
  or `base user` (adds routers up to `max_routers`, uses home consoles, cannot manage
  users/other routers/cloud). Global admins manage accounts/cloud admins via the portal.
- **Join codes and router limits**: an unlocked account user below their `max_routers`
  limit creates a short-lived single-use join code in the portal, stored as a hash and bound
  to account+user. The router redeems it via an HTTPS cloud endpoint (TLS verified);
  redemption atomically checks code validity, user/account lock, and remaining quota,
  creates the router under that account, stores only the enrollment-secret hash, and
  returns router id/secret. Errors cover expired/used/locked/over-limit with no router
  created. No VPS SSH or cloud management rights are involved.
- **Two-barrier home console auth and remembered base-user login**: barrier 1 is cloud
  login with Secure/HttpOnly/SameSite cookie, CSRF, login rate limiting/backoff, account
  scope checks; barrier 2 is router console login via WSS RPC, with router roles/RBAC
  authoritative. For cloud `base user` rights, when router simple-user login returns a
  router remember-me proof, the cloud may persist that proof per cloud user+router,
  encrypted at rest using a service key; it satisfies barrier 2 on later visits while
  valid. The router password is never stored. Proofs clear on logout/forget, cloud user/
  account block/delete, access revocation, or router removal; rejected proofs (router
  password change/block) are deleted and login re-prompted. Account-admin/global-admin
  router sessions are never remembered; their session/rights stay only in volatile cloud
  session state and clear on logout/expiry/router switch. Offline cached state is shown only
  when barrier 2 is satisfied (active session or remembered base-user proof).
- **Router selection and cloud UI**: every cloud UI/API request and browser WebSocket
  checks the cloud session, account scope, router membership, and barrier-2 state before
  exposing data or forwarding actions. Selecting a router binds that router to the cloud
  session; browser UI derives live data from the cloud state cache updated over WSS and
  uses stale cached state only when offline and barrier 2 is satisfied. Logout/session
  expiry/account block/revoke closes affected browser WebSockets; no account/router data
  crosses scopes.
- **State cache**: SQLite WAL under `/var/lib/miniha-cloud` (service-user owned, 0600) or
  equivalent restricted state store. Each router stores `last_online_at` (UTC, updated on
  connect/heartbeat/disconnect and persisted) and a bounded latest state snapshot JSON;
  writes are transactional/atomic and invalid cache records are discarded safely. Routers
  are offline after service restart until they reconnect; fresh snapshots replace stale
  ones atomically. State excludes credentials/hashes/secrets.
- **TLS/terminator**: ACME HTTP-01 on port 80 for configured public domain, or VPS IP with
  the `shortlived` profile; automatic renewal timer; operator-supplied cert/key supported
  for existing deployments; TLS 1.2 compatible; outbound records capped at 4 KiB. Plaintext
  portal/UI traffic is never served. Self-signed certs are usable only with an explicitly
  confirmed router pin; ACME failure is surfaced, not silently bypassed.
- **Hardening**: dedicated unprivileged service users, systemd sandboxing, root-owned code,
  restricted config/state, no shell through web app, no camera URLs/media fetched by cloud,
  no router passwords/non-remembered router session credentials/SSH creds persisted; only
  encrypted base-user remember-me proofs may be stored; logs redact secrets/bodies.

### 6. Router settings, UI, and camera behavior

- New LittleFS store (`CloudStore`) keeps endpoint, router name/id, enrollment secret,
  enable flag, TLS pin, and non-secret host-key pin. Runtime state (connected/offline,
  last error, timestamps, counters) is separate and never persisted into settings. The
  `cloud` slice is added to `/api/settings/export`, `/api/settings/restore`, and full
  backup/restore following the existing `interconnect` slice pattern (admin-only; SSH
  credentials do not exist in the store so cannot be exported).
- The **Interconnection** main section gains two subtabs: **Local** (selected by default;
  contains all existing Interconnection content unchanged) and **Cloud** (admin-only; all
  cloud UI). No separate Cloud sidebar entry is added; the global search entry **Cloud**
  navigates to Interconnection → Cloud tab. The Cloud tab offers both **Deploy cloud** (VPS
  owner with root SSH: creates the cloud and first global admin only) and **Join cloud**
  (router owner without VPS access: cloud URL + account join code, no SSH/cloud management
  fields, confirm replacing an existing cloud, clear join code after finish). The UI
  follows repo web rules: enabled controls use normal colors, content-width buttons, confirm
  before unlink, secrets never prefilled, progress and cancel visible, no pre-created/mock
  rows. UI strings are added to existing English/Russian translation maps where the console
  uses them.
- Shared UI assets (used by router locally and served by cloud) need a cloud-mode context
  provided by the cloud app/API (not a proxy cookie); firmware-side tests verify both
  `data/index.html` and `data/user.html` render an unavailable-in-cloud placeholder for
  camera cells when that context is present and do not request LAN media URLs. Local
  access keeps current browser-direct media behavior; firmware-side ONVIF update/email
  snapshot paths are untouched.
- Maintenance export hint and restore confirmation mention that cloud connection settings
  are included/replaced and that VPS SSH credentials and join codes are never stored/exported.

### 7. Cloud release lifecycle, PC installer/updater, and UI/protocol compatibility

- **Release archive and manifest**: a cloud release is a versioned archive containing the
  Python service, TLS terminator config templates, pinned requirements, systemd units, a
  manifest with cloud version, supported router protocol range, one or more console UI asset
  packs keyed by router firmware/UI asset version, and integrity/signature data. The
  manifest includes SHA-256 digests of every member and a detached ECDSA P-256 signature
  (verifiable by PC/cloud and mbedTLS on the router); the release public key is pinned in
  the installer/bundle. Any digest/signature mismatch aborts before extraction or
  activation. Each UI asset pack is byte-identical to the corresponding router firmware's
  embedded console UI assets (parity check at build time).
- **PC installer/updater script**: `scripts/cloud-install.sh` is a POSIX shell script
  runnable on Linux/macOS/WSL with standard SSH tools. It accepts a local release archive
  or HTTPS release URL plus VPS address/SSH auth, verifies the VPS host key (pin/explicit
  confirmation, mismatch refused), supports password or unencrypted PEM key auth, detects
  Debian-like/Red Hat-like systemd hosts, and performs `install`, `update`, `repair`, and
  `status` using the same release manifest/provisioning actions as router deployment. It
  never leaves SSH credentials/temp secrets on the VPS and never edits VPS SSH/root policy.
- **Atomic update, migration, rollback**: services/app live in versioned directories under
  `/opt/miniha-cloud/releases/<version>` with `/opt/miniha-cloud/current` symlink or
  equivalent atomic activation; config/state stay in `/etc/miniha-cloud` and
  `/var/lib/miniha-cloud`. Before running migrations the installer backs up SQLite/state
  (consistent backup), applies migrations, updates TLS terminator/systemd config, restarts,
  and runs a health check (HTTPS health endpoint, schema/state load, UI asset pack presence).
  Any failure restores previous state backup + previous active release and health-checks
  it. Same-version repair reinstalls services/assets without corrupting data. Router
  deployment uses the same manifest/install logic with its embedded bundle.
- **Compatibility matrix and handshake**: manifest declares supported router protocol
  versions and bundled UI asset packs (`routerUiAssetVersion`/firmware version keys). Router
  hello includes host firmware version, UI asset version/hash, and protocol version. Cloud
  validates protocol compatibility and responds with selected protocol + UI compatibility
  status; unsupported protocol or missing UI pack marks the router
  `incompatible/update-required` in portal/status and sends no state/RPC as if compatible.
  Router closes/marks incompatible-cloud on protocol/UI mismatch and keeps its local LAN
  console fully working. Cloud UI serves the UI asset pack matching the selected router's
  version; multiple routers with different supported firmware/UI versions coexist. Cloud
  does not push router firmware; compatibility failures tell the operator which side to
  update.
- **Alternatives considered**: serving one latest UI for all router versions (breaks exact
  same UI / may send unsupported API fields), uploading router UI assets over WSS on every
  connect (bandwidth/trust/duplication), and automatic cloud OTA (not requested; PC script
  gives explicit operator control and rollback).

## Risks / Trade-offs

- **Cloud/UI version skew across routers** → signed manifest with protocol range + UI asset
  packs per router UI version, handshake version/UI negotiation, per-router UI asset
  selection, incompatible/update-required states, and parity checks at build/test time;
  router local UI remains independent.
- **Cloud update failures** → versioned releases, state backup before migrations, atomic
  activation, health checks, automatic rollback to previous release/state, same-version
  repair test; PC script verifies signed release and host key before changes.
- **PC environment differences** → POSIX shell script with SSH/standard utilities, Linux/
  macOS/WSL documented; supports Debian-like/Red Hat-like VPS package paths; VPS SSH core
  untouched.
- **S3 headroom is tight** (~60 KB free at full load vs ~45–50 KB peak TLS/WSS) → 4 KiB
  TLS records via the cloud terminator, one socket, no proxy streams, no PSRAM TLS; bench
  measurement is a release gate. If the S3 margin is insufficient, the fallback is to gate
  cloud mode off on S3 with clear UI messaging (or accept dynamic buffers later).
- **Cloud UI/state parity** ("exactly the same UI/actions") → cloud bundles same UI assets
  version-matched to firmware; cloud UI APIs/transport adapter and router state/RPC
  coverage must track console capabilities; version handshake rejects mismatched cloud/UI
  versions.
- **Multi-tenant isolation** → every query/action scoped by account/rights with tests for
  cross-account denial, global-admin accountless enforcement, locked users, per-user
  max-router limits, and join-code single-use/quota atomicity.
- **Join-code exposure** → short-lived single-use hashed codes, TLS-only redemption, rate
  limiting/error hygiene, never logged/persisted on router; failed redemption preserves
  prior cloud config.
- **Remembered base-user router login** → router-issued remember-me proof only (never
  password), encrypted at rest with service key, cleared on logout/forget/block/delete/
  revoke/removal; invalidated when router password changes/blocks; admin router sessions
  never remembered; offline cached state requires barrier 2.
- **Cloud ownership/rights mistakes** → explicit roles (`global admin`, `account admin`,
  `base user`), accountless global admin validation, portal UI hides unavailable controls,
  and server-side authorization on every endpoint.
- **State sync/rules complexity** → bounded versioned state snapshots/events, explicit
  truncation flag, schema validation, and tests for online/offline transitions; router
  remains source of truth and enforces login/RBAC for actions.
- **TLS record cap vs certificate chain** → 4 KiB records must fit the certificate chain
  during handshake; verify real Let's Encrypt chain and record sizes, fallback to 8 KiB
  inbound content length if required.
- **TLS terminator adds a VPS service** → nginx/equiv is a mature package managed by
  onboarding/systemd; hardening, renewal, config generation, and firewall tested on both
  distro families.
- **Unsupported SSH key formats** (OpenSSH default/Ed25519 or encrypted keys) → password
  auth and PEM RSA/ECDSA keys work; reject unsupported input before connecting with clear
  help; validate against Debian/RHEL OpenSSH defaults and document the limitation.
- **libssh2 component is a small third-party port** → pin version + license-reviewed
  component, test interoperability against current OpenSSH on Debian/RHEL-like images, keep
  the wrapper isolated so it can be replaced; never fall back to unverified SSH.
- **Internet-facing cloud service** → small audited dependency set, systemd sandboxing,
  scrypt hashes, CSRF/rate limiting/ACL checks on every request/WS, TLS-only, no generic
  shell, redacted logs, and a dedicated security test pass in tasks.
- **mbedTLS PSRAM rejected** → all TLS memory stays internal; only bounded state/RPC data
  queues use PSRAM (≤~128 KiB).
- **Single-cloud replacement** → joining a new cloud asks for confirmation, stops the old
  tunnel, and replaces stored config only after successful redemption; if old cloud was
  unreachable, its stale router registry entry may remain until removed in its portal/CLI.
- **Cloud owner vs router owner** → deployment CLI/SSH is restricted to the cloud owner;
  non-owner routers only join via account join code and never receive VPS credentials or
  cloud-management controls.
- **Selected router/a browser session** → cloud UI handles one selected router at a time per
  browser session; switching is explicit and no data crosses routers.
- **ACME IP certificates are short-lived and require port 80/443 reachability** → automated
  renewal timer twice daily, clear onboarding failure when unreachable, optional domain or
  operator-supplied cert path; test with ACME staging and monitor renewal.
- **Enrollment secret is included in admin-only settings export/full backup** (like
  interconnect peer secrets) → required for a restored router to reconnect; treat export as
  sensitive, keep SSH credentials out, rotate via unlink.
- **Cloud tunnel requires trustworthy wall clock for TLS** → fail closed and surface
  "waiting for time sync" in status rather than disabling verification.
- **Camera limitation may confuse users** → explicit unavailable placeholder in cloud UI for
  both consoles and portal text; camera relay is a separate proposal.
- **Certificate/ACME and Python dependency availability on Red Hat-like distros** → pin
  versions and verify install paths on both a Debian-like and a Red Hat-like VM as release
  gates.

## Migration Plan

- No data migration: existing routers have no cloud config and behave exactly as before;
  cloud stays disabled until onboarding. This proposal revision updates planning artifacts
  only; no implementation exists yet.
- Delivery order: cloud app package/UI hosting/TLS terminator/accounts/rights/join
  codes/release manifest/UI asset packs/tests → router CloudStore + WSS state/RPC protocol/
  client + two-barrier/remembered login + compatibility handshake → PC installer/updater
  script + cloud-owner SSH deployment engine + router join-cloud flow → shared UI
  assets/cloud-mode behavior → end-to-end verification on Debian-like and Red Hat-like VPS
  images. Each milestone can land without exposing the feature until the final UI enables it.
- Sdkconfig buffer tuning (4 KiB mbedTLS content lengths) is a separate explicit-approval
  step during implementation; the firmware remains on current TLS buffer sizes until then.
- Rollback: admin uses **Unlink cloud** to stop the tunnel and clear local enrollment, then
  removes the VPS services/directories if desired; older firmware ignores the new LittleFS
  file and the cloud service simply has no connected router. Firmware rollback uses the
  normal joined firmware path and does not touch the slave.
- Verification gates: both host builds fit app slots; S3/P4 full-load memory measurement;
  cloud serves UI and live state over WSS; multi-account isolation/rights/max-router limit/
  join-code tests; two-barrier access and remembered base-user login/revocation tests;
  offline cache survives VPS reboot; action RPC honors router login/RBAC; TLS/ACME staging
  + 4 KiB record check; PC installer install/update/repair/rollback and signed manifest
  verification; multi-router-version UI asset selection/compatibility mismatch tests; no
  secrets in logs/cache/exports; no camera media requests.

## Open Questions

- Whether to enable dynamic mbedTLS buffers on S3 (and whether to disable DTLS on P4 to
  allow it there) after bench memory numbers exist.
- Whether a later hardening change adds mutual TLS client certificates for the router
  tunnel in addition to the enrollment secret.
- Camera relay design (snapshots vs live) remains deferred to a separate proposal.
- SSO mapping cloud identities to router console roles remains a future option.
- Whether cloud UI needs an offline write queue is explicitly no for v1 (offline is
  read-only cached state).
- Release signing-key custody/publishing pipeline (where the ECDSA P-256 release key lives
  and how releases are published) is an implementation/ops decision deferred until the
  installer/release pipeline is built; the manifest/signature verification contract is
  fixed here.
