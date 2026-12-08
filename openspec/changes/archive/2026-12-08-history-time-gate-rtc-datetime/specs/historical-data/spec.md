# Spec Delta: historical-data

## ADDED Requirements

### Requirement: History append waits for trustworthy wall clock
The host SHALL NOT append any new history sample while the wall clock is not trustworthy. Trustworthy means a real date/time has been established from NTP sync, from a usable retained RTC after reboot, or from an allowed operator manual set. Until then the host SHALL skip the value (no series create, no page write).

#### Scenario: Skip before any real time
- **WHEN** the host has not yet received a trustworthy wall clock and a historized live value arrives
- **THEN** the host does not append a history record for that value

#### Scenario: Append after trustworthy time
- **WHEN** NTP (or allowed manual set / usable retained RTC) has established a trustworthy wall clock and a historized value changes beyond deadband
- **THEN** the host may append a history record stamped with that clock

### Requirement: History append respects restored newest sample floor
After the host loads history from flash and/or SD into PSRAM (if any data exists), it SHALL determine the latest sample timestamp across all devices and series. While the internal wall clock is strictly less than that floor, the host SHALL NOT append any new history sample (mode suspended for wrong date). Empty history SHALL use only the trustworthy-clock rule (no floor).

#### Scenario: Clock behind restored history
- **WHEN** restored history’s newest sample is newer than the current wall clock and a live value arrives
- **THEN** the host does not append a new history record

#### Scenario: Clock catches up past floor
- **WHEN** the wall clock becomes trustworthy and is at least the restored newest sample time and a historized value changes beyond deadband
- **THEN** the host may append a new history record

#### Scenario: Empty store has no floor
- **WHEN** no history samples were restored and the wall clock is not yet trustworthy
- **THEN** the host still skips appends under the trustworthy-clock rule

### Requirement: History ingest mode for Status
The host SHALL expose history ingest mode on the gateway status API as one of: `suspended: no date` (no trustworthy clock yet), `suspended: wrong date` (clock set but still behind the restored newest sample floor), or `active` (append allowed). Mode SHALL update when clock trust or the floor comparison changes.

#### Scenario: No date mode
- **WHEN** no trustworthy wall clock is available
- **THEN** status reports history ingest mode `suspended: no date`

#### Scenario: Wrong date mode
- **WHEN** a wall clock exists but is strictly less than the restored newest sample floor
- **THEN** status reports history ingest mode `suspended: wrong date`

#### Scenario: Active mode
- **WHEN** the wall clock is trustworthy and not behind the restored floor (or history was empty)
- **THEN** status reports history ingest mode `active`

## MODIFIED Requirements

### Requirement: Sample only on change beyond deadband
When a live value arrives for a historized series, the host SHALL append a sample only if it differs from the last stored value by at least the series epsilon (change-only + deadband). For string series, any inequality versus the last stored string SHALL append (no numeric deadband). For bool or exact discrete state series with epsilon >= 0, any state change SHALL append. The host SHALL NOT append when history ingest is not `active` (no trustworthy wall clock, or clock behind the restored newest sample floor).

#### Scenario: Float within deadband ignored
- **WHEN** the last stored float is 20.0, epsilon is 0.5, and a report of 20.3 arrives
- **THEN** the host does not append a new history record

#### Scenario: Float beyond deadband stored
- **WHEN** history ingest is `active`, the last stored float is 20.0, epsilon is 0.5, and a report of 20.6 arrives
- **THEN** the host appends one new record with that value

#### Scenario: Change ignored while suspended
- **WHEN** history ingest is `suspended: no date` or `suspended: wrong date` and a historized value changes beyond deadband
- **THEN** the host does not append a new history record
