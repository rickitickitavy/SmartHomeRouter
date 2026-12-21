# Spec Delta

## ADDED Requirements

### Requirement: Status Hardware group shows SPI Zigbee RX and SPI speeds

On both operator and simple-user Status, a **Hardware** group SHALL appear immediately after **WiFi** with three normal-font rows: **SPI Zigbee RX** (`spiZigbeePacketsRx` decimal), **SPI speed** (`spiSpeedHz` as kHz/MHz), and **Update speed** (`rfUpdateSpiSpeedHz` as kHz/MHz). Missing values SHALL show an em dash. Both pages SHALL match placement, labels, live updates, typography, and Russian translation; the CPU group SHALL NOT contain an SPI Zigbee RX row.

#### Scenario: Hardware group follows WiFi with three rows

- **WHEN** Status receives a payload with WiFi values, `spiZigbeePacketsRx` 42, `spiSpeedHz` 500000, and `rfUpdateSpiSpeedHz` 1000000
- **THEN** the **Hardware** group appears immediately after **WiFi** and shows **SPI Zigbee RX** 42, **SPI speed** 500 kHz, and **Update speed** 1 MHz

#### Scenario: Speed values use kHz and MHz formatting

- **WHEN** `spiSpeedHz` is 20000000 and `rfUpdateSpiSpeedHz` is 2000000
- **THEN** **SPI speed** shows 20 MHz and **Update speed** shows 2 MHz; 250000 shows 250 kHz

#### Scenario: Missing values show unavailable

- **WHEN** a status payload omits `spiZigbeePacketsRx`, `spiSpeedHz`, or `rfUpdateSpiSpeedHz`
- **THEN** the corresponding Hardware row displays an em dash

#### Scenario: CPU group has only CPU rows

- **WHEN** Status renders the CPU group
- **THEN** it shows Host CPU0 and Host CPU1 only, with no SPI Zigbee RX row

#### Scenario: Rows use normal status typography on both pages and themes

- **WHEN** Status is viewed on the operator page or the simple-user page in the default theme or the Atlas theme
- **THEN** Hardware row labels and values use the same font sizes as regular status rows

#### Scenario: Live status refresh updates Hardware rows

- **WHEN** a later status poll reports different `spiZigbeePacketsRx`, `spiSpeedHz`, or `rfUpdateSpiSpeedHz` values
- **THEN** the existing Hardware rows update in place without rebuilding the page

#### Scenario: Russian locale labels

- **WHEN** the console language is Russian
- **THEN** the group title is **Оборудование**, with rows **SPI Zigbee получено**, **Скорость SPI**, and **Скорость обновления**
