# Direction A — Instrument

**Status:** concept, not approved. Prototype: `design/prototypes/direction-a/`.

## Philosophy

The console is a front panel for a piece of equipment that runs a house. It is
dense, calm and exact: every number is in a column, every subsystem has a lamp,
and nothing is decorative. It respects that the owner reads RSSI and battery
percentages the way a driver reads a dashboard.

## Information architecture

Four modes: **Control**, **Automate**, **Manage**, **System**. Control is a
two-column room matrix of device rows; Manage holds the device register;
System holds diagnostics. The persistent right rail carries exceptions and the
event tape. No separate "dashboard" — the room matrix *is* the dashboard.

## Navigation and shell

68 px icon rail, identity bar with place and command search, a six-cell signal
strip across the top, work surface, exception rail. On phones the rail becomes a
bottom bar and rooms stack.

## Typography and color

System grotesk with tight tracking for UI, `ui-monospace` for every value,
identifier and timestamp. Graphite surfaces, one warm amber accent used only for
attention/action, green/red reserved for state. No display face.

## Density and components

High density: 34 px rows, flat rows separated by hairlines, 2 px radii,
hardware-style toggles and 6 px lamps. No cards. Tables are a first-class view.

## Responsive strategy

Room matrix → stacked rooms; table → two-line rows with the value on the right;
signal strip → 3×2 compact grid; rail → bottom navigation. Touch targets grow to
44 px.

## Interaction

Direct toggles with a sent state; "all off" per room; command search; 120 ms
state feedback only. No page transitions.

## Trade-offs and complexity

Cold for a family member; dense enough to need discipline; a matrix does not
convey spatial relationships. Implementation: medium (tokens + table/list
primitives; no new framework).

## Memorable element

The **signal strip** — six labelled lamps that mirror the router's physical LED
panel and answer "is the box healthy?" before anything else.
