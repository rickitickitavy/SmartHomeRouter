# Spec Delta

## ADDED Requirements

### Requirement: C6 slave image is ESP-IDF only
The supported ESP32-C6 slave application image SHALL be the ESP-IDF build (`esp32-c6-slave`). An Arduino-framework slave application entry in legacy `main` sources SHALL NOT be a supported flash or join path for new deployments.

#### Scenario: Default slave build is IDF
- **WHEN** a developer builds `esp32-c6-slave`
- **THEN** the image is produced with ESP-IDF as the application framework and the IDF slave runtime entry points

#### Scenario: Legacy Arduino slave entry is unsupported
- **WHEN** an operator or developer looks for the supported slave application source
- **THEN** the product points at the ESP-IDF slave runtime, not an Arduino `setupSlave`/`loop` entry in legacy combined `main` sources
