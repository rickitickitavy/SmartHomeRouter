# Design

## Context

See `proposal.md` — Why. Design-relevant facts from this tree and from the selected
external components:

- The host is ESP-IDF 5.5.5 (`dependencies.lock`) on ESP32-S3 (16 MB flash, 4 MB app
  slots, 7.9 MB LittleFS) and ESP32-P4 (32 MB flash, 6 MB app slots, ~19.4 MB LittleFS;
  SD only on P4). Current host images are ~2.0–2.2 MB, leaving room in both app slots but
  not enough for a realistic standalone cloud runtime on P4 alone, and S3 has no SD.
- Both hosts already enable `CONFIG_LWIP_NETIF_LOOPBACK=y` and `CONFIG_LWIP_MAX_SOCKETS=58`
  (`sdkconfig.esp32-*-host`), and ESP-IDF's `lwipopts.h` then defines `LWIP_HAVE_LOOPIF=1`,
  so a loopback TCP connection to `127.0.0.1:80` is available without a sdkconfig change.
  The HTTP server currently reserves up to 55 of those sockets
  (`src/idf_host/HostHttpServer.cpp:1084-1088`), and has a 16 KiB worker stack.
- mbedTLS with the full CA bundle, TLS 1.2, HTTPD WebSocket support, and PSRAM are already
  enabled. The host wall clock/NTP trust helper exists (`include/HostWallClock.h`). The
  router has no inbound TLS listener for the console.
- The console is a single-port HTTP server on port 80 (`src/idf_host/HostHttpServer.cpp` and
  `HostProductApi.cpp`) with cookie sessions/RBAC in `UserStore`, gzipped embedded assets
  (`data/index.html` 1.43 MB raw / 213 KB gzip; `three.min.js` 166 KB gzip), `/api/*`
  routes, and `/ws/devices`, `/ws/consoles`, `/ws/interconnect` WebSockets. Proxying the
  HTTP/WebSocket protocol unchanged preserves the "same UI as locally" requirement.
- Existing persisted stores follow the LittleFS JSON pattern (`InterconnectStore`), and
  `GET /api/settings/export`, `POST /api/settings/restore`, and full backup already include
  the `interconnect` slice including peer secrets. The new `cloud` slice follows that
  precedent. The EEPROM `GlobalSettings` struct is fixed and must not grow.
- Camera media is browser-direct on the local console by spec (`onvif-cameras`), so remote
  browser media cannot work without a new media-relay design; v1 deliberately excludes it.
- SSH options checked: `skuodi/libssh2_esp` v1.1.0 is a port of libssh2 1.11.1 using the
  mbedTLS backend, with password and public-key auth and host-key inspection in its
  example. The mbedTLS backend supports RSA/ECDSA but not Ed25519; the example documents
  that OpenSSH's default private-key file format is unsupported and PEM keys are required.
- WSS options checked: Espressif's `esp_websocket_client` supports `wss://`, certificate
  PEM or `esp_crt_bundle_attach`, headers, fragmentation, ping interval, and reconnect
  timeout; its documentation warns that omitting a certificate defaults to no
  verification, so this design always supplies verification.
- TLS certificates: Let's Encrypt now generally issues short-lived (160-hour) certificates
  for IP addresses through the `shortlived` ACME profile as well as domain certificates,
  which allows an IP-only VPS to present a publicly trusted browser/router certificate.

External references:

- [ESP WebSocket Client documentation](https://docs.espressif.com/projects/esp-protocols/esp_websocket_client/docs/latest/)
- [skuodi/libssh2_esp component](https://components.espressif.com/components/skuodi/libssh2_esp)
- [Let's Encrypt: 6-day and IP address certificates generally available](https://letsencrypt.org/2026/01/15/6day-and-ip-general-availability)

## Goals / Non-Goals

**Goals:**

- One admin onboarding flow that turns a clean or pre-installed Debian-like/Red Hat-like
  VPS into a working private cloud endpoint without leaving SSH credentials on the router.
- The cloud-proxied console is byte-for-byte the router's existing UI/API/WebSocket surface,
  including its normal login and RBAC, rather than a second UI implementation.
- Strong default security at every hop: host-key confirmation, mandatory TLS verification,
  enrollment-secret hashing at cloud, cloud sessions/CSRF/ACL, bounded and redacted logs,
  no camera/media relay, no generic remote shell.
- Bounded firmware cost: no sdkconfig or partition changes, no SD dependency, streamed
  bodies, capped streams/buffers, and graceful behavior on S3 and P4.

**Non-Goals:**

- Camera snapshot/live relay, SSO/federated router login, cloud-side router user management,
  offline control of a disconnected router, or independent cloud app updates outside
  firmware releases.
- A general SSH terminal, arbitrary remote command API, or changing VPS SSH/root policy.
- Proxying cloud traffic to anything other than the router's own loopback console port.

## Decisions

### 1. Python cloud bundle embedded in firmware; VPS service in a pinned venv

The cloud service is Python 3 (source-only zip) in `cloud/`, bundled as a version-matched
gzip/zip asset in `include/generated/EmbeddedCloudApp.h` (generated and checked in like the
web assets; `platformio.ini` is not changed). The router streams the embedded bundle over
SSH and checks the embedded SHA-256 digest on the VPS before extracting or starting it.
This fits internal flash on S3 and P4, requires no SD card, keeps provisioning self-contained
from the router, and lets the cloud service update together with firmware protocol changes.

On the VPS the bundle lives in `/opt/miniha-cloud` with a virtual environment built from
pinned, hash-locked requirements; configuration is `/etc/miniha-cloud`, state is
`/var/lib/miniha-cloud`, and runtime code is owned by root while the service runs as
`miniha-cloud`. Python was chosen over a Go/C++ static binary (multi-MB, per-architecture
artifact that does not fit S3 app flash and cannot be streamed comfortably from the ESP32)
and over Java (large runtime on a clean VPS). Cloud dependencies stay small: `aiohttp` for
the portal/HTTP server, `h11`/`wsproto` for HTTP/1.1 and WebSocket framing, `cryptography`
plus `acme` for ACME/TLS, stdlib `sqlite3` for state, and stdlib `hashlib.scrypt` for
password hashing. Every requirement is pinned with hashes; dev/test dependencies are not
installed on the VPS.

Alternatives considered: Go static binary fetched from a signed release (strong ops story
but external hosting/supply-chain path and large artifact); pure-stdlib Python with a
hand-written HTTP/WS parser (rejected: avoid home-grown internet-facing parsers).

### 2. Transparent HTTP/WebSocket proxy over a multiplexed WSS stream to loopback

The router opens one outbound WSS connection to `wss://<public-host>/...` and never opens an
inbound port. After TLS validation and enrollment authentication, the cloud can open
multiplexed binary streams. The router maps every stream **only** to local TCP
`127.0.0.1:80` and relays bytes; it does not parse console HTTP or know about console
routes/auth. The cloud terminates browser TLS, authenticates its own session and router ACL,
then proxies HTTP/1.1 requests over a tunnel stream (streaming request/response bodies) and
bridges browser `/ws/*` WebSockets to an HTTP Upgrade over a tunnel stream. This preserves
the existing console pages, APIs, cookies, router login, RBAC, and live WebSockets without
touching hundreds of handlers.

Wire protocol (design-level, versioned, binary frames):

- WebSocket text/control frames for versioned JSON control messages (`hello`/version,
  `challenge`/auth or authenticated hello, `welcome`, `ping`/`pong`, `state`), binary frames
  for stream `OPEN`/`DATA`/`WINDOW`/`CLOSE`/`RST` frames. Stream IDs are per-tunnel.
- Authentication: router sends protocol version and router id; cloud looks up the router,
  requires the enrollment secret in the first authenticated frame (never in a URL/query/
  log), verifies against the stored SHA-256 hash using constant-time comparison, and only
  then sends `welcome` or accepts streams. Invalid/revoked secrets close the socket before
  any state/stream data.
- Resource limits (initial tunables, verified by load tests): max 8 concurrent streams per
  router, 4 KiB max frame payload, 64 KiB per-stream receive window, bounded control/state
  payload (64 KiB snapshot target, max 128 devices, deterministic truncation flag), and
  timeouts on half-open streams. Per-stream credit/backpressure ensures a slow consumer does
  not stall the host service loop; all buffers use PSRAM. These limits fit within the
  existing 58-socket budget alongside the HTTP server; no sdkconfig change is made here. If
  validation shows a socket ceiling issue, that is a separate approval under AGENTS §10.
- Reconnect: connect only with an enabled cloud config, STA connectivity, and a trustworthy
  clock; exponential backoff with jitter, heartbeat/ping timeout, one active tunnel
  connection. TLS uses `esp_websocket_client` with the ESP-IDF certificate bundle and
  hostname/IP verification (or the explicitly confirmed self-signed pin); there is no
  `skip_verify` path.
- Server outbound probe/state: on connect, on a debounced device-state change, and
  periodically (60 s), the router walks the device registry/main state via a bounded
  `PsramJsonBuffer` and sends a snapshot; snapshots contain no credentials/hashes and stop
  at the bound with a `truncated` flag.

Alternatives considered: app-level RPC translation for each endpoint (huge UI/handler
refactor); cloud-cached copies of the UI (diverges from router firmware and still needs all
auth/WS flows); reverse-proxying raw TCP with a user-space TLS terminator (reimplements
TLS/HTTP routing and is riskier than reusing aiohttp/h11).

### 3. Router-hosted provisioning engine over libssh2

Add `skuodi/libssh2_esp` (pinned 1.1.0, BSD-3-Clause, mbedTLS backend) and
`espressif/esp_websocket_client` as managed components in `src/idf_component.yml` /
`dependencies.lock`. The SSH client runs in one bounded task (PSRAM-backed buffers/stack
where allowed) so the host loop and local console stay responsive.

- **Host key**: after `libssh2_session_handshake` and before userauth, obtain the server host
  key, compute and display SHA-256 fingerprint, and wait for explicit operator confirmation.
  Persist a non-secret pin per VPS endpoint in host storage; a mismatch refuses until an
  explicit "reset pin". No TOFU auto-accept.
- **Auth**: `libssh2_userauth_password` for passwords; memory-based public-key auth for
  unencrypted PEM RSA/ECDSA keys (never written to flash). The UI rejects unsupported
  OpenSSH/Ed25519/encrypted key formats before connecting with an actionable message. The
  IPv4/hostname-resolved-IPv4 target covers the onboarding requirement.
- **Restricted exec**: an internal exec runner opens SSH exec channels for fixed,
  versioned provisioning operations and structured arguments, streaming stdin for secrets
  and bundle bytes and reading bounded, redacted output. No endpoint, UI field, or tunnel
  frame can supply arbitrary commands or paths. Secrets are passed via stdin/config files
  created with restrictive permissions, never argv or log lines.
- **Detection**: read `/etc/os-release`, require PID 1 systemd, choose apt-get or dnf/yum,
  confirm root (`id -u` = 0) or passwordless sudo (`sudo -n true`), and probe the cloud app
  marker `/etc/miniha-cloud/instance.json` plus management CLI version/status.
- **Clean install**: non-interactive package install (`python3`, venv/pip,
  `ca-certificates`, gzip/zip support; install minimal packages only), create the
  unprivileged user/dirs, stream+verify+extract the embedded bundle, create the venv and
  install hash-locked requirements, write systemd unit with hardening (`NoNewPrivileges`,
  `ProtectSystem=strict`, `PrivateTmp`, state directory, `AmbientCapabilities=CAP_NET_BIND_SERVICE`
  for 443 if needed), configure firewall (ufw/firewalld only if active) for 80/443, call
  the management CLI to initialize the first cloud admin and enroll the router with a
  router-generated 32-byte secret, enable/start the service, and obtain TLS via ACME
  (domain or short-lived IP profile) with an automatic renewal timer. Re-running is
  idempotent; an existing app/service is never overwritten on failure; VPS SSH config and
  root login policy are never edited.
- **Existing cloud app**: verify marker/CLI compatibility, then invoke the installed CLI
  over SSH to enroll/update the router and apply public host/TLS config. Existing accounts,
  routers, grants, and state are preserved; incompatible/partial installs fail untouched.
- **Credentials lifecycle**: password/key live in a PSRAM request buffer and a transient
  SSH task context only; explicit volatile zeroization on success/failure/cancel; the HTTP
  JSON body buffer is cleared after parsing; logs/status never include the values; success
  persists only cloud endpoint/id/secret/enable/pin and starts the tunnel. Provisioning API
  is `isAdmin`-only, one operation at a time, cancellable, with stage/status polling.
- **Management CLI contract** (`miniha-cloudctl` in the installed venv; root-invoked by
  provisioning): `status --json`, `init-admin` (username + password from stdin; fails if
  already initialized), `enroll-router` (name/public host/router id/token hash or secret on
  stdin; assigns unique id, returns JSON), `revoke-router --id` (also used by unlink).
  CLI writes SQLite atomically and signals/restarts the cloud service when configuration or
  active connections must change.

### 4. Cloud relay service, accounts, ACLs, and offline cache

- **Public surface**: one HTTPS/WSS listener on 443 plus port 80 only for ACME HTTP-01 and
  HTTPS redirects. Reserved portal prefix `/cloud` (UI + `/cloud/api/*`) is never proxied.
  Everything else is proxied to the selected router at the site root, so the router UI's
  absolute paths (`/`, `/user.html`, `/api/*`, `/ws/*`, `/css/*`, `/js/*`) work unchanged.
- **Cloud auth**: accounts stored in SQLite (`users`, `routers`, `router_access`, sessions,
  metadata) with `hashlib.scrypt` salted hashes, roles `admin`/`user`, Secure/HttpOnly/
  SameSite session cookies, CSRF tokens, login rate limiting/backoff, last-admin guard, and
  admin-created users/grants. Router enrollment secrets are stored only as SHA-256 hashes.
- **Router selection**: selecting an allowed router sets a signed, HttpOnly selected-router
  cookie (re-validated against the session and ACL on every request/WS upgrade) and sets a
  non-secret JS-readable `miniha_cloud=1` marker cookie used by the router UI to show
  camera cells as unavailable. Cloud cookies are stripped before forwarding so only router
  cookies reach the router; router Set-Cookie headers pass through. Switching routers
  updates the binding; multi-tab use of different routers in one browser is a documented
  v1 limitation because the binding is per browser session, not per tab.
- **Proxy behavior**: cloud checks session/ACL before forwarding; if the selected router is
  offline or drops mid-stream, navigation gets the offline page, APIs get 503, open
  WebSockets close. Request/response bodies stream with backpressure; hop-by-hop headers
  are stripped; headers/body sizes are bounded; request logging redacts cookies,
  authorization, passwords, enrollment secrets, and bodies. Portal/offline views show
  router name, online/offline, UTC last-online, firmware version when known, and cached
  state clearly marked stale/read-only.
- **State persistence**: SQLite in WAL mode under `/var/lib/miniha-cloud` (service-user
  owned, 0600). Each router stores `last_online_at` (updated on connect/heartbeat/disconnect
  and persisted) and a bounded latest snapshot JSON; writes are transactional/atomic and
  invalid cache records are discarded safely on read. Routers are offline after a service
  restart until they reconnect; fresh snapshots replace stale ones atomically.
- **TLS**: default ACME HTTP-01 for the configured public domain, or the VPS IP with the
  `shortlived` profile (160-hour cert, automated renewal timer); operator-supplied
  cert/key files are supported for existing deployments. No plaintext portal/proxy traffic.
  A self-signed certificate is only usable when the router has explicitly confirmed and
  pinned its fingerprint; onboarding surfaces ACME failure clearly instead of silently
  falling back.
- **Hardening**: dedicated unprivileged user, systemd sandboxing, root-owned code,
  service-writable state/config as needed, no shell access through the web app, no camera
  URLs/media fetched by the cloud, no router session cookies/SSH creds persisted.

### 5. Router settings, UI, and camera behavior

- New LittleFS store (`CloudStore`) keeps endpoint, router name/id, enrollment secret,
  enable flag, TLS pin, and non-secret host-key pin. Runtime state (connected/offline,
  last error, timestamps, counters) is separate and never persisted into settings. The
  `cloud` slice is added to `/api/settings/export`, `/api/settings/restore`, and full
  backup/restore following the existing `interconnect` slice pattern (admin-only; SSH
  credentials do not exist in the store so cannot be exported).
- `Cloud` is a new admin-only sidebar section between Interconnection and System, with a
  command-palette entry. The UI follows repo web rules: enabled controls use normal
  colors, content-width buttons, confirm before unlink, secrets never prefilled, progress
  and cancel visible, no pre-created/mock rows. UI strings are added to the existing
  English/Russian translation maps where the rest of the console uses them.
- Camera mode detection in both `data/index.html` and `data/user.html`: when the
  `miniha_cloud=1` cookie is present, camera cell rendering shows an unavailable-in-cloud
  placeholder and does not assign/fetch LAN snapshot/live URLs; local access keeps the
  existing behavior. Router-side e-mail snapshot fetching is untouched.
- Maintenance export hint and restore confirmation mention that cloud connection settings
  are included/replaced and that VPS SSH credentials are never stored/exported.

## Risks / Trade-offs

- **Unsupported SSH key formats** (OpenSSH default/Ed25519 or encrypted keys) → password auth
  and PEM RSA/ECDSA keys work; reject unsupported input before connecting with clear help;
  validate against Debian/RHEL OpenSSH defaults and document the limitation.
- **libssh2 component is a small third-party port** → pin version + license-reviewed
  component, test interoperability against current OpenSSH on Debian/RHEL-like images, keep
  the wrapper isolated so it can be replaced; never fall back to unverified SSH.
- **Internet-facing cloud service** → small audited dependency set, systemd sandboxing,
  scrypt hashes, CSRF/rate limiting/ACL checks on every request/WS, TLS-only, no generic
  shell, redacted logs, and a dedicated security test pass in tasks.
- **ESP32 memory/socket pressure** (TLS tunnel + loopback streams + SSH task) → single
  provisioning task, PSRAM buffers, fixed stream/frame/window bounds, no whole-body
  buffering, load tests on S3 and P4, no sdkconfig changes without separate approval.
- **Slow remote UI over two TLS hops** (index ~213 KB gzip, three.js ~166 KB gzip) → byte
  streaming and compression headers preserved; no static asset cache in v1; acceptable for
  home use, revisit cache if measured latency is poor.
- **Selected router is browser-session scoped** → simple and secure, but one browser profile
  cannot open two routers simultaneously in different tabs; portal shows selection and
  switching is explicit.
- **ACME IP certificates are short-lived and require port 80/443 reachability** → automated
  renewal timer twice daily, clear onboarding failure when unreachable, optional domain or
  operator-supplied cert path; test with ACME staging and monitor renewal.
- **Enrollment secret is included in admin-only settings export/full backup** (like
  interconnect peer secrets) → it is required for a restored router to reconnect; treat the
  export as sensitive, keep SSH credentials out, and document rotation/revocation via
  unlink. Full-backup encryption policy for this secret can be tightened in a follow-up.
- **Cloud tunnel requires trustworthy wall clock for TLS** → fail closed and surface
  "waiting for time sync" in status rather than disabling verification.
- **Camera limitation may confuse users** → explicit unavailable placeholder in both
  consoles and portal text; camera relay is a separate proposal.
- **Certificate/ACME and Python dependency availability on Red Hat-like distros** → pin
  versions and verify install paths on both a Debian-like and a Red Hat-like VM as release
  gates.

## Migration Plan

- No data migration: existing routers have no cloud config and behave exactly as before;
  the cloud feature stays disabled until an admin completes onboarding.
- Delivery order: cloud app package/CLI/tests → router CloudStore + tunnel protocol/client
  → SSH onboarding engine → router UI/settings/camera handling → end-to-end verification on
  Debian-like and Red Hat-like VPS images. Each milestone can land without exposing the
  feature until the final UI enables it.
- Rollback: admin uses **Unlink cloud** to stop the tunnel and clear local enrollment, then
  removes the VPS service/directories if desired; older firmware ignores the new LittleFS
  file and the cloud service simply has no connected router. Firmware rollback is the normal
  joined firmware path and does not touch the slave.
- Verification gates: both host builds fit their app slots; S3/P4 load tests show local
  console/Zigbee/MQTT remain responsive; two-router cloud with isolated ACLs; offline cache
  survives VPS reboot; TLS/ACME staging issuance/renewal; no secrets in logs or exports.

## Open Questions

- Whether a later change adds independent cloud-app updates (signed package upload/OTA)
  instead of shipping the bundle only with firmware.
- Whether a later hardening change adds mutual TLS client certificates for the router
  tunnel in addition to the enrollment secret.
- Camera relay design (snapshots vs live) remains deferred to a separate proposal.
- SSO mapping cloud identities to router console roles remains a future option.
