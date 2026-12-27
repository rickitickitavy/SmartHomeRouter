# host-crash-forensics Specification

## Purpose

Defines how a host records and reports why a boot ended — reset cause, previous uptime,
pre-watchdog CPU1 stall episodes with phase breadcrumbs, boot interrupt inventory, and
retention plus retrieval of the flash crash dump — so a periodic restart can be diagnosed
from the device itself, without a debugger and without re-flashing to reproduce.

## Requirements

### Requirement: Boot reports the reset cause and previous uptime

Every host boot SHALL log, before normal service start, the reset cause as reported by the
runtime (reason name plus the raw per-core ROM reason) and the previous boot's last known
uptime. A boot that follows a software restart, a watchdog reset, and a power-on MUST be
distinguishable from that line alone.

#### Scenario: Watchdog reset is identifiable
- **WHEN** the previous boot ended in a hardware or interrupt watchdog reset and the device boots again
- **THEN** the boot log names that watchdog reset as the reset cause and reports the previous uptime

#### Scenario: Power-on is identifiable
- **WHEN** the device boots after a power-on reset with no retained forensics records
- **THEN** the boot log reports the power-on cause and does not report stale records from a previous boot

#### Scenario: Software restart is identifiable
- **WHEN** the host restarts itself through its normal restart path
- **THEN** the next boot log reports a software restart rather than a watchdog reset

### Requirement: Failed boots leave a retained record that survives reset

The host SHALL keep its forensics record (previous uptime, stall episodes, breadcrumbs) in
retained memory that survives watchdog and software resets, and SHALL discard it on a
power-on or when the retained contents are not a valid record. The retained area MUST be
fixed size and MUST NOT grow or be heap-allocated.

#### Scenario: Record survives a watchdog reset
- **WHEN** a boot ends in a watchdog reset after at least one stall episode was recorded
- **THEN** the next boot reports that episode and its breadcrumbs

#### Scenario: Corrupt or absent record starts clean
- **WHEN** the retained area contains no valid record, or was lost to a power-on
- **THEN** the host starts a fresh record and reports no previous-boot diagnostics other than the reset cause

#### Scenario: Retained area is bounded
- **WHEN** the device has been running and recording for an arbitrarily long time
- **THEN** the retained forensics area stays within its fixed bounds, keeping the most recent records and dropping older ones

### Requirement: CPU1 stalls are recorded before the watchdog fires

The host SHALL monitor whether the application core keeps making progress independently of
the watchdog, and SHALL record a stall episode when that core has not advanced for a
threshold that is below the interrupt-watchdog timeout (300 ms). Each episode SHALL record
the gap length, its start and end times relative to boot, the incomplete/complete state,
and the phase breadcrumbs that were in flight when the stall began. Episodes SHALL be
bounded in count.

#### Scenario: Short stall is captured before the watchdog kills the boot
- **WHEN** the application core stops progressing for longer than the stall threshold but shorter than the watchdog timeout
- **THEN** the stall is recorded with its gap and the breadcrumbs in flight, and the boot continues normally

#### Scenario: Stall that ends in a watchdog reset is still reported
- **WHEN** a recorded stall continues until the watchdog resets the device
- **THEN** the next boot reports that stall episode, including that it never recovered

#### Scenario: Healthy core records nothing
- **WHEN** the application core advances within the stall threshold for a whole boot
- **THEN** no stall episode is recorded and no stall log line is emitted

### Requirement: Long operations leave phase breadcrumbs

The host SHALL leave a short breadcrumb (phase code, argument, monotonic timestamp) at the
start and end of the operations that can plausibly occupy a core for a long time:
history snapshot persist and restore, SD mount/unmount/transaction, full backup, camera
fetch, broker pump, and Zigbee status collection. Breadcrumb recording MUST NOT log,
MUST NOT allocate, and MUST be safe to call from any task.

#### Scenario: Breadcrumbs identify the phase before a stall
- **WHEN** a stall begins while a long operation is in flight
- **THEN** the retained record shows that operation's start breadcrumb (and not its end) among the breadcrumbs in flight at onset

#### Scenario: Breadcrumb does not add log volume
- **WHEN** long operations run at their normal rate for hours
- **THEN** the log ring and USB log output show no lines attributable to breadcrumb recording

### Requirement: Boot prints a one-shot interrupt inventory

The host SHALL print the registered interrupt inventory once per boot, showing each
interrupt's level and owning core, so a high-level handler on the application core can be
identified without a debugger. The inventory MUST NOT be re-printed on every
re-initialisation and MUST NOT be printed more than once per boot.

#### Scenario: Inventory is available after a restart
- **WHEN** the host boots
- **THEN** the log contains a single interrupt-inventory block ending with the list of registered handlers, levels, and cores

### Requirement: Crash dump is retained across boots

The host SHALL retain a crash dump written to the dedicated coredump partition across
boots and SHALL NOT erase or consume it during normal startup. Availability and size
SHALL be reported in the host diagnostics payload. An absent or invalid dump MUST NOT
fail the boot and MUST NOT produce an error-level log line at boot.

#### Scenario: Dump survives repeated reboots
- **WHEN** the device reboots repeatedly while a valid dump is present
- **THEN** the dump is still reported as available with its size after those reboots

#### Scenario: No dump present
- **WHEN** no crash dump exists
- **THEN** the diagnostics payload reports none and boot logging stays free of crash-dump warnings

### Requirement: Crash dump is downloadable by an authorised operator

The host SHALL serve the raw dump over an authenticated operator route as a file download,
so it can be decoded offline against the matching firmware build. A request without an
operator session MUST NOT receive dump bytes, and a request for an absent dump MUST answer
as not-found rather than as a server error.

#### Scenario: Dump written by a panic is downloadable
- **WHEN** a previous boot wrote a crash dump and an authorised operator requests the dump route
- **THEN** the response is the raw dump bytes as a file download and the diagnostics payload reports that a dump is available with its size

#### Scenario: Unauthorised request is refused
- **WHEN** a client without an operator session requests the dump
- **THEN** the dump bytes are not returned

#### Scenario: Absent dump is not a server error
- **WHEN** an operator requests the dump route and no dump exists
- **THEN** the route answers not-found and the console shows no dump

### Requirement: Diagnostics are bounded and behaviour-neutral

The forensics layer SHALL NOT change watchdog timeouts, panic behaviour, partition layout,
or any persisted setting. It MUST NOT allocate memory on the recording path, MUST NOT log
from the stall monitor while a stall is in progress, and SHALL add a bounded number of log
lines per boot (on the order of a few lines plus one interrupt-inventory block), leaving
the log ring's retained history effectively unchanged.

#### Scenario: Steady-state logging is unchanged
- **WHEN** the device runs normally for a day
- **THEN** log line rate and `/api/log` ring contents are not materially different from a build without the forensics layer

#### Scenario: No settings schema change
- **WHEN** settings are exported and restored
- **THEN** the export contains no new diagnostics setting and restore does not require one

#### Scenario: Recording works under memory pressure
- **WHEN** a stall or breadcrumb is recorded while free heap is critically low
- **THEN** recording still succeeds because it uses only preallocated retained memory
