# UX program completion matrix

Status meanings: **done** = implemented and mock-validated; **preserved** =
reviewed and intentionally retained; **partial** = some structural change, rest
pending; **blocked** = external prerequisite; **pending** = not done.

## Screens

| Screen | Review outcome | Implementation | Validation | Remaining |
|---|---|---|---|---|
| Login | rebuild | Atlas brand, RU/EN, content-aware fields | axe, RU/EN, 390/1440 | theme known only after auth |
| Overview | rebuild | summary/attention/rooms/activity/automation health | axe, RU/EN, 5 viewports | — |
| Rooms / Place | rebuild | domain controls, room summary, responsive grid | axe, commands, 390/834/1440 | composite widgets preserved |
| Devices | restructure | search/filter, semantics, More actions | axe, filter test, payloads | persistent inspector not added |
| Device parameters dialog | restructure | two-column basics + Advanced | axe, open/save, widths | advanced type normalization is legacy |
| Automations | rebuild list / restructure editor | rule sentences, toggle, When/If/Then, sticky actions | axe, toggle API, no false dirty | action groups still dense |
| Status | restructure | summary, diagnostics disclosure | axe, RU/EN, 390 | detail values still technical |
| Users / Security | rebuild form | role groups with explanations, human roles | axe, dialog, RU/EN | — |
| Network | refine | content-aware fields, typography | axe, responsive | not reorganized into task steps |
| Cameras | refine | toolbar/summary/status, two-column editor, discover flow preserved | axe, modal/mobile, responsive | discover/test logic preserved by scope |
| Scenes | refine | register toolbar, contained/centred accessible editor, empty state, preserved 3D canvas engine | axe, modal/mobile, responsive | canvas engine preserved as a deliberate scope decision |
| Consoles | refine | toolbar/summary, centred editor, visible Show title/Edit-cell affordances, preserved composite engine | axe, modal/mobile, responsive | composite cell engine preserved as a deliberate scope decision |
| Interconnect | refine | fields/typography | axe | no redesign of pairing flow |
| System | refine | fields, status hierarchy, dialog styling | axe | maintenance cards still prose-heavy |
| Account | refine | avatar entry, theme | axe | — |
| Simple-user dashboard | rebuild | room-first header, domain controls | axe, RU/EN, 390/1440 | custom composite widgets fall back |
| Command palette | rebuild | role-filtered, focus-trapped | keyboard test | device action from palette opens register, not inspector |

## Domain widgets

| Widget | Outcome | Notes |
|---|---|---|
| Light binary + brightness | rebuilt | explicit state, level command, pending feedback |
| Cover position | rebuilt | Open/Stop/Close + moveto slider, no gauge |
| Sensors | rebuilt compact | read-only numeric/unit |
| Locks | refined read-only | no command contract invented |
| Legacy custom action/composite | preserved fallback | documented |
| Arc gauge | replaced | compact linear meter for remaining gauge use |
| Device register status | rebuilt | availability + last seen |
| Automation rule row | rebuilt | human sentence |
| Status cards | restructured | summary/diagnostics |
| User permissions | rebuilt | task groups |
| Scene canvas/geometry | preserved | pending |
| Camera discover/test | preserved | pending |
| History chart | preserved | meaningful trend |

## Roles

| Role | Validation |
|---|---|
| Owner | full flows, commands, editors |
| Manager/member | restricted nav + read/control paths |
| Monitor/guest | read-only domain controls; no command |
| Simple user | `/user` dashboard, RU/EN, mobile |
| Blocked/expired | existing login/connection overlays preserved |

## Evidence set

- Four current views in both `screenshots/final/light/` and `screenshots/final/dark/` (`overview.png`, `rooms.png`, `simple-user.png`, `automation-editor.png`); bulk captures removed from git/disk by request.
- 33 axe checks, 0 violations.
- 23/23 automated regression checks.
- 33 mock scenarios.
- Independent visual critic read 11 images/crops and produced
  `reviews/ux-program-critique.md`; Critical/High findings were addressed in the
  final pass.

## Scope decisions (not unfinished UI)

- The 3D scene canvas and composite cell engine are retained because they are
  functional domain engines, not visual shells; their surrounding UX, labels,
  focus, sizing and accessibility were rebuilt/refined and validated.
- Camera discovery/test logic is retained for the same reason.
- Some device/room/rule names are user data and intentionally remain in source language.

## Evidence gaps

- Independent visual critic (separate subagent) reviewed 11 full-resolution images and crops; findings addressed in `reviews/ux-program-critique.md`. Some findings remain partial (Scenes/Consoles editors, 44px targets).
- Firmware build/flash/hardware verification not run.
- No formal usability test with humans; no fabricated metrics.
