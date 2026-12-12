# Direction B — Plan

**Status:** concept, not approved. Prototype: `design/prototypes/direction-b/`.

## Philosophy

The house is the interface. You navigate a drawing of your home, not a feature
list: rooms are the primary objects, and technical depth appears when you ask for
it. The material reference is an architect's drawing — ink, paper, measurements —
not a dashboard.

## Information architecture

**House** is the default: a live floor plan with a room sheet. **Automate** is a
rule register, **Register** is the full device index, **System** is diagnostics.
The plan is the navigation for control; the sheet is the object detail.

## Navigation and shell

Top bar with four modes; a vertical floor selector (ground/first/outside); the
plan canvas; a 356 px room sheet. On phones the plan is cropped to the selected
room with room chips, and the sheet sits below.

## Typography and color

Serif for room names and large numbers (Iowan Old Style / Palatino), system sans
for UI, mono for identifiers. Cool limestone paper, ink, drafting blue, one
vermilion alarm. Room fills are a warm wash proportional to state, not cards.

## Density and components

Calm on the plan, medium in the sheet. Room polygons, device dots with state
rings, underline tabs, sheet rows, physical toggles. The plan carries state
spatially; the sheet carries exact values.

## Responsive strategy

Desktop: full plan + sheet. Phone: plan cropped to one room + horizontal room
chips + sheet; floors become a row. Register becomes a single-column list.

## Interaction

Tap a room to open the sheet; tap a dot to select a device; toggles send and
update the plan; "all off" acts on the room. Reduced motion removes the only
pulse.

## Trade-offs and complexity

Requires an accurate plan; large houses need zoom and a list fallback; diagnostics
are less prominent; implementation is higher (SVG plan editor integration).

## Memorable element

The **live plan** — room fill and outline change with aggregate state, so the
house's condition is legible as a drawing.
