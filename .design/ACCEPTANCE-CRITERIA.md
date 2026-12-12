# Acceptance criteria — Mini-HA router console

A screen or flow is done only when every applicable item is evidenced. Mock
verification and hardware verification are labelled separately.

## Global

- [ ] Every route in `research/route-inventory.md` is migrated or explicitly deferred.
- [ ] No business capability was removed; API calls, permissions and validation unchanged.
- [ ] Operator (`index.html`) and simple-user (`user.html`) surfaces stay coherent.
- [ ] The app renders with no internet: fonts/icons/assets local (verified with CDN blocked).
- [ ] No console errors and no unhandled mock operations in the default journey.
- [ ] Axe: no critical/serious violations on primary screens; target 0 A/AA on new surfaces.
- [ ] Keyboard path completes the primary job; focus visible; overlays trap and return focus.
- [ ] 390 px, 768 px and 1440 px verified for every primary screen.
- [ ] Dense (98 devices) and content-stress (long Cyrillic, emoji, missing fields) do not break layout.
- [ ] Empty, loading, partial, error, forbidden and stale states are designed and reachable.
- [ ] Firmware image size delta is measured and justified.
- [ ] `dh mock:validate` passes; no mock string in `data/`, `src/` or the embed script.
- [ ] Scorecard mean ≥ 8.5, no dimension < 7, no open blocker.

## Journeys

| Journey | Pass condition |
|---|---|
| Sign in | invalid, blocked and server-error states explain the failure; intended destination preserved |
| Find an offline device | ≤ 2 actions from the shell; shows last seen and reason |
| Turn off all lights in a room | ≤ 2 actions on phone; command state is honest |
| Add a Zigbee device | pairing state survives navigation; name + room set once |
| Create/edit an automation | rule readable as a sentence; last run visible; validation inline |
| Manage a user | permission flags explained; last-admin protection; delete confirmed |
| Update firmware | progress and recovery visible; no false success |
| Guest view | no control affordances; no admin fetches; clear read-only state |
| Simple-user console | works on phone; connection loss explained; no operator-only chrome |

## Product-specific

- [ ] Device state distinguishes online / offline / stale / pending / failed.
- [ ] Battery, signal and bus devices are not presented with meaningless values.
- [ ] Every destructive action names the object and cascade.
- [ ] Navigation is grouped by user job, not by backend module.
- [ ] The design survives a 100-device install without horizontal scrolling.

## Evidence pack per screen

`reports/screens/<screen>.md` with: scenarios opened, screenshots (desktop +
mobile), axe result, keyboard notes, findings and their resolution. A default
populated screenshot is not evidence of completion.
