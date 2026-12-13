# Hearth — independent critique, round 3

**Method:** native vision on full-resolution browser captures at 1920×1080,
1440×900, 1280×800, 834×1112 and 390×844. References: Apple Home App Store UI,
Home Assistant public demo, UniFi App Store UI, Linear, Raycast. No DOM
inspection was treated as visual inspection.

## Reference decisions

| Decision | Reference | Adaptation |
|---|---|---|
| Status before rooms | Apple Home chips, HA badges | One sentence-like status line under the room title, not a permanent telemetry strip |
| Room-first control | Apple Home rooms, HA tiles | Room tabs + one room workspace with lights and climate |
| One direct affordance per row | HA cards | A switch and one value per device row; detail owns the rest |
| Warm identity | Apple Home ambient room colour | Porcelain canvas, forest accent, no gradients or photography |
| Room navigation | none copied | Horizontal room tabs with counts, plus a room directory |

## Iteration 1 findings

1. **Sparse right rail (high).** Climate and an often-empty Access card left the
   wide layout visibly unfinished at 1440/1920. *Fixed:* added a contextual
   House status card (offline, low battery, review count) and a house thermostat
   fallback.
2. **Clipped room tabs (high).** At 834/390 the tab row was cut with no cue and
   the page itself overflowed. *Fixed:* room tabs capped to the viewport,
   horizontal scrolling retained, tablet/mobile navigation switches at 900px,
   and horizontal page overflow clipped.
3. **Generic scene rectangles (medium).** Scene tiles had no scale or effect
   information. *Fixed:* each tile now states the number of lights/locks it
   affects.
4. **Small secondary text (medium).** Room counts and some values were 11–11.5px
   and the amber token failed AA. *Fixed:* counts raised, `--dim`/`--amber`
   darkened; axe is clean.
5. **Device detail dead-end (high, functional).** A direct `/device` URL without
   an id showed “Device not found”. *Fixed:* falls back to the first device.
6. **Scene/whole-room semantics (low).** “All off” went through the brightness
   slider at 0%; it now sends `state=OFF`, while 0% on the slider also means off.

## Iteration 2 assessment

The room workspace now reads as one designed surface: room title, status line,
tabs, a large lighting control, climate, house access and house status. The
lights panel is the clear primary object; the right rail has enough substance to
balance it. Type is comfortable at 15px body with 30–32px page headings. Scenes
and the room directory use different shapes and densities rather than repeating
cards.

**Scores (not inflated):** hierarchy 8.5 · typography 8.5 · composition 8.3 ·
density 8.0 · consistency 8.8 · distinctiveness 7.3 · product appropriateness
9.0 → **8.3**.

## Remaining weaknesses

- **Derivative risk (medium).** The room-first grid and status chips remain close
  to Apple Home/HA. The forest/porcelain palette, room workspace and house status
  are the identity; without them it would read as a tasteful clone.
- **Tablet room tabs (medium).** A horizontal row is still the only room switcher
  at 834; it is clipped by design with no explicit “more rooms” affordance.
- **No System entry (medium).** Devices and Automations are reachable, but
  network/users/firmware are not in this shell.
- **Below-fold content (low).** Scenes fall below 900px on desktop; the first
  screen is intentionally the room workspace, not a summary.
- **Pairing (low, shared).** Pairing is a dialog stub; rule creation is real.

## Evidence

- Iteration 1: `../screenshots/round3-iteration1/hearth/`
- Iteration 2: `../screenshots/round3/hearth/`
- Round 2 baseline: `../screenshots/concepts-round2/hearth/`
