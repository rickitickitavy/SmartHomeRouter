# Independent visual review — second concept round

- **Method:** native screenshot vision (verified in this environment), plus
  side-by-side comparison with the captured public references.
- **Inputs:** 45 rendered captures (3 concepts × 5 screens × 2 viewports, plus
  light/dark and dense/empty/offline/content-stress states), listed in
  `../reports/concept-round2-capture.json`.
- **Axe:** 0 WCAG A/AA violations across 30 screen/viewport combinations
  (`../reports/concept-round2-axe.json`).
- **References:** `../references/approved/` and
  `../research/reference-library.md`. No account-gated source was accessed.
- **Scope:** concept and prototype quality, not production completeness.

## Verdict

All three replacement concepts clear the rejection bar: none is a terminal
emulator, an engineering prototype, a generic AI dashboard or a decorative
Dribbble mock. Hearth and Atlas read as shippable product surfaces; Daylight is
the most distinctive but also the most opinionated. All three have working
mock-backed controls, real history, theme switching, empty/dense/offline states
and clean accessibility. Remaining findings are product/IA decisions, not visual
blockers.

Contact sheet: `concept-round2-overview.png`.

## Hearth — home first

![Hearth overview](../screenshots/concepts/hearth/overview__1440x900.png)

**What works**

- The room is the unit of control. A status line answers “is anything wrong?”
  before the room grid, exactly as Home Assistant's badges and Apple Home's
  chips do, without copying either layout.
- Room tints are quiet and functional; the white surfaces and dark-green
  switches read as a home product, not a dashboard.
- Direct manipulation is obvious: one switch per row, a value, an “All off” per
  room. Device detail adds a brightness slider and technical tabs only on demand.
- Type scale (Avenir Next/system) is calm; 34 px greeting, 18 px section,
  12–13 px data. Uppercase is limited to overlines.
- Empty, dense, offline and long-name states all keep their hierarchy.

**Risks**

- **Derivative risk (medium).** The room grid + tinted headers + status chips
  sit close to Apple Home / Home Assistant. The room wash, green/porcelain
  palette and house line are the differentiators; they need to stay, or this
  becomes a tasteful clone.
- **Administration is not reachable (medium).** There is no System/users/network
  entry in the top bar. For a single product this needs a profile/more menu or a
  fifth nav item; Devices + Automations alone do not cover the admin context.
- **Scenes are semantically loose (low).** “Away” and “All lights off” currently
  execute overlapping commands in the prototype. Production needs distinct scene
  definitions and confirmation.
- **Mobile issue chip (low, fixed).** The chip was a bare dot on mobile; it now
  carries the count.

**Reference mapping:** Apple Home for room warmth and direct tiles; Home
Assistant for the status badge row and inline controls; UniFi for the compact
device table. The nav and identity are not copied.

**Score:** hierarchy 8.5 · typography 8.0 · composition 8.0 · density 7.5 ·
consistency 8.5 · distinctiveness 6.5 · product-appropriateness 9.0 → **8.0**.

## Atlas — professional console

![Atlas overview](../screenshots/concepts/atlas/overview__1440x900.png)

**What works**

- A real workspace: rail, breadcrumb, health object, room register, activity and
  automation health in one scan. The table + inspector is the correct pattern
  for device administration and matches UniFi's density without its hardware
  marketing gloss.
- The health card is an object, not a telemetry wall: three meaningful signals,
  one real 24-hour sparkline, exceptions beside it.
- Light and dark are both designed; the light theme is not an afterthought.
- Device detail uses tabs (Overview / History / Technical) adapted from UniFi's
  Ports/Flows/Activity and Linear's record tabs.
- Dense and offline data remain scannable; the table collapses to labelled cards
  on mobile.

**Risks**

- **IT-console drift (medium).** The near-black rail and teal accent can read as
  network management rather than a home. The home summary and room shortcuts are
  doing the work of keeping it domestic; they must remain prominent.
- **Redundancy (low, fixed).** Device detail initially repeated the same summary
  in the inspector; it now shows “Used by” automations and maintenance facts.
- **Hardcoded freshness (low).** “last check 8 seconds ago” is prototype copy;
  production needs a real timestamp.
- **Creation flows (medium, shared).** Pair / New rule are feedback stubs, not
  complete editors. This is acceptable for concept selection, not for migration.

**Reference mapping:** UniFi for data density, status pills, tabs and inspector;
Linear for rail, breadcrumb, restrained borders and two-pane detail. Not a clone:
the home health object and room register are product-specific.

**Score:** hierarchy 8.5 · typography 8.0 · composition 8.5 · density 9.0 ·
consistency 8.5 · distinctiveness 7.0 · product-appropriateness 9.0 → **8.4**.

## Daylight — daily brief

![Daylight overview](../screenshots/concepts/daylight/overview__1440x900.png)

**What works**

- Structurally the most different: an index, a chronological brief and a
  contextual control panel instead of a card dashboard. It answers “what
  happened / what needs me” rather than “here are all the widgets”.
- Editorial scale and generous whitespace are backed by real content; the brief
  hides routine host chatter and keeps meaningful events.
- Automations are human sentences now (“When Bathroom humidity reaches 70% →
  turn on Bathroom fan”), not raw commands. The rule context shows when/then/last
  run.
- The command palette is real (⌘K, filter, navigate, “All lights off”), not a
  decorative search field.
- Master-detail on Devices now selects a row and updates the context panel
  instead of immediately leaving the list.

**Risks**

- **Slower common control (medium).** Turning on a specific light takes more
  steps than Hearth's room grid. The index and palette mitigate it, but this is
  an owner/technician brief, not the fastest daily remote.
- **Context-panel duplication (low).** On device detail the right panel repeats
  the selected device; it should eventually show automations/history instead.
- **Creation flows (medium, shared).** New rule is a stub.
- **Editorial voice (low).** “Good evening.” and the date treatment are strong;
  they need real time-of-day logic in production, not fixed copy.

**Reference mapping:** Linear/Raycast for command-first interaction and compact
index; Apple/HA for the actual device controls. The timeline/brief structure is
not taken from any single reference.

**Score:** hierarchy 8.5 · typography 8.5 · composition 8.0 · density 7.5 ·
consistency 8.0 · distinctiveness 8.5 · product-appropriateness 7.5 → **8.0**.

## Cross-concept findings

| Severity | Finding | Consequence | Bounded fix |
|---|---|---|---|
| medium | Creation flows (pair / new rule) only toast. | A reviewer cannot judge the most important setup workflows. | Implement editors in the chosen direction before migration; not needed to choose a direction. |
| medium | No concept has a complete System/users/network screen in the five required views. | Admin context is only partly demonstrated. | Atlas already has a System route; Hearth/Daylight need an entry point + screen in production. |
| low | Some prototype copy is fixed (“last check 8 seconds”, “Good evening”). | Could be mistaken for live logic. | Bind to gateway time/status in implementation. |
| low | Hearth's dark “attention” surface is warm-brown and slightly heavy. | Minor tonal imbalance in dark mode. | Reduce accent-soft saturation in the token layer. |
| low | Room tints are hard-coded per room id in prototypes. | Production needs a token strategy for arbitrary room names. | Derive a deterministic tint from room id/name. |

## Recommendation

**Hearth is the right base for Home Control; Atlas is the right pattern for
Manage/System.** Do not ship two shells. Use Hearth's top bar, room surfaces,
status line and direct controls for the home; use Atlas's table + inspector,
tabs, status pills and rail-like information density inside Devices, Automations
and System, under one shared token/type system. Daylight is the strongest
alternative if the owner wants a brief-first product, but it is slower for
frequent direct control.

This is a **direction recommendation**, not an approval. The human decides.

## Unverified

- Real device behaviour and firmware build (mock only; no PlatformIO/IDF).
- Screen-reader announcements beyond axe structural checks.
- Touch gestures/press-and-hold on physical hardware.
- Production performance with the real 1.28 MB console.
