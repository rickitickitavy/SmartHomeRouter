# Design

## Context

See `proposal.md` — Why. Relevant code facts found while inspecting this tree:

- **Web connections.** `HostHttpServer.cpp` counts active httpd client sockets with
  `httpd_get_client_list()` and post-handshake WebSocket route tables (`s_deviceWsFds`,
  `s_consoleWsFds`, `s_interconnectWsFds`). Status only receives the count as
  `webActiveConnections` from `HostProductApi.cpp`/`main.cpp`. No peer address is
  exposed to the UI today.
- **Console logging.** `include/Defines.h` already defines
  `SERIAL_CONSOLE_BAUD 921600`, and `src/idf_slave/SlaveRuntime.cpp` calls
  `Serial.begin(SERIAL_CONSOLE_BAUD)`. On the IDF build, however,
  `include/idf_compat/Arduino.h` implements `HardwareSerial::begin()` as a no-op and
  writes through `fwrite(..., stdout)` / `putchar` without an explicit flush after each
  `Logger` line. `src/idf_host/app_main.cpp` (the actual S3/P4 entry point) does not call
  `Serial.begin`/`Serial0.begin`; the Arduino reference `src/main.cpp` does. C6 uses
  `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`, P4 uses primary UART0 plus secondary USB
  Serial/JTAG, and S3 uses USB Serial/JTAG. `platformio.ini` `monitor_speed` and
  sdkconfig console baud values are build configs and must not be edited for this task.
- **Slave reset loop (Extender/Main).** In `src/idf_host/HostInterconnectMain.cpp`,
  `applyInterconnectVariable()` writes and calls `saveMain(false)` unconditionally for
  every received `zigbeeChannel`, `permitJoinOnBootSec`, and `timeZoneUtcOffsetMin`,
  and sets `s_zigbeeApplyPending = true` for every `zigbeeChannel` even if unchanged.
  `hostInterconnectMainPumpPending()` then calls
  `INTER_CHIP_HOST.resetSlaveSynchronous()`, which logs
  `Slave reset released (sync), waiting SLAVE_READY` (the line in the captured log).
  While an Extender thinks Main is offline, the same pump calls
  `s_router->maybeSendJustBooted(true)` every `INTERCONNECT_MAIN_RECONNECT_PUSH_MS`
  (3 s); `RouterInterconnect::pumpQueue()` holds outbound exchanges while Main is
  offline, so repeated forced hellos can queue up. When Main is reachable again, each
  queued `just_booted` causes `onJustBootedFromPeer()` on Main to call
  `pushVariablesToPeer()`, which re-sends all four `variable` exchanges; each received
  `zigbeeChannel` unconditionally sets the pending reset flag again. The exchange wire
  format and protocol do not need to change.
- **Simple-user tabs.** Both pages share `.tab-btn` (`0.9375rem` standard, `1.35rem` for simple-user Atlas override at `data/css/all.css:2139`). The simple-user tab selector is scoped under `.user-console-toolbar .user-console-tabs`, so decreasing only that selector changes simple-user tabs without touching operator tabs.
- **Connection usage.** The old Arduino UI used AsyncWebServer, whose basic responses send `Connection: close`, and on Status it kept only the consoles WebSocket (devices live opened only on Devices/Place). Current ESP-IDF httpd kept idle HTTP keep-alive sessions open and the modern UI also held a devices socket on Status; restore the old behavior plus stale-socket guards.
- **MQTT LED.** `MqttClient::onMessage()` is the single inbound processing entry for
  remote MQTT client messages; `HostMqttProduct.cpp` routes local-broker loopback
  messages through the same function. It currently calls
  `STATUS_RGB.pulseMqttCommandReceived()` which starts a fixed 100 ms LED1 pulse
  (`kPulseMs` in `StatusRgb.h`). Host `StatusRgb` already uses an in-flight counter
  pattern for LED3 web activity (`beginWebRequest`/`endWebRequest`).

## Goals / Non-Goals

**Goals:**

- Operator/simple-user Status can inspect current web clients by remote IP and route.
- Firmware logs appear on the active C6/P4/S3 console with line-speed port init at
  921600 in code.
- Repeated Main settings pushes and extender reconnect hellos are idempotent and never
  cause an unchanged local slave reset.
- Host LED1 is gated by actual inbound MQTT processing windows.

**Non-Goals:**

- Changing interconnect wire protocol, message types, AEAD framing, ports, pairing
  sequence, or queue algorithms beyond stopping duplicate reconnect hellos.
- Changing `platformio.ini` `monitor_speed`, `upload_speed`, or any `sdkconfig*`
  console-baud setting.
- Changing slave LED pulse semantics for Zigbee traffic or any existing LED mapping.
- Adding persisted settings or changing global settings export/restore.
- Fixing unrelated UI issues or touching the separate in-progress
  `add-host-crash-forensics` change.

## Decisions

1. **Web connection detail API is a separate authenticated GET endpoint.**
   Add `GET /api/web-connections` (session-protected like `/api/status`) returning an
   additive JSON object:
   `{"connections":[{"ip":"192.168.4.20","port":54321,"kind":"websocket","route":"/ws/consoles"}]}`.
   `kind` is `http` or `websocket`; `route` is the normalized route path when known
   (`/ws/devices`, `/ws/consoles`, `/ws/interconnect`, or `/`/other for plain HTTP).
   Server implementation enumerates `httpd_get_client_list()`, resolves each socket's
   peer address/port from lwIP (falling back to the tracked route tables where a
   handshake fd is classified), excludes the connection serving this request itself
   (`httpd_req_to_sockfd`), and returns a deterministic list.
   *Alternative considered:* embedding the list in `/api/status`. Rejected because
   Status polls every 2 s and a detail array would add payload to every poll for both
   consoles even when the dialog is closed. The existing `webActiveConnections` count
   remains in `/api/status` unchanged.

2. **Both consoles use one dialog behavior, sharing markup/styles where practical.**
   Make the Status row a button-like interactive row (click anywhere on label/value,
   keyboard activation supported) that opens a modal. The dialog fetches
   `/api/web-connections` on open and refreshes on a timer while open; closing (Close,
   Escape, overlay pointer-down) stops the timer. Both `data/index.html` and
   `data/user.html` get the exact same row behavior and labels, with shared styles in
   `data/css/all.css`, following existing overlay dismissal conventions and the
   project rule that operator and simple-user console behavior stay in sync.

3. **Console logging uses the same output sink as IDF logs, plus explicit per-line flush.**
   Keep `LOGGER` writing to the console stream, but guarantee each formatted line is
   flushed before returning (e.g., `fflush(stdout)` after the newline, or a small
   `consoleWriteLine` helper used by all roles). Make `HardwareSerial::begin(baud)`
   initialize/configure the actual UART console baud when a UART console is active,
   respecting `SERIAL_CONSOLE_BAUD` (921600). Add explicit port initialization in the
   IDF host entry for S3 (`Serial.begin(SERIAL_CONSOLE_BAUD)`) and P4
   (`Serial.begin` and `Serial0.begin` for the CH343/UART0 console path), while the C6
   slave keeps its `Serial.begin(SERIAL_CONSOLE_BAUD)` call. USB Serial/JTAG ports have
   no baud setting, so the call is harmless there; the requirement is satisfied by the
   code-level port initialization constant remaining 921600 everywhere. No build config
   files are edited.
   *Alternative considered:* raising `CONFIG_ESP_CONSOLE_UART_BAUDRATE`/`monitor_speed`.
   Rejected by project rule; the human asked for port initialization in code.

4. **Idempotent shared settings apply in `HostInterconnectMain.cpp`.**
   For each variable, parse/clamp the incoming value, compare against the current
   persisted value, and only assign + `saveMain(false)`/`requestPersist()` when it
   differs. Only set `s_zigbeeApplyPending = true` when the effective Zigbee channel
   actually changes. This applies regardless of Main/Extender role. Pairing-time
   channel assignment still applies when it differs. The existing `variable` exchange
   payload and handler contract are untouched.

5. **Bound reconnect hello to one queued replay per offline period.**
   Track whether a forced reconnect `just_booted` has already been queued while Main is
   offline (in `RouterInterconnect` and/or the host pump). The 3 s pump tick must not
   enqueue another forced hello until Main returns online and the queued hello has been
   sent/cleared. Preserve the existing behavior that the queued hello drains after Main
   is reachable, causing Main to re-push shared settings; this is what allows Main to
   reconfigure an Extender that missed a push. No exchange type/payload changes.

6. **Simple-user tab font is scaled by 20% only for the simple-user selector.**
   Change the simple-user `.user-console-toolbar .user-console-tabs .tab-btn` font-size from `0.9375rem` to `0.75rem` and the simple-user Atlas override from `1.35rem` to `1.08rem` (20% smaller), updating the comment that describes the Atlas ratio. Keep `.tab-btn` base/operator rules unchanged.

7. **Processing-gated host MQTT-receive LED.**
   Add a counter-based hold in `StatusRgb` for inbound MQTT processing
   (`beginMqttReceive`/`endMqttReceive` or equivalent), protected by a portMUX like
   `webRequestCount`, and drive host LED1 from `mqttReceiveCount > 0` in `apply()`.
   Wrap the complete `MqttClient::onMessage()` processing with an RAII guard so every
   return path ends the hold, replacing the fixed `pulseMqttCommandReceived()` tail on
   the host. Because both remote MQTT callbacks and local-broker loopback pass through
   `onMessage()`, both use the same processing LED. LED2 state-publish pulses and all
   other LED meanings remain unchanged.

## Risks / Trade-offs

- **[Web connection list may change between fetch and render]** → The dialog refreshes
  while open and shows a timestamp/empty state; stale/closed rows disappear on the next
  refresh. Peer enumeration must tolerate sockets closing mid-scan without panicking.
- **[Peer address lookup differs by chip/lwIP]** → Resolve through the socket endpoint
  API where available and fall back to the existing tcp PCB lookup pattern already used
  in the host status code; omit unresolved entries or mark IP unavailable rather than
  failing the whole request.
- **[Flushing every log line adds USB/UART I/O latency]** → Firmware log volume is
  modest; flush once per complete line, not per byte, and keep the existing yield
  behavior for USB-Serial-JTAG.
- **[Change detection could skip a legitimate re-apply if RAM value differs from stored
  EEPROM value]** → Compare against the current effective settings value and persist
  only changes; a genuine channel change still sets the pending slave reset and updates
  the persisted settings.
- **[Concurrent MQTT packet processing]** → Use a protected counter rather than a
  boolean so overlapping callbacks keep LED1 ON until all handlers finish.
- **[Hardware-only verification]** → C6 USB/UART visibility, P4/S3 console output, S3
  Extender slave reset loop, and LED timing need lab confirmation after builds; keep
  them as explicit verification tasks.

## Migration Plan

- Build S3 host, P4 host, and C6 slave with the bumped versions
  (`S3-5.1.04`/`P4-5.1.04`, slave `5.0.41`).
- Flash host/slave; no persisted data migration or protocol change is needed. Old
  Extenders/Main remain wire-compatible.
- Rollback: previous firmware images pair and exchange normally; no settings or API
  fields are removed (the new web-connections route is additive).
