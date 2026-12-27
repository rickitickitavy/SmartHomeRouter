# cloud-lifecycle Specification

## Purpose

Defines the independently versioned cloud release package, the PC-run installer/updater
script, safe update/rollback behavior, and compatibility rules between cloud UI assets and
router firmware/protocol/UI versions.

## Requirements

### Requirement: Cloud releases have a signed versioned manifest and UI asset packs
Each cloud release SHALL be a versioned archive containing the Python cloud service, TLS
terminator config templates, a manifest with cloud version, supported router protocol
range, and one or more console UI asset packs keyed by router firmware/UI asset version,
plus integrity/signature data. The manifest signature SHALL be verified before install or
update, and each UI asset pack SHALL match the corresponding router firmware UI assets.

#### Scenario: Release manifest verifies
- **WHEN** the PC installer or router deployment selects a cloud release archive
- **THEN** it verifies the archive digest and manifest signature before installing or activating anything

#### Scenario: Tampered or unsigned release rejected
- **WHEN** the archive digest or manifest signature does not verify
- **THEN** installation/update is refused and the existing cloud installation remains untouched

#### Scenario: Multiple router UI versions packaged
- **WHEN** a cloud release supports two router firmware/UI versions
- **THEN** its manifest and bundle contain a matching UI asset pack for each supported router UI version

#### Scenario: UI asset pack parity
- **WHEN** a cloud release is built against a router firmware version
- **THEN** the UI asset pack hashes match that firmware's embedded console UI assets byte for byte

### Requirement: PC executable installer/updater connects to VPS over SSH
A POSIX shell script runnable on a PC (Linux/macOS/WSL) SHALL connect to the VPS over SSH,
verify the host key, support password or private-key authentication, detect Debian-like or
Red Hat-like systemd hosts, and perform install, update, repair, and status operations
using the same release archive and provisioning model as router deployment. It SHALL accept
a local release archive or HTTPS release URL and MUST NOT leave SSH credentials on the VPS.

#### Scenario: Clean VPS install from PC
- **WHEN** the operator runs the script on a PC against a clean Debian-like or Red Hat-like VPS with a verified release archive
- **THEN** the script installs services and UI assets, configures TLS/firewall, initializes the first global admin, and passes its health check

#### Scenario: Update existing VPS from PC
- **WHEN** the operator runs the script against a VPS that already has an older cloud release
- **THEN** it installs the new release, migrates state safely, restarts services, and reports success without losing accounts/users/routers/state

#### Scenario: Host-key mismatch refused
- **WHEN** the VPS presents a host key different from the confirmed/pinned key in the PC flow
- **THEN** the script refuses to authenticate or change the VPS until the operator explicitly resets trust

#### Scenario: SSH credentials not left behind
- **WHEN** install/update finishes or fails
- **THEN** the script leaves no SSH password/key or temporary secret files on the VPS and does not modify VPS SSH/root policy

### Requirement: Cloud updates are atomic and roll back on failure
Cloud releases SHALL install into versioned release directories under `/opt/miniha-cloud`
and activate atomically. Before applying state/schema migrations, the installer SHALL back up
the state store; it SHALL restart services and run a health check. If migration, activation,
or health check fails, the installer SHALL restore the previous release and state backup and
reactivate the previous service.

#### Scenario: Successful update preserves state
- **WHEN** an update completes and passes health checks on an existing cloud
- **THEN** accounts, users, routers, join codes, user-router access lists, and cached router state remain available after restart

#### Scenario: Failed health check rolls back
- **WHEN** a new release fails its health check after activation
- **THEN** the installer reactivates the previous release and state, and reports the failed update

#### Scenario: Failed state migration rolls back
- **WHEN** a state/schema migration fails or is interrupted
- **THEN** the previous state backup is restored and the previous release becomes active again

#### Scenario: Same-version repair is safe
- **WHEN** the operator runs the installer for the already-installed version in repair mode
- **THEN** it verifies/reinstalls services and assets without duplicating or corrupting accounts, routers, or state

### Requirement: Independent cloud updates obey a router compatibility matrix
Cloud updates SHALL run independently of router firmware updates, but each release SHALL
declare the supported router protocol and firmware/UI compatibility ranges. The cloud SHALL
accept and fully serve a router only when its protocol version is supported and a matching
UI asset pack exists; otherwise it SHALL mark that router incompatible with a clear
update-required state without sending mismatched UI or RPC commands.

#### Scenario: Compatible older router remains supported
- **WHEN** a cloud update is installed and an older router's protocol and UI asset version are still listed as compatible
- **THEN** that router remains online and its matching UI asset pack is used

#### Scenario: Unsupported router marked incompatible
- **WHEN** a router connects with a protocol or UI asset version not supported by the installed cloud release
- **THEN** the cloud marks that router incompatible/update-required and does not serve mismatched console UI or actions

#### Scenario: Incompatible router does not corrupt cache
- **WHEN** an unsupported router attempts to connect after a cloud update
- **THEN** its existing cached state is not replaced with incompatible data and the cloud health remains intact

### Requirement: Router and cloud negotiate protocol and UI compatibility
On tunnel authentication the router SHALL send its host firmware version, console UI asset
version/hash, and protocol version. The cloud SHALL respond with the selected protocol
version and UI compatibility status. If protocol or UI versions are incompatible, the
router or cloud SHALL refuse traffic and expose an actionable incompatible-cloud state; the
router local console SHALL remain fully usable.

#### Scenario: Compatible handshake selects matching UI pack
- **WHEN** a supported router authenticates
- **THEN** the cloud acknowledges the protocol version and marks its matching UI asset pack available for that router

#### Scenario: Protocol mismatch refused clearly
- **WHEN** the router and cloud do not share a supported protocol version
- **THEN** the router/cloud closes the tunnel with an incompatible-protocol status and neither side exchanges state/RPC as if compatible

#### Scenario: Missing UI asset pack reported
- **WHEN** the cloud supports the router protocol but has no UI asset pack for the router's UI asset version
- **THEN** the router/cloud reports an incompatible/update-required UI state and does not mix UI versions

#### Scenario: Local router console unaffected
- **WHEN** a cloud compatibility mismatch occurs
- **THEN** the router's local LAN console continues to operate with its own embedded UI normally

### Requirement: Cloud serves UI assets matched to the selected router version
The cloud SHALL select and serve the console UI asset pack matching the selected router's
firmware/UI asset version, so multiple routers with different supported firmware/UI versions
can coexist on one cloud. When no matching pack exists, the cloud SHALL show an
update-required/incompatible view for that router instead of a mismatched console UI.

#### Scenario: Two router versions coexist on one cloud
- **WHEN** two supported routers with different UI asset versions are connected to the same cloud
- **THEN** each router's console is served the UI asset pack matching that router's version without affecting the other

#### Scenario: Unsupported version shows incompatible view
- **WHEN** a selected router has no matching UI asset pack in the installed cloud release
- **THEN** the cloud shows an update-required/incompatible page for it and does not serve a different version's console UI
