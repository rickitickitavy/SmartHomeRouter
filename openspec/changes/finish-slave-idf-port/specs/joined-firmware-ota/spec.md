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
