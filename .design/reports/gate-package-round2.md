> **Superseded by round 3.** No recommendation here is approval; see `round3-gate-package.md`.

# Design concept approval — round 2

Date: 2026-12-12
Status: **awaiting human approval. Production migration has not started.**
Gate: `design-concept-approval` · Phase 7

## Why this round exists

The first direction (industrial instrument / amber terminal) was rejected as
another generic AI aesthetic. Production `data/index.html`, `data/user.html` and
`data/css/all.css` were restored **byte-identical to the repository baseline**
(`git diff -- data` is empty); the rejected direction is archived under
`references/rejected/industrial-direction/`. Mock infrastructure, API inventory,
baseline screenshots and functional findings are preserved and reused.

## Mandatory reference research

Actual public interfaces were captured, not remembered:

| Reference | Source | Stored |
|---|---|---|
| Apple Home | official App Store listing + apple.com product page | `references/approved/apple-home-appstore.png`, `apple-home-marketing.png` |
| Home Assistant | official public demo | `references/approved/home-assistant-demo.png`, `ha-settings.png` |
| UniFi Network | official App Store listing | `references/approved/unifi-appstore.png` |
| Linear | public product page with embedded UI | `references/approved/linear-home.png`, `linear-product.png` |
| Raycast | public AI / store pages | `references/approved/raycast-ai.png`, `raycast-store.png` |

Findings and decision mapping: `research/reference-library.md`.
No login, paywall or access control was bypassed. Unavailable: UniFi web
dashboard (public app pages error without an account); Mobbin/Refero/Pageflows.

## Three replacement concepts

All are working mock-backed SPAs with 5 screens, light/dark themes, desktop and
mobile layouts, real commands, real history, empty/dense/offline/content-stress
states and 0 axe A/AA violations.

### Hearth — home first

Calm, light-first room control. Top navigation, house status line, tinted room
surfaces, direct switches, device detail with brightness and tabs.

- Overview: `screenshots/concepts/hearth/overview__1440x900.png`
- Rooms: `screenshots/concepts/hearth/rooms__1440x900.png`
- Devices: `screenshots/concepts/hearth/devices__1440x900.png`
- Automations: `screenshots/concepts/hearth/automations__1440x900.png`
- Device detail: `screenshots/concepts/hearth/device__1440x900.png`
- Dark: `overview-dark__1440x900.png` · Empty: `overview-empty__1440x900.png`
- Dense: `overview-dense__1440x900.png` · Offline: `overview-domain-offline__1440x900.png`
- Mobile: `overview__390x844.png`, `devices__390x844.png`
- Prototype: `prototypes/hearth/index.html`

### Atlas — professional console

Dark-first administration workspace. Left rail, breadcrumb, health object, room
register, device table + inspector, tabs, light theme.

- Overview: `screenshots/concepts/atlas/overview__1440x900.png`
- Rooms: `screenshots/concepts/atlas/rooms__1440x900.png`
- Devices: `screenshots/concepts/atlas/devices__1440x900.png`
- Automations: `screenshots/concepts/atlas/automations__1440x900.png`
- Device detail: `screenshots/concepts/atlas/device__1440x900.png`
- Light: `overview-light__1440x900.png` · Empty: `overview-empty__1440x900.png`
- Dense: `overview-dense__1440x900.png` · Offline: `overview-domain-offline__1440x900.png` · Stress: `overview-content-stress__1440x900.png`
- Mobile: `overview__390x844.png`, `devices__390x844.png`
- Prototype: `prototypes/atlas/index.html`

### Daylight — daily brief

Editorial, command-first brief. Room index, chronological timeline, context
panel, real ⌘K palette, human rule sentences, light/dark.

- Overview: `screenshots/concepts/daylight/overview__1440x900.png`
- Rooms: `screenshots/concepts/daylight/rooms__1440x900.png`
- Devices: `screenshots/concepts/daylight/devices__1440x900.png`
- Automations: `screenshots/concepts/daylight/automations__1440x900.png`
- Device detail: `screenshots/concepts/daylight/device__1440x900.png`
- Dark: `overview-dark__1440x900.png` · Empty: `overview-empty__1440x900.png`
- Dense: `overview-dense__1440x900.png` · Offline: `overview-domain-offline__1440x900.png`
- Mobile: `overview__390x844.png`, `devices__390x844.png`
- Prototype: `prototypes/daylight/index.html`

Contact sheet: `reviews/concept-round2-overview.png`
Reference sheet: `reviews/reference-overview.png`

## Evidence

| Check | Result | Artifact |
|---|---|---|
| Captures | 45 rendered (5 screens × 3 concepts × 2 viewports + 6 theme + 12 state) | `reports/concept-round2-capture.json` |
| Page errors | 0 | same |
| Horizontal overflow | 0 captured | same |
| Axe WCAG A/AA | 0 violations across 30 screen/viewport pairs | `reports/concept-round2-axe.json` |
| Mock acceptance | 16/16 | `reports/mock-acceptance.json` |
| Mock validation | 13/13 | `reports/production-inputs.json`, `mock/production-isolation.md` |
| Functional smoke | toggle → API state, device detail, history, rule toggle, theme, ⌘K palette | `reports/concept-round2-smoke.txt` |
| Production UI | byte-identical to baseline (`git diff -- data` empty) | command output in progress report |

## Review

Visual critique: `reviews/concept-round2-critique.md`
Scorecard: `reviews/concept-round2-scorecard.md`

Means: Hearth **8.0**, Atlas **8.4**, Daylight **8.0**. All three clear the
rejection bar. No visual blockers. Findings are product/IA decisions (creation
editors, System entry, fixed prototype copy).

## Recommendation

**Hearth for Home Control + Atlas administration patterns** under one shell and
one token system:

- Hearth: top bar, house status line, room surfaces, direct controls, mobile
  bottom nav.
- Atlas: device register + inspector, tabs, status pills, automations register,
  System density.
- One theme system: light default, dark first-class. No two-level sidebar.

Alternative: Atlas standalone (most complete for both contexts, mean 8.4) or
Daylight standalone (strongest identity, slower for direct control).

## Approval options

1. **Hearth + Atlas hybrid (recommended)** — proceed to design system and
   implementation with Hearth home surfaces and Atlas admin registers.
2. **Hearth only** — commit to a home-first product; add the admin entry point.
3. **Atlas only** — commit to a console-first product; keep the home summary.
4. **Daylight only** — commit to the brief-first product.
5. **Revise** — name the specific concept/finding to redo.

Reply with the option number. No global migration starts before that.

## Known limitations

- Pairing and “New rule” are feedback stubs in the prototypes; the core control,
  history, automation toggle and theme flows are real.
- Only Atlas has a System route; Hearth/Daylight need an admin entry point.
- All runtime evidence is mock-verified. No PlatformIO/ESP-IDF build and no real
  hardware verification were performed.
- Production UI is intentionally untouched; no firmware version bump was made.
