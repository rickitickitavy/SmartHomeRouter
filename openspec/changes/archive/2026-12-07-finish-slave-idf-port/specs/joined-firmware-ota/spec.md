# Spec Delta

## ADDED Requirements

### Requirement: IDF host SPI-programs IDF slave successfully
When the host runs ESP-IDF firmware and the joined package contains a slave image that differs from the running slave version, the host MUST complete slave SPI OTA (BEGIN ACK, data chunks, END/apply) against the ESP-IDF C6 slave. A successful cutover MUST NOT leave the host stuck waiting for the BEGIN ACK after only ignoring stale non-OTA command results.

BEGIN on the slave MUST follow Arduino-ESP32 `Update.begin` timing class: select the next OTA partition and return without bulk-erasing the partition. Flash erase MUST occur incrementally during subsequent writes (IDF `OTA_WITH_SEQUENTIAL_WRITES` or equivalent). The BEGIN command-result ACK MUST be queued in the same SPI service turn that accepted BEGIN so the host can observe a matching sequence ACK without waiting on main-loop latency or a multi-megabyte erase.

#### Scenario: Slave BEGIN ACKs promptly
- **WHEN** the host starts slave SPI OTA from a joined package against a live IDF slave
- **THEN** the slave accepts BEGIN, completes partition select / apply-begin without bulk-erasing the OTA partition, and returns a matching command-result ACK for that BEGIN sequence

#### Scenario: Stale results do not block BEGIN forever
- **WHEN** the host is waiting for the BEGIN ACK and receives command-result frames with other sequence numbers
- **THEN** those frames are ignored without preventing a later matching BEGIN ACK from completing the transfer

## MODIFIED Requirements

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
