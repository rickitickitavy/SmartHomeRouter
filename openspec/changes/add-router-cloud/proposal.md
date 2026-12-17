# Proposal

## Why

The Mini-HA console is reachable only on the router's own LAN, so remote access today
requires a VPN or inbound port forwarding that many users cannot or should not set up.
Users who already rent a VPS want the router itself to turn that VPS into a private cloud
endpoint: install the cloud service over SSH from the console, keep one outbound encrypted
connection from the router to the cloud, and open the same console remotely through a
multi-router portal with last-known availability and sensor state while the router is
offline. This must be deployable and safe without Linux administration skills on the VPS,
and without leaving root SSH credentials on the router.

## What Changes

- **Router-hosted cloud onboarding (SSH).** A new admin-only **Cloud** console section
  collects the VPS address, SSH port, login user, and either a password or an unencrypted
  PEM RSA/ECDSA private key. The router confirms the VPS host-key fingerprint before
  authenticating, detects the Linux family (Debian-like or Red Hat-like), detects whether
  the cloud app is already installed, and runs fixed provisioning steps through an internal
  SSH command runner. Clean VPS: installs required packages, streams the router-hosted
  Python cloud bundle, creates a hardened autostart service, configures TLS/firewall, and
  creates the initial cloud admin. Existing cloud app: registers the router and updates the
  cloud config without reinstalling the OS packages. On success the router forgets the SSH
  password/key and never persists, exports, or logs it.
- **Router-hosted Python cloud bundle.** The cloud service is Python 3 packaged as a
  version-matched zip embedded in host firmware (internal flash; no SD requirement), with
  pinned dependencies installed into a VPS virtual environment by the provisioning flow.
  The bundle is streamed over SSH and checksum-verified before installation.
- **Outbound WSS tunnel.** The router keeps an authenticated WebSocket-over-TLS connection
  to the cloud, verifying the server certificate against the CA bundle or an explicitly
  confirmed pin. The tunnel multiplexes streams bridged only to the router's local console
  on `127.0.0.1:80`, so the existing HTTP APIs, WebSockets, login pages, and RBAC work
  unchanged through the cloud. The tunnel reconnects with backoff and sends heartbeats plus
  a bounded snapshot of device/sensor state.
- **Cloud relay and multi-router portal.** The VPS service terminates HTTPS/WSS (ACME
  certificate for a supplied domain or the VPS IP, with automatic renewal), authenticates
  cloud users, enforces per-router access rights, lists routers with online/offline state
  and last-online time, and proxies the selected online router's console at the site root.
  Selecting an offline router shows its cached last-known sensor state and last-online time
  as stale read-only data, never as live. Selecting an online router still requires that
  router's own console login, so only the standard console UI is exposed.
- **Persisted cloud connection config.** Cloud URL, router id/name, enrollment secret, and
  enable flag are persisted on the router and included in global settings
  export/restore/full backup so a restored router can reconnect. SSH credentials are never
  persisted and therefore never exported. Runtime connectivity, last-seen, and cached
  sensor telemetry stay out of settings.
- **Cameras in v1.** No camera snapshot or live media is relayed through the cloud. When
  the console is accessed through the cloud, camera cells in both the operator and
  simple-user pages show an unavailable-in-cloud state; local browser-direct camera media
  and router-side e-mail snapshots are unchanged.
- **Firmware version.** Host build bumps to `S3-5.1.14` and `P4-5.1.14`; the slave version
  is unchanged because no slave source changes.

Explicitly not in this change:

- Camera snapshot/live media relay, WebRTC/RTSP processing, or changes to e-mail camera
  attachments (a separate follow-up proposal).
- Single sign-on between cloud accounts and router console users, or cloud-side management
  of router users/passwords.
- A generic SSH terminal or arbitrary remote-command UI. The SSH runner supports only the
  provisioning steps; VPS SSH server configuration and root login policy are not changed.
- Independent cloud-app updates outside firmware updates, remote control while a router is
  offline, and mobile apps.

## Capabilities

### New Capabilities

- `router-cloud-onboarding`: Router-side VPS discovery, host-key confirmation, Linux family
  and install-mode detection, SSH provisioning/configuration of the cloud service, bundle
  upload, and credential zero-retention.
- `router-cloud-tunnel`: Router outbound authenticated WSS tunnel, TLS verification,
  stream multiplexing to the local console, reconnect/status behavior, state snapshots,
  and persisted cloud connection settings with settings export/restore.
- `cloud-relay`: VPS cloud service behavior — service lifecycle and hardened deployment,
  TLS/ACME, cloud user accounts and per-router rights, router registry and offline state
  cache, transparent console proxying, and bootstrap/enrollment CLI.

### Modified Capabilities

- `web-console`: Adds the admin-only **Cloud** navigation section and onboarding/status
  UI, navigation/search updates, role gating, and updated Maintenance export/restore
  messaging for the cloud slice.
- `onvif-cameras`: Adds the cloud-proxied console rule that browser-direct camera cells
  render an unavailable-in-cloud state on both operator and simple-user pages, while local
  direct media behavior is unchanged.

## Impact

- **Router firmware**: new cloud config store, WSS tunnel client, SSH provisioning engine,
  embedded cloud bundle asset, `/api/cloud/*` routes, start-up wiring in `app_main`, and
  source registration in `src/CMakeLists.txt`. Adds managed components
  `skuodi/libssh2_esp` (pinned) and `espressif/esp_websocket_client`; updates
  `src/idf_component.yml` and `dependencies.lock`. Existing `CONFIG_LWIP_NETIF_LOOPBACK`,
  mbedTLS certificate bundle, and HTTPD WebSocket support are already enabled, so no
  `platformio.ini` or `sdkconfig` change is planned; frozen zones and the slave image are
  untouched.
- **New cloud service**: `cloud/` Python package (portal UI/API, auth, router registry,
  tunnel server, reverse proxy, offline cache, ACME/TLS, CLI, systemd unit, tests) and a
  generated embedded bundle header for firmware.
- **Router web UI**: new Cloud section in `data/index.html`; cloud-unavailable camera
  cells in `data/index.html` and `data/user.html`; shared styles in `data/css/all.css`.
- **APIs/data**: router cloud API and settings `cloud` slice in `/api/settings/export`,
  `/api/settings/restore`, and full backup; cloud portal APIs and local control CLI.
- **Security/compatibility**: host-key verification, mandatory TLS validation, hashed
  enrollment secrets at cloud, cloud session/CSRF/rate-limit controls, bounded stream and
  memory limits, both S3 and P4 host builds. No effect on local LAN console use, MQTT,
  Zigbee, interconnect, or existing user roles when cloud is not configured.
- **Firmware versions**: host `S3-5.1.13` → `S3-5.1.14`, `P4-5.1.13` → `P4-5.1.14`;
  slave `5.0.41` unchanged.
