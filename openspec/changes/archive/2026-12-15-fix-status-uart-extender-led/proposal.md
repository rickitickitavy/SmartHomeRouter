# Proposal

## Why

Five field issues/requests affect day-to-day operation of the two-chip gateway:

1. Status shows **Web active connections** only as a number; the operator cannot see which remote IP addresses are connected to the web console.
2. On the C6 slave, ESP-IDF/RTOS console output is visible on the USB/UART console but firmware `LOGGER` lines are not, and port initialization/speed is not consistently applied across C6, P4, and S3.
3. An S3 host configured as an Extender (and potentially in Main/router mode) repeatedly resets its C6 slave. The captured host log shows repeated `Saving main settings...` followed by `Slave reset released (sync), waiting SLAVE_READY`: `HostInterconnectMain::applyInterconnectVariable()` persists every received shared `variable` and sets the slave re-apply flag for every `zigbeeChannel` even when the value is unchanged, and the Extender reconnect path can queue repeated `just_booted` hellos while Main is offline. When Main re-pushes identical settings, the local slave is hard-reset each time.
4. The host LED that indicates inbound MQTT traffic pulses for a fixed 0.1 s tail; the operator wants it ON only while a received MQTT packet is actually being processed.
5. The simple-user console tab labels are too large; their font size should be decreased by 20% (simple-user tabs only, operator tabs unchanged).

## What Changes

- **Web connections dialog (Status → Connections).**
  - Make the **Web active connections** row clickable on Status (operator `data/index.html` and simple user `data/user.html`).
  - Clicking it opens a dialog listing active web connections with detailed peer information: remote IP address, remote port, and connection kind/route (HTTP or WebSocket route such as devices/consoles/interconnect).
  - Add an authenticated host API endpoint returning the active web connection list (additive; existing `webActiveConnections` count stays unchanged), refreshed while the dialog is open.
  - Follow existing dialog conventions: close on overlay click/Escape/Close, no settings writes, bilingual labels.
- **Console/UART logging on C6, P4, and S3.**
  - Ensure firmware `LOGGER` output is flushed to the active console path so it is visible on the C6 USB/UART console together with ESP-IDF logs.
  - Initialize console/UART ports in code with `SERIAL_CONSOLE_BAUD` = **921600** for the C6 slave, P4 host, and S3 host (including P4 `Serial`/`Serial0` port init), without changing `platformio.ini` `monitor_speed` or sdkconfig console-baud settings.
- **Extender/Main shared-settings re-apply must be idempotent.**
  - Compare each received interconnect `variable` value (`zigbeeChannel`, `checkAliveSec`, `permitJoinOnBootSec`, `timeZoneUtcOffsetMin`) with the current value: persist and apply only when it actually changed.
  - Reset/reconfigure the local C6 slave only on an actual Zigbee-channel change; identical re-pushes from Main are no-ops.
  - Stop repeated queued `just_booted` replays while Main is marked offline; keep the existing reconnect replay and wire protocol unchanged.
- **Host MQTT-receive LED is processing-gated.**
  - Drive the host LED used for inbound MQTT packets (LED1) ON while an inbound MQTT packet is being received/processed and OFF immediately when processing finishes, with no fixed 0.1 s trailing pulse. Keep other LED meanings unchanged.
- **Simple-user tabs use 20% smaller text.**
  - Reduce the font size of the simple-user console tab buttons (`.user-console-tabs .tab-btn` on `data/user.html`) by 20% from their current values (standard `0.9375rem` → `0.75rem`; Atlas `1.35rem` → `1.08rem`) while keeping operator-console tabs unchanged.
- Keep web connection usage matching the old UI: Status does not hold an extra devices WebSocket, HTTP responses close after each response like the old AsyncWebServer behavior, and stale WebSocket events cannot spawn duplicate sockets.
- Bump host firmware build (`S3-5.1.02`/`P4-5.1.02` → `S3-5.1.04`/`P4-5.1.04`) and slave build (`5.0.40` → `5.0.41`, because slave console/logging source is touched).

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `web-console`: Status Connections row opens a web-connections detail dialog on both consoles; additive authenticated web-connections API; simple-user console tabs use 20% smaller font.
- `host-esp-idf`: firmware console/log output and 921600 port initialization on C6, P4, and S3.
- `router-interconnect`: repeated shared-settings pushes are idempotent and do not reset the slave when unchanged; reconnect `just_booted` replay does not accumulate duplicates.
- `status-rgb-led`: host LED1 for inbound MQTT packets is ON only during packet reception/processing instead of a fixed 0.1 s pulse.

## Impact

- Host HTTP/status API and web UI: `src/idf_host/HostHttpServer.cpp`, `src/idf_host/HostHttpServer.h`, `src/idf_host/HostProductApi.cpp`, `data/index.html`, `data/user.html`, `data/css/all.css`.
- Console/log output: `src/Logger.cpp`, `include/idf_compat/Arduino.h`, `src/idf_slave/SlaveRuntime.cpp`, `src/idf_host/app_main.cpp`, `src/idf_slave/app_main.cpp`, `include/Defines.h`.
- Interconnect apply/reconnect: `src/idf_host/HostInterconnectMain.cpp`, `src/RouterInterconnect.cpp` (host-side behavior only; wire format, exchange types, ports, pair algorithm, AEAD framing unchanged).
- LEDs: `include/StatusRgb.h`, `src/StatusRgb.cpp`, `src/MqttClient.cpp`, `src/idf_host/HostMqttProduct.cpp` (host-side inbound MQTT paths).
- Firmware versions: `include/Defines.h` (host and slave build bumps).
- No persisted setting is added; global settings export/restore is unchanged. No interconnect protocol/API change.
