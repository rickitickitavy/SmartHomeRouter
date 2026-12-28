# Spec Delta

## MODIFIED Requirements

### Requirement: Search opens pairing and lists found unregistered devices
Starting a device search SHALL open the master search session and local join window. While the session is active, each unregistered join SHALL appear in the host found-device list without reload, including forwarded Extender joins with their source router id. A join-closed event from one local or Extender source, including a reset-sequence close, SHALL NOT clear found acceptance or hide rows while the session stays active; session end or stop owns clearing.

#### Scenario: Search then join
- **WHEN** the operator starts Search and a new unregistered device joins
- **THEN** that device appears in the found list while Search is still open

#### Scenario: Already registered ignored
- **WHEN** a join report arrives for an IEEE that is already registered
- **THEN** that IEEE is not added to the found list

#### Scenario: Found type from join
- **WHEN** an unregistered device joins with classified type `onOff`
- **THEN** the found list entry for that IEEE includes type `onOff`

#### Scenario: Reset close keeps found acceptance
- **WHEN** starting Search first closes an already-open local join window and a device joins during the new session
- **THEN** the found list accepts and shows that join instead of treating the reset close as search end

#### Scenario: One source join-closed does not hide other sources
- **WHEN** a master search session is active, an Extender reports join-closed, and another local or Extender join arrives
- **THEN** the found list still accepts and displays the new found device

#### Scenario: Session end clears found availability
- **WHEN** the master search session reaches its window deadline or is stopped
- **THEN** the found list stops accepting joins and no longer shows its session rows
