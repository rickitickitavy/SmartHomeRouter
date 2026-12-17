# router-boot-id Specification

## Purpose

Identifies each running host boot with a random temporary ID returned on every HTTP response so the console can prove that a reboot or firmware-update restart actually happened before reporting success.

## Requirements

### Requirement: Host generates a random boot ID once per boot
Each host boot (ESP32-S3 and ESP32-P4) SHALL generate one random temporary boot ID before the HTTP server begins answering requests. The ID SHALL NOT be persisted or reused across restarts: every host restart, including a software reboot and a firmware-update restart, SHALL produce a new ID.

#### Scenario: New ID after reboot
- **WHEN** the host restarts and starts serving HTTP again
- **THEN** its boot ID differs from the ID it reported before the restart

#### Scenario: Same ID within one boot
- **WHEN** two requests are served during the same host boot
- **THEN** both responses carry the same boot ID

#### Scenario: Not persisted across power cycle
- **WHEN** the host boots again after a power cycle
- **THEN** the boot ID is freshly generated and is not read from stored settings or historical data

### Requirement: Every HTTP response carries the boot ID header
Every host HTTP response SHALL include the current boot ID in a response header named `X-Router-Boot-Id`, with the value as a non-empty hexadecimal token. This applies to static console assets, `/api/*` JSON and text responses, reboot and firmware-update responses, login/authentication responses, and error responses including `401`/`403`/`404`.

#### Scenario: Console page response
- **WHEN** a browser requests `/` or `/user.html`
- **THEN** the response includes `X-Router-Boot-Id` with the current boot ID

#### Scenario: API response
- **WHEN** the console requests `/api/version` or `/api/status`
- **THEN** the response includes `X-Router-Boot-Id` with the current boot ID

#### Scenario: Error response still carries header
- **WHEN** an unauthenticated or invalid request receives a `401`, `403`, or `404` response
- **THEN** that response still includes `X-Router-Boot-Id`

#### Scenario: Reboot response carries pre-reset ID
- **WHEN** the operator posts `/api/reboot` and the host accepts the request
- **THEN** that response carries the boot ID of the boot that accepted the request

### Requirement: Console captures the pre-reset boot ID before triggering a reboot or update
Before submitting a Maintenance reboot confirmation or starting a firmware update, the operator console SHALL request the current boot ID from the router (reading `X-Router-Boot-Id`) and retain it as the baseline for that operation. The console SHALL NOT require the reboot wait to guess whether a response belongs to the old boot from timing alone.

#### Scenario: Maintenance reboot baseline captured
- **WHEN** the admin confirms the second Maintenance reboot confirmation
- **THEN** the console has requested and stored the router’s current boot ID before `POST /api/reboot` is sent

#### Scenario: Update baseline captured
- **WHEN** the operator starts a firmware update from System → Update
- **THEN** the console has requested and stored the router’s current boot ID before the firmware upload begins

#### Scenario: Baseline unavailable blocks the action
- **WHEN** the router does not provide a usable `X-Router-Boot-Id` header when the console requests the baseline
- **THEN** the console does not start the reboot or firmware update and reports an error instead

### Requirement: Reboot wait succeeds only after observing a new boot ID
After a Maintenance reboot or a firmware restart, the reboot wait SHALL start probing the router 5 seconds after the wait begins and allow up to 120 seconds. A response SHALL count as proof of reboot ONLY when it carries a non-empty `X-Router-Boot-Id` different from the captured baseline. Responses with the baseline ID, a missing header, or a network failure SHALL keep the wait active until a new ID is observed or the 120-second deadline expires.

#### Scenario: Old ID during internal save does not settle wait
- **WHEN** the host still answers HTTP with the baseline boot ID while saving its internal database before resetting
- **THEN** the console keeps waiting and does not report success

#### Scenario: New ID proves reboot
- **WHEN** a polling response arrives with a valid `X-Router-Boot-Id` different from the baseline
- **THEN** the reboot wait settles as successful ready

#### Scenario: No new ID before deadline
- **WHEN** the wait deadline expires without any response carrying a different valid boot ID
- **THEN** the reboot wait reports a timeout error

#### Scenario: New ID detection does not require a signed-in response
- **WHEN** the freshly rebooted router answers the polling request with a `401` or login-page response carrying a new `X-Router-Boot-Id`
- **THEN** the wait still detects the new boot and succeeds
