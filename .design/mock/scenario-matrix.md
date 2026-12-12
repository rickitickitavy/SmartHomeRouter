# Scenario matrix

33 scenarios, 9 categories. Ids are stable and usable as
`?__scenario=<id>`; all are registered in
`tools/local-preview/mock/scenarios.py`.

## Categories

| Category | Scenario ids | Purpose |
|---|---|---|
| default | `default` | full household, owner, dark |
| empty | `empty`, `first-run` | no data / no data + only owner |
| sparse | `sparse` | 3 devices, one console |
| dense | `dense` | 98 devices, 40-cell console, doubled rules |
| content | `content-stress` | long Cyrillic, emoji, missing fields, 0% battery, huge numbers |
| loading | `loading`, `loading-devices` | 2.5 s everywhere; devices only |
| errors | `error-server`, `error-partial`, `error-unauthorized`, `error-forbidden`, `error-not-found`, `error-rate-limit`, `error-network`, `error-timeout` | failure shapes |
| permissions | `role-owner`, `role-manager`, `role-member`, `role-viewer`, `role-technician`, `role-blocked`, `login`, `message-error` | every real role + auth states |
| domain | `domain-offline`, `domain-low-battery`, `domain-pairing`, `domain-updating`, `domain-no-consoles`, `domain-cover-mid`, `domain-command-pending`, `domain-command-failed` | product-specific lifecycles, intermediate cover positions and command feedback |

## Screen × state applicability

Legend: ● designed/important, ○ useful, — not meaningful.

| Screen | default | empty | sparse | dense | content | loading | errors | permissions | domain |
|---|---|---|---|---|---|---|---|---|---|
| Sign-in | — | — | — | — | — | ○ | ● | ● (blocked, error) | — |
| Status | ● | ● | ○ | ● | ○ | ● | ● | ● | ● (offline, updating) |
| Place | ● | ● | ● | ● | ● | ● | ● | ● | ● (offline, pairing) |
| Devices | ● | ● | ● | ● | ● | ● | ● | ● | ● (offline, battery, pairing) |
| Automation | ● | ● | ○ | ● | ● | ● | ● | ● (non-admin) | ● (never run) |
| Cameras | ● | ● | ○ | ○ | ○ | ● | ● | ● (per-camera) | ● (offline) |
| Scenes | ● | ● | ○ | ○ | ● | ● | ● | ● | ○ |
| Consoles | ● | ● | ○ | ● | ● | ● | ● | ● | ● (none assigned) |
| Security | ● | ○ | ○ | ○ | ● | ○ | ● | ● (forbidden, last admin) | — |
| Interconnection | ● | ○ | — | ○ | ○ | ○ | ● | ● (forbidden) | ● (pairing) |
| System | ● | ○ | ○ | ○ | ○ | ● | ● | ● | ● (update) |
| Account | ● | ● | ● | ● | ● | — | ● | ● | — |

## Rules

- A scenario must answer a design question; no combination exists purely to
  raise the count.
- Every screenshot records the scenario id in its filename.
- Scenario switching clears the session so roles cannot leak between captures.
- The dev panel is hidden by default (`__panel=0`), so screenshots contain no
  development controls.

## Verification

`node tools/design-harness/smoke.mjs` opens all 30 scenarios, walks all 12
sections, and records activation, console errors, API failures and page errors.
Last run: all scenarios loaded; 0 page errors. The only API errors were the
intentional 401/403/429/500 injections and the admin-only 403s caused by the
current UI (finding H3).
