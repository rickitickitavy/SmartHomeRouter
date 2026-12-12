# Final QA — Atlas UX program

Date: 2026-12-12. Host: **5.0.138** (S3/P4); RF: **5.0.40**. Mock seed 42.
No firmware build, flash, deployment or production data access.

## 1. Mock scenario coverage — exhaustive

All **33 scenarios** were opened with `?__scenario=<id>` and every operator section
was visited: `overview, devices, place, automation, status, network, security,
account, cameras, scenes, consoles, interconnect, system` — **429 section
visits**. Each scenario was then opened at `/user` to exercise the redirect/role
decision.

Result: **33/33 scenarios passed; 0 page errors, 0 horizontal overflow, 0
unresolved `[object Object]`/`undefined`/`NaN%`, 0 unexpected overlays.**
Three role scenarios intentionally open `/user.html`; the sweep recognises them
as user pages and still verifies their user-route overflow.
Evidence: `reports/scenario-sweep-final.json`. The PR deliberately keeps only
four current views in each of `screenshots/final/light/` and
`screenshots/final/dark/` (`overview.png`, `rooms.png`, `simple-user.png`,
`automation-editor.png`); the bulk screenshot sets were removed from git and
disk by request.

Scenarios include: default, empty, first-run, sparse, dense, content-stress,
loading, loading-devices, server error, partial failure, expired session,
forbidden, not-found, rate-limit, network drop, timeout, owner/manager/member/
viewer/simple/technician/blocked, login, offline, low battery, pairing, update,
intermediate covers, command pending/failed, no consoles, sign-in failure.

## 2. Roles

- Owner: all sections.
- Household manager: Rooms/Scenes/Devices/Consoles/Status/System; no Users,
  Cameras, Automations, Network, Interconnect.
- Technician: Rooms/Devices/Status/System only.
- Family member, guest and simple user: redirected to `/user.html`; no operator
  shell.
- Guest: 10 domain rows rendered, **14 controls disabled**, no command path.
- Blocked account: refused at sign-in.
- Empty-console and no-operator-flag users do not loop between `/` and `/user.html`.
- Role chrome is reconciled after interconnect role application, so restricted
  sections cannot be re-shown by a later network-role refresh.

## 3. Modals

Static inventory: **33 dialog overlays**, all with `role="dialog"` and an
accessible name; every panel has an action row. Desktop audit:
device search, device editor, automation editor, user editor, camera editor,
scene editor, console editor, command palette. Mobile audit: device, automation,
user, camera, scene, console editors at 390px. All have focus contained,
no document overflow, no axe violations; the scene editor has a 2px clipped
border-only scroll width (not horizontally scrollable).

Focus is moved into the first meaningful control on open, trapped with Tab, and
restored on close. Destructive actions are separated and red; create-user hides
Delete. The automation editor, scene/console workspaces and camera editor are
contained dialogs, not full-viewport sheets. Full-screen spatial/geometry tools
remain intentionally immersive.

## 4. Simple-user dashboards

- 4 console panels × 1440/390 × RU/EN: 16/16, 0 errors, 0 overflow, 0 arc gauges.
- Role matrix simple/member/viewer × 1440/390 × RU/EN: 12/12.
- Viewer controls disabled; member has one assigned console; simple user has ten
  domain controls in four zones.
- Room counters reconcile with rendered controls (`5/12`); House is a separate
  full-width strip; mixed light group state is exposed as `aria-checked="mixed"`.
- Mobile: primary buttons 40px, sliders 24px, no horizontal overflow, 0 axe.

## 5. Automated gates

| Gate | Result |
|---|---|
| axe-core WCAG 2 A/AA, extended set | **33 checks, 0 violations** (`reports/ux-program-axe.json`) |
| UX regression | **23/23** (`reports/ux-regression.json`) |
| Mock acceptance | **16/16** |
| Mock validation/isolation | pass |
| Responsive section sweep | 78 section checks, 0 overflow/errors |
| Final scenario sweep | 33 scenarios × 13 sections, 0 failures |
| `git diff --check` | clean |

## 6. Honest limitations

- The 3D scene **canvas engine** and console composite **cell engine** are
  intentionally preserved. Their shells, focus, labels, sizing, edit affordances
  and accessibility were rebuilt/refined and validated; rewriting the domain
  engines was a documented scope decision, not an unfinished screen.
- Device parameter save still normalizes reportable-data types in the existing
  contract; UI round-trip is semantically preserved.
- Some device names/room names are user data and remain source-language.
- No firmware build/hardware verification is possible in this environment.
- Domain buttons and power controls are 44px on mobile; sliders use a 28px
  track with a 24px thumb, and secondary filter chips are 36px.
