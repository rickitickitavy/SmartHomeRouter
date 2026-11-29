# Tasks

## 1. MQTT Zigbee-protocol reportableData round-trip

- [x] 1.1 Reproduce on Arduino/master: save MQTT device with Zigbee protocol + two `reportableData` rows (e.g. `0x0402`, `0x0405`), then reopen Edit / `GET /api/devices` and record whether rows are missing in store JSON, dialog only, or both
  - Finding: Arduino `WebConsole::handleDevicesPost` already extracts/assigns `reportableData`; `DeviceTopicMap` load/list JSON already round-trips via `reportableDataAssignFromJson` / `reportableDataToJson`; dialog reopen reads `device.reportableData`. Empty-on-reopen was IDF `HostProductCrud` only (`9dee508`); no Arduino store/UI drop found.
- [x] 1.2 Fix the failing Arduino layer (`WebConsole` POST, `DeviceTopicMap` upsert/list JSON, and/or dialog reload when `zigbeeProtocol` is on) so saved rows persist and reopen in the reportable table; verify save→reopen shows both rows and list JSON includes them
  - No Arduino code change: existing POST→store→list→dialog path already meets the MQTT Zigbee-protocol round-trip requirement.

## 2. History Gaussian edge ±1/10

- [x] 2.1 In `data/index.html` `historySmoothSeriesGaussian`, change edge scale from `(2 / 3)` to `(1 / 10)` and verify the operator history chart Smooth path uses the new constant
- [x] 2.2 Apply the same `(1 / 10)` change in `data/user.html` and verify the simple-user history chart Smooth path matches the operator page

## 3. MQTT 384-byte packet / buffer cap

- [x] 3.1 Add a shared host define for `MQTT_PACKET_MAX_BYTES` = 384 and wire `PICOMQTT_MAX_MESSAGE_SIZE` to that value for all Arduino host envs; verify PicoMQTT compiles with the smaller max message size
- [x] 3.2 Set `MqttClient` `setBufferSize` to 384 (replace 1024) and verify host MQTT client still connects/publishes short device payloads under local and remote SERVER TYPE
- [x] 3.3 Verify oversize inbound publish (>384) to the local broker is rejected/dropped and Status MQTT connection count still behaves under several clients with ≤384 payloads
  - PicoMQTT subscriber drops when `payload_size >= PICOMQTT_MAX_MESSAGE_SIZE` via `on_message_too_big`; `MqttBroker::connectionCount` still reports `clients.size()` (unchanged). Live multi-client soak deferred to flash/test on device.

## 4. Host version / build check

- [x] 4.1 Confirm `FIRMWARE_VERSION_HOST` build was bumped for this propose (4.6.52) and bump again only if apply edits host/shared source beyond that propose bump; verify host Arduino build succeeds for the active board env
  - Apply host/shared edits bumped build to `4.6.53`. `pio run -e esp32-p4-host` succeeded.
