# Proposal

## Why

Arduino/master still needs three stability/correctness fixes already proven on `feature/migrate-host-slave-esp-idf`: MQTT Zigbee-protocol devices lose `reportableData` after save/reopen, history Gaussian edges are still at ±2/3 instead of ±1/10, and onboard MQTT inbound buffers stay oversized for the product’s ~384-byte packet ceiling under multi-client load.

## What Changes

- Fix MQTT + Zigbee-protocol device save/reload so operator-entered `reportableData` rows round-trip and reopen in the device dialog (same end behavior as the IDF fix).
- Change history-chart Gaussian edge placement from ±2/3 to ±1/10 on both operator and simple-user pages.
- Cap onboard MQTT inbound/outbound packet buffers to **384 bytes** maximum payload/message size so each remote broker connection uses less RAM under load.
- Bump host firmware build for this change.

## Capabilities

### New Capabilities

- (none)

### Modified Capabilities

- `device-registry`: Clarify/ensure `reportableData` round-trips for MQTT devices with Zigbee protocol enabled (reopen after save still shows the saved rows).
- `web-console`: Keep the reportable-data editor filled after reopen for those MQTT devices; change Gaussian history smooth edge weights from ±2/3 to ±1/10 on operator and simple-user charts.
- `mqtt-broker`: Cap accepted MQTT application message size at 384 bytes and reduce per-inbound-connection static buffer reservation accordingly.
- `mqtt-client`: Align host MQTT client packet buffer with the same 384-byte max so remote/local client publish/subscribe does not keep a larger static reserve.

## Impact

- Host Arduino path: `src/WebConsole.cpp`, `src/DeviceTopicMap.cpp` / `include/ReportableData.h` as needed for reportable persistence; `data/index.html` + `data/user.html` for Gaussian edges and any dialog reload fix; `src/MqttBroker.cpp`, `src/MqttClient.cpp`, `include/Defines.h`, and PicoMQTT build defines (`PICOMQTT_MAX_MESSAGE_SIZE`) for the 384-byte cap.
- Reference implementation on `feature/migrate-host-slave-esp-idf`: commits `9dee508` (reportable persist), `2b1dade` (Gaussian ±1/10), `b7ea49d` (MQTT packet cap / memory).
- No slave-side changes expected.
- **Non-goal for this change:** IDF-only interconnect/httpd socket work; this proposal is Arduino/master only.
