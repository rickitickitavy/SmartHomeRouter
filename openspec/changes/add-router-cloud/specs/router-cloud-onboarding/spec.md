# Spec Delta

## Purpose

Lets an administrator turn a Linux VPS into the router's private cloud endpoint from the
router console over SSH, installing or reconfiguring the cloud service and then discarding
the VPS login credentials.

## ADDED Requirements

### Requirement: Cloud onboarding is admin-only and credentials are transient
The cloud onboarding UI and API SHALL require a signed-in `isAdmin` session. SSH passwords
and private keys submitted for provisioning SHALL exist only in volatile memory for the
active operation; the host MUST NOT persist them to flash, include them in settings
export/backup, or write them to logs. They SHALL be erased from API/UI state and memory when
provisioning succeeds, fails, or is cancelled.

#### Scenario: Non-admin cannot start onboarding
- **WHEN** a non-admin user or an unauthenticated client calls the cloud onboarding API
- **THEN** the request is rejected and no SSH connection is opened

#### Scenario: Credentials are not persisted or logged
- **WHEN** an admin submits an SSH password or key and provisioning finishes or fails
- **THEN** the password/key does not appear in LittleFS, settings export, full backup, or the System log

#### Scenario: Cancelled or completed attempt clears credentials
- **WHEN** provisioning is cancelled, fails, or succeeds
- **THEN** the submitted SSH password/key is cleared from the API/UI fields and memory

### Requirement: VPS target and auth inputs are validated
Onboarding SHALL accept a VPS address (IPv4 or hostname), SSH port (default 22, valid
1–65535), login user (default root), and authentication by password or by an unencrypted
PEM RSA/ECDSA private key. Unsupported, encrypted, or OpenSSH-format/Ed25519 keys SHALL be
rejected with a clear message before connecting. The login user MUST be root or have
passwordless sudo, or provisioning SHALL fail before changing the VPS.

#### Scenario: Password authentication accepted
- **WHEN** the operator supplies a valid VPS address, user, and password
- **THEN** the router proceeds to host-key confirmation without rejecting the password method

#### Scenario: PEM key accepted and OpenSSH key rejected
- **WHEN** the operator supplies an unencrypted PEM RSA/ECDSA key
- **THEN** it is accepted; supplying an OpenSSH-format or encrypted key instead shows a clear unsupported-key error before connecting

#### Scenario: Non-root without passwordless sudo rejected
- **WHEN** the SSH login succeeds as a user that is neither root nor passwordless sudo
- **THEN** provisioning stops with a permissions error before installing or changing anything

#### Scenario: Invalid address or port rejected
- **WHEN** the VPS address is malformed or the port is outside 1–65535
- **THEN** onboarding rejects the input before opening an SSH connection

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
- **THEN** provisioning refuses to authenticate until the operator explicitly resets the pin and confirms the new fingerprint

### Requirement: Linux family and install mode are detected before changes
After authentication, onboarding SHALL detect the Linux family, package manager, systemd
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
- **THEN** provisioning stops with a clear error and changes nothing on the VPS

### Requirement: Clean VPS installation is complete and idempotent
In install mode the router SHALL run fixed non-interactive steps: install required packages,
create an unprivileged service account, transfer and verify the cloud bundle, create the
pinned Python environment, configure TLS and firewall for ports 80/443, initialize the cloud
admin, and enable a hardened systemd service at boot. Re-running after partial failure SHALL
be safe. VPS SSH configuration and root login policy MUST NOT be altered.

#### Scenario: Clean Debian-like VPS install succeeds
- **WHEN** installation completes on a clean Debian-like VPS
- **THEN** the cloud service is enabled for boot, running, and reachable on HTTPS/WSS, and the cloud admin account exists

#### Scenario: Clean Red Hat-like VPS install succeeds
- **WHEN** installation completes on a clean Red Hat-like VPS
- **THEN** the cloud service is enabled for boot, running, and reachable on HTTPS/WSS, and the cloud admin account exists

#### Scenario: Rerun after package or deploy failure is safe
- **WHEN** an install fails after installing some packages and the operator retries onboarding
- **THEN** the retry completes the missing steps without duplicating or corrupting the service or its data

#### Scenario: SSH server policy unchanged
- **WHEN** onboarding completes on a clean VPS
- **THEN** the VPS SSH server configuration and root login policy are unchanged by the router

### Requirement: Existing cloud app is reconfigured without reinstall
In existing-config mode the router SHALL verify the installed cloud app's management
interface and compatible version, then register or update the router binding through that
interface, apply supplied public host/TLS settings, ensure the service is enabled at boot,
and restart it only when required. It MUST NOT reinstall packages, overwrite user or state
data, or proceed on an incompatible or partially installed app.

#### Scenario: Router enrolled into existing cloud app
- **WHEN** the VPS has a compatible existing cloud app and enrollment succeeds
- **THEN** the new router appears in the cloud registry and its service is enabled at boot without reinstalling packages

#### Scenario: Existing cloud app already has users
- **WHEN** the existing cloud app already has accounts and routers
- **THEN** enrollment preserves existing accounts, routers, ACLs, and cached state

#### Scenario: Incompatible existing app is left untouched
- **WHEN** the installed cloud app is partially installed or its management version is incompatible
- **THEN** onboarding stops with a clear error without modifying the app or its data

### Requirement: Cloud bundle is streamed and integrity-checked
The host firmware SHALL contain the version-matched Python cloud bundle in internal flash
(no SD requirement). Provisioning SHALL stream the bundle to the VPS over the SSH session,
verify its embedded SHA-256 digest on the VPS before extraction or service start, and abort
without enabling the service on mismatch.

#### Scenario: Bundle transfer verifies
- **WHEN** the router streams its cloud bundle to the VPS
- **THEN** the VPS checksum matches the embedded digest before the bundle is extracted or the service starts

#### Scenario: Corrupted bundle is rejected
- **WHEN** the transferred bundle fails digest verification
- **THEN** provisioning aborts, does not start the new service, and reports a transfer error

#### Scenario: Works without an SD card
- **WHEN** onboarding runs on an S3 or P4 host with no SD card
- **THEN** the bundle is available from internal flash and the install can still complete

### Requirement: Provisioning runs asynchronously with progress and cancel
Provisioning SHALL run as one active operation at a time without blocking the local console
or host services. The operator SHALL see the current stage, progress, and clear error text;
starting a second operation SHALL be rejected while one is active. Cancel SHALL stop the SSH
work, clear temporary credentials, and leave the stored cloud connection unchanged.

#### Scenario: Operator sees progress stages
- **WHEN** an admin starts onboarding and waits on the Cloud section
- **THEN** the UI reports the current stage and finishes with success or a stage-specific error

#### Scenario: Concurrent onboarding is rejected
- **WHEN** an admin starts a second provisioning request while the first is still active
- **THEN** the second request is rejected and the first keeps running

#### Scenario: Operator cancels provisioning
- **WHEN** the admin cancels during a provisioning stage
- **THEN** the SSH work stops, credentials are cleared, the UI returns to idle, and previously stored cloud settings are unchanged

### Requirement: Provisioning failures are actionable and preserve prior config
When any onboarding step fails, the operator SHALL receive the failed stage and a concise
actionable error. Existing stored cloud connection settings MUST remain unchanged until a
provisioning operation succeeds.

#### Scenario: Wrong SSH password reported clearly
- **WHEN** SSH authentication fails with a wrong password
- **THEN** the UI reports an authentication failure and any previously stored cloud connection remains unchanged

#### Scenario: Failure during install preserves prior connection
- **WHEN** a re-provisioning attempt fails during package install, transfer, TLS, or service start
- **THEN** the router keeps its previously stored cloud settings and reports which stage failed

### Requirement: Successful onboarding forgets SSH credentials and starts connection
On success the router SHALL clear SSH credentials from UI/API state and memory, persist only
the cloud connection settings (no SSH credentials), and start the outbound tunnel using the
new enrollment. The Cloud section SHALL show the configured cloud endpoint and initial tunnel
state.

#### Scenario: Success clears secrets and begins connecting
- **WHEN** onboarding succeeds
- **THEN** the SSH password/key fields are empty, the UI shows the cloud endpoint, and the router starts connecting without asking for SSH credentials

#### Scenario: Reboot reconnects without SSH credentials
- **WHEN** the router reboots after successful onboarding
- **THEN** it reconnects to the cloud using its stored enrollment and does not prompt for VPS SSH credentials

#### Scenario: Logs and settings contain no SSH secret
- **WHEN** onboarding succeeds, fails, or is cancelled
- **THEN** the submitted password or private-key material is absent from logs, status APIs, settings export, and full backup

### Requirement: SSH runner is restricted to provisioning operations
The SSH facility SHALL execute remote commands only for the fixed provisioning and
configuration operations. No router API, UI, or cloud message SHALL allow an operator or
remote party to submit arbitrary shell commands, file paths, or host targets through it.
Remote output SHALL be bounded and redacted of secrets.

#### Scenario: Arbitrary command input is not available
- **WHEN** a client adds a command or path field to a cloud onboarding request
- **THEN** the host does not execute that value as a shell command

#### Scenario: Remote output is bounded and redacted
- **WHEN** a provisioning command produces large or secret-bearing output
- **THEN** the stored/reported output is length-bounded and does not include submitted credentials
