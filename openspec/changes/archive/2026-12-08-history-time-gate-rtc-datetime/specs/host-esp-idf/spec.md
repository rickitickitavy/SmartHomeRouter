# Spec Delta: host-esp-idf

## ADDED Requirements

### Requirement: Host uses retained RTC after reboot when available
On ESP32-S3 and ESP32-P4 hosts, when the SoC retains system/RTC time across soft reboot or firmware update restart (not cold power-on), the host SHALL use that retained wall clock at boot as a candidate trustworthy time for history gating and Status router date/time, subject to the restored-history floor rule.

#### Scenario: Soft reboot keeps usable time
- **WHEN** the host soft-reboots with a previously NTP-synced time retained in RTC timekeeping and restored history’s newest sample is not newer than that clock
- **THEN** history ingest may become `active` without waiting for a new NTP response

#### Scenario: Cold power-on does not invent time
- **WHEN** the host cold-starts and RTC timekeeping does not retain a prior wall clock
- **THEN** the host does not treat the unset clock as trustworthy until NTP or allowed manual set

### Requirement: NTP sync updates system and RTC timekeeping
When NTP successfully syncs on an S3 or P4 host, the host SHALL apply that time to the system wall clock (and thereby RTC-backed timekeeping used across soft reboot). History ingest SHALL re-evaluate trust and the restored-history floor after that sync.

#### Scenario: NTP establishes active ingest
- **WHEN** history was `suspended: no date` and NTP sync succeeds with a clock not behind the restored floor
- **THEN** history ingest becomes `active`

#### Scenario: NTP still behind restored floor
- **WHEN** NTP sync succeeds but the synced clock is still strictly less than the restored newest sample floor
- **THEN** history ingest remains `suspended: wrong date` until the clock is at least that floor
