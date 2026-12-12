# Art direction — second round (post-rejection)

Status: proposal for concept approval. The first round (industrial instrument /
amber terminal) is rejected and archived under
`references/rejected/industrial-direction/`. Production UI is restored to the
repository baseline.

## What was wrong

The rejected work avoided obvious AI tells but replaced them with a different
generic aesthetic: industrial minimalism, terminal typography, amber-on-black,
permanent telemetry, two-level navigation, hairline-only flatness and oversized
gauges. It read as an engineering prototype, not a product a design team would
ship. The new direction must be **mature, calm, contemporary and product-grade**.

## Product reality

Two interaction contexts share one product:

| Context | Screens | User posture | Reference bias |
|---|---|---|---|
| Home control | Overview, Rooms, Device detail | standing, one hand, 5 seconds | Apple Home, Home Assistant |
| Technical administration | Devices, Automations, System | seated, searching, comparing | UniFi Network, Linear |

The same design system must serve both; density and layout may differ.

## Captured references

See `research/reference-library.md` and `references/approved/` for the actual
screenshots. Key adaptations:

| Decision | Reference | Adaptation |
|---|---|---|
| Status summary before room content | HA badge row, Apple Home chips | One “house line” of 4–5 status chips, tappable, no permanent telemetry strip |
| Rooms as the home index | Apple Home room sections | Room surfaces with a subtle tint and 2–5 direct device rows |
| Direct control on the object | Apple Home tiles, HA tiles | One primary affordance per row; detail for the rest |
| Dense admin rows | UniFi port rows, Linear issue rows | Status dot, name, state, signal/last seen, row action |
| List + inspector | Linear two-pane | Right inspector on desktop, full-height sheet on mobile |
| Tabs for dimensions | UniFi Ports/Flows/Activity | Device detail tabs: Overview / Controls / History / Technical |
| Cards allowed | UniFi cards | Cards only for real objects (rooms, health, rule) — not as universal sectioning |
| Command palette | Raycast, Linear | ⌘K accelerator; visible search remains |
| Typography | Linear/UniFi sans | System humanist sans; mono only for identifiers/topics/logs |
| Radii/elevation | Apple/UniFi | 10–16 px surfaces, 999 px only for status pills, one soft shadow |
| Light and dark | all | Both are first-class; dark is not the only identity |

## Three directions

### 1. Hearth — home first

**Philosophy:** the house, not the gateway. Calm surfaces, direct manipulation,
domestic warmth; administration is present but never dominates.

**IA:** Overview / Rooms / Devices / Automations / System. Overview is a room
grid with a house-status line and scenes. Rooms is a larger room-by-room
control surface. Devices is a searchable list with filters and a detail sheet.

**Navigation:** desktop top bar with primary tabs, no permanent sidebar; mobile
bottom tab bar (Home, Rooms, Devices, Automations, More). Account in a profile
menu.

**Shell:** 64 px top bar, centered max-width 1240 content, no telemetry strip.
A single status line under the greeting: “12 lights on · 21.6° · 1 door open ·
1 unreachable”, each chip actionable. “Needs attention” appears inline only
when there is something wrong.

**Typography:** Avenir Next / system sans. 34 px greeting, 20 px section, 14 px
body, 11 px overline used sparingly. Tabular numerals for values.

**Color:** light — porcelain #F3F4F0, surface #FFFFFF, ink #1C2420, muted
#5D6963, spruce #2F5D50, apricot #D98B4F; dark — #121816 / #1B2421 / #E9EEE8 /
#93BFAE. Room tints: sage, clay, sky, sand at low opacity.

**Components:** 16 px room cards, 12 px rows, soft shadow, 44 px targets, inline
sliders/steppers, scene pills with a play affordance. No gauge unless a value
genuinely needs a range.

**Responsive:** 3-column room grid → 2 → 1; rows become full-width; device detail
becomes a bottom sheet; top tabs become bottom nav.

**Interaction:** tap toggles; press-and-hold or expand for brightness; room
“All off”; optimistic state with a clear sent confirmation; reduced motion
removes transitions.

**Trade-off:** less dense for technicians; Manage relies on the same list/detail
patterns, not a dedicated console.

**Memorable element:** the **room wash** — a subtle ambient tint per room that
makes the house feel lived-in without decorative gradients.

---

### 2. Atlas — professional console

**Philosophy:** a serious operating console for a serious home. Efficiency,
precision, calm authority; the owner can run the house and the infrastructure
from one workspace.

**IA:** Overview / Rooms / Devices / Automations / System in a persistent left
rail. Overview combines a health summary, room shortcuts, exceptions, recent
activity and automation health. Devices is a dense table with filters and an
inspector. Automations is a rules table with sentence summaries.

**Navigation:** 220 px left rail, 48 px top bar with breadcrumb, search and a
health pill. Tabs inside sections. No second sidebar.

**Shell:** dark default with a light theme; 1400 px max content; cards for health
and objects, tables for registers; inspector 360 px on desktop, sheet on mobile.

**Typography:** Inter-like system sans; 13 px base, 12.5 px tables, 600 headings;
tabular numerals; mono only for IEEE/topics/log excerpts.

**Color:** dark #0F1417, surface #171E22, border #263137, text #E8EDF0,
muted #8FA0A9, accent teal #4FB3A5, warning amber #E5A85A, danger #E06A5E;
light #F7F9FA / white / ink #162026. Status pills are the only 999 px elements.

**Components:** 10 px cards with 1 px border and a single soft shadow; segmented
filters; data table; inspector; tabs; sparkline only for real time series.

**Responsive:** rail collapses to icon rail at 1024, bottom bar at 760; table
becomes row cards; inspector becomes a sheet; overview columns stack.

**Interaction:** row select opens inspector; filters are instant; commands show
sent/confirmed; keyboard navigation and ⌘K.

**Trade-off:** can feel more “IT” than “home”; requires a strong home summary to
avoid becoming a network dashboard.

**Memorable element:** the **house pulse** — a compact status object that pairs
three meaningful signals (climate, access, connectivity) with a 24-hour
sparkline, not a wall of counters.

---

### 3. Daylight — the daily brief

**Philosophy:** a calm daily briefing for the household. The product answers
“what matters now?” and makes the next action one tap away; power users get a
command palette.

**IA:** Today (brief) / Rooms / Devices / Automations / System. Today is a
timeline of what changed, what needs attention and what is scheduled, with
inline controls. A left index lists rooms and lets you filter the brief. Device
detail opens in a context panel.

**Navigation:** slim top bar with date, search/command, profile; left index
(rooms + saved views) on desktop; mobile tabs Today / Rooms / Devices / More.

**Shell:** three columns on wide screens: index 240 px, brief 1fr, context 320
px. The context panel shows the selected room or device; it is not permanent
telemetry.

**Typography:** system sans with a strong editorial scale: 40 px date, 24 px
brief headline, 14 px body, 11 px metadata; time in tabular numerals. No serif,
no monospace outside times/IDs.

**Color:** light — paper #FAFAF8, surface #FFFFFF, ink #171B1A, muted #626B67,
accent cobalt #3355D8, alert coral #C4553F; dark — #101413 / #181D1C /
#E9EDEA / #9AA7A1. One accent only.

**Components:** timeline rows, inline action chips, brief cards only for
attention and scheduled items; 12 px radii; no universal card grid.

**Responsive:** three columns → two (index collapses) → one with bottom tabs;
context becomes a sheet.

**Interaction:** timeline actions are direct; “snooze/dismiss” for brief items;
command palette for any device/action; optimistic feedback.

**Trade-off:** less immediate for “turn on the kitchen light” than a room grid;
best for owners who check the house in the morning/evening.

**Memorable element:** the **brief** — a chronological, human-readable account
of the house with actions embedded in the events.

---

## Shared rules

- One brand accent per direction; semantic color only for state.
- No permanent global telemetry. Health is contextual and tappable.
- Cards, radii, icons and subtle elevation are allowed where they clarify.
- Monospace only for identifiers, topics, logs and exact technical values.
- No all-caps labels except small table headers or overlines, used sparingly.
- No oversized gauges; sliders/steppers for direct control.
- Every screen must survive dense, empty, offline and long-content states.
- Light and dark are designed together.
