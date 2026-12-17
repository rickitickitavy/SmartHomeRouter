# Tasks

## 1. Host boot ID and response header

- [x] 1.1 Add a host boot-ID helper that generates a fresh 16-byte random ID at startup before HTTP starts, formats it as a non-empty hex token, keeps it in RAM only, and is initialized on both S3 and P4 host paths; verify the same ID is returned for two requests in one boot and a different ID after a restart
- [x] 1.2 Emit `X-Router-Boot-Id` in the shared ESP-IDF response wrapper used by all registered routes, including static assets, `/api/*`, `/api/reboot`, `/update`, auth failures, and not-found/error responses (and the legacy Arduino WebConsole response path if built); verify with requests to `/`, `/api/version`, a `401` endpoint, and `/api/status` that every response carries the current boot ID
- [x] 1.3 Add the console helper that requests `GET /api/version` with `cache: "no-store"` and extracts `X-Router-Boot-Id`, treating missing/empty as unavailable; verify a signed-in page reads the same value the server returns and handles a missing header as null

## 2. Rebind fallback cancellation

- [x] 2.1 Track the active pairing-fallback target (IEEE + router id) in the host rebind path and add an authenticated cancel endpoint matching `/api/devices/rebind` permissions that is idempotent and stops only the target router (local `closeJoin` for `router_id` 0; peer-scoped `search_stop` to the owning Extender for non-zero ids); verify targeted stop, unauthorized rejection, and no-op behavior
- [x] 2.2 Add `RouterInterconnect` targeted `search_stop` helper using only the matching peer and ensure Extender closes its join window on receipt; verify another Extender and local search state are untouched
- [x] 2.3 Update `data/index.html` device edit dialog to track a rebind `pairingFallback`, call the cancel endpoint on Cancel/Escape/overlay dismissal when fallback was reported, and cancel immediately if the dialog closed while the rebind request was still in flight; verify cancel stops an Extender search, no request is sent for immediate success/failure, and the device record remains

## 3. Status Interconnection packet counters

- [x] 3.1 Track Extender runtime Main-peer packets sent/received (`mainPacketsOut`/`mainPacketsIn`) on successful outgoing/accepted incoming universal exchanges, keep them out of persistence/export, and report them as `extenderPacketsTx`/`extenderPacketsRx` (plus legacy aliases) in both host status builders for Extender role while keeping Main aggregation unchanged; verify `/api/status` values on Main and Extender
- [x] 3.2 Leave the Interconnection status widget exactly as it was (queue, router rows, online dot/version only; no per-router packet text) on both `data/index.html` and `data/user.html`; verify Status Network renders the Extender sent/received totals on both pages for the same payload

## 4. History retention up to 60 days

- [x] 4.1 Raise the history days maximum to 60 in the firmware macro and native history test fixture, update the Internal DB input `max` to 60, and ensure all save/restore/API clamp paths use the new maximum; verify 60 saves and 61 clamps to 60, with defaults unchanged
- [x] 4.2 Extend native history tests to verify a 45-day-old page survives with a 60-day setting and a >60-day-old page is purged; run the native history test target and verify it passes

## 5. Maintenance reboot wait dialog and boot-ID-based waits

- [x] 5.1 Add the Maintenance reboot wait dialog (countdown, status, success/error, Close) shown after the second Maintenance confirm on both Main and Extender roles, with probing starting 5 seconds after the wait begins and a 120-second deadline; keep Update card inline; verify old boot ID responses keep the dialog waiting, a new ID settles success, timeout shows error, and the connection overlay stays suppressed during the wait
- [x] 5.2 Capture the baseline boot ID before `POST /api/reboot` and before starting a firmware upload (abort with an error if unavailable), start probing 5 seconds after the wait begins, allow up to 120 seconds, and poll using the new boot ID rule so old/missing IDs do not settle either wait; verify Maintenance reboot and firmware-update reboot waits both ignore pre-reset responses and succeed only on a different valid `X-Router-Boot-Id`

## 6. Short-disconnect grace, inline icon, and action queue

- [x] 6.1 On `data/user.html` only, change the connection-overlay timing to a 5-second active-page threshold, resetting the timer when the page becomes visible and clearing it/hiding overlays while hidden; keep `data/index.html` operator behavior unchanged; verify tab switches do not flash the simple-user modal, hidden-tab outage gets a fresh 5-second active grace, and operator modal behavior is unchanged
- [x] 6.2 Add the animated reconnect icon overlay on the simple-user full-screen button for active-page outages shorter than 5 seconds, hide it on reconnect or escalation to the modal, and leave the operator page untouched; verify short outage shows the icon without blocking clicks, <5s restore hides it, and >5s shows the modal
- [x] 6.3 Implement bounded in-memory coalesced desired-state control intents on `data/user.html` (device/covering/group commands and assigned automation/console actions), latest-per-target wins, optimistic UI where supported, sequential flush on reconnect with network-pause and HTTP-response removal, cleared on sign-out/reload; verify repeated ON/OFF taps send only the final state, queued controls replay after reconnect, unrelated GET/theme/auth/upload requests are not queued, and overflow is handled

## 7. Integration, version, and hardware verification

- [x] 7.1 Bump `FIRMWARE_VERSION_HOST` build by 1 for apply (propose seeded `S3-5.1.07` / `P4-5.1.07`; corrections brought build to `S3-5.1.10` / `P4-5.1.10`), leave `FIRMWARE_VERSION_SLAVE` unchanged, build both host environments and run syntax checks on both console pages; verify builds succeed and versions report the expected strings
- [ ] 7.2 After explicit approval to flash, verify on hardware: cancel stops Extender rebind search; Status Interconnection shows per-router packet counts; Internal DB accepts 60 days; Maintenance reboot dialog waits through the pre-reset answer and settles only after new boot ID; short disconnect hides modal and replays queued action; long active outage shows modal

## Workflow follow-up

- Sync the delta specs into `openspec/specs/` and archive the change after implementation and hardware verification pass.
- No `slave-spi-ota`, `firmware-update-process`, or `smtp-send` source paths are edited; keep `FirmwareOta.cpp`/`FirmwareOta.h` and joined ZIP files untouched.
