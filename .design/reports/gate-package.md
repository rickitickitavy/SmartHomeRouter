> **Superseded by `gate-package-round2.md`.** This is the rejected first-round package, kept as history.

# Design concept approval — gate package

Date: 2026-12-12 · Project: Mini-HA router console · Phase 7

## What is ready

- A reusable Design & UX Harness (shared skills, CLI, policies, browser tooling).
- A development-only mock environment: 97/97 API operations, 30 scenarios,
  stateful mutations, synthetic auth, diagnostics, production isolation.
- A baseline of the current console: 21 states × 1440 and 390, axe and console
  reports, 0 page errors.
- A UX audit with 2 blockers and 7 high-severity findings.
- Three structurally different design directions, each with a working prototype
  of three screens, captured at three viewports with 0 axe A/AA violations.
- A scorecard and an explicit recommendation.

## Artifacts

| Artifact | Path |
|---|---|
| Harness CLI | `~/Documents/deepseek-harness/design-harness/bin/dh` |
| Project artifacts | `.design/` |
| Mock server | `tools/local-preview/serve_mock.py` |
| Browser tooling | `tools/design-harness/` |
| Baseline screenshots | `.design/screenshots/before/` |
| Concept screenshots | `.design/screenshots/concepts/` |
| Contact sheet | `.design/reviews/concept-overview.png` |
| Challenge sheet | `.design/reviews/concept-challenge-overview.png` |
| Dialog baseline | `.design/screenshots/before/dialogs/` |
| Production inputs | `.design/reports/production-inputs.json` |
| Scorecard | `.design/reviews/concept-scorecard.md` |
| Visual critique | `.design/reviews/visual-critique.md` |
| Audit | `.design/research/ux-audit.md` |
| Mock evidence | `.design/mock/acceptance.md`, `.design/reports/mock-acceptance.json` |
| Isolation | `.design/mock/production-isolation.md` |
| Progress | `.design/reports/progress.md` |

## Coverage

| Metric | Value |
|---|---|
| API operations | 97 / 97 (100%) |
| Scenarios | 30 |
| Operator sections reachable | 12 / 12 |
| Simple-user page | reachable for non-admin |
| Baseline states | 21 × 1440, 21 × 390, tablet spot-check, 6 dialog states |
| Concept captures | 39 (27 default + 12 dense/content-stress) |
| Challenge evaluation | dense 98 devices + content stress, 0 axe, 0 page errors |
| Concept axe violations | 0 |
| Page errors | 0 |
| Mock acceptance | 16 / 16 |

## Recommendation

**A — Instrument** as the design language and IA, with **B's live plan** as a
secondary House view and **C's event tape/inspector** in System. Choose A alone
if a single direction must proceed unchanged.

## Launch

```bash
cd /Users/dmitrijizgagin/Documents/deepseek-harness/default-workspace/SmartHomeRouter
~/Documents/deepseek-harness/design-harness/bin/dh dev:mock
# open http://127.0.0.1:8787/
# explorer http://127.0.0.1:8787/__design/scenarios.html
# prototypes /__proto/direction-a|b|c/index.html?screen=home
```

## Decision requested

Approve A, B, C, or the A+B hybrid. Then run:

```bash
dh design:gate --direction a|b|c|ab
```

## Known limitations

- No hardware verification; all runtime evidence is mock-verified.
- Inferred response shapes are listed in `.design/mock/contract-assumptions.md`.
- Concepts do not yet implement empty/error/permission screens; those are phase 8.
- Production build/native tests not run: PlatformIO is not installed in this environment. Production sources and assets are unchanged (`git diff -- data src include` empty), so the build inputs are identical; this is not a substitute for running the build.
- Dense 98-device state was not captured for concepts.
- The plan in B is illustrative, not generated from scene data.
