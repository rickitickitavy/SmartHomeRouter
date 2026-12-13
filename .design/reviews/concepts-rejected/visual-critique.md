# Visual critique — concepts

Critic: primary model with native vision (verified 2026-12-12). Each capture was
viewed at 1440×900 and 390×844. Axe results are from the same runs. This file
records what was seen, what was fixed, and what remains unverified.

## Direction A — Instrument

**Observed:** the signal strip reads as a physical panel and gives the screen a
clear first rank; room rows scan quickly; the exception rail earns its width.
The right rail and the main work surface share a baseline grid. The amber accent
is confined to attention and action. The phone layout becomes a real list, not a
squeezed table.

**Findings and fixes applied:**
- Room matrix rendered as one column (missing wrapper `.matrix`) → fixed; density
  doubled.
- Device "last seen" showed `0s ago` for all rows because the mock clock is
  frozen later than the browser clock → computed gateway time from
  `status.routerDateTime`.
- Brightness displayed as raw 0–254 with a `%` sign → converted to percent.
- Signal bars were inverted (weak signal looked full) → formula corrected.
- Mobile search was clipped at 390 px → compact field, title truncation.
- Contrast on 9–11 px labels failed axe (`#6d7474`) → raised to `#8a9294`;
  axe now 0 A/AA violations.

**Remaining:** no empty/error/permission states in the prototype; desktop
switches are 34×16 (pointer target) while mobile is 44 px; density may be too
high for a guest.

## Direction B — Plan

**Observed:** the strongest identity of the three. The serif room names against
the drafting grid make the product feel designed for a house rather than for a
dashboard. The room sheet is calm and legible. On phones, cropping the plan to
one room with room chips solves the unreadable-mini-plan problem and keeps the
spatial idea.

**Findings and fixes applied:**
- Furniture and walls were painted under opaque room fills → layer order fixed.
- The plan drew rooms from other floors as unlabeled empty space → separate
  floor plans with their own walls.
- Room labels fell back to raw ids (`bath`, `workshop`) → derived names from the
  dataset; removed rooms without devices.
- Device labels collided in dense rooms → labels appear on hover/selection only;
  the sheet carries names.
- Mobile plan was a 5 px-label thumbnail → zoom-to-selected-room viewBox plus
  room chips.
- Selected sheet left an empty 356 px column on Register → `no-sheet` grid fix.
- Contrast on faint labels failed axe → `#5a655f`; axe now 0.
- SVG `role="img"` contained interactive nodes (nested-interactive) → `role="group"`.

**Remaining:** the plan is an illustrative fixed layout, not generated from the
scene data; no plan editing; 98-device dense scenario not captured; no
empty/error states.

## Direction C — Fabric

**Observed:** reads as a real instrument. The central gateway, weighted edges,
inspector and event tape form a coherent diagnostic surface. The tape is the
most convincing "this box has a history" element in any direction. The topology
is legible at 34 nodes and would need clustering at 100+.

**Findings and fixes applied:**
- Mobile hid the canvas but left an empty page → dedicated mobile room list with
  expandable device lines.
- Event tape showed only `HH:MM`, making old events look simultaneous → added
  date column.
- Contrast on dim mono labels failed axe → `#7b8792`; axe now 0.
- Scrollable tape and inspector lacked keyboard access → focusable regions with
  labels.
- SVG `role="img"` with interactive children → `role="group"`.
- Non-fabric screens kept a 330 px empty inspector column → `no-inspector` grid.

**Remaining:** graph selection is tab-by-tab with no roving focus; command
buttons don't show sent/confirmed; daily control is slower than A; the topology
metaphor is wrong for a guest; no empty/error states.

## Challenge-dataset pass (dense and content-stress)

- **A:** the 98-device matrix remains scannable; the exception rail is capped at
  46% and scrolls independently; both scroll regions were made focusable after
  axe flagged them. Long Cyrillic names ellipsize in the matrix and wrap in the
  table without breaking columns. Dense names were regenerated from realistic
  device patterns instead of “device 01”.
- **B:** the plan stays read­able by aggregating counts per room and capping dots
  at seven; the room sheet lists every device. The cap needs a “+N more”
  affordance before production. Cyrillic and emoji names wrap in the sheet while
  the value column stays aligned.
- **C:** 98 nodes are still legible at 1440 and the phone fallback is a room
  list; the inspector scrolls when names wrap. Beyond roughly 150 nodes it would
  need clustering; that is a documented limit, not a current failure.

All 12 challenge captures have 0 axe violations and 0 page errors
(`reports/concept-dense.json`, `reports/concept-stress.json`).

## Cross-cutting observations

- All three now have **zero axe A/AA violations**, a skip link, visible focus,
  semantic headings and 44 px mobile targets.
- All three use **only local assets**: system font stacks and inline SVG. No CDN.
- All three read the **same mock API**, so the differences are design, not data.
- All three avoid cards, gradients, glow, icon noise and oversized display type.
- The strongest shared improvement over the current UI is structural: a stable
  hierarchy, a real mobile layout, and an explicit exception surface.

## Honesty notes

- The critic saw 1440 px and 390 px PNGs; hover, focus and motion were verified
  through DOM/CSS and interaction runs, not visually.
- The dense (98-device) and error scenarios were not captured for concepts; the
  scorecard marks those dimensions low rather than assuming they work.
- Colour judgement is visual; contrast ratios are axe-measured.
