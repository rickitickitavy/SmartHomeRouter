# Spec Delta

## ADDED Requirements

### Requirement: Found list follows master search session targets

While the master search session is active, the host SHALL accept and retain found entries for the session's target sources (local radio in `all` mode and paired Extenders as commanded by Main). A join-closed event from one source MUST NOT clear or hide found entries, end the master search session, or block joins from other sources while the master session remains active. A join from a source outside the current master session MUST NOT add a new found entry. Existing source router-id stamping and registered-device handling SHALL remain unchanged.

#### Scenario: One Extender closes while master session still searches
- **WHEN** Extender A and Extender B were targeted by an active master search, Extender A reports its local join closed, and the master session window is still active
- **THEN** existing found rows remain visible and a new join from Extender B is added to the found list

#### Scenario: Local join close during extenders-only search
- **WHEN** Search on extenders starts while the local join window was open and that local window closes
- **THEN** local join-closed does not hide found rows or block joins from Extenders targeted by the master session

#### Scenario: Reset-cycle join close does not end found list
- **WHEN** a new search start closes an old join window as part of its close-pause-open reset and the local or Extender join-closed event arrives while the new master session is active
- **THEN** the found list remains active and accepts joins from the new session's target sources

#### Scenario: Join from an untargeted source is ignored
- **WHEN** a found-shaped join or identity report arrives from a source outside the active master session (local radio during extenders-only mode or a peer not targeted by the session)
- **THEN** no new found entry is created for that IEEE

#### Scenario: Stopping master search clears found acceptance
- **WHEN** the operator stops search or the master search session window ends
- **THEN** search acceptance ends and the found list follows its existing closed-window behavior
