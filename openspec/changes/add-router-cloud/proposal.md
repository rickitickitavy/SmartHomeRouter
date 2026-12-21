# Proposal

## Why

The Mini-HA console is reachable only on the router's own LAN, so remote access today
requires a VPN or inbound port forwarding that many users cannot or should not set up.
Users want to reach their router consoles through a private cloud running on a VPS. The
cloud and VPS may belong to one person or organization while other people only attach their
own routers to that cloud as account users; they do not administer the VPS or cloud itself.
The cloud serves the console UI itself and gets data from routers over outbound encrypted
WebSocket connections, while exposing each user's home consoles behind two authentication
barriers: cloud login and router console login, with the base-user router login optionally
remembered. The cloud is also updated independently of router firmware, so releases must
version cloud UI assets and enforce compatibility with each router's firmware/protocol/UI
version; a PC-executable script must install and update the cloud on the VPS using the same
release/provisioning model as the router. This must be deployable and safe without Linux
administration skills on the VPS, without leaving root SSH credentials on the router or VPS,
and with strict separation between cloud accounts and users.

## What Changes

- **Cloud-owner deployment over SSH.** An admin-only **Cloud** subtab in the
  **Interconnection** section lets the cloud owner (who has root SSH access to the VPS)
  deploy or reconfigure the cloud service.
  It collects the VPS address, SSH port, login user, and password or unencrypted PEM
  RSA/ECDSA private key; confirms the VPS host-key fingerprint; detects Debian-like/Red Hat-
  like distros and clean versus existing cloud app; installs packages, streams the router-
  hosted Python/UI bundle, installs a hardened TLS terminator with a ≤4 KiB TLS record cap,
  configures firewall/ACME, and initializes the first **global admin** account (not tied to
  any account). On success the router forgets the SSH credentials; it never persists,
  exports, or logs them. Non-owners never use this flow and never receive VPS access.
- **Join existing cloud via account join code.** A router administrator can attach a router
  to someone else's cloud without SSH or VPS management. A logged-in cloud account user
  (account admin or base user, with router-add rights and below the user's preset
  `max routers` limit) chooses **Add router** in the cloud portal and receives a short-lived
  single-use join code. On the router, the admin enters the cloud URL and join code; the
  router verifies the cloud TLS certificate, redeems the code over HTTPS, stores its single
  cloud endpoint/router id/enrollment secret, and starts the outbound WSS connection.
- **Multi-tenant cloud accounts and rights.** The cloud instance has **accounts** (tenants);
  each account owns its own users and routers. Cloud **global admin** users are not
  connected to any account and manage the cloud/accounts/all routers. **Account admin**
  users manage their own account's users and routers (including per-user max-router limits);
  **base user** accounts can add their own/account routers up to their preset limit and use
  home consoles; none can manage the cloud instance or other accounts. Every cloud user has
  name, locked flag, max routers, created date, rights, and credentials; accounts/users/
  routers are isolated from other accounts. Only account users log into their cloud
  account; global admins have their own cloud administration scope.
- **Router-hosted Python cloud bundle.** The cloud service is Python 3 plus version-matched
  console UI asset packs (operator and simple-user pages, CSS, JS) for supported router
  firmware/UI versions and a signed release manifest declaring cloud version, router
  protocol range, and UI compatibility, packaged as a zip embedded in host firmware
  (internal flash; no SD requirement), with pinned dependencies installed into a VPS
  virtual environment by provisioning. The bundle is streamed over SSH and
  digest/signature-verified before installation.
- **PC-run cloud installer/updater and compatibility lifecycle.** A POSIX shell script run
  on a PC connects to the VPS over SSH (host-key verification, password or PEM key, no
  credentials left on the VPS) and performs install, update, repair, or status using the
  same signed release archive/provisioning model as the router. Releases install into
  versioned directories with atomic activation, state migration backups, health checks, and
  automatic rollback on failure. Cloud UI assets are versioned per router firmware/UI
  version; routers report protocol/firmware/UI asset versions on WSS hello, the cloud selects
  the matching UI asset pack per router, and protocol/UI mismatches mark the router
  incompatible/update-required instead of mixing UI versions. Multiple supported router
  versions can coexist on one cloud.
- **Cloud-hosted UI and single WSS state/command channel.** The VPS serves the same UI
  assets as the router; browsers use cloud HTTPS and WebSocket APIs, never the router's
  HTTP port. Each router keeps one authenticated outbound WSS/TLS connection to one cloud,
  verifying the server certificate. The router publishes bounded live state/events (router
  status, device registry, device/sensor state, reportable values) and accepts bounded
  request/response commands, settings actions, and router login/logout plus remember-me
  proof validation over the same WSS channel. There is no HTTP, CSS/JS, or API reverse
  proxying, no loopback proxy stream pool, and no second cloud connection per router.
- **Two authentication barriers and remembered base-user login.** Cloud UI access always
  requires a cloud session. Opening a router's home console/state additionally requires the
  router's own console login (validated over WSS) and router RBAC. For cloud **base user**
  rights, the cloud may remember the router base-user login after first successful router
  sign-in using the router-issued remember-me proof (never the router password), encrypted
  at rest and cleared on logout/forget, block/delete, access revocation, or router removal;
  the router still invalidates it on router password change/block. Account/global admins do
  not get remembered router-admin credentials. Offline cached state is shown only to users
  who have satisfied both barriers; others see only router availability/last-online
  metadata until the router is online.
- **Cloud relay and offline cache.** The VPS terminates HTTPS/WSS (ACME domain or VPS IP
  certificate with automatic renewal; TLS terminator caps records at 4 KiB and uses TLS 1.2
  compatible with router buffers), serves the shared console UI and account portal,
  authenticates cloud users, enforces account/rights/limits, lists routers with
  online/offline state and last-online time, and shows live state when online or cached last
  state marked stale/read-only when offline. Online actions execute on the router through
  WSS RPC; routers remain the source of truth for local users/roles.
- **Bounded router memory footprint.** The cloud feature keeps mbedTLS allocations in
  internal RAM (no PSRAM for TLS), uses default WebSocket client buffers, and targets about
  45–50 KiB peak internal RAM for TLS/WSS with 4 KiB TLS records, one outbound WSS socket,
  and at most ~128 KiB PSRAM for bounded state/RPC message queues and snapshots. Dynamic
  mbedTLS buffers are optional and not required by this proposal.
- **Persisted cloud connection config.** One cloud endpoint, router id/name, enrollment
  secret, enable flag, and TLS pin are persisted on the router and included in global
  settings export/restore/full backup so a restored router can reconnect. Re-joining another
  cloud replaces this configuration. SSH credentials are never persisted and therefore
  never exported. Runtime connectivity, last-seen, and cached sensor telemetry stay out of
  settings.
- **Cameras in v1.** No camera snapshot or live media is relayed through the cloud. In the
  cloud-hosted console, camera cells in both the operator and simple-user pages show an
  unavailable-in-cloud state and do not request LAN camera URLs; local browser-direct
  camera media and router-side e-mail snapshots are unchanged.
- **Firmware version.** Host build bumps to `S3-5.1.14` and `P4-5.1.14`; the slave version
  is unchanged because no slave source changes.

Explicitly not in this change:

- HTTP/API/static-asset reverse proxying, raw TCP stream multiplexing, loopback console
  proxy streams, or a second simultaneous cloud connection from one router.
- Moving mbedTLS/TLS memory into PSRAM, or requiring dynamic mbedTLS buffers.
- Cross-account access, sharing a user across accounts, global admins tied to an account,
  storing router passwords on the cloud, or letting router owners manage the VPS/cloud.
- Camera snapshot/live media relay, WebRTC/RTSP processing, or changes to e-mail camera
  attachments (a separate follow-up proposal).
- Single sign-on between cloud accounts and router console users, or cloud-side management
  of router local users/passwords (router console login remains the second barrier).
- A generic SSH terminal or arbitrary remote-command UI. The SSH runner supports only the
  provisioning steps; VPS SSH server configuration and root login policy are not changed.
- Automatic/unattended cloud OTA updates, cloud-initiated router firmware updates, remote
  control while a router is offline, and mobile apps.

## Capabilities

### New Capabilities

- `router-cloud-onboarding`: Cloud-owner VPS deployment via SSH (host-key confirmation,
  distro/install-mode detection, bundle/UI/TLS-terminator deployment, first global admin)
  and non-owner router join via a cloud account join code; credential zero-retention.
- `router-cloud-tunnel`: Router's single outbound authenticated WSS tunnel to one cloud,
  TLS verification, state/event publication, bounded action/login/remember-me RPC, resource
  bounds, reconnect/status behavior, and persisted cloud connection settings with
  export/restore.
- `cloud-relay`: VPS cloud service behavior — hardened deployment, TLS/ACME with 4 KiB
  record cap, multi-tenant accounts/users/rights/router limits, join codes, cloud-hosted
  identical UI assets, two-barrier router login with remembered base-user proof, live/cached
  state view, WSS state/command relay, offline cache, and enrollment CLI.
- `cloud-lifecycle`: Versioned/signed cloud release archives and UI asset packs, PC-run
  SSH installer/updater script, atomic update/rollback/state migration, and router/cloud
  protocol/UI compatibility negotiation and selection across multiple router versions.

### Modified Capabilities

- `web-console`: Adds **Local** and **Cloud** subtabs to the **Interconnection** section:
  existing Interconnection content moves unchanged into the default Local tab, and all
  cloud deploy/join/status/unlink UI lives in the admin-only Cloud tab; updates global
  search/role gating and Maintenance export/restore messaging for the cloud slice.
- `onvif-cameras`: Adds the cloud-hosted console rule that browser-direct camera cells
  render an unavailable-in-cloud state on both operator and simple-user pages, while local
  direct media behavior is unchanged.

## Impact

- **Router firmware**: new cloud config store, WSS state/RPC client, SSH deployment engine
  plus join-cloud HTTPS flow, embedded cloud bundle asset (including shared UI assets),
  `/api/cloud/*` routes, start-up wiring in `app_main`, and source registration in
  `src/CMakeLists.txt`. Adds managed components `skuodi/libssh2_esp` (pinned) and
  `espressif/esp_websocket_client`; updates `src/idf_component.yml` and
  `dependencies.lock`. Implementation intends to tune mbedTLS TLS content lengths to 4 KiB
  (and asymmetric buffers) under a separate explicit sdkconfig approval; no `platformio.ini`
  change is planned. Frozen zones and the slave image are untouched.
- **New cloud service and lifecycle tooling**: `cloud/` Python package (cloud-hosted UI
  delivery and APIs, accounts/users/rights, join codes, auth, router registry, state cache,
  WSS state/command relay, remembered base-user proof store, offline view, ACME/TLS via a
  TLS terminator such as nginx with `ssl_buffer_size 4k`, CLI, systemd unit, tests),
  versioned UI asset packs and signed release manifest, a PC-run `scripts/cloud-install.sh`
  installer/updater, update/migration/rollback scripts, and a generated embedded bundle
  header for firmware.
- **Router web UI**: Interconnection **Local**/**Cloud** subtabs in `data/index.html`
  (existing content in Local, cloud deploy-cloud/join-cloud/status UI in admin-only Cloud);
  shared UI assets need a cloud-mode context for camera placeholders and login/remember
  controls (`data/index.html` and `data/user.html`); shared styles in `data/css/all.css`.
- **APIs/data**: router cloud API and settings `cloud` slice in `/api/settings/export`,
  `/api/settings/restore`, and full backup; cloud UI/API endpoints; join-code enrollment
  API; local control CLI; versioned WSS state/event/RPC protocol.
- **Security/compatibility**: host-key verification, mandatory TLS validation, hashed
  enrollment secrets at cloud, cloud accounts/tenancy/CSRF/rate-limit controls, router
  login/RBAC enforced for online actions, remembered base-user router proof encrypted at
  rest, bounded message and memory limits, both S3 and P4 host builds. No effect on local
  LAN console use, MQTT, Zigbee, interconnect, or existing user roles when cloud is not
  configured.
- **Firmware versions**: host `S3-5.1.13` → `S3-5.1.14`, `P4-5.1.13` → `P4-5.1.14`;
  slave `5.0.41` unchanged.
