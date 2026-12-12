# Mock coverage

Generated 2026-12-12 from the running server (`/__mock/coverage`) and
`contract.py`.

| Metric | Value |
|---|---|
| Declared API operations | 97 |
| Implemented handlers | 97 |
| Coverage | 100% |
| Unhandled operations during baseline | 0 |
| WebSocket channels | 3 (`devices`, `consoles`, `interconnect`) |
| Operator sections reachable | 12 / 12 |
| Simple-user page reachable | yes (non-admin; admin redirects to `/`) |
| Scenarios opened | 30 / 30 |
| States captured at 1440 and 390 | 21 + 21 |
| Console errors in baseline (default) | 0 |
| Page errors in baseline (default) | 0 |
| Page errors across scenarios | 0 |

Full operation table: `api-inventory.md`. Session rules: `authentication.md`.
Inferred shapes: `contract-assumptions.md`. Isolation: `production-isolation.md`.

## Screens and data

| Screen | Operations exercised | States verified |
|---|---|---|
| Sign-in | `auth/login`, `auth/me` | idle, invalid, blocked, server 500 |
| Status | `status`, `version`, `history` | populated, empty, dense, slow, error |
| Place | `consoles/mine`, `devices`, `ws/devices` | populated, empty, dense, long content, roles |
| Devices | `devices`, `device-types`, `devices/*`, `ws/devices` | populated, empty, dense, offline, low battery, pairing, forbidden |
| Automation | `automations*` | populated, empty, inactive, long, forbidden |
| Cameras | `cameras*`, media | populated, offline/disabled, empty, discover |
| Scenes | `scenes*` | populated, empty, long, bake |
| Consoles | `consoles*` | populated, empty, roles |
| Security | `users*` | populated, blocked, last-admin, forbidden |
| Interconnection | `interconnect*`, `ws/interconnect` | standalone, peers, roles |
| System | `log`, `update/status`, `hardware`, `datetime`, `settings/*`, `full-backup`, `reboot` | idle, update, backup, forbidden |
| Account | `theme`, `auth/logout` | dark, light |

## Mutations exercised

Device command (state/brightness/position), device create/delete/configure,
console create/update/delete, automation create/update/active/delete,
scene create/update/delete/bake, camera create/update/test/discover, user
create/update/delete, settings save, theme, persist, backup, update staging,
interconnect and slave-pause. Mutations update the shared dataset and are
visible across screens; `POST /__mock/reset` restores the seed.

## Unsupported / approximated integrations

| Item | Status | Reason |
|---|---|---|
| Firmware flash | acknowledged, no write | never flash from a mock; status object only |
| RTSP / ONVIF streams | synthetic PNG snapshot | no cameras in development |
| MQTT broker / SMTP / NTP | no traffic | mocked at the HTTP boundary |
| Zigbee radio / pairing | simulated discovered list | no radio without hardware |
| SD card / LittleFS | status values only | firmware persistence not exercised |
| Real device latency | configurable delay/faults | timing on hardware unverified |

## Known limitations

- The mock enforces permissions strictly; the current UI eagerly fetches some
  admin-only endpoints, which surfaces as 403 console errors. That is a product
  finding, not a mock gap (see UX audit H3).
- Some inferred response shapes (configure attributes, camera discovery, scene
  zones) are plausible rather than firmware-verified.
- `POST /api/automations/active` is implemented because the UI calls it; the
  firmware handler is registered under the automations table, and the exact
  method mapping should be confirmed on hardware.
- Camera media is a generated image, so visual camera UI can be evaluated but
  stream behaviour cannot.

## Evidence

- `.design/reports/baseline-*.json` — per-state screenshots, axe, console.
- `.design/reports/scenario-smoke.json` — 30 scenarios × 12 sections.
- `.design/mock/production-isolation.md` — isolation checks.
