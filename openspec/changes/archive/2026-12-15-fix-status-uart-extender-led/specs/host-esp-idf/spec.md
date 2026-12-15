# Spec Delta

## ADDED Requirements

### Requirement: Firmware console logs are visible on C6, P4, and S3

On the ESP32-C6 slave, ESP32-P4 host, and ESP32-S3 host, firmware `LOGGER` lines SHALL be emitted to the same active console path as ESP-IDF logs (USB Serial/JTAG on C6 and S3; UART/USB console on P4) and flushed per line so they appear alongside ESP-IDF messages. Firmware logs SHALL NOT be limited to the SPI tunnel to the host.

#### Scenario: C6 slave firmware logs visible on USB

- **WHEN** the C6 slave boots or logs through `LOGGER` while the USB console is attached
- **THEN** the firmware lines appear on that console in addition to being forwarded to the host, interleaved with ESP-IDF logs

#### Scenario: P4 host firmware logs visible

- **WHEN** the P4 host logs through `LOGGER` while its console is attached
- **THEN** the firmware lines appear on the active console path together with ESP-IDF logs

#### Scenario: S3 host firmware logs visible

- **WHEN** the S3 host logs through `LOGGER` while the USB console is attached
- **THEN** firmware lines appear on the USB console together with ESP-IDF logs

### Requirement: Console port initialization uses 921600 on C6, P4, and S3

Console/UART port initialization in source SHALL use the shared `SERIAL_CONSOLE_BAUD` value **921600** on the C6 slave, P4 host (including the P4 CH343/UART0 `Serial0` path), and S3 host. Build configuration files (`platformio.ini` `monitor_speed` and sdkconfig console-baud settings) SHALL remain unchanged unless separately requested.

#### Scenario: P4 host console initialized at 921600

- **WHEN** the P4 host initializes its console/UART ports in code
- **THEN** the port initialization uses 921600 for serial output

#### Scenario: S3 host console initialized at 921600

- **WHEN** the S3 host initializes its console port in code
- **THEN** the port initialization uses 921600

#### Scenario: C6 slave console initialized at 921600

- **WHEN** the C6 slave initializes its console/UART port in code
- **THEN** the port initialization uses 921600

#### Scenario: Build configuration files stay untouched

- **WHEN** this change is implemented
- **THEN** `platformio.ini` `monitor_speed` and sdkconfig console-baud files are unchanged
