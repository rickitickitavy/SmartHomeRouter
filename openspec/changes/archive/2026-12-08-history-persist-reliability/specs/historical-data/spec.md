# Spec Delta: historical-data

## ADDED Requirements

### Requirement: History restore logs load summary and per-series detail
When the host restores a history snapshot into PSRAM (LittleFS or SD), it SHALL log a restore summary (series/pages/values and overall start/last when present) and per-series detail (identity, pages, values, start/last) in the host System log.

#### Scenario: Successful large restore logs totals and series
- **WHEN** boot restores a valid snapshot that contains multiple series with many pages
- **THEN** the host log includes overall series/pages/values and start/last times, plus one detail line (or equivalent) per restored series with pages, values, and start/last times

#### Scenario: Empty or missing snapshot is logged
- **WHEN** boot finds no snapshot or an empty store after restore
- **THEN** the host log states that history restored empty (or that no snapshot was present) rather than staying silent

### Requirement: History restore and persist failures log detailed reasons
When history restore or persist rejects, skips, or aborts, the host SHALL log a distinct reason with the decisive fields for that path. Silent failure without a reason log is forbidden for these paths.

#### Scenario: CRC mismatch is explicit
- **WHEN** a snapshot file fails payload CRC validation
- **THEN** the host log reports CRC failure with enough detail to distinguish it from a missing file

#### Scenario: Series skipped for capacity is explicit
- **WHEN** restore cannot place a series’ pages into the current slab or entry size and skips that series
- **THEN** the host log reports that series was skipped and why (capacity/alloc)

### Requirement: History persist quiesces ingest
While the host is building or writing a history snapshot to flash (LittleFS) or SD—including periodic backup and pre-reboot flush—the host SHALL NOT append new history samples via the live ingest paths. Ingest SHALL resume only after that persist attempt finishes (success or failure). Samples that arrive during the quiesce window SHALL be skipped (no series create, no page write). A separate unbounded async ingest queue is not required for this behavior.

#### Scenario: Append skipped during snapshot write
- **WHEN** a periodic flash or SD history save is in progress and a historized live value changes beyond deadband
- **THEN** the host does not append a new history record until after the save attempt completes

#### Scenario: Persist failure still resumes ingest
- **WHEN** a history snapshot write fails after ingest was quiesced
- **THEN** live history appends are allowed again afterward (subject to the normal trustworthy-clock and restored-floor rules)

### Requirement: Failed or incomplete restore must not discard the only good snapshot
If restore cannot apply a snapshot completely enough to trust the in-PSRAM store (header/CRC/size failure before apply, or apply aborts without a coherent store), the host SHALL NOT delete the durable LittleFS/SD snapshot solely as a “successful restore” side effect. Corrupt files MAY still be discarded when the host has determined the file itself is unusable. Partial series skips that still leave a coherent store MAY count as successful restore under existing shrink rules, but SHALL be logged.

#### Scenario: Header reject keeps file when persist expects keep-or-retry
- **WHEN** snapshot header or CRC validation fails before PSRAM is replaced
- **THEN** the host does not treat the outcome as a successful restore that deletes a keep-after-restore durable file

#### Scenario: Coherent shrink restore may delete when product rules require delete-after-restore
- **WHEN** persist-OFF LittleFS restore loads a coherent (possibly shrunk) store successfully
- **THEN** delete-after-restore may still remove the LittleFS snapshot as today

## MODIFIED Requirements

### Requirement: Sample only on change beyond deadband
When a live value arrives for a historized series, the host SHALL append a sample only if it differs from the last stored value by at least the series epsilon (change-only + deadband). For string series, any inequality versus the last stored string SHALL append (no numeric deadband). For bool or exact discrete state series with epsilon >= 0, any state change SHALL append. The host SHALL NOT append when history ingest is not `active` (no trustworthy wall clock, or clock behind the restored newest sample floor), and SHALL NOT append while history persist has quiesced ingest for a snapshot write.

#### Scenario: Float within deadband ignored
- **WHEN** the last stored float is 20.0, epsilon is 0.5, and a report of 20.3 arrives
- **THEN** the host does not append a new history record

#### Scenario: Float beyond deadband stored
- **WHEN** history ingest is `active`, persist is not quiescing ingest, the last stored float is 20.0, epsilon is 0.5, and a report of 20.6 arrives
- **THEN** the host appends one new record with that value

#### Scenario: Change ignored while suspended
- **WHEN** history ingest is `suspended: no date` or `suspended: wrong date` and a historized value changes beyond deadband
- **THEN** the host does not append a new history record

#### Scenario: Change ignored while persist quiesced
- **WHEN** history ingest would otherwise be `active` but a snapshot persist is in progress and a historized value changes beyond deadband
- **THEN** the host does not append a new history record

### Requirement: Delete snapshot after successful restore
After the host successfully restores a **LittleFS** snapshot into PSRAM (including after any required shrink), it SHALL delete the LittleFS snapshot so a later boot does not reload stale data — **except** when S3 **persist historical on internal flash** is ON, in which case the host SHALL leave the LittleFS snapshot in place after successful restore. If restore fails, the host MAY delete a corrupt LittleFS snapshot; it MUST NOT leave a half-applied PSRAM store paired with an unread LittleFS snapshot that would double-apply on the next boot, and it MUST NOT delete a durable snapshot after a failed or incomplete restore that never produced a coherent PSRAM store. When the **SD** history persist path is active, the host SHALL restore from SD without deleting the SD snapshot after success (see SD restore requirement).

#### Scenario: Snapshot removed after load
- **WHEN** boot restores a valid **LittleFS** snapshot into PSRAM and S3 persist historical on internal flash is OFF (or the host is not using S3 flash persist)
- **THEN** the LittleFS snapshot file(s) are removed before normal operation continues

#### Scenario: Flash persist keeps LittleFS snapshot after load
- **WHEN** boot restores a valid **LittleFS** snapshot into PSRAM and S3 persist historical on internal flash is ON
- **THEN** the LittleFS snapshot file(s) are not removed after restore

#### Scenario: SD snapshot kept after load
- **WHEN** SD persist is active and boot restores a valid SD snapshot into PSRAM
- **THEN** the SD snapshot file is not deleted solely because restore succeeded

#### Scenario: Failed restore does not pretend success for delete-after-restore
- **WHEN** LittleFS restore fails validation or does not produce a coherent PSRAM store
- **THEN** the host does not apply delete-after-restore as if restore succeeded
