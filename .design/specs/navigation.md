# Navigation specification — proposed IA

Status: proposal for concept evaluation, not approved. It encodes the
invariants every direction must satisfy; the three concepts implement them
differently.

## Problems being solved

1. 12 flat sections mix daily control, configuration, maintenance and account.
2. Settings dominate the map; daily control has one vague item ("Place").
3. Roles fetch and see surfaces they cannot use.
4. There is no global exception surface ("what is wrong now").
5. The phone layout is a squeezed desktop.

## Invariants (all directions)

- **Two densities, one product.** *Control* (rooms, devices, scenes, cameras)
  and *System* (health, network, firmware, logs) are separate destinations.
- **Exception visibility is global.** Offline devices, low batteries, failed
  rules and gateway faults are reachable in one action from anywhere.
- **A device is a first-class object.** Reachable from its room, from a global
  list, from search, and from any rule that references it.
- **Permissions shape the map.** A member never sees a surface that will 403;
  admin-only destinations are absent, not disabled-and-failing.
- **Search/command is an accelerator, never the only path.** Phone users must
  reach everything by touch.
- **The simple-user page is a destination, not a fork.** It uses the same
  device semantics and visual language, with fewer surfaces.
- **No dead ends.** Every status, count and error is actionable or explicitly
  informational.

## Level model

```
Level 0  Global shell: identity, current place, health signal, search, account
Level 1  Mode: Control | Automate | Manage | System        (labels vary by direction)
Level 2  Object list or spatial view: rooms, devices, rules, cameras
Level 3  Object detail: device, rule, scene, camera, user
Level 4  Modal task: edit, confirm, pair, update
```

Deep links: every device (`/device/<ieee>`), rule (`/rule/<name>`), scene
(`/scene/<id>`) and console (`/console/<id>`) must be addressable. The current
app has no URL routing; prototypes demonstrate the pattern with query state.

## Grouping proposal

| Mode | Contains | Excludes |
|---|---|---|
| **Control** | rooms/place, consoles, scenes, cameras | settings, firmware, logs |
| **Automate** | automations, scene bindings | device registry |
| **Manage** | devices, consoles, users, interconnection | daily control |
| **System** | health, network, MQTT/Zigbee, firmware, backup, logs | device control |

A technical owner can collapse Control and Manage; a household member may only
ever see Control. The direction decides whether these are sidebar items, a plan
overlay, or a command surface.

## Permission model

| Role | Visible modes | Device actions |
|---|---|---|
| Owner | all | all |
| Manager | Control, Automate, Manage (users hidden) | control |
| Member | Control (assigned consoles + rooms) | control |
| Guest | Control (read-only) | none; state only |
| Technician | Manage, System, Control | control + device config |

Data loading follows navigation: do not fetch admin endpoints for roles that
cannot see them.

## Mobile

- Primary navigation is a bottom bar with 4–5 destinations or a spatial home.
- Device lists become two-line rows (name + room / state + signal) with a
  detail sheet, not a horizontally-scrolled table.
- Filters and the exception summary are sticky.
- One-handed reach: primary actions in the lower third; destructive actions
  never adjacent to routine ones.

## Keyboard

- Skip link to main content.
- Single tab order following reading order; focus visible at all times.
- `⌘K` / `Ctrl K` opens search; `/` focuses filter when a list is open.
- `Esc` closes the topmost overlay and returns focus to its trigger.
- Arrow keys move within tab sets and segmented controls.

## What must not change

- API paths, permission checks, device command semantics, WS events, firmware
  update flow, Wi-Fi export exclusion, operator/simple-user parity.
