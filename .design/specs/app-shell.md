# Application shell specification — proposal

Status: proposal shared by the three concept directions. Each direction
implements the regions differently; the obligations are invariant.

## Regions

| Region | Purpose | Contents | Must not contain |
|---|---|---|---|
| Identity | where am I, whose session | product mark, current place/mode, account | navigation duplication |
| Primary navigation | switch mode | 4–5 destinations, current marker | entity actions |
| Context bar | scope the current object | room/device filter, view switch, count | global settings |
| Work surface | the task | list / plan / matrix / detail | marketing copy |
| Exception rail | what needs attention | offline, low battery, failed rule, gateway fault | full logs |
| Task overlay | focused edit/confirm | dialog or sheet | unrelated navigation |

The shell must make the primary job obvious without a page description.

## Sizing and density

| Viewport | Shell | Content width | Density |
|---|---|---|---|
| ≥ 1280 | persistent side rail 200–240 px; optional exception rail 240–280 px | 960–1200 px or fluid grid | operational |
| 768–1279 | icon+label rail collapsed to 72 px; exception rail collapses to a strip | fluid | comfortable |
| < 768 | top identity bar 48 px + bottom navigation 56 px | full width minus 16 px | one-handed |

No fixed `cm` paddings. The base unit is 4 px; gutters 16/24/32.

## Status and health

- One persistent health signal in the shell: nominal / degraded / critical.
- It is a link to the exception surface, not a decorative dot.
- The exception surface lists each item with object, consequence and action.
- Gateway internals (heap, CPU, packet counters) live in System, not in the
  daily surface.

## Search and command

- `⌘K` / `Ctrl K` opens a single search across devices, rooms, rules, scenes,
  users and destinations.
- Results group by object type; keyboard selection; Enter opens.
- On phones, search is a visible field in the identity bar, not hidden behind a
  keyboard shortcut.
- Empty results explain what was searched.

## States

| State | Shell behaviour |
|---|---|
| Loading | skeleton for the work surface; navigation remains interactive; no full-screen spinner |
| Empty | explanation + the one action that creates the first object |
| Partial | loaded regions render; failed region shows an inline retry with cause |
| Offline/stale | object values marked `stale` with last-seen; shell health shows degraded |
| Unauthorized | return to sign-in with the reason and a retry; preserve the intended destination |
| Forbidden | hide the surface for that role; if reached by URL, explain the role requirement |
| Fatal/bootstrap failure | full-surface explanation with retry and a link to USB recovery; never a silent sign-in screen |

## Focus and accessibility

- One `<main>` landmark; one `<h1>` per screen; `<nav>` for navigation.
- Skip link first in tab order.
- Overlays: focus moves in, is trapped, `Esc` closes, focus returns to trigger.
- Icon-only controls have an accessible name; icons are not the only state
  signal.
- Live regions: command results and connection state, politely announced.
- Visible focus ring using a semantic token, not the browser default alone.

## Offline requirements

- All fonts, icons and images are local to the firmware image or inline.
- No request to a public host at runtime.
- The shell renders and navigates with the API unavailable; each region reports
  its own failure.

## Responsive transformation

| Component | Desktop | Tablet | Phone |
|---|---|---|---|
| Navigation | side rail | icon rail | bottom bar |
| Device list | table with columns | table, fewer columns | two-line row + sheet |
| Room control | multi-column grid | 2 columns | 1 column, large targets |
| Rule list | table/sentence rows | sentence rows | sentence rows, collapsed |
| Exception rail | persistent | strip | collapsible banner |
| Settings | grouped panels | grouped panels | full-screen sections |

## Dev-only overlays

The scenario panel is not part of the product shell. It is injected by the mock
server, hidden by default, and excluded from screenshots. Production assets must
contain no reference to it.
