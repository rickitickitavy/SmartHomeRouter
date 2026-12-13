# Application UX inventory — post-Atlas program

Date: 2026-12-12. Baseline: Atlas production at host 5.0.138 (working tree; not
built/flashed). This inventory is the outcome of reading `data/index.html`,
`data/user.html`, the API inventory and the existing screen/route research, plus
opening every section and role in the mock.

Statuses: **implemented + validated** (mock-verified), **preserved** (reviewed,
intentionally unchanged for a documented reason), **pending** (identified but not
implemented in this batch).

## Operator surfaces

| Surface | Primary job | Level 1 | Outcome | Evidence / note |
|---|---|---|---|---|
| Sign-in | authenticate; recover | clear fields, language | Rebuilt | RU/EN, brand, field width, no nested field boxes |
| Overview | answer "is the estate healthy?" | summary ledger, attention | Rebuilt | summary fetch from existing APIs; no new contract |
| Rooms / Place | control room devices | device state + direct action | Rebuilt | domain controls, room summaries, no arc gauges |
| Devices | find/inspect/command | search, filter, status | Restructured | search/filter, human status/type/path/battery, More actions |
| Automations | understand/run rules | readable rule sentence | Rebuilt list; editor restructured | When/If/Then, status toggle, last run, runs; two-column editor |
| Status | diagnose gateway | exception/health first | Restructured | 5-cell summary + collapsed diagnostics |
| Network | configure connectivity | save/reset | Refined | content-aware fields, sticky dialog patterns shared |
| Users / Security | manage people | account list | Rebuilt form | role groups with explanations; keyboard name action |
| Cameras | inspect/manage cameras | camera status | Refined | top actions, summary, human statuses |
| Scenes | choose/edit spatial scenes | scene row | Preserved/partly refined | table and editor retained; 3D canvas redesign pending |
| Consoles | compose household panels | console list | Preserved/partly refined | register toolbar/summary added; editor retained |
| Interconnect | pair routers | role/peer health | Refined | form width/typography; paid backend unavailable |
| System | diagnose/update/backup | log, update | Refined | forms constrained; diagnostics status hierarchy; maintenance preserved |
| Account | theme/sign out | current user | Refined | topbar avatar; role-aware |
| Command palette | jump/search | allowed sections/devices | Implemented | role-filtered, focus-trapped |

## Dialogs and overlays

| Dialog | Outcome | Notes |
|---|---|---|
| Login / connection overlay | refined | RU/EN; visible recovery text |
| Device search/pair, device configure | preserved | functionality untouched |
| Device parameters | restructured | two-column basic settings + Advanced disclosure with configured badge |
| Automation editor | restructured | Rule / When / If / Then; sticky actions; dynamic select labels |
| User editor | restructured | Full access / Devices / Content / Accounts; help text |
| Delete/unsaved/restore/reboot confirms | preserved | existing destructive scope retained |
| Camera, scene, console, interconnect dialogs | preserved/refined | shared field width and typography |
| History chart | preserved | meaningful trend view; not decorative |

## Simple-user and role surfaces

| Surface/role | Outcome | Evidence |
|---|---|---|
| Simple-user dashboard (`data/user.html`) | Rebuilt | room-first header, domain controls, responsive grid, no arc gauges |
| Owner | validated | full navigation, device/automation editing |
| Household manager/member | validated | restricted admin navigation; read/control paths |
| Monitor/guest | validated | read-only domain controls disabled; no command sent |
| Blocked/simple-user | validated | login/session state; simple dashboard |
| Technician | preserved role map | device management paths retained |

## Unfinished work (explicit)

- Spatial **Scenes** canvas/editor: no structural redesign in this batch; reviewed
  and left functional. It remains the largest legacy surface.
- **Consoles** editor and composite-widget editor: toolbar/summary refined, but
  the full authoring workspace still uses legacy controls.
- **Camera** discover/test workflows: table and form refined, polling flow
  preserved.
