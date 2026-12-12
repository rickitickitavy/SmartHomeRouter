# Concept evaluation — scorecard

Date: 2026-12-12. Inputs: `screenshots/concepts/direction-{a,b,c}/` at
1440×900 and 390×844, default scenario, identical synthetic dataset. Native
vision reviewed each capture. Axe run on every capture.

## Scores

| Dimension | A Instrument | B Plan | C Fabric | Evidence |
|---|---|---|---|---|
| Visual hierarchy | 9 | 9 | 8 | A: signal strip → room state → exceptions. B: plan → room sheet. C: graph → inspector, but no daily priority. |
| Typography | 8 | 9 | 8 | A: grotesk + mono, tight; B: serif room names + sans + mono reads architectural; C: mono everywhere is coherent but fatiguing at length. |
| Composition | 9 | 9 | 9 | A: hairline grid, no cards. B: plan as structure. C: radial diagram + tape. |
| Information architecture | 8 | 8 | 7 | A separates Control/Automate/Manage/System; B makes the house the index; C makes topology primary, which is not a household mental model. |
| Task efficiency | 9 | 7 | 6 | A: one-tap toggle + all-off per room. B: room → sheet → device. C: select node → inspect → command. |
| Visual consistency | 9 | 8 | 9 | All use a token set; B mixes light sheet and plan, still coherent. |
| Accessibility | 8 | 8 | 8 | All: 0 axe A/AA violations, focus styles, skip link, 44 px mobile targets. C: graph keyboard order is tab-by-tab, no roving focus. |
| Responsive behavior | 8 | 8 | 6 | A: matrix stacks, table rows. B: zoomed plan + chips + sheet. C: graph becomes a room list, which loses the concept's identity. |
| Interaction quality | 8 | 8 | 7 | Toggles, all-off, rule toggles implemented in all; C's command buttons lack a sent/confirmed state. |
| Distinctiveness | 8 | 10 | 9 | B is unmistakably a house; A is a credible instrument; C is a credible network tool. |
| Product appropriateness | 8 | 8 | 6 | A serves owner and household; B serves household best; C serves the technician, not the family. |
| Absence of generic AI aesthetics | 9 | 9 | 9 | No cards, gradients, glow, icon noise; type and composition carry identity. |
| Data presentation | 9 | 7 | 9 | A and C show values, signal, last seen, state text; B trades exact values for spatial overview. |
| Empty state quality | 5 | 5 | 5 | Not implemented in the prototypes; a required phase-8 specification. |
| Error state quality | 5 | 5 | 5 | Not implemented in the prototypes; a required phase-8 specification. |
| Resilience to realistic content | 9 | 8 | 8 | Dense 98-device and content-stress captures: A caps/scolls exceptions and filters the table; B aggregates counts but caps dots without a +N affordance; C keeps 98 nodes legible at 1440 and falls back to a room list at 390. |
| **Mean** | **8.1** | **7.9** | **7.4** | Target 8.5 applies to final screens after phase 8–10, not to concepts. |

## Challenge-dataset evaluation

| Direction | Dense (98 devices) | Content stress | Verdict |
|---|---|---|---|
| A | Room matrix scrolls; exception rail capped at 46% and independently scrollable; table filter handles 98; axe 0 after making both scroll regions focusable. | Long Cyrillic names ellipsize in rows and grow table rows without breaking columns. | resilient |
| B | Plan aggregates counts per room and caps dots at 7; the sheet lists all room devices; long sheet names wrap and keep the value column aligned. | Cyrillic + emoji names wrap in the sheet; plan labels stay room-level. | resilient, needs a “+N more” affordance on capped rooms |
| C | 98 nodes remain legible at 1440; 390 falls back to the room list; inspector gets crowded but scrolls. | Long names are hidden on the graph by design and wrap in the inspector. | resilient at this scale; clustering needed beyond ~150 |

Evidence: `screenshots/concepts-dense/`, `screenshots/concepts-stress/`;
machine reports `reports/concept-dense.json`, `reports/concept-stress.json`
(0 axe violations, 0 page errors).

## What each direction does best

**A — Instrument**
- Fastest routine control: visible state + toggle in the same row.
- Best desktop information density without cards.
- Signal strip makes gateway health a first-class object.
- Easiest to implement on the existing stack; no new layout engine.

**B — Plan**
- Strongest identity and the clearest spatial model of a home.
- Best mobile story for a *household*: one room at a time, large targets.
- The sheet is the cleanest device detail of the three.
- Risk: an accurate plan is a setup burden; the plan cannot show every value.

**C — Fabric**
- Best diagnostic instrument: topology, inspector, event tape.
- The tape gives the product a memory the current UI lacks.
- Weakest for daily household use; graph readability degrades with 100+ nodes.

## Recommendation

**Direction A as the approved design language and IA, with two borrowings:**
1. B's **live plan** becomes the "House" view inside Control (secondary to the
   room matrix, which remains the default for speed).
2. C's **event tape + inspector** becomes the diagnostic surface in System.

Reasoning: A has the best task efficiency, responsive behaviour and
implementation fit; it fixes the audited blockers without depending on a plan
editor. B contributes the distinctive spatial idea and the best household
mobile experience; C contributes the operational memory. This is an A-first
hybrid, not a compromise that loses the POV.

If only one direction may proceed unchanged, choose **A**.

## Gate questions for the human

1. Approve A, B, C, or the A+B hybrid recommended above?
2. Should the plan be a first-class Control view or a secondary "House" view?
3. Is the event tape in scope for the first implementation phase?
4. Confirm the offline asset policy (inline SVG icons, local fonts only).
