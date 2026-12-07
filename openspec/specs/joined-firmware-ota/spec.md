# joined-firmware-ota Specification

## Purpose

Defines the joined ZIP firmware package (`slave.bin` + `host.bin`) and how join/split tools and the gateway Update path use that single file to program both chips.

## Requirements

### Requirement: Joined firmware package format
The product SHALL define a single **joined firmware package** file that contains both the slave application image and the host application image. The package SHALL be a **ZIP** archive whose members are named exactly `slave.bin` and `host.bin`. Member order in the archive SHALL NOT matter. The package MAY use ZIP DEFLATE or ZIP STORE; tools and the host MUST accept both. The package SHALL also carry **two** version members: `host.version.txt` and `slave.version.txt` (each a single trimmed version line). For backward compatibility, if `slave.version.txt` is absent but `version.txt` is present, the host SHALL treat `version.txt` as the slave package version. The joined ZIP MAY include optional `hosted-c6.bin` and `hosted-c6.version.txt`. Absence of those members SHALL NOT invalidate an otherwise valid package. Host and/or slave image rules remain as today.

#### Scenario: Valid joined package with two versions
- **WHEN** a ZIP contains non-empty `slave.bin` and `host.bin` plus `host.version.txt` and `slave.version.txt`
- **THEN** the package is accepted as a joined firmware package for Update and both expected versions are known

#### Scenario: Missing member rejected
- **WHEN** a ZIP is missing `slave.bin` or `host.bin`
- **THEN** the Update path rejects the file and does not program either chip

#### Scenario: Legacy version.txt maps to slave
- **WHEN** a ZIP has `version.txt` but no `slave.version.txt`
- **THEN** the host uses `version.txt` as the expected slave package version

#### Scenario: Optional Hosted members
- **WHEN** a ZIP includes `hosted-c6.bin` and `hosted-c6.version.txt` plus host and/or slave images
- **THEN** the package is accepted

#### Scenario: Missing Hosted members still valid
- **WHEN** a ZIP has no `hosted-c6.bin`
- **THEN** Update does not require a Hosted C6 step

### Requirement: Join and split tools
The repository SHALL provide scripts (or documented commands) to **join** a host `.bin` and a slave `.bin` into the joined ZIP and to **split** a joined ZIP back into `host.bin` and `slave.bin`. Those tools SHALL be usable offline without the device. Join SHALL embed `host.version.txt` from `FIRMWARE_VERSION_HOST` and `slave.version.txt` from `FIRMWARE_VERSION_SLAVE` (defaults read from `Defines.h` when not overridden).

#### Scenario: Join
- **WHEN** a developer runs the join tool with host and slave application binaries
- **THEN** the tool writes a joined ZIP that the web Update tab can accept and that contains both version members

#### Scenario: Split
- **WHEN** a developer runs the split tool on a joined ZIP
- **THEN** the tool writes separate `host.bin` and `slave.bin` files matching the archive members

### Requirement: Web Update uses one joined file
The System → Update tab SHALL continue to accept a **single** file upload. That file SHALL be the joined firmware package. After a valid receive, the host MUST decide per chip whether an update is needed (see skip-when-equal). When the slave needs an update, the host MUST extract `slave.bin`, program the slave over SPI first, and only after slave success (or slave skip) extract and program `host.bin` when the host needs an update, then restart if the host image was applied. Failure before host apply MUST leave the running host application unchanged.

#### Scenario: Successful joined update
- **WHEN** the operator uploads a valid joined ZIP and any required slave then host commits succeed
- **THEN** both chips run the package images after any required host restart completes

#### Scenario: Slave fails inside joined update
- **WHEN** the joined ZIP is accepted, slave update is required, but slave programming fails
- **THEN** the host does not apply `host.bin` and reports failure

### Requirement: Slave SPI transfer is exclusive (Zigbee and log quiet)

During each joined-update slave SPI image transfer, the slave SHALL keep SPI exclusive for firmware begin/chunk/end and OTA command results: clear outbound and deferred Zigbee queues on begin, drop log and Zigbee event packets toward the host while applying, and skip Zigbee dispatch/deferred radio apply in the main loop for that window. The begin/chunk/end SPI protocol itself SHALL remain intact.

#### Scenario: Quiet while streaming slave.bin

- **WHEN** the host is streaming `slave.bin` over SPI OTA frames
- **THEN** the slave does not interleave log or Zigbee event packets on SPI and does not apply deferred Zigbee radio work until the apply window ends

### Requirement: Host verifies slave version after SPI transfer before host apply

After the host finishes transferring `slave.bin` over SPI and the slave commits that image, the host SHALL wait until it learns the slave’s running firmware version and that version matches the expected **slave** package version when a slave version member is present (or differs from the pre-transfer version when no slave version member is present). Only after that verification succeeds MAY the host apply `host.bin` (when host update is required) or report slave-only success. Each wait for a version sample SHALL be at most 20 seconds. The host MAY run at most **3** full SPI transfer + verify cycles for one joined update. This requirement applies only when a slave transfer was performed (not when slave update was skipped).

#### Scenario: Expected version observed after first transfer

- **WHEN** slave SPI transfer and commit succeed and the host later reads the expected slave firmware version within the wait window
- **THEN** the host proceeds to host apply or completion without sending the slave image again

#### Scenario: Three full cycles exhaust

- **WHEN** after each of 3 SPI transfers the host waits 20 seconds and never reads the expected slave firmware version
- **THEN** the joined update fails and the host does not apply `host.bin`

### Requirement: Independent host and slave firmware version macros
The firmware SHALL define distinct host and slave version strings. The host SHALL use a SoC-prefixed identity `S3-MAJOR.MINOR.BUILD` or `P4-MAJOR.MINOR.BUILD` via `FIRMWARE_VERSION_HOST` (same build number; prefix only). The slave SHALL use unprefixed `FIRMWARE_VERSION_SLAVE` as `MAJOR.MINOR.BUILD`. The host application SHALL identify itself with the prefixed host string. The slave application SHALL identify itself with `FIRMWARE_VERSION_SLAVE`. Status and OTA expectations SHALL use the matching chip’s identity string, not a single shared string for both chips.

#### Scenario: Prefixed host vs unprefixed slave
- **WHEN** the S3 host core is `4.2.22` and `FIRMWARE_VERSION_SLAVE` is `4.2.04`
- **THEN** Status shows master `S3-4.2.22` and slave `4.2.04`

#### Scenario: P4 host prefix
- **WHEN** the P4 host image runs with the same core `4.2.22`
- **THEN** Status shows master `P4-4.2.22`

### Requirement: Skip chip update when package version already matches
Before starting slave SPI programming, if the package includes a slave image and the slave’s running version equals the package slave version, the host SHALL skip slave transfer and verify for that update. Before applying `host.bin`, if the package includes a host image and the host’s running version equals the package host version, the host SHALL skip host apply (and SHALL NOT force a host restart solely for that skipped apply). Equality is after trim of both strings. When a chip is skipped, the other chip MAY still update. On P4, before Hosted C6 SDIO programming: absent `hosted-c6.bin` → skip; present with matching running version → skip; present with different version → apply; present with valid `hosted-c6.version.txt` but **running Hosted C6 version unreadable** → **apply** (do not fail the Hosted step for that reason alone); present but package version text missing/empty → fail Hosted step (do not program).

#### Scenario: Slave already current
- **WHEN** the joined package slave version equals the running slave version and the host package version differs from the running host version
- **THEN** the host skips slave SPI, applies `host.bin`, and restarts the host as required for host apply

#### Scenario: Host already current
- **WHEN** the joined package host version equals the running host version and the slave package version differs from the running slave version
- **THEN** the host updates the slave over SPI (with existing verify rules) and does not apply `host.bin`

#### Scenario: Both already current
- **WHEN** both package versions equal the corresponding running versions
- **THEN** the host programs neither chip and reports a successful no-op update

#### Scenario: Hosted absent → skip
- **WHEN** the staged ZIP has no `hosted-c6.bin`
- **THEN** the P4 host does not run Hosted C6 SDIO update

#### Scenario: Hosted match → skip
- **WHEN** `hosted-c6.bin` is present and running version equals `hosted-c6.version.txt`
- **THEN** the P4 host skips Hosted C6 programming

#### Scenario: Hosted mismatch → apply
- **WHEN** `hosted-c6.bin` is present and running version differs from `hosted-c6.version.txt`
- **THEN** the P4 host programs Hosted C6 from that member over SDIO after the ZIP is fully staged

#### Scenario: Hosted running version unreadable → apply
- **WHEN** `hosted-c6.bin` and a non-empty `hosted-c6.version.txt` are present and the host cannot read the running Hosted C6 version
- **THEN** the P4 host still marks Hosted C6 update required and programs that member over SDIO (does not fail prepare solely because the running version was unreadable)

### Requirement: Failed version verify reboots then full SPI resend

If 20 seconds pass after a SPI transfer without the expected slave firmware version (including no sample, still the pre-transfer version, or any other mismatch), and fewer than 3 SPI cycles have completed, the host SHALL reset the slave, wait until the slave is ready (`Normal`), then start a **full** SPI re-transfer of `slave.bin` from the beginning. The host MUST NOT return to another version-only wait without that SPI re-transfer. The SPI begin/chunk/end protocol itself is unchanged.

When a slave SPI transfer cycle exhausts its per-frame loss/NACK budget (including late END NACKs after the slave already committed or rebooted), the host MUST NOT hard-fail the joined update solely for that SPI failure. The host MUST enter the same version-verify path used after a completed transfer: wait for the expected slave version (at most 20 seconds), and if the version does not match and fewer than 3 SPI cycles have completed, reset the slave and full SPI re-transfer. If the expected version is observed during that wait, the host MUST proceed to host apply or completion without treating the prior SPI frame failures as a terminal joined-update failure.

#### Scenario: Wrong or stuck version after wait triggers full cycle

- **WHEN** 20 seconds pass after a transfer without the expected version and at least one SPI cycle remains
- **THEN** the host resets the slave, waits until ready, and re-transfers `slave.bin` over SPI from the start

#### Scenario: Match during wait skips resend

- **WHEN** within the 20 second wait the host reads the expected slave firmware version
- **THEN** the host proceeds without reboot or SPI re-upload

#### Scenario: Must not resend on ready alone before verify deadline

- **WHEN** the slave is ready during the 20 second post-transfer wait but the version is not yet the expected value
- **THEN** the host keeps waiting for the version (or the deadline) and does not start SPI re-upload solely because the link is Normal

#### Scenario: SPI frame-loss budget enters verify not hard fail

- **WHEN** a slave SPI transfer exhausts its frame loss/NACK budget (including END NACKs)
- **THEN** the host enters slave version verify / reset / full SPI resend for remaining cycles instead of marking the joined update Failed solely for that SPI failure

#### Scenario: Late END NACK after successful slave commit

- **WHEN** the slave has already committed and rebooted to the expected package version, and the host then exhausts END NACKs for a late or post-reboot frame
- **THEN** version verify observes the expected version and the host proceeds without a redundant full SPI re-upload

### Requirement: Successful slave commit MUST NOT trigger redundant re-upload

If the slave already runs the expected firmware version after a completed SPI transfer and commit, the host MUST NOT re-transfer the same `slave.bin` solely because an earlier version read failed or was stale.

#### Scenario: Stale host cache after successful slave commit

- **WHEN** the slave has committed the new image and a later successful version read (including after a verify reset) shows the expected version
- **THEN** the host does not start another full slave SPI upload cycle for that same update

#### Scenario: Router reboot after first transfer

- **WHEN** the operator power-cycles the gateway after the first successful slave transfer and the slave reports the new version on boot
- **THEN** that outcome is treated as evidence the first transfer already succeeded (no requirement that the host have re-uploaded in between)

### Requirement: Slave SPI begin must not abort on empty last-frame buffer

When a joined package includes `slave.bin`, after staging and package prepare succeed the host SHALL start the slave SPI transfer cycle and SHALL successfully queue the firmware-OTA begin frame (or keep retrying queue-full without failing) before it may report a hard joined-update failure for a missing last-frame buffer. While begin has not yet been successfully queued for SPI, an empty last-frame buffer SHALL NOT abort the joined update with a “Firmware OTA frame missing” (or equivalent) hard error. Host-only packages (no `slave.bin`) are unchanged.

#### Scenario: Joined package with slave reaches begin queue

- **WHEN** the operator uploads a valid joined ZIP that contains `slave.bin` and staging/prepare succeed
- **THEN** the host enters the slave SPI transfer cycle and queues the OTA begin frame without failing solely because the last-frame buffer length was temporarily zero

#### Scenario: Empty buffer before begin is not a hard fail

- **WHEN** the host is in the slave SPI transfer cycle and begin has not yet been successfully queued, and a retry path observes an empty last-frame buffer
- **THEN** the host does not mark the joined update Failed for “frame missing” and either waits to pack begin or continues the normal begin pack/send path

#### Scenario: Host-only package unaffected

- **WHEN** the joined ZIP has no `slave.bin` and only `host.bin`
- **THEN** the host still skips slave SPI and applies the host image as today

### Requirement: IDF host SPI-programs IDF slave successfully
When the host runs ESP-IDF firmware and the joined package contains a slave image that differs from the running slave version, the host MUST complete slave SPI OTA (BEGIN ACK, data chunks, END/apply) against the ESP-IDF C6 slave. A successful cutover MUST NOT leave the host stuck waiting for the BEGIN ACK after only ignoring stale non-OTA command results.

BEGIN on the slave MUST follow Arduino-ESP32 `Update.begin` timing class: select the next OTA partition and return without bulk-erasing the partition. Flash erase MUST occur incrementally during subsequent writes (IDF `OTA_WITH_SEQUENTIAL_WRITES` or equivalent). The BEGIN command-result ACK MUST be queued in the same SPI service turn that accepted BEGIN so the host can observe a matching sequence ACK without waiting on main-loop latency or a multi-megabyte erase.

#### Scenario: Slave BEGIN ACKs promptly
- **WHEN** the host starts slave SPI OTA from a joined package against a live IDF slave
- **THEN** the slave accepts BEGIN, completes partition select / apply-begin without bulk-erasing the OTA partition, and returns a matching command-result ACK for that BEGIN sequence

#### Scenario: Stale results do not block BEGIN forever
- **WHEN** the host is waiting for the BEGIN ACK and receives command-result frames with other sequence numbers
- **THEN** those frames are ignored without preventing a later matching BEGIN ACK from completing the transfer

### Requirement: Joined host.bin is ESP-IDF host image
For ESP32-S3 and ESP32-P4 field updates, the `host.bin` member SHALL be the ESP-IDF-built host application image for that SoC. Joined package member names (`slave.bin`, `host.bin`, version texts, optional hosted-c6 members), slave-then-host programming order, skip-when-equal rules, and “failure before host apply leaves running host unchanged” SHALL remain as in existing `joined-firmware-ota` requirements.

#### Scenario: Joined package still programs both chips
- **WHEN** an operator uploads a valid joined package built from an ESP-IDF host image and the current slave image
- **THEN** the gateway can update the slave over SPI and then apply that `host.bin` under the existing order and failure rules

#### Scenario: Package layout unchanged
- **WHEN** a developer joins host and slave binaries for Update
- **THEN** the ZIP still uses `slave.bin` and `host.bin` (plus version members) as today
