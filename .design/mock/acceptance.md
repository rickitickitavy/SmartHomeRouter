# Mock acceptance — results

Run 2026-12-12 against `tools/local-preview/serve_mock.py` (scenario default,
seed 42). Machine report: `../reports/mock-acceptance.json`.

| # | Check | Result |
|---|---|---|
| 1 | Mock server answers | PASS |
| 2 | API coverage complete (97/97) | PASS |
| 3 | Unknown operations fail closed (501) | PASS |
| 4 | Scenario `empty` serves 0 devices | PASS |
| 5 | Scenario `dense` serves 98 devices | PASS |
| 6 | Scenario `sparse` serves 3 devices | PASS |
| 7 | Default dataset populated (34 devices) | PASS |
| 8 | Device command mutates the shared dataset | PASS |
| 9 | Reset restores the deterministic dataset | PASS |
| 10 | Wrong password refused (401) | PASS |
| 11 | Blocked account refused (403) | PASS |
| 12 | Scenario panel hidden by default | PASS |
| 13 | Scenario panel opens with `?__panel=1` | PASS |
| 14 | Scenario explorer lists all 30 scenarios | PASS |
| 15 | Screenshots deterministic for a fixed scenario | PASS (sha256 match) |
| 16 | No unexpected external hosts | PASS (only the known MDI CDN, which is a product finding) |

## Additional evidence

- 29/30 scenarios opened; 12/12 sections activated; 0 page errors.
- 21 states captured at 1440×900 and 21 at 390×844; 0 console errors on default.
- Every route in `research/route-inventory.md` is reachable.
- `dh mock:validate` passes all isolation checks.
- See `production-isolation.md` for the boundary proof.

## Production build and tests

Not executable in this environment: PlatformIO / the ESP-IDF toolchain is not
installed. Mitigation: `git diff -- data src include platformio.ini sdkconfig.defaults scripts`
is empty, so production sources, UI assets and build configuration are
byte-identical to the pre-harness state. This preserves build behaviour but is
not a substitute for running the build; it remains unverified.

## What remains unverified

- Real firmware behaviour, radio timing, ONVIF/MQTT/SMTP/NTP, SD persistence.
- Inferred response shapes listed in `contract-assumptions.md`.
- Visual camera streams (synthetic still only).
