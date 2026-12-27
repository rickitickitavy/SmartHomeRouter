# Spec Delta

## ADDED Requirements

### Requirement: Extender search commands are ordered, idempotent, and obeyed
Main SHALL send `search_start`/`search_stop` with monotonic command ids and repeat the current command while the master session is active or stopping. Extenders SHALL obey the newest command id, ignore older ids, deduplicate repeated ids without restarting an open window, retry the local permit-join/close command until accepted, and MUST NOT require or send search-state reports to Main. Legacy one-byte start and payload-less stop commands remain accepted as best effort.

#### Scenario: Lost start command is repeated
- **WHEN** a search start exchange to an Extender is lost before the command is applied and the master session is still active
- **THEN** Main repeats the same command id and the Extender starts search when it receives it

#### Scenario: Repeated start does not restart an open window
- **WHEN** an Extender receives a repeated `search_start` with the same command id while its join window is open
- **THEN** it keeps the existing window and deadline without reopening or extending it

#### Scenario: Extender retries local command until accepted
- **WHEN** an Extender receives `search_start` while its local slave link is not ready or the local permit-join command cannot be queued
- **THEN** the Extender keeps the command pending and retries the local permit-join until accepted, then owns the local window and timer

#### Scenario: Extender resets local window on new open command
- **WHEN** an Extender receives a new `search_start` command id while its local join window may already be open
- **THEN** the Extender sends close-join to its local slave, waits the short reset pause, and then sends the new open-join command itself

#### Scenario: Stop during Extender reset pause cancels open
- **WHEN** a stop or newer command arrives while an Extender is waiting between its local close-join and open-join
- **THEN** the Extender cancels the pending open and obeys the newer command without opening the old window

#### Scenario: Stop obeys newest command and stale stop is ignored
- **WHEN** Main sends stop for the active command id and later starts a newer search with a higher command id
- **THEN** the Extender closes for the stop command and ignores any stale stop that arrives after the newer start id

#### Scenario: Stopped Extender retries local close
- **WHEN** an Extender receives stop while its local close command cannot be queued
- **THEN** it keeps retrying the local close until accepted and does not reopen the join window

#### Scenario: Legacy commands remain accepted
- **WHEN** an older Main sends a legacy one-byte `search_start` or payload-less `search_stop` without a command id
- **THEN** a new Extender still applies the local search open or close as best effort
