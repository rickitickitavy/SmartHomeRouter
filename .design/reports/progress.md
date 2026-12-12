# Progress

| Phase | Status | Evidence | Notes |
|---|---|---|---|
| 0 Bootstrap | done | shared harness, 15 skills, 6 pinned sources, Playwright/axe verified, native vision probed | `TOOLING.md`, `VERSION.json` |
| 1 Static discovery | done | 12 sections, 35 dialogs, 97 API ops, 5 breakpoints, CDN dependency | `research/route-inventory.md`, `screen-inventory.md` |
| 2 Mock infrastructure | done | 97/97 ops, 30 scenarios, stateful mutations, auth, diagnostics, isolation | `mock/*`, `reports/mock-acceptance.json` (16/16) |
| 3 Runtime baseline | done | 21 states × 1440 + 21 × 390 + 6 dialog states, 0 page errors, axe 31/53 | `screenshots/before/*`, `screenshots/before/dialogs/`, `reports/baseline-*.json` |
| 4 UX audit | done | blockers B1–B2, highs H1–H7, baseline mean 3.9 | `research/ux-audit.md` |
| 5 UX architecture | done (proposal) | IA invariants, navigation and shell specs | `specs/navigation.md`, `specs/app-shell.md` |
| 6 Design research | done | 13 public references, observed/inferred labelled | `research/competitors.md`, `references.json` |
| 7 Design concepts | done, **Atlas approved** | 3 concepts refined twice, 5 screens each, 5 viewports, shared foundation, components, gallery, comparison, 116 captures, 34 axe checks / 0 violations. Owner selected Atlas. | `prototypes/{hearth,atlas,daylight}`, `screenshots/round3*`, `shared/*`, `reviews/round3-*`, `reports/round3-gate-package.md` |
| 8 Design system | done | Atlas production tokens, shell, register, mobile and form layer; local MDI subset; no external CDN | `data/css/all.css`, `reports/production-migration.md` |
| 9 Implementation | done, mock-verified | Atlas operator + simple-user migration; RU/EN switcher and runtime; host 5.0.137; 24 captures, 21 axe checks / 0 violations, mock 16/16 | `data/index.html`, `data/user.html`, `data/css/all.css`, `include/Defines.h`, `reports/production-*.json` |
| 10 Feedback loop / final QA | **validated** | 33 scenarios × 13 sections 0 failures; 33 axe checks 0; 23/23 regression; role routing, modals and simple-user matrix validated; only documented engine-preservation and hardware limits remain | `reports/final-qa.md`, `scenario-sweep-final.json`, `screenshots/final/light/` and `screenshots/final/dark/` |
| 11 Final audit | not started | — | — |

## Current gate

**Implementation verification.** Atlas was approved and implemented in the
production operator and simple-user pages. RU/EN switching, the Atlas shell,
overview, registers and responsive layouts are mock-verified.

- Host firmware: **5.0.137** (S3/P4); slave/RF unchanged at 5.0.40.
- Production UI/files changed intentionally; no development concepts are linked.
- No firmware build or hardware test was performed.
- Review: `reports/production-migration.md` and `reports/screens/*`.

## Verification ledger

| Claim | Verified? | Evidence |
|---|---|---|
| App runs with no real backend | yes | mock acceptance 16/16 (`reports/mock-acceptance.json`); 30 scenarios |
| Every operator section opens | yes | 21 desktop + 21 mobile captures, 12/12 sections |
| Mobile is broken in the current UI | yes | `before/mobile/default__devices.png` |
| Offline icon dependency is real | yes | DOM probe: `::before` content disappears offline |
| Bootstrap 500 is silent | yes | `before/errors/error-server__bootstrap.png`, `#loginError[hidden]` |
| Roles receive 403s | yes | scenario smoke, `before/member/` |
| Prototypes use identical data | yes | same mock API + scenario + seed |
| Prototypes have no axe A/AA violations | yes | `reports/concept-capture.json` (0 across 27 captures) |
| Vision reviewed concepts | yes | native vision reviewed the default captures and spot-checked dense/stress |
| Production build | **not verified** | PlatformIO toolchain absent; firmware host version bumped but never compiled |
| Production implementation | yes (mock) | Atlas shell + RU/EN; 24 captures, 21 axe checks 0 violations, 0 page JS errors (login 401s expected) |
| Production API/permission preservation | yes (review + smoke) | endpoints/payloads unchanged; palette filters by existing hidden nav; device/user dialogs and commands exercised |
| Production inputs changed | **yes, intentional** | `data/index.html`, `data/user.html`, `data/css/all.css`, `include/Defines.h`; no platformio/sdkconfig edits |
| Dialog baseline | yes | 6 states in `screenshots/before/dialogs/`, `reports/baseline-dialogs.json` |
| Hardware behaviour | **no** | no board available; all runtime evidence is mock-verified |
| Dense scenario for concepts | yes | `screenshots/concepts-dense/`, 0 axe, 0 page errors |
| Empty/error screens in concepts | **no** | not designed yet; phase 8 requirement |

## Next action

Review the Atlas production implementation and the RU/EN behaviour. Remaining
verification is a firmware build/flash and hardware pass; language-profile
persistence would need a separate API decision.
