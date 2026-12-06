# Spec Delta

## ADDED Requirements

### Requirement: IDF slave health reboot is OTA-safe
On the ESP-IDF slave, Ping health failure and Zigbee-lost marking MUST NOT reboot the chip while a firmware image is being applied. Outside firmware apply, the slave MUST still recover from Zigbee-lost (reboot) without relying on the task watchdog alone.

#### Scenario: No reboot during firmware apply
- **WHEN** a firmware image is being applied on the slave and Ping health would otherwise fail
- **THEN** the slave does not reboot for that health failure

#### Scenario: Lost Zigbee still recovers when not applying
- **WHEN** the slave is not applying a firmware image and Zigbee is marked lost
- **THEN** the slave reboots to recover
