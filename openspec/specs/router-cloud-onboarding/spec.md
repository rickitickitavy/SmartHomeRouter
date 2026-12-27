# router-cloud-onboarding Specification

## Purpose

Lets a cloud owner deploy or reconfigure the cloud service on a Linux VPS over SSH, and
lets any router administrator join an existing cloud using a cloud account join code without
VPS access.

## Requirements

### Requirement: Cloud deployment is admin-only and SSH credentials are transient
The cloud deployment UI and API SHALL require a signed-in `isAdmin` session. SSH passwords
and private keys submitted for provisioning SHALL exist only in volatile memory for the
active operation; the host MUST NOT persist them to flash, include them in settings
export/backup, or write them to logs. They SHALL be erased from API/UI state and memory when
provisioning succeeds, fails, or is cancelled.

#### Scenario: Non-admin cannot start deployment
- **WHEN** a non-admin user or an unauthenticated client calls the cloud deployment API
- **THEN** the request is rejected and no SSH connection is opened

#### Scenario: Credentials are not persisted or logged
- **WHEN** an admin submits an SSH password or key and provisioning finishes or fails
- **THEN** the password/key does not appear in LittleFS, settings export, full backup, or the System log

#### Scenario: Cancelled or completed attempt clears credentials
- **WHEN** deployment is cancelled, fails, or succeeds
- **THEN** the submitted SSH password/key is cleared from the API/UI fields and memory

### Requirement: VPS target and auth inputs are validated
Deployment SHALL accept a VPS address (IPv4 or hostname), SSH port (default 22, valid
1–65535), login user (default root), and authentication by password or by an unencrypted
PEM RSA/ECDSA private key. Unsupported, encrypted, or OpenSSH-format/Ed25519 keys SHALL be
rejected with a clear message before connecting. The login user MUST be root or have
passwordless sudo, or deployment SHALL fail before changing the VPS.

#### Scenario: Password authentication accepted
- **WHEN** the operator supplies a valid VPS address, user, and password
- **THEN** the router proceeds to host-key confirmation without rejecting the password method

#### Scenario: PEM key accepted and OpenSSH key rejected
- **WHEN** the operator supplies an unencrypted PEM RSA/ECDSA key
- **THEN** it is accepted; supplying an OpenSSH-format or encrypted key instead shows a clear unsupported-key error before connecting

#### Scenario: Non-root without passwordless sudo rejected
- **WHEN** the SSH login succeeds as a user that is neither root nor passwordless sudo
- **THEN** deployment stops with a permissions error before installing or changing anything

#### Scenario: Invalid address or port rejected
- **WHEN** the VPS address is malformed or the port is outside 1–65535
- **THEN** deployment rejects the input before opening an SSH connection

### Requirement: Host key is confirmed before authentication
Before sending an SSH password or attempting key authentication, the router SHALL obtain
the VPS host key and present its SHA-256 fingerprint for explicit operator confirmation. A
changed host key for a previously pinned VPS endpoint SHALL be refused until the operator
explicitly resets the stored pin. The router MUST NOT auto-accept an unknown or mismatched
host key.

#### Scenario: First connection waits for fingerprint confirmation
- **WHEN** the router connects to a VPS with no stored host-key pin
- **THEN** it displays the SHA-256 fingerprint and does not authenticate to the VPS until the operator confirms

#### Scenario: Operator rejects fingerprint
- **WHEN** the operator declines the displayed fingerprint
- **THEN** the SSH connection closes without attempting authentication or modifying the VPS

#### Scenario: Changed host key is refused
- **WHEN** a VPS previously pinned at the same address presents a different host key
- **THEN** deployment refuses to authenticate until the operator explicitly resets the pin and confirms the new fingerprint

### Requirement: Linux family and install mode are detected before changes
After authentication, deployment SHALL detect the Linux family, package manager, systemd
availability, and whether a compatible cloud app is already installed. It SHALL classify a
clean VPS as install mode and a VPS with the supported cloud app as existing-config mode,
report the detected system to the operator, and refuse unsupported distributions, missing
systemd, or incompatible cloud-app versions without modifying the VPS.

#### Scenario: Clean Debian-like VPS detected
- **WHEN** the authenticated VPS reports a Debian-like distribution with apt and systemd and no cloud app marker
- **THEN** the router reports install mode for that distribution before starting installation

#### Scenario: Clean Red Hat-like VPS detected
- **WHEN** the authenticated VPS reports a Red Hat-like distribution with dnf or yum and systemd and no cloud app marker
- **THEN** the router reports install mode for that distribution before starting installation

#### Scenario: Existing cloud app detected
- **WHEN** the authenticated VPS has a compatible installed cloud app and management interface
- **THEN** the router reports existing-config mode instead of a clean install

#### Scenario: Unsupported VPS rejected untouched
- **WHEN** the VPS lacks systemd, is not Debian-like or Red Hat-like, or has an incompatible cloud app version
- **THEN** deployment stops with a clear error and changes nothing on the VPS

### Requirement: Clean VPS installation is complete and idempotent
In install mode the router SHALL run fixed non-interactive steps: install required packages,
create unprivileged service accounts, deploy the verified cloud bundle and pinned Python
environment, configure a hardened TLS terminator (TLS 1.2, 4 KiB record cap, ports 80/443)
and autostart services, and initialize the first global admin (not connected to any
account). Re-running after partial failure SHALL be safe. VPS SSH configuration and root
login policy MUST NOT be altered.

#### Scenario: Clean Debian-like VPS install succeeds
- **WHEN** installation completes on a clean Debian-like VPS
- **THEN** the cloud service and TLS terminator are enabled for boot, HTTPS/WSS serves the shared console UI, and the first accountless global admin user exists

#### Scenario: Clean Red Hat-like VPS install succeeds
- **WHEN** installation completes on a clean Red Hat-like VPS
- **THEN** the cloud service and TLS terminator are enabled for boot, HTTPS/WSS serves the shared console UI, and the first accountless global admin user exists

#### Scenario: Rerun after package or deploy failure is safe
- **WHEN** an install fails after installing some packages and the operator retries deployment
- **THEN** the retry completes the missing steps without duplicating or corrupting the service or its data

#### Scenario: SSH server policy unchanged
- **WHEN** deployment completes on a clean VPS
- **THEN** the VPS SSH server configuration and root login policy are unchanged by the router

### Requirement: Existing cloud app is configured without overwrite
In existing-config mode the router SHALL verify the installed cloud app's management
interface, compatible version, release manifest/UI asset packs, and TLS terminator settings,
apply the supplied public host/TLS settings without overwriting existing accounts, users,
routers, or cached state, initialize the first global admin only when the instance has none,
and ensure services are enabled at boot. It MUST NOT reinstall packages or proceed on an
incompatible or partially installed app.

#### Scenario: Existing cloud app configured
- **WHEN** the VPS has a compatible existing cloud app and configuration succeeds
- **THEN** its public host/TLS configuration is updated, services are enabled at boot, and no packages are reinstalled

#### Scenario: Existing cloud app already has accounts and routers
- **WHEN** the existing cloud app already has accounts, users, routers, and cached state
- **THEN** configuration preserves all of them and only applies the requested host/TLS or first-admin initialization

#### Scenario: Incompatible existing app is left untouched
- **WHEN** the installed cloud app is partially installed or its management version is incompatible
- **THEN** deployment stops with a clear error without modifying the app or its data

### Requirement: Cloud bundle is streamed and integrity-checked
The host firmware SHALL contain the versioned Python cloud bundle, signed release manifest,
and console UI asset packs in internal flash (no SD requirement). Deployment SHALL stream
the bundle to the VPS over SSH, verify its embedded digest and manifest signature before
extraction or service start, and abort without enabling the service on mismatch.

#### Scenario: Bundle transfer verifies
- **WHEN** the router streams its cloud bundle to the VPS
- **THEN** the VPS checksum matches the embedded digest before the bundle is extracted or the service starts

#### Scenario: Corrupted bundle is rejected
- **WHEN** the transferred bundle fails digest verification
- **THEN** deployment aborts, does not start the new service, and reports a transfer error

#### Scenario: Works without an SD card
- **WHEN** deployment runs on an S3 or P4 host with no SD card
- **THEN** the bundle is available from internal flash and the install can still complete

### Requirement: Deployment runs asynchronously with progress and cancel
Deployment SHALL run as one active operation at a time without blocking the local console or
host services. The operator SHALL see the current stage, progress, and clear error text;
starting a second operation SHALL be rejected while one is active. Cancel SHALL stop the SSH
work, clear temporary credentials, and leave the stored cloud connection unchanged.

#### Scenario: Operator sees progress stages
- **WHEN** an admin starts deployment and waits on Interconnection → Cloud tab
- **THEN** the UI reports the current stage and finishes with success or a stage-specific error

#### Scenario: Concurrent deployment is rejected
- **WHEN** an admin starts a second provisioning request while the first is still active
- **THEN** the second request is rejected and the first keeps running

#### Scenario: Operator cancels deployment
- **WHEN** the admin cancels during a deployment stage
- **THEN** the SSH work stops, credentials are cleared, the UI returns to idle, and previously stored cloud settings are unchanged

### Requirement: Deployment failures are actionable and preserve prior config
When any deployment step fails, the operator SHALL receive the failed stage and a concise
actionable error. Existing stored router cloud connection settings MUST remain unchanged
until a deployment operation succeeds.

#### Scenario: Wrong SSH password reported clearly
- **WHEN** SSH authentication fails with a wrong password
- **THEN** the UI reports an authentication failure and any previously stored cloud connection remains unchanged

#### Scenario: Failure during install preserves prior connection
- **WHEN** a deployment attempt fails during package install, transfer, TLS, or service start
- **THEN** the router keeps its previously stored cloud settings and reports which stage failed

### Requirement: Successful deployment forgets SSH credentials and leaves cloud ready
On success the router SHALL clear SSH credentials from UI/API state and memory, persist no
SSH credentials, and report that the cloud instance is ready with its first global admin.
Deployment SHALL NOT automatically create an account or bind the deploying router to the
cloud; account creation and router attachment use the cloud portal join flow.

#### Scenario: Success clears secrets and reports ready cloud
- **WHEN** deployment succeeds
- **THEN** the SSH password/key fields are empty, logs contain no secret, and the UI reports the cloud endpoint as ready

#### Scenario: Reboot does not need SSH credentials
- **WHEN** the router reboots after successful deployment
- **THEN** it does not prompt for or retain VPS SSH credentials, and any previously stored cloud connection continues independently

#### Scenario: Deployed router is not implicitly attached
- **WHEN** deployment succeeds
- **THEN** the deploying router does not start a cloud tunnel until it joins an account using a join code

### Requirement: Join existing cloud uses account join code without VPS access
A router administrator SHALL be able to join an existing cloud without VPS SSH access by
entering the cloud URL and a short-lived single-use account join code generated by a cloud
account user. The router SHALL verify cloud TLS, redeem the code over HTTPS, store the
assigned router id and enrollment secret as its single cloud connection, and start the
outbound tunnel. Joining grants no VPS access and no cloud-management rights.

#### Scenario: Successful join without SSH
- **WHEN** the router admin enters a valid cloud URL and account join code
- **THEN** the router verifies the cloud certificate, redeems the code, stores the cloud connection, and starts its WSS tunnel without any SSH credentials

#### Scenario: Join does not grant cloud management
- **WHEN** the router joins a cloud owned by another person
- **THEN** the router UI exposes only its own cloud connection/status and cannot manage cloud accounts, users, TLS, or VPS settings

#### Scenario: Untrusted cloud certificate blocks join
- **WHEN** the cloud URL presents an untrusted, mismatched, or expired certificate
- **THEN** the router does not redeem the join code and reports a TLS error

### Requirement: Join code enforces account rights, router limits, and unique name
The cloud SHALL create and accept join codes only for an active unblocked account and an
unlocked user with router-add rights and room under user `max routers` and account routers
limit. Join codes SHALL expire and be redeemable once. Redemption SHALL atomically enforce
both limits and a unique URL-safe router name, reject expired/used/locked/blocked/
colliding/over-limit codes, add no router, and leave prior router cloud config unchanged.

#### Scenario: Router added within limit
- **WHEN** an unlocked account user below both max-router limits creates and redeems a join code with a unique URL-safe router name
- **THEN** the cloud adds the router to that account, grants the user access, and returns its router id and enrollment secret

#### Scenario: Over-limit code rejected
- **WHEN** the user reached `max routers`, the account reached its routers limit, or another redemption consumes the last slot
- **THEN** the cloud rejects the code atomically and adds no router

#### Scenario: Expired, used, or blocked code rejected
- **WHEN** a join code is expired, already redeemed, or belongs to a locked user, blocked account, or colliding router name
- **THEN** the cloud rejects the code with a clear error and exposes no account data

#### Scenario: Failed join keeps prior cloud config
- **WHEN** join redemption fails while the router already has a cloud connection configured
- **THEN** the router keeps its previous cloud endpoint/identity/enrollment and does not start the new tunnel

### Requirement: Join code is transient and successful join replaces cloud config
The router SHALL hold the join code only for the active join operation, MUST NOT persist or
log it, and SHALL clear it from UI/API/memory on success, failure, or cancel. After an
explicit confirmation that the existing cloud connection will be replaced, a successful
join SHALL persist only the returned cloud endpoint/router id/enrollment secret/enable flag
and pinned TLS fingerprint, start the outbound tunnel, and show cloud status. Reboot SHALL
reconnect without the join code.

#### Scenario: Join code is not persisted or logged
- **WHEN** a join succeeds, fails, or is cancelled
- **THEN** the join code is absent from LittleFS, settings export, full backup, logs, and status responses

#### Scenario: Replacing existing cloud requires confirmation
- **WHEN** the router already has a cloud connection and the admin starts joining another cloud
- **THEN** the UI warns that the existing cloud connection will be replaced and proceeds only after confirmation

#### Scenario: Successful join starts connection
- **WHEN** join succeeds
- **THEN** the join code field is empty, the new cloud connection is stored, and the router starts connecting to the new cloud without old-tunnel attempts

#### Scenario: Reboot reconnects without join code
- **WHEN** the router reboots after a successful join
- **THEN** it reconnects using the stored enrollment and does not prompt for the join code

### Requirement: SSH runner is restricted to deployment operations
The SSH facility SHALL execute remote commands only for the fixed deployment and cloud
configuration operations. No router API, UI, or cloud message SHALL allow an operator or
remote party to submit arbitrary shell commands, file paths, or host targets through it.
Remote output SHALL be bounded and redacted of secrets.

#### Scenario: Arbitrary command input is not available
- **WHEN** a client adds a command or path field to a cloud deployment request
- **THEN** the host does not execute that value as a shell command

#### Scenario: Remote output is bounded and redacted
- **WHEN** a deployment command produces large or secret-bearing output
- **THEN** the stored/reported output is length-bounded and does not include submitted credentials
