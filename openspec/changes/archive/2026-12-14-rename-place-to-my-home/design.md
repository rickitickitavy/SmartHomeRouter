# Design

## Context

See proposal.md — Why.

The section is addressed by the internal key `place` in markup
(`data-section="place"`, `section-place`), CSS (`.place-console-*`), and JS
(`showMainSection('place')`). Only the operator-visible text and the Russian
translation dictionary change.

## Goals / Non-Goals

**Goals:**

- One consistent label: **My home** / «Мой дом» wherever the section name is
  displayed.

**Non-Goals:**

- Renaming internal ids, CSS classes, JSON keys, or API fields.
- Changing the meaning of the section or its layout.

## Decisions

1. **Change only display strings and the translation dictionary.** Renaming ids
   would touch CSS, routes, and role-hiding logic without operator-visible gain.
   Alternative: rename `place` → `home` everywhere — rejected as unnecessary
   churn.
2. **Keep a `"Place": "Мой дом"` dictionary fallback** beside `"My home"`, so any
   stale string still translates instead of showing English in the Russian UI.
3. **Leave `"Rooms": "Комнаты"` untouched** — it translates the actual word
   “Rooms”, not this section.

## Risks / Trade-offs

- [Other specs call the section/view mode “Place”] → they describe the view
  mode, not the visible label; the sidebar-order requirement was updated and
  records the internal id mapping.
- [An old cached console still shows “Place”] → labels ship embedded in firmware;
  a reload after flashing shows the new label.

## Migration Plan

Flash the host build; reload the console.

## Open Questions

None.
