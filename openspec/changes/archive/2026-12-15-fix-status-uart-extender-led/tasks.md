# Tasks

## 1. Web connections remote-IP dialog

- [x] 1.1 Add session-protected `GET /api/web-connections` in the IDF host HTTP layer (`HostHttpServer.cpp`/`HostProductApi.cpp`) returning active httpd clients with remote IP, remote port, kind, and route; exclude the request's own socket and verify with a curl/session test that signed-in returns JSON and signed-out is rejected.
- [x] 1.2 Resolve peer endpoints for plain HTTP and all three WebSocket routes (`/ws/devices`, `/ws/consoles`, `/ws/interconnect`), handling closed sockets and fallback lookup; verify with one open browser connection that the returned IP/port matches the client and route is classified correctly.
- [x] 1.3 Make the **Web active connections** Status row clickable and add the remote-IP dialog to both `data/index.html` and `data/user.html`, with shared/congruent styles in `data/css/all.css`, Russian labels, overlay/Escape/Close dismissal, live refresh while open, and empty state; verify clicking the row on both pages opens the same list and closing performs no settings write.
- [x] 1.4 Keep `/api/status` `webActiveConnections` unchanged and verify the Connections count still renders while the dialog request is in flight; record the manual verification in the change notes.
- [x] 1.5 Reduce simple-user tab button font size by 20% in `data/css/all.css` (`.user-console-toolbar .user-console-tabs .tab-btn`: `0.9375rem` → `0.75rem`; Atlas override `1.35rem` → `1.08rem`) and update the ratio comment; verify standard and Atlas simple-user tabs show the smaller size in browser devtools while operator tabs are unchanged.

## 2. Console/UART logging on C6, P4, and S3

- [x] 2.1 Make firmware `LOGGER` output flush each complete line to the active console stream on C6/P4/S3 (`src/Logger.cpp` and/or `include/idf_compat/Arduino.h`) so firmware lines appear with ESP-IDF logs; verify by building the C6 slave and checking a `LOGGER.info` line reaches the console path without waiting for buffer fill.
- [x] 2.2 Add/verify code-level port initialization using `SERIAL_CONSOLE_BAUD` (921600) for the IDF S3 host and P4 host entries (including P4 `Serial0`/UART0 path) and keep the C6 slave initialization; verify the constants/calls compile for `esp32-s3-host`, `esp32-p4-host`, and `esp32-c6-slave` and that `platformio.ini`/`sdkconfig*` are unmodified.
- [ ] 2.3 Confirm console paths match each board (C6 USB Serial/JTAG, S3 USB Serial/JTAG, P4 UART0 + secondary USB Serial/JTAG) and that no firmware log path is limited to the SPI tunnel; verify on hardware that C6 USB and UART monitor show firmware `[slave]` lines alongside IDF logs and P4/S3 show `[host]` logs.

## 3. Extender/Main shared-settings re-apply and reconnect hello

- [x] 3.1 Change `applyInterconnectVariable()` in `src/idf_host/HostInterconnectMain.cpp` to compare each incoming variable (`zigbeeChannel`, `checkAliveSec`, `permitJoinOnBootSec`, `timeZoneUtcOffsetMin`) with the current value and persist/apply only on change; verify duplicate exchanges produce no `Saving main settings...` log and no `requestPersist`/save side effect.
- [x] 3.2 Gate `s_zigbeeApplyPending`/`INTER_CHIP_HOST.resetSlaveSynchronous()` on an actual Zigbee channel change for both Main and Extender roles; verify a channel change still resets once and an identical channel push leaves the slave running without a sync reset.
- [x] 3.3 Stop repeated forced `just_booted` enqueueing during one Main-offline period in `HostInterconnectMain.cpp`/`RouterInterconnect.cpp` while preserving reconnect replay after Main returns; verify at most one reconnect hello is queued and Main still re-pushes variables once on recovery.
- [x] 3.4 Verify no interconnect wire/API enum, payload, AEAD, port, pairing, or queue protocol change was made; review diff of `RouterInterconnect.cpp` and confirm only host-side deduplication/change detection changed.

## 4. Processing-gated host MQTT receive LED

- [x] 4.1 Add counter-based `beginMqttReceive`/`endMqttReceive` (portMUX-protected) to `StatusRgb` and drive host LED1 from the active count; verify overlapping begin/end calls keep LED1 on until the last end and off immediately after.
- [x] 4.2 Replace the fixed `pulseMqttCommandReceived()` call in `MqttClient::onMessage()` with an RAII processing guard covering all return paths (including local-broker loopback through `HostMqttProduct`); verify an inbound MQTT packet turns LED1 on only during handler execution with no 0.1 s tail and LED2 publish behavior is unchanged.

## 5. Version, validation, and integration checks

- [x] 5.1 Keep `FIRMWARE_VERSION_HOST` build bumped to `S3-5.1.04`/`P4-5.1.04` and `FIRMWARE_VERSION_SLAVE` to `5.0.41` in `include/Defines.h`; verify versions are reported by the built host and slave after build.
- [x] 5.2 Build `esp32-s3-host`, `esp32-p4-host`, and `esp32-c6-slave` with PlatformIO (`pio run -e ...`, no upload) and verify all three images compile cleanly.
- [x] 5.3 Run `openspec validate fix-status-uart-extender-led --strict` (or equivalent validation) and verify the change artifacts pass validation.
- [x] 5.4 Match old UI connection usage: Status stops holding the devices WebSocket, wrapped HTTP responses send `Connection: close` like old AsyncWebServer, and stale WebSocket events cannot create duplicate sockets; verify S3/P4 builds and JS syntax.

## Workflow follow-up

- Hardware verification after explicit upload approval: C6 USB/UART firmware log visibility at 921600, P4/S3 console logs, S3 Extender/Main C6 slave staying up without periodic resets while Main re-pushes settings, Status web-connections dialog on operator and simple-user pages, simple-user tab font size in both themes, and host LED1 on/off timing during inbound MQTT processing.
- Sync the delta specs into main specs and archive this change once implementation and review complete.
