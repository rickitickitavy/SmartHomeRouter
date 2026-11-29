# Design

## Context

See proposal.md for motivation. Arduino/master already has `reportableData` save code in `WebConsole::handleDevicesPost`, history Gaussian in `data/index.html` / `data/user.html` with edge scale `2/3`, and PicoMQTT/PubSubClient buffers defaulting to 1024. `feature/migrate-host-slave-esp-idf` already landed the target behaviors (reportable reopen, Gaussian `1/10`, MQTT packet cap near 384).

## Goals / Non-Goals

**Goals:**
- Restore correct MQTT Zigbee-protocol `reportableData` save→reopen on Arduino host.
- Match history Gaussian edge weights to ±1/10 on both console pages.
- Cap onboard broker and host MQTT client message buffers at 384 bytes to cut per-connection RAM under load.

**Non-Goals:**
- Porting IDF interconnect inject/httpd socket work.
- Changing MQTT topic/auth semantics or max client count.
- Slave firmware changes.

## Decisions

1. **Reportable fix targets Arduino round-trip, not IDF `HostProductCrud`**
   - IDF commit `9dee508` fixed a missing IDF POST path. Arduino already parses `reportableData`, so implementation starts by reproducing the empty-table reopen on master and fixing the actual drop point (POST body key/slice, `upsert` wipe, list JSON omit, or dialog reload when `zigbeeProtocol` is on).
   - Alternative considered: blindly copy IDF CRUD into Arduino — rejected; wrong stack.

2. **Gaussian edge scale is a one-line UI constant on both pages**
   - Change `(2 / 3)` → `(1 / 10)` in `historySmoothSeriesGaussian` in `data/index.html` and `data/user.html` (same as `2b1dade`).
   - Alternative considered: make edge scale a Hardware setting — rejected; operator asked for fixed 1/10.

3. **384-byte product packet ceiling for Arduino MQTT**
   - Define `MQTT_PACKET_MAX_BYTES 384` (or reuse an existing Defines name) and set:
     - `PICOMQTT_MAX_MESSAGE_SIZE` to 384 via build flag / project define before PicoMQTT headers
     - `MqttClient` `setBufferSize(384)` (today 1024)
   - Oversize inbound publishes are rejected/dropped by PicoMQTT when over max message size.
   - Alternative considered: keep 1024 and only tune lwIP TCP — rejected; static MQTT reserves dominate and product packets are ≤384.
   - Note: IDF used 386; this Arduino change uses the operator-stated **384**.

4. **Sync operator and simple-user for Gaussian only**
   - Reportable editor lives on operator `index.html`; Gaussian must stay synchronized on `user.html`.

## Risks / Trade-offs

- [Risk] A publish >384 bytes that previously worked will fail → Mitigation: product payloads are already short; document the hard cap in Status/logs if easy.
- [Risk] Reportable bug is UI-only while store is fine → Mitigation: verify `GET /api/devices` JSON before changing store code; fix only the failing layer.
- [Risk] PicoMQTT define not applied to all host envs → Mitigation: set define in shared host build flags / `Defines.h` path used by every Arduino host env.

## Migration Plan

- Flash Arduino host with bumped `FIRMWARE_VERSION_HOST` build.
- No settings migration: existing `reportableData` rows and MQTT settings stay as stored.
- Rollback: previous firmware build; no schema wipe required.
